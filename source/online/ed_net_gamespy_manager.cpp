#include "shared.h"
#include "physics/vehicle/physics_vehicle.h"
#include "ed_net_gamespy_manager.h"

#include "core/arg_parser.h"
#include "core/ed_store.h"
#include "core/time.h"
#include "database/gs_database.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/mng_flash_localize.h"
#include "flash/modal_message_box.h"
#include "flash/movie_player.h"
#include "gs_online.h"
#include "online/net/ed_net_rpc.h"
#include "online/net/opentdu_rpc.h"
#include "p2p_game_service.h"
#include "player_data/gs_playerdata.h"
#include "player_data/local_player_data.h"

edNetGamespyManager *gpEdNetGamespyManager = nullptr; // DAT_010e75f0

#ifdef OTDU_DEVBUILD
// -p2p_friend_accept: answer every friend request popup with "accept"
static bool gbDebugFriendAutoAccept = false;
static CmdLineArg CmdLineArgP2PFriendAccept( "p2p_friend_accept",
                                             []( const char *pArg ) {
                                                 gbDebugFriendAutoAccept = true;
                                             } );
#endif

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
      sessionResults(),
      buddies(),
      bFriendIDsSynced( false ),
      friendRequestProfileID( 0u ),
      friendRequestNick{},
      friendRequestText{},
      voice(),
      voicePacket{} {
    // FUN_00867650
    voice.setCaptureCallback( &edNetGamespyManager::OnVoiceCaptured );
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
    if ( state == S_Connected ) {
        voice.think();
    }
    if ( state != S_ConnectRequested ) {
        return;
    }
    if ( !voice.isInitialized() ) {
        voice.initialize();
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

    // OTDU: GP downloads the buddy list on its own after the login
    buddies.clear();
    bFriendIDsSynced = false;
    requestBuddyList();
}

void edNetGamespyManager::disconnect() {
    // FUN_008663d0
    voice.terminate();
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
    if ( !isConnectedToGamespy() ) {
        OTDU_LOG_DEBUG( "edNetGamespyManager::DenyFriendRequest() FAILED : Not "
                        "connected\n" );
        return;
    }
    if ( friendRequestProfileID != 0u ) {
        answerBuddyRequest( false );
        friendRequestProfileID = 0u;
    }
}

void edNetGamespyManager::acceptFriendRequest() {
    // FUN_00866080
    if ( !isConnectedToGamespy() ) {
        OTDU_LOG_DEBUG( "edNetGamespyManager::AcceptFriendRequest() FAILED : "
                        "Not connected\n" );
        return;
    }
    if ( friendRequestProfileID != 0u ) {
        answerBuddyRequest( true );
        friendRequestProfileID = 0u;
    }
}

void edNetGamespyManager::addFriend( P2PPlayer *pPlayer ) {
    // FUN_008683b0
    static constexpr uint64_t kAlreadyFriendHashcode = 0x3b189da;

    if ( pPlayer == nullptr ||
         pPlayer->getSlotIndex() == gpCP2PGameService->getLocalPlayerIndex() ) {
        gpFlash->getFlashSound()->playFrontEndSound( "wrong", 0, false );
        return;
    }
    if ( !isBuddy( pPlayer->getGamespyProfileID() ) ) {
        sendBuddyRequest( pPlayer->getGamespyProfileID() );
        return;
    }
    if ( !TestDrive::IsModalPromptAvailable() ) {
        return;
    }
    TestDrive::DisplayModalPrompt(
        false, kAlreadyFriendHashcode, 0, nullptr, nullptr, nullptr, 0,
        "_Already your friend", true, false, MPT_Warning, gpFlashMessageBox );
}

bool edNetGamespyManager::isBuddy( const uint32_t buddyProfileID ) const {
    // FUN_006350d0
    for ( const edNetFriends::Friend &buddy : buddies ) {
        if ( buddy.ProfileID == buddyProfileID ) {
            return true;
        }
    }
    return false;
}

void edNetGamespyManager::sendBuddyRequest( const uint32_t targetProfileID ) {
    // FUN_00634d40 (GP "I want to be your friend")
    if ( !isConnectedToGamespy() || targetProfileID == 0u ) {
        return;
    }

    edStore request;
    request.updateCRC( edNetRPC::MessageID( OpenTDURPC::kFriendsRequest ) );
    request.writeInteger( int32_t( targetProfileID ) );
    gpCP2PGameService->getActionClient().callAction(
        gpCP2PGameService->getProxy().getCoreAddress(), request,
        [targetProfileID]( const edNetActionClient::Reply &reply ) {
            if ( reply.Result != edNetActionClient::CR_Success ||
                 reply.pReply == nullptr ||
                 reply.pReply->getStreamCRC() !=
                     edNetRPC::MessageID( OpenTDURPC::kFriendsRequestReply ) ) {
                OTDU_LOG_WARN( "Friend request to profile %u failed\n",
                               targetProfileID );
                return;
            }
            OTDU_LOG_INFO( "Friend request to profile %u: %u\n",
                           targetProfileID, reply.pReply->readByte() );
        },
        GetTickCountMs(), 1500, 7 );
}

void edNetGamespyManager::answerBuddyRequest( const bool bAccept ) {
    // FUN_00634d80 (GP auth) / FUN_00634da0 (GP deny)
    edStore request;
    request.updateCRC( edNetRPC::MessageID( OpenTDURPC::kFriendsAnswer ) );
    request.writeInteger( int32_t( friendRequestProfileID ) );
    request.writeByte( bAccept ? 1 : 0 );
    const uint32_t fromProfileID = friendRequestProfileID;
    gpCP2PGameService->getActionClient().callAction(
        gpCP2PGameService->getProxy().getCoreAddress(), request,
        [fromProfileID, bAccept]( const edNetActionClient::Reply &reply ) {
            const bool bReplied =
                reply.Result == edNetActionClient::CR_Success &&
                reply.pReply != nullptr &&
                reply.pReply->getStreamCRC() ==
                    edNetRPC::MessageID( OpenTDURPC::kFriendsAnswerReply );
            OTDU_LOG_INFO( "Friend request from profile %u %s: %d\n",
                           fromProfileID, bAccept ? "accepted" : "denied",
                           bReplied ? reply.pReply->readByte() : -1 );
        },
        GetTickCountMs(), 1500, 7 );
}

void edNetGamespyManager::requestBuddyList() {
    if ( !isConnectedToGamespy() ) {
        return;
    }

    edStore request;
    request.updateCRC( edNetRPC::MessageID( OpenTDURPC::kFriendsList ) );
    const uint32_t generation = connectGeneration;
    gpCP2PGameService->getActionClient().callAction(
        gpCP2PGameService->getProxy().getCoreAddress(), request,
        [this, generation]( const edNetActionClient::Reply &reply ) {
            edNetFriends::ListReply list;
            if ( generation != connectGeneration ||
                 reply.Result != edNetActionClient::CR_Success ||
                 reply.pReply == nullptr || !list.parse( *reply.pReply ) ) {
                return;
            }
            buddies = list.Friends;
            onFriendsListed();
        },
        GetTickCountMs(), 1500, 7 );
}

void edNetGamespyManager::onBuddyRequest( const uint32_t fromProfileID ) {
    // FUN_00868160
    static constexpr uint64_t kFriendRequestHashcode = 0x389dd9a;

    P2PPlayer *pSender = nullptr;
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer != nullptr && pPlayer->isActive() && !pPlayer->isLocal() &&
             pPlayer->getGamespyProfileID() == fromProfileID ) {
            pSender = pPlayer;
            break;
        }
    }
    if ( pSender == nullptr ) {
        return;
    }

    friendRequestProfileID = fromProfileID;
    snprintf( friendRequestNick, sizeof( friendRequestNick ), "%s",
              pSender->getName() );
    if ( gpMngFlashLocalize == nullptr ) {
        return;
    }
    gpMngFlashLocalize->setSysVar( "PLAYER", friendRequestNick );
    gpMngFlashLocalize->makeSentence(
        friendRequestText, sizeof( friendRequestText ),
        gpDatabase->getStringByHashcode( 0, kFriendRequestHashcode ) );
    gpMngFlashLocalize->clearAllSysVar();

    FlashPlayer *pGeneral = gpFlash->getFlashPlayer( "GENERAL" );
    pGeneral->setVariableValue( "mpc_FriendRequest", friendRequestText );
    pGeneral->showFrame( "open", "pop_friends", true );
    for ( int32_t i = 0; i < gpFlash->getNumMovies( 1 ); i++ ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, i );
        if ( pMovie != nullptr ) {
            pMovie->Flags = pMovie->Flags | 0x2000;
        }
    }

#ifdef OTDU_DEVBUILD
    OTDU_LOG_ALWAYS( "[P2P debug] friend request popup: '%s'\n",
                     friendRequestText );
    if ( gbDebugFriendAutoAccept ) {
        pGeneral->showFrame( "close", "pop_friends", true );
        for ( int32_t i = 0; i < gpFlash->getNumMovies( 1 ); i++ ) {
            MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, i );
            if ( pMovie != nullptr ) {
                pMovie->Flags = pMovie->Flags & 0xffffdfff;
            }
        }
        acceptFriendRequest();
    }
#endif
}

void edNetGamespyManager::onFriendsListed() {
    // FUN_008677f0
    OTDU_LOG_DEBUG( "edNetGamespyManager::OnFriendsListed()\n" );
    if ( !buddies.empty() ) {
        std::vector<uint64_t> xuids;
        for ( const edNetFriends::Friend &buddy : buddies ) {
            xuids.push_back(
                uint64_t( int64_t( int32_t( buddy.ProfileID ) ) ) );
        }
        if ( gpOnline->getServices().sendFriendsGetIDs( xuids ) ) {
            return;
        }
    }
    bFriendIDsSynced = true;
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

static bool EnumerateSessionsClub( const uint8_t kind,
                                   const uint32_t clubID,
                                   const uint32_t maxResults ) {
    edNetChallengeSearchFilter filter;
    filter.Kind = kind;
    filter.RaceMode = ( kind == edNetChallengeSearchFilter::SK_IntraClub )
                          ? edNetSessionTDU::RM_IntraClub
                          : edNetSessionTDU::RM_InterClub;
    filter.ClubID = clubID;
    const LocalPlayerData &prefs = gpPlayerData->getLocalPlayerData();
    filter.bAnyCollisions = prefs.SearchCollisions == 0u;
    filter.Collisions = ( prefs.SearchCollisions == 2u ) ? 0 : 1;
    strncpy( filter.Protocol, kFreeRideProtocolName,
             edNetSessionTDU::kStringLength );
    strncpy( filter.Version, gpOnline->getFreeRideVersion(),
             edNetSessionTDU::kStringLength );
    OTDU_LOG_DEBUG(
        "Club search: kind %u club %u collisions %s ('%s' '%s')\n", kind,
        clubID,
        filter.bAnyCollisions ? "any" : ( filter.Collisions ? "on" : "off" ),
        filter.Protocol, filter.Version );
    return gpEdNetGamespyManager->enumerateSessionsMultiChallenge( filter,
                                                                   maxResults );
}

bool edNetGamespyManager::enumerateSessionsMultiIntraclub(
    const uint32_t clubID, const uint32_t maxResults ) {
    // FUN_00867aa0
    return EnumerateSessionsClub( edNetChallengeSearchFilter::SK_IntraClub,
                                  clubID, maxResults );
}

bool edNetGamespyManager::enumerateSessionsMultiInterclub(
    const uint32_t clubID, const uint32_t maxResults ) {
    // FUN_00867c50
    return EnumerateSessionsClub( edNetChallengeSearchFilter::SK_InterClub,
                                  clubID, maxResults );
}

bool edNetGamespyManager::enumerateSessionsMultiByID( const uint32_t gameID ) {
    // FUN_00866d50
    edNetChallengeSearchFilter filter;
    filter.Kind = edNetChallengeSearchFilter::SK_ByID;
    filter.GameID = gameID;
    return enumerateSessionsMultiChallenge( filter, 1u );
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

void edNetGamespyManager::setClubStatus( const int32_t status ) {
    // FUN_00631250
    if ( hostedGameID == 0u ) {
        return;
    }
    edNetSessionMaster::UpdateRequest request;
    request.GameID = hostedGameID;
    request.NumPlayers = hostedNumPlayers;
    request.GameState = hostedGameState;
    request.bHasClubStatus = true;
    request.ClubStatus = status;
    edStore message;
    request.write( message );
    SendSessionRequest( message );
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
    // OTDU: GP buddy events (sink slots 10 / 15)
    if ( messageID == edNetRPC::MessageID( OpenTDURPC::kFriendRequestEvent ) ) {
        const uint32_t fromProfileID = message.readUInteger();
        if ( message.getStatus() == 0 && isConnectedToGamespy() ) {
            onBuddyRequest( fromProfileID );
        }
        return true;
    }
    if ( messageID ==
         edNetRPC::MessageID( OpenTDURPC::kFriendsChangedEvent ) ) {
        requestBuddyList();
        return true;
    }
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

void edNetGamespyManager::applyVoiceSettings() {
    // FUN_00866dc0
    const LocalPlayerData &localPlayerData = gpPlayerData->getLocalPlayerData();
    voice.setCaptureThreshold( localPlayerData.VoicesThreshold );
    voice.setCaptureVolume( localPlayerData.VoicesInput );
    voice.setPlaybackVolume( localPlayerData.VoicesVolume );
    voice.setLoopback( localPlayerData.bUseLoopBack );
    voice.setCaptureEnabled( localPlayerData.bEnablePlayerVoices );
}

void edNetGamespyManager::OnVoiceCaptured( const int32_t sourceIndex,
                                           const uint8_t *pPacket,
                                           const int32_t packetSize,
                                           const uint16_t frameStamp ) {
    // FUN_00867450
    if ( !gpPlayerData->getLocalPlayerData().bEnablePlayerVoices ||
         gpCP2PGameService == nullptr ) {
        return;
    }

    constexpr int8_t kBroadcastTarget = -1;
    uint8_t buffer[0x480];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::EVoicePacket() );
    message.writeInteger( int32_t( gpCP2PGameService->getGameID() ) );
    message.writeByte( uint8_t( sourceIndex ) );
    message.writeByte( uint8_t( kBroadcastTarget ) );
    message.writeBuffer( pPacket, uint32_t( packetSize ) );
    message.writeUShort( frameStamp );
    gpCP2PGameService->sendUnreliableToOthers( message );
}

bool edNetGamespyManager::onVoicePacket( edStore &message ) {
    // FUN_008673b0
    if ( !gpPlayerData->getLocalPlayerData().bEnablePlayerVoices ) {
        return true;
    }
    message.readUInteger();
    const uint8_t senderIndex = message.readByte();
    message.readByte();
    P2PPlayer *pSender = gpCP2PGameService->getPlayer( senderIndex );
    if ( senderIndex >= CP2PGameService::kMaxPlayers || pSender == nullptr ||
         pSender->isIgnored() ) {
        return true;
    }
    const uint32_t packetSize =
        message.readBufferNoAlloc( voicePacket, sizeof( voicePacket ) );
    const uint16_t frameStamp = message.readUShort();
    if ( message.getStatus() != 0 ) {
        return true;
    }
    voice.playPacket( senderIndex, voicePacket, int32_t( packetSize ),
                      frameStamp );
    return true;
}
