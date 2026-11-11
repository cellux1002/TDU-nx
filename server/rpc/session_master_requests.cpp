#include "shared.h"
#include "session_master_requests.h"

#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_rpc.h"

using namespace edNetSessionMaster;

SessionMasterService::SessionMasterService( Server &server,
                                            ActionService &actions,
                                            ProxyService &proxy )
    : server( server ),
      actions( actions ),
      proxy( proxy ),
      sessions(),
      lastAnswers(),
      random( std::random_device()() ) {}

void SessionMasterService::registerRequests() {
    actions.registerRPC(
        edNetRPC::RCreateOrJoinFreeRideEx(),
        "SessionMaster::r_createorjoin_freeride_ex",
        [this]( RPCCall &call ) { return onCreateOrJoinFreeRide( call ); } );
    actions.registerRPC(
        edNetRPC::RUpdateFreeRide(), "SessionMaster::r_update_freeride",
        [this]( RPCCall &call ) { return onUpdateFreeRide( call ); } );
    actions.registerRPC(
        edNetRPC::RGetSessionInfos(), "SessionMaster::r_GetSessionInfos",
        [this]( RPCCall &call ) { return onGetSessionInfos( call ); } );
    actions.registerRPC(
        edNetRPC::RSessionDensity(), "SessioMaster::r_sessiondensity",
        [this]( RPCCall &call ) { return onSessionDensity( call ); } );
    actions.registerRPC(
        edNetRPC::EUpdateGameSessionPlayerInfosEx(),
        "coreresquests::e_updategamesession_playerinfos_ex",
        [this]( RPCCall &call ) { return onUpdatePlayerInfos( call ); } );
    actions.registerRPC(
        edNetRPC::EUpdateSpotDensityByID(),
        "SessioMaster::e_update_spotdensity_by_id",
        [this]( RPCCall &call ) { return onUpdateSpotDensity( call ); } );
}

void SessionMasterService::tick() {
    const uint64_t now = server.getTimeMs();
    for ( auto it = sessions.begin(); it != sessions.end(); ) {
        FreeRideSession &session = it->second;
        if ( now - session.LastUpdateMs > kSessionTimeoutMs ) {
            OTDU_LOG_INFO( "Freeride session %u removed (no update for %llu "
                           "ms)\n",
                           it->first, now - session.LastUpdateMs );
            it = sessions.erase( it );
            continue;
        }
        for ( auto join = session.PendingJoins.begin();
              join != session.PendingJoins.end(); ) {
            join = ( now > join->second ) ? session.PendingJoins.erase( join )
                                          : std::next( join );
        }
        ++it;
    }
    for ( auto it = scheduledSends.begin(); it != scheduledSends.end(); ) {
        if ( now < it->DueMs ) {
            ++it;
            continue;
        }
        ClientSession *pClient = proxy.findSession( it->ClientAddress );
        if ( pClient != nullptr && pClient->bConnected ) {
            edStore message;
            message.bindExternalBuffer( it->Payload.data(),
                                        uint32_t( it->Payload.size() ) );
            send( *pClient, server.getPublicAddress(), message );
        }
        it = scheduledSends.erase( it );
    }
    for ( auto it = lastAnswers.begin(); it != lastAnswers.end(); ) {
        it = ( now - it->second.TimeMs > kAnswerReuseMs )
                 ? lastAnswers.erase( it )
                 : std::next( it );
    }
}

uint32_t SessionMasterService::GetRequesterID( const ClientSession &session,
                                               const uint64_t descID,
                                               const uint32_t extraUserID ) {
    if ( session.AccountID != 0u ) {
        return session.AccountID;
    }
    return ( extraUserID != 0u ) ? extraUserID : uint32_t( descID );
}

SessionMasterService::FreeRideSession *
SessionMasterService::findSession( const uint32_t gameID ) {
    auto it = sessions.find( gameID );
    return ( it != sessions.end() ) ? &it->second : nullptr;
}

uint32_t SessionMasterService::getEffectivePlayers(
    const FreeRideSession &session ) const {
    uint32_t numPending = 0u;
    for ( const auto &join : session.PendingJoins ) {
        bool bListed = join.first == session.OwnerUserID;
        for ( const auto &member : session.Members.Members ) {
            bListed |= member.UserID == join.first;
        }
        numPending += bListed ? 0u : 1u;
    }
    return uint32_t( session.Desc.NumPlayers ) + numPending;
}

uint32_t SessionMasterService::allocateGameID() {
    uint32_t gameID = 0u;
    do {
        gameID = random() & 0x7fffffffu;
    } while ( gameID == 0u || sessions.count( gameID ) != 0 );
    return gameID;
}

SessionMasterService::FreeRideSession *
SessionMasterService::matchSession( const CreateOrJoinFreeRideRequest &request,
                                    const uint32_t requesterID,
                                    const edNetAddress &requesterAddress ) {
    const edNetSessionFreeRide &wanted = request.Session;

    FreeRideSession *pBest = nullptr;
    uint32_t bestPlayers = 0u;
    for ( auto &entry : sessions ) {
        FreeRideSession &session = entry.second;
        const uint32_t numPlayers = getEffectivePlayers( session );
        if ( entry.first == wanted.GameID ||
             session.OwnerUserID == requesterID ||
             session.OwnerAddress == requesterAddress ||
             request.BlackList.contains( entry.first ) ||
             numPlayers >= session.Desc.MaxPlayers ||
             strcmp( session.Desc.Protocol, wanted.Protocol ) != 0 ||
             strcmp( session.Desc.Version, wanted.Version ) != 0 ) {
            OTDU_LOG_DEBUG( "Freeride session %u not eligible for user %u\n",
                            entry.first, requesterID );
            continue;
        }

        if ( !session.Desc.overlaps( wanted.BBox ) ) {
            OTDU_LOG_DEBUG( "Freeride session %u not near the request "
                            "([%.0f %.0f %.0f %.0f] vs [%.0f %.0f %.0f "
                            "%.0f])\n",
                            entry.first, session.Desc.BBox[0],
                            session.Desc.BBox[1], session.Desc.BBox[2],
                            session.Desc.BBox[3], wanted.BBox[0],
                            wanted.BBox[1], wanted.BBox[2], wanted.BBox[3] );
            continue;
        }
        if ( pBest == nullptr || numPlayers > bestPlayers ) {
            pBest = &session;
            bestPlayers = numPlayers;
        }
    }
    return pBest;
}

void SessionMasterService::send( ClientSession &session,
                                 const edNetAddress &endpoint,
                                 const edStore &message ) {
    actions.sendUnreliable( session, endpoint, message );
}

void SessionMasterService::sendCreateOrJoinReply(
    RPCCall &call, const uint8_t errorCode, const FreeRideSession *pSession ) {
    CreateOrJoinFreeRideReply reply;
    reply.ErrorCode = errorCode;
    reply.bHasSession = pSession != nullptr;
    if ( pSession != nullptr ) {
        reply.Session = pSession->Desc;
    }

    edStore message;
    reply.write( message );
    send( call.Session, call.Endpoint, message );
}

void SessionMasterService::sendNotify( RPCCall &call,
                                       const uint32_t gameID,
                                       const uint8_t code,
                                       const edNetAddress &address ) {
    NotifyEvent notify;
    notify.GameID = gameID;
    notify.Code = code;
    notify.Address = address;

    edStore message;
    notify.write( message );
    send( call.Session, call.Endpoint, message );
}

void SessionMasterService::scheduleNatForward(
    const edNetAddress &clientAddress,
    const uint32_t gameID,
    const uint32_t peerUserID,
    const edNetAddress &peerAddress ) {
    RequestNatForwardEvent event;
    event.GameID = gameID;
    event.UserID = peerUserID;
    event.Address = peerAddress;
    edStore message;
    event.write( message );

    const uint64_t now = server.getTimeMs();
    for ( uint32_t i = 0; i < kNatForwardCopies; i++ ) {
        ScheduledSend &entry = scheduledSends.emplace_back();
        entry.ClientAddress = clientAddress;
        entry.Payload.assign( message.getBuffer(),
                              message.getBuffer() + message.getWrittenSize() );
        entry.DueMs = now + i * kNatForwardIntervalMs;
    }
}

void SessionMasterService::addJoiner( FreeRideSession &session,
                                      ClientSession &joiner,
                                      const uint32_t joinerID ) {
    session.PendingJoins[joinerID] = server.getTimeMs() + kPendingJoinMs;

    scheduleNatForward( joiner.Address, session.Desc.GameID,
                        session.OwnerUserID, session.OwnerAddress );
    scheduleNatForward( session.OwnerAddress, session.Desc.GameID, joinerID,
                        joiner.Address );
}

bool SessionMasterService::onCreateOrJoinFreeRide( RPCCall &call ) {
    CreateOrJoinFreeRideRequest request;
    if ( !request.parse( call.Request ) ) {
        OTDU_LOG_WARN( "Malformed r_createorjoin_freeride_ex from session "
                       "%08X\n",
                       call.Session.SessionID );
        sendCreateOrJoinReply( call, COJ_Failed, nullptr );
        return false;
    }

    const uint32_t requesterID = GetRequesterID(
        call.Session, request.Session.ID,
        request.bHasExtraInfos ? request.ExtraInfos.LocalUserID : 0u );
    const uint64_t now = server.getTimeMs();

    auto previous = lastAnswers.find( requesterID );
    if ( previous != lastAnswers.end() &&
         now - previous->second.TimeMs <= kAnswerReuseMs ) {
        const FreeRideSession *pSession =
            findSession( previous->second.GameID );
        if ( pSession != nullptr ) {
            sendCreateOrJoinReply( call, previous->second.ErrorCode, pSession );
            return false;
        }
    }

    FreeRideSession *pSession =
        matchSession( request, requesterID, call.Session.Address );
    uint8_t errorCode = COJ_Joined;
    if ( pSession == nullptr ) {
        for ( auto &entry : sessions ) {
            FreeRideSession &owned = entry.second;
            if ( owned.OwnerUserID == requesterID ) {
                const uint32_t gameID = owned.Desc.GameID;
                owned.Desc = request.Session;
                owned.Desc.GameID = gameID;
                owned.Desc.HostAddress = call.Session.Address;
                owned.Desc.MaxPlayers = kFreeRideMaxPlayers;
                owned.Desc.NumPlayers =
                    Max( owned.Desc.NumPlayers, uint8_t( 1 ) );
                owned.OwnerAddress = call.Session.Address;
                owned.LastUpdateMs = now;
                pSession = &owned;
                errorCode = COJ_Created;
                OTDU_LOG_INFO(
                    "Freeride session %u kept by its lone owner %u\n", gameID,
                    requesterID );
                break;
            }
        }
    }
    if ( pSession == nullptr ) {
        const uint32_t gameID = allocateGameID();
        pSession = &sessions[gameID];
        pSession->Desc = request.Session;
        pSession->Desc.GameID = gameID;
        pSession->Desc.HostAddress = call.Session.Address;
        pSession->Desc.MaxPlayers = kFreeRideMaxPlayers;
        pSession->Desc.NumPlayers =
            Max( pSession->Desc.NumPlayers, uint8_t( 1 ) );
        pSession->OwnerUserID = requesterID;
        pSession->OwnerAddress = call.Session.Address;
        pSession->LastUpdateMs = now;
        errorCode = COJ_Created;

        edNetGamespyKeys keys;
        if ( !pSession->Desc.getKeys( keys ) ) {
            OTDU_LOG_WARN( "Freeride session %u: the owner's keys do not "
                           "parse as CExtendedInfoGamespy (joins will "
                           "abort)\n",
                           gameID );
        }
        OTDU_LOG_INFO( "Freeride session %u created by user %u (%s, '%s' / "
                       "'%s')\n",
                       gameID, requesterID,
                       call.Session.Address.toString().c_str(),
                       pSession->Desc.Protocol, pSession->Desc.Version );
    } else if ( errorCode == COJ_Joined ) {
        addJoiner( *pSession, call.Session, requesterID );
        OTDU_LOG_INFO( "User %u (%s) joins freeride session %u (owner %u, %u "
                       "players)\n",
                       requesterID, call.Session.Address.toString().c_str(),
                       pSession->Desc.GameID, pSession->OwnerUserID,
                       getEffectivePlayers( *pSession ) );
    }

    LastAnswer &answer = lastAnswers[requesterID];
    answer.GameID = pSession->Desc.GameID;
    answer.ErrorCode = errorCode;
    answer.TimeMs = now;

    sendCreateOrJoinReply( call, errorCode, pSession );
    return false;
}

bool SessionMasterService::onUpdateFreeRide( RPCCall &call ) {
    UpdateFreeRideRequest request;
    if ( !request.parse( call.Request ) ) {
        OTDU_LOG_WARN( "Malformed r_update_freeride from session %08X\n",
                       call.Session.SessionID );
        return false;
    }

    const edNetSessionFreeRide &update = request.Session;
    const edNetAddress &sender = call.Session.Address;
    FreeRideSession *pSession = findSession( update.GameID );
    if ( pSession == nullptr ) {
        sendNotify( call, update.GameID, NC_SessionNotFound, edNetAddress() );
        return false;
    }

    const uint64_t now = server.getTimeMs();
    if ( sender != pSession->OwnerAddress ) {
        if ( now - pSession->LastUpdateMs < kOwnerWindowMs ) {
            sendNotify( call, update.GameID, NC_GameMasterIs,
                        pSession->OwnerAddress );
            return false;
        }

        OTDU_LOG_INFO( "Freeride session %u: GameMaster %s -> %s\n",
                       update.GameID, pSession->OwnerAddress.toString().c_str(),
                       sender.toString().c_str() );
        pSession->PreviousOwnerAddress = pSession->OwnerAddress;
        pSession->OwnerAddress = sender;
        pSession->OwnerUserID = GetRequesterID( call.Session, update.ID, 0u );
        pSession->OwnerConfirmUntilMs = now + kOwnerConfirmRepeatMs;
        sendNotify( call, update.GameID, NC_GameMasterAccepted,
                    pSession->PreviousOwnerAddress );
    } else if ( now < pSession->OwnerConfirmUntilMs ) {
        sendNotify( call, update.GameID, NC_GameMasterAccepted,
                    pSession->PreviousOwnerAddress );
    }

    edNetSessionFreeRide &desc = pSession->Desc;
    desc.ID = update.ID;
    desc.NumPlayers = update.NumPlayers;
    desc.Level = update.Level;
    memcpy( desc.BBox, update.BBox, sizeof( desc.BBox ) );
    memcpy( desc.Keys, update.Keys, sizeof( desc.Keys ) );
    desc.Extra = update.Extra;
    desc.HostAddress = sender;
    pSession->LastUpdateMs = now;

    pSession->Members.Members.clear();
    if ( !desc.Extra.empty() ) {
        std::vector<uint8_t> extra( desc.Extra );
        edStore store;
        store.bindExternalBuffer( extra.data(), uint32_t( extra.size() ) );
        if ( store.getStreamCRC() == edNetRPC::GameSessionExtraInfos() ) {
            pSession->Members.parse( store );
        }
    }
    for ( const auto &member : pSession->Members.Members ) {
        pSession->PendingJoins.erase( member.UserID );
    }
    return false;
}

bool SessionMasterService::onGetSessionInfos( RPCCall &call ) {
    GetSessionInfosRequest request;
    if ( !request.parse( call.Request ) ) {
        return false;
    }

    GetSessionInfosReply reply;
    FreeRideSession *pSession = findSession( request.GameID );
    if ( pSession != nullptr ) {
        reply.GameID = request.GameID;
        reply.bHasSession = true;
        reply.Session = pSession->Desc;
    }

    edStore message;
    reply.write( message );
    send( call.Session, call.Endpoint, message );

    const uint32_t requesterID = GetRequesterID( call.Session, 0ull, 0u );
    if ( pSession != nullptr && requesterID != pSession->OwnerUserID &&
         call.Session.Address != pSession->OwnerAddress ) {
        addJoiner( *pSession, call.Session, requesterID );
    }
    return false;
}

bool SessionMasterService::onUpdatePlayerInfos( RPCCall &call ) {
    const uint32_t gameID = call.Request.readUInteger();
    const uint8_t clientIndex = call.Request.readByte();
    uint8_t buffer[edNetSocket::kMaxDatagramSize];
    edStore object;
    object.bindExternalBuffer( buffer, sizeof( buffer ) );
    edNetCreateOrJoinExtraInfos infos;
    if ( !call.Request.popObjectNoAlloc( object ) || !infos.parse( object ) ) {
        return false;
    }

    FreeRideSession *pSession = findSession( gameID );
    if ( pSession == nullptr ) {
        return false;
    }
    const uint32_t userID =
        GetRequesterID( call.Session, 0ull, infos.LocalUserID );
    edNetGameSessionExtraInfos::Member *pMember = nullptr;
    for ( auto &member : pSession->Members.Members ) {
        if ( member.UserID == userID ) {
            pMember = &member;
            break;
        }
    }
    if ( pMember == nullptr ) {
        pMember = &pSession->Members.Members.emplace_back();
        pMember->UserID = userID;
    }
    pMember->NatType = infos.NatType;
    pMember->ClientType = infos.ClientType;
    pMember->Language = infos.Language;
    pMember->DBCarID = infos.DBCarID;
    pMember->Level = infos.Level;
    OTDU_LOG_DEBUG( "Freeride session %u: player infos of user %u (slot %u, "
                    "car %u, level %u)\n",
                    gameID, userID, clientIndex, infos.DBCarID, infos.Level );
    return false;
}

bool SessionMasterService::onUpdateSpotDensity( RPCCall &call ) {
    // TODO: Lobby sessions density (a_sessiondensity RPC)
    UpdateSpotDensityEvent event;
    if ( event.parse( call.Request ) ) {
        OTDU_LOG_DEBUG( "Spot %llx: %u players\n",
                        (unsigned long long)event.SpotHashcode,
                        event.NumPlayers );
    }
    return false;
}

bool SessionMasterService::onSessionDensity( RPCCall &call ) {
    SessionDensityReply reply;
    edStore message;
    reply.write( message );
    send( call.Session, call.Endpoint, message );
    return false;
}
