#include "shared.h"
#include "gs_online.h"

#include "config/gs_config.h"
#include "core/ed_store.h"
#include "core/time.h"
#include "ed_net_gamespy_manager.h"
#include "online/net/ed_net_ebay.h"
#include "online/net/ed_net_news.h"
#include "online/net/ed_net_rpc.h"
#include "online/p2p_game_service.h"
#include "database/gs_database.h"
#include "flash/mng_flash_localize.h"
#include "flash/modal_message_box.h"
#include "game/gm_base.h"
#include "game/club/gm_club.h"
#include "player_data/saved_mailbox.h"
#include "game/drive_in/drive_in_challenge_list.h"
#include "core/format.h"
#include "player_data/saved_ebay_state.h"
#include "game/living/flash_list_ebay.h"
#include "player_data/saved_news.h"
#include "player_data/saved_road_discovery.h"
#include "game/scenaric/spots.h"
#include "gs_cd_key.h"
#include "lobby_network_service.h"
#include "p2p_game_service.h"
#include "game/garage/gm_garage.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/player_save.h"
#include "player_data/achievements_data.h"
#include "player_data/saved_extra_challenges.h"
#include "player_data/saved_garage.h"
#include "tdu_instance.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/local_player.h"
#include "online/net/ed_net_config.h"
#include "core/arg_parser.h"
#include "core/hash/crc32.h"

namespace TestDrive {
    namespace CRC {
        uint32_t Protocol = 1;
    }
} // namespace TestDrive

GSOnline gOnline = {};
GSOnline *gpOnline = nullptr;

char gORBAddress[128];

static bool gbORBAddressOverridden = false;

#ifdef OTDU_DEVBUILD
// -p2p_connect <nick>:<password>: once free ride runs, performs the online
// part of the GMLogin states 6-10 (identity, proxy + discovery, game server
// login) without the login UI, for multi-instance tests
enum eDebugConnectState : int32_t {
    DCS_Off = 0,
    DCS_Pending,
    DCS_Identity,
    DCS_Discovery,
    DCS_Login,
    DCS_Done,
    DCS_Failed
};
static eDebugConnectState gDebugConnectState = DCS_Off;
// -p2p_connect_after <s>: delays the login (test ordering)
static uint32_t gDebugConnectDelayMs = 0u;
static uint64_t gDebugConnectDeadlineMs = 0ull;
static CmdLineArg
    CmdLineArgP2PConnectAfter( "p2p_connect_after", []( const char *pArg ) {
        gDebugConnectDelayMs = uint32_t( atof( pArg ) * 1000.0 );
    } );
static std::string gDebugConnectNick;
static std::string gDebugConnectPassword;

static CmdLineArg CmdLineArgP2PConnect( "p2p_connect", []( const char *pArg ) {
    const std::string arg( pArg );
    const size_t separator = arg.find( ':' );
    gDebugConnectNick = arg.substr( 0, separator );
    gDebugConnectPassword =
        ( separator == std::string::npos ) ? "" : arg.substr( separator + 1 );
    gDebugConnectState = DCS_Pending;
} );

static constexpr uint32_t kIdentityNetBufferMode = 5u;
static constexpr uint32_t kEbaySellNetBufferMode = 3u;
static constexpr uint32_t kEbayNetBufferMode = 0u;
static constexpr uint64_t kEbayCarSoldHashcode = 0x5eb0a4;
static constexpr uint32_t kEbayCarSoldPopupDurationMs = 10000u;
static constexpr uint64_t kEbayExpiredMailHashcode = 0x5bf184;
static constexpr uint64_t kEbayExpiredMailTitleHashcode = 0x33c55f2;

static void TickDebugConnect() {
    switch ( gDebugConnectState ) {
    case DCS_Pending:
        if ( ( gpTestDriveInstance->getActiveGameMode() != GM_FreeRide &&
               gpTestDriveInstance->getActiveGameMode() != GM_Living &&
               gpTestDriveInstance->getActiveGameMode() != GM_OnlineReplay ) ||
             gpPlayerData->getLoadedSave() == nullptr ||
             gpEdNetGamespyManager == nullptr ) {
            return;
        }
        if ( gDebugConnectDeadlineMs == 0ull ) {
            gDebugConnectDeadlineMs =
                uint64_t( MonotonicToMs( GetTimeMonotonic() ) ) +
                gDebugConnectDelayMs;
        }
        if ( uint64_t( MonotonicToMs( GetTimeMonotonic() ) ) <
             gDebugConnectDeadlineMs ) {
            return;
        }
        OTDU_LOG_ALWAYS( "[P2P debug] connecting as %s\n",
                         gDebugConnectNick.c_str() );
        gpEdNetGamespyManager->setNick( gDebugConnectNick.c_str() );
        gpEdNetGamespyManager->setEmail( "" );
        gpEdNetGamespyManager->setPassword( gDebugConnectPassword.c_str() );
        gpEdNetGamespyManager->setCDKey( gpCDKey->getGameKey() );
        gpEdNetGamespyManager->resetConnect();
        gDebugConnectState = DCS_Identity;
        return;
    case DCS_Identity: {
        const int32_t result = gpEdNetGamespyManager->pollConnect();
        if ( result == edNetGamespyManager::kPollConnectPending ) {
            return;
        }
        if ( result == edNetGamespyManager::kPollConnectFailed ) {
            OTDU_LOG_ALWAYS( "[P2P debug] identity login failed\n" );
            gDebugConnectState = DCS_Failed;
            return;
        }
        gpOnline->startProxy();
        gDebugConnectState = DCS_Discovery;
        return;
    }
    case DCS_Discovery:
        if ( gpCP2PGameService->getProxy().getResult() ==
             edNetProxy::R_Failed ) {
            OTDU_LOG_ALWAYS( "[P2P debug] proxy failed\n" );
            gDebugConnectState = DCS_Failed;
            return;
        }
        if ( !gpOnline->getServices().getDiscovery().isDone() ) {
            return;
        }
        if ( !gpOnline->getServices().getDiscovery().isSuccess() ||
             gpOnline->getServices().UserDatabase.IP == 0u ) {
            OTDU_LOG_ALWAYS( "[P2P debug] discovery failed\n" );
            gDebugConnectState = DCS_Failed;
            return;
        }
        gpOnline->connectGameServer( 0 );
        gDebugConnectState = DCS_Login;
        return;
    case DCS_Login:
        if ( !gpOnline->isLoginAnswered() ) {
            return;
        }
        if ( !gpOnline->isLoggedIn() ) {
            OTDU_LOG_ALWAYS( "[P2P debug] game server login failed\n" );
            gDebugConnectState = DCS_Failed;
            return;
        }
        gpPlayerData->setOnline( true );
        gpPlayerData->notify( 0u );
        gpOnline->getServices().requestNetConfig( "netconfig.xml" );
        OTDU_LOG_ALWAYS( "[P2P debug] logged in (user id %u)\n",
                         gpOnline->getUserID() );
        gDebugConnectState = DCS_Done;
        return;
    default:
        return;
    }
}

bool GSOnline::IsDebugConnected() { return gDebugConnectState == DCS_Done; }
#endif

#ifdef OTDU_DEVBUILD
// -orb_proxy_port <n>: proxy port of the ORB (retail always uses 8889), so a
// local server leaves 8889 to a client (NAT type 1) in multi-instance tests
static uint16_t gDebugORBProxyPort = 0u;
static CmdLineArg CmdLineArgORBProxyPort( "orb_proxy_port",
                                          []( const char *pArg ) {
                                              gDebugORBProxyPort =
                                                  uint16_t( atoi( pArg ) );
                                          } );
#endif

static CmdLineArg CmdLineArgORB( "orb", []( const char *pArg ) {
    // FUN_00406520
    strncpy( gORBAddress, pArg, 127 );
    gORBAddress[127] = '\0';
    gbORBAddressOverridden = true;

    OTDU_LOG_INFO( "ORB set to '%s'\n", gORBAddress );
} );

void edNetProxyHostInterfaceTDU::onProxyState( const int32_t state ) {
    // FUN_0087b6a0
    OTDU_LOG_DEBUG( "edNetProxy state %d\n", state );
}

void edNetProxyHostInterfaceTDU::onProxyConnected(
    const edNetAddress &coreAddress ) {
    // FUN_0087c450
    OTDU_LOG_INFO( "edNetProxy connected (core server %s)\n",
                   coreAddress.toString().c_str() );
    bResult = true;

    OnlineServices &services = gpOnline->getServices();
    services.Core = coreAddress;

    edNetProxy &proxy = gpCP2PGameService->getProxy();
    proxy.registerRoute( coreAddress );

    gpOnline->setNatType( 1 );
    if ( proxy.getPublicAddress().Port != GSOnline::kProxyPort ) {
        gpOnline->setNatType( 3 );
    }

    services.sendDiscovery();
}

void edNetProxyHostInterfaceTDU::onProxyError( const int32_t code,
                                               const char *pMessage ) {
    // FUN_0087b650
    OTDU_LOG_WARN( "edNetProxy error %d (%s)\n", code,
                   pMessage != nullptr ? pMessage : "" );
    bResult = true;
    errorCode = code;
    if ( code == edNetProxyProtocol::IE_Rejected && pMessage != nullptr ) {
        strncpy( pUpdateURL, pMessage, sizeof( pUpdateURL ) );
        pUpdateURL[sizeof( pUpdateURL ) - 1] = '\0';
    }
}

void edNetProxyHostInterfaceTDU::buildHello(
    edNetProxyProtocol::Hello &outHello ) {
    // FUN_0087bf30
    const char *pName = "UNKNOWN";
    IPlayerData *pLoadedSave = gpPlayerData->getLoadedSave();
    Driver *pDriver =
        ( pLoadedSave != nullptr ) ? pLoadedSave->getDriver() : nullptr;
    if ( pDriver != nullptr ) {
        pName = pDriver->Nickname;
    }

    memset( outHello.PlayerName, 0, sizeof( outHello.PlayerName ) );
    strncpy( outHello.PlayerName, pName, 0x15 );
    memset( outHello.CDKey, 0, sizeof( outHello.CDKey ) );
    memset( outHello.Version, 0, sizeof( outHello.Version ) );
    strncpy( outHello.Version, TestDrive::GetVersion(),
             strlen( TestDrive::GetVersion() ) );
    strncpy( outHello.CDKey, gpCDKey->getGameKey(), 0x13 );
}

GSOnline::GSOnline()
    : proxyHostInterface(),
      services(),
      pServerAddress{},
      serverPort( 4000 ),
      pORBAddress{},
      orbPort( OnlineServices::kORBPort ),
      lobbyPort( 0 ),
      pLogin( "none" ),
      pPassword( "edenpwd" ),
      loginState( LS_Idle ),
      bRankedSession( false ),
      bMatchmakingEnabled( false ),
      bOnlineEnabled( false ),
      pLobbyAddress{},
      pDbgCOM( "127.0.0.1" ),
      pGPSTracker{},
      pUsername{},
      pCorrectionDistribution{ "CCCCPPCPPP" },
      bServicesActive( false ),
      bLoggedIn( false ),
      bLoginAnswered( false ),
      field_0xa713( false ),
      newsPollDeadlineMs( 0u ),
      newsState( NS_Idle ),
      newsReply(),
      bNewsFastPolling( false ),
      newsBuffer(),
      bInitialized( false ),
      pFreerideVersion( "PC Beta - 2.41A" ),
      natType( 1 ),
      userID( 0u ),
      teamID( 0u ),
      teamSpotHash( 0ull ),
      serverTime( 0u ),
      identityBuffer(),
      customChallengeCheckTimeMs( 0u ),
      customChallengeCount( 0u ),
      customChallengeList(),
      ebayCheckTimeMs( 0u ),
      ebayCheckCursor( 0u ),
      bORBFromIni( false ),
      bXBLModeSecure( false ),
      bNewsReaderOpen( false ),
      challengeLeaderboards(),
      numChallengeLeaderboards() {
    // FUN_0087c1c0
    gpOnline = this;

    TestDrive::CRC::Protocol = TestDriveCRC32( "Protocol??" );
}

GSOnline::~GSOnline() {}

void GSOnline::initConnectionInfos() {
    // FUN_0087bba0
    bOnlineEnabled = gpConfig->bEnableOnline;
    bMatchmakingEnabled = gpConfig->bEnableMatchmaking;

    if ( pLobbyAddress[0] != '\0' && strncmp( pLobbyAddress, "none", 4 ) ) {
        edNetAddress::Resolve( pLobbyAddress, lobbyPort, services.GameMaster );
    }
    if ( pServerAddress[0] != '\0' && strncmp( pServerAddress, "none", 4 ) ) {
        edNetAddress::Resolve( pServerAddress, serverPort,
                               services.UserDatabase );
    }
    if ( pGPSTracker[0] != '\0' && strncmp( pGPSTracker, "none", 4 ) ) {
        edNetAddress::Resolve( pGPSTracker, kGPSTrackerPort,
                               services.GPSTracker );
    }
}

bool GSOnline::initialize( TestDriveGameInstance * ) {
    // FUN_0087c780
    natType = 1;

    if ( !bORBFromIni ) {
        setORBAddress( gORBAddress );
    }
    if ( isORBConfigured() ) {
        OTDU_LOG_INFO( "Online server: %s (proxy port %u)\n", pORBAddress,
                       kProxyPort );
    } else {
        OTDU_LOG_INFO( "No online server configured ('%s'): online profiles "
                       "will play offline\n",
                       pORBAddress );
    }

    initConnectionInfos();
    services.resetConnection();
    bServicesActive = true;
    natType = 1;

    field_0xa713 = false;
    bLoggedIn = false;

    gLobbyNetworkService.initialize();
    spectator.initialize();

    gpEdNetGamespyManager = new edNetGamespyManager();
    gpEdNetGamespyManager->initialize();

    memset( services.Username, 0, sizeof( services.Username ) );
    strncpy( services.Username, pUsername, sizeof( services.Username ) - 1 );

    gpCP2PGameService->setProxyHostInterface( &proxyHostInterface );
    bInitialized = true;
    return true;
}

void GSOnline::tick( float totalTime, float deltaTime ) {
    // FUN_0087dab0
    if ( gpTestDriveInstance != nullptr &&
         gpTestDriveInstance->hasRequestedExit() ) {
        return;
    }

#ifdef OTDU_DEVBUILD
    TickDebugConnect();
#endif

    if ( gpEdNetGamespyManager != nullptr ) {
        gpEdNetGamespyManager->tick();
    }

    if ( !bServicesActive ) {
        return;
    }

    gLobbyNetworkService.refresh();
    services.refresh();

    if ( bLoggedIn ) {
        refreshNews();
        tickEbayCheck();
        tickCustomChallengeCheck();
        refreshUserMap();
    }
}

void GSOnline::draw( float ) {
    // FUN_0087c5a0
    if ( spectator.isActive() ) {
        spectator.draw();
    }
}

void GSOnline::reset() {
    // FUN_0087bc70
    gpCP2PGameService->resetTrackerTables();
}

static uint32_t GetTickCountMs() {
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

void GSOnline::refreshUserMap() {
    // FUN_0087c030
    const Driver *pDriver = gpScenaric->getLocalPlayer().getDriver();
    if ( pDriver == nullptr ) {
        return;
    }
    const uint32_t now = uint32_t( GetTickCountMs() );
    if ( now - services.getLastUserMapTick() <=
         uint32_t( gNetConfig.getInt( "USERMAP_REFRESH_DT" ) ) ) {
        return;
    }

    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    const uint32_t level =
        uint32_t( pSave->getAchievements()->getPlayerLevel() );
    int32_t carID = -1;
    Garage *pGarage = pSave->getGarage();
    if ( pGarage->getNumCars() > 0 ) {
        carID = int32_t(
            pGarage->pCars[pSave->getDriver()->CurrentCar].getCarConfigID() );
    }
    const uint32_t sessionGameID = gpCP2PGameService->FreeRideMgr.isActive()
                                       ? gpCP2PGameService->getGameID()
                                       : 0u;
    const Eigen::Vector4f &position =
        gpScenaric->getLocalPlayer().getLastPosition();
    services.sendUpdateUser(
        pDriver->ID, pDriver->TeamID, pDriver->Nickname, uint8_t( natType ),
        uint16_t( TestDrive::CRC::Protocol ), position.x(), position.z(), level,
        carID, sessionGameID, pDriver->getLocale() );
}

void GSOnline::terminate() {
    // FUN_0087c620
    bInitialized = false;
    spectator.terminate();
    if ( gpEdNetGamespyManager != nullptr ) {
        gpEdNetGamespyManager->disconnect();
        delete gpEdNetGamespyManager;
        gpEdNetGamespyManager = nullptr;
    }
    gLobbyNetworkService.terminate();
}

void GSOnline::setFreeRideVersion( const char *pVersion ) {
    strncpy( pFreerideVersion, pVersion, sizeof( pFreerideVersion ) - 1 );
}

void GSOnline::setXBLModeSecure( bool param_1 ) { bXBLModeSecure = param_1; }

void GSOnline::setUsername( const char *param_1 ) {
    strncpy( pUsername, param_1, 0x10 );
    pUsername[0xf] = '\0';
}

bool GSOnline::setServerLogin( const char *pNewLogin,
                               const char *pNewPassword ) {
    // FUN_0087b490
    strncpy( pLogin, pNewLogin, sizeof( pLogin ) - 1 );
    strncpy( pPassword, pNewPassword, sizeof( pPassword ) - 1 );
    return true;
}

bool GSOnline::setServerAddress( const char *pAddress, const int32_t port ) {
    // FUN_0087b940
    if ( pAddress == nullptr ) {
        return false;
    }

    strncpy( pServerAddress, pAddress, sizeof( pServerAddress ) - 1 );
    serverPort = uint16_t( port );
    services.bServerFromIni = true;
    return true;
}

void GSOnline::setLobbying( const bool bEnabled ) {
    // FUN_00987820
    if ( !bEnabled ) {
        pLobbyAddress[0] = '\0';
    }
}

void GSOnline::setLobbyAddress( const char *pAddress, const int32_t port ) {
    // FUN_0087b900
    if ( pAddress == nullptr ) {
        pLobbyAddress[0] = '\0';
        return;
    }

    strncpy( pLobbyAddress, pAddress, sizeof( pLobbyAddress ) - 1 );
    lobbyPort = uint16_t( port );
    services.bLobbyFromIni = true;
}

void GSOnline::setGPSTrackerAddress( const char *pAddress ) {
    // FUN_009877d0 (inlined)
    strncpy( pGPSTracker, pAddress, sizeof( pGPSTracker ) - 1 );
    services.bGPSTrackerFromIni = true;
}

void GSOnline::setDbgCOMAddress( const char *param_1 ) {
    strncpy( pDbgCOM, param_1, sizeof( pDbgCOM ) - 1 );
}

void GSOnline::setORBAddress( const char *pAddress ) {
    strncpy( pORBAddress, pAddress, 0x7f );
    pORBAddress[0x7f] = '\0';
}

static constexpr const char *kRetailORBAddresses[] = {
    "orb.testdriveunlimited.com", "83.145.75.75" };

static bool IsRetailORBAddress( const char *pAddress ) {
    for ( const char *pRetail : kRetailORBAddresses ) {
        if ( strcmp( pAddress, pRetail ) == 0 ) {
            return true;
        }
    }
    return false;
}

void GSOnline::setORBAddressFromIni( const char *pAddress,
                                     const int32_t port ) {
    if ( gbORBAddressOverridden ) {
        return;
    }

    if ( IsRetailORBAddress( pAddress ) ) {
        OTDU_LOG_INFO( "Ignoring ORB '%s' from GamePC.ini\n", pAddress );
        return;
    }

    setORBAddress( pAddress );
    if ( port > 0 ) {
        orbPort = uint16_t( port );
    }
    bORBFromIni = true;
}

bool GSOnline::isORBConfigured() const {
    if ( pORBAddress[0] == '\0' || strcmp( pORBAddress, "none" ) == 0 ) {
        return false;
    }

    return !IsRetailORBAddress( pORBAddress );
}

void GSOnline::startProxy() {
    // FUN_0074d9d0
    const edNetProxy::eResult result =
        gpCP2PGameService->getProxy().getResult();
    if ( result == edNetProxy::R_Connecting ||
         result == edNetProxy::R_Connected ) {
        return;
    }

    uint16_t proxyPort = kProxyPort;
#ifdef OTDU_DEVBUILD
    if ( gDebugORBProxyPort != 0u ) {
        proxyPort = gDebugORBProxyPort;
    }
#endif
    edNetAddress orbAddress;
    edNetAddress::Resolve( pORBAddress, proxyPort, orbAddress );
    gpCP2PGameService->startProxy( orbAddress );
}

bool GSOnline::connectGameServer( const int32_t param ) {
    // FUN_0087bdb0
    if ( strncmp( pServerAddress, "offline", 8 ) == 0 ) {
        OTDU_LOG_INFO( "Offline mode - no connection to databases.\n" );
        return true;
    }

    if ( loginState != LS_Idle ) {
        return false;
    }

    OTDU_LOG_INFO( "Connecting to game server %s.\n",
                   services.UserDatabase.toString().c_str() );
    strncpy( pLogin, pUsername, sizeof( pLogin ) );

    if ( !sendLogin( uint8_t( param ) ) ) {
        return false;
    }

    loginState = LS_LoginSent;
    return true;
}

static uint32_t CountryCodeToCountryIndex( const uint32_t countryCode ) {
    // FUN_008797c0
    struct CountryIndex {
        uint32_t CountryCode;
        uint32_t Index;
    };
    static constexpr CountryIndex kCountries[] = {
        {1,   103},
        {2,   16 },
        {7,   88 },
        {20,  30 },
        {27,  109},
        {30,  37 },
        {31,  74 },
        {32,  8  },
        {33,  34 },
        {34,  31 },
        {36,  42 },
        {39,  50 },
        {40,  87 },
        {41,  18 },
        {43,  5  },
        {44,  35 },
        {45,  25 },
        {46,  90 },
        {47,  75 },
        {48,  82 },
        {49,  24 },
        {51,  79 },
        {52,  71 },
        {54,  4  },
        {55,  13 },
        {56,  19 },
        {57,  21 },
        {58,  106},
        {60,  72 },
        {61,  6  },
        {62,  43 },
        {63,  80 },
        {64,  76 },
        {65,  91 },
        {66,  97 },
        {81,  53 },
        {82,  56 },
        {84,  107},
        {86,  20 },
        {90,  99 },
        {91,  46 },
        {92,  81 },
        {212, 65 },
        {213, 27 },
        {216, 98 },
        {218, 64 },
        {254, 54 },
        {263, 110},
        {298, 33 },
        {351, 84 },
        {352, 62 },
        {353, 44 },
        {354, 49 },
        {355, 2  },
        {358, 32 },
        {359, 9  },
        {370, 61 },
        {371, 63 },
        {372, 29 },
        {374, 3  },
        {375, 14 },
        {380, 102},
        {385, 41 },
        {386, 92 },
        {389, 67 },
        {420, 23 },
        {421, 93 },
        {501, 15 },
        {502, 38 },
        {503, 95 },
        {504, 40 },
        {505, 73 },
        {506, 22 },
        {507, 78 },
        {591, 12 },
        {593, 28 },
        {595, 85 },
        {598, 104},
        {673, 11 },
        {852, 39 },
        {853, 69 },
        {886, 101},
        {960, 70 },
        {961, 59 },
        {962, 52 },
        {963, 96 },
        {964, 47 },
        {965, 57 },
        {966, 89 },
        {967, 108},
        {968, 77 },
        {971, 1  },
        {972, 45 },
        {973, 10 },
        {974, 86 },
        {976, 68 },
        {981, 48 },
        {994, 7  },
        {995, 36 },
        {996, 55 },
    };

    for ( const CountryIndex &country : kCountries ) {
        if ( country.CountryCode == countryCode ) {
            return country.Index;
        }
    }
    return 0u;
}

uint32_t GetCountryIndex() {
    // FUN_00879ec0
    static uint32_t gCountryIndex = 0xffffffff;
    if ( gCountryIndex == 0xffffffff ) {
        gCountryIndex = CountryCodeToCountryIndex( GetCountryCodeFromSystem() );
    }
    return gCountryIndex;
}

bool GSOnline::sendLogin( const uint8_t param ) {
    // FUN_00884c80
    edStore request;
    request.updateCRC( edNetRPC::RLoginPC() );
    request.writeString( pLogin );
    request.writeString( pPassword );
    request.writeInteger( int32_t( GetCountryIndex() ) );
    request.writeULongLong( uint64_t(
        int64_t( int32_t( gpEdNetGamespyManager->getProfileID() ) ) ) );
    request.writeByte( param );
    request.writeString( gpCDKey->getGameKey() );
    if ( gpCDKey->getAddonKey()[0] != '\0' ) {
        request.writeString( gpCDKey->getAddonKey() );
    }

    gpCP2PGameService->getActionClient().callAction(
        services.UserDatabase, request,
        [this]( const edNetActionClient::Reply &reply ) {
            onLoginComplete( reply );
        },
        uint64_t( MonotonicToMs( GetTimeMonotonic() ) ), 1500, 4 );
    return true;
}

void GSOnline::onLoginComplete( const edNetActionClient::Reply &reply ) {
    // FUN_008854a0
    if ( reply.Result != edNetActionClient::CR_Success ) {
        if ( gpPlayerData->isOnline() ) {
            gpPlayerData->setOnline( false );
            gpPlayerData->notify( 0u );
        }
        bLoginAnswered = true;
        return;
    }

    edStore *pReply = reply.pReply;
    if ( pReply == nullptr || pReply->getStreamCRC() != edNetRPC::ALogin() ) {
        return;
    }

    if ( pReply->readByte() != 1 ) {
        if ( gpPlayerData->isOnline() ) {
            gpPlayerData->setOnline( false );
            gpPlayerData->notify( 0u );
        }
        bLoginAnswered = true;
        return;
    }

    serverTime = pReply->readUInteger();
    gpPlayerData->getPlayerSave()->setServerTime( serverTime );
    gpCP2PGameService->setNetClock( serverTime );

    if ( pReply->readByte() == 0 ) {
        gpPlayerData->setOnline( false );
        gpPlayerData->notify( 0u );
        bLoginAnswered = true;
        return;
    }

    fetchIdentityBuffer( reply, kIdentityNetBufferMode );
}

void GSOnline::fetchIdentityBuffer( const edNetActionClient::Reply &reply,
                                    const uint32_t mode ) {
    identityBuffer.assign( reply.BufferSize, 0u );
    gpCP2PGameService->getNetBufferClient().getNetBuffer(
        services.UserDatabase, reply.BufferID, identityBuffer.data(),
        reply.BufferSize,
        [this, mode]( const bool bSuccess ) {
            onIdentityDownloaded( bSuccess, mode );
        },
        uint64_t( MonotonicToMs( GetTimeMonotonic() ) ) );
}

void GSOnline::onIdentityDownloaded( const bool bSuccess,
                                     const uint32_t mode ) {
    // FUN_008853e0
    if ( bSuccess ) {
        edStore stream;
        stream.bindExternalBuffer( identityBuffer.data(),
                                   uint32_t( identityBuffer.size() ) );
        // The record has no CRC header: read from offset 0.
        stream.seek( 0 );
        parseLoginIdentity( stream, mode );

        bLoggedIn = true;
        services.sendDiscovery();
    } else {
        OTDU_LOG_WARN( "in edNetServiceNetBufferGarage::OnTransferComplete "
                       "transfer failed\n" );
        gpPlayerData->getLoadedSave()->getGarage()->notify( 0u );
        if ( mode == kIdentityNetBufferMode ) {
            bLoggedIn = false;
        }
    }

    bLoginAnswered = true;
    gpPlayerData->requestSave( 2 );
}

void GSOnline::parseLoginIdentity( edStore &stream, const uint32_t mode ) {
    // FUN_008850c0
    const uint32_t newUserID = stream.readUInteger();
    char nickname[Driver::kNicknameLength + 1] = {};
    stream.readStringNoAlloc( nickname, Driver::kNicknameLength );
    const uint32_t newTeamID = stream.readUInteger();
    const uint64_t newTeamSpotHash = stream.readULongLong();

    Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    if ( pDriver->isValid() ) {
        // FUN_00891d20
        if ( pDriver->ID != newUserID ) {
            OTDU_LOG_INFO( "Linked save driver %u ('%s') to account %u\n",
                           pDriver->ID, pDriver->Nickname, newUserID );
        }
        pDriver->ID = newUserID;
        strncpy( pDriver->Nickname, nickname, Driver::kNicknameLength );
        pDriver->Nickname[Driver::kNicknameLength - 1] = '\0';
        pDriver->TeamID = newTeamID;
        pDriver->TeamSpotID = uint32_t( newTeamSpotHash );
        pDriver->field4_0x24 = uint32_t( newTeamSpotHash >> 32 );
        pDriver->setLocale( GetCountryIndex() );
        pDriver->setReputation( 0.0f );
        pDriver->notify( 0u );
    }

    userID = newUserID;
    teamID = newTeamID;
    teamSpotHash = newTeamSpotHash;

    Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
    pGarage->refreshNumCars();
    pGarage->notify( mode );

    OTDU_LOG_INFO( "Logged in to the game server as '%s' (user %u)\n", nickname,
                   newUserID );
}

void GSOnline::resetForNewGame() {
    // FUN_0074ea80
    setOnlineEnabled( false );
    services.GameMaster.IP = 0u;
    services.UserDatabase.IP = 0u;
    services.UserDatabase.Port = 0u;
    services.GPSTracker.IP = 0u;
    services.clear();
    services.resetConnection();
    bServicesActive = true;
    natType = 1;
}

void GSOnline::resetForProfileChange() {
    // FUN_0087c520
    resetForNewGame();
    if ( gpPlayerData->isOnline() ) {
        gpPlayerData->setOnline( false );
        gpPlayerData->notify( 0u );
    }
    gpPlayerData->prepareActiveProfile();
}

int32_t GSOnline::sendNewGame( const uint32_t newGameUserID ) {
    // FUN_00884c00
    if ( newGameUserID == 0xffffffffu ) {
        return -1;
    }

    gpPlayerData->getLoadedSave()->getDriver()->bNewGamePending = true;

    edStore request;
    request.updateCRC( edNetRPC::RNewGame() );
    request.writeInteger( int32_t( newGameUserID ) );

    return int32_t( gpCP2PGameService->getActionClient().callAction(
        services.UserDatabase, request,
        [this]( const edNetActionClient::Reply &reply ) {
            onNewGameComplete( reply );
        },
        uint64_t( MonotonicToMs( GetTimeMonotonic() ) ) ) );
}

void GSOnline::uploadUserStatistics() {
    // FUN_0087cc40
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    if ( pSave == nullptr || !pSave->isReady() ) {
        return;
    }

    Driver *pDriver = pSave->getDriver();
    Garage *pGarage = pSave->getGarage();

    uint8_t statisticsBuffer[0x578];
    edStore statistics;
    statistics.bindExternalBuffer( statisticsBuffer,
                                   sizeof( statisticsBuffer ) );

    uint8_t extraDatasBuffer[0x578];
    edStore extraDatas;
    extraDatas.bindExternalBuffer( extraDatasBuffer,
                                   sizeof( extraDatasBuffer ) );
    extraDatas.updateCRC( edNetRPC::UserStatisticsExtraDatasV1() );

    SavedExtraChallenges *pExtraChallenges = pSave->getExtraChallenges();
    pExtraChallenges->serialize( extraDatas );
    pExtraChallenges->writeOnlineSummary( extraDatas );

    // FUN_004179c0
    statistics.updateCRC( edNetRPC::UserStatisticsV1() );
    statistics.writeInteger( int32_t( pDriver->ID ) );
    statistics.writeInteger( pSave->getAchievements()->getPlayerLevel() );
    statistics.writeInteger(
        int32_t( pGarage->pCars[pDriver->CurrentCar].getCarConfigID() ) );
    if ( extraDatas.getWrittenSize() > 0 ) {
        statistics.writeObject( extraDatas );
    }

    services.sendUserStatistics( statistics );
}

void GSOnline::onNewGameComplete( const edNetActionClient::Reply &reply ) {
    // FUN_008854a0
    if ( reply.Result != edNetActionClient::CR_Success ||
         reply.pReply == nullptr ||
         reply.pReply->getStreamCRC() != edNetRPC::RNewGame() ) {
        return;
    }

    gpPlayerData->getLoadedSave()->getDriver()->bNewGamePending = false;
    if ( gpPlayerData->isSaveEnabled() && gbSaveAllowed ) {
        gpPlayerData->flushSaveRequest();
    }
}

int32_t GSOnline::callDatabase( const edStore &request,
                                DatabaseReplyHandler_t &&onReply ) {
    return callDatabase( request, std::move( onReply ),
                         edNetActionClient::DefaultIntervalMs,
                         edNetActionClient::DefaultRetries );
}

int32_t GSOnline::callDatabase( const edStore &request,
                                DatabaseReplyHandler_t &&onReply,
                                const uint32_t intervalMs,
                                const uint32_t retries,
                                const bool bEmptyReplyOK ) {
    std::shared_ptr<int32_t> pRequestID = std::make_shared<int32_t>( -1 );
    *pRequestID = int32_t( gpCP2PGameService->getActionClient().callAction(
        services.UserDatabase, request,
        [pRequestID, bEmptyReplyOK, onReply = std::move( onReply )](
            const edNetActionClient::Reply &reply ) {
            // FUN_008854a0
            if ( reply.Result != edNetActionClient::CR_Success ||
                 ( reply.pReply == nullptr && !bEmptyReplyOK ) ) {
                IDatabaseListener *pListener =
                    gLobbyNetworkService.getDatabaseListener();
                if ( pListener != nullptr ) {
                    pListener->onRequestFailed( *pRequestID );
                }
                return;
            }
            onReply( reply, *pRequestID );
        },
        uint64_t( MonotonicToMs( GetTimeMonotonic() ) ), intervalMs,
        retries ) );
    return *pRequestID;
}

void GSOnline::notifyDatabaseListener( const uint16_t replyID,
                                       const uint8_t status,
                                       const int32_t requestID ) {
    IDatabaseListener *pListener = gLobbyNetworkService.getDatabaseListener();
    if ( pListener != nullptr ) {
        pListener->onActionComplete( replyID, status, requestID );
    }
}

int32_t GSOnline::sendEbaySell( const uint32_t driverID,
                                const uint32_t price,
                                const uint32_t duration,
                                const uint16_t garageSlot ) {
    // FUN_00884ec0
    if ( driverID == 0xffffffffu ) {
        return -1;
    }

    const int32_t slotIndex =
        ( garageSlot > Garage::kNumSavedCarSlots ) ? 0 : int32_t( garageSlot );
    const GarageSlot &slot =
        gpPlayerData->getLoadedSave()->getGarage()->pCars[slotIndex];

    edNetEbay::SoldCar car;
    car.ConfigID = slot.getCarConfigID();
    car.Car.PaintIndex = uint8_t( slot.paintIndex );
    car.Car.RimID = uint8_t( slot.rimID );
    car.Car.InteriorID = uint8_t( slot.interiorID );
    car.Car.PackHashcode = slot.packHashcode;
    car.Car.PaintType = uint8_t( slot.paintType );
    const ColorRGBA colors[4] = { slot.deluxeMainColor, slot.deluxeSecondColor,
                                  slot.deluxeLogoColor,
                                  slot.deluxeSecondColor2 };
    for ( int32_t i = 0; i < 4; i++ ) {
        car.Car.Colors[i][0] = colors[i].R;
        car.Car.Colors[i][1] = colors[i].G;
        car.Car.Colors[i][2] = colors[i].B;
    }
    car.Car.Odometer = slot.odometerKms;

    edStore request;
    request.updateCRC( edNetRPC::REbaySell() );
    request.writeInteger( int32_t( driverID ) );
    request.writeInteger( int32_t( price ) );
    request.writeInteger( int32_t( duration ) );
    request.writeUShort( garageSlot );
    car.write( request );
    return callDatabase( request, [this]( const edNetActionClient::Reply &reply,
                                          const int32_t requestID ) {
        if ( reply.pReply->getStreamCRC() == edNetRPC::AEbaySell() ) {
            onEbaySellComplete( *reply.pReply, reply, requestID );
        }
    } );
}

void GSOnline::onEbaySellComplete( edStore &reply,
                                   const edNetActionClient::Reply &action,
                                   const int32_t requestID ) {
    // FUN_008854a0 (CRC_A_EBAYSELL)
    const uint8_t status = reply.readByte();
    if ( status != 0u ) {
        const uint16_t garageSlot = reply.readUShort();
        const uint32_t bidID = reply.readUInteger();
        const int32_t slotIndex = ( garageSlot > Garage::kNumSavedCarSlots )
                                      ? 0
                                      : int32_t( garageSlot );
        GarageSlot &slot =
            gpPlayerData->getLoadedSave()->getGarage()->pCars[slotIndex];
        slot.ebayID = bidID;
        if ( slot.state != CarDesc::eState::CDS_PutOnEbay ) {
            slot.state = CarDesc::eState::CDS_PutOnEbay;
            slot.notify( 0u );
        }
        OTDU_LOG_INFO( "CRC_A_EBAYSELL OK (slot %u, listing %u)\n", garageSlot,
                       bidID );

        fetchIdentityBuffer( action, kEbaySellNetBufferMode );
        gpPlayerData->requestSave( 1 );
    } else {
        OTDU_LOG_WARN( "CRC_A_EBAYSELL FAILED\n" );
    }
    notifyDatabaseListener( edNetRPC::AEbaySell(), status, requestID );
}

int32_t GSOnline::sendEbayRemoveSell( const uint32_t bidID ) {
    // FUN_00883f80
    const uint32_t driverID = gpPlayerData->getLoadedSave()->getDriver()->ID;
    if ( driverID == 0xffffffffu ) {
        return -1;
    }

    edStore request;
    request.updateCRC( edNetRPC::REbayRemoveSell() );
    request.writeInteger( int32_t( driverID ) );
    request.writeInteger( int32_t( bidID ) );
    return callDatabase( request, [this]( const edNetActionClient::Reply &reply,
                                          const int32_t requestID ) {
        if ( reply.pReply->getStreamCRC() == edNetRPC::AEbayRemoveSell() ) {
            onEbayRemoveSellComplete( *reply.pReply, reply, requestID );
        }
    } );
}

void GSOnline::onEbayRemoveSellComplete( edStore &reply,
                                         const edNetActionClient::Reply &action,
                                         const int32_t requestID ) {
    // FUN_008854a0 (CRC_A_EBAYREMOVESELL)
    const uint8_t status = reply.readByte();
    if ( status != 0u ) {
        const uint32_t bidID = reply.readUInteger();
        GarageSlot *pSlot =
            ( bidID != 0u )
                ? gpPlayerData->getLoadedSave()->getGarage()->findEbaySlot(
                      bidID )
                : nullptr;
        if ( pSlot != nullptr ) {
            if ( pSlot->state != CarDesc::eState::CDS_None ) {
                pSlot->state = CarDesc::eState::CDS_None;
                pSlot->notify( 0u );
            }
            pSlot->ebayID = 0u;
        }
        OTDU_LOG_INFO( "CRC_A_EBAYREMOVESELL OK (listing %u)\n", bidID );
        fetchIdentityBuffer( action, kEbayNetBufferMode );
    } else {
        OTDU_LOG_WARN( "CRC_A_EBAYREMOVESELL FAILED\n" );
    }
    notifyDatabaseListener( edNetRPC::AEbayRemoveSell(), status, requestID );
}

int32_t GSOnline::sendDriverData( const uint32_t driverID ) {
    // FUN_00884b90
    edStore request;
    request.updateCRC( edNetRPC::RDriverData() );
    request.writeInteger( int32_t( driverID ) );
    return callDatabase( request, [this]( const edNetActionClient::Reply &reply,
                                          const int32_t requestID ) {
        if ( reply.pReply->getStreamCRC() == edNetRPC::ADriverData() ) {
            notifyDatabaseListener( edNetRPC::ADriverData(),
                                    reply.pReply->readByte(), requestID );
        }
    } );
}

static edNetEbay::Query ToWireQuery( EbayQuery &query ) {
    // FUN_00884350 (head) + FUN_004166b0
    if ( query.isAnyBrand() ) {
        query.field_0x08 = 0xffffffffffffffffull;
    } else {
        query.field_0x08 =
            gpDatabase->getGameDB().Databases[6].getHashcodeForPointer(
                query.Brand.pAsRawPointer );
    }

    edNetEbay::Query wire;
    wire.BrandHash = query.field_0x08;
    wire.ModelCarID = query.ModelCarID;
    wire.MaxPrice = query.MaxPrice;
    wire.MinLevel = query.MinLevel;
    wire.Sort = uint8_t( query.Sort );
    wire.bReverse = query.bReverse;
    wire.bWantBikes = query.bWantBikes;
    wire.Group = query.Group;
    OTDU_LOG_DEBUG( "SendEbayQuery sort %d, brandId %llu, modelId %d, "
                    "max_price %d, want_bikes %s, reverse %d, group %s\n",
                    query.Sort, (unsigned long long)wire.BrandHash,
                    wire.ModelCarID, wire.MaxPrice,
                    wire.bWantBikes ? "true" : "false",
                    int32_t( wire.bReverse ), wire.Group.c_str() );
    return wire;
}

int32_t GSOnline::sendEbayQueryCount( EbayQuery &query ) {
    // FUN_00884440
    edStore request;
    request.updateCRC( edNetRPC::REbayQueryCount2Group() );
    ToWireQuery( query ).write( request );
    return callDatabase( request, [this]( const edNetActionClient::Reply &reply,
                                          const int32_t requestID ) {
        if ( reply.pReply->getStreamCRC() == edNetRPC::AEbayQueryCount() ) {
            onEbayCountComplete( *reply.pReply, edNetRPC::AEbayQueryCount(),
                                 requestID );
        }
    } );
}

int32_t GSOnline::sendEbayQuery( EbayQuery &query,
                                 const int32_t first,
                                 const int32_t last ) {
    // FUN_00884350
    edStore request;
    request.updateCRC( edNetRPC::REbayQuery2Group() );
    ToWireQuery( query ).write( request );
    request.writeInteger( first );
    request.writeInteger( last );
    return callDatabase( request, [this]( const edNetActionClient::Reply &reply,
                                          const int32_t requestID ) {
        if ( reply.pReply->getStreamCRC() == edNetRPC::AEbayQuery() ) {
            onEbayListComplete( *reply.pReply, edNetRPC::AEbayQuery(),
                                requestID );
        }
    } );
}

int32_t GSOnline::sendEbayHistoryCount( const bool bSales,
                                        const uint32_t driverID,
                                        EbayQuery &query ) {
    // FUN_008840f0 (sales) / FUN_00884290 (purchases)
    if ( driverID == 0xffffffffu ) {
        return -1;
    }

    const uint16_t replyID = bSales ? edNetRPC::AEbayHistoSellQueryCount()
                                    : edNetRPC::AEbayHistoBuyQueryCount();
    edStore request;
    request.updateCRC( bSales ? edNetRPC::REbayHistoSellQueryCountGroup()
                              : edNetRPC::REbayHistoBuyQueryCountGroup() );
    request.writeInteger( int32_t( driverID ) );
    ToWireQuery( query ).write( request );
    return callDatabase(
        request, [this, replyID]( const edNetActionClient::Reply &reply,
                                  const int32_t requestID ) {
            if ( reply.pReply->getStreamCRC() == replyID ) {
                onEbayCountComplete( *reply.pReply, replyID, requestID );
            }
        } );
}

int32_t GSOnline::sendEbayHistory( const bool bSales,
                                   const uint32_t driverID,
                                   EbayQuery &query,
                                   const int32_t first,
                                   const int32_t last ) {
    // FUN_00884020 (sales) / FUN_008841b0 (purchases)
    if ( driverID == 0xffffffffu ) {
        return -1;
    }

    const uint16_t replyID = bSales ? edNetRPC::AEbayHistoSellQuery()
                                    : edNetRPC::AEbayHistoBuyQuery();
    edStore request;
    request.updateCRC( bSales ? edNetRPC::REbayHistoSellQueryGroup()
                              : edNetRPC::REbayHistoBuyQueryGroup() );
    request.writeInteger( int32_t( driverID ) );
    ToWireQuery( query ).write( request );
    request.writeInteger( first );
    request.writeInteger( last );
    return callDatabase(
        request, [this, replyID]( const edNetActionClient::Reply &reply,
                                  const int32_t requestID ) {
            if ( reply.pReply->getStreamCRC() == replyID ) {
                onEbayListComplete( *reply.pReply, replyID, requestID );
            }
        } );
}

void GSOnline::onEbayCountComplete( edStore &reply,
                                    const uint16_t replyID,
                                    const int32_t requestID ) {
    // FUN_008854a0
    const uint8_t status = reply.readByte();
    EbayList *pList = gpPlayerData->getLoadedSave()->getEbayList();
    pList->NumOffers = reply.readInteger();
    pList->notify( 1u );
    OTDU_LOG_DEBUG( "CRC_A_EBAYQUERYCOUNT nb offer %d\n", pList->NumOffers );
    notifyDatabaseListener( replyID, status, requestID );
}

void GSOnline::onEbayListComplete( edStore &reply,
                                   const uint16_t replyID,
                                   const int32_t requestID ) {
    // FUN_008854a0 (CRC_A_EBAYQUERY)
    const uint8_t status = reply.readByte();
    if ( status == 1u ) {
        const bool bOffers = replyID == edNetRPC::AEbayQuery();
        const bool bSales = replyID == edNetRPC::AEbayHistoSellQuery();
        uint32_t first = reply.readUInteger();
        if ( first == 0xffffffffu ) {
            first = 0u;
        }
        reply.readUInteger();

        EbayList *pList = gpPlayerData->getLoadedSave()->getEbayList();
        const int32_t numOffers = pList->NumOffers;
        pList->clear( true );

        int32_t index = int32_t( first );
        while ( reply.isWithinBounds() ) {
            EbayOffer &offer = pList->getOffer( index );
            edNetEbay::CarInfo car;
            uint32_t id = 0u;
            uint32_t extraID = 0u;
            uint32_t ownerID = 0u;
            uint32_t price = 0u;
            uint16_t carModel = 0u;
            uint16_t date = 0u;
            std::string name;
            if ( bOffers ) {
                edNetEbay::Offer entry;
                entry.read( reply );
                id = entry.BidID;
                ownerID = entry.OwnerID;
                price = entry.Price;
                carModel = entry.CarModel;
                name = entry.OwnerName;
                car = entry.Car;
            } else {
                edNetEbay::HistoryEntry entry;
                entry.read( reply, bSales );
                id = entry.ID;
                extraID = bSales ? entry.OpenBidID : 0u;
                price = entry.Price;
                carModel = entry.CarModel;
                date = entry.Date;
                name = entry.Name;
                car = entry.Car;
            }
            if ( reply.getStatus() != 0 ) {
                break;
            }

            // The alpha bytes are cleared before each entry
            ColorRGBA colors[4];
            for ( int32_t i = 0; i < 4; i++ ) {
                colors[i] = ColorRGBA( car.Colors[i][0], car.Colors[i][1],
                                       car.Colors[i][2], 0 );
            }
            auto toIndex = []( const uint8_t value ) {
                return ( value == 0xffu ) ? -1 : int32_t( value );
            };
            offer.set( id, extraID, ownerID, name.c_str(), carModel, price,
                       date, toIndex( car.PaintIndex ), toIndex( car.RimID ),
                       toIndex( car.InteriorID ), car.PackHashcode,
                       int32_t( car.PaintType ), colors, car.Odometer );
            index++;
        }

        // FUN_0088f9c0
        pList->NumOffers = numOffers;
        pList->FirstOfferIndex = int32_t( first );
        pList->LastOfferIndex = index - 1;
        pList->notify( 2u );
    }
    notifyDatabaseListener( replyID, status, requestID );
}

int32_t GSOnline::sendEbayBuy( const uint32_t driverID,
                               const uint32_t bidID,
                               const uint16_t garageSlot ) {
    // FUN_00883ef0
    if ( driverID == 0xffffffffu ) {
        return -1;
    }

    edStore request;
    request.updateCRC( edNetRPC::REbayBuy() );
    request.writeInteger( int32_t( driverID ) );
    request.writeInteger( int32_t( bidID ) );
    request.writeUShort( garageSlot );
    return callDatabase( request, [this]( const edNetActionClient::Reply &reply,
                                          const int32_t requestID ) {
        if ( reply.pReply->getStreamCRC() == edNetRPC::AEbayBuy() ) {
            onEbayBuyComplete( *reply.pReply, reply, requestID );
        }
    } );
}

void GSOnline::onEbayBuyComplete( edStore &reply,
                                  const edNetActionClient::Reply &action,
                                  const int32_t requestID ) {
    // FUN_008854a0 (CRC_A_EBAYBUY)
    const uint8_t status = reply.readByte();
    if ( status == 0u ) {
        OTDU_LOG_WARN( "CRC_A_EBAYBUY FAILED\n" );
        notifyDatabaseListener( edNetRPC::AEbayBuy(), status, requestID );
        return;
    }

    const uint16_t garageSlot = reply.readUShort();
    const uint32_t paidPrice = reply.readUInteger();
    edNetEbay::SoldCar car;
    car.read( reply );
    OTDU_LOG_INFO( "CRC_A_EBAYBUY OK (car %u, slot %u, price %u)\n",
                   car.ConfigID, garageSlot, paidPrice );

    PlayerSave *pSave = gpPlayerData->getPlayerSave();
    Garage *pGarage = pSave->getGarage();
    int32_t slotIndex =
        ( garageSlot == 0xffffu || garageSlot > Garage::kNumSavedCarSlots )
            ? -1
            : int32_t( garageSlot );
    if ( slotIndex == -1 || pGarage->pCars[slotIndex].isValid() ) {
        slotIndex = pGarage->findFreeSlot( 0ull );
    }

    if ( slotIndex != -1 ) {
        GarageSlot &slot = pGarage->pCars[slotIndex];
        auto toIndex = []( const uint8_t value ) {
            return ( value == 0xffu ) ? -1 : int32_t( value );
        };
        slot.setup( car.ConfigID, toIndex( car.Car.PaintIndex ),
                    toIndex( car.Car.RimID ), toIndex( car.Car.InteriorID ),
                    pSave->allocateCarUniqueID() );
        DBEntryAftermarketPack *pPack =
            gpDatabase->getAftermarketPack( car.Car.PackHashcode );
        if ( pPack != nullptr ) {
            slot.setPack( pPack );
        } else {
            slot.packHashcode = 0xffffffffffffffffull;
        }
        ColorRGBA colors[4];
        for ( int32_t i = 0; i < 4; i++ ) {
            colors[i] = ColorRGBA( car.Car.Colors[i][0], car.Car.Colors[i][1],
                                   car.Car.Colors[i][2], 0 );
        }
        slot.setPaintColors( ePaintType( car.Car.PaintType ), colors[0],
                             colors[1], &colors[2], &colors[3] );
        slot.odometerKms += car.Car.Odometer;

        Driver *pDriver = pSave->getDriver();
        pDriver->setMoneyAndNotify( int32_t( pDriver->getMoney() ) +
                                    int32_t( paidPrice ) );
        DBEntryCarPhysicsData *pEntry =
            gpDatabase->getCarDBEntry( car.ConfigID );
        const bool bBike = pEntry != nullptr && gpDatabase->isBike( pEntry );
        pDriver->addExpense( int32_t( paidPrice ), bBike ? 3 : 2, false );
        pGarage->refreshNumCars();

        fetchIdentityBuffer( action, kEbayNetBufferMode );

        pSave->getExtraChallenges()->countCarTransaction( car.ConfigID, true,
                                                          true );
        AchievementsData *pAchievements = pSave->getAchievements();
        pAchievements->countETradeTransaction();
        pAchievements->notify( 7u, false );
    }
    notifyDatabaseListener( edNetRPC::AEbayBuy(), status, requestID );
}

void GSOnline::tickEbayCheck() {
    // FUN_0087c5c0
    if ( services.UserDatabase.IP == 0u ) {
        return;
    }

    const uint32_t nowMs = uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
    if ( nowMs <= ebayCheckTimeMs ) {
        return;
    }
    sendEbayCheck( gpPlayerData->getLoadedSave()->getDriver()->ID );
    ebayCheckTimeMs = nowMs + uint32_t( gNetConfig.getInt( "GR_DELAY_EBAY" ) );
}

int32_t GSOnline::sendEbayCheck( const uint32_t driverID ) {
    // FUN_00885180
    Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
    uint32_t bidIDs[edNetEbay::kMaxCheckIDs];
    uint32_t numIDs = 0u;
    const uint32_t start = ebayCheckCursor;
    auto collect = [&]( const uint32_t first, const uint32_t end ) {
        for ( uint32_t i = first; i < end; i++ ) {
            const GarageSlot &slot = pGarage->pCars[i];
            if ( slot.state == CarDesc::eState::CDS_PutOnEbay &&
                 numIDs < edNetEbay::kMaxCheckIDs ) {
                bidIDs[numIDs++] = slot.ebayID;
                ebayCheckCursor = i;
            }
        }
    };
    collect( start, Garage::kNumSavedCarSlots );
    collect( 0u, start );
    if ( numIDs == 0u ) {
        return -2;
    }
    ebayCheckCursor = ( ebayCheckCursor + 1u < Garage::kNumSavedCarSlots )
                          ? ebayCheckCursor + 1u
                          : 0u;

    edStore request;
    request.updateCRC( edNetRPC::REbayCheck() );
    request.writeInteger( int32_t( driverID ) );
    for ( uint32_t i = 0; i < numIDs; i++ ) {
        request.writeInteger( int32_t( bidIDs[i] ) );
    }
    return callDatabase( request, [this]( const edNetActionClient::Reply &reply,
                                          const int32_t ) {
        if ( reply.pReply->getStreamCRC() == edNetRPC::AEbayCheck() ) {
            onEbayCheckComplete( *reply.pReply );
        }
    } );
}

static void PostEbayExpiredMail( const GarageSlot &slot ) {
    // FUN_0040be10
    char body[0x108] = {};
    if ( gpMngFlashLocalize != nullptr && slot.getConfig() != nullptr ) {
        gpMngFlashLocalize->setSysVar( "CAR_NAME",
                                       slot.getConfig()->FullName.c_str() );
        gpMngFlashLocalize->makeSentence(
            body, sizeof( body ),
            gpDatabase->getStringByHashcode( 0xb, kEbayExpiredMailHashcode ) );
        gpMngFlashLocalize->clearAllSysVar();
    }

    const time_t nowSeconds = time( nullptr );
    const struct tm *pNow = localtime( &nowSeconds );

    MailMessage message;
    message.Language = GetMailLanguageCode( gpPlayerData->getLanguage() );
    message.Kind = 1;
    message.Category = 1;
    if ( pNow != nullptr ) {
        message.Date = PackSaveDate( uint32_t( pNow->tm_year + 1900 ),
                                     uint32_t( pNow->tm_mon + 1 ),
                                     uint32_t( pNow->tm_mday ) );
    }
    const char *pTitle =
        gpDatabase->getStringByHashcode( 0, kEbayExpiredMailTitleHashcode );
    strncpy( message.Title, ( pTitle != nullptr ) ? pTitle : "",
             MailMessage::kTitleLength - 1u );
    strncpy( message.Body, body, MailMessage::kBodyLength - 1u );
    gpPlayerData->getLoadedSave()->getMailbox()->post( message );
}

static void OnEbayCarSold( GarageSlot &slot ) {
    // FUN_008854a0 (CRC_A_EBAY_CHECK)
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    const uint32_t configID = slot.getCarConfigID();
    DBEntryCarPhysicsData *pEntry = gpDatabase->getCarDBEntry( configID );
    const bool bBike = pEntry != nullptr && gpDatabase->isBike( pEntry );

    pSave->getDriver()->addIncome( slot.price, bBike ? 3 : 2, false );
    pSave->getExtraChallenges()->countCarTransaction( configID, false, true );
    slot.CarDesc::clear();
    slot.ebayID = 0u;

    Garage *pGarage = pSave->getGarage();
    pGarage->refreshNumCars();
    pGarage->notify( 0u );

    AchievementsData *pAchievements = pSave->getAchievements();
    pAchievements->countETradeTransaction();
    pAchievements->notify( 7u, false );

    if ( gpActiveGameMode != nullptr &&
         gpActiveGameMode->getCurrentGameMode() == GM_Garage ) {
        GMGarage *pGarage = static_cast<GMGarage *>( gpActiveGameMode );
        TestDrive::DisplayModalPrompt( false, kEbayCarSoldHashcode, 0xb,
                                       nullptr, pGarage->getExitPopupCallback(),
                                       nullptr, 0, nullptr, true, false,
                                       MPT_Warning, gpFlashMessageBox );
    }
    gpCP2PGameService->getNewsPopup().push(
        P2PNewsPopup::PK_Normal, kEbayCarSoldPopupDurationMs,
        gpDatabase->getStringByHashcode( 0xb, kEbayCarSoldHashcode ) );
}

void GSOnline::onEbayCheckComplete( edStore &reply ) {
    // FUN_008854a0 (CRC_A_EBAY_CHECK)
    if ( reply.readByte() == 0u ) {
        return;
    }

    Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
    while ( reply.isWithinBounds() ) {
        const uint32_t bidID = reply.readUInteger();
        const uint8_t status = reply.readByte();
        if ( reply.getStatus() != 0 ) {
            return;
        }

        GarageSlot *pSlot = pGarage->findEbaySlot( bidID );
        if ( pSlot == nullptr ) {
            continue;
        }

        switch ( status ) {
        case edNetEbay::CS_Sold:
            OTDU_LOG_INFO( "eBay: listing %u sold for %d\n", bidID,
                           pSlot->price );
            OnEbayCarSold( *pSlot );
            break;
        case edNetEbay::CS_Expired:
            OTDU_LOG_INFO( "eBay: listing %u expired\n", bidID );
            if ( pSlot->state != CarDesc::eState::CDS_None ) {
                pSlot->state = CarDesc::eState::CDS_None;
                pSlot->notify( 0u );
            }
            pSlot->ebayID = 0u;
            PostEbayExpiredMail( *pSlot );
            break;
        case edNetEbay::CS_Cancelled:
            OTDU_LOG_INFO( "eBay: listing %u cancelled\n", bidID );
            if ( pSlot->state == CarDesc::eState::CDS_PutOnEbay &&
                 pSlot->getConfig() != nullptr ) {
                pSlot->state = CarDesc::eState::CDS_None;
                pSlot->notify( 0u );
            }
            pSlot->ebayID = 0u;
            break;
        default:
            break;
        }
    }
}

int32_t
GSOnline::findChallengeLeaderboardID( const eChallengeLeaderboard kind,
                                      const uint64_t spotHashcode ) const {
    // FUN_0087b250 (time) / FUN_0087b200 (speed) / FUN_0087b1b0 (race)
    for ( int32_t i = 0; i < numChallengeLeaderboards[kind]; i++ ) {
        if ( challengeLeaderboards[kind][i].SpotHashcode == spotHashcode ) {
            return challengeLeaderboards[kind][i].LeaderboardID;
        }
    }
    return 0;
}

void GSOnline::addChallengeLeaderboard( const eChallengeLeaderboard kind,
                                        const uint64_t spotHashcode,
                                        const int32_t leaderboardID ) {
    // FUN_00983200 / FUN_00983190 / FUN_00983120 (inlined)
    int32_t &count = numChallengeLeaderboards[kind];
    if ( count >= kMaxChallengeLeaderboards[kind] ) {
        return;
    }

    challengeLeaderboards[kind][count].SpotHashcode = spotHashcode;
    challengeLeaderboards[kind][count].LeaderboardID = leaderboardID;
    count++;
}

static constexpr uint32_t kNewsRequestIntervalMs = 1000u;
static constexpr uint32_t kNewsRequestRetries = 4u;
static constexpr int32_t kNewsRequestMode = 1;
static constexpr uint32_t kNewsTitleLength = 0x90u;
static constexpr uint32_t kNewsTextLength = 0x800u;
static constexpr uint32_t kNewsPersonalTextLength = 0x108u;
static constexpr int32_t kNewsTutorialDatabase = 0xb;
static constexpr uint64_t kNewsPersonalTextHashcode = 0x35c2cf4ull;
static constexpr uint64_t kNewsClubJoinedTitleHashcode = 0x57abc4ull;
static constexpr uint64_t kNewsClubLeavingMemberTextHashcode = 0x3517e94ull;
static constexpr uint64_t kNewsClubJoinedMailTitleHashcode = 0x51bc3cull;
static constexpr uint64_t kNewsClubJoinedMailTextHashcode = 0x3731054ull;
static constexpr uint64_t kNewsClubExcludedByPresidentTextHashcode =
    0x5a6ae4ull;
static constexpr uint64_t kNewsClubExcludedByViceTextHashcode = 0x595d5cull;
static constexpr uint64_t kNewsClubDeletedTextHashcode = 0x360c0d4ull;
static constexpr uint64_t kNewsClubNewPresidentTextHashcode = 0x3700314ull;
static constexpr uint64_t kNewsClubExcludedPopupHashcode = 0x605e54ull;
static constexpr uint64_t kNewsClubDeletedPopupHashcode = 0x5ed7b4ull;
static constexpr uint8_t kNewsClubInviteSubKind = 6u;
static constexpr uint32_t kNewsClubPopupDurationMs = 3000u;
static constexpr int32_t kTeamInviteLifeDays = 7;

static void LocalizeNewsText( char *pDest,
                              const size_t maxLength,
                              const edNetNews::LocalizedText &text ) {
    // FUN_0087b980
    pDest[0] = '\0';
    const char *pPositional = nullptr;
    for ( const auto &param : text.Params ) {
        if ( param.first == edNetNews::kPositionalParamName ) {
            pPositional = param.second.c_str();
        } else {
            gpMngFlashLocalize->setSysVar( param.first.c_str(),
                                           param.second.c_str() );
        }
    }

    gpMngFlashLocalize->makeSentenceFromHashcode(
        pDest, maxLength, text.Hashcode, pPositional, nullptr );
    if ( pDest[0] == '\0' ) {
        gpMngFlashLocalize->setDatabaseContext( kNewsTutorialDatabase );
        gpMngFlashLocalize->makeSentenceFromHashcode(
            pDest, maxLength, text.Hashcode, pPositional, nullptr );
        gpMngFlashLocalize->setDatabaseContext( 0 );
    }
    gpMngFlashLocalize->clearAllSysVar();
}

static void GetNewsText( char *pDest,
                         const size_t destLength,
                         const uint32_t maxPlainLength,
                         const edNetNews::LocalizedText &text ) {
    if ( text.Hashcode == 0ull ) {
        const size_t length =
            std::min<size_t>( destLength - 1u, maxPlainLength );
        strncpy( pDest, text.Text.c_str(), length );
        pDest[length] = '\0';
        return;
    }
    LocalizeNewsText( pDest, destLength, text );
}

static void SetDriverClub( Driver *pDriver,
                           const uint32_t teamID,
                           const uint64_t teamSpotHashcode,
                           const char *pClubName ) {
    pDriver->TeamID = teamID;
    pDriver->TeamSpotID = uint32_t( teamSpotHashcode );
    pDriver->field4_0x24 = uint32_t( teamSpotHashcode >> 32 );
    strncpy( pDriver->ClubName, pClubName, Driver::kClubNameLength );
    pDriver->ClubName[Driver::kClubNameLength] = '\0';
}

static GMClub *GetActiveClub() {
    if ( gpTestDriveInstance == nullptr || gpActiveGameMode == nullptr ||
         gpTestDriveInstance->getActiveGameMode() != GM_Club ) {
        return nullptr;
    }
    return static_cast<GMClub *>( gpActiveGameMode );
}

uint16_t GetTeamInviteExpiryDate() {
    // FUN_0087b5a0
    static constexpr uint16_t kDaysPerMonth[12] = { 31, 28, 31, 30, 31, 30,
                                                    31, 31, 30, 31, 30, 31 };
    const time_t nowSeconds = time( nullptr );
    const struct tm *pNow = localtime( &nowSeconds );
    if ( pNow == nullptr ) {
        return 0u;
    }

    uint16_t year = uint16_t( pNow->tm_year + 1900 );
    uint16_t month = uint16_t( pNow->tm_mon + 1 );
    uint16_t day = uint16_t( pNow->tm_mday + kTeamInviteLifeDays );
    const uint16_t monthLength = kDaysPerMonth[month - 1];
    if ( day > monthLength ) {
        day -= monthLength;
        month++;
        if ( month > 12 ) {
            year++;
            month = 1;
        }
    }
    return edNetNews::PackDate( year, month, day );
}

static void LeaveClubFromNews( Driver *pDriver, const uint64_t popupHashcode ) {
    if ( gpScenaric->getClubChallengeKind() == 0 ) {
        SetDriverClub( pDriver, 0u, 0ull, "" );
    } else {
        gpCP2PGameService->getNewsPopup().push(
            P2PNewsPopup::PK_Normal, kNewsClubPopupDurationMs,
            gpDatabase->getStringByHashcode( 0xb, popupHashcode ) );
    }
}

static void ApplyClubNews( const edNetNews::Entry &entry,
                           Driver *pDriver,
                           const bool bSameClub ) {
    // FUN_0087cd70
    if ( entry.SubKind == kNewsClubInviteSubKind ) {
        NewsEntry invite;
        invite.ID = entry.SenderID;
        invite.Kind = bSameClub ? 2u : 1u;
        invite.ExpiryDate = GetTeamInviteExpiryDate();
        invite.Param0 = entry.TeamID;
        invite.Param1 = 0u;
        gpPlayerData->getLoadedSave()->getNewsList()->addTeamInvite( invite );
        if ( GMClub *pClub = GetActiveClub() ) {
            pClub->refreshFriendsListFromNews();
        }
        return;
    }

    const uint64_t textHashcode = entry.Text.Hashcode;
    if ( entry.Title.Hashcode == kNewsClubJoinedTitleHashcode &&
         pDriver->ID != entry.SenderID ) {
        if ( pDriver->ID != entry.TargetID ) {
            if ( GMClub *pClub = GetActiveClub() ) {
                pClub->refreshFriendsListFromNews();
            }
            return;
        }

        const bool bSameTeam = pDriver->TeamID == entry.TeamID;
        SetDriverClub( pDriver, entry.TeamID, entry.SpotHashcode,
                       entry.ClubName.c_str() );
        Spots &spots = gpScenaric->getSpotList();
        DiscoverSpotRoad( spots.getWorldSpotChecked(
            spots.getSpotMapIndex( entry.SpotHashcode ) ) );
        gpPlayerData->getLoadedSave()->getAchievements()->notify( 4u, false );
        GMClub *pClub = GetActiveClub();
        if ( !bSameTeam && pClub != nullptr ) {
            gpScenaric->setClubChallengeKind( 0 );
            pClub->requestLocalMember();
        }
        return;
    }

    if ( textHashcode == kNewsClubExcludedByPresidentTextHashcode ||
         textHashcode == kNewsClubExcludedByViceTextHashcode ) {
        const bool bOtherTeam = pDriver->TeamID != entry.TeamID;
        LeaveClubFromNews( pDriver, kNewsClubExcludedPopupHashcode );
        GMClub *pClub = GetActiveClub();
        if ( !bOtherTeam && pClub != nullptr ) {
            pClub->refreshImInClubFromNews( false );
        }
        return;
    }

    if ( textHashcode == kNewsClubLeavingMemberTextHashcode ) {
        GMClub *pClub = GetActiveClub();
        if ( pDriver->ID != entry.TargetID && pClub != nullptr ) {
            pClub->refreshFriendsListFromNews();
        }
        return;
    }

    if ( textHashcode == kNewsClubDeletedTextHashcode ) {
        if ( pDriver->ID == entry.SenderID ) {
            return;
        }
        const bool bOtherTeam = pDriver->TeamID != entry.TeamID;
        LeaveClubFromNews( pDriver, kNewsClubDeletedPopupHashcode );
        GMClub *pClub = GetActiveClub();
        if ( !bOtherTeam && pClub != nullptr ) {
            pClub->refreshClubDeletedFromNews();
        }
        return;
    }

    GMClub *pClub = GetActiveClub();
    if ( textHashcode == kNewsClubNewPresidentTextHashcode &&
         pDriver->ID != entry.SenderID && pClub != nullptr ) {
        pClub->refreshNewPresidentFromNews( entry.TargetID );
    }
}

void GSOnline::refreshNews() {
    // FUN_0087c9c0
    const Driver *pDriver = gpScenaric->getLocalPlayer().getDriver();
    if ( services.News.IP == 0u || pDriver == nullptr ||
         gpTestDriveInstance->getActiveGameMode() == GM_Login ) {
        return;
    }

    if ( newsState == NS_Idle ) {
        const uint32_t nowMs = GetTickCountMs();
        if ( newsPollDeadlineMs < nowMs && !field_0xa713 ) {
            if ( sendGetLastNewsBuffer(
                     pDriver->ID, pDriver->TeamID,
                     GetMailLanguageCode( gpPlayerData->getLanguage() ),
                     kNewsRequestMode, pDriver->LastNewsID ) ) {
                newsState = NS_WaitingReply;
            }
            newsPollDeadlineMs =
                nowMs + uint32_t( gNetConfig.getInt( bNewsFastPolling
                                                         ? "GR_DELAY_NEWS_FAST"
                                                         : "GR_DELAY_NEWS" ) );
            return;
        }
    }

    if ( newsState != NS_WaitingReply || !newsReply.bDone || field_0xa713 ) {
        return;
    }

    if ( !newsReply.bSuccess ) {
        OTDU_LOG_DEBUG( "GServiceOnline::RefreshNews()->switching to "
                        "StandardPolling\n" );
        newsState = NS_Idle;
        bNewsFastPolling = false;
        OTDU_LOG_DEBUG( "GServiceOnline::RefreshNews GetLastNewsBuffer "
                        "FAILED\n" );
        return;
    }

    newsState = NS_Idle;
    bNewsFastPolling = newsReply.NumNews >= 2u;
    if ( newsReply.NumNews != 0u ) {
        newsBuffer.assign( newsReply.BufferSize, 0u );
        gpCP2PGameService->getNetBufferClient().getNetBuffer(
            services.News, newsReply.BufferID, newsBuffer.data(),
            newsReply.BufferSize,
            [this]( const bool bDownloaded ) {
                onNewsDownloaded( bDownloaded );
            },
            uint64_t( MonotonicToMs( GetTimeMonotonic() ) ) );
        newsState = NS_Downloading;
    }

    OTDU_LOG_DEBUG( "GServiceOnline::RefreshNews GetLastNewsBuffer nbnews %u "
                    "OK (%s polling)\n",
                    newsReply.NumNews, bNewsFastPolling ? "fast" : "standard" );
    newsReply = NewsReplyStatus();
}

bool GSOnline::sendGetLastNewsBuffer( const uint32_t driverID,
                                      const uint32_t teamID,
                                      const uint32_t languageCode,
                                      const int32_t mode,
                                      const uint32_t lastNewsID ) {
    // FUN_00878030
    newsReply = NewsReplyStatus();
    if ( services.News.IP == 0u ) {
        return false;
    }

    edStore request;
    request.updateCRC( edNetRPC::RGetLastNewsBuffer() );
    request.writeInteger( int32_t( driverID ) );
    request.writeInteger( int32_t( teamID ) );
    request.writeInteger( int32_t( languageCode ) );
    request.writeInteger( mode );
    request.writeInteger( int32_t( lastNewsID ) );

    gpCP2PGameService->getActionClient().callAction(
        services.News, request,
        [this]( const edNetActionClient::Reply &reply ) {
            // 0x873400
            newsReply.bDone = true;
            newsReply.bSuccess = false;
            if ( reply.Result != edNetActionClient::CR_Success ||
                 reply.pReply == nullptr ||
                 reply.pReply->getStreamCRC() !=
                     edNetRPC::AGetLastNewsBuffer() ) {
                return;
            }

            edStore &stream = *reply.pReply;
            newsReply.Status = stream.readByte();
            if ( newsReply.Status != 0u ) {
                return;
            }
            stream.readUInteger();
            newsReply.NumNews = stream.readUInteger();
            newsReply.BufferID = reply.BufferID;
            newsReply.BufferSize = reply.BufferSize;
            newsReply.bSuccess = true;
        },
        uint64_t( MonotonicToMs( GetTimeMonotonic() ) ), kNewsRequestIntervalMs,
        kNewsRequestRetries );
    return true;
}

void GSOnline::onNewsDownloaded( const bool bSuccess ) {
    // FUN_0087cd70
    if ( !bSuccess ) {
        OTDU_LOG_WARN( "in edNetServiceNetBufferNews::OnTransferComplete "
                       "transfer failed\n" );
    } else {
        edStore stream;
        stream.bindExternalBuffer( newsBuffer.data(),
                                   uint32_t( newsBuffer.size() ) );
        std::vector<edNetNews::Entry> entries;
        edNetNews::ParseBuffer( stream, entries );

        IPlayerData *pSave = gpPlayerData->getLoadedSave();
        Driver *pDriver = pSave->getDriver();
        uint32_t maxNewsID = 0u;
        for ( const edNetNews::Entry &entry : entries ) {
            maxNewsID = std::max( maxNewsID, entry.NewsID );
            if ( entry.Kind == edNetNews::K_OldClub ) {
                OTDU_LOG_DEBUG( "edNetServiceNetBufferNews::OnTransferComplete"
                                "() ==> Old Club news received, IGNORED!\n" );
                continue;
            }

            char title[kNewsTitleLength] = {};
            char text[kNewsTextLength] = {};
            GetNewsText( title, sizeof( title ), edNetNews::kMaxTitleLength,
                         entry.Title );
            GetNewsText( text, sizeof( text ), edNetNews::kMaxTextLength,
                         entry.Text );

            const bool bSameClub = pDriver->TeamID == entry.TeamID;
            bool bSkipMail = false;
            MailMessage mail;
            if ( entry.Kind == edNetNews::K_Personal ) {
                char personal[kNewsPersonalTextLength] = {};
                gpMngFlashLocalize->setDatabaseContext( kNewsTutorialDatabase );
                gpMngFlashLocalize->setSysVar( "PERSO", title );
                gpMngFlashLocalize->makeSentenceFromHashcode(
                    personal, sizeof( personal ), kNewsPersonalTextHashcode,
                    nullptr );
                gpMngFlashLocalize->clearAllSysVar();
                gpMngFlashLocalize->setDatabaseContext( 0 );
                mail.set( 0xffffffffu, 1, 1, entry.Date, title, personal, "",
                          -1, 0ull, "", "", 0u, 0u, 0u, false, false );
            } else {
                if ( entry.Title.Hashcode == kNewsClubJoinedTitleHashcode &&
                     pDriver->ID == entry.TargetID ) {
                    edNetNews::LocalizedText joinedTitle;
                    joinedTitle.Hashcode = kNewsClubJoinedMailTitleHashcode;
                    joinedTitle.Params = {
                        { "CLUB_NAME", "" }
                    };
                    LocalizeNewsText( title, sizeof( title ), joinedTitle );

                    edNetNews::LocalizedText joinedText;
                    joinedText.Hashcode = kNewsClubJoinedMailTextHashcode;
                    joinedText.Params = {
                        { "CLUBNAME", entry.ClubName }
                    };
                    LocalizeNewsText( text, sizeof( text ), joinedText );

                    strncpy( pDriver->ClubName, entry.ClubName.c_str(),
                             Driver::kClubNameLength );
                    pDriver->ClubName[Driver::kClubNameLength] = '\0';
                }
                if ( entry.Text.Hashcode ==
                         kNewsClubLeavingMemberTextHashcode &&
                     pDriver->ID == entry.TargetID ) {
                    bSkipMail = true;
                }
                mail.set( 0xffffffffu, entry.Kind, entry.SubKind, entry.Date,
                          title, text, entry.Line1.c_str(), -1,
                          entry.SpotHashcode, entry.SenderName.c_str(),
                          entry.ClubName.c_str(), entry.SenderID, pDriver->ID,
                          entry.TeamID, bSameClub, false );
            }

            bool bPostMail = true;
            if ( entry.Kind == edNetNews::K_Kind2 ) {
                bPostMail = gpPlayerData->getOnlineOp( 6 );
            } else if ( entry.Kind == edNetNews::K_Personal ) {
                bPostMail = gpPlayerData->getOnlineOp( 8 );
            } else if ( entry.Kind == edNetNews::K_Club ) {
                bPostMail = gpPlayerData->getOnlineOp( 5 ) && !bSkipMail;
            }
            if ( bPostMail ) {
                pSave->getMailbox()->post( mail );
                OTDU_LOG_DEBUG( "News %u mailed (kind %d, layout %d): %d "
                                "visible mail(s)\n",
                                entry.NewsID, mail.Kind, mail.Category,
                                pSave->getMailbox()->getNumVisibleMessages() );
            }

            if ( entry.Kind == edNetNews::K_Club &&
                 gpPlayerData->getOnlineOp( 5 ) ) {
                ApplyClubNews( entry, pDriver, bSameClub );
                OTDU_LOG_DEBUG(
                    "Club news %u: team %u, club '%s', %u team invite(s)\n",
                    entry.NewsID, pDriver->TeamID, pDriver->ClubName,
                    pSave->getNewsList()->NumTeamInvites );
            }

            OTDU_LOG_DEBUG( "in edNetServiceNetBufferNews::OnTransferComplete "
                            "newsid %u title %s text %s\n",
                            entry.NewsID, title, text );
        }

        if ( pDriver->LastNewsID < maxNewsID ) {
            pDriver->LastNewsID = maxNewsID;
        }
        OTDU_LOG_DEBUG( "in edNetServiceNetBufferNews::OnTransferComplete "
                        "transfer OK (%u news)\n",
                        uint32_t( entries.size() ) );
    }

    newsState = NS_Idle;
    gpPlayerData->requestSave( 2 );
}

void GSOnline::countClubSidePlayers( int32_t &outHostSide,
                                     int32_t &outJoinSide ) const {
    // FUN_0087b810
    outHostSide = 0;
    outJoinSide = 0;
    const ClubChallengeContext &context = clubChallengeContext;
    for ( int32_t slot = 0; slot < CP2PGameService::kMaxPlayers; slot++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( slot );
        if ( pPlayer == nullptr || !pPlayer->isActive() ) {
            continue;
        }
        const uint32_t userID = pPlayer->getUserID();
        bool bFound = false;
        for ( const uint32_t id : context.HostSideUserIDs ) {
            if ( id == userID ) {
                outHostSide++;
                bFound = true;
                break;
            }
        }
        if ( bFound ) {
            continue;
        }
        for ( const uint32_t id : context.JoinSideUserIDs ) {
            if ( id == userID ) {
                outJoinSide++;
                break;
            }
        }
    }
}

static uint32_t GetCustomChallengeUserID() {
    return gpPlayerData->getLoadedSave()->getDriver()->ID;
}

int32_t GSOnline::callCustomChallenge( const edStore &request ) {
    // FUN_00883860..FUN_00883e10
    static constexpr uint32_t kTimeoutMs = 5000u;
    return callDatabase(
        request,
        [this]( const edNetActionClient::Reply &reply,
                const int32_t requestID ) {
            onCustomChallengeReply( reply.pReply, requestID );
        },
        kTimeoutMs, 1u, true );
}

void GSOnline::resetStringCheck() {
    // FUN_00871aa0
    stringCheck = StringCheck();
}

bool GSOnline::sendCheckString( const uint32_t driverID, const char *pText ) {
    // FUN_00871940 (body relocated to FUN_016ad765)
    if ( services.Check.IP == 0u ) {
        OTDU_LOG_WARN( "CSysMessageMgr::CheckStringForProfanity() "
                       "=>IsCheckServerAvailable = False\n" );
        stringCheck.bDone = true;
        stringCheck.bSuccess = false;
        return false;
    }
    edStore request;
    request.updateCRC( edNetRPC::CheckRCheckString() );
    request.writeInteger( int32_t( driverID ) );
    request.writeString( pText );
    const uint32_t requestID = gpCP2PGameService->getActionClient().callAction(
        services.Check, request,
        [this]( const edNetActionClient::Reply &reply ) {
            // FUN_00871a30
            const bool bSuccess = reply.Result == edNetActionClient::CR_Success;
            stringCheck.bAnswered = false;
            stringCheck.bProfane = false;
            stringCheck.bDone = true;
            stringCheck.bSuccess = bSuccess;
            if ( bSuccess ) {
                if ( reply.pReply != nullptr &&
                     reply.pReply->getStreamCRC() ==
                         edNetRPC::CheckACheckString() ) {
                    stringCheck.bProfane = reply.pReply->readByte() > 0u;
                } else {
                    stringCheck.bSuccess = false;
                }
            }
            stringCheck.bAnswered = true;
        },
        uint64_t( MonotonicToMs( GetTimeMonotonic() ) ) );
    if ( requestID == 0u ) {
        OTDU_LOG_WARN( "CSysMessageMgr::CheckStringForProfanity() =>FAILED no "
                       "more Action Available\n" );
        stringCheck.bDone = true;
        stringCheck.bSuccess = false;
        return false;
    }
    return true;
}

int32_t GSOnline::sendGetDriverInfos( const uint32_t driverID ) {
    // FUN_00884b10
    static constexpr uint32_t kTimeoutMs = 5000u;
    if ( driverID == 0xffffffffu ) {
        return -1;
    }
    edStore request;
    request.updateCRC( edNetRPC::RGetDriverInfos() );
    request.writeInteger( int32_t( driverID ) );
    return callDatabase(
        request,
        [this]( const edNetActionClient::Reply &reply,
                const int32_t requestID ) {
            onGetDriverInfosReply( *reply.pReply, requestID );
        },
        kTimeoutMs, 1u );
}

void GSOnline::onGetDriverInfosReply( edStore &reply,
                                      const int32_t requestID ) {
    // FUN_008854a0
    edNetCustomChallenge::DriverInfosReply answer;
    answer.parse( reply );
    if ( answer.Status != 0u ) {
        *gpPlayerData->getLoadedSave()->getDriverInfos() = answer.Infos;
    }
    notifyDatabaseListener( uint16_t( reply.getStreamCRC() ), answer.Status,
                            requestID );
}

int32_t GSOnline::sendCustomChallengeIsValid() {
    // FUN_00883ac0
    const uint32_t userID = GetCustomChallengeUserID();
    if ( userID == 0xffffffffu ) {
        return -1;
    }
    edStore request;
    request.updateCRC( edNetRPC::RCustomChallengeIsValid() );
    request.writeInteger( int32_t( userID ) );
    return callCustomChallenge( request );
}

int32_t GSOnline::sendCustomChallengeSet( const uint32_t duration,
                                          const uint32_t fee,
                                          const uint32_t reward,
                                          const uint32_t field4,
                                          const char *pName,
                                          const uint32_t gameType,
                                          const uint32_t field7 ) {
    // FUN_00883e10
    edNetCustomChallenge::SetRequest set;
    set.UserID = GetCustomChallengeUserID();
    if ( set.UserID == 0xffffffffu ) {
        return -1;
    }
    set.Duration = duration;
    set.Fee = fee;
    set.Reward = reward;
    set.Field4 = field4;
    set.Name = pName;
    set.GameType = gameType;
    set.Field7 = field7;
    edStore request;
    request.updateCRC( edNetRPC::ECustomChallengeSet() );
    set.write( request );
    return callCustomChallenge( request );
}

int32_t GSOnline::sendCustomChallengeClear() {
    // FUN_00883bf0
    const uint32_t userID = GetCustomChallengeUserID();
    if ( userID == 0xffffffffu ) {
        return -1;
    }
    edStore request;
    request.updateCRC( edNetRPC::ECustomChallengeClear() );
    request.writeInteger( int32_t( userID ) );
    return callCustomChallenge( request );
}

int32_t GSOnline::sendCustomChallengeCount() {
    // FUN_00883a30
    const uint32_t userID = GetCustomChallengeUserID();
    if ( userID == 0xffffffffu ) {
        return -1;
    }
    edStore request;
    request.updateCRC( edNetRPC::RCustomChallengeCount() );
    request.writeInteger( int32_t( userID ) );
    return callDatabase(
        request,
        [this]( const edNetActionClient::Reply &reply,
                const int32_t requestID ) {
            onCustomChallengeReply( reply.pReply, requestID );
        },
        uint32_t( gNetConfig.getFloat( "DRIVEIN_REQUEST_TIMEOUT" ) * 1000.0f ),
        uint32_t( Max( gNetConfig.getInt( "DRIVEIN_REQUEST_RETRY" ), 1 ) ),
        true );
}

int32_t GSOnline::sendCustomChallengeList( const uint32_t startAt,
                                           const uint32_t pageSize ) {
    // FUN_00883980
    const uint32_t userID = GetCustomChallengeUserID();
    if ( userID == 0xffffffffu ) {
        return -1;
    }
    edStore request;
    request.updateCRC( edNetRPC::RCustomChallengeList() );
    request.writeInteger( int32_t( userID ) );
    request.writeInteger( int32_t( startAt ) );
    request.writeInteger( int32_t( pageSize ) );
    return callDatabase(
        request,
        [this]( const edNetActionClient::Reply &reply,
                const int32_t requestID ) {
            onCustomChallengeReply( reply.pReply, requestID );
        },
        uint32_t( gNetConfig.getFloat( "DRIVEIN_REQUEST_TIMEOUT" ) * 1000.0f ),
        uint32_t( Max( gNetConfig.getInt( "DRIVEIN_REQUEST_RETRY" ), 1 ) ),
        true );
}

int32_t GSOnline::sendCustomChallengeParticipate( const uint32_t challengeID ) {
    // FUN_00883b50
    const uint32_t userID = GetCustomChallengeUserID();
    if ( userID == 0xffffffffu ) {
        return -1;
    }
    edStore request;
    request.updateCRC( edNetRPC::ECustomChallengeParticipate() );
    request.writeInteger( int32_t( userID ) );
    request.writeInteger( int32_t( challengeID ) );
    return callCustomChallenge( request );
}

int32_t GSOnline::sendCustomChallengeSetTime( const uint32_t challengeID,
                                              const uint32_t score,
                                              const uint32_t carID,
                                              const uint32_t igeCRC ) {
    // FUN_00883d50
    edNetCustomChallenge::TimeRequest time;
    time.UserID = GetCustomChallengeUserID();
    if ( time.UserID == 0xffffffffu ) {
        return -1;
    }
    time.ChallengeID = challengeID;
    time.Score = score;
    time.CarID = carID;
    time.IGECRC = igeCRC;
    edStore request;
    request.updateCRC( edNetRPC::RCustomChallengeSetTime() );
    time.write( request );
    return callCustomChallenge( request );
}

int32_t
GSOnline::sendCustomChallengeSetCheckpoints( const uint32_t challengeID,
                                             const uint32_t score,
                                             const uint32_t carID,
                                             const uint32_t *pCheckpoints,
                                             const uint32_t igeCRC ) {
    // FUN_00883c70
    edNetCustomChallenge::CheckpointsRequest checkpoints;
    checkpoints.UserID = GetCustomChallengeUserID();
    if ( checkpoints.UserID == 0xffffffffu ) {
        return -1;
    }
    checkpoints.ChallengeID = challengeID;
    checkpoints.Score = score;
    checkpoints.CarID = carID;
    memcpy( checkpoints.Checkpoints, pCheckpoints,
            sizeof( checkpoints.Checkpoints ) );
    checkpoints.IGECRC = igeCRC;
    edStore request;
    request.updateCRC( edNetRPC::RCustomChallengeSetCP() );
    checkpoints.write( request );
    return callCustomChallenge( request );
}

int32_t
GSOnline::sendCustomChallengeRequestCheckpoints( const uint32_t challengeID ) {
    // FUN_00883860
    const uint32_t userID = GetCustomChallengeUserID();
    if ( userID == 0xffffffffu ) {
        return -1;
    }
    edStore request;
    request.updateCRC( edNetRPC::RCustomChallengeRequestCP() );
    request.writeInteger( int32_t( userID ) );
    request.writeInteger( int32_t( challengeID ) );
    return callCustomChallenge( request );
}

int32_t GSOnline::sendCustomChallengeCheck( const uint32_t driverID ) {
    // FUN_00883900
    if ( driverID == 0xffffffffu ) {
        return -1;
    }
    edStore request;
    request.updateCRC( edNetRPC::RCustomChallengeCheck() );
    request.writeInteger( int32_t( driverID ) );
    return callCustomChallenge( request );
}

void GSOnline::tickCustomChallengeCheck() {
    // FUN_0087be70
    const uint32_t nowMs = CP2PGameService::GetTimeMs();
    if ( nowMs <= customChallengeCheckTimeMs ) {
        return;
    }
    customChallengeCheckTimeMs =
        nowMs + uint32_t( gNetConfig.getInt( "GR_DELAY_CUSTOMCHA" ) );
    sendCustomChallengeCheck( GetCustomChallengeUserID() );
}

static void
PostCustomChallengeResult( const edNetCustomChallenge::CheckRecord &record ) {
    // FUN_00887240
    static constexpr double kWinnerShare = 0.9; // DAT_00f417c8
    static constexpr uint64_t kCreatorTitleHashcode = 0x5b5544ull;
    static constexpr uint64_t kCreatorBodyHashcode = 0x5cdbe4ull;
    static constexpr uint64_t kWinnerTitleHashcode = 0x5e6284ull;
    static constexpr uint64_t kWinnerBodyHashcode = 0x5fe924ull;
    static constexpr int32_t kMenusDatabase = 0xb;

    const uint8_t kind = record.Kind;
    const bool bCreator = ( kind == 1u || kind == 3u );
    const bool bWinner = ( kind == 2u || kind == 4u );
    if ( !bCreator && !bWinner ) {
        return;
    }

    const int32_t winnerShare =
        int32_t( int64_t( double( record.Field4 ) * kWinnerShare ) );
    const int32_t amount =
        bCreator ? int32_t( record.Field4 ) - winnerShare : winnerShare;

    char popularityText[8];
    snprintf( popularityText, sizeof( popularityText ), "%d",
              int32_t( record.Field5 ) - 1 );
    char rewardText[32];
    FormatMoneyString( rewardText, amount );
    char scoreText[32];
    const bool bSpeed = ( kind == 3u || kind == 4u );
    FormatDriveInScore( scoreText, sizeof( scoreText ),
                        bSpeed ? edNetCustomChallenge::GT_Speed
                               : edNetCustomChallenge::GT_TimeAttack,
                        record.Field2 );

    const time_t nowSeconds = time( nullptr );
    const struct tm *pNow = localtime( &nowSeconds );
    const uint16_t date = ( pNow != nullptr )
                              ? PackSaveDate( uint32_t( pNow->tm_year + 1900 ),
                                              uint32_t( pNow->tm_mon + 1 ),
                                              uint32_t( pNow->tm_mday ) )
                              : 0u;

    char body[0x108] = {};
    if ( gpMngFlashLocalize != nullptr ) {
        if ( bCreator ) {
            gpMngFlashLocalize->setDatabaseContext( kMenusDatabase );
        }
        gpMngFlashLocalize->setSysVar( "NAME", record.Text.c_str() );
        gpMngFlashLocalize->setSysVar( "POPULARITY", popularityText );
        gpMngFlashLocalize->setSysVar( "BESTTIME", scoreText );
        gpMngFlashLocalize->setSysVar( "REWARD", rewardText );
        if ( bCreator ) {
            gpMngFlashLocalize->makeSentenceFromHashcode(
                body, sizeof( body ), kCreatorBodyHashcode, 0 );
        } else {
            gpMngFlashLocalize->makeSentence(
                body, sizeof( body ),
                gpDatabase->getStringByHashcode( kMenusDatabase,
                                                 kWinnerBodyHashcode ) );
        }
        gpMngFlashLocalize->clearAllSysVar();
        if ( bCreator ) {
            gpMngFlashLocalize->setDatabaseContext( 0 );
        }
    }

    MailMessage message;
    message.Language = GetMailLanguageCode( gpPlayerData->getLanguage() );
    message.Kind = 1;
    message.Category = 1;
    message.Date = date;
    const char *pTitle = gpDatabase->getStringByHashcode(
        kMenusDatabase,
        bCreator ? kCreatorTitleHashcode : kWinnerTitleHashcode );
    strncpy( message.Title, ( pTitle != nullptr ) ? pTitle : "",
             MailMessage::kTitleLength - 1u );
    strncpy( message.Body, body, MailMessage::kBodyLength - 1u );

    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    if ( gpPlayerData->getOnlineOp( 8 ) ) {
        pSave->getMailbox()->post( message );
    }

    SavedExtraChallenges *pStats = pSave->getExtraChallenges();
    if ( bWinner ) {
        pStats->countCustomChallenge( true );
    }
    pStats->addCounter( CounterIndex( 0xf094 ), amount );
    Driver *pDriver = pSave->getDriver();
    pDriver->setMoneyAndNotify( int32_t( pDriver->getMoney() ) + amount );
    if ( bWinner ) {
        if ( record.Field5 > 1u ) {
            pSave->getAchievements()->countCustomChallengeWon();
        }
        pSave->getAchievements()->notify( 7u, false );
    }
}

void GSOnline::onCustomChallengeReply( edStore *pReply,
                                       const int32_t requestID ) {
    // FUN_008854a0 (custom challenge answers)
    if ( pReply == nullptr ) {
        notifyDatabaseListener( 0u, 1u, requestID );
        return;
    }
    edStore &reply = *pReply;
    DriveInData &data = gpScenaric->getDriveInData();
    const uint16_t replyID = uint16_t( reply.getStreamCRC() );

    if ( replyID == edNetRPC::ACustomChallengeIsValid() ) {
        edNetCustomChallenge::ValidReply valid;
        valid.parse( reply );
        data.bOwnValid = valid.bValid;
        data.Popularity = valid.Popularity;
        strncpy( data.pName, valid.Name.c_str(), sizeof( data.pName ) - 1 );
        data.pName[sizeof( data.pName ) - 1] = '\0';
        data.TimeLeft = valid.TimeLeft;
        data.OwnFee = valid.Fee;
        data.OwnReward = valid.Reward;
        data.OwnGameType = valid.GameType;
        // Retail answers no listener here
        data.bOwnAnswered = true;
        return;
    }

    uint8_t status = 1u;
    if ( replyID == edNetRPC::ACustomChallengeSetTime() ||
         replyID == edNetRPC::ACustomChallengeSetCP() ) {
        edNetCustomChallenge::TimeReply time;
        time.parse( reply );
        status = time.Status;
        if ( time.BestScore != 0u ) {
            data.BestScore = time.BestScore;
        }
        data.BestDriverID = time.BestDriverID;
    } else if ( replyID == edNetRPC::ACustomChallengeCount() ) {
        customChallengeCount = reply.readUInteger();
    } else if ( replyID == edNetRPC::ACustomChallengeList() ) {
        customChallengeList.parse( reply );
        status = customChallengeList.Status;
    } else if ( replyID == edNetRPC::ACustomChallengeCheck() ) {
        while ( reply.isWithinBounds() ) {
            edNetCustomChallenge::CheckRecord record;
            if ( !record.parse( reply ) ) {
                break;
            }
            PostCustomChallengeResult( record );
        }
    } else if ( replyID == edNetRPC::ACustomChallengeRequestCP() ) {
        memset( data.pCheckpoints, 0, sizeof( data.pCheckpoints ) );
        for ( uint32_t i = 0;
              i < DriveInData::kMaxCheckpoints && reply.isWithinBounds();
              i++ ) {
            data.pCheckpoints[i] = reply.readUInteger();
        }
    }
    notifyDatabaseListener( replyID, status, requestID );
}
