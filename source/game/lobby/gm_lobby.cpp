#include "shared.h"
#include "gm_lobby.h"

#include "game/drive_in/drive_in_challenge_list.h"

#include "gs_timer.h"
#include "tdu_instance.h"
#include "ai/ai_pool.h"
#include "ai/ai_road_query.h"
#include "ai/gs_ai.h"
#include "core/format.h"
#include "core/time.h"
#include "config/gs_config.h"
#include "debug/ed_debug_text.h"
#include "database/port_strings.h"
#include "game/mission/custom_race.h"
#include "input/input_device.h"
#include "render/text_renderer.h"
#include "game/game_mechanism_player.h"
#include "game/map/mng_trac_road.h"
#include "game/scenaric/ige_file.h"
#include "database/gs_database.h"
#include "filesystem/gs_file.h"
#include "flash/flash_callbacks_register.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/modal_message_box.h"
#include "flash/movie_player.h"
#include "game/mng_hud.h"
#include "game/mng_ingame_menu.h"
#include "game/mng_music.h"
#include "game/scenaric/entity/entity_check_point.h"
#include "game/scenaric/entity/entity_driver.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/parameters/game_parameter.h"
#include "game/scenaric/local_player.h"
#include "game/scenaric/spots.h"
#include "game/vehicle/car_desc.h"
#include "game/vehicle/car_state.h"
#include "game/vehicle/gs_brand_car.h"
#include "game/vehicle/gs_car_state.h"
#include "game/vehicle/vehicle_base.h"
#include "online/p2p_game_service.h"
#include "online/net/ed_net_rpc.h"
#include "online/gs_online.h"
#include "online/game_session_online.h"
#include "online/ed_net_gamespy_manager.h"
#include "online/lobby_network_service.h"
#include "core/arg_parser.h"
#include "core/ed_store.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "player_data/driver.h"
#include "player_data/achievements_data.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_garage.h"
#include "player_data/saved_ranking.h"
#include "player_data/saved_road_discovery.h"
#include "render/camera/camera_game.h"
#include "render/camera/gs_camera.h"
#include "render/draw_list.h"
#include "render/gs_render.h"
#include "system/gs_pc_options.h"
#include "world/gs_world.h"
#include "world/gs_world_streaming.h"
#include "world/mng_ocean.h"
#include "world/mng_world.h"
#include "world/streaming_manager.h"

static constexpr FlashMessage kMsgChallengeQuit = FlashMessage( "chou" );
static constexpr FlashMessage kMsgTraining = FlashMessage( "trai" );
static constexpr FlashMessage kMsgZoomIn = FlashMessage( "zoin" );
static constexpr FlashMessage kMsgZoomOut = FlashMessage( "zoou" );
static constexpr FlashMessage kMsgMapOn = FlashMessage( "maon" );
static constexpr FlashMessage kMsgMapOff = FlashMessage( "maof" );

static constexpr float kViewFadeDuration = 0.5f; // FLOAT_00f41674
static constexpr uint32_t kNbGamesRefreshDelayMs = 5000u;
static constexpr uint32_t kPlaceCarRetryDelayMs = 500u;
static constexpr uint64_t kNoSessionPopupHashcode = 0x3a7c1f2ull;
static constexpr int32_t kNoSessionPopupUserData = 0xf;
static constexpr float kGridSpacing = 4.5f;            // DAT_00f41a54
static constexpr float kGridRowSpacing = -3.5f;        // DAT_00f41c6c
static constexpr float kGridRollingShift = -2.25f;     // DAT_00f41c70
static constexpr float kMaxTeleportDistance = 8000.0f; // DAT_00f4177c

static uint32_t GetTickCountMs() {
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

static constexpr uint64_t kClubWaitingHashcode = 0x3b863c2;

static inline Driver *GetDriver() {
    return gpPlayerData->getLoadedSave()->getDriver();
}

static void ShowLocalPlayerCar( const bool bShow ) {
    // FUN_0075c8c0
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar == nullptr || pLocalCar->getVehicleInstance() == nullptr ) {
        return;
    }

    pLocalCar->getVehicleInstance()->setShouldDraw( bShow );

    EntityDriver *pDriver = pLocalCar->getDriver();
    if ( pDriver != nullptr ) {
        while ( ( pDriver->getInstanceRefCount() > 0 ) != bShow ) {
            if ( bShow ) {
                pDriver->addInstanceReference();
            } else if ( pDriver->getInstanceRefCount() > 0 ) {
                pDriver->removeInstanceReference();
            }
        }
    }

    // NOTE: Retail dereferences the physics vehicle unconditionally.
    PhysicsVehicle *pPhysicsVehicle = pLocalCar->getPhysicsVehicle();
    if ( pPhysicsVehicle != nullptr && !pPhysicsVehicle->isPaused() ) {
        PhysicsLock lock;
        pPhysicsVehicle->setPostponedPause( 1 );
    }
}

#ifdef OTDU_DEVBUILD
// -lobby_host 1 / -lobby_join 1: once the lobby shows its track preview, post
// "hoga" (host a game), or "refr" then "sega" on the first listed game
static uint32_t gDebugLobbyHostGameID = 0u;
static std::string gDebugLobbyJoin;
static CmdLineArg CmdLineArgLobbyHost( "lobby_host", []( const char *pArg ) {
    gDebugLobbyHostGameID = uint32_t( strtoul( pArg, nullptr, 10 ) );
} );
static CmdLineArg CmdLineArgLobbyJoin( "lobby_join", []( const char *pArg ) {
    gDebugLobbyJoin = pArg;
} );

// -lobby_ready_after <s> / -lobby_launch_after <s>: once the session holds two
// players, post the movie's "redy" / "host" message after that delay
// -lobby_change_spot <ID> [-lobby_change_spot_after <s>]: once the session
// holds two players, pick that challenge on the lobby map (host)
static char gDebugLobbyChangeSpot[sizeof( uint64_t ) + 1] = {};
static uint32_t gDebugLobbyChangeSpotAfterMs = 10000u;
static CmdLineArg
    CmdLineArgLobbyChangeSpot( "lobby_change_spot", []( const char *pArg ) {
        strncpy( gDebugLobbyChangeSpot, pArg, sizeof( uint64_t ) );
    } );
static CmdLineArg CmdLineArgLobbyChangeSpotAfter(
    "lobby_change_spot_after", []( const char *pArg ) {
        gDebugLobbyChangeSpotAfterMs = uint32_t( atof( pArg ) * 1000.0 );
    } );

static uint32_t gDebugLobbyReadyAfterMs = 0u;
static uint32_t gDebugLobbyLaunchAfterMs = 0u;
static CmdLineArg
    CmdLineArgLobbyReadyAfter( "lobby_ready_after", []( const char *pArg ) {
        gDebugLobbyReadyAfterMs = uint32_t( atof( pArg ) * 1000.0 );
    } );
static CmdLineArg
    CmdLineArgLobbyLaunchAfter( "lobby_launch_after", []( const char *pArg ) {
        gDebugLobbyLaunchAfterMs = uint32_t( atof( pArg ) * 1000.0 );
    } );
#endif

void ShowLobbyPlayerCar( const int32_t playerIndex, const bool bShow ) {
    // FUN_0075c090
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( playerIndex );
    CarState *pCar = ( pPlayer != nullptr ) ? pPlayer->getCarState() : nullptr;
    if ( pCar == nullptr ) {
        return;
    }

    VehicleBase *pVehicle = pCar->getVehicleInstance();
    if ( pVehicle == nullptr ) {
        return;
    }
    if ( bShow && !pVehicle->shouldDraw() ) {
        pVehicle->setShouldDraw( true );
        GhostMode &ghost = pPlayer->getCar().getGhost();
        ghost.MaxTransparency = 0xff;
        ghost.bGhost = true;
        ghost.bChanging = false;
        ghost.CurTransparency = ghost.MaxTransparency;
        ghost.stopGhost();
    } else {
        pVehicle->setShouldDraw( bShow );
    }

    EntityDriver *pDriver = pCar->getDriver();
    if ( pDriver == nullptr ) {
        return;
    }
    while ( ( pDriver->getInstanceRefCount() > 0 ) != bShow ) {
        if ( bShow ) {
            pDriver->addInstanceReference();
        } else if ( pDriver->getInstanceRefCount() > 0 ) {
            pDriver->removeInstanceReference();
        }
    }
}

static void PauseLocalPlayerCarPhysics() {
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar == nullptr ) {
        return;
    }

    PhysicsVehicle *pPhysicsVehicle = pLocalCar->getPhysicsVehicle();
    if ( pPhysicsVehicle != nullptr && pPhysicsVehicle->isActive() ) {
        PhysicsLock lock;
        pPhysicsVehicle->setPostponedPause( 1 );
    }
}

static Matrix4x4f_t ComputeGridSlotTransform( const Matrix4x4f_t &start,
                                              const int32_t gridSize,
                                              const int32_t slot,
                                              const bool bRolling ) {
    // FUN_0075ca10
    Matrix4x4f_t transform = start;
    if ( !bRolling ) {
        const float centerOffset =
            ( float( gridSize ) - 1.0f ) * 0.5f * kGridSpacing;
        transform.row( 3 ) =
            start.row( 0 ) * ( float( slot - 1 ) * kGridSpacing ) +
            start.row( 3 ) + start.row( 2 ) * 0.0f +
            start.row( 0 ) * centerOffset;
    } else {
        const int32_t rowIndex = gridSize - slot - 1;
        transform.row( 3 ) =
            start.row( 0 ) * ( float( rowIndex % 2 ) * kGridSpacing ) +
            start.row( 3 ) +
            start.row( 2 ) * ( float( rowIndex ) * kGridRowSpacing ) +
            start.row( 0 ) * kGridRollingShift;
    }
    return transform;
}

GMLobby::GMLobby()
    : GMLobbyBase(),
      PopupCallback(),
      curState( LS_None ),
      prevState( LS_None ),
      nextState( LS_None ),
      stateInitTime( 0.0f ),
      pPreviewCamera( nullptr ),
      routePreviewCamera( this ),
      startOrbitCamera( this ),
      checkpointFlybyCamera( this ),
      pFlashPlayer( nullptr ),
      bReturningToSession( false ),
      mngLobby(),
      mngLogoDisplay(),
      mngTracRoadMap(),
      mngCamGPS(),
      mngChat(),
      mngSpots(),
      mngMapViewer(),
      mapCursor(),
      lurePictureBank(),
      pCheckpointBank( nullptr ),
      gameType( EGT_TimeAttack ),
      spotType( EST_Solo ),
      maxCheckpointIndex( 0 ),
      routeDistanceKm( 0.0f ),
      pLurePicture( nullptr ),
      bLureReleasePending( false ),
      pPendingLureSpot( nullptr ),
      playersViewCamera( this ),
      pPendingTeamSpot( nullptr ),
      bExitPending( false ),
      bShowNoSessionPopup( false ),
      fallbackLureBank(),
      bPlaceCarRequest( false ),
      bPlayersViewStreamed( false ),
      placeCarRequestTime( 0u ),
      nbGamesRefreshTime( 0u ),
      spotChangeTimeout( 0u ),
      bSpotChangeAllowed( false ),
      unknown0x11a59c( 0u ),
      bQuickmatchJoin( false ) {
    // FUN_0075dde0
    gpScenaric->setInstantChallenge( false );
    setTransitionFlags( 0x33 );

    registerManager( &mngLogoDisplay );
    registerManager( &mngLobby );
    registerManager( &mngMapViewer );
    registerManager( &mngSpots );
    registerManager( &mngTracRoadMap );
    registerManager( &mngCamGPS );
    registerManager( &mngChat );
    registerManager( &mngCustomRace ); // OTDU_ADDITION

    mngTracRoadMap.setOwner( &mngSpots );
    mngLobby.setOwner( this );

    gpCP2PGameService->setSessionListener( this );
}

GMLobby::~GMLobby() {
    // FUN_0075dcd0
    gpCP2PGameService->setSessionListener( nullptr );
}

void GMLobby::initialize() {
    // FUN_007626b0
    GameModeWorldBase::initialize();

    if ( gpMngOcean != nullptr ) {
        gbOceanEnabled = true;
    }
    gpAI->setTrafficCategories( false, 0u );
    gbGameParameterOwnedCarsOnly = false;
    mngWorld.setStreamEnabled( true );
    gpMngMusic->setPlayFlags( 1 );

    pCheckpointBank = new ( TestDrive::AllocAligned(
        sizeof( ScenaricBank ), alignof( ScenaricBank ) ) ) ScenaricBank();
    gpScenaric->setCheckpointBank( pCheckpointBank );

    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    switch ( eventParameters.getSource() ) {
    case EventParameters::ES_Buffer:
    case EventParameters::ES_IGEFile:
        gpScenaric->loadPackBank( "Scenarics/Packs", "pack_cp_virtual",
                                  pCheckpointBank );
        if ( eventParameters.getSource() == EventParameters::ES_Buffer ) {
            ParseIGEFile( nullptr, gpScenaric->getTestIGEBuffer(),
                          &gIGEFileRequest, &mngActor,
                          gpScenaric->getTestIGESize(), false );
        } else {
            LoadIGEFile( &gIGEFileRequest, eventParameters.getRequestedName(),
                         &mngActor, false, &eventParameters, false, nullptr,
                         nullptr );
        }
        // OTDU_ADDITION: a custom race outlives a return from its mission
        if ( eventParameters.getSource() == EventParameters::ES_IGEFile &&
             gpTestDriveInstance->getPreviousGameMode() == GM_Mission &&
             CustomRace::IsActive( CustomRace::GetSpotHashcode(
                 eventParameters.getRequestedName() ) ) ) {
            CustomRace::Apply( eventParameters );
        } else {
            CustomRace::Deactivate();
        }
        gameType = eventParameters.getGameType();
        spotType = eventParameters.getSpotType();
        break;
    case EventParameters::ES_Online:
        gpScenaric->loadPackBank( "Scenarics/Packs", "pack_cp_virtual",
                                  pCheckpointBank );
        ParseIGEFile( nullptr, gpScenaric->getICIGEBuffer(), &gIGEFileRequest,
                      &mngActor, gpScenaric->getICIGESize(), false );
        gpScenaric->releaseICIGEBuffer();
        gpScenaric->setInstantChallenge( true );
        gameType = 3;
        spotType = 0xc0c1;
        break;
    case EventParameters::ES_CustomChallenge:
        gpScenaric->loadPackBank( "Scenarics/Packs", "pack_cp_virtual",
                                  pCheckpointBank );
        ParseIGEFile( &eventParameters,
                      gpScenaric->getCustomChallengeIGEBuffer(),
                      &gIGEFileRequest, &mngActor,
                      gpScenaric->getCustomChallengeIGESize(), false );
        eventParameters.setSource( EventParameters::ES_CustomChallenge );
        gameType = eventParameters.getGameType();
        spotType = eventParameters.getSpotType();
        break;
    default:
        break;
    }

    resetCheckpoints();

    P2PPlayer *pLocalPlayer = gpCP2PGameService->getLocalPlayer();
    if ( pLocalPlayer != nullptr && pLocalPlayer->isPaused() ) {
        pLocalPlayer->setPaused( false );
        gpCP2PGameService->sendPlayerState();
    }

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar != nullptr && pLocalCar->getPhysicsVehicle() != nullptr &&
         pLocalCar->getPhysicsVehicle()->isActive() ) {
        pLocalCar->getPhysicsVehicle()->setLean( 0.0f );
    }

    gpScenaric->setActiveExtraChallenge( nullptr );
    lurePictureBank.setBuffer(
        TestDrive::AllocAligned( MapScreenshotBank::kBufferSize, 0x10 ) );

    gpScenaric->replaceAvatarDrivers();
}

void GMLobby::reset() {
    // FUN_00761380
    GameModeScene::reset();

    gpAI->setDisableCops( true );
    gpAI->setCopsActive( false );
    gpAI->getAIPool()->removeCops();
    gpMngWorld->setDisableStreamingOnCar( true );

    StreamingManager *pStreaming = gpWorld->getStreamingManager();
    pStreaming->sectorManager.bNeedStreamUpdate = true;
    pStreaming->sectorManager.bDrawSector = false;
    pStreaming->areaGrid.bNeedStreamUpdate = true;
    pStreaming->areaGrid.bDrawArea = false;
    pStreaming->setActiveRenderLayers( 1 );

    pFlashPlayer = gpFlash->getFlashPlayer( "CHALLENG" );
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    char currentSpotType[32] = {};
    for ( int32_t i = 0; i < gpFlash->getNumMovies( 1 ); i++ ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, i );
        FlashPlayer *pPlayer =
            ( pMovie != nullptr && pMovie->MovieBank.isLoaded() )
                ? pMovie->MovieBank.getFlashPlayer()
                : nullptr;
        if ( pPlayer == pFlashPlayer ) {
            continue;
        }

        pMovie->IsMoviePaused |= 2;
        if ( pPlayer != nullptr ) {
            pPlayer->getVariableAsString( "/:CurrentSpotType",
                                          currentSpotType );
        }
    }
    pFlashPlayer->goToFrameAndPlay( 0, "/", true );
    pFlashPlayer->setVariableValueNonLinked( "/:CurrentSpotType",
                                             currentSpotType );

    if ( gpScenaric->getCurrentSpotIndex() != -1 ) {
        pSpot = gpScenaric->getSpotList().getWorldSpotChecked(
            gpScenaric->getCurrentSpotIndex() );
    }
    pLurePicture = nullptr;
    pPendingLureSpot = pSpot;

    uint32_t levelIndex = 0u;
    uint32_t movieIndex = 0u;
    if ( gpFlash->getFlashMovieIndex( &levelIndex, &movieIndex, "CHALLENG" ) ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( int32_t( levelIndex ),
                                                       int32_t( movieIndex ) );
        if ( pMovie != nullptr ) {
            pMovie->IsMoviePaused &= ~2;
        }
    }

    gpWorld->getStreamingManager()->setUnderwaterTilesRefined( false );
    mngMapViewer.setSpot( pSpot, pFlashPlayer );

    bSpectatorMode = false;
    gpCP2PGameService->setSpectatedPlayerIndex( -1 );
    bReturningToSession = false;
    bExitPending = false;
    bShowNoSessionPopup = false;
    bSpotChangeAllowed = true;
    spotChangeTimeout = 0u;
    nbGamesRefreshTime = GetTickCountMs();

    refreshChallengeInfos();

    if ( gpScenaric->isFromDriveIn() ) {
        pFlashPlayer->setVariableValueNonLinked( "/:IsDriveInChallenge", "1" );
        const DriveInData &data = gpScenaric->getDriveInData();
        char bestScoreText[0x20];
        FormatDriveInScore( bestScoreText, sizeof( bestScoreText ),
                            data.GameType, data.BestScore );
        pFlashPlayer->setVariableValueNonLinked( "/:best_score",
                                                 bestScoreText );
    }

    loadPlayerCar();

    pFlashPlayer->setVariableValue(
        "/:empty_array", gpDatabase->getStringByHashcode( 0, 0x3834a02ull ) );
    pFlashPlayer->setVariableValue( "/:FamilyLocked", 0 );
    pFlashPlayer->setVariableValue( "/:FromClub",
                                    gpScenaric->getClubChallengeKind() );

    bool bClubHost = false;
    const int32_t clubKind = gpScenaric->getClubChallengeKind();
    if ( clubKind == 1 ) {
        ClubChallengeContext &context = gOnline.getClubChallengeContext();
        bClubHost =
            gpCP2PGameService->getLocalPlayer() == nullptr && context.bClubHost;
        context.bClubHost = false;
        pFlashPlayer->setVariableValue( "/:InfosLoaded", 1 );
        pFlashPlayer->setVariableValueNonLinked(
            "/:ClubNameH",
            gpPlayerData->getLoadedSave()->getDriver()->ClubName );
    } else if ( clubKind == 2 ) {
        ClubChallengeContext &context = gOnline.getClubChallengeContext();
        bClubHost = context.bClubHost && !context.bInterGameCreated;
        pFlashPlayer->setVariableValue( "/:InfosLoaded", 1 );
        const char *pOwnClubName =
            gpPlayerData->getLoadedSave()->getDriver()->ClubName;
        if ( context.bHostSide ) {
            const int32_t mode = gpCP2PGameService->getSessionMode();
            const bool bBackFromRace =
                ( mode == CP2PGameService::SM_FromCurrentListKeepCarstate ||
                  mode == CP2PGameService::SM_FromCurrentList ) &&
                gpCP2PGameService->getLocalPlayer() != nullptr;
            pFlashPlayer->setVariableValueNonLinked( "/:ClubNameH",
                                                     pOwnClubName );
            pFlashPlayer->setVariableValueNonLinked(
                "/:ClubNameJ", bBackFromRace ? context.OpponentClubName
                                             : gpDatabase->getStringByHashcode(
                                                   0, kClubWaitingHashcode ) );
        } else {
            pFlashPlayer->setVariableValueNonLinked( "/:ClubNameH",
                                                     context.OpponentClubName );
            pFlashPlayer->setVariableValueNonLinked( "/:ClubNameJ",
                                                     pOwnClubName );
        }
    }
    if ( bClubHost ) {
        pFlashPlayer->showFrame( "host", "/", true );
        pFlashPlayer->setVariableValueNonLinked( "/:WhatPlayer", "host" );
        pFlashPlayer->setVariableValueNonLinked( "/:AfterConnect", "lobby" );
    } else {
        pFlashPlayer->setVariableValue( "/:AskRanked", 1 );
    }

    const int32_t sessionMode = gpCP2PGameService->getSessionMode();
    const bool bFromRace =
        sessionMode == CP2PGameService::SM_FromCurrentListKeepCarstate ||
        sessionMode == CP2PGameService::SM_FromCurrentList;
    const bool bClubJoin = clubKind != 0 && !bClubHost;
    if ( ( bFromRace || bClubJoin ) &&
         gpCP2PGameService->getLocalPlayer() != nullptr ) {
        returnToSession( bClubJoin );
    } else if ( bClubJoin ) {
        bShowNoSessionPopup = true;
    } else if ( gLobbyNetworkService.getJoinState() ==
                    CLobbyNetworkService::JS_JoinPending ||
                gLobbyNetworkService.getJoinState() ==
                    CLobbyNetworkService::JS_Unknown6 ) {
        bQuickmatchJoin = true;
        stateChange( LS_TrackPreview );
        ShowLocalPlayerCar( false );
        gpAI->setTrafficCategories( false, 0u );
        pFlashPlayer->setVariableValue( "/:InfosLoaded", 1 );
        pFlashPlayer->setVariableValueNonLinked( "/:WhereFrom", "multi" );
        pFlashPlayer->setVariableValueNonLinked( "/:AfterConnect",
                                                 "quickmatch_ok" );
        pFlashPlayer->setVariableValueNonLinked( "/:WhereDisco", "no_game" );
        pFlashPlayer->setVariableValueNonLinked( "/:LobbyAvailable", "1" );
        pFlashPlayer->setVariableValueNonLinked( "/:CreateOK", "1" );
        pFlashPlayer->setVariableValueNonLinked( "/:ConnectOK", "1" );
        pFlashPlayer->setVariableValue( "/:IsHostGame", 0 );
        pFlashPlayer->setVariableValueNonLinked( "/:WhatPlayer", "guest" );
        pFlashPlayer->setVariableValue(
            "/:empty_array",
            gpDatabase->getStringByHashcode( 0, 0x3834a02ull ) );
        pFlashPlayer->showFrame( "lobby_return", "/", true );

        gLobbyNetworkService.setSessionListener( this );
        if ( gLobbyNetworkService.getJoinState() ==
             CLobbyNetworkService::JS_JoinPending ) {
            gLobbyNetworkService.setJoinState(
                CLobbyNetworkService::JS_JoinAsync );
        }

        P2PPlayer *pLocalPlayer = gpCP2PGameService->getLocalPlayer();
        if ( pLocalPlayer != nullptr ) {
            pLocalPlayer->setLobbyScore( 0u );
        }
    } else {
        stateChange( LS_TrackPreview );
        ShowLocalPlayerCar( false );

        AiPool *pAIPool = gpAI->getAIPool();
        pAIPool->setTrafficPaused( false );
        pAIPool->setField0x7C( true );
        pAIPool->setField0x85( true );
        gpAI->setPauseTraffic( false );
        pFlashPlayer->setVariableValue( "/:AskRanked", 1 );
    }

    gpCP2PGameService->setRaceLaunched( false );
    gpScenaric->setTrainingLevel( false );

    const int32_t tutorialStep = gpScenaric->getIntroTutorial().getStep();
    const bool bIsTraining =
        gameType == EGT_Race && ( tutorialStep == kTutorialStatePending ||
                                  tutorialStep == kTutorialStateRunning );
    pFlashPlayer->setVariableValue( "/:IsTraining", bIsTraining ? 1 : 0 );
}

void GMLobby::tick( float deltaTime, float totalTime ) {
    // FUN_0075ff30
    GameModeScene::tick( deltaTime, totalTime );
    if ( bExitPending ) {
        return;
    }
    tickDebugSession();

    if ( spotChangeTimeout != 0u && spotChangeTimeout < GetTickCountMs() ) {
        spotChangeTimeout = 0u;
        bSpotChangeAllowed = true;
    }

    stateProcess( curState, deltaTime, SP_Update );

    if ( nbGamesRefreshTime + kNbGamesRefreshDelayMs < GetTickCountMs() ) {
        nbGamesRefreshTime = GetTickCountMs();
        updateNbGames();
    }

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar != nullptr && pLocalCar->getPhysicsVehicle() != nullptr &&
         pLocalCar->getPhysicsVehicle()->isActive() ) {
        if ( !bPlaceCarRequest &&
             placeCarRequestTime + kPlaceCarRetryDelayMs < GetTickCountMs() ) {
            placeCarRequestTime = GetTickCountMs();
            bPlaceCarRequest = true;
        }

        if ( bPlaceCarRequest &&
             gpWorld->isStreamedAround( &playersViewCamera.getSpawnPosition(),
                                        true, false ) ) {
            placeLocalPlayerCar();
            bPlaceCarRequest = false;
        }
    }

    updateLurePicture();

    // OTDU_ADDITION
    tickCustomRace();
    bCustomRacePromptInMovie = mngCustomRace.showPrompt(
        bCustomRacePromptVisible,
        pSpot != nullptr && CustomRace::IsActive( pSpot->Hashcode ) );

    if ( bShowNoSessionPopup ) {
        FlashPlayer *pMessageBoxPlayer = gpFlashMessageBox->getFlashPlayer();
        // NOTE: The PC options flag (gGSPCOptions +0x25) is assumed to be the
        // main menu one.
        if ( pMessageBoxPlayer != nullptr &&
             pMessageBoxPlayer->spriteExists( "/avert" ) &&
             gpFlashMessageBox->getDisplayState() ==
                 ModalMessageBox::MMBDS_Closed &&
             !gpPCOptions->isMainMenuOpened() ) {
            bShowNoSessionPopup = false;
            TestDrive::DisplayModalPrompt(
                false, kNoSessionPopupHashcode, 0, nullptr, this, nullptr,
                kNoSessionPopupUserData, nullptr, true, false, MPT_Warning,
                gpFlashMessageBox );
        }
    }
}

void GMLobby::draw( float /*deltaTime*/, float /*totalTime*/ ) {
    // FUN_0075f8d0
    if ( !bExitRequested &&
         gpMngMapViewer->getState() == MngMapViewer::MS_Active ) {
        mapCursor.update( pFlashPlayer, gpTimer->GameDeltaTime );
    }

    drawCustomRacePrompt(); // OTDU_ADDITION
}

void GMLobby::pause() {
    // FUN_0075f5c0
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar != nullptr && pLocalCar->getDriver() != nullptr ) {
        EntityDriver *pDriver = pLocalCar->getDriver();
        pDriver->setEnvMap( false, nullptr );
        pDriver->removeInstanceReference();
        pLocalCar->unloadDriver();
        gpScenaric->getAvatarManager().releaseAvatar( pDriver );
    }

    releasePreviewCamera();

    gpRender->setSceneViewports( 0.0f, 0.0f, 1.0f, 1.0f );
    gpMngFade->setFadeRect( Eigen::Vector2f::Zero(), 1.0f, 1.0f );
    gpMngWorld->setDisableStreamingOnCar( false );
    ShowLocalPlayerCar( true );
    gpScenaric->setLobbyMapOpened( false );
    gpPhysics->setPlayerSlowDownForced( false );

    GameModeScene::pause();
}

void GMLobby::destroy() {
    // FUN_00762560
    gpAI->setCullFromCamera( false );

    P2PPlayer *pLocalPlayer = gpCP2PGameService->getLocalPlayer();
    if ( pLocalPlayer != nullptr &&
         pLocalPlayer->getCar().getState() == CP2PCar::S_Loading ) {
        gpFile->flushPendingAsync();
        pLocalPlayer->getCar().refresh(
            gpCP2PGameService->getLocalPlayerIndex() );
    }

    releaseLurePictures();

    if ( gpTestDriveInstance->getActiveGameMode() != GM_Mission ) {
        const EventParameters::eSource source =
            gpScenaric->getSelectedEventParameters().getSource();
        if ( source == EventParameters::ES_Buffer ||
             source == EventParameters::ES_IGEFile ||
             source == EventParameters::ES_Online ||
             source == EventParameters::ES_CustomChallenge ) {
            gpScenaric->unloadBank( pCheckpointBank );
        }
        gpScenaric->setCheckpointBank( nullptr );
        if ( pCheckpointBank != nullptr ) {
            pCheckpointBank->ScenaricBank::~ScenaricBank();
            TestDrive::FreeAligned( pCheckpointBank );
        }
    }

    GameModeWorldBase::destroy();
}

bool GMLobby::onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) {
    // FUN_0075f340
    if ( *pMessage == kMsgChallengeQuit ) {
        gpScenaric->setFromGameInvite( false );
        gpCP2PGameService->setGhostingDisabled( true );

        if ( gpScenaric->isFromDriveIn() ) {
            gpScenaric->setFromDriveIn( false );
            requestExit();
            gpTestDriveInstance->setNextGameMode( GM_DriveIn );
        } else if ( gpScenaric->getClubChallengeKind() != 0 ) {
            quitLobby();
        } else {
            quitToSpotOrFreeRide();
        }
    } else if ( *pMessage == kMsgTraining ) {
        gpScenaric->setTrainingLevel( true );
        gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
        gpTestDriveInstance->setNextGameMode( GM_Mission );
        requestExit();
    }

    if ( gpMngMapViewer == nullptr ) {
        return false;
    }

    if ( !gpMngMapViewer->onFlashMessage( pMessage ) ) {
        return false;
    }

    switch ( *pMessage ) {
    case kMsgZoomIn:
        mapCursor.zoomIn( pFlashPlayer );
        return true;
    case kMsgMapOff:
        gpScenaric->setLobbyMapOpened( false );
        return true;
    case kMsgMapOn:
        gpScenaric->setLobbyMapOpened( true );
        PauseLocalPlayerCarPhysics();
        return true;
    case kMsgZoomOut:
        mapCursor.zoomOut( pFlashPlayer );
        return true;
    default:
        return true;
    }
}

void GMLobby::onClose( ePopupAnswer /*answer*/,
                       void * /*pData*/,
                       int32_t userData ) {
    // FUN_0075bf40
    if ( userData == kNoSessionPopupUserData ) {
        quitLobby();
    }
}

void GMLobby::showPlayersView() {
    // FUN_0075c270
    mngFade.startTransition( ( mngFade.getTransitionFlags() & ~0xcu ) | 1u,
                             kViewFadeDuration, &GMLobby::OnPlayersViewFadeOut,
                             reinterpret_cast<void *>( LS_PlayersView ), this );
}

void GMLobby::showTrackPreview() {
    // FUN_0075c210
    mngFade.startTransition( ( mngFade.getTransitionFlags() & ~0xcu ) | 1u,
                             kViewFadeDuration, &GMLobby::OnTrackPreviewFadeOut,
                             reinterpret_cast<void *>( LS_TrackPreview ),
                             this );
}

void GMLobby::OnPlayersViewFadeOut( void *pData, void *pSource ) {
    // FUN_0075c1e0
    GMLobby *pLobby = static_cast<GMLobby *>( pData );
    pLobby->stateChange( int32_t( reinterpret_cast<intptr_t>( pSource ) ) );
    pLobby->mngFade.setTransitionFlags( pLobby->mngFade.getTransitionFlags() |
                                        8u );
}

void GMLobby::OnTrackPreviewFadeOut( void *pData, void *pSource ) {
    // FUN_0075c170
    GMLobby *pLobby = static_cast<GMLobby *>( pData );
    pLobby->stateChange( int32_t( reinterpret_cast<intptr_t>( pSource ) ) );
    pLobby->mngFade.startTransition(
        ( pLobby->mngFade.getTransitionFlags() & ~8u ) | 5u,
        kViewFadeDuration );
}

void GMLobby::quitLobby() {
    // FUN_0075fc20
    gpEdNetGamespyManager->deleteSessionMultiChallenge();
    PauseLocalPlayerCarPhysics();

    const Driver *pDriver = GetDriver();
    const uint64_t teamSpotHashcode =
        uint64_t( pDriver->TeamSpotID ) |
        ( uint64_t( pDriver->field4_0x24 ) << 32ull );
    if ( teamSpotHashcode != 0ull ) {
        Spots &spots = gpScenaric->getSpotList();
        const int32_t spotIndex = spots.getSpotMapIndex( teamSpotHashcode );
        pPendingTeamSpot = spots.getWorldSpotChecked( spotIndex );
        bExitPending = true;

        // NOTE: Retail dereferences the team spot unconditionally.
        if ( pPendingTeamSpot == nullptr ) {
            return;
        }

        Eigen::Vector4f spotPosition( pPendingTeamSpot->X, pPendingTeamSpot->Y,
                                      pPendingTeamSpot->Z, 1.0f );
        if ( gpWorld->isAreaStreamingEnabled() ) {
            gpWorld->setStreamingPositionPtr( nullptr );
            if ( gpWorldStreaming->isEnabled() ) {
                gpWorldStreaming->setStreamCenter( nullptr );
            }
        }
        gpWorld->setStreamingPosition( &spotPosition );
        if ( gpWorldStreaming->isEnabled() ) {
            gpWorldStreaming->setStreamCenter( nullptr );
            gpWorldStreaming->setStreamCenterPosition( spotPosition );
            gpWorldStreaming->updateStreaming();
        }

        StreamingManager *pStreaming = gpWorld->getStreamingManager();
        pStreaming->sectorManager.bNeedStreamUpdate = true;
        pStreaming->sectorManager.bDrawSector = false;
        pStreaming->sectorManager.bStreamSector = true;
        gpWorldStreaming->updateStreaming();

        gpScenaric->setCurrentSpotIndex( spotIndex );
        LaunchSpotLevel( pPendingTeamSpot, true );
        return;
    }

    gpScenaric->setClubChallengeKind( 0 );
    gpScenaric->setFromGameInvite( false );
    gpCP2PGameService->setGhostingDisabled( true );
    quitToSpotOrFreeRide();
}

void GMLobby::quitToSpotOrFreeRide() {
    // FUN_0075fc20 (inlined)
    const int32_t spotIndex = gpScenaric->getCurrentSpotIndex();
    SpotMap *pCurrentSpot =
        gpScenaric->getSpotList().getWorldSpotChecked( spotIndex );
    if ( pCurrentSpot != nullptr && IsSpotRoadUnreachable( pCurrentSpot ) ) {
        requestExit();
        gpTestDriveInstance->setNextGameMode( GM_Living );
        gpScenaric->setCurrentSpotIndex( -1 );
    } else {
        requestExit();
        gpTestDriveInstance->setNextGameMode( GM_FreeRide );
    }
}

static int32_t GetSessionSpotTheme( const SpotMap *pSpot ) {
    // FUN_00760600 / FUN_007601a0 (inlined)
    static constexpr int32_t kNoTheme = 0xf;
    if ( pSpot->Type != ST_Challenge ) {
        return -1;
    }
    const int32_t theme = int32_t( pSpot->SubType >> 4 );
    return ( theme == kNoTheme ) ? -1 : theme;
}

void GMLobby::onMapSpotChanged() {
    // FUN_00760600
    static constexpr uint32_t kSpotChangeLockMs = 5000u;

    SpotMap *pMapSpot = const_cast<SpotMap *>( gpMngMapViewer->getSpot() );
    if ( pMapSpot != nullptr && pMapSpot->Hashcode != pSpot->Hashcode ) {
        pSpot = pMapSpot;
        changeSpot();
        edNetSessionTDU &desc = gpEdNetGamespyManager->getSessionDesc();
        desc.SpotHashcode = pSpot->Hashcode;
        desc.Theme = GetSessionSpotTheme( pSpot );
        gpEdNetGamespyManager->reportSessionSpot();
        spotChangeTimeout = GetTickCountMs() + kSpotChangeLockMs;
        bSpotChangeAllowed = false;
        sendUpdateSession( -1 );
    }
    stateChange( LS_PlayersView );
}

void GMLobby::changeSpot() {
    // FUN_007601a0
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal != nullptr ) {
        pLocal->setReady( false );
        CP2PGameService::LobbyEventParams params;
        params.Values[0] = pLocal->isReady() ? 1u : 0u;
        gpCP2PGameService->declareEvent( CLobbyNetworkService::LE_PlayerIsReady,
                                         params );
    }
    mngLobby.onPlayerListChanged( MngLobby::kSessionDataChanged );

    char spotName[sizeof( uint64_t ) + 1] = {};
    memcpy( spotName, &pSpot->Hashcode, sizeof( uint64_t ) );
    gpScenaric->setCurrentSpotIndex(
        gpScenaric->getSpotList().getSpotMapIndex( pSpot->Hashcode ) );

    bool bRemoved = false;
    do {
        bRemoved = false;
        for ( int32_t i = 0; i < mngActor.getActorCount(); i++ ) {
            Entity *pActor = mngActor.getActor( i );
            if ( pActor->getType() == eEntityType::ET_CHPT ||
                 pActor->getType() == eEntityType::ET_CARP ) {
                MngActor::Uninstanciate( &mngActor, pActor );
                bRemoved = true;
            }
        }
    } while ( bRemoved );

    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    LoadIGEFile( &gIGEFileRequest, spotName, &mngActor, false, &eventParameters,
                 false, nullptr, nullptr );
    gameType = eventParameters.getGameType();
    spotType = eventParameters.getSpotType();
    resetCheckpoints();
    pPendingLureSpot = pSpot;
    releasePreviewCamera();
    gpRender->setSceneViewports( 0.0f, 0.0f, 1.0f, 1.0f );
    gpMngFade->setFadeRect( Eigen::Vector2f::Zero(), 1.0f, 1.0f );
    updateTrackPreview( pSpot );
    refreshChallengeInfos();
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        ShowLobbyPlayerCar( i, false );
    }

    if ( pFlashPlayer != nullptr ) {
        const int32_t gameTypeIndex = eventParameters.getGameType();
        pFlashPlayer->setVariableValueNonLinked(
            "/:WhatPage", ( gameTypeIndex >= 0 && gameTypeIndex < 8 )
                              ? GetSpotDisplayName( gameTypeIndex )
                              : "" );
        pFlashPlayer->showFrame( "change", "title", true );
    }
    requestPlaceCar();
    edNetSessionTDU &desc = gpEdNetGamespyManager->getSessionDesc();
    desc.SpotHashcode = pSpot->Hashcode;
    desc.Theme = GetSessionSpotTheme( pSpot );
    gpEdNetGamespyManager->reportSessionSpot();
}

EntityCheckPoint *GMLobby::findCheckpoint( const int32_t index ) {
    // FUN_0075c460
    for ( int32_t i = 0; i < mngActor.getActorCount(); i++ ) {
        Entity *pActor = mngActor.getActor( i );
        if ( pActor->getType() != eEntityType::ET_CHPT ) {
            continue;
        }

        EntityCheckPoint *pCheckpoint =
            static_cast<EntityCheckPoint *>( pActor );
        if ( pCheckpoint->getIndex() == index ) {
            return pCheckpoint;
        }
    }
    return nullptr;
}

bool GMLobby::stateChange( const int32_t state ) {
    // FUN_00801470
    nextState = state;
    if ( curState != LS_None ) {
        stateProcess( curState, 0.0f, SP_Term );
    }
    prevState = curState;
    curState = state;
    stateInitTime = gpTimer->GameTotalTime;
    if ( state != LS_None ) {
        stateProcess( state, 0.0f, SP_Init );
    }
    return true;
}

bool GMLobby::stateProcess( const int32_t state,
                            const float deltaTime,
                            const eStateProcess process ) {
    // FUN_0075d8c0
    switch ( state ) {
    case LS_TrackPreview:
        if ( process == SP_Init ) {
            PauseLocalPlayerCarPhysics();
            gpCP2PGameService->setCorrectionMode( 0 );
            ShowLocalPlayerCar( false );
            if ( pPreviewCamera != nullptr ) {
                pPreviewCamera->init();
            }
        } else if ( process == SP_Update ) {
            if ( !bSpectatorMode && pPreviewCamera != nullptr ) {
                pPreviewCamera->update( deltaTime );
            }
        } else if ( process != SP_Term ) {
            return false;
        }
        return true;

    case LS_PlayersView:
        if ( process == SP_Init ) {
            OTDU_LOG_DEBUG( "GMLobby::StateProcess(PlayersView.OnInit)\n" );
            mngFade.clearTransitionCallback();
            mngFade.setTransitionFlags( mngFade.getTransitionFlags() | 8u );
            bPlayersViewStreamed = false;
            playersViewCamera.init();
            gpCP2PGameService->setCorrectionMode( 0 );
            ShowLocalPlayerCar( true );
            gpCP2PGameService->setSpectatedPlayerIndex( -1 );
            if ( bQuickmatchJoin &&
                 pFlashPlayer->getVariableAsInt( "/:IsHostGame" ) == 0 ) {
                pFlashPlayer->setVariableValue( "/:index_player", 1 );
                pFlashPlayer->showFrame( "empty", "/lobby/b0", false );
                pFlashPlayer->showFrame( "open", "/lobby/b1", false );
                bQuickmatchJoin = false;
            }
            return true;
        }
        if ( process == SP_Update ) {
            CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
            if ( gpCP2PGameService->getSessionPlayerCount() != 0 &&
                 pLocalCar != nullptr &&
                 pLocalCar->getVehicleInstance() != nullptr ) {
                VehicleBase *pDisplay = pLocalCar->getVehicleInstance();
                if ( pDisplay->isInitialized() && !pDisplay->shouldDraw() ) {
                    pDisplay->setShouldDraw( true );
                }
            }
            if ( gpMngMapViewer == nullptr ||
                 gpMngMapViewer->getState() == MngMapViewer::MS_Idle ) {
                playersViewCamera.update( deltaTime );
            }
            if ( !bPlayersViewStreamed &&
                 gpWorld->isStreamedAround( &playersViewCamera.getTarget(),
                                            true, true ) ) {
                bPlayersViewStreamed = true;
                mngFade.restartTransition(
                    ( mngFade.getTransitionFlags() & ~8u ) | 5u,
                    kViewFadeDuration );
            }
            return true;
        }
        if ( process == SP_Term ) {
            OTDU_LOG_DEBUG( "GMLobby::StateProcess(PlayersView.OnTerm)\n" );
            playersViewCamera.term();
            return true;
        }
        return false;

    case LS_SpectatorView:
        if ( process == SP_Init ) {
            OTDU_LOG_DEBUG( "GMLobby::StateProcess(SpectatorView.OnInit)\n" );
            playersViewCamera.term();
            mngFade.startTransition( ( mngFade.getTransitionFlags() & ~8u ) |
                                         5u,
                                     kViewFadeDuration );
            setSpectatorMode( true );
            ShowLocalPlayerCar( false );
            SpectatorController &spectator = gOnline.getSpectatorController();
            if ( !spectator.isActive() ) {
                spectator.enter();
                spectator.scheduleAutoSwitch();
                spectator.setSwitchAllowed( true );
            }
            if ( pFlashPlayer->getVariableAsInt( "/:IsHostGame" ) == 0 ) {
                pFlashPlayer->setVariableValue( "/:index_player", 1 );
                pFlashPlayer->showFrame( "empty", "/lobby/b0", false );
                pFlashPlayer->showFrame( "open", "/lobby/b1", false );
            }
            gpCP2PGameService->setCorrectionMode( 0 );
            return true;
        }
        if ( process == SP_Update ) {
            return true;
        }
        if ( process == SP_Term ) {
            OTDU_LOG_DEBUG( "GMLobby::StateProcess(SpectatorView.OnTerm)\n" );
            if ( gOnline.getSpectatorController().isActive() ) {
                gOnline.getSpectatorController().exit();
            }
            setSpectatorMode( false );
            gpMngWorld->setDisableStreamingOnCar( true );
            gpCamera->setMouseCam( false );
            return true;
        }
        return false;

    default:
        return false;
    }
}

void GMLobby::resetCheckpoints() {
    // FUN_0075c7c0
    maxCheckpointIndex = 0;
    for ( int32_t i = 0; i < mngActor.getActorCount(); i++ ) {
        Entity *pActor = mngActor.getActor( i );
        if ( pActor->getType() != eEntityType::ET_CHPT ) {
            continue;
        }

        EntityCheckPoint *pCheckpoint =
            static_cast<EntityCheckPoint *>( pActor );
        const int32_t index = pCheckpoint->getIndex();
        if ( index < 0 ) {
            continue;
        }

        pCheckpoint->resetEventCounters();
        if ( maxCheckpointIndex < index ) {
            maxCheckpointIndex = index;
        }
    }
    gpAI->setCullFromCamera( true );
}

bool GMLobby::loadPlayerCar() {
    // FUN_00760b70
    CarDesc *pCurrentCar = gpPlayerData->getCurrentCar();
    const int32_t carID = int32_t( pCurrentCar->getCarConfigID() );
    OTDU_LOG_DEBUG( "in LoadPlayerCar_Justine_time()" );
    gpBrandCar->reserveSlots( 1 );

    LocalPlayer &localPlayer = gpScenaric->getLocalPlayer();
    CarState *pLocalCar = localPlayer.getCarState();
    if ( pLocalCar == nullptr ) {
        VehicleSpawnParams params;
        params.PhantomMode = 1;
        pLocalCar = gpCarState->spawnVehicle( carID, 0, pCurrentCar->rimID,
                                              pCurrentCar->packHashcode, params,
                                              -1, 0, VIT_Player );
        localPlayer.setCarState( pLocalCar );
        if ( gpMngInGameMenu != nullptr ) {
            gpMngInGameMenu->resetWindowsDirection();
        }

        // NOTE: Retail dereferences the new car unconditionally.
        if ( pLocalCar != nullptr && pCurrentCar->isValid() &&
             pLocalCar->getVehicleInstance() != nullptr ) {
            pLocalCar->getVehicleInstance()->applyGaragePaint( *pCurrentCar );
        }
        gpPlayerData->applyDrivingOptions();
        gpFile->flushPendingAsync();

        if ( pLocalCar == nullptr ) {
            localPlayer.setCarState( nullptr );
            return false;
        }
    }

    VehicleBaseResources *pResource = pLocalCar->getResource();
    if ( pResource != nullptr && pResource->bDriveResource ) {
        int32_t clotheSet = 0;
        DBEntryCarPhysicsData *pCarData =
            gpDatabase->getCarDBEntry( pResource->CarID );
        if ( pCarData != nullptr && gpDatabase->isBike( pCarData ) ) {
            clotheSet = 1;
        }

        AvatarManager &avatarManager = gpScenaric->getAvatarManager();
        EntityAvatar *pAvatar = avatarManager.createAvatar(
            nullptr, clotheSet, false, ~0ull, false, 1 );
        if ( pAvatar != nullptr ) {
            if ( gpScenaric->placeDriver( pLocalCar, pAvatar->getDriver() ) ) {
                pAvatar->addInstanceReference();
            } else {
                avatarManager.releaseAvatar( pAvatar );
            }
        }
    }

    gpPlayerData->applyDrivingOptions();
    gpCamera->setDrivingOptions( gpPlayerData->getCameraShake(),
                                 gpPlayerData->getRadialBlurIntensity() );
    pLocalCar->openConvertibleWindows();
    return true;
}

void GMLobby::focusPlayersViewOnSlot( const int32_t playerIndex ) {
    // FUN_00756920 (inlined)
    const Matrix4x4f_t startTransform = mngActor.placePlayerVehicle( 1, false );
    const Matrix4x4f_t gridTransform = ComputeGridSlotTransform(
        startTransform, kNumGridSlots, 7 - playerIndex, true );
    playersViewCamera.setTarget( gridTransform.row( 3 ).transpose() );
}

void GMLobby::placeLocalPlayerCar() {
    // FUN_0075f6c0
    const Matrix4x4f_t startTransform = mngActor.placePlayerVehicle( 1, false );
    OTDU_LOG_DEBUG( "PlaceLocalCar _MngActor.SetCarPos %f %f %f",
                    startTransform( 3, 0 ), startTransform( 3, 1 ),
                    startTransform( 3, 2 ) );

    const int32_t localPlayerIndex = gpCP2PGameService->getLocalPlayerIndex();
    const Matrix4x4f_t gridTransform = ComputeGridSlotTransform(
        startTransform, kNumGridSlots, 7 - localPlayerIndex, true );

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar == nullptr || pLocalCar->getPhysicsVehicle() == nullptr ||
         !pLocalCar->getPhysicsVehicle()->isActive() ) {
        return;
    }

    PhysicsVehicle *pPhysicsVehicle = pLocalCar->getPhysicsVehicle();
    gpPhysics->setPlayerSlowDownForced( true );

    const Eigen::Vector4f streamOrigin = gpWorldStreaming->isEnabled()
                                             ? gpWorldStreaming->getPosition()
                                             : Eigen::Vector4f::Zero();
    const Eigen::Vector4f delta =
        gridTransform.row( 3 ).transpose() - streamOrigin;
    if ( delta.norm() > kMaxTeleportDistance ) {
        pPhysicsVehicle->setPostponedPause( 1 );
    }

    {
        PhysicsLock lock;
        pPhysicsVehicle->resetToTransform( gridTransform, true );
    }
    pLocalCar->resetBackOnTrack();

    gpCP2PGameService->sendPosToOthers( true );
}

void GMLobby::returnToSession( const bool bClubJoin ) {
    // FUN_00761380 (0x761e63..0x7622c5)
    bReturningToSession = true;
    gpEdNetGamespyManager->updateSessionInfo(
        uint16_t( gpCP2PGameService->getSessionPlayerCount() ),
        edNetSessionTDU::GS_Waiting );
    gpAI->setTrafficCategories( false, 0u );

    const bool bHost = gpCP2PGameService->getLocalPlayer()->isMaster();
    pFlashPlayer->setVariableValue( "/:IsHostGame", bHost ? 1 : 0 );
    pFlashPlayer->setVariableValueNonLinked( "/:WhatPlayer",
                                             bHost ? "host" : "guest" );
    pFlashPlayer->showFrame( "lobby_return", "/", true );
    gpScenaric->setP2PLoginFromInvite( false );

    LobbyListPlayer &listPlayer = mngLobby.getListPlayer();
    listPlayer.clear();

    if ( bClubJoin ) {
        gLobbyNetworkService.setSpectatorOrPlayerOnJoin();
        int32_t numSlots = 0;
        for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
            P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
            if ( pPlayer != nullptr && pPlayer->isActive() ) {
                listPlayer.Slots[numSlots++] = i;
            }
        }
        if ( !gpCP2PGameService->isLobbying() ) {
            pFlashPlayer->setVariableValue( "/:IsSpectator", 1 );
        }
        listPlayer.sortByLobbyScore();
        return;
    }

    pFlashPlayer->setVariableValueNonLinked( "/:WhereFrom", "multi" );
    pFlashPlayer->setVariableValueNonLinked( "/:WhereDisco", "multi" );
    stateChange( LS_PlayersView );
    ShowLocalPlayerCar( true );

    int32_t numSlots = 0;
    for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer == nullptr || !pPlayer->isActive() ) {
            continue;
        }
        listPlayer.Slots[numSlots++] = i;
        pPlayer->setInLobby( true );
    }

    listPlayer.sortByLobbyScore();
    if ( gpCP2PGameService->getLocalPlayerIndex() != -1 ) {
        bSpotChangeAllowed = true;
        unknown0x11a59c = 0u;
    }
}

bool GMLobby::isPlayersViewStreamed() const {
    // FUN_007cb770 on the players view spawn position
    return gpWorld->isStreamedAround( &playersViewCamera.getSpawnPosition(),
                                      true, false );
}

void GMLobby::showLocalPlayerCar( const bool bShow ) {
    ShowLocalPlayerCar( bShow );
}

GMLobby *GetActiveLobby() {
    if ( gpActiveGameMode == nullptr ||
         gpActiveGameMode->getCurrentGameMode() != GM_Lobby ||
         gpActiveGameMode->hasRequestedExit() ) {
        return nullptr;
    }
    return static_cast<GMLobby *>( gpActiveGameMode );
}

void GMLobby::tickDebugSession() {
#ifdef OTDU_DEVBUILD
    static constexpr uint32_t kDebugSessionDelayMs = 3000u;

    if ( gpCP2PGameService->getSessionPlayerCount() > 1 ) {
        static uint32_t sSessionFullMs = 0u;
        if ( sSessionFullMs == 0u ) {
            sSessionFullMs = GetTickCountMs();
        }
        const uint32_t elapsedMs = GetTickCountMs() - sSessionFullMs;
        if ( gDebugLobbyReadyAfterMs != 0u &&
             elapsedMs >= gDebugLobbyReadyAfterMs ) {
            gDebugLobbyReadyAfterMs = 0u;
            OTDU_LOG_ALWAYS( "[P2P debug] posting redy\n" );
            FlashMessage message( "redy" );
            mngLobby.onMessage( &message, pFlashPlayer );
        }
        if ( gDebugLobbyChangeSpot[0] != '\0' &&
             elapsedMs >= gDebugLobbyChangeSpotAfterMs ) {
            uint64_t hashcode = 0ull;
            memcpy( &hashcode, gDebugLobbyChangeSpot, sizeof( hashcode ) );
            SpotMap *pChosen = gpScenaric->getSpotList().getSpotMap( hashcode );
            OTDU_LOG_ALWAYS( "[P2P debug] choosing spot %s on the map\n",
                             gDebugLobbyChangeSpot );
            gDebugLobbyChangeSpot[0] = '\0';
            if ( pChosen != nullptr ) {
                mngMapViewer.chooseSpot( pChosen );
                onMapSpotChanged();
            }
        }
        if ( gDebugLobbyLaunchAfterMs != 0u &&
             elapsedMs >= gDebugLobbyLaunchAfterMs ) {
            gDebugLobbyLaunchAfterMs = 0u;
            OTDU_LOG_ALWAYS( "[P2P debug] posting host\n" );
            FlashMessage message( "host" );
            mngLobby.onMessage( &message, pFlashPlayer );
        }
    }

    if ( ( gDebugLobbyHostGameID == 0u && gDebugLobbyJoin.empty() ) ||
         curState != LS_TrackPreview ||
         gpCP2PGameService->getSessionMode() != CP2PGameService::SM_None ) {
        return;
    }
    static uint32_t sDeadlineMs = 0u;
    if ( sDeadlineMs == 0u ) {
        sDeadlineMs = GetTickCountMs() + kDebugSessionDelayMs;
        return;
    }
    if ( GetTickCountMs() < sDeadlineMs ) {
        return;
    }

    gpPlayerData->setOnline( true );
    if ( gDebugLobbyHostGameID != 0u ) {
        gDebugLobbyHostGameID = 0u;
        OTDU_LOG_ALWAYS( "[P2P debug] posting hoga\n" );
        FlashMessage message( "hoga" );
        mngLobby.onMessage( &message, pFlashPlayer );
        return;
    }

    static bool sbListRequested = false;
    if ( !sbListRequested ) {
        sbListRequested = true;
        OTDU_LOG_ALWAYS( "[P2P debug] posting refr\n" );
        FlashMessage message( "refr" );
        mngLobby.onMessage( &message, pFlashPlayer );
        return;
    }
    if ( gOnline.getLobbySessionClient().isBusy() ) {
        return;
    }
    if ( mngLobby.getGamesList().getListLength() < 1 ) {
        static uint32_t sNextRefreshMs = 0u;
        if ( GetTickCountMs() >= sNextRefreshMs ) {
            sNextRefreshMs = GetTickCountMs() + kDebugSessionDelayMs;
            FlashMessage message( "refr" );
            mngLobby.onMessage( &message, pFlashPlayer );
        }
        return;
    }
    gDebugLobbyJoin.clear();
    OTDU_LOG_ALWAYS( "[P2P debug] posting sega (row 0 of %d)\n",
                     mngLobby.getGamesList().getListLength() );
    FlashMessage message( "sega" );
    mngLobby.onMessage( &message, pFlashPlayer );
#endif
}

void GMLobby::onPlayerJoined( const int32_t playerIndex ) {
    // FUN_0075d790
    OTDU_LOG_DEBUG( "GMLobby::OnIncomingPlayer %d\n", playerIndex );
    mngLobby.onPlayerListChanged( playerIndex );
    placeCarRequestTime = 0u;
    if ( gpCP2PGameService->getLocalPlayerIndex() == playerIndex ) {
        requestPlaceCar();
        return;
    }

    ShowLobbyPlayerCar( playerIndex, false );
    if ( gpCP2PGameService->getLocalPlayerIndex() == -1 ) {
        return;
    }
    requestPlaceCar();
    if ( gpCP2PGameService->getLocalPlayer()->isMaster() ) {
        sendUpdateSession( playerIndex );
    }
}

void GMLobby::onPlayerRemoving( const int32_t playerIndex ) {
    // FUN_0075d140
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( playerIndex );
    if ( !mngLobby.isShowingPlayerInfo() || pPlayer == nullptr ||
         pPlayer->isMaster() || pFlashPlayer == nullptr ) {
        return;
    }

    int32_t viewedIndex = gpCP2PGameService->getLocalPlayerIndex();
    SpectatorController &spectator = gOnline.getSpectatorController();
    if ( spectator.isActive() ) {
        spectator.requestSwitch( false );
        viewedIndex = gpCP2PGameService->getSpectatedPlayerIndex();
        if ( viewedIndex == -1 ) {
            spectator.requestSwitch( false );
            return;
        }
    }
    const int32_t row = mngLobby.getListPlayer().findRow( viewedIndex );
    if ( row == -1 ) {
        return;
    }
    pFlashPlayer->setVariableValue( "/:index_player", row );
    pFlashPlayer->setVariableValueNonLinked(
        "/:Current_player",
        gpCP2PGameService->getPlayer( viewedIndex )->getName() );
    pFlashPlayer->showFrame( "change", "/player_infos/sur", false );
    pFlashPlayer->showFrame( "change", "/player_infos/data", false );
}

void GMLobby::onPlayerRemoved( const int32_t playerIndex ) {
    // FUN_0075d010
    OTDU_LOG_DEBUG( "GMLobby::OnLeavingPlayerEnd %d\n", playerIndex );
    mngLobby.onPlayerListChanged( MngLobby::kPlayerLeftCode + playerIndex );
    if ( gpCP2PGameService->getLocalPlayerIndex() != -1 ) {
        requestPlaceCar();
    }
    ClubChallengeContext &context = gpOnline->getClubChallengeContext();
    if ( gpScenaric->getClubChallengeKind() != 2 || !context.bHostSide ) {
        return;
    }
    int32_t hostSide = 0;
    int32_t joinSide = 0;
    gpOnline->countClubSidePlayers( hostSide, joinSide );
    if ( joinSide > 0 ) {
        return;
    }
    pFlashPlayer->setVariableValueNonLinked(
        "/:ClubNameH", gpPlayerData->getLoadedSave()->getDriver()->ClubName );
    pFlashPlayer->setVariableValueNonLinked(
        "/:ClubNameJ",
        gpDatabase->getStringByHashcode( 0, kClubWaitingHashcode ) );
    memset( context.OpponentClubName, 0, sizeof( context.OpponentClubName ) );
    context.OpponentClubID = 0u;
    memset( context.JoinSideUserIDs, 0, sizeof( context.JoinSideUserIDs ) );
    gpEdNetGamespyManager->setClubStatus( 0 );
}

bool GMLobby::onInterClubInfo( const int32_t senderIndex,
                               edStore &message,
                               edStore &reply ) {
    // FUN_007606b0 (gmclub::e_inter_club_info)
    const uint32_t playerID = message.readUInteger();
    const uint32_t teamID = message.readUInteger();
    OTDU_LOG_DEBUG( "GMLobby::OnGameModeAction(CRC_E_INTER_CLUB_INFO) ==> "
                    "playerID: %u teamID: %u\n",
                    playerID, teamID );
    ClubChallengeContext &context = gOnline.getClubChallengeContext();
    reply.updateCRC( edNetRPC::RInterClubInfo() );
    if ( !context.bHostSide ) {
        reply.writeByte( 2 );
        return true;
    }

    uint8_t result = 1;
    if ( teamID == gpPlayerData->getLoadedSave()->getDriver()->TeamID ) {
        OTDU_LOG_DEBUG( "GMLobby::OnGameModeAction(CRC_E_INTER_CLUB_INFO) ==> "
                        "member of my club\n" );
    } else if ( context.OpponentClubID != 0u &&
                teamID != context.OpponentClubID ) {
        OTDU_LOG_DEBUG( "GMLobby::OnGameModeAction(CRC_E_INTER_CLUB_INFO) ==> "
                        "teamId: %u is not the opponent club\n",
                        teamID );
        result = 0;
    } else {
        int32_t slot = 0;
        while ( slot < ClubChallengeContext::kMaxGroupUsers &&
                context.JoinSideUserIDs[slot] != 0u ) {
            slot++;
        }
        if ( slot < ClubChallengeContext::kMaxGroupUsers ) {
            context.JoinSideUserIDs[slot] = playerID;
            context.OpponentClubID = teamID;
            message.readStringNoAlloc( context.OpponentClubName,
                                       sizeof( context.OpponentClubName ) );
            pFlashPlayer->setVariableValueNonLinked( "/:ClubNameJ",
                                                     context.OpponentClubName );
            OTDU_LOG_DEBUG( "GMLobby::OnGameModeAction(CRC_E_INTER_CLUB_INFO) "
                            "==> teamName: %s\n",
                            context.OpponentClubName );
            gpEdNetGamespyManager->setClubStatus( 1 );
        } else {
            OTDU_LOG_DEBUG( "GMLobby::OnGameModeAction(CRC_E_INTER_CLUB_INFO) "
                            "==> playerID: %u, opponent club full\n",
                            playerID );
            result = 0;
        }
    }

    if ( result == 0 &&
         senderIndex != gpCP2PGameService->getLocalPlayerIndex() &&
         gpCP2PGameService->getPlayer( senderIndex ) != nullptr ) {
        onPlayerRemoving( senderIndex );
        gpCP2PGameService->uninstallPlayer( senderIndex );
        onPlayerRemoved( senderIndex );
    }

    reply.writeByte( result );
    for ( const uint32_t userID : context.HostSideUserIDs ) {
        reply.writeInteger( int32_t( userID ) );
    }
    return true;
}

void GMLobby::onActionAnswer( const int32_t senderIndex,
                              const uint16_t requestCRC,
                              const bool bAcked,
                              edStore *pReply ) {
    // FUN_0075c2d0
    if ( !bAcked || senderIndex == -1 || pReply == nullptr ) {
        if ( requestCRC == edNetRPC::RCreateInterClub() ||
             requestCRC == edNetRPC::RFindJoinInterClub() ) {
            mngLobby.onInterClubAnswer();
        }
        return;
    }
    const uint16_t answerCRC = pReply->getStreamCRC();
    if ( answerCRC != edNetRPC::ACreateInterClub() &&
         answerCRC != edNetRPC::AFindJoinInterClub() ) {
        return;
    }
    const uint8_t result = pReply->readByte();
    P2PPlayer *pSender = gpCP2PGameService->getPlayer( senderIndex );
    OTDU_LOG_DEBUG( "CLUB : %s RECEIVED ANSWER %s (OK = %d) from %s\n",
                    GetDriver()->ClubName,
                    ( answerCRC == edNetRPC::ACreateInterClub() )
                        ? "CRC_A_CREATE_INTER_CLUB"
                        : "CRC_A_FIND_JOIN_INTER_CLUB",
                    result, ( pSender != nullptr ) ? pSender->getName() : "" );
    mngLobby.onInterClubAnswer();
}

bool GMLobby::onGameModeAction( const int32_t senderIndex,
                                edStore &message,
                                edStore &reply ) {
    // FUN_007606b0
    static constexpr int32_t kRaceMessageBackToLobby = 10;

    const uint16_t crc = message.getStreamCRC();
    if ( crc == edNetRPC::EGMechanics() ) {
        // FUN_00423470
        if ( message.readByte() == kRaceMessageBackToLobby ) {
            stateChange( LS_PlayersView );
            for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
                gpCP2PGameService->getPlayer( i )->setInLobby( true );
            }
            gpCP2PGameService->setLobbying( true );
            requestPlaceCar();
            ShowLocalPlayerCar( true );
        }
        return true;
    }

    if ( crc == edNetRPC::EInterClubInfo() ) {
        return onInterClubInfo( senderIndex, message, reply );
    }

    if ( crc != edNetRPC::EUpdateSession() ) {
        return false;
    }

    const int32_t spotIndex = message.readInteger();
    const int32_t offroad = message.readInteger();
    const int32_t value0x8d8 = message.readInteger();
    const int32_t collisions = message.readInteger();
    const int32_t drivingAids = message.readInteger();
    mngLobby.getOffroadSetting().setValue( offroad, false );
    mngLobby.getSetting0x8d8().setValue( value0x8d8, false );
    mngLobby.getCollisionsSetting().setValue( collisions, false );
    mngLobby.getDrivingAidsSetting().setupOptions(
        0, 3, drivingAids, kGameParameterDrivingAidOptions );
    edNetSessionTDU &sessionDesc = gpEdNetGamespyManager->getSessionDesc();
    sessionDesc.bOffroad = mngLobby.getOffroadSetting().getValue() != 0;
    sessionDesc.bSetting0x2c5 = mngLobby.getSetting0x8d8().getValue() != 0;
    sessionDesc.Collisions =
        int32_t( mngLobby.getCollisionsSetting().getValue() );
    sessionDesc.DrivingAids =
        int32_t( mngLobby.getDrivingAidsSetting().getValue() );

    SpotMap *pSessionSpot =
        gpScenaric->getSpotList().getWorldSpotChecked( spotIndex );
    if ( pSessionSpot != nullptr && pSpot != nullptr &&
         pSessionSpot->Hashcode != pSpot->Hashcode ) {
        pSpot = pSessionSpot;
        changeSpot();
        stateChange( gpCP2PGameService->isLobbying() ? LS_PlayersView
                                                     : LS_SpectatorView );
        if ( pFlashPlayer != nullptr ) {
            // FUN_009afbc0
            const int32_t gameTypeIndex =
                gpScenaric->getSelectedEventParameters().getGameType();
            pFlashPlayer->setVariableValueNonLinked(
                "/:WhatPage", ( gameTypeIndex >= 0 && gameTypeIndex < 8 )
                                  ? GetSpotDisplayName( gameTypeIndex )
                                  : "" );
            pFlashPlayer->showFrame( "change", "title", true );
        }
        requestPlaceCar();
    }

    mngLobby.loadSessionParams();
    mngLobby.resetVehicleList();
    return true;
}

void GMLobby::onSessionLost( const uint32_t gameID, const int32_t reason ) {
    // FUN_0075ce60
    static constexpr uint64_t kEmptyArrayHashcode = 0x3834a02ull;

    OTDU_LOG_DEBUG( "at %.3f GMLobby::OnSessionLost gameid %u\n",
                    float( CP2PGameService::GetTimeMs() ) * 0.001f, gameID );
    pFlashPlayer->setVariableValue(
        "/:empty_array",
        gpDatabase->getStringByHashcode( 0, kEmptyArrayHashcode ) );
    if ( gpScenaric->getSelectedEventParameters().getSpotType() == EST_Solo ) {
        return;
    }

    FlashClip avertClip;
    if ( pFlashPlayer != nullptr &&
         pFlashPlayer->getClipPlayer( "/avert", &avertClip ) ) {
        uint32_t database = 0;
        uint64_t hashcode = 0ull;
        GetSessionLostMessage( reason, hashcode, database );
        const char *pText =
            gpDatabase->getStringByHashcode( database, hashcode );
        if ( pText == nullptr ) {
            pText = "#translation not found";
        }
        if ( gLobbyNetworkService.getJoinState() ==
             CLobbyNetworkService::JS_JoinP2P ) {
            gLobbyNetworkService.resetCreateJoinRequestState();
        }
        if ( gpScenaric->getClubChallengeKind() != 0 ) {
            pFlashPlayer->setVariableValue( "/:msg", pText );
            pFlashPlayer->setVariableValueNonLinked( "/avert/:action",
                                                     "host_quit" );
            pFlashPlayer->showFrame( "club", "/avert", true );
            leaveLobbySession();
            return;
        }
        pFlashPlayer->showFrame( "hostHasQuit", "/avert", true );
        pFlashPlayer->setVariableValue( "/:m_AvertText", pText );
        avertClip.setProperty( eFlashProperty::FP_Visible, true );
    }
    leaveLobbySession();
}

bool GMLobby::sendUpdateSession( const int32_t playerIndex ) {
    // FUN_0075d690
    static constexpr uint32_t kUpdateSessionBufferSize = 0x80;

    const int32_t spotIndex =
        gpScenaric->getSpotList().getSpotMapIndex( pSpot->Hashcode );
    if ( spotIndex == -1 ) {
        return false;
    }

    uint8_t buffer[kUpdateSessionBufferSize];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::EUpdateSession() );
    message.writeInteger( spotIndex );
    message.writeInteger( int32_t( mngLobby.getOffroadSetting().getValue() ) );
    message.writeInteger( int32_t( mngLobby.getSetting0x8d8().getValue() ) );
    message.writeInteger(
        int32_t( mngLobby.getCollisionsSetting().getValue() ) );
    message.writeInteger(
        int32_t( mngLobby.getDrivingAidsSetting().getValue() ) );
    if ( playerIndex != -1 ) {
        return gpCP2PGameService->sendActionToPlayer( playerIndex, message );
    }
    return gpCP2PGameService->sendActionToOthers( message ) > 0;
}

void GMLobby::leaveLobbySession() {
    // FUN_0075c970
    gpCP2PGameService->setLobbying( false );
    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
    gpEdNetGamespyManager->deleteSessionMultiChallenge();
    stateChange( LS_TrackPreview );

    AiPool *pAIPool = gpAI->getAIPool();
    pAIPool->setTrafficPaused( false );
    pAIPool->setField0x7C( true );
    pAIPool->setField0x85( true );
    gpAI->setPauseTraffic( false );
    ShowLocalPlayerCar( false );
    // NOTE: Retail also clears MngLobby +0xd88, a field nothing reads.
}

bool GMLobby::refreshChallengeInfos() {
    // FUN_0075e8a0
    static constexpr uint64_t kGameModeHashcodes[4] = { 0x340be70, 0x35000b0,
                                                        0x35f42f0, 0x36e8530 };
    static constexpr uint64_t kTimeAttackRulesHashcode = 0x342c1d1;
    static constexpr uint64_t kSpeedRulesHashcode = 0x3609cf7;
    static constexpr uint64_t kSpeedNoStartRulesHashcode = 0x36fdf37;
    static constexpr uint64_t kRaceRulesHashcode = 0x3708891;
    static constexpr uint32_t kSpeedRulesDatabase = 11;

    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    eventParameters.setNameVariable( pFlashPlayer, "/:SpotName" );

    // NOTE: Retail always enters the lobby with a spot; the -gm 23 debug boot
    // has none.
    if ( pSpot != nullptr ) {
        if ( gpMngSectorName == nullptr ) {
            pFlashPlayer->setVariableValueNonLinked( "/:Adress", " " );
        } else {
            const char *pSectorName = gpMngSectorName->getSectorName(
                Eigen::Vector4f( pSpot->X, pSpot->Y, pSpot->Z, 0.0f ) );
            if ( pSectorName != nullptr ) {
                pFlashPlayer->setVariableValueNonLinked( "/:Adress",
                                                         pSectorName );
            }
        }
    }

    if ( pSpot != nullptr ) {
        char spotHashcodeName[sizeof( uint64_t ) + 1] = {};
        memcpy( spotHashcodeName, &pSpot->Hashcode, sizeof( uint64_t ) );
        gpCP2PGameService->setSessionChallengeName( spotHashcodeName );
        gpCP2PGameService->setSessionSpotHashcode( pSpot->Hashcode );
    }

    // NOTE: Retail keys the driving rules and the cup lookup below with the
    // spot index (the high dword of the rules hashcode is uninitialized there).
    const int32_t spotIndex =
        ( pSpot != nullptr )
            ? gpScenaric->getSpotList().getSpotMapIndex( pSpot->Hashcode )
            : -1;
    eventParameters.setNameVariable( pFlashPlayer, "/:ChallengeName" );
    eventParameters.setNameVariable( pFlashPlayer, "/:Title" );

    const char *pRulesText = nullptr;
    GameParameterDBString &description =
        eventParameters.getDatabaseDescription();
    if ( description.getValue() >= 0 ) {
        pFlashPlayer->setVariableValue( "/:GameRules",
                                        description.getDisplayText() );
    } else {
        uint32_t rulesDatabase = 0;
        uint64_t rulesHashcode = 0ull;
        switch ( eventParameters.getGameType() ) {
        case EGT_TimeAttack:
            rulesHashcode = kTimeAttackRulesHashcode;
            break;
        case EGT_Speed:
            rulesDatabase = kSpeedRulesDatabase;
            rulesHashcode =
                ( eventParameters.getStartChallenge().getValue() != 0 )
                    ? kSpeedRulesHashcode
                    : kSpeedNoStartRulesHashcode;
            break;
        case EGT_Race:
            rulesHashcode = kRaceRulesHashcode;
            break;
        default:
            rulesHashcode = uint64_t( uint32_t( spotIndex ) );
            break;
        }

        if ( rulesHashcode != 0ull ) {
            pRulesText =
                gpDatabase->getStringByHashcode( rulesDatabase, rulesHashcode );
        }
        if ( pRulesText != nullptr ) {
            pFlashPlayer->setVariableValue( "/:GameRules", pRulesText );
        } else {
            pFlashPlayer->setVariableValueNonLinked( "/:GameRules", " " );
        }
    }

    char rewardText[0x20] = " ";
    const int32_t reward =
        int32_t( eventParameters.getRewardMoney().getValue() );
    if ( reward > 0 ) {
        FormatMoneyString( rewardText, reward );
    }
    pFlashPlayer->setVariableValueNonLinked( "/:GoldReward", rewardText );

    int32_t cup =
        gpPlayerData->getLoadedSave()->getRanking()->getChallengeResult(
            uint64_t( int64_t( spotIndex ) ) );
    if ( cup <= 0 ) {
        cup = 4;
    }
    pFlashPlayer->setVariableValue( "/:WhatCup", cup );

    if ( eventParameters.getGameType() != EGT_Speed ) {
        int32_t numCheckpoints = 0;
        for ( int32_t i = 0; i < mngActor.getActorCount(); i++ ) {
            Entity *pActor = mngActor.getActor( i );
            if ( pActor->getType() != eEntityType::ET_CHPT ) {
                continue;
            }
            numCheckpoints++;
            const EntityCheckPoint *pCheckpoint =
                static_cast<const EntityCheckPoint *>( pActor );
            const Eigen::Vector4f position =
                pCheckpoint->getModelMatrix().row( 3 ).transpose();
            ProjectOnRoad(
                position, nullptr, nullptr, false,
                mngTracRoadMap.getWaypoint( pCheckpoint->getIndex() - 1 ) );
        }

        mngTracRoadMap.setLobby( true );
        mngTracRoadMap.setNumWaypoints( numCheckpoints );
        mngTracRoadMap.solveLegs( true );
        mngTracRoadMap.setLobby( false );
        routeDistanceKm =
            ComputeEventRouteLength( &eventParameters, &mngTracRoadMap ) *
            0.001f;

        char distanceText[0x80];
        FormatRouteDistance( routeDistanceKm, distanceText );
        pFlashPlayer->setVariableValueNonLinked( "/:Distance", distanceText );
    }

    const int32_t gameTypeIndex = eventParameters.getGameType();
    const char *pGameModeText = pRulesText;
    if ( gameTypeIndex >= 0 && gameTypeIndex < 4 ) {
        pGameModeText = gpDatabase->getStringByHashcode(
            0, kGameModeHashcodes[gameTypeIndex] );
    }
    if ( pGameModeText != nullptr ) {
        pFlashPlayer->setVariableValue( "/:GameMode", pGameModeText );
    } else {
        pFlashPlayer->setVariableValueNonLinked( "/:GameMode", "" );
    }

    if ( gAIConfig.NumOpponentsOverride < 0 && !gAIConfig.bAIReplacePlayer ) {
        pFlashPlayer->setVariableValueNonLinked(
            "/:WhatSpotType", GetSpotDisplayTypeName(
                                  eventParameters.getSpotType() - EST_Solo ) );
        pFlashPlayer->setVariableValueNonLinked(
            "/:WhatSpot", ( gameTypeIndex >= 0 && gameTypeIndex < 4 )
                              ? GetSpotDisplayName( gameTypeIndex )
                              : "" );
        IPlayerData *pSave = gpPlayerData->getLoadedSave();
        const CarDesc &currentCar =
            pSave->getGarage()->pCars[pSave->getDriver()->CurrentCar];
        pFlashPlayer->setVariableValue(
            "/:player_car", currentCar.getConfig()->FullName.c_str() );
    } else {
        pFlashPlayer->setVariableValueNonLinked( "/:WhatSpotType", "solo" );
    }

    updateTrackPreview( pSpot );

    char restrictionText[0x80];
    if ( eventParameters.getSpotType() == EST_Solo ) {
        pFlashPlayer->setVariableValueNonLinked( "/:IsSolo", "1" );
        pFlashPlayer->setVariableValueNonLinked( "/:IsOnline", "0" );
        eventParameters.buildVehicleRestrictionText(
            restrictionText, sizeof( restrictionText ) - 1, false );
        eventParameters.setGroupRestrictionVars( pFlashPlayer );
        pFlashPlayer->setVariableValueNonLinked( "/:vehicle_restriction",
                                                 restrictionText );
        updateNbGames();
    } else {
        pFlashPlayer->setVariableValueNonLinked( "/:IsSolo", "0" );
        pFlashPlayer->setVariableValueNonLinked( "/:IsOnline", "1" );
        updateNbGames();
        eventParameters.buildVehicleRestrictionText(
            restrictionText, sizeof( restrictionText ) - 1, false );
        eventParameters.setGroupRestrictionVars( pFlashPlayer );
        pFlashPlayer->setVariableValueNonLinked( "/:vehicle_restriction",
                                                 restrictionText );
    }

    updateRecordsAndRewards();
    updateLevelAndCarLocks();
    return true;
}

void GMLobby::updateTrackPreview( SpotMap *pTargetSpot ) {
    // FUN_0075e650
    if ( pTargetSpot == nullptr ) {
        releasePreviewCamera();
        gpRender->setSceneViewports( 0.0f, 0.0f, 1.0f, 1.0f );
        gpMngFade->setFadeRect( Eigen::Vector2f::Zero(), 1.0f, 1.0f );
        return;
    }

    char isTrackPreview[32] = "1";
    gpCamera->findAndSetCameraMode( 0, 0, 1.0f );

    const Eigen::Vector4f spotPosition( pTargetSpot->X, pTargetSpot->Y,
                                        pTargetSpot->Z, 1.0f );
    AiRoadLocation location;
    ProjectOnRoad( spotPosition, nullptr, nullptr, false, &location );
    const Eigen::Vector4f roadPosition = location.Frame.row( 3 ).transpose();

    CameraGame *pCamera = gpCamera->getActiveCamera();
    pCamera->setTarget( Eigen::Vector4f(
        roadPosition.x() + 1.0f, roadPosition.y(), roadPosition.z(), 1.0f ) );
    pCamera->setPosition( roadPosition );
    pCamera->updateMatrix( pCamera->getWorldPositionOffset(), pCamera->getUp(),
                           pCamera->getTargetOffset() );

    releasePreviewCamera();

    switch ( gameType ) {
    case EGT_TimeAttack:
    case EGT_Race:
        pPreviewCamera = &routePreviewCamera;
        break;
    case EGT_Speed:
        pPreviewCamera =
            ( maxCheckpointIndex > 1 )
                ? static_cast<LobbyCamera *>( &checkpointFlybyCamera )
                : static_cast<LobbyCamera *>( &startOrbitCamera );
        isTrackPreview[0] = '0';
        break;
    default:
        pPreviewCamera = &startOrbitCamera;
        isTrackPreview[0] = '0';
        break;
    }

    pFlashPlayer->setVariableValueNonLinked( "/:IsTrackPreview",
                                             isTrackPreview );
}

bool GMLobby::updateNbGames() {
    // FUN_0075d240
    if ( pSpot != nullptr && spotType != EST_Solo ) {
        const int32_t worldIndex =
            gpScenaric->getSpotList().getSpotMapIndex( pSpot->Hashcode );
        pFlashPlayer->setVariableValue( "/:NbGames",
                                        GetSpotOnlineGameCount( worldIndex ) );
        return true;
    }

    pFlashPlayer->setVariableValueNonLinked( "/:NbGames", "--" );
    return true;
}

void GMLobby::updateRecordsAndRewards() {
    // FUN_0075e1a0
    static constexpr uint64_t kNoRecordHashcode = 0x3a8ac52;
    static constexpr float kMetersPerSecondToMph = 2.2374146f;
    static constexpr float kMetersPerSecondToKmh = 3.6f;
    static constexpr float kSilverRewardRatio = 0.25f;
    static constexpr float kBronzeRewardRatio = 0.1f;

    SpotMap *pCurrentSpot = gpScenaric->getSpotList().getWorldSpotChecked(
        gpScenaric->getCurrentSpotIndex() );
    const uint64_t spotHashcode =
        ( pCurrentSpot != nullptr ) ? pCurrentSpot->Hashcode : 0ull;
    SavedRanking *pRanking = gpPlayerData->getLoadedSave()->getRanking();
    const int32_t cup = pRanking->getChallengeResult( spotHashcode );
    pFlashPlayer->setVariableValue( "/:MyCup", ( cup <= 0 ) ? 0 : cup );

    if ( spotType != EST_Solo ) {
        return;
    }

    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    const int32_t reward =
        int32_t( eventParameters.getRewardMoney().getValue() );
    const char *pNoRecordText =
        gpDatabase->getStringByHashcode( 0, kNoRecordHashcode );
    bool bWinnerOnly = false;
    char text[0x20];
    switch ( gameType ) {
    case EGT_Race:
        if ( cup != -1 ) {
            FormatRaceTime( text,
                            pRanking->getChallengeBestScore( spotHashcode ) );
            pFlashPlayer->setVariableValueNonLinked( "/:Player_record", text );
        } else {
            pFlashPlayer->setVariableValueNonLinked( "/:Player_record",
                                                     pNoRecordText );
        }
        pFlashPlayer->setVariableValueNonLinked( "/:TimeList_ref1", " " );
        pFlashPlayer->setVariableValueNonLinked( "/:TimeList_ref2", " " );
        pFlashPlayer->setVariableValueNonLinked( "/:TimeList_ref3", " " );
        if ( eventParameters.getNumOpponents().getValue() == 1 ||
             ( eventParameters.getLoop().getValue() >= 1 &&
               eventParameters.getNumLaps().getValue() == 0 ) ) {
            bWinnerOnly = true;
        }
        break;
    case EGT_Speed: {
        if ( cup != -1 ) {
            const CommonDB &commonDatabase = gpDatabase->getCommonDB();
            float speed = pRanking->getChallengeBestScore( spotHashcode );
            const char *pUnit = nullptr;
            if ( gpPlayerData->isUsingImperialUnits() ) {
                speed *= kMetersPerSecondToMph;
                pUnit = commonDatabase.CommonStrings[0];
            } else {
                speed *= kMetersPerSecondToKmh;
                pUnit = commonDatabase.CommonStrings[1];
            }
            snprintf( text, sizeof( text ), "%.2f %s", speed, pUnit );
            pFlashPlayer->setVariableValueNonLinked( "/:Player_record", text );
        } else {
            pFlashPlayer->setVariableValueNonLinked( "/:Player_record",
                                                     pNoRecordText );
        }
        pFlashPlayer->setVariableValueNonLinked(
            "/:TimeList_ref1",
            eventParameters.getGoldSpeed().getDisplayText() );
        pFlashPlayer->setVariableValueNonLinked(
            "/:TimeList_ref2",
            eventParameters.getSilverSpeed().getDisplayText() );
        pFlashPlayer->setVariableValueNonLinked(
            "/:TimeList_ref3",
            eventParameters.getBronzeSpeed().getDisplayText() );
    } break;
    case EGT_TimeAttack:
        FormatRaceTime(
            text, float( eventParameters.getGoldTime().getValue() ) * 0.001f );
        pFlashPlayer->setVariableValueNonLinked( "/:TimeList_ref1", text );
        FormatRaceTime( text,
                        float( eventParameters.getSilverTime().getValue() ) *
                            0.001f );
        pFlashPlayer->setVariableValueNonLinked( "/:TimeList_ref2", text );
        FormatRaceTime( text,
                        float( eventParameters.getBronzeTime().getValue() ) *
                            0.001f );
        pFlashPlayer->setVariableValueNonLinked( "/:TimeList_ref3", text );
        if ( cup != -1 ) {
            FormatRaceTime( text,
                            pRanking->getChallengeBestScore( spotHashcode ) );
            pFlashPlayer->setVariableValueNonLinked( "/:Player_record", text );
        } else {
            pFlashPlayer->setVariableValueNonLinked( "/:Player_record",
                                                     pNoRecordText );
        }
        break;
    default:
        break;
    }

    if ( reward <= 0 ) {
        pFlashPlayer->setVariableValueNonLinked( "/:Reward1", " " );
        pFlashPlayer->setVariableValueNonLinked( "/:Reward2", " " );
        pFlashPlayer->setVariableValueNonLinked( "/:Reward3", " " );
        return;
    }

    pFlashPlayer->setVariableValueNonLinked(
        "/:Reward1", FormatMoneyString( text, reward ) );
    if ( bWinnerOnly ) {
        pFlashPlayer->setVariableValueNonLinked( "/:Reward2",
                                                 FormatMoneyString( text, 0 ) );
        pFlashPlayer->setVariableValueNonLinked( "/:Reward3",
                                                 FormatMoneyString( text, 0 ) );
        return;
    }
    pFlashPlayer->setVariableValueNonLinked(
        "/:Reward2", FormatMoneyString( text, int32_t( float( reward ) *
                                                       kSilverRewardRatio ) ) );
    pFlashPlayer->setVariableValueNonLinked(
        "/:Reward3", FormatMoneyString( text, int32_t( float( reward ) *
                                                       kBronzeRewardRatio ) ) );
}

void GMLobby::updateLevelAndCarLocks() {
    // FUN_0075d3a0
    bool bLevelTooLow = false;
    bool bCurrentCarOK = false;
    bool bOtherCarOK = false;
    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    eventParameters.checkRequirements( &bLevelTooLow, &bCurrentCarOK,
                                       &bOtherCarOK );
    const int32_t carState = bCurrentCarOK ? 1 : ( bOtherCarOK ? 2 : 0 );

    const bool bSolo = eventParameters.getSpotType() == EST_Solo;
    if ( bSolo ) {
        const int32_t level = int32_t( eventParameters.getLevel().getValue() );
        pFlashPlayer->setVariableValue( "/:Level", ( level != 0 ) ? level : 7 );
    } else {
        pFlashPlayer->setVariableValueNonLinked( "/:Level_range", "" );
        pFlashPlayer->setVariableValue( "/:Level_min", 7 );
        pFlashPlayer->setVariableValue( "/:Level_max", 7 );
    }

    pFlashPlayer->setVariableValue( "/:IsLevelOK", bLevelTooLow ? 0 : 1 );
    pFlashPlayer->setVariableValue( "/:IsCarOK", carState );
    pFlashPlayer->setVariableValue(
        "/:IsChaLocked",
        ( ( !bCurrentCarOK || bLevelTooLow ) && bSolo ) ? 1 : 0 );
}

void GMLobby::updateLurePicture() {
    // FUN_0075ff30 (inlined)
    if ( pPendingLureSpot == nullptr ) {
        return;
    }

    if ( lurePictureBank.isReady() ) {
        // NOTE: The Flash draw list of this frame is already recorded and may
        // still use the material, so the bank is released on the next tick.
        if ( !bLureReleasePending ) {
            gFlashCallbacksRegister.removeAllSynonyms(
                &GMLobby::LurePictureDrawCallback );
            pLurePicture = nullptr;
            bLureReleasePending = true;
            return;
        }
        bLureReleasePending = false;
        lurePictureBank.release();
        return;
    }

    if ( lurePictureBank.isLoading() ) {
        return;
    }

    char spotName[9] = {};
    memcpy( spotName, &pPendingLureSpot->Hashcode, 8 );
    if ( !lurePictureBank.load( spotName, MapScreenshotBank::C_IGE,
                                &GMLobby::OnLurePictureLoaded, this ) ) {
        fallbackLureBank.loadImmediate();
        pLurePicture = fallbackLureBank.getMaterial( "undf" );
        if ( pLurePicture != nullptr ) {
            gFlashCallbacksRegister.add(
                "picture", &GMLobby::LurePictureDrawCallback, this );
        }
    }
    pPendingLureSpot = nullptr;
    pFlashPlayer->setVariableValue( "/:InfosLoaded", 1 );
}

void GMLobby::onLurePictureLoaded() {
    // FUN_0075feb0
    pLurePicture = lurePictureBank.getMaterial();
    if ( pLurePicture == nullptr ) {
        fallbackLureBank.loadImmediate();
        pLurePicture = fallbackLureBank.getMaterial( "undf" );
    }

    if ( pLurePicture != nullptr ) {
        gFlashCallbacksRegister.add( "picture",
                                     &GMLobby::LurePictureDrawCallback, this );
    }
}

void GMLobby::releaseLurePictures() {
    // FUN_0075d860
    gFlashCallbacksRegister.removeAllSynonyms(
        &GMLobby::LurePictureDrawCallback );
    pLurePicture = nullptr;
    fallbackLureBank.release();
    lurePictureBank.release();
    if ( lurePictureBank.getBuffer() != nullptr ) {
        TestDrive::FreeAligned( lurePictureBank.getBuffer() );
        lurePictureBank.setBuffer( nullptr );
    }
}

bool GMLobby::OnLurePictureLoaded( MapScreenshotBank * /*pBank*/,
                                   void *pUserData ) {
    // LAB_0075ff20
    if ( pUserData != nullptr ) {
        static_cast<GMLobby *>( pUserData )->onLurePictureLoaded();
    }
    return true;
}

void GMLobby::LurePictureDrawCallback( FlashRECT * /*pViewport*/,
                                       float /*depth*/,
                                       DrawList *pDrawList,
                                       void *pUserData,
                                       FlashResource *pResource,
                                       const char * /*pClipName*/ ) {
    // FUN_0075d2e0
    GMLobby *pLobby = static_cast<GMLobby *>( pUserData );
    if ( pLobby == nullptr || pLobby->pFlashPlayer == nullptr ) {
        return;
    }

    FlashClip pictureClip;
    if ( !pLobby->pFlashPlayer->getClipPlayer( "spotname/picture",
                                               &pictureClip ) ) {
        return;
    }

    FlashRECT viewport;
    pictureClip.getPropertyViewport( eFlashProperty::FP_Viewport, viewport );
    if ( pLobby->pLurePicture == nullptr ) {
        return;
    }

    pDrawList->setActiveMaterial( pLobby->pLurePicture );
    pDrawList->setDiffuse( 0, 0xffffffffu );
    DrawGaugeQuad( 0.0f, 0.0f, 1.0f, 1.0f, viewport.X, viewport.Y,
                   viewport.X + viewport.Width, viewport.Y + viewport.Height,
                   pResource );
}

// OTDU_ADDITION: Custom Race (see game/mission/custom_race.h)

// Where the prompt sits, above the movie's help bar (fraction of the screen
// height, from the bottom)
static constexpr float kCustomRacePromptBottom = 0.12f;
// Root label the solo screen's change vehicle button (X) goes to
static constexpr const char *kSoloVehicleListLabel = "solo_vehicle";

void GMLobby::tickCustomRace() {
    // The help bar entry clicked (while shown, last tick)
    const bool bPromptClicked = mngCustomRace.consumePromptClick();
    bCustomRacePromptVisible = false;

    if ( bCustomRaceVehiclePending ) {
        // Picking a vehicle closes the list too ('case' comes first); backing
        // out of it only closes it
        if ( mngLobby.isVehicleListOpen() ) {
            bCustomRaceVehicleListSeen = true;
        } else if ( bCustomRaceVehicleListSeen ) {
            const bool bStart = bCustomRaceVehicleAccepted &&
                                pSpot != nullptr && !bExitRequested;
            bCustomRaceVehiclePending = false;
            bCustomRaceVehicleListSeen = false;
            bCustomRaceVehicleAccepted = false;
            if ( bStart ) {
                LaunchSpotLevel( pSpot, false );
            }
        }
        return;
    }

    if ( pFlashPlayer == nullptr || pSpot == nullptr || bExitRequested ||
         gpScenaric->isFromDriveIn() ||
         gpScenaric->getClubChallengeKind() != 0 ) {
        return;
    }

    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    if ( !CustomRace::IsAvailable( pSpot->Hashcode, eventParameters ) ) {
        return;
    }

    if ( mngCustomRace.isMenuOpen() || mngLobby.isVehicleListOpen() ||
         gpScenaric->isLobbyMapOpened() || isMessageBoxVisible() ||
         ( gpPCOptions != nullptr && gpPCOptions->isMainMenuOpened() ) ) {
        return;
    }
    bCustomRacePromptVisible = true;

    const bool bSelectPressed =
        gpConfig != nullptr && gpConfig->pPlayerConfig != nullptr &&
        IsActionPressed( gpConfig->pPlayerConfig->pMap );
    if ( !bSelectPressed && !bPromptClicked ) {
        return;
    }

    const uint64_t spotHashcode = pSpot->Hashcode;
    const CustomRace::Settings settings =
        CustomRace::IsActive( spotHashcode )
            ? CustomRace::GetSettings()
            : CustomRace::CreateSettings( spotHashcode, eventParameters );
    mngCustomRace.openMenu(
        settings, pLurePicture,
        [this]( bool bValidated, const CustomRace::Settings &newSettings ) {
            onCustomRaceMenuClosed( bValidated, newSettings );
        } );
}

void GMLobby::drawCustomRacePrompt() {
    // Fallback until the asset extractor generated the help bar entry
    if ( !bCustomRacePromptVisible || bCustomRacePromptInMovie ||
         gpRender == nullptr ) {
        return;
    }

    const bool bActive =
        pSpot != nullptr && CustomRace::IsActive( pSpot->Hashcode );
    const char *pText = GetPortString( bActive ? PS_CustomRacePromptActive
                                               : PS_CustomRacePrompt );
    const float width = gTextRenderer.measureTextWidth( pText );
    const float x = ( float( gpRender->getWidth() ) - width ) * 0.5f;
    const float y =
        float( gpRender->getHeight() ) * ( 1.0f - kCustomRacePromptBottom ) -
        float( gTextRenderer.getLineHeight() );

    gTextRenderer.setColor(
        RetrieveDebugTextColor( bActive ? DDC_Yellow : DDC_White ) );
    DrawDebugText( uint32_t( std::max( x, 0.0f ) ),
                   uint32_t( std::max( y, 0.0f ) ), pText );
}

void GMLobby::applyCustomRace( const bool bEnabled,
                               const CustomRace::Settings &settings ) {
    if ( pSpot == nullptr ) {
        return;
    }

    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();

    // Back to the original event first: its IGE file is still loaded
    if ( CustomRace::IsActive( pSpot->Hashcode ) &&
         gpScenaric->getIGEBuffer() != nullptr ) {
        ParseIGEFile( &eventParameters, gpScenaric->getIGEBuffer(),
                      &gIGEFileRequest, &mngActor, 0u, true );
    }

    if ( bEnabled ) {
        CustomRace::Activate( settings );
        CustomRace::Apply( eventParameters );
    } else {
        CustomRace::Deactivate();
    }

    gameType = eventParameters.getGameType();
    refreshCustomRaceInfos();
}

void GMLobby::onCustomRaceMenuClosed( const bool bValidated,
                                      const CustomRace::Settings &settings ) {
    // Backing out goes back to the original event
    applyCustomRace( bValidated, settings );
    if ( !bValidated || pSpot == nullptr ) {
        return;
    }

    // The race starts once a vehicle of the class is picked from the list
    bCustomRaceVehiclePending = true;
    bCustomRaceVehicleListSeen = false;
    bCustomRaceVehicleAccepted = false;
    pFlashPlayer->showFrame( kSoloVehicleListLabel, "/", true );
}

void GMLobby::onVehicleChanged() {
    if ( bCustomRaceVehiclePending ) {
        bCustomRaceVehicleAccepted = true;
    }
}

void GMLobby::refreshCustomRaceInfos() {
    // The parts of refreshChallengeInfos the custom race changes (the track
    // preview and its camera are left alone)
    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    const int32_t gameTypeIndex = eventParameters.getGameType();

    const std::string gameModeText =
        CustomRace::GetGameTypeName( gameTypeIndex );
    pFlashPlayer->setVariableValueNonLinked( "/:GameMode",
                                             gameModeText.c_str() );
    pFlashPlayer->setVariableValueNonLinked(
        "/:WhatSpot", ( gameTypeIndex >= 0 && gameTypeIndex < 4 )
                          ? GetSpotDisplayName( gameTypeIndex )
                          : "" );

    char rewardText[0x20] = " ";
    const int32_t reward =
        int32_t( eventParameters.getRewardMoney().getValue() );
    if ( reward > 0 ) {
        FormatMoneyString( rewardText, reward );
    }
    pFlashPlayer->setVariableValueNonLinked( "/:GoldReward", rewardText );

    char restrictionText[0x80];
    eventParameters.buildVehicleRestrictionText(
        restrictionText, sizeof( restrictionText ) - 1, false );
    eventParameters.setGroupRestrictionVars( pFlashPlayer );
    pFlashPlayer->setVariableValueNonLinked( "/:vehicle_restriction",
                                             restrictionText );

    updateLevelAndCarLocks();
}
