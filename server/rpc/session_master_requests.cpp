#include "shared.h"
#include "session_master_requests.h"

#include <algorithm>

#include "online/net/ed_net_spot_table.h"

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
    std::vector<uint64_t> spotHashcodes;
    const std::string &spotTablePath = server.getConfig().SpotTablePath;
    if ( edNetSpotTable::Read( spotTablePath.c_str(), spotHashcodes ) ) {
        numTableSpots = int32_t( spotHashcodes.size() );
        for ( int32_t i = 0; i < numTableSpots; i++ ) {
            spotIndices[spotHashcodes[i]] = i;
        }
        OTDU_LOG_ALWAYS( "Spot table: %d world spot(s) from '%s'\n",
                         numTableSpots, spotTablePath.c_str() );
    } else {
        OTDU_LOG_ALWAYS( "Spot table '%s' not found: the map shows no online "
                         "games (run opentdu_assetExtractor, or pass "
                         "-spot_table <path>)\n",
                         spotTablePath.c_str() );
    }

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
    actions.registerRPC( edNetRPC::RCreate(), "SessionMaster::r_Create",
                         [this]( RPCCall &call ) { return onCreate( call ); } );
    actions.registerRPC( edNetRPC::RSearchEx(),
                         "OpenTDU::SessionMaster::r_search_ex",
                         [this]( RPCCall &call ) { return onSearch( call ); } );
    actions.registerRPC(
        edNetRPC::RJoinFree(), "SessionMaster::r_JoinFree",
        [this]( RPCCall &call ) { return onJoinFree( call ); } );
    actions.registerRPC( edNetRPC::RUpdate(), "SessionMaster::r_update",
                         [this]( RPCCall &call ) { return onUpdate( call ); } );
    actions.registerRPC( edNetRPC::RDelete(), "SessionMaster::r_Delete",
                         [this]( RPCCall &call ) { return onDelete( call ); } );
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
    for ( auto it = challenges.begin(); it != challenges.end(); ) {
        if ( now - it->second.LastUpdateMs > kSessionTimeoutMs ) {
            OTDU_LOG_INFO( "Challenge session %u removed (no update for %llu "
                           "ms)\n",
                           it->first, now - it->second.LastUpdateMs );
            it = challenges.erase( it );
            continue;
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

uint8_t SessionMasterService::getFreeRideMaxPlayers() const {
    return ( server.getConfig().RelayMode != 0 ) ? kRelayedFreeRideMaxPlayers
                                                 : kFreeRideMaxPlayers;
}

void SessionMasterService::onClientClosed( const ClientSession &client ) {
    // OpenTDU: retail never had to handle a host process restarting on the
    // same account; a stale record kept matching joiners to a dead host.
    for ( auto &entry : sessions ) {
        FreeRideSession &session = entry.second;
        if ( client.AccountID != 0u ) {
            session.PendingJoins.erase( client.AccountID );
        }
        if ( session.OwnerSessionID != client.SessionID ||
             !session.OwnerAddress.isValid() ) {
            continue;
        }
        OTDU_LOG_INFO( "Freeride session %u: owner %u (%s) left, waiting for "
                       "a new GameMaster\n",
                       entry.first, session.OwnerUserID,
                       session.OwnerAddress.toString().c_str() );
        session.PreviousOwnerAddress = session.OwnerAddress;
        session.OwnerAddress = edNetAddress();
        session.OwnerUserID = 0u;
        session.OwnerSessionID = 0u;
    }
    for ( auto it = challenges.begin(); it != challenges.end(); ) {
        const ChallengeSession &challenge = it->second;
        if ( client.AccountID != 0u &&
             challenge.OwnerUserID == client.AccountID &&
             challenge.OwnerAddress == client.Address ) {
            OTDU_LOG_INFO( "Challenge session %u removed (host left)\n",
                           it->first );
            it = challenges.erase( it );
        } else {
            ++it;
        }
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
             !session.OwnerAddress.isValid() ||
             server.getTimeMs() - session.LastUpdateMs > kMatchableUpdateMs ||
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
    // Relayed peers never talk directly: no punch needed.
    if ( server.getConfig().RelayMode == 1 ) {
        return;
    }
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
    if ( request.bHasExtraInfos ) {
        const uint32_t numFriends = uint32_t(
            std::count_if( std::begin( request.ExtraInfos.FriendIDs ),
                           std::end( request.ExtraInfos.FriendIDs ),
                           []( const uint32_t id ) { return id != 0u; } ) );
        OTDU_LOG_DEBUG( "r_createorjoin_freeride_ex from user %u: %u friend "
                        "id(s)\n",
                        requesterID, numFriends );
    }

    auto previous = lastAnswers.find( requesterID );
    if ( previous != lastAnswers.end() &&
         now - previous->second.TimeMs <= kAnswerReuseMs ) {
        const FreeRideSession *pSession =
            findSession( previous->second.GameID );
        // GMClub sends CLUB_<team> versions: a free ride answer is not one
        if ( pSession != nullptr &&
             isSameSessionKind( pSession->Desc, request.Session ) ) {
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
            if ( owned.OwnerUserID == requesterID &&
                 owned.OwnerSessionID == call.Session.SessionID &&
                 isSameSessionKind( owned.Desc, request.Session ) ) {
                const uint32_t gameID = owned.Desc.GameID;
                owned.Desc = request.Session;
                owned.Desc.GameID = gameID;
                owned.Desc.HostAddress = call.Session.Address;
                owned.Desc.MaxPlayers = getFreeRideMaxPlayers();
                owned.Desc.NumPlayers =
                    Max( owned.Desc.NumPlayers, uint8_t( 1 ) );
                owned.OwnerAddress = call.Session.Address;
                owned.LastUpdateMs = now;
                owned.Members.Members.clear();
                owned.PendingJoins.clear();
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
        pSession->Desc.MaxPlayers = getFreeRideMaxPlayers();
        pSession->Desc.NumPlayers =
            Max( pSession->Desc.NumPlayers, uint8_t( 1 ) );
        pSession->OwnerUserID = requesterID;
        pSession->OwnerAddress = call.Session.Address;
        pSession->OwnerSessionID = call.Session.SessionID;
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
        if ( pSession->OwnerAddress.isValid() &&
             now - pSession->LastUpdateMs < kOwnerWindowMs ) {
            sendNotify( call, update.GameID, NC_GameMasterIs,
                        pSession->OwnerAddress );
            return false;
        }

        OTDU_LOG_INFO( "Freeride session %u: GameMaster %s -> %s\n",
                       update.GameID, pSession->OwnerAddress.toString().c_str(),
                       sender.toString().c_str() );
        if ( pSession->OwnerAddress.isValid() ) {
            pSession->PreviousOwnerAddress = pSession->OwnerAddress;
        }
        pSession->OwnerAddress = sender;
        pSession->OwnerUserID = GetRequesterID( call.Session, update.ID, 0u );
        pSession->OwnerSessionID = call.Session.SessionID;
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
    // OpenTDU: retail built the density from the e_update_spotdensity_by_id
    // reports; the challenge table already holds every listed game. Buffer
    // value = games on the spot scaled to MaxGames (the client reads it back
    // as density * MaxGames / 255, so round up).
    SessionDensityReply reply;
    if ( numTableSpots > 0 ) {
        std::vector<int32_t> counts( size_t( numTableSpots ), 0 );
        for ( const auto &entry : challenges ) {
            auto it = spotIndices.find( entry.second.Desc.SpotHashcode );
            if ( it != spotIndices.end() ) {
                reply.MaxGames =
                    std::max( reply.MaxGames, ++counts[it->second] );
            }
        }
        if ( reply.MaxGames > 0 ) {
            reply.NumSpots = std::min(
                numTableSpots, int32_t( SessionDensityReply::kMaxBufferSize ) );
            reply.Buffer.resize( size_t( reply.NumSpots ) );
            for ( int32_t i = 0; i < reply.NumSpots; i++ ) {
                reply.Buffer[i] = uint8_t(
                    std::min( 255, ( counts[i] * 255 + reply.MaxGames - 1 ) /
                                       reply.MaxGames ) );
            }
        }
    }
    edStore message;
    reply.write( message );
    send( call.Session, call.Endpoint, message );
    return false;
}

static edNetSessionTDU PublicDesc( const edNetSessionTDU &desc ) {
    edNetSessionTDU copy = desc;
    memset( copy.Password, 0, sizeof( copy.Password ) );
    return copy;
}

SessionMasterService::ChallengeSession *
SessionMasterService::findOwnedChallenge( RPCCall &call,
                                          const uint32_t gameID ) {
    auto it = challenges.find( gameID );
    if ( it == challenges.end() ) {
        return nullptr;
    }
    const uint32_t requesterID = GetRequesterID( call.Session, 0ull, 0u );
    ChallengeSession &challenge = it->second;
    if ( challenge.OwnerAddress != call.Session.Address &&
         ( requesterID == 0u || challenge.OwnerUserID != requesterID ) ) {
        return nullptr;
    }
    return &challenge;
}

bool SessionMasterService::onCreate( RPCCall &call ) {
    CreateRequest request;
    if ( !request.parse( call.Request ) ) {
        OTDU_LOG_WARN( "Malformed r_Create from session %u\n",
                       call.Session.SessionID );
        return true;
    }

    CreateReply reply;
    const uint32_t gameID = request.Session.GameID;
    const uint32_t requesterID = GetRequesterID( call.Session, 0ull, 0u );
    auto it = challenges.find( gameID );
    if ( gameID == 0u || ( it != challenges.end() &&
                           it->second.OwnerAddress != call.Session.Address ) ) {
        reply.ErrorCode = CE_Duplicate;
        reply.GameID = gameID;
        OTDU_LOG_INFO( "r_Create %u refused (duplicate id) for %s\n", gameID,
                       call.Session.Address.toString().c_str() );
    } else {
        ChallengeSession &challenge = challenges[gameID];
        challenge.Desc = request.Session;
        challenge.Desc.HostAddress = call.Session.Address;
        challenge.Desc.NumPlayers =
            std::max<uint8_t>( challenge.Desc.NumPlayers, 1u );
        challenge.OwnerUserID = requesterID;
        challenge.OwnerAddress = call.Session.Address;
        challenge.LastUpdateMs = server.getTimeMs();
        challenge.Members.clear();
        challenge.Members.emplace_back( requesterID, request.Session.HostName );
        reply.ErrorCode = CE_OK;
        reply.GameID = gameID;
        reply.bHasSession = true;
        reply.Session = challenge.Desc;
        OTDU_LOG_INFO(
            "Challenge session %u created by %s (user %u) on spot "
            "%016llx, max %u, mode %u%s\n",
            gameID, call.Session.Address.toString().c_str(), requesterID,
            static_cast<unsigned long long>( challenge.Desc.SpotHashcode ),
            challenge.Desc.MaxPlayers, challenge.Desc.RaceMode,
            challenge.Desc.bPrivate ? " private" : "" );
    }

    edStore message;
    reply.write( message );
    send( call.Session, call.Endpoint, message );
    return true;
}

bool SessionMasterService::onSearch( RPCCall &call ) {
    SearchRequest request;
    if ( !request.parse( call.Request ) ) {
        OTDU_LOG_WARN( "Malformed r_search_ex from session %u\n",
                       call.Session.SessionID );
        return true;
    }

    const uint32_t maxResults = std::min( std::max( request.MaxResults, 1u ),
                                          SearchReply::kMaxResults );
    SearchReply reply;
    for ( const auto &entry : challenges ) {
        const ChallengeSession &challenge = entry.second;
        if ( reply.Rows.size() >= maxResults ||
             !request.Filter.matches( challenge.Desc ) ) {
            continue;
        }
        SearchReply::Row &row = reply.Rows.emplace_back();
        row.Session = PublicDesc( challenge.Desc );
        for ( const auto &member : challenge.Members ) {
            if ( row.Members.size() < SearchReply::kMaxMembers ) {
                row.Members.push_back( member.second );
            }
        }
    }
    OTDU_LOG_DEBUG( "r_search_ex from %s: %zu row(s)\n",
                    call.Session.Address.toString().c_str(),
                    reply.Rows.size() );

    edStore message;
    reply.write( message );
    send( call.Session, call.Endpoint, message );
    return true;
}

bool SessionMasterService::onJoinFree( RPCCall &call ) {
    JoinFreeRequest request;
    if ( !request.parse( call.Request ) ) {
        OTDU_LOG_WARN( "Malformed r_JoinFree from session %u\n",
                       call.Session.SessionID );
        return true;
    }

    JoinFreeReply reply;
    reply.GameID = request.Session.GameID;
    auto it = challenges.find( request.Session.GameID );
    const uint32_t requesterID = GetRequesterID( call.Session, 0ull, 0u );
    if ( it == challenges.end() ||
         request.BlackList.contains( request.Session.GameID ) ) {
        reply.ErrorCode = CE_NotFound;
    } else if ( it->second.Desc.bPrivate &&
                strcmp( it->second.Desc.Password, request.Session.Password ) !=
                    0 ) {
        reply.ErrorCode = CE_BadPassword;
    } else if ( it->second.Desc.NumPlayers >= it->second.Desc.MaxPlayers ) {
        reply.ErrorCode = CE_Full;
    } else {
        ChallengeSession &challenge = it->second;
        bool bListed = false;
        for ( const auto &member : challenge.Members ) {
            bListed |= member.first == requesterID;
        }
        if ( !bListed ) {
            challenge.Members.emplace_back( requesterID,
                                            request.Client.Nickname );
        }
        reply.ErrorCode = CE_OK;
        reply.bHasSession = true;
        reply.Session = PublicDesc( challenge.Desc );
        scheduleNatForward( call.Session.Address, challenge.Desc.GameID,
                            challenge.OwnerUserID, challenge.OwnerAddress );
        scheduleNatForward( challenge.OwnerAddress, challenge.Desc.GameID,
                            requesterID, call.Session.Address );
    }
    OTDU_LOG_INFO(
        "r_JoinFree %u from %s (user %u): error %u\n", request.Session.GameID,
        call.Session.Address.toString().c_str(), requesterID, reply.ErrorCode );

    edStore message;
    reply.write( message );
    send( call.Session, call.Endpoint, message );
    return true;
}

bool SessionMasterService::onUpdate( RPCCall &call ) {
    UpdateRequest request;
    if ( !request.parse( call.Request ) ) {
        return true;
    }
    ChallengeSession *pChallenge = findOwnedChallenge( call, request.GameID );
    if ( pChallenge == nullptr ) {
        OTDU_LOG_DEBUG( "r_update %u from %s ignored (not the owner)\n",
                        request.GameID,
                        call.Session.Address.toString().c_str() );
        return true;
    }
    pChallenge->Desc.NumPlayers = uint8_t(
        std::min<uint16_t>( request.NumPlayers, pChallenge->Desc.MaxPlayers ) );
    pChallenge->Desc.GameState = uint8_t( request.GameState );
    if ( request.bHasRules ) {
        pChallenge->Desc.Collisions = request.Collisions;
        pChallenge->Desc.DrivingAids = request.DrivingAids;
        pChallenge->Desc.DrivingRules = request.DrivingRules;
        pChallenge->Desc.bOffroad = request.bOffroad;
        pChallenge->Desc.bSetting0x2c5 = request.bSetting0x2c5;
    }
    if ( request.bHasSpot ) {
        pChallenge->Desc.SpotHashcode = request.SpotHashcode;
        pChallenge->Desc.Theme = request.Theme;
    }
    if ( request.bHasClubStatus ) {
        pChallenge->Desc.ClubReservation = request.ClubStatus;
    }
    pChallenge->LastUpdateMs = server.getTimeMs();
    return true;
}

bool SessionMasterService::isSameSessionKind(
    const edNetSessionFreeRide &session, const edNetSessionFreeRide &wanted ) {
    return strcmp( session.Protocol, wanted.Protocol ) == 0 &&
           strcmp( session.Version, wanted.Version ) == 0;
}

bool SessionMasterService::onDelete( RPCCall &call ) {
    DeleteRequest request;
    if ( !request.parse( call.Request ) ) {
        return true;
    }
    if ( findOwnedChallenge( call, request.GameID ) != nullptr ) {
        challenges.erase( request.GameID );
        OTDU_LOG_INFO( "Challenge session %u deleted by its owner\n",
                       request.GameID );
        return true;
    }
    // GMClub pause (FUN_00868810) deletes its club session when alone
    auto owned = sessions.find( request.GameID );
    if ( owned != sessions.end() &&
         owned->second.OwnerSessionID == call.Session.SessionID ) {
        OTDU_LOG_INFO( "Freeride session %u ('%s') deleted by its owner\n",
                       request.GameID, owned->second.Desc.Version );
        sessions.erase( owned );
    }
    return true;
}
