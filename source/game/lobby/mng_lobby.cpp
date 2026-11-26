#include "shared.h"
#include "online/net/ed_net_config.h"
#include "mng_lobby.h"

#include "gm_lobby.h"

#include "tdu_instance.h"
#include "core/binary_helpers.h"
#include "core/time.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/movie_player.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/spots.h"
#include "player_data/saved_garage.h"
#include "player_data/player_data_interface.h"
#include "player_data/gs_playerdata.h"
#include "player_data/achievements_data.h"
#include "game/vehicle/vehicle_base.h"
#include "game/vehicle/gs_car_state.h"
#include "game/vehicle/car_state.h"
#include "game/scenaric/local_player.h"
#include "game/scenaric/entity/entity_driver.h"
#include "game/game_mechanism.h"
#include "game/gm_world.h"
#include "online/gs_online.h"
#include "online/p2p_game_service.h"
#include "ai/gs_ai.h"
#include "database/gs_database.h"
#include "database/db_car_physics_data.h"
#include "game/vehicle/car_desc.h"
#include "filesystem/gs_file.h"
#include "online/lobby_network_service.h"
#include "online/ed_net_gamespy_manager.h"
#include "online/net/ed_net_rpc.h"
#include "core/ed_store.h"
#include "physics/vehicle/physics_vehicle.h"
#include "flash/implementation/flash_sprite.h"

static constexpr uint64_t kEmptyArrayHashcode = 0x3834a02ull;
static constexpr int32_t kSessionCategory = 0x63;
static constexpr int32_t kMinPlayers = 2;
static constexpr int32_t kMaxRacePlayers = 8; // D11
static constexpr int32_t kRulesCategory = 0x65;
// DAT_00f942e8
const uint64_t kPrefCollisionsOptions[3] = { 0x36b9b33, 0x3318082, 0x3739292 };
// MoviePlayer::Flags bit set on the layer 1 movies while the list loads
static constexpr uint32_t kMovieInputListing = 0x80u;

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
static constexpr FlashMessage kMsgPreviousPlayer = FlashMessage( "prca" );
static constexpr FlashMessage kMsgNextPlayer = FlashMessage( "neca" );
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
      bInterClubWait( false ),
      interClubAnswersPending( 0 ),
      interClubWaitStart( 0u ),
      gamesList(),
      vehicleList(),
      gameDataNotifier( this ) {
    // FUN_00753550
    const int32_t clubKind = gpScenaric->getClubChallengeKind();
    if ( clubKind != 2 ) {
        sessionParameters.add( &vehicleTypeSetting, MakeParameterID( "VETY" ),
                               0x101, kSessionCategory, 0x5e2c95, 0, 0,
                               0xffff );
        sessionParameters.add( &vehicleRestrictionSetting,
                               MakeParameterID( "VEH0" ), 0x100,
                               kSessionCategory, 0x56b285, 0, 0, 0xffff );
    }
    if ( clubKind == 0 ) {
        sessionParameters.add( &playersSetting, MakeParameterID( "Lply" ),
                               0x100, kSessionCategory, 0x537e35, 0, 0,
                               0xffff );
    }
    sessionParameters.add( &offroadSetting, MakeParameterID( "Lofr" ), 0x100,
                           kRulesCategory, 0x538c3b, 0, 0, 0xffff );
    sessionParameters.add( &collisionsSetting, MakeParameterID( "Lcol" ), 0x100,
                           kRulesCategory, 0x5ea1c5, 0, 0, 0xffff );
    sessionParameters.add( &drivingAidsSetting, MakeParameterID( "LDrA" ),
                           0x100, kRulesCategory, 0x36031a2, 0, 0, 0xffff );
    if ( clubKind == 0 ) {
        sessionParameters.add( &privateSetting, MakeParameterID( "Lpce" ),
                               0x100, kSessionCategory, 0x541a75, 0, 0,
                               0xffff );
        sessionParameters.add( &passwordSetting, MakeParameterID( "Lppp" ),
                               0x100, kSessionCategory, 0x34fbaca, 0, 0,
                               0xffff );
    }

    prefParameters.add( &prefAllChallenges, MakeParameterID( "allc" ), 0x100,
                        kSessionCategory, 0x34affda, 0, 0, 0xffff );
    prefParameters.add( &prefFilterVehicle, MakeParameterID( "allv" ), 0x100,
                        kSessionCategory, 0x35a421a, 0, 0, 0xffff );
    prefParameters.add( &prefCollisionsSetting, MakeParameterID( "colf" ),
                        0x100, kSessionCategory, 0x5ea1c5, 0, 0, 0xffff );
    prefParameters.add( &privateSetting, MakeParameterID( "Lpce" ), 0x100,
                        kSessionCategory, 0x541a75, 0, 0, 0xffff );
    prefParameters.add( &passwordSetting, MakeParameterID( "Lppp" ), 0x100,
                        kSessionCategory, 0x34fbaca, 0, 0, 0xffff );

    if ( clubKind != 2 ) {
        vehicleRestrictionSetting.linkParent( &vehicleTypeSetting );
    }

    settingsList.setup( this, LobbyListParameters::kSettingsTag );
    prefsList.setup( this, LobbyListParameters::kPreferencesTag );
    gamesList.setOwner( this );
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
        loadSessionParams();
    }

    pFlashPlayer = gpFlash->getFlashPlayer( "CHALLENG" );
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    gpCP2PGameService->getGameDataNotifiable().subscribe( &gameDataNotifier );
    gamesList.setPlayer( pFlashPlayer, "/array_games" );
    settingsList.setPlayer( pFlashPlayer, "/array_para" );
    settingsList.setWidgetPlayer( pFlashPlayer );
    prefsList.setPlayer( pFlashPlayer, "/prefs/array_para" );
    prefsList.setWidgetPlayer( pFlashPlayer );
    vehicleList.setPlayer( pFlashPlayer, "/vehicles/array_list" );
    addWidget( "gali", &gamesList );
    addWidget( "para", &settingsList );
    addWidget( "pref", &prefsList );
    addWidget( "case", &vehicleList );
    vehicleList.setOwner( this );
    pFlashPlayer->setVariableValue( "/:IsChangeVehicle", 0 );
    bVehicleListOpen = false;
}

void MngLobby::pause() {
    // FUN_00751ce0
    gbGameParameterOwnedCarsOnly = false;
    gOnline.getLobbySessionClient().pList = nullptr;
    gOnline.getLobbySessionClient().pLobby = nullptr;
    gpCP2PGameService->getGameDataNotifiable().unsubscribe( &gameDataNotifier );
    removeWidget( &vehicleList );
    removeWidget( &settingsList );
    removeWidget( &prefsList );
    removeWidget( &gamesList );
}

void MngLobby::startInterClubHostSession() {
    // FUN_00754510 (0x7545ec, inlined)
    bInterClubWait = false;
    interClubAnswersPending = 0;
    interClubWaitStart = 0u;
    P2PPlayer *pClubMaster =
        gpCP2PGameService->getPlayer( gpCP2PGameService->getGameMasterIndex() );
    if ( pClubMaster != nullptr ) {
        pClubMaster->setMaster( false );
    }
    gpScenaric->getAvatarManager().releaseOtherAvatars();
    gpCP2PGameService->setRemoteCarInstallAllowed( true );
    gpCP2PGameService->setMaxPlayers(
        gpEdNetGamespyManager->getSessionDesc().MaxPlayers );
    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_CreateP2P );
    gpCP2PGameService->setLobbying( true );
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal != nullptr ) {
        pLocal->setInLobby( true );
    }
    gpCP2PGameService->setKeepAliveTolerance(
        gNetConfig.getInt( "P2P_INITIALTIMEOUT" ) );
    showHostedSession();
}

void MngLobby::tick( float deltaTime, float totalTime ) {
    // FUN_00754510
    MngFlash::tick( deltaTime, totalTime );

    if ( bInterClubWait ) {
        static constexpr uint32_t kInterClubWaitMs = 5000u;
        if ( interClubAnswersPending > 0 &&
             CP2PGameService::GetTimeMs() - interClubWaitStart <=
                 kInterClubWaitMs ) {
            return;
        }
        startInterClubHostSession();
    }

    if ( bJoinDone && joinTick + kJoinResultDelayMs < GetTickCountMs() ) {
        bJoinDone = false;
        joinTick = 0u;
    }

    if ( bGamesListOpen && pFlashPlayer != nullptr ) {
        if ( bHeadLineSelected &&
             pFlashPlayer->getVariableAsInt( "/array_games:head_line" ) == 0 ) {
            bHeadLineSelected = false;
            gamesList.updateInfoPanel( false );
        }
        if ( !bHeadLineSelected &&
             pFlashPlayer->getVariableAsInt( "/array_games:head_line" ) == 1 ) {
            gamesList.updateInfoPanel( false );
            bHeadLineSelected = true;
        }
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

    const bool bSpectating = gOnline.getSpectatorController().isActive();
    const int32_t isSpectator =
        pFlashPlayer->getVariableAsInt( "/:IsSpectator" );
    if ( !pOwner->isSpectatorMode() ) {
        if ( isSpectator == 1 && !bSpectating ) {
            pFlashPlayer->setVariableValue( "/:IsSpectator", 0 );
        }
    } else if ( isSpectator == 0 && bSpectating ) {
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
        onRentalReturnCheck( *pMessage == kMsgRentalReturnJoin );
        return true;
    }

    if ( *pMessage == kMsgSavePrefs ) {
        bPrefByTheme = prefAllChallenges.getValue() != 0;
        prefCollisions = int32_t( prefCollisionsSetting.getValue() );
        bPrefFilterVehicle = prefFilterVehicle.getValue() != 0;
        bPrefPrivate = privateSetting.getValue() != 0;
        if ( bPrefPrivate ) {
            retrievePassword();
        }
        return true;
    }

    if ( *pMessage == kMsgConnectGameList ) {
        if ( pFlashPlayer != nullptr ) {
            gOnline.setRankedSession(
                pFlashPlayer->getVariableAsInt( "/:IsRankedMatch" ) == 1 );
            pFlashPlayer->setVariableValue(
                "/:empty_array",
                gpDatabase->getStringByHashcode( 0, kEmptyArrayHashcode ) );
        }
        refreshGamesList();
        return false;
    }
    if ( *pMessage == kMsgQuickMatch ) {
        if ( pFlashPlayer != nullptr ) {
            pFlashPlayer->setVariableValueNonLinked( "/:IsHostGame", "0" );
            gOnline.setRankedSession(
                pFlashPlayer->getVariableAsInt( "/:IsRankedMatch" ) == 1 );
        }
        gamesList.startQuickMatch();
        return false;
    }
    if ( *pMessage == kMsgPreviousPlayer || *pMessage == kMsgNextPlayer ) {
        SpectatorController &spectator = gOnline.getSpectatorController();
        if ( spectator.isActive() ) {
            spectator.requestSwitch( *pMessage == kMsgPreviousPlayer );
        }
        return false;
    }
    if ( *pMessage == kMsgQuickGame ) {
        refreshPlayerSlots();
        return true;
    }
    if ( *pMessage == kMsgPlayerQuit || *pMessage == kMsgPlayerQuitClub ) {
        onPlayerQuit();
        return true;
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

    if ( *pMessage == kMsgHostGame ) {
        if ( pFlashPlayer != nullptr ) {
            pFlashPlayer->setVariableValueNonLinked( "/:IsHostGame", "1" );
            retrievePassword();
        }
        onHostGame();
        return true;
    }
    if ( *pMessage == kMsgRefresh ) {
        refreshGamesList();
        return true;
    }
    if ( *pMessage == kMsgSelectGame ) {
        if ( pFlashPlayer != nullptr ) {
            pFlashPlayer->setVariableValueNonLinked( "/:IsHostGame", "0" );
        }
        joinSelectedGame();
        return true;
    }

    if ( *pMessage == kMsgPlayerInfoIn ) {
        bShowPlayerInfo = true;
        listPlayer.showPlayerInfo( *this );
        return true;
    }
    if ( *pMessage == kMsgChangePlayer ) {
        listPlayer.showPlayerInfo( *this );
        return true;
    }
    if ( *pMessage == kMsgIgnorePlayer ) {
        listPlayer.toggleIgnoreSelectedPlayer( *this );
        return true;
    }
    if ( *pMessage == kMsgCancelParams ) {
        cancelSessionSettings();
        return true;
    }
    if ( *pMessage == kMsgChangeSettings ) {
        applySessionSettings();
        return true;
    }
    if ( *pMessage == kMsgFriendRequest ) {
        listPlayer.addSelectedPlayerAsFriend( *this );
        return true;
    }

    return ( pOwner != nullptr ) ? pOwner->onMessage( pMessage, pPlayer )
                                 : false;
}

void MngLobby::resetSessionParams() {
    // FUN_00751ef0
    static constexpr uint64_t kAllVehiclesOption = 0x537c0f;
    static constexpr uint64_t kCarsOnlyOption = 0x5502af;
    static constexpr uint64_t kBikesOnlyOption = 0x56894f;
    static uint64_t sVehicleTypeOptions[3] = {}; // DAT_00f94920

    vehicleRestrictionSetting.setupOptions( 0, 4, 0,
                                            kGameParameterRestrictionOptions );
    const int32_t level = std::min(
        gpPlayerData->getLoadedSave()->getAchievements()->getPlayerLevel() + 1,
        5 );
    levelMinSetting.setupOptions( 1, level, 1, kGameParameterLevelOptions );
    levelMaxSetting.setupOptions( level, 5, 5, kGameParameterLevelOptions );

    bool bHasBike = false;
    bool bHasCar = false;
    Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
    for ( int32_t i = 0; i < Garage::kNumSavedCarSlots; i++ ) {
        GarageSlot &car = pGarage->pCars[i];
        if ( !car.isValid() || car.state == CarDesc::eState::CDS_PutOnEbay ) {
            continue;
        }
        DBEntryCarPhysicsData *pEntry =
            gpDatabase->getCarDBEntry( int32_t( car.getCarConfigID() ) );
        if ( pEntry == nullptr ) {
            continue;
        }
        if ( gpDatabase->isBike( pEntry ) ) {
            bHasBike = true;
        } else {
            bHasCar = true;
        }
    }
    sVehicleTypeOptions[0] = kAllVehiclesOption;
    int32_t numOptions = 0;
    if ( bHasCar ) {
        sVehicleTypeOptions[++numOptions] = kCarsOnlyOption;
    }
    if ( bHasBike ) {
        sVehicleTypeOptions[++numOptions] = kBikesOnlyOption;
    }
    vehicleTypeSetting.setupOptions( 0, numOptions, 0, sVehicleTypeOptions );
    playersSetting.setRange( kMinPlayers, kMaxRacePlayers, kMaxRacePlayers );
    setting0x88.setValue( 0, false );
    offroadSetting.setValue( 0, false );
    setting0x8d8.setValue( 0, false );
    collisionsSetting.setValue( 0, false );
    privateSetting.setValue( 0, false );
    passwordSetting.getStringBuffer()[0] = '\0';
    drivingAidsSetting.setupOptions( 0, 3, 0, kGameParameterDrivingAidOptions );
}

void MngLobby::loadSessionParams() {
    // FUN_00751740
    const edNetSessionTDU &desc = gpEdNetGamespyManager->getSessionDesc();
    vehicleTypeSetting.setValue( desc.TypeMin, false );
    if ( desc.ModelMin == desc.ModelMax ) {
        vehicleRestrictionSetting.setValue( 2, false );
        vehicleRestrictionSetting.getModel().setValue( desc.ModelMin, false );
        DBEntryCarPhysicsData *pEntry =
            gpDatabase->getCarDBEntry( desc.ModelMin );
        if ( pEntry != nullptr ) {
            const uint64_t brandHashcode =
                ReverseEndianness64( pEntry->Brand->Hashcode );
            vehicleRestrictionSetting.getModelBrand().deserialize(
                &brandHashcode );
            vehicleRestrictionSetting.refresh();
            vehicleRestrictionSetting.getModelBrand().refresh();
        }
    } else if ( desc.BrandMin == desc.BrandMax ) {
        vehicleRestrictionSetting.setValue( 1, false );
        const uint64_t brandHashcode = ReverseEndianness64( desc.BrandMin );
        vehicleRestrictionSetting.getBrand().deserialize( &brandHashcode );
        vehicleRestrictionSetting.refresh();
        vehicleRestrictionSetting.getBrand().refresh();
    } else if ( desc.CategoryMin == desc.CategoryMax ) {
        vehicleRestrictionSetting.setValue( 3, false );
        vehicleRestrictionSetting.getCategory().setValue( desc.CategoryMin,
                                                          false );
        vehicleRestrictionSetting.refresh();
        vehicleRestrictionSetting.getCategory().refresh();
    } else if ( desc.CategoryMin == 0 && desc.CategoryMax == 0x7fffffff ) {
        vehicleRestrictionSetting.setValue( 0, false );
    } else {
        vehicleRestrictionSetting.setValue( 4, false );
        vehicleRestrictionSetting.getCategoryFrom().setValue( desc.CategoryMax,
                                                              false );
        vehicleRestrictionSetting.getCategoryTo().setValue( desc.CategoryMin,
                                                            false );
        vehicleRestrictionSetting.refresh();
        vehicleRestrictionSetting.getCategoryFrom().refresh();
        vehicleRestrictionSetting.getCategoryTo().refresh();
    }

    playersSetting.setRange( kMinPlayers, kMaxRacePlayers, desc.MaxPlayers );
    offroadSetting.setValue( desc.bOffroad ? 1 : 0, false );
    setting0x8d8.setValue( desc.bSetting0x2c5 ? 1 : 0, false );
    collisionsSetting.setValue( desc.Collisions, false );
    privateSetting.setValue( desc.bPrivate ? 1 : 0, false );
    strncpy( passwordSetting.getStringBuffer(),
             gpCP2PGameService->getSessionPassword(),
             edNetSessionTDU::kPasswordLength );
    drivingAidsSetting.setupOptions( 0, 3, desc.DrivingAids,
                                     kGameParameterDrivingAidOptions );
}

void MngLobby::cancelSessionSettings() {
    // FUN_00751300
    const edNetSessionTDU &desc = gpEdNetGamespyManager->getSessionDesc();
    offroadSetting.setValue( desc.bOffroad ? 1 : 0, false );
    collisionsSetting.setValue( desc.Collisions, false );
    drivingAidsSetting.setupOptions( 0, 3, desc.DrivingAids,
                                     kGameParameterDrivingAidOptions );
}

void MngLobby::applySessionSettings() {
    // FUN_00753040
    static constexpr uint32_t kUpdateSessionBufferSize = 0x80;

    edNetSessionTDU &desc = gpEdNetGamespyManager->getSessionDesc();
    desc.bOffroad = offroadSetting.getValue() != 0;
    desc.bSetting0x2c5 = setting0x8d8.getValue() != 0;
    desc.Collisions = int32_t( collisionsSetting.getValue() );
    desc.DrivingAids = int32_t( drivingAidsSetting.getValue() );
    const bool bReported = gpEdNetGamespyManager->reportSessionRules();
    pFlashPlayer->setVariableValueNonLinked( "/:LobbyAvailable", "1" );
    pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "1" );
    pFlashPlayer->setVariableValueNonLinked( "/:CreateOK", "1" );

    const int32_t spotIndex = gpScenaric->getCurrentSpotIndex();
    if ( !bReported || spotIndex == -1 ) {
        return;
    }
    uint8_t buffer[kUpdateSessionBufferSize];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::EUpdateSession() );
    message.writeInteger( spotIndex );
    message.writeInteger( int32_t( offroadSetting.getValue() ) );
    message.writeInteger( int32_t( setting0x8d8.getValue() ) );
    message.writeInteger( int32_t( collisionsSetting.getValue() ) );
    message.writeInteger( int32_t( drivingAidsSetting.getValue() ) );
    gpCP2PGameService->sendActionToOthers( message );
}

void MngLobby::loadSearchPrefs() {
    // FUN_00752960 ('pref')
    prefAllChallenges.setValue( bPrefByTheme ? 1 : 0, false );
    prefCollisionsSetting.setupOptions( 0, 2, prefCollisions,
                                        kPrefCollisionsOptions );
    prefFilterVehicle.setValue( bPrefFilterVehicle ? 1 : 0, false );
    privateSetting.setValue( bPrefPrivate ? 1 : 0, false );
    if ( bPrefPrivate ) {
        strncpy( passwordSetting.getStringBuffer(),
                 gpCP2PGameService->getSessionPassword(),
                 edNetSessionTDU::kPasswordLength );
    }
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
        listPlayer.showPlayerInfo( *this );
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
        gpCP2PGameService->setRemoteCarInstallAllowed( true );
        gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
        return;
    }

    if ( gpScenaric->getClubChallengeKind() == 2 ) {
        // The group still shares the club session: tell its members to join
        // the new game (r_find_join_inter_club, host side), then start the P2P
        // host once they answered (tick)
        ClubChallengeContext &context = gOnline.getClubChallengeContext();
        context.bInterGameCreated = true;
        gpCP2PGameService->setClubSessionActive( false );
        edStore request;
        request.updateCRC( edNetRPC::RFindJoinInterClub() );
        request.writeInteger( int32_t( context.Group ) );
        request.writeInteger( int32_t( gpCP2PGameService->getGameID() ) );
        request.writeByte( 1 );
        // FUN_00752220
        interClubAnswersPending =
            gpCP2PGameService->sendActionToOthers( request, -1, 2000u, 1u );
        OTDU_LOG_DEBUG( "MngLobby::OnHostGameResult() INTER-CLUB: %d valid "
                        "actions\n",
                        interClubAnswersPending );
        bInterClubWait = true;
        interClubWaitStart = CP2PGameService::GetTimeMs();
        return;
    }

    showHostedSession();
}

void MngLobby::showHostedSession() {
    // FUN_00754190 (tail) / FUN_00754510 (0x7546db, inlined)
    pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "1" );
    gpAI->setTrafficCategories( false, 0u );
    listPlayer.clear();
    listPlayer.Slots[0] = 0;
    listPlayer.sortByLobbyScore();
    pOwner->setLobbyState( GMLobby::LS_PlayersView );
    if ( !IsCarAllowedInSession( GetLobbyCurrentCar(),
                                 gpEdNetGamespyManager->getSessionDesc() ) ) {
        selectFirstSessionCar();
    }
    pFlashPlayer->setVariableValueNonLinked( "/:LobbyAvailable", "1" );
    pFlashPlayer->setVariableValueNonLinked( "/:CreateOK", "1" );
}

void MngLobby::onJoinSessionResult( const bool bSuccess,
                                    const bool bFromLobby ) {
    // FUN_00753fb0
    static constexpr uint64_t kJoinFailedHashcode = 0x34381e2ull;
    static constexpr uint64_t kLobbyJoinFailedHashcode = 0x3b70432ull;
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

static int32_t FindCategoryIndex( const uint64_t hashcode,
                                  const uint64_t *pCategories,
                                  const int32_t numCategories ) {
    for ( int32_t i = 0; i < numCategories; i++ ) {
        if ( pCategories[i] == hashcode ) {
            return i;
        }
    }
    return -1;
}

void MngLobby::fillSessionRestrictions( edNetSessionTDU &desc ) {
    // FUN_0075c4b0
    desc.ModelMin = 0;
    desc.ModelMax = 0x7fffffff;
    desc.BrandMin = 0ull;
    desc.BrandMax = 0x7fffffffffffffffull;
    desc.CategoryMin = 0;
    desc.CategoryMax = 0x7fffffff;
    const int32_t vehicleType = int32_t( vehicleTypeSetting.getValue() );
    if ( vehicleType == 0 ) {
        desc.TypeMin = 0;
        desc.TypeMax = 0x7fffffff;
    } else {
        desc.TypeMin = desc.TypeMax = vehicleType;
    }

    GameParameterVehicleRestriction &restriction = vehicleRestrictionSetting;
    switch ( restriction.getValue() ) {
    case 1:
        desc.BrandMin = desc.BrandMax =
            restriction.getBrand().getBrandHashcode();
        break;
    case 2:
        desc.ModelMin = desc.ModelMax =
            int32_t( restriction.getModel().getValue() );
        break;
    case 3: {
        const uint64_t category = restriction.getCategory().getSelectedOption();
        int32_t index =
            FindCategoryIndex( category, kGameParameterCarCategoryOptions, 7 );
        if ( index != -1 ) {
            desc.CategoryMin = desc.CategoryMax = index;
        }
        index =
            FindCategoryIndex( category, kGameParameterBikeCategoryOptions, 2 );
        if ( index != -1 ) {
            desc.CategoryMin = desc.CategoryMax = index;
        }
    } break;
    case 4: {
        const uint64_t from = restriction.getCategoryFrom().getSelectedOption();
        const uint64_t to = restriction.getCategoryTo().getSelectedOption();
        int32_t index =
            FindCategoryIndex( from, kGameParameterCarCategoryOptions, 7 );
        if ( index != -1 ) {
            desc.CategoryMax = index;
        }
        index = FindCategoryIndex( from, kGameParameterBikeCategoryOptions, 2 );
        if ( index != -1 ) {
            desc.CategoryMax = index;
        }
        index = FindCategoryIndex( to, kGameParameterCarCategoryOptions, 7 );
        if ( index != -1 ) {
            desc.CategoryMin = index;
        }
        index = FindCategoryIndex( to, kGameParameterBikeCategoryOptions, 2 );
        if ( index != -1 ) {
            desc.CategoryMin = index;
        }
    } break;
    default:
        break;
    }
}

void MngLobby::onHostGame() {
    // FUN_00752390
    static constexpr uint16_t kHostPort = 8889;
    static constexpr uint8_t kDefaultMaxPlayers = 8; // D11

    pOwner->setReturningToSession( false );
    pFlashPlayer->setVariableValue( "/:IsChangeCha", 0 );

    edNetSessionTDU desc;
    desc.HostAddress.Port = kHostPort;
    strncpy( desc.HostName, gpOnline->getUsername(),
             edNetSessionTDU::kStringLength );
    desc.Theme = gpScenaric->getSelectedEventParameters().getGameType();
    desc.LevelMin = int32_t( levelMinSetting.getValue() ) - 1;
    const int32_t levelMax = int32_t( levelMaxSetting.getValue() );
    desc.LevelMax = ( levelMax == 0 || levelMax == 4 ) ? 5 : levelMax;
    fillSessionRestrictions( desc );
    const int32_t drivingAids = int32_t( drivingAidsSetting.getValue() );
    desc.DrivingAids = ( drivingAids < 0 ) ? 0xff : drivingAids;
    desc.bOffroad = offroadSetting.getValue() != 0;
    desc.bSetting0x2c5 = setting0x8d8.getValue() != 0;
    desc.EntryFee = 0;
    desc.Collisions = int32_t( collisionsSetting.getValue() );
    desc.DrivingRules = int32_t( ( ( uint32_t( desc.bOffroad ) |
                                     ( uint32_t( desc.bSetting0x2c5 ) << 8 ) )
                                   << 16 ) |
                                 uint32_t( desc.DrivingAids ) );
    desc.bPrivate = privateSetting.getValue() != 0;
    const int32_t maxPlayers = int32_t( playersSetting.getValue() );
    desc.MaxPlayers =
        uint8_t( ( maxPlayers >= kMinPlayers && maxPlayers <= kMaxRacePlayers )
                     ? maxPlayers
                     : kDefaultMaxPlayers );
    desc.NumPlayers = 1;
    desc.GameState = edNetSessionTDU::GS_Waiting;
    gpEdNetGamespyManager->getSessionDesc() = desc;

    LobbySessionClient &lobbyClient = gOnline.getLobbySessionClient();
    lobbyClient.pLobby = this;
    pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "0" );
    pFlashPlayer->setVariableValueNonLinked( "/:LobbyAvailable", "1" );
    lobbyClient.create( desc );
}

void MngLobby::refreshGamesList() {
    // FUN_00757260
    if ( pFlashPlayer == nullptr ) {
        return;
    }
    pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "0" );
    LobbySessionClient &lobbyClient = gOnline.getLobbySessionClient();
    lobbyClient.pLobby = this;
    storeSearchPrefs();
    const int32_t numMovies = gpFlash->getNumMovies( 1 );
    for ( int32_t i = 0; i < numMovies; i++ ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, i );
        if ( pMovie != nullptr ) {
            pMovie->Flags |= kMovieInputListing;
        }
    }
    lobbyClient.enumerate( gpCP2PGameService->getSessionChallengeName(), this,
                           LobbySessionClient::kMaxListedGames );
}

void MngLobby::onGamesListLoaded( const int32_t numGames ) {
    OTDU_LOG_DEBUG( "MngLobby games list: %d game(s)\n", numGames );
    gamesList.onGamesListLoaded( numGames );
}

void MngLobby::joinSelectedGame() {
    // FUN_00754b60
    if ( bJoinPending || bJoinDone ) {
        return;
    }
    bJoinDone = false;
    bJoinPending = true;

    LobbySessionClient &lobbyClient = gOnline.getLobbySessionClient();
    const int32_t row = gamesList.getSelectedRow();
    if ( row >= 0 && row < LobbySessionClient::kMaxListedGames &&
         row < int32_t( lobbyClient.getRows().size() ) &&
         IsCarAllowedInSession( GetLobbyCurrentCar(),
                                lobbyClient.getRows()[row].Session ) ) {
        lobbyClient.join( lobbyClient.getRows()[row], row );
        pFlashPlayer->setVariableValue( "/:HostHasQuit", 0 );
        pFlashPlayer->setVariableValueNonLinked( "/:LobbyAvailable", "1" );
        pFlashPlayer->setVariableValueNonLinked( "/:CreateOK", "0" );
        pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "0" );
        return;
    }
    if ( pOwner != nullptr && row >= 0 &&
         row < LobbySessionClient::kMaxListedGames &&
         row < int32_t( lobbyClient.getRows().size() ) ) {
        const LobbySessionClient::Row &selected = lobbyClient.getRows()[row];
        const int32_t carIndex = FindGarageCarForSession( selected.Session );
        if ( carIndex != -1 ) {
            Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
            swapLocalCar( *pGarage->getCarAtIndex( carIndex, 0ull, false ),
                          false );
            lobbyClient.join( selected, row );
            pFlashPlayer->setVariableValue( "/:HostHasQuit", 0 );
            pFlashPlayer->setVariableValueNonLinked( "/:LobbyAvailable", "1" );
            pFlashPlayer->setVariableValueNonLinked( "/:CreateOK", "0" );
            pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "0" );
            return;
        }
    }
    pFlashPlayer->setVariableValueNonLinked( "/:LobbyAvailable", "0" );
    pFlashPlayer->setVariableValueNonLinked( "/:CreateOK", "0" );
    pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "0" );
    onJoinSessionResult( false, false );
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
        int32_t hostSide = 0;
        int32_t joinSide = 0;
        gpOnline->countClubSidePlayers( hostSide, joinSide );
        bEnoughPlayers = bAllowSoloLaunch || ( hostSide >= 2 && joinSide >= 2 );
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

void MngLobby::selectFirstSessionCar() {
    // FUN_007612b0
    Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
    for ( int32_t i = 0; i < pGarage->getNumCars(); i++ ) {
        const GarageSlot *pCar = pGarage->getCarAtIndex( i, 0ull, false );
        if ( pCar->state != CarDesc::eState::CDS_PutOnEbay &&
             IsCarAllowedInSession(
                 *pCar, gpEdNetGamespyManager->getSessionDesc() ) ) {
            swapLocalCar( *pCar, true );
            return;
        }
    }
}

void SwapLocalCar( FlashPlayer *pFlashPlayer,
                   const CarDesc &car,
                   const bool bOnline ) {
    // FUN_007610b0
    Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
    if ( pGarage->pCars[Garage::kNumSavedCarSlots].state ==
         CarDesc::eState::CDS_Rental ) {
        pGarage->endRental();
    }
    gpPlayerData->selectCurrentCar( &car );
    if ( pFlashPlayer != nullptr ) {
        const CarConfig *pConfig = gpPlayerData->getCurrentCar()->getConfig();
        if ( pConfig != nullptr ) {
            pFlashPlayer->setVariableValue( "/:player_car",
                                            pConfig->FullName.c_str() );
        }
    }

    if ( bOnline ) {
        if ( gpCP2PGameService->getLocalPlayer() != nullptr ) {
            MngLobby::reinstallLocalCar( car );
        }
        return;
    }

    Matrix4x4f_t transform = Matrix4x4f_t::Identity();
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar != nullptr && pLocalCar->getPhysicsVehicle() != nullptr &&
         pLocalCar->getPhysicsVehicle()->isSimulated() ) {
        transform = pLocalCar->getPhysicsVehicle()->getChassisWorldMatrix();
    }
    UnloadLocalPlayerCar();
    RespawnLocalPlayerCar( transform );
}

void MngLobby::swapLocalCar( const CarDesc &car, const bool bOnline ) {
    SwapLocalCar( pFlashPlayer, car, bOnline );
}

void MngLobby::storeSearchPrefs() {
    // FUN_00757260 / FUN_00757360 (inlined)
    LocalPlayerData &prefs = gpPlayerData->getLocalPlayerData();
    prefs.bSearchByTheme = bPrefByTheme;
    prefs.SearchCollisions = uint8_t( prefCollisions );
    prefs.bSearchUnknown0x15d07 = !bPrefFilterVehicle;
    prefs.bSearchPrivate = bPrefPrivate;
}

void MngLobby::retrievePassword() {
    char password[256] = {};
    if ( pFlashPlayer != nullptr &&
         pFlashPlayer->getVariableAsString( "/:password", password ) ) {
        strncpy( gpCP2PGameService->getSessionPassword(), password,
                 edNetSessionTDU::kPasswordLength );
    }
}

void MngLobby::onRentalReturnCheck( const bool bJoining ) {
    // FUN_00754d70 ('ircr' / 'ircj')
    bool bMustReturnCar = false;
    if ( gpPlayerData->isRentingCar() ) {
        if ( bJoining ) {
            LobbySessionClient &lobbyClient = gOnline.getLobbySessionClient();
            const int32_t row = gamesList.getSelectedRow();
            // FUN_00757230
            bMustReturnCar =
                row < 0 || row >= LobbySessionClient::kMaxListedGames ||
                row >= int32_t( lobbyClient.getRows().size() ) ||
                !IsCarAllowedInSession( GetLobbyCurrentCar(),
                                        lobbyClient.getRows()[row].Session );
        } else {
            edNetSessionTDU desc;
            fillSessionRestrictions( desc );
            bMustReturnCar =
                !IsCarAllowedInSession( GetLobbyCurrentCar(), desc );
        }
    }
    if ( pFlashPlayer != nullptr ) {
        pFlashPlayer->setVariableValue( "/:is_rent_car_return",
                                        bMustReturnCar ? 1 : 0 );
    }
}

void MngLobby::onPlayerQuit() {
    // FUN_00751d70
    if ( gpActiveGameMode->hasRequestedExit() ) {
        return;
    }
    if ( !pOwner->isSpectatorMode() ) {
        if ( gpCP2PGameService->getLocalPlayerIndex() >= 0 ) {
            P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
            if ( pLocal != nullptr ) {
                pLocal->setReady( false );
            }
        }
        gOnline.getLobbySessionClient().leave();
        pOwner->showLocalPlayerCar( false );
    } else {
        gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
        pOwner->setSpectatorMode( false );
        pOwner->setLobbyState( GMLobby::LS_PlayersView );
    }

    pOwner->showTrackPreview();
    disconnectAtMs = gpCP2PGameService->getNetTimeMs() + kDisconnectPopupMs;
}

void MngLobby::refreshPlayerSlots() {
    // FUN_00751e40
    listPlayer.clear();
    int32_t row = 0;
    for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer != nullptr && pPlayer->isActive() ) {
            listPlayer.Slots[row++] = i;
        }
    }
    listPlayer.sortByLobbyScore();
}

void MngLobby::onHostQuit() {
    // FUN_00752f50
    if ( pOwner != nullptr ) {
        pOwner->showTrackPreview();
    }
    gLobbyNetworkService.declareEvent( CLobbyNetworkService::LE_HostQuit, {} );
    gpEdNetGamespyManager->deleteSessionMultiChallenge();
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
    P2PPlayer *pPlayer = getPlayerAtRow( row );
    if ( pPlayer == nullptr ||
         pPlayer->getSlotIndex() == gpCP2PGameService->getLocalPlayerIndex() ||
         !pPlayer->isActive() ) {
        return;
    }
    CP2PGameService::LobbyEventParams params;
    params.Values[0] = uint32_t( pPlayer->getSlotIndex() );
    gLobbyNetworkService.declareEvent( CLobbyNetworkService::LE_Kick, params );
}

void LobbyListPlayer::addSelectedPlayerAsFriend( MngLobby &lobby ) {
    // FUN_00756e80
    FlashPlayer *pFlashPlayer = lobby.getFlashPlayer();
    const int32_t row =
        ( pFlashPlayer != nullptr )
            ? pFlashPlayer->getVariableAsInt( "/:index_player" ) - 1
            : -1;
    gpEdNetGamespyManager->addFriend( getPlayerAtRow( row ) );
}

P2PPlayer *LobbyListPlayer::getPlayerAtRow( const int32_t row ) const {
    // FUN_0042da70
    return ( row >= 0 ) ? gpCP2PGameService->getPlayer( getSortedSlot( row ) )
                        : nullptr;
}

void LobbyListPlayer::showPlayerInfo( MngLobby &lobby ) {
    // FUN_00756920
    static constexpr int32_t kDefaultPlayerLevel = 7;
    static constexpr int32_t kFirstBikeConfigID = 1500;
    static constexpr int32_t kLastBikeConfigID = 1999;

    FlashPlayer *pMovie = lobby.getFlashPlayer();
    if ( !gpCP2PGameService->isInSession() || pMovie == nullptr ) {
        return;
    }

    const int32_t row = pMovie->getVariableAsInt( "/:index_player" ) - 1;
    P2PPlayer *pPlayer = getPlayerAtRow( row );
    if ( pPlayer != nullptr && pPlayer->isActive() ) {
        SpectatorController &spectator = gOnline.getSpectatorController();
        const int32_t slot = getSortedSlot( row );
        if ( spectator.isActive() &&
             slot != gpCP2PGameService->getLocalPlayerIndex() ) {
            spectator.selectPlayer( slot );
        }

        // NOTE: Retail does not check the local player.
        P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
        const bool bCanKick =
            pLocal != nullptr && pLocal->isMaster() && !pPlayer->isMaster();
        pMovie->setVariableValue( "/:IsKickOK", bCanKick ? 1 : 0 );

        const CommonDB &commonDB = gpDatabase->getCommonDB();
        const char *pChecked = pPlayer->isIgnored() ? commonDB.CommonStrings[2]
                                                    : commonDB.CommonStrings[3];
        const char *pStatus = pPlayer->isIgnored() ? commonDB.CommonStrings[5]
                                                   : commonDB.CommonStrings[4];
        if ( pChecked != nullptr ) {
            pMovie->setVariableValue( "/:IgnoreStatus", pStatus );
        } else {
            pMovie->setVariableValueNonLinked( "/:IgnoreStatus", " " );
        }

        pMovie->setVariableValue( "/:Current_player",
                                  getPlayerAtRow( row )->getName() );
        pMovie->showFrame( pPlayer->isReady() ? "green" : "red",
                           "/player_infos/data/data/feu", false );
        const bool bDefaultLevel = !gOnline.isRankedSession() &&
                                   gpScenaric->getClubChallengeKind() == 0;
        pMovie->setVariableValue( "/:player_level",
                                  bDefaultLevel ? kDefaultPlayerLevel
                                                : pPlayer->getLevel() + 1 );

        if ( gpCP2PGameService->isLobbying() && lobby.getOwner() != nullptr ) {
            lobby.getOwner()->focusPlayersViewOnSlot( slot );
        }
    }

    P2PPlayer *pCarOwner = getPlayerAtRow( row );
    if ( pCarOwner != nullptr && pCarOwner->getCar().getDBCarID() != -1 ) {
        const CP2PCar &remoteCar = pCarOwner->getCar();
        const int32_t configID = remoteCar.getDBCarID();
        car.clear();

        DBEntryCarPhysicsData *pEntry = gpDatabase->getCarDBEntry( configID );
        const bool bKnownCar = pEntry != nullptr && IsCarEntryValid( pEntry ) &&
                               gpDatabase->carBankExists( pEntry );
        if ( bKnownCar ) {
            car.setup( uint32_t( configID ), remoteCar.getPaintIndex(),
                       remoteCar.getRimID(), remoteCar.getInteriorID(), 0u );
            car.setPaintColors( ePaintType( remoteCar.getDeluxePaintType() ),
                                remoteCar.getDeluxeColor( 0 ),
                                remoteCar.getDeluxeColor( 1 ),
                                &remoteCar.getDeluxeColor( 2 ), nullptr );
            car.setPack(
                gpDatabase->getAftermarketPack( remoteCar.getPackHashcode() ) );
        } else {
            const bool bBike =
                configID >= kFirstBikeConfigID && configID < kLastBikeConfigID;
            car.setup( uint32_t( bBike ? CarDesc::kDefaultBikeConfigID
                                       : CarDesc::kDefaultCarConfigID ),
                       remoteCar.getPaintIndex(), remoteCar.getRimID(),
                       remoteCar.getInteriorID(), 0u );
        }

        pMovie->setVariableValue( "/:car_Name", remoteCar.getCarName() );
        carSpecs.pMovie = pMovie;
        carSpecs.watch( &car, pCarOwner );
        if ( !bKnownCar ) {
            pMovie->setVariableValueNonLinked( "/:cur_group",
                                               remoteCar.getCarGroup() );
            pMovie->setVariableValue(
                "/:cur_upgrade",
                remoteCar.getPackLevel() == -1 ? 0 : remoteCar.getPackLevel() );
            pMovie->setVariableValueNonLinked( "/:cur_group_upg",
                                               remoteCar.getCarGroup() );
        }
    }

    pMovie->showFrame( "update", "/player_infos/data/data", true );
}

void LobbyListPlayer::toggleIgnoreSelectedPlayer( MngLobby &lobby ) {
    // FUN_00756e00
    FlashPlayer *pMovie = lobby.getFlashPlayer();
    if ( !gpCP2PGameService->isInSession() || pMovie == nullptr ) {
        return;
    }

    const int32_t row = pMovie->getVariableAsInt( "/:index_player" ) - 1;
    P2PPlayer *pPlayer = getPlayerAtRow( row );
    if ( gpCP2PGameService->getLocalPlayer() != nullptr && pPlayer != nullptr &&
         pPlayer->isActive() ) {
        pPlayer->toggleIgnored();
    }
    showPlayerInfo( lobby );
}

void MngLobby::hidePlayerInfo() {
    // FUN_00755bc0
    if ( pOwner != nullptr ) {
        pOwner->restorePlayersViewTarget();
    }
    listPlayer.carSpecs.detach();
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
