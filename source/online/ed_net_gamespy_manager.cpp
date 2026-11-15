#include "shared.h"
#include "physics/vehicle/physics_vehicle.h"
#include "ed_net_gamespy_manager.h"

#include "core/ed_store.h"
#include "core/time.h"
#include "gs_online.h"
#include "online/net/ed_net_rpc.h"
#include "online/net/opentdu_rpc.h"
#include "p2p_game_service.h"

edNetGamespyManager *gpEdNetGamespyManager = nullptr; // DAT_010e75f0

static uint32_t GetTickCountMs() {
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

edNetGamespyManager::edNetGamespyManager()
    : state( S_Idle ),
      lastError( E_None ),
      loginMode( LM_Login ),
      gpState( GPS_Idle ),
      profileID( 0u ),
      bPollArmed( false ),
      bPollCreateArmed( false ),
      pollStartTicks( 0u ),
      bIdentityRequestSent( false ),
      connectGeneration( 0u ),
      nick{},
      password{},
      email{},
      cdKey{},
      sessionDesc(),
      sessionProgress( SPR_Idle ),
      sessionCounter( 0u ),
      hostedGameID( 0u ),
      hostedNumPlayers( 0u ),
      hostedGameState( 0u ),
      lastHeartbeatMs( 0u ),
      pendingJoinGameID( 0u ),
      joinedSession(),
      sessionResults() {
    // FUN_00867650
}

edNetGamespyManager::~edNetGamespyManager() {}

void edNetGamespyManager::initialize() {
    // FUN_00867330
    state = S_Idle;
    lastError = E_None;
    gpState = GPS_Idle;
}

void edNetGamespyManager::tick() {
    // FUN_00868450
    tickSessionHeartbeat();
    if ( state != S_ConnectRequested ) {
        return;
    }

    edNetProxy &proxy = gpCP2PGameService->getProxy();
    if ( proxy.getResult() == edNetProxy::R_Failed ) {
        profileID = 0u;
        gpState = GPS_LoggedIn;
        state = S_Connected;
        return;
    }

    if ( proxy.getResult() != edNetProxy::R_Connected ||
         bIdentityRequestSent ) {
        return;
    }
    bIdentityRequestSent = true;
    gpState = ( loginMode == LM_CreateAndLogin ) ? GPS_ConnectingNewUser
                                                 : GPS_Connecting;

    edStore request;
    request.updateCRC( edNetRPC::MessageID( OpenTDURPC::kIdentityLogin ) );
    request.writeString( nick );
    request.writeString( email );
    request.writeString( password );
    request.writeString( cdKey );
    request.writeByte( uint8_t( loginMode ) );

    const uint32_t generation = connectGeneration;
    gpCP2PGameService->getActionClient().callAction(
        proxy.getCoreAddress(), request,
        [this, generation]( const edNetActionClient::Reply &reply ) {
            if ( generation == connectGeneration ) {
                onIdentityReply( reply );
            }
        },
        GetTickCountMs(), 1500, 7 );
}

void edNetGamespyManager::onIdentityReply(
    const edNetActionClient::Reply &reply ) {
    const bool bCreate = ( loginMode == LM_CreateAndLogin );
    if ( reply.Result != edNetActionClient::CR_Success ||
         reply.pReply == nullptr ||
         reply.pReply->getStreamCRC() !=
             edNetRPC::MessageID( OpenTDURPC::kIdentityLoginReply ) ) {
        lastError = E_PeerConnectionFailed;
        state = S_Failed;
        return;
    }

    const uint8_t error = reply.pReply->readByte();
    const uint32_t newProfileID = reply.pReply->readUInteger();
    if ( error != E_None ) {
        lastError = eError( error );
        gpState = bCreate ? GPS_NewUserFailed : GPS_LoginFailed;
        state = S_Connected;
        return;
    }

    profileID = newProfileID;
    gpState = bCreate ? GPS_NewUserLoggedIn : GPS_LoggedIn;
    state = S_Connected;
    OTDU_LOG_INFO( "Logged in as '%s' (profile %u)\n", nick, profileID );
}

void edNetGamespyManager::disconnect() {
    // FUN_008663d0
    connectGeneration++;
    bIdentityRequestSent = false;
    state = S_Idle;
    gpState = GPS_Idle;
}

int32_t edNetGamespyManager::resetConnect() {
    // FUN_008664e0
    disconnect();
    bPollArmed = false;
    pollStartTicks = 0u;
    state = S_Idle;
    return 1;
}

int32_t edNetGamespyManager::resetConnectNewAccount() {
    // FUN_00866470
    disconnect();
    bPollCreateArmed = false;
    pollStartTicks = 0u;
    state = S_Idle;
    return 1;
}

bool edNetGamespyManager::startConnect() {
    // FUN_00635e80
    if ( !gpOnline->isORBConfigured() ) {
        lastError = E_ServiceUnavailable;
        state = S_AvailabilityFailed;
        return false;
    }

    lastError = E_None;
    gpState = GPS_ConnectPending;
    state = S_ConnectRequested;
    connectGeneration++;
    bIdentityRequestSent = false;

    gpOnline->startProxy();
    return true;
}

int32_t edNetGamespyManager::pollConnect() {
    // FUN_00867170
    if ( !bPollArmed ) {
        bPollArmed = true;

        if ( !gpOnline->isORBConfigured() ) {
            lastError = E_ServiceUnavailable;
            state = S_AvailabilityFailed;
            return kPollConnectFailed;
        }

        edNetAddress orbAddress;
        if ( !edNetAddress::Resolve( gpOnline->getORBAddress(), 0,
                                     orbAddress ) ) {
            return kPollConnectFailed;
        }

        pollStartTicks = GetTickCountMs();
        loginMode = LM_Login;
        return startConnect() ? kPollConnectPending : kPollConnectFailed;
    }

    if ( GetTickCountMs() > pollStartTicks + kConnectTimeoutMs ) {
        gpState = GPS_LoginFailed;
        return kPollConnectFailed;
    }

    switch ( state ) {
    case S_AvailabilityFailed:
    case S_Failed:
        return kPollConnectFailed;
    case S_Connected:
        if ( gpState == GPS_LoggedIn ) {
            OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE
            return kPollConnectOK;
        }
        return ( gpState == GPS_LoginFailed ) ? kPollConnectFailed
                                              : kPollConnectPending;
    default:
        return kPollConnectPending;
    }
}

int32_t edNetGamespyManager::pollConnectCreateAccount() {
    // FUN_00867020
    if ( !bPollCreateArmed ) {
        bPollCreateArmed = true;
        pollStartTicks = GetTickCountMs();
        loginMode = LM_Login;
        return startConnect() ? kPollCreatePending : kPollCreateFailed;
    }

    if ( GetTickCountMs() > pollStartTicks + kConnectTimeoutMs ) {
        gpState = GPS_LoginFailed;
        return kPollCreateFailed;
    }

    switch ( state ) {
    case S_AvailabilityFailed:
    case S_Failed:
        return kPollCreateFailed;
    case S_Connected:
        switch ( gpState ) {
        case GPS_LoggedIn:
        case GPS_Created:
        case GPS_NewUserLoggedIn:
            gpState = GPS_LoggedIn;
            OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (presence_set( 1 ))
            return kPollCreateOK;
        case GPS_LoginFailed:
        case GPS_CreateFailed:
            // Login refused: create account and login
            resetConnectNewAccount();
            bPollCreateArmed = true;
            pollStartTicks = GetTickCountMs();
            loginMode = LM_CreateAndLogin;
            if ( !startConnect() ) {
                gpState = GPS_LoginFailed;
                return kPollCreateFailed;
            }
            return kPollCreatePending;
        case GPS_NewUserFailed:
            gpState = GPS_LoginFailed;
            return kPollCreateFailed;
        default:
            break;
        }
        break;
    default:
        break;
    }
    return kPollCreatePending;
}

void edNetGamespyManager::setNick( const char *pNick ) {
    // FUN_0042dd40
    strncpy( nick, pNick, sizeof( nick ) - 1 );
}

void edNetGamespyManager::setEmail( const char *pEmail ) {
    // FUN_0042dd20
    strncpy( email, pEmail, sizeof( email ) - 1 );
}

void edNetGamespyManager::setPassword( const char *pPassword ) {
    // FUN_0042dd00
    strncpy( password, pPassword, sizeof( password ) - 1 );
}

void edNetGamespyManager::setCDKey( const char *pCDKey ) {
    // FUN_0042dce0
    strncpy( cdKey, pCDKey, sizeof( cdKey ) - 1 );
}

void edNetGamespyManager::denyFriendRequest() {
    // FUN_00866040
    OTDU_UNIMPLEMENTED;
}

void edNetGamespyManager::acceptFriendRequest() {
    // FUN_00866080
    OTDU_UNIMPLEMENTED;
}

static constexpr uint32_t kSessionRequestIntervalMs = 500u;
static constexpr uint32_t kSessionRequestRetries = 10u;

static bool SendSessionRequest( const edStore &message ) {
    return gpCP2PGameService->callGameMaster(
        message, kSessionRequestIntervalMs, kSessionRequestRetries );
}

bool edNetGamespyManager::createSessionMultiChallenge(
    const edNetSessionTDU &desc ) {
    // FUN_00866bb0 / FUN_008666f0
    if ( !gpOnline->isLoggedIn() ) {
        OTDU_LOG_DEBUG( "edNetGamespyManager::CreateSessionMultiChallenge() "
                        "FAILED : Not connected\n" );
        return false;
    }
    deleteSessionMultiChallenge();

    sessionDesc = desc;
    sessionDesc.GameID =
        ( GetLocalUserID() & 0xffffffu ) | ( ++sessionCounter << 24 );
    sessionDesc.bHardcore = gbSimuModeEnabled; // QR2 "Hardcore" key
    edNetSessionMaster::CreateRequest request;
    request.Session = sessionDesc;
    edStore message;
    request.write( message );
    sessionProgress = SPR_Creating;
    return SendSessionRequest( message );
}

bool edNetGamespyManager::enumerateSessionsMultiChallenge(
    const edNetChallengeSearchFilter &filter, const uint32_t maxResults ) {
    // FUN_00867e00
    if ( !gpOnline->isLoggedIn() ) {
        return false;
    }
    edNetSessionMaster::SearchRequest request;
    request.Filter = filter;
    request.MaxResults = maxResults;
    edStore message;
    request.write( message );
    sessionResults.clear();
    sessionProgress = SPR_Enumerating;
    return SendSessionRequest( message );
}

bool edNetGamespyManager::joinSessionMultiChallenge( const uint32_t gameID,
                                                     const char *pPassword ) {
    // FUN_00866650
    if ( !gpOnline->isLoggedIn() ) {
        return false;
    }
    deleteSessionMultiChallenge();

    edNetSessionMaster::JoinFreeRequest request;
    strncpy( request.Client.Nickname, gpOnline->getUsername(),
             edNetSessionClientDesc::kNicknameLength );
    request.Session.GameID = gameID;
    if ( pPassword != nullptr ) {
        strncpy( request.Session.Password, pPassword,
                 edNetSessionTDU::kPasswordLength );
    }
    edStore message;
    request.write( message );
    pendingJoinGameID = gameID;
    sessionProgress = SPR_Joining;
    return SendSessionRequest( message );
}

void edNetGamespyManager::deleteSessionMultiChallenge() {
    // FUN_00632ea0
    if ( hostedGameID == 0u ) {
        return;
    }
    edNetSessionMaster::DeleteRequest request;
    request.GameID = hostedGameID;
    edStore message;
    request.write( message );
    SendSessionRequest( message );
    hostedGameID = 0u;
}

void edNetGamespyManager::updateSessionInfo( const uint16_t numPlayers,
                                             const uint32_t gameState ) {
    if ( hostedGameID == 0u ) {
        return;
    }
    hostedNumPlayers = numPlayers;
    hostedGameState = gameState;
    edNetSessionMaster::UpdateRequest request;
    request.GameID = hostedGameID;
    request.NumPlayers = numPlayers;
    request.GameState = gameState;
    edStore message;
    request.write( message );
    SendSessionRequest( message );
    lastHeartbeatMs = GetTickCountMs();
}

bool edNetGamespyManager::reportSessionRules() {
    // FUN_00866180
    sessionDesc.DrivingRules =
        int32_t( ( ( uint32_t( sessionDesc.bOffroad ) |
                     ( uint32_t( sessionDesc.bSetting0x2c5 ) << 8 ) )
                   << 16 ) |
                 uint32_t( sessionDesc.DrivingAids ) );

    if ( hostedGameID == 0u ) {
        return false;
    }
    edNetSessionMaster::UpdateRequest request;
    request.GameID = hostedGameID;
    request.NumPlayers = hostedNumPlayers;
    request.GameState = hostedGameState;
    request.bHasRules = true;
    request.Collisions = sessionDesc.Collisions;
    request.DrivingAids = sessionDesc.DrivingAids;
    request.DrivingRules = sessionDesc.DrivingRules;
    request.bOffroad = sessionDesc.bOffroad;
    request.bSetting0x2c5 = sessionDesc.bSetting0x2c5;
    edStore message;
    request.write( message );
    return SendSessionRequest( message );
}

bool edNetGamespyManager::reportSessionSpot() {
    // FUN_00866140
    if ( hostedGameID == 0u ) {
        return false;
    }
    edNetSessionMaster::UpdateRequest request;
    request.GameID = hostedGameID;
    request.NumPlayers = hostedNumPlayers;
    request.GameState = hostedGameState;
    request.bHasSpot = true;
    request.SpotHashcode = sessionDesc.SpotHashcode;
    request.Theme = sessionDesc.Theme;
    edStore message;
    request.write( message );
    return SendSessionRequest( message );
}

void edNetGamespyManager::tickSessionHeartbeat() {
    if ( hostedGameID == 0u ||
         GetTickCountMs() < lastHeartbeatMs + kSessionHeartbeatMs ) {
        return;
    }
    const int32_t numPlayers = gpCP2PGameService->getSessionPlayerCount();
    updateSessionInfo( uint16_t( numPlayers > 0 ? numPlayers : 1 ),
                       hostedGameState );
}

bool edNetGamespyManager::onSessionMasterAction( edStore &message ) {
    const uint16_t messageID = message.getStreamCRC();
    if ( messageID == edNetRPC::ACreate() ) {
        edNetSessionMaster::CreateReply reply;
        if ( !reply.parse( message ) || sessionProgress != SPR_Creating ) {
            return true;
        }
        if ( reply.ErrorCode == edNetSessionMaster::CE_OK &&
             reply.GameID == sessionDesc.GameID ) {
            if ( reply.bHasSession ) {
                sessionDesc.HostAddress = reply.Session.HostAddress;
            }
            hostedGameID = reply.GameID;
            hostedNumPlayers = sessionDesc.NumPlayers;
            hostedGameState = sessionDesc.GameState;
            lastHeartbeatMs = GetTickCountMs();
            sessionProgress = SPR_Created;
        } else {
            sessionProgress = SPR_Failed;
        }
        OTDU_LOG_DEBUG( "a_Create: error %u, game %u\n", reply.ErrorCode,
                        reply.GameID );
        return true;
    }
    if ( messageID == edNetRPC::ASearch() ) {
        edNetSessionMaster::SearchReply reply;
        if ( sessionProgress != SPR_Enumerating ) {
            return true;
        }
        if ( reply.parse( message ) ) {
            sessionResults = reply.Rows;
            sessionProgress = SPR_Enumerated;
        } else {
            sessionProgress = SPR_Failed;
        }
        OTDU_LOG_DEBUG( "a_Search: %zu row(s)\n", sessionResults.size() );
        return true;
    }
    if ( messageID == edNetRPC::AJoinFree() ) {
        edNetSessionMaster::JoinFreeReply reply;
        if ( !reply.parse( message ) || sessionProgress != SPR_Joining ||
             reply.GameID != pendingJoinGameID ) {
            return true;
        }
        if ( reply.ErrorCode == edNetSessionMaster::CE_OK &&
             reply.bHasSession ) {
            joinedSession = reply.Session;
            sessionProgress = SPR_Joined;
        } else {
            sessionProgress = SPR_Failed;
        }
        OTDU_LOG_DEBUG( "a_JoinFree: error %u, game %u\n", reply.ErrorCode,
                        reply.GameID );
        return true;
    }
    return false;
}
