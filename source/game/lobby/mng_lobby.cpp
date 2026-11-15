#include "shared.h"
#include "mng_lobby.h"

#include "gm_lobby.h"

#include "tdu_instance.h"
#include "core/time.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/movie_player.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/spots.h"
#include "player_data/saved_garage.h"
#include "player_data/player_data_interface.h"
#include "player_data/gs_playerdata.h"
#include "game/vehicle/vehicle_base.h"
#include "game/vehicle/gs_car_state.h"
#include "game/vehicle/car_state.h"
#include "game/scenaric/local_player.h"
#include "game/scenaric/entity/entity_driver.h"
#include "game/game_mechanism.h"
#include "online/gs_online.h"
#include "online/p2p_game_service.h"
#include "ai/gs_ai.h"
#include "database/gs_database.h"
#include "database/db_car_physics_data.h"
#include "game/vehicle/car_desc.h"
#include "filesystem/gs_file.h"
#include "online/lobby_network_service.h"
#include "online/ed_net_gamespy_manager.h"
#include "physics/vehicle/physics_vehicle.h"
#include "flash/implementation/flash_sprite.h"

static constexpr FlashMessage kMsgIgnorePlayer = FlashMessage( "igpl" );
static constexpr FlashMessage kMsgConnectGameList = FlashMessage( "cogl" );
static constexpr FlashMessage kMsgCancelParams = FlashMessage( "capa" );
static constexpr FlashMessage kMsgChangeVehicle = FlashMessage( "case" );
static constexpr FlashMessage kMsgPlayerInfoIn = FlashMessage( "piin" );
static constexpr FlashMessage kMsgChangePlayer = FlashMessage( "chpl" );
static constexpr FlashMessage kMsgChangeSettings = FlashMessage( "chse" );
static constexpr FlashMessage kMsgGoClub = FlashMessage( "gocb" );
static constexpr FlashMessage kMsgFriendRequest = FlashMessage( "frre" );
static constexpr FlashMessage kMsgGoChallenge = FlashMessage( "goch" );
static constexpr FlashMessage kMsgGoSpot = FlashMessage( "gosp" );
static constexpr FlashMessage kMsgHostQuit = FlashMessage( "hoqu" );
static constexpr FlashMessage kMsgHostQuitClub = FlashMessage( "hscb" );
static constexpr FlashMessage kMsgHostGame = FlashMessage( "hoga" );
static constexpr FlashMessage kMsgHostLaunch = FlashMessage( "host" );
static constexpr FlashMessage kMsgQuickMatch = FlashMessage( "qkma" );
static constexpr FlashMessage kMsgPlayerQuit = FlashMessage( "plqu" );
static constexpr FlashMessage kMsgPlayerQuitClub = FlashMessage( "jscb" );
static constexpr FlashMessage kMsgPlayerInfoOut = FlashMessage( "piou" );
static constexpr FlashMessage kMsgPrivateChat = FlashMessage( "prca" );
static constexpr FlashMessage kMsgNoChat = FlashMessage( "neca" );
static constexpr FlashMessage kMsgQuickGame = FlashMessage( "qkga" );
static constexpr FlashMessage kMsgSavePrefs = FlashMessage( "sapr" );
static constexpr FlashMessage kMsgReady = FlashMessage( "redy" );
static constexpr FlashMessage kMsgRefresh = FlashMessage( "refr" );
static constexpr FlashMessage kMsgSelectGame = FlashMessage( "sega" );
static constexpr FlashMessage kMsgVgcd = FlashMessage( "vgcd" );
static constexpr FlashMessage kMsgKick = FlashMessage( "kick" );
static constexpr FlashMessage kMsgRentalReturnCreate = FlashMessage( "ircr" );
static constexpr FlashMessage kMsgRentalReturnJoin = FlashMessage( "ircj" );
static constexpr FlashMessage kMsgInPlayerList = FlashMessage( "inpl" );

// Handled by other listeners: MngLobby only swallows them.
static constexpr FlashMessage kIgnoredMessages[] = {
    FlashMessage( "caqk" ), FlashMessage( "bona" ), FlashMessage( "afbo" ),
    FlashMessage( "boin" ), FlashMessage( "boou" ), FlashMessage( "chop" ),
    FlashMessage( "chau" ), FlashMessage( "goic" ), FlashMessage( "falo" ),
    FlashMessage( "gogp" ), FlashMessage( "noic" ), FlashMessage( "newb" ),
    FlashMessage( "noch" ), FlashMessage( "inou" ), FlashMessage( "info" ),
    FlashMessage( "inic" ) };

static uint32_t GetTickCountMs() {
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

LobbyListPlayer::LobbyListPlayer() {
    clear();
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        Ranks[i] = i;
    }
}

void LobbyListPlayer::clear() {
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        Slots[i] = -1;
    }
}

void LobbyListPlayer::sortByLobbyScore() {
    // FUN_00755c10
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        Ranks[i] = i;
    }
    if ( gOnline.isRankedSession() ) {
        return;
    }

    for ( int32_t i = 0; i < kMaxPlayers - 1; i++ ) {
        for ( int32_t j = i + 1; j < kMaxPlayers; j++ ) {
            const int32_t slotA = Slots[Ranks[i]];
            const int32_t slotB = Slots[Ranks[j]];
            if ( slotA == -1 || slotB == -1 ) {
                continue;
            }

            P2PPlayer *pPlayerA = gpCP2PGameService->getPlayer( slotA );
            P2PPlayer *pPlayerB = gpCP2PGameService->getPlayer( slotB );
            if ( pPlayerA != nullptr && pPlayerB != nullptr &&
                 pPlayerA->getLobbyScore() < pPlayerB->getLobbyScore() ) {
                std::swap( Ranks[i], Ranks[j] );
            }
        }
    }
}

int32_t LobbyListPlayer::findRow( const int32_t slot ) const {
    // FUN_00755b80
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        if ( Slots[Ranks[i]] == slot ) {
            return i;
        }
    }
    return -1;
}

MngLobby::MngLobby()
    : MngFlash(),
      pOwner( nullptr ),
      pFlashPlayer( nullptr ),
      disconnectAtMs( 0u ),
      bInSession( false ),
      bShowPlayerInfo( false ),
      bVehicleListOpen( false ),
      bGamesListOpen( false ),
      bHeadLineSelected( false ),
      readyTimerMs( 0u ),
      readyAtMs( 0u ),
      bPendingConnect( false ),
      bJoinPending( false ),
      bJoinDone( false ),
      joinTick( 0u ),
      vehicleList(),
      gameDataNotifier( this ) {
    // FUN_00753550
    OTDU_UNIMPLEMENTED; // TODO: GameData session parameters ('sett' / 'pref'
                        // lists items), games / player / vehicle lists
}

MngLobby::~MngLobby() {
    // FUN_0042d870
}

bool MngLobby::initialize( TestDriveGameInstance * ) {
    // FUN_0063f2b0
    return true;
}

void MngLobby::terminate() {
    // FUN_0063f2b0
}

void MngLobby::reset() {
    // FUN_007525b0
    readyTimerMs = 0u;
    readyAtMs = 0u;
    bJoinPending = false;
    bJoinDone = false;
    joinTick = 0u;
    bInSession = false;

    uint32_t levelIndex = 0u;
    uint32_t movieIndex = 0u;
    if ( gpFlash->getFlashMovieIndex( &levelIndex, &movieIndex, "CHALLENG" ) ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( int32_t( levelIndex ),
                                                       int32_t( movieIndex ) );
        if ( pMovie != nullptr ) {
            pMovie->pEntityInstance = this;
        }
    }

    resetSessionParams();
    if ( pOwner != nullptr && pOwner->isReturningToSession() ) {
        OTDU_UNIMPLEMENTED; // TODO: ONLINE (FUN_00751740, load the params
                            // from the GameSpy session)
    }

    pFlashPlayer = gpFlash->getFlashPlayer( "CHALLENG" );
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    gpCP2PGameService->getGameDataNotifiable().subscribe( &gameDataNotifier );
    OTDU_UNIMPLEMENTED; // TODO: "gali" / "para" / "pref" lists
    vehicleList.setPlayer( pFlashPlayer, "/vehicles/array_list" );
    addWidget( "case", &vehicleList );
    vehicleList.setOwner( this );
    pFlashPlayer->setVariableValue( "/:IsChangeVehicle", 0 );
    bVehicleListOpen = false;
}

void MngLobby::pause() {
    // FUN_00751ce0
    OTDU_UNIMPLEMENTED; // TODO: ONLINE (gGSOnline +0xbf34 = 0, games list
                        // listener +0x634)
    gOnline.getLobbySessionClient().pLobby = nullptr;
    gpCP2PGameService->getGameDataNotifiable().unsubscribe( &gameDataNotifier );
    removeWidget( &vehicleList );
    OTDU_UNIMPLEMENTED; // TODO: "para" / "pref" / "gali" lists
}

void MngLobby::tick( float deltaTime, float totalTime ) {
    // FUN_00754510
    MngFlash::tick( deltaTime, totalTime );

    if ( bJoinDone && joinTick + kJoinResultDelayMs < GetTickCountMs() ) {
        bJoinDone = false;
        joinTick = 0u;
    }

    if ( bGamesListOpen ) {
        OTDU_UNIMPLEMENTED_ONCE; // TODO: games list head line info panel
    }

    if ( bPendingConnect ) {
        OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (inter-club delayed CreateP2P
                                 // block)
    }

    if ( bInSession ) {
        const uint32_t netTimeMs = gpCP2PGameService->getNetTimeMs();
        if ( readyAtMs != 0u && readyAtMs < netTimeMs ) {
            if ( gpCP2PGameService->getSessionPlayerCount() != 0 ) {
                OTDU_LOG_DEBUG( "at %.3f in MngLobby::Refresh GetLocalPlayer()"
                                "->SetReady and DeclareEvent\n",
                                float( netTimeMs ) * 0.001f );
                CP2PGameService::LobbyEventParams params;
                params.Values[0] =
                    gpCP2PGameService->getLocalPlayer()->isReady() ? 1u : 0u;
                gLobbyNetworkService.declareEvent(
                    CLobbyNetworkService::LE_PlayerIsReady, params );
                showPlayers();
            }
            readyAtMs = 0u;
        }
        if ( readyTimerMs != 0u && readyTimerMs < netTimeMs ) {
            readyTimerMs = 0u;
        }
    }

    if ( !gpCP2PGameService->isRaceLaunched() ) {
        P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
        if ( pLocal != nullptr ) {
            CarState *pCar = pLocal->getCarState();
            const bool bShowHint = pCar != nullptr &&
                                   pCar->getPhysicsVehicle() != nullptr &&
                                   pCar->getPhysicsVehicle()->isSimulated();
            FlashClip hintClip;
            if ( pFlashPlayer != nullptr &&
                 pFlashPlayer->getClipPlayer( "help/x_vehicle", &hintClip ) ) {
                hintClip.setProperty( eFlashProperty::FP_Visible, bShowHint );
                pFlashPlayer->setVariableValue( "/:IsChangeVehicle",
                                                bShowHint ? 1 : 0 );
            }
        }
    } else {
        FlashClip hintClip;
        if ( pFlashPlayer != nullptr &&
             pFlashPlayer->getClipPlayer( "help/x_vehicle", &hintClip ) ) {
            hintClip.setProperty( eFlashProperty::FP_Visible, false );
            pFlashPlayer->setVariableValue( "/:IsChangeVehicle", 0 );
        }
    }

    if ( disconnectAtMs != 0u &&
         disconnectAtMs < gpCP2PGameService->getNetTimeMs() ) {
        pFlashPlayer->showFrame( "close", "disconnect", true );
        disconnectAtMs = 0u;
    }

    if ( pOwner == nullptr || pFlashPlayer == nullptr ) {
        return;
    }

    // NOTE: gGSOnline +0xa730 (spectator voice chat) is always false offline.
    const bool bSpectatorChat = false;
    const int32_t isSpectator =
        pFlashPlayer->getVariableAsInt( "/:IsSpectator" );
    if ( !pOwner->isSpectatorMode() ) {
        if ( isSpectator == 1 && !bSpectatorChat ) {
            pFlashPlayer->setVariableValue( "/:IsSpectator", 0 );
        }
    } else if ( isSpectator == 0 && bSpectatorChat ) {
        pFlashPlayer->setVariableValue( "/:IsSpectator", 1 );
    }
}

bool MngLobby::onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) {
    // FUN_007188a0
    if ( handleMessage( pMessage, pPlayer ) ) {
        return true;
    }
    return MngFlash::onMessage( pMessage, pPlayer );
}

bool MngLobby::handleMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) {
    // FUN_00754d70
    for ( const FlashMessage &ignored : kIgnoredMessages ) {
        if ( *pMessage == ignored ) {
            return false;
        }
    }

    if ( *pMessage == kMsgGoChallenge || *pMessage == kMsgGoSpot ) {
        if ( pOwner == nullptr ) {
            return false;
        }

        if ( !gpScenaric->isFromDriveIn() ) {
            LaunchSpotLevel( pOwner->getSpot(), false );
            return true;
        }

        pOwner->releasePreviewCamera();
        pOwner->snapStreamingToPlayerSpawn();
        EventParameters &eventParameters =
            gpScenaric->getSelectedEventParameters();
        eventParameters.setRequestedName( "CUSTOMCHA" );
        eventParameters.setSource( EventParameters::ES_CustomChallenge );
        eventParameters.setField124( 0x1020304 );
        pOwner->requestExit();
        gpTestDriveInstance->setNextGameMode( GM_Mission );
        return true;
    }

    if ( *pMessage == kMsgGoClub ) {
        pOwner->quitLobby();
        return true;
    }

    if ( *pMessage == kMsgPlayerInfoOut ) {
        bShowPlayerInfo = false;
        hidePlayerInfo();
        return true;
    }

    if ( *pMessage == kMsgInPlayerList ) {
        P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
        const bool bCanChangeChallenge =
            pOwner != nullptr && pOwner->isReturningToSession() &&
            pLocal != nullptr && pLocal->isMaster();
        pFlashPlayer->setVariableValue( "/:IsChangeCha",
                                        bCanChangeChallenge ? 1 : 0 );
        const float netTime =
            float( gpCP2PGameService->getNetTimeMs() ) * 0.001f;
        if ( gpCP2PGameService->getSessionPlayerCount() != 0 ) {
            readyTimerMs = gpCP2PGameService->getNetTimeMs() + kReadyGuardMs;
            readyAtMs = gpCP2PGameService->getNetTimeMs() + kAutoDeclareDelayMs;
            OTDU_LOG_DEBUG( "at %.3f in MngLobby::Message inpl rearm timer "
                            "_time_to_be_ready\n",
                            netTime );
        } else {
            OTDU_LOG_DEBUG( "at %.3f MngLobby::Message inpl GET_CUR_P2P()->"
                            "GetNbActivePlayers == 0\n",
                            netTime );
        }
        bInSession = true;
        bShowPlayerInfo = false;
        OTDU_LOG_DEBUG( "MngLobby::Message inpl\n" );
        showPlayers();
        return true;
    }

    if ( *pMessage == kMsgVgcd ) {
        return true;
    }

    if ( *pMessage == kMsgChangeVehicle ) {
        changeVehicle();
        if ( pOwner != nullptr ) {
            pOwner->onVehicleChanged(); // OTDU_ADDITION
        }
        return true;
    }

    if ( *pMessage == kMsgRentalReturnCreate ||
         *pMessage == kMsgRentalReturnJoin ) {
        OTDU_UNIMPLEMENTED; // TODO: session filter (rental car return check)
        return true;
    }

    if ( *pMessage == kMsgSavePrefs ) {
        OTDU_UNIMPLEMENTED; // TODO: GameData session parameters
        return true;
    }

    if ( *pMessage == kMsgConnectGameList || *pMessage == kMsgQuickMatch ||
         *pMessage == kMsgPrivateChat || *pMessage == kMsgNoChat ) {
        OTDU_UNIMPLEMENTED; // TODO: ONLINE
        return false;
    }

    if ( *pMessage == kMsgReady ) {
        onReady();
        return true;
    }
    if ( *pMessage == kMsgHostLaunch ) {
        onHostLaunch();
        return true;
    }
    if ( *pMessage == kMsgHostQuit || *pMessage == kMsgHostQuitClub ) {
        onHostQuit();
        return true;
    }
    if ( *pMessage == kMsgKick ) {
        listPlayer.kickSelectedPlayer( *this );
        return true;
    }

    if ( *pMessage == kMsgIgnorePlayer || *pMessage == kMsgCancelParams ||
         *pMessage == kMsgPlayerInfoIn || *pMessage == kMsgChangePlayer ||
         *pMessage == kMsgChangeSettings || *pMessage == kMsgFriendRequest ||
         *pMessage == kMsgHostGame || *pMessage == kMsgPlayerQuit ||
         *pMessage == kMsgPlayerQuitClub || *pMessage == kMsgQuickGame ||
         *pMessage == kMsgRefresh || *pMessage == kMsgSelectGame ) {
        if ( *pMessage == kMsgPlayerInfoIn ) {
            bShowPlayerInfo = true;
        }
        OTDU_UNIMPLEMENTED; // TODO: ONLINE
        return true;
    }

    return ( pOwner != nullptr ) ? pOwner->onMessage( pMessage, pPlayer )
                                 : false;
}

void MngLobby::resetSessionParams() {
    // FUN_00751ef0
    OTDU_UNIMPLEMENTED; // TODO: GameData session parameters (vehicle type,
                        // level range, players, collisions...)
}

void MngLobby::showPlayers() {
    // FUN_00755d20
    if ( pOwner == nullptr || pFlashPlayer == nullptr ) {
        return;
    }

    char path[64];
    if ( !gpCP2PGameService->isInSession() ) {
        for ( int32_t row = 1; row <= kNumLobbyRows; row++ ) {
            clearPlayerRow( row );
        }
        return;
    }

    for ( int32_t row = 1; row <= kNumLobbyRows; row++ ) {
        if ( listPlayer.getSortedSlot( row - 1 ) == -1 ) {
            clearPlayerRow( row );
        }
    }

    pFlashPlayer->setVariableValue(
        "/:num_players", gpCP2PGameService->getSessionPlayerCount() );

    const bool bShowPoints =
        !gOnline.isRankedSession() && gpScenaric->getClubChallengeKind() != 2;
    for ( int32_t row = 1; row <= kNumLobbyRows; row++ ) {
        P2PPlayer *pPlayer =
            gpCP2PGameService->getPlayer( listPlayer.getSortedSlot( row - 1 ) );
        if ( pPlayer == nullptr ) {
            continue;
        }

        snprintf( path, sizeof( path ), "/lobby/b%d/lineplayer:name", row );
        pFlashPlayer->setVariableValue( path, pPlayer->getName() );

        snprintf( path, sizeof( path ), "/lobby/b%d/lineplayer/feu", row );
        pFlashPlayer->showFrame( pPlayer->isReady() ? "green" : "red", path,
                                 false );

        const CP2PCar &car = pPlayer->getCar();
        snprintf( path, sizeof( path ), "/lobby/b%d/lineplayer:car", row );
        pFlashPlayer->setVariableValue( path, car.getCarName() );

        snprintf( path, sizeof( path ), "/lobby/b%d/lineplayer:upgrade", row );
        pFlashPlayer->setVariableValue(
            path, car.getPackLevel() == -1 ? 0 : car.getPackLevel() );

        snprintf( path, sizeof( path ), "/lobby/b%d/lineplayer/group", row );
        pFlashPlayer->showFrame( car.getCarGroup(), path, false );

        snprintf( path, sizeof( path ), "/lobby/b%d/lineplayer:points", row );
        if ( bShowPoints ) {
            pFlashPlayer->setVariableValue( path, pPlayer->getLobbyScore() );
        } else {
            pFlashPlayer->setVariableValueNonLinked( path, "" );
        }
    }

    SetClipVisible( pFlashPlayer, "lobby/titres/pts", bShowPoints );
}

void MngLobby::clearPlayerRow( const int32_t row ) {
    char path[64];
    snprintf( path, sizeof( path ), "lobby/b%d", row );
    pFlashPlayer->showFrame( "empty", path, true );

    snprintf( path, sizeof( path ), "/lobby/b%d/lineplayer:name", row );
    pFlashPlayer->setVariableValueNonLinked( path, "" );
    snprintf( path, sizeof( path ), "/lobby/b%d/lineplayer:car", row );
    pFlashPlayer->setVariableValueNonLinked( path, "" );
    snprintf( path, sizeof( path ), "/lobby/b%d/lineplayer:upgrade", row );
    pFlashPlayer->setVariableValueNonLinked( path, "" );
    snprintf( path, sizeof( path ), "/lobby/b%d/lineplayer:points", row );
    pFlashPlayer->setVariableValueNonLinked( path, "" );
}

void MngLobby::onPlayerListChanged( const int32_t code ) {
    // FUN_00753d60
    char path[32];
    if ( code < kPlayerLeftCode ) {
        for ( int32_t i = 0; i < LobbyListPlayer::kMaxPlayers; i++ ) {
            if ( listPlayer.Slots[i] == code ) {
                showPlayers();
                return;
            }
        }

        const int32_t numPlayers = gpCP2PGameService->getSessionPlayerCount();
        listPlayer.Slots[numPlayers - 1] = code;
        listPlayer.sortByLobbyScore();
        snprintf( path, sizeof( path ), "lobby/b%d", numPlayers );
        // NOTE: The DRIVE_IN movie branch is dead for GMLobby (its owner
        // virtual +0x34 always returns false).
        if ( pFlashPlayer != nullptr ) {
            pFlashPlayer->showFrame( "new_challenger", path, true );
        }
        OTDU_LOG_DEBUG( "new_challenger %s\n", path );
        showPlayers();
        return;
    }

    if ( code != kSessionDataChanged ) {
        const int32_t leavingIndex = code - kPlayerLeftCode;
        OTDU_LOG_DEBUG( "player leaving %d\n", leavingIndex );
        int32_t row = LobbyListPlayer::kMaxPlayers - 1;
        for ( int32_t i = 0; i < LobbyListPlayer::kMaxPlayers; i++ ) {
            if ( listPlayer.Slots[i] == leavingIndex ) {
                row = i;
                break;
            }
        }
        for ( int32_t i = row; i < LobbyListPlayer::kMaxPlayers - 1; i++ ) {
            listPlayer.Slots[i] = listPlayer.Slots[i + 1];
        }
        listPlayer.Slots[LobbyListPlayer::kMaxPlayers - 1] = -1;
        listPlayer.sortByLobbyScore();
    }

    if ( bShowPlayerInfo ) {
        OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (player info panel refresh
                                 // FUN_00756920)
    }
    if ( !bInSession ) {
        return;
    }
    if ( code == kSessionDataChanged ) {
        showPlayers();
        return;
    }

    int32_t indexPlayer =
        ( pFlashPlayer != nullptr )
            ? pFlashPlayer->getVariableAsInt( "/:index_player" )
            : 0;
    OTDU_LOG_DEBUG( "index_player is %d\n", indexPlayer );
    if ( indexPlayer != 0 ) {
        indexPlayer = std::min( std::max( indexPlayer, 1 ),
                                gpCP2PGameService->getSessionPlayerCount() );
        if ( pFlashPlayer != nullptr ) {
            pFlashPlayer->setVariableValue( "/:index_player", indexPlayer );
        }
        OTDU_LOG_DEBUG( "set index_player %d\n", indexPlayer );
        snprintf( path, sizeof( path ), "lobby/b%d", indexPlayer );
        if ( pFlashPlayer != nullptr ) {
            pFlashPlayer->showFrame( "open", path, true );
        }
        OTDU_LOG_DEBUG( "open %s\n", path );
    }
    showPlayers();
}

void MngLobby::onHostGameResult( const bool bSuccess ) {
    // FUN_00754190
    static constexpr uint64_t kCreateFailedHashcode = 0x3b70432ull;

    if ( !bSuccess ) {
        pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "1" );
        if ( pFlashPlayer != nullptr ) {
            pFlashPlayer->setVariableValue(
                "/:m_AvertText",
                gpDatabase->getStringByHashcode( 0, kCreateFailedHashcode ) );
            pFlashPlayer->setVariableValueNonLinked( "/:CreateOK", "0" );
        }
        OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (FreeRideMgr +0x154ac = 1)
        gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
        return;
    }

    if ( gpScenaric->getClubChallengeKind() == 2 ) {
        OTDU_UNIMPLEMENTED; // TODO: ONLINE (inter-club create: r_create_inter
                            // _club, delayed CreateP2P block)
        return;
    }

    pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "1" );
    gpAI->setTrafficCategories( false, 0u );
    listPlayer.clear();
    listPlayer.Slots[0] = 0;
    listPlayer.sortByLobbyScore();
    pOwner->setLobbyState( GMLobby::LS_PlayersView );
    OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (P3-M5: session vehicle filter
                             // FUN_0075cce0, else FUN_007612b0)
    pFlashPlayer->setVariableValueNonLinked( "/:LobbyAvailable", "1" );
    pFlashPlayer->setVariableValueNonLinked( "/:CreateOK", "1" );
}

void MngLobby::onJoinSessionResult( const bool bSuccess,
                                    const bool bFromLobby ) {
    // FUN_00753fb0
    static constexpr uint64_t kJoinFailedHashcode = 0x34381e2ull;
    static constexpr uint64_t kLobbyJoinFailedHashcode = 0x3b70432ull;
    static constexpr int32_t kMinPlayers = 2;
    static constexpr int32_t kMaxRacePlayers = 8;

    pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "1" );
    if ( !bSuccess ) {
        FlashClip avertClip;
        if ( pFlashPlayer != nullptr &&
             pFlashPlayer->getClipPlayer( "/avert", &avertClip ) ) {
            pFlashPlayer->showFrame( "on", "/avert", true );
            pFlashPlayer->setVariableValue(
                "/:m_AvertText", gpDatabase->getStringByHashcode(
                                     0, bFromLobby ? kLobbyJoinFailedHashcode
                                                   : kJoinFailedHashcode ) );
        }
        pFlashPlayer->setVariableValueNonLinked( "/:CreateOK", "0" );
    } else {
        gpAI->setTrafficCategories( false, 0u );
        pFlashPlayer->setVariableValueNonLinked( "/:CreateOK", "1" );
        listPlayer.clear();
        int32_t numSlots = 0;
        for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
            P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
            if ( pPlayer != nullptr && pPlayer->isActive() ) {
                listPlayer.Slots[numSlots++] = i;
            }
        }
        listPlayer.sortByLobbyScore();
        playersSetting.setRange( kMinPlayers, kMaxRacePlayers,
                                 gpCP2PGameService->getMaxPlayers() );
    }

    joinTick = GetTickCountMs();
    bJoinDone = true;
    bJoinPending = false;
}

void MngLobby::declareLocalCar( const CarDesc &car ) {
    // FUN_00754d70 ("case", online)
    static constexpr uint32_t kByteMask = 0xff;

    CP2PGameService::LobbyEventParams params;
    params.Values[0] = car.getCarConfigID();
    params.Values[1] = ( uint32_t( car.paintIndex ) & kByteMask ) |
                       ( ( uint32_t( car.rimID ) & kByteMask ) << 8 ) |
                       ( ( uint32_t( car.interiorID ) & kByteMask ) << 16 );
    params.Values[2] = ( car.deluxeMainColor.Color & 0xffffffu ) |
                       ( uint32_t( car.paintType ) << 24 );
    params.Values[3] = car.deluxeLogoColor.Color;
    params.Values[4] = car.deluxeSecondColor.Color;
    params.Value64[0] = car.packHashcode;
    DBEntryCarPhysicsData *pCarEntry =
        gpDatabase->getCarDBEntry( int32_t( car.getCarConfigID() ) );
    if ( pCarEntry != nullptr ) {
        char group[sizeof( uint64_t )] = {};
        if ( pCarEntry->CarGroup.pAsString != nullptr ) {
            strncpy( group, pCarEntry->CarGroup.pAsString, sizeof( group ) );
        }
        memcpy( &params.Value64[1], group, sizeof( group ) );
        params.Value = car.getPackLevel();
    }
    gLobbyNetworkService.declareEvent( CLobbyNetworkService::LE_CarHasChanged,
                                       params );
}

void MngLobby::reinstallLocalCar( const CarDesc &car ) {
    // FUN_00754d70 ("case", online)
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    CP2PCar &localCar = pLocal->getCar();
    CarState *pCarState = localCar.getCarState();
    Matrix4x4f_t transform = localCar.getTransform();
    if ( pCarState != nullptr && pCarState->getPhysicsVehicle() != nullptr &&
         pCarState->getPhysicsVehicle()->isSimulated() ) {
        transform = pCarState->getPhysicsVehicle()->getChassisWorldMatrix();
        localCar.unloadCar();
    } else {
        gpCP2PGameService->uninstallRemoteCar(
            gpCP2PGameService->getLocalPlayerIndex() );
    }

    localCar.asyncInstallCar(
        int32_t( car.getCarConfigID() ), 0, car.paintIndex, car.rimID,
        car.interiorID, uint8_t( car.paintType ), car.deluxeMainColor,
        car.deluxeLogoColor, car.deluxeSecondColor, car.deluxeSecondColor2,
        transform, car.packHashcode );
    gpFile->flushPendingAsync();
    localCar.refresh( gpCP2PGameService->getLocalPlayerIndex() );
}

void MngLobby::onReady() {
    // FUN_00752a70
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        return;
    }

    if ( pLocal->isReady() ) {
        pLocal->setReady( false );
    } else if ( pOwner->isPlayersViewStreamed() && readyTimerMs == 0u ) {
        pLocal->setReady( true );
    }

    CP2PGameService::LobbyEventParams params;
    params.Values[0] = pLocal->isReady() ? 1u : 0u;
    gLobbyNetworkService.declareEvent( CLobbyNetworkService::LE_PlayerIsReady,
                                       params );
    gpCP2PGameService->getGameDataNotifiable().notify( kSessionDataChanged );
    OTDU_LOG_DEBUG( "OnPlayerReady Notify\n" );
}

void MngLobby::onHostLaunch() {
    // FUN_00752bc0
    static constexpr uint64_t kNotAllReadyHashcode = 0x3943dda;
    static constexpr uint64_t kNotEnoughPlayersHashcode = 0x3c64672;
    static constexpr uint64_t kNotEnoughTeamPlayersHashcode = 0x542954;
    static constexpr int32_t kNotEnoughTeamPlayersDatabase = 0xb;

    if ( gpCP2PGameService->getSessionPlayerCount() < 1 ) {
        return;
    }
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal != nullptr && !pLocal->isMaster() ) {
        return;
    }

    FlashClip avertClip;
    for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer == nullptr || !pPlayer->isActive() ||
             pPlayer->isReady() ) {
            continue;
        }
        if ( pFlashPlayer == nullptr ) {
            return;
        }
        pFlashPlayer->setVariableValue( "/:canLaunch", 0 );
        if ( pFlashPlayer->getClipPlayer( "/avert", &avertClip ) ) {
            pFlashPlayer->showFrame( "on", "/avert", true );
            pFlashPlayer->setVariableValue(
                "/:m_AvertText",
                gpDatabase->getStringByHashcode( 0, kNotAllReadyHashcode ) );
        }
        return;
    }

    if ( !pOwner->isSpotChangeAllowed() ) {
        return;
    }

    // NOTE: gGSOnline +0xaec0 lets a lone host launch; nothing sets it.
    static constexpr bool bAllowSoloLaunch = false;
    bool bEnoughPlayers = true;
    if ( gpScenaric->getClubChallengeKind() == 2 ) {
        OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (inter-club team counts
                                 // FUN_0087b810, >= 2 per team)
    } else if ( !bAllowSoloLaunch &&
                gpCP2PGameService->getSessionPlayerCount() < 2 ) {
        bEnoughPlayers = false;
    }
    if ( !bEnoughPlayers ) {
        if ( pFlashPlayer == nullptr ) {
            return;
        }
        pFlashPlayer->setVariableValue( "/:canLaunch", 0 );
        if ( pFlashPlayer->getClipPlayer( "/avert", &avertClip ) ) {
            pFlashPlayer->showFrame( "on", "/avert", true );
            const bool bClub = gpScenaric->getClubChallengeKind() == 2;
            pFlashPlayer->setVariableValue(
                "/:m_AvertText", gpDatabase->getStringByHashcode(
                                     bClub ? kNotEnoughTeamPlayersDatabase : 0,
                                     bClub ? kNotEnoughTeamPlayersHashcode
                                           : kNotEnoughPlayersHashcode ) );
        }
        return;
    }

    pFlashPlayer->setVariableValue( "/:canLaunch", 1 );
    gpCP2PGameService->setGhostingDisabled(
        gpEdNetGamespyManager->getSessionDesc().Collisions == 0 );
    gpCP2PGameService->setCorrectionMode(
        gNetworkTimings[gActiveNetworkTimings].CorrectionActive );
    gLobbyNetworkService.declareEvent( CLobbyNetworkService::LE_Launch, {} );
    gpScenaric->setFromGameInvite( true );
    gpCP2PGameService->setRaceLaunched( true );
    // NOTE: StartGame always succeeds, so the retail failure popup is dead.
    gLobbyNetworkService.startGame();
}

void MngLobby::onHostQuit() {
    // FUN_00752f50
    if ( pOwner != nullptr ) {
        OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (owner vtable +0x30
                                 // FUN_0075c210: fade out, callback
                                 // FUN_0075c170)
    }
    gLobbyNetworkService.declareEvent( CLobbyNetworkService::LE_HostQuit, {} );
    OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (P3-M5: LNS +0x3d98 = 0,
                             // SessionMaster r_Delete FUN_00628fd0, LNS
                             // +0x81a8 = 0)
    gpCP2PGameService->setLobbying( false );
    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
    if ( pOwner != nullptr ) {
        pOwner->showLocalPlayerCar( false );
    }
    disconnectAtMs = gpCP2PGameService->getNetTimeMs() + kDisconnectPopupMs;
}

void LobbyListPlayer::kickSelectedPlayer( MngLobby &lobby ) {
    // FUN_00756890
    FlashPlayer *pFlashPlayer = lobby.getFlashPlayer();
    if ( !gpCP2PGameService->isInSession() || pFlashPlayer == nullptr ) {
        return;
    }

    const int32_t row = pFlashPlayer->getVariableAsInt( "/:index_player" ) - 1;
    // FUN_0042da70
    P2PPlayer *pPlayer =
        ( row >= 0 ) ? gpCP2PGameService->getPlayer( getSortedSlot( row ) )
                     : nullptr;
    if ( pPlayer == nullptr ||
         pPlayer->getSlotIndex() == gpCP2PGameService->getLocalPlayerIndex() ||
         !pPlayer->isActive() ) {
        return;
    }
    CP2PGameService::LobbyEventParams params;
    params.Values[0] = uint32_t( pPlayer->getSlotIndex() );
    gLobbyNetworkService.declareEvent( CLobbyNetworkService::LE_Kick, params );
}

void MngLobby::hidePlayerInfo() {
    // FUN_00755bc0
    if ( pOwner != nullptr ) {
        pOwner->restorePlayersViewTarget();
    }
    OTDU_UNIMPLEMENTED; // TODO: car specs panel observer
}

void MngLobby::changeVehicle() {
    // FUN_00754d70 (inlined)
    if ( gpCP2PGameService->isRaceLaunched() ||
         vehicleList.getListLength() == 0 ) {
        return;
    }

    Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
    gpPlayerData->selectCurrentCar(
        &pGarage->pCars[vehicleList.getSelectedSlot()] );

    const CarDesc *pCurrentCar = gpPlayerData->getCurrentCar();
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal != nullptr ) {
        // NOTE: Retail also takes the fallback when the local CP2PCar has no
        // resource (+0x158) or its byte +2 is set [?].
        int32_t configID = int32_t( pCurrentCar->getCarConfigID() );
        const CarConfig *pConfig = FindCarConfig( configID );
        if ( pConfig == nullptr ) {
            configID = ( configID >= CarDesc::kFirstBikeConfigID &&
                         configID < CarDesc::kFirstAfterBikeConfigID )
                           ? CarDesc::kDefaultBikeConfigID
                           : CarDesc::kDefaultCarConfigID;
            pConfig = FindCarConfig( configID );
        }
        pLocal->getCar().setCarName(
            ( pConfig != nullptr ) ? pConfig->FullName.c_str() : "" );
        pFlashPlayer->setVariableValue( "/:player_car",
                                        pLocal->getCar().getCarName() );
    }

    if ( gpCP2PGameService->getSessionPlayerCount() != 0 ) {
        declareLocalCar( *pCurrentCar );
        reinstallLocalCar( *pCurrentCar );
        if ( pOwner != nullptr ) {
            pOwner->updateLevelAndCarLocks();
        }
        return;
    }

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar != nullptr ) {
        EntityDriver *pDriver = pLocalCar->getDriver();
        if ( pDriver != nullptr ) {
            if ( pDriver->getInstanceRefCount() > 0 ) {
                pDriver->removeInstanceReference();
            }
            pLocalCar->unloadDriver();
            gpScenaric->getAvatarManager().releaseAvatar( pDriver );
        }

        VehicleBase *pVehicle = pLocalCar->getVehicleInstance();
        if ( pVehicle != nullptr && pVehicle->isInteriorLoaded() ) {
            pVehicle->unloadInterior();
        }

        gpScenaric->getLocalPlayer().setCarState( nullptr );
        VehicleBaseResources *pResource = pLocalCar->getResource();
        gpCarState->releaseCarState( pLocalCar, false );
        if ( pResource != nullptr ) {
            pResource->unload();
            gpCarState->releaseResourceEntry( pResource );
        }
    }

    if ( pOwner != nullptr ) {
        pOwner->updateLevelAndCarLocks();
    }
}
