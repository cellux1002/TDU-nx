#include "shared.h"
#include "gm_club.h"

#include "gs_timer.h"
#include "tdu_instance.h"

#include "ai/ai_pool.h"
#include "game/lobby/lobby_list_games.h"
#include "game/map/mng_map_viewer.h"
#include "ai/gs_ai.h"
#include "database/gs_database.h"
#include "database/db_car_physics_data.h"
#include "game/scenaric/parameters/game_parameter.h"
#include "filesystem/gs_file.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/modal_message_box.h"
#include "flash/movie_player.h"
#include "game/scenaric/entity/entity_shop_data.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/spots.h"
#include "game/vehicle/car_state.h"
#include "core/ed_store.h"
#include "online/ed_net_gamespy_manager.h"
#include "online/net/ed_net_config.h"
#include "online/net/ed_net_rpc.h"
#include "online/p2p_car.h"
#include "core/time.h"
#include "core/locale.h"
#include "game/avatar/avatar_configuration.h"
#include "game/cinematic/cin_res_collection.h"
#include "game/scenaric/entity/entity_avatar.h"
#include "game/scenaric/entity/entity_cinematic.h"
#include "player_data/saved_avatar.h"
#include "render/animation/animation.h"
#include "player_data/saved_garage.h"
#include "online/gs_online.h"
#include "online/online_services.h"
#include "online/p2p_game_service.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "database/db_house.h"
#include "ai/ai_road_query.h"
#include "core/format.h"
#include "flash/mng_flash_localize.h"
#include "game/estates/mng_houses.h"
#include "player_data/achievement_checks.h"
#include "player_data/achievements_data.h"
#include "player_data/saved_extra_challenges.h"
#include "player_data/saved_road_discovery.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_mailbox.h"
#include "player_data/saved_news.h"
#include "world/details/gs_details.h"
#include "world/gs_world.h"
#include "world/gs_world_streaming.h"
#include "world/streaming_manager.h"

static constexpr uint64_t kWaitPopupHashcode = 0x3b863c2;
static constexpr float kWaitPopupDuration = 4.0f;
static constexpr uint64_t kServerErrorHashcode = 0x5d5114;
static constexpr uint64_t kDefaultNameHashcode = 0x384d0a2;
static constexpr uint32_t kWaitPopupMinDisplayMs = 1000u;
static constexpr uint32_t kWaitPopupTimeoutMs = 20000u;
static constexpr uint32_t kMaxLocalMemberRetries = 3u;
static constexpr uint32_t kMoviePlayerFlagWaiting = 0x2u;
static constexpr int32_t kDefaultCreationCost = 200;
static constexpr int32_t kNumSessionPanelLines = 16;
static constexpr int32_t kMaxSessionRetries = 10;
static constexpr int32_t kNetworkAvatarType = 2;
static constexpr uint32_t kEntityFlagNetworkAvatar = 8u;

static uint32_t GetTickCountMs() {
    // FUN_00606ed0
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}
static constexpr uint32_t kSessionRetryDelayMs = 5000u;
static constexpr uint32_t kGameMasterDelayMs = 3000u;
static constexpr uint64_t kClubNewsTitleHashcode = 0x584804ull; // _CLUB_TITLE
static constexpr uint64_t kDeleteClubTextHashcode =
    0x360c0d4ull; // _DELETE_CLUB_TEXT
static constexpr uint64_t kFriendOfflineHashcode = 0x55d704ull;
static constexpr uint64_t kAvprMessageHashcode = 0x531bccull;
static constexpr uint64_t kInviteClubTitleHashcode = 0x519144ull;
static constexpr uint64_t kInviteClubTextHashcode = 0x5317e4ull;
static constexpr uint64_t kInviteFailedHashcode = 0x5abcecull;
static constexpr uint64_t kMemberAddFailed1Hashcode = 0x5b0724ull;
static constexpr uint64_t kMemberAddFailed2Hashcode = 0x5e1464ull;
static constexpr uint64_t kNewIncomingMemberTitleHashcode = 0x57abc4ull;
static constexpr uint64_t kNewIncomingMemberTextHashcode = 0x3423c54ull;
static constexpr uint64_t kExcludedByPresidentHashcode = 0x5a6ae4ull;
static constexpr uint64_t kExcludedByViceHashcode = 0x595d5cull;
static constexpr uint64_t kHandOverTextHashcode = 0x3700314ull;
static constexpr uint64_t kExcludedPopupHashcode = 0x605e54ull;
static constexpr uint64_t kClubDeletedPopupHashcode = 0x5ed7b4ull;
static constexpr uint64_t kWantToJoinTitleHashcode = 0x549e84ull;
static constexpr uint64_t kWantToJoinTextHashcode = 0x562524ull;
static constexpr uint64_t kJoinFailed1Hashcode = 0x5c8dc4ull;
static constexpr uint64_t kJoinFailed2Hashcode = 0x5f9b04ull;
static constexpr uint64_t kJoinFailed3Hashcode = 0x598084ull;
static constexpr uint64_t kJoinedClubMessageHashcode = 0x51b854ull;
static constexpr uint64_t kLeavingMemberTextHashcode =
    0x3517e94ull; // _LEAVING_MEMBER_TEXT

static void SetDetailEnabled( const uint32_t detailHash, const bool bEnabled ) {
    if ( gpDetails == nullptr ) {
        return;
    }
    TDUDetail *pDetail = gpDetails->getDetailByHash( detailHash );
    if ( pDetail != nullptr ) {
        pDetail->setEnabled( bEnabled );
    }
}

static void SetFrontEndMoviesWaiting( const bool bWaiting ) {
    const int32_t numMovies = gpFlash->getNumMovies( 1 );
    for ( int32_t i = 0; i < numMovies; i++ ) {
        MoviePlayer *pMoviePlayer = gpFlash->getMoviePlayer( 1, i );
        if ( pMoviePlayer == nullptr ) {
            continue;
        }
        if ( bWaiting ) {
            pMoviePlayer->Flags |= kMoviePlayerFlagWaiting;
        } else {
            pMoviePlayer->Flags &= ~kMoviePlayerFlagWaiting;
        }
    }
}

static uint64_t GetCurrentSpotHashcode() {
    // FUN_00404170
    const SpotMap *pSpot = gpScenaric->getSpotList().getWorldSpotChecked(
        gpScenaric->getCurrentSpotIndex() );
    return ( pSpot != nullptr ) ? pSpot->Hashcode : 0ull;
}

static uint32_t GetLocalDriverID() {
    const Driver *pDriver = gpScenaric->getLocalPlayer().getDriver();
    return ( pDriver != nullptr ) ? pDriver->ID : 0u;
}

static void PlaceLocalCarOnRoad( const Eigen::Vector4f &position ) {
    // FUN_0078d720 + FUN_00827e50
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    PhysicsVehicle *pVehicle =
        ( pLocalCar != nullptr ) ? pLocalCar->getPhysicsVehicle() : nullptr;
    if ( pVehicle == nullptr ) {
        return;
    }
    AiRoadLocation location;
    ProjectOnRoad( position, nullptr, nullptr, false, &location );
    PhysicsLock lock;
    pVehicle->requestPostponedMatrix( location.Frame, false );
}

static bool IsJoiningClubGameState( const int32_t state ) {
    return state == 0x1c || state == 0x1d || state == 0x1e || state == 0x1f ||
           state == 0x20 || state == 0x21 || state == 0x25 || state == 0x26 ||
           state == 0x27;
}

GMClub::GMClub()
    : GameModeWorldBase(),
      PopupCallback(),
      mngReflection(),
      mngClub(),
      pFlashPlayer( nullptr ),
      mngSpots(),
      mngMapViewer(),
      mngLogoDisplay(),
      mngCamGPS(),
      mngTracRoadMap(),
      mngSpotPicture(),
      mngChat(),
      sceneClub(),
      state( CS_Idle ),
      localUserID( 0u ),
      localTeam(),
      localMember(),
      pendingVicePresidentID( 0u ),
      localMemberRetries( 0u ),
      friendUserIDs(),
      friendPageSlot( 0 ),
      friendPageIndex( 0 ),
      friendPageCount( 0 ),
      pendingFriendIndex( -1 ),
      bFriendListRequested( true ),
      selectedMemberIndex( 0 ),
      numGames( 0 ),
      games(),
      bClubRefreshPending( false ),
      bRestartClubSession( false ),
      bWaitPopupShown( false ),
      waitPopupShowTime( 0u ),
      bHideWaitPopupPending( false ),
      bErrorPopupPending( false ),
      bErrorPopupShown( false ),
      bNoListRefresh( false ),
      listRefreshCountdown( 0 ),
      pendingNews(),
      errorPopupHashcode( kServerErrorHashcode ),
      bInfoPopupPending( false ),
      infoPopupHashcode( kJoinFailed3Hashcode ),
      activeList( AL_None ),
      mapCursor(),
      pDefaultDescription( "" ),
      pDefaultName( nullptr ),
      pMemberRequest( std::make_shared<TeamRequestStatus>() ),
      pExistRequest( std::make_shared<TeamRequestStatus>() ),
      pAddRequest( std::make_shared<TeamRequestStatus>() ),
      pTeamRequest( std::make_shared<TeamRequestStatus>() ),
      pUpdateRequest( std::make_shared<TeamRequestStatus>() ),
      pMemberDeleteRequest( std::make_shared<TeamRequestStatus>() ),
      pDeleteRequest( std::make_shared<TeamRequestStatus>() ),
      pMemberAddRequest( std::make_shared<TeamRequestStatus>() ),
      pMemberUpdateRequest( std::make_shared<TeamRequestStatus>() ),
      pNewsPost( std::make_shared<NewsPostStatus>() ),
      bSearchingSession( false ),
      pSpotTarget( nullptr ),
      bShowSpotCircle( false ),
      bInvitedGame( false ),
      pSelectedGame( nullptr ),
      pendingGameID( 0u ),
      bQuickJoin( false ),
      numJoinAcks( 0 ),
      byIDRetryTime( 0u ),
      byIDRetries( 0 ),
      bInterGroup( false ),
      garageClassMask( 0u ),
      groupClassMask( 0u ),
      memberStates(),
      clubSession(),
      sessionDeadline( 0u ),
      clubExtraInfos(),
      gameMasterTime( 0u ),
      retryTime( 0u ),
      retryCount( 0 ),
      friendTeamPages(),
      pMemberList( std::make_shared<TeamRequestStatus>() ),
      pFriendClubMembers( std::make_shared<TeamRequestStatus>() ) {
    // FUN_007ab040
    for ( std::shared_ptr<TeamRequestStatus> &pPage : friendTeamPages ) {
        pPage = std::make_shared<TeamRequestStatus>();
    }
    registerManager( &mngReflection );
    registerManager( &mngClub );
    mngClub.setOwner( this );
    mngClub.setMngFlash( &mngFlash );
    registerManager( &mngSpots );
    registerManager( &mngMapViewer );
    registerManager( &mngLogoDisplay );
    registerManager( &mngCamGPS );
    registerManager( &mngTracRoadMap );
    registerManager( &mngSpotPicture );
    registerManager( &mngChat );
    mngTracRoadMap.setOwner( &mngSpots );
    for ( int32_t i = 0; i < kMaxGames; i++ ) {
        games[i].ResultIndex = i;
    }
}

GMClub::~GMClub() {
    // FUN_007abb20
}

void GMClub::initialize() {
    // FUN_007b31e0
    GameModeWorldBase::initialize();
    sceneClub.loadBank();

    if ( gpMngOcean != nullptr ) {
        gbOceanEnabled = true;
    }

    pDefaultDescription = "";
    pDefaultName = gpDatabase->getStringByHashcode( 0, kDefaultNameHashcode );
}

void GMClub::reset() {
    // FUN_007b2630
    GameModeScene::reset();

    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
    gpCP2PGameService->setSessionListener( this );

    SetDetailEnabled( kDetailHashBirds, false );
    SetDetailEnabled( kDetailHashPapers, false );
    gpAI->setTrafficCategories( false, 0u );
    if ( gpMngWorld != nullptr ) {
        gpMngWorld->setDisableStreamingOnCar( true );
    }

    StreamingManager *pStreaming = gpWorld->getStreamingManager();
    pStreaming->sectorManager.bNeedStreamUpdate = true;
    pStreaming->sectorManager.bDrawSector = false;
    pStreaming->areaGrid.bNeedStreamUpdate = true;
    pStreaming->areaGrid.bDrawArea = false;
    pStreaming->setActiveRenderLayers( 1 );

    if ( gpScenaric->getClubChallengeKind() != 0 ) {
        const Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
        const uint64_t clubSpotHashcode =
            uint64_t( pDriver->TeamSpotID ) |
            ( uint64_t( pDriver->field4_0x24 ) << 32 );
        const SpotMap *pClubSpot =
            gpScenaric->getSpotList().getSpotMap( clubSpotHashcode );
        if ( pClubSpot != nullptr ) {
            PlaceLocalCarOnRoad( Eigen::Vector4f( pClubSpot->X, pClubSpot->Y,
                                                  pClubSpot->Z, 1.0f ) );
        }
        const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
        if ( gpCP2PGameService->isClubSessionActive() &&
             gpCP2PGameService->isInSession() && localIndex >= 0 ) {
            memberStates[localIndex] = MemberState();
            sendMemberState( -1 );
        }
        gpScenaric->setClubChallengeKind( 0 );
    }

    EntityShopData *pShopData = sceneClub.getShopData();
    sceneClub.startCameraPath(
        ( pShopData != nullptr ) ? pShopData->getCameraPath() : nullptr, false,
        false );

    pFlashPlayer = gpFlash->getFlashPlayer( "CLUB" );
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    gpOnline->getClubChallengeContext().clear();
    pFlashPlayer->setVariableValueNonLinked( "/:PlayerName",
                                             gpOnline->getUsername() );
    localTeam.Text2.clear();
    localTeam.Text3.clear();
    localTeam.Reputation = 0u;
    localTeam.Level = 0u;
    localTeam.Field5C = 0u;
    localTeam.Field60 = gpPlayerData->getLoadedSave()->getDriver()->getLocale();
    localTeam.SpotHashcode = GetCurrentSpotHashcode();

    localUserID = GetLocalDriverID();
    if ( gpOnline->getServices().Team.IP != 0u ) {
        if ( gpOnline->getServices().sendTeamMemberDetails(
                 pMemberRequest, localUserID, localUserID ) ) {
            showWaitPopup();
            state = CS_WaitLocalMember;
        } else {
            state = CS_Idle;
            errorPopupHashcode = kServerErrorHashcode;
            bErrorPopupPending = true;
        }
    }

    for ( MemberState &member : memberStates ) {
        member = MemberState();
    }
    computeGarageClassMask();
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar != nullptr ) {
        PlaceLocalPlayerDriver( pLocalCar, false );
    }
}

void GMClub::tick( float deltaTime, float totalTime ) {
    // FUN_007b2f00
    GameModeScene::tick( deltaTime, totalTime );
    sceneClub.SceneInterior::tick();
    mngClub.getRankingsFilter().flagWidget.updateVisibleLines();

    if ( sceneClub.getState() == SceneInterior::SIS_Ready ) {
        onSceneReady();
    }

    tickPopups();
    tickWaitPopup();
    tickStateMachine();
    updateSessionPlayersPanel();
    if ( listRefreshCountdown > 0 ) {
        if ( listRefreshCountdown == 1 ) {
            listRefreshCountdown = 0;
            mngClub.getFriendsList().refreshLines();
        } else {
            listRefreshCountdown--;
        }
    }
    if ( bShowSpotCircle ) {
        mngClub.updateSpotCircle();
    }
    tickClubSessionTimers();
}

void GMClub::updateSessionPlayersPanel() {
    // FUN_007a8fb0
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    char linePath[64];
    char namePath[96];
    char statusPath[96];
    int32_t numLines = 0;
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer == nullptr || !pPlayer->isActive() ) {
            continue;
        }

        numLines++;
        snprintf( linePath, sizeof( linePath ), "members/list/line%d",
                  numLines );
        snprintf( namePath, sizeof( namePath ), "%s:name", linePath );
        snprintf( statusPath, sizeof( statusPath ), "%s:status", linePath );
        pFlashPlayer->setVariableValue( namePath, pPlayer->getName() );
        pFlashPlayer->setVariableValueNonLinked( statusPath, " " );
    }

    for ( int32_t line = numLines + 1; line <= kNumSessionPanelLines; line++ ) {
        snprintf( linePath, sizeof( linePath ), "members/list/line%d", line );
        snprintf( namePath, sizeof( namePath ), "%s:name", linePath );
        snprintf( statusPath, sizeof( statusPath ), "%s:status", linePath );
        pFlashPlayer->setVariableValueNonLinked( namePath, " " );
        pFlashPlayer->setVariableValueNonLinked( statusPath, " " );
    }
}

void GMClub::tickPopups() {
    // FUN_007b2f00 (inlined)
    const bool bPromptFree =
        gpActiveGameMode == nullptr || !gpActiveGameMode->isMessageBoxVisible();
    if ( bErrorPopupPending && !bErrorPopupShown && bPromptFree &&
         gpFlashMessageBox->isReadyForPrompt() ) {
        bErrorPopupPending = false;
        bErrorPopupShown = true;
        TestDrive::DisplayModalPrompt( false, errorPopupHashcode, 0xb, nullptr,
                                       this, nullptr, PID_ExitToFreeride,
                                       nullptr, true, false, MPT_Warning,
                                       gpFlashMessageBox );
        return;
    }

    if ( bInfoPopupPending && gpActiveGameMode != nullptr && !bWaitPopupShown &&
         !gpActiveGameMode->isMessageBoxVisible() &&
         gpFlashMessageBox->isReadyForPrompt() ) {
        bInfoPopupPending = false;
        TestDrive::DisplayModalPrompt(
            false, infoPopupHashcode, 0xb, nullptr, nullptr, nullptr, PID_Info,
            nullptr, true, false, MPT_Warning, gpFlashMessageBox );
    }
}

void GMClub::draw( float /*deltaTime*/, float /*totalTime*/ ) {
    // FUN_007abd60
    if ( bMessageBoxVisible ) {
        return;
    }
    if ( mngMapViewer.getState() == MngMapViewer::MS_Active ) {
        mapCursor.update( pFlashPlayer, gpTimer->GameDeltaTime );
    }
}

void GMClub::pause() {
    // FUN_007aae60
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar != nullptr ) {
        ReleaseLocalPlayerDriver( pLocalCar );
    }
    GameModeScene::pause();
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer != nullptr && pPlayer->isActive() ) {
            releaseCineAvatarNetwork( i );
        }
    }
    const P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    const int32_t clubKind = gpScenaric->getClubChallengeKind();
    if ( gpCP2PGameService->isClubSessionActive() && pLocal != nullptr &&
         pLocal->isLocal() && gpCP2PGameService->getSessionPlayerCount() == 1 &&
         clubKind == 0 ) {
        gpCP2PGameService->FreeRideMgr.deleteGMSession(
            gpCP2PGameService->getGameID() );
    }
    if ( clubKind == 0 || clubKind >= 3 ) {
        endClubSession();
    } else if ( clubKind == 1 &&
                gpOnline->getClubChallengeContext().bClubHost ) {
        endClubSession();
    }
    gpCP2PGameService->setSessionListener( nullptr );

    if ( gpMngWorld != nullptr ) {
        gpMngWorld->setDisableStreamingOnCar( false );
    }

    StreamingManager *pStreaming = gpWorld->getStreamingManager();
    pStreaming->sectorManager.bNeedStreamUpdate = true;
    pStreaming->sectorManager.bDrawSector = false;
    pStreaming->sectorManager.bStreamSector = true;
    gpWorldStreaming->updateStreaming();

    hideWaitPopup( true );

    AiPool *pAIPool = gpAI->getAIPool();
    pAIPool->setTrafficPaused( false );
    pAIPool->setField0x7C( true );
    pAIPool->setField0x85( true );
    gpOnline->setClubMemberListListener( nullptr );
    gpAI->setPauseTraffic( false );
}

void GMClub::destroy() {
    // FUN_007abe20
    GameModeWorldBase::destroy();
    sceneClub.terminate();
    AvatarManager &avatars = gpScenaric->getAvatarManager();
    avatars.keepDriverAvatarOnly();
    const int32_t clubKind = gpScenaric->getClubChallengeKind();
    const bool bClubGameJoined =
        clubKind == 2 ||
        ( clubKind == 1 && !gpOnline->getClubChallengeContext().bClubHost );
    if ( !bClubGameJoined ) {
        avatars.releaseOtherAvatars();
    }
}

bool GMClub::onMessage( FlashMessage *pMessage, FlashPlayer * /*pPlayer*/ ) {
    // FUN_007b0260
    if ( pMessage[0] == FlashMessage( "sndp" ) ) {
        if ( strcmp( pMessage[1].pAsChar, "mail" ) == 0 ) {
            const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
            if ( localIndex >= 0 ) {
                memberStates[localIndex].bLock = false;
                sendMemberState( -1 );
                return true;
            }
        } else if ( strcmp( pMessage[1].pAsChar, "back" ) == 0 ) {
            onBackSound();
        }
    }

    switch ( *pMessage ) {
    case FlashMessage( "wdeq" ):
        onNameEntered();
        return true;
    case FlashMessage( "wdck" ):
        onDescriptionEntered();
        return true;
    case FlashMessage( "cbva" ):
        onCreateValidated();
        return true;
    case FlashMessage( "cbch" ):
        onEditValidated();
        return true;
    case FlashMessage( "cbqu" ):
        onQuitRequested();
        return true;
    case FlashMessage( "cbde" ):
        onDeleteRequested();
        return true;
    case FlashMessage( "cbex" ):
        onExcludeRequested();
        return true;
    case FlashMessage( "cbho" ):
        onHandOverRequested();
        return true;
    case FlashMessage( "cbvp" ):
        onVicePresidentRequested();
        return true;
    case FlashMessage( "ivmb" ):
        onInviteFriendRequested();
        return true;
    case FlashMessage( "jocb" ):
        onJoinFriendClubRequested();
        return true;
    case FlashMessage( "nemb" ):
        onAcceptJoinRequest();
        return true;
    case FlashMessage( "club" ):
        onAcceptInvite();
        return true;
    case FlashMessage( "clin" ):
        return true;
    case FlashMessage( "avpr" ):
        pFlashPlayer->setVariableValue(
            "/:msg",
            gpDatabase->getStringByHashcode( 0xb, kAvprMessageHashcode ) );
        return true;
    case FlashMessage( "askh" ):
        onAskMatch();
        return true;
    case FlashMessage( "cbda" ):
        onFriendClubRequested();
        return true;
    case FlashMessage( "chda" ):
        onShowGameDetails();
        return true;
    case FlashMessage( "evli" ):
        onGameLineValidated();
        return true;
    case FlashMessage( "quin" ):
        if ( activeList == AL_MemberGames ) {
            mngClub.getMemberGamesList().setInputEnabled( false );
        } else if ( activeList == AL_InterClubGames ) {
            mngClub.getInterGamesList().setInputEnabled( false );
        }
        return true;
    case FlashMessage( "quou" ):
        if ( activeList == AL_MemberGames ) {
            mngClub.getMemberGamesList().setInputEnabled( true );
        } else if ( activeList == AL_InterClubGames ) {
            mngClub.getInterGamesList().setInputEnabled( true );
        }
        return true;
    case FlashMessage( "refr" ):
        if ( activeList == AL_MemberGames ) {
            refreshGameList();
        } else if ( activeList == AL_InterClubGames ) {
            mngClub.getInterGamesList().setInputEnabled( true );
            searchInterGame();
        }
        return true;
    case FlashMessage( "cpin" ):
        bQuickJoin = false;
        joinInterGroup();
        return true;
    case FlashMessage( "cpof" ):
        bQuickJoin = false;
        leaveInterGroup( false );
        return true;
    case FlashMessage( "cbhs" ):
        if ( pSelectedGame == nullptr ) {
            break;
        }
        onJoinIntraGameRequested();
        return true;
    case FlashMessage( "cbjs" ):
        onJoinIntraGameRequested();
        return true;
    case FlashMessage( "cbjm" ):
        onJoinInterGameRequested();
        return true;
    case FlashMessage( "cpqu" ):
        bQuickJoin = true;
        searchInterGame();
        return true;
    case FlashMessage( "sapr" ):
        mngClub.saveSearchPrefs();
        return true;
    case FlashMessage( "cpop" ):
        bQuickJoin = false;
        activeList = AL_InterClubGames;
        return true;
    case FlashMessage( "lead" ): // leaders
        if ( mngClub.getActiveTable() != nullptr ) {
            mngClub.getActiveTable()->refresh();
        }
        return true;
    case FlashMessage( "your" ): // your stats
        if ( mngClub.getActiveTable() != nullptr ) {
            mngClub.getActiveTable()->requestAroundPlayer();
        }
        return true;
    case FlashMessage( "rfio" ): // ranking filters changed
        mngClub.onFiltersChanged();
        return true;
    case FlashMessage( "rfii" ):
    case FlashMessage( "vgcd" ):
        return true;
    default:
        break;
    }

    if ( gpMngMapViewer == nullptr ||
         !gpMngMapViewer->onFlashMessage( pMessage ) ) {
        return false;
    }

    switch ( *pMessage ) {
    case FlashMessage( "cbhs" ):
        onHostClubGameRequested( false );
        return true;
    case FlashMessage( "cbhm" ):
        onHostClubGameRequested( true );
        return true;
    case FlashMessage( "zoin" ):
        mapCursor.zoomIn( pFlashPlayer );
        return true;
    case FlashMessage( "zoou" ):
        mapCursor.zoomOut( pFlashPlayer );
        return true;
    default:
        return true;
    }
}

void GMClub::onClose( ePopupAnswer /*answer*/,
                      void * /*pData*/,
                      int32_t userData ) {
    // FUN_007aa820
    if ( userData == PID_ExitToFreeride ) {
        gpScenaric->setClubChallengeKind( 0 );
        requestExit();
        gpTestDriveInstance->setNextGameMode( GM_FreeRide );
    } else if ( userData == PID_Popup5 ) {
        refreshFriendsListFromNews();
    }
}

void GMClub::onSceneReady() {
    // FUN_007abd90
    installCinematics( sceneClub.getSourceSpot(), &sceneClub.getBank() );
    mngMapViewer.setSpot( mngClub.getSpot(), pFlashPlayer );

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar != nullptr && pLocalCar->getPhysicsVehicle() != nullptr ) {
        PhysicsLock lock;
        pLocalCar->getPhysicsVehicle()->setPostponedPause( 1 );
    }
    if ( gpMngWorld != nullptr ) {
        gpMngWorld->setDisableStreamingOnCar( true );
    }
}

void GMClub::showWaitPopup() {
    // FUN_007a97e0
    waitPopupShowTime = CP2PGameService::GetTimeMs();
    bHideWaitPopupPending = false;
    if ( bWaitPopupShown ) {
        return;
    }

    bWaitPopupShown = true;
    gpFlashMessageBox->display( kWaitPopupHashcode, kWaitPopupDuration, 0,
                                nullptr, nullptr, false );
    SetFrontEndMoviesWaiting( true );
    mngFade.setRenderLogo( true );
}

void GMClub::hideWaitPopup( const bool bForce ) {
    // FUN_007a8ed0
    if ( !bWaitPopupShown ) {
        return;
    }
    if ( !bForce && CP2PGameService::GetTimeMs() - waitPopupShowTime <=
                        kWaitPopupMinDisplayMs ) {
        bHideWaitPopupPending = true;
        return;
    }

    bWaitPopupShown = false;
    SetFrontEndMoviesWaiting( false );
    FlashPlayer *pGeneralPlayer = gpFlash->getFlashPlayer( "GENERAL" );
    if ( pGeneralPlayer != nullptr ) {
        pGeneralPlayer->showFrame( "w_out", "/waiting", false );
    }
    if ( state == CS_WaitFriendTeams ) {
        mngClub.getFriendsList().refreshLines();
        if ( !bNoListRefresh ) {
            listRefreshCountdown = 3;
        }
        state = CS_Idle;
    }
    mngFade.setRenderLogo( false );
}

void GMClub::tickWaitPopup() {
    // FUN_007b2cd0
    if ( bHideWaitPopupPending ) {
        bHideWaitPopupPending = false;
        hideWaitPopup( false );
    }

    if ( !bWaitPopupShown ||
         CP2PGameService::GetTimeMs() - waitPopupShowTime <=
             kWaitPopupTimeoutMs ||
         state == 0x1c || state == 0x1d ) {
        return;
    }

    OTDU_LOG_WARN( "WARN *** GMClub::Refresh(_club_state = %u) TOO LONG!!!\n",
                   state );
    hideWaitPopup( false );
    state = CS_Idle;
    cancelLobbySession();
}

void GMClub::tickStateMachine() {
    // FUN_007ad2f0
    if ( gpOnline->getServices().Team.IP == 0u ) {
        errorPopupHashcode = kServerErrorHashcode;
        bErrorPopupPending = true;
        return;
    }

    switch ( state ) {
    case CS_Idle:
        if ( bClubRefreshPending ) {
            bClubRefreshPending = false;
            actuallyStartClubSession();
        } else if ( bRestartClubSession ) {
            bRestartClubSession = false;
            actuallyRestartClubSession();
        }
        break;
    case CS_WaitLocalTeam:
        onLocalTeamReply();
        break;
    case CS_WaitJoinedTeam:
        onJoinedTeamReply();
        break;
    case CS_WaitCreatorMembers:
        onCreatorMembersReply();
        break;
    case CS_WaitTeamUpdate:
        onTeamUpdateReply();
        break;
    case CS_WaitQuit:
        onQuitReply();
        break;
    case CS_WaitFriendRequest:
        onFriendRequestReply();
        break;
    case CS_WaitGameMembers:
        onGameMembersReply();
        break;
    case CS_WaitIntraSearch:
        onIntraSearchProgress();
        break;
    case CS_IntraResults:
        onIntraResults();
        break;
    case CS_WaitInterSearch:
        onInterSearchProgress();
        break;
    case CS_TeleportToGame:
        teleportToGame();
        break;
    case CS_JoinGame:
        joinSelectedGame();
        break;
    case CS_WaitJoin:
        onJoinGameProgress();
        break;
    case CS_WaitPlayers:
        onWaitGamePlayers();
        break;
    case CS_WaitGroupJoin:
        onWaitGroupJoin();
        break;
    case CS_ByIDDelay:
        onByIDDelay();
        break;
    case CS_SearchingByID:
        onSearchByIDProgress();
        break;
    case CS_InterResults:
        onInterResults();
        break;
    case CS_WaitExclude:
        onExcludeReply();
        break;
    case CS_WaitExcludeNews:
        onExcludeNewsPosted();
        break;
    case CS_WaitExcludeClubNews:
    case CS_WaitHandOverNews:
        if ( pNewsPost->bDone ) {
            state = CS_Idle;
            refreshMemberList();
        }
        break;
    case CS_WaitHandOver:
        onHandOverReply();
        break;
    case CS_WaitViceDemote:
        onViceDemoteReply();
        break;
    case CS_WaitVicePromote:
        onVicePromoteReply();
        break;
    case CS_WaitLeaveNews:
        if ( pNewsPost->bDone ) {
            hideWaitPopup( false );
            state = CS_Idle;
        }
        break;
    case CS_WaitDeleteNews:
        if ( !pNewsPost->bDone ) {
            break;
        }
        if ( gpOnline->getServices().sendTeamDelete(
                 pDeleteRequest, localUserID, localTeam.TeamID ) ) {
            showWaitPopup();
            state = CS_WaitDelete;
            break;
        }
        hideWaitPopup( false );
        state = CS_Idle;
        break;
    case CS_WaitDelete:
        onDeleteReply();
        break;
    case CS_WaitLocalMember:
        onLocalMemberReply();
        break;
    case CS_WaitMemberList:
        onMemberListReply();
        break;
    case CS_WaitNameCheck:
        onNameCheckReply();
        break;
    case CS_WaitTeamAdd:
        onTeamAddReply();
        break;
    case CS_WaitCreatorDetails:
        onCreatorDetailsReply();
        break;
    case CS_WaitBuddies:
        if ( gpEdNetGamespyManager->areFriendIDsSynced() ) {
            refreshFriendList( -1, false );
        }
        break;
    case CS_WaitFriendTeams:
        onFriendTeamsReply();
        break;
    case CS_WaitFriendClubMembers:
        onFriendClubMembersReply();
        break;
    default:
        break;
    }
}

void GMClub::onLocalMemberReply() {
    // FUN_007ad2f0 (case 1)
    if ( !pMemberRequest->bDone ) {
        if ( pMemberAddRequest->bDone ) {
            onJoinedReply();
        }
        return;
    }

    if ( pMemberRequest->bSuccess ) {
        localMemberRetries = 0u;
        state = CS_Idle;
        localMember = pMemberRequest->Member;
        *pMemberRequest = TeamRequestStatus();
        if ( gpOnline->getServices().sendTeamDetails( pTeamRequest, localUserID,
                                                      localMember.TeamID ) ) {
            state = CS_WaitLocalTeam;
            return;
        }
        hideWaitPopup( false );
        return;
    }

    if ( pMemberRequest->Result == edNetTeam::kResultNotMember ) {
        localMemberRetries = 0u;
        onNoClub();
        return;
    }

    if ( !pMemberRequest->bTimedOut ) {
        localMemberRetries = 0u;
        state = CS_Idle;
        return;
    }

    localUserID = GetLocalDriverID();
    if ( localMemberRetries < kMaxLocalMemberRetries &&
         gpOnline->getServices().sendTeamMemberDetails(
             pMemberRequest, localUserID, localUserID ) ) {
        localMemberRetries++;
        showWaitPopup();
        state = CS_WaitLocalMember;
        return;
    }

    hideWaitPopup( false );
    localMemberRetries = 0u;
    state = CS_Idle;
    errorPopupHashcode = kServerErrorHashcode;
    bErrorPopupPending = true;
}

void GMClub::onFriendTeamsReply() {
    // FUN_007ad2f0 (case 0xe)
    const TeamRequestStatus &page = *friendTeamPages[friendPageSlot];
    if ( !page.bDone ) {
        return;
    }

    if ( page.bSuccess ) {
        localMemberRetries = 0u;
        if ( pendingFriendIndex != -1 ) {
            refreshFriendList( pendingFriendIndex, true );
            pendingFriendIndex = -1;
            return;
        }
        hideWaitPopup( false );
        return;
    }

    if ( localMemberRetries < kMaxLocalMemberRetries ) {
        localMemberRetries++;
        refreshFriendList( -1, false );
        return;
    }
    localMemberRetries = 0u;
    hideWaitPopup( false );
}

static void SetDriverClub( Driver *pDriver,
                           const edNetTeam::TeamDetails &team ) {
    pDriver->TeamID = team.TeamID;
    pDriver->TeamSpotID = uint32_t( team.SpotHashcode );
    pDriver->field4_0x24 = uint32_t( team.SpotHashcode >> 32 );
    // FUN_00417210
    strncpy( pDriver->ClubName, team.Name.c_str(), Driver::kClubNameLength );
    pDriver->ClubName[Driver::kClubNameLength] = '\0';
}

static void ClearDriverClub( Driver *pDriver ) {
    pDriver->TeamID = 0u;
    pDriver->TeamSpotID = 0u;
    pDriver->field4_0x24 = 0u;
    pDriver->ClubName[0] = '\0';
}

static const char *
GetMemberStatus( const edNetTeam::TeamMemberDetails &member ) {
    if ( member.Field34 == 1 ) {
        return "president";
    }
    return ( ( member.Rights >> 1 ) & 1u ) ? "vice-pres" : "member";
}

// Club house price (inlined in FUN_007aab50 / FUN_007aa710)
static int32_t GetCreationCost() {
    const SpotMap *pSpot = gpScenaric->getSpotList().getWorldSpotChecked(
        gpScenaric->getCurrentSpotIndex() );
    if ( pSpot != nullptr ) {
        const DBEntryHouse *pHouse = FindHouseEntry( pSpot->Hashcode );
        if ( pHouse != nullptr ) {
            return pHouse->PriceBuy;
        }
    }
    return kDefaultCreationCost;
}

// FUN_007a7e50: UTF-8 Latin-1 letters lose their accent, other multi byte
// characters become '#'
static std::string ConvertToAscii( const char *pText ) {
    std::string result;
    const uint8_t *pChar = reinterpret_cast<const uint8_t *>( pText );
    while ( *pChar != 0u ) {
        const uint8_t lead = pChar[0];
        if ( ( lead & 0xc0u ) != 0xc0u ) {
            result += char( lead & 0x7fu );
            pChar++;
            continue;
        }

        char replacement = '#';
        if ( ( lead & 0x20u ) == 0u && ( pChar[1] & 0xc0u ) == 0x80u ) {
            const uint8_t code =
                uint8_t( ( pChar[1] & 0x3fu ) | uint8_t( lead << 6 ) );
            if ( code >= 0xc0u && code <= 0xc6u ) {
                replacement = 'A';
            } else if ( code == 0xc7u ) {
                replacement = 'C';
            } else if ( code >= 0xc8u && code <= 0xcbu ) {
                replacement = 'E';
            } else if ( code >= 0xccu && code <= 0xcfu ) {
                replacement = 'I';
            } else if ( code == 0xd1u ) {
                replacement = 'N';
            } else if ( code >= 0xd2u && code <= 0xd6u ) {
                replacement = 'O';
            } else if ( code >= 0xd9u && code <= 0xdcu ) {
                replacement = 'U';
            } else if ( code == 0xddu ) {
                replacement = 'Y';
            } else if ( code >= 0xe0u && code <= 0xe6u ) {
                replacement = 'a';
            } else if ( code == 0xe7u ) {
                replacement = 'c';
            } else if ( code >= 0xe8u && code <= 0xebu ) {
                replacement = 'e';
            } else if ( code >= 0xecu && code <= 0xefu ) {
                replacement = 'i';
            } else if ( code == 0xf1u ) {
                replacement = 'n';
            } else if ( code >= 0xf2u && code <= 0xf6u ) {
                replacement = 'o';
            } else if ( code >= 0xf9u && code <= 0xfcu ) {
                replacement = 'u';
            } else if ( code == 0xfdu || code == 0xffu ) {
                replacement = 'y';
            }
        }
        result += replacement;
        // Retail always skips two bytes, even for 3 / 4 byte sequences
        pChar += ( pChar[1] != 0u ) ? 2 : 1;
    }
    return result;
}

// FUN_007a7e10
static void TrimSpaces( std::string &text ) {
    const size_t first = text.find_first_not_of( ' ' );
    if ( first == std::string::npos ) {
        text.clear();
        return;
    }
    text = text.substr( first, text.find_last_not_of( ' ' ) - first + 1 );
}

void GMClub::onNameEntered() {
    // FUN_007b0260 ("wdeq")
    char text[0x80];
    pFlashPlayer->getVariableAsString( "/:WordToCheck", text );
    if ( !pFlashPlayer->getVariableAsString( "/:TxtInput", text ) ) {
        return;
    }

    localTeam.Name = ConvertToAscii( text );
    TrimSpaces( localTeam.Name );
    pFlashPlayer->setVariableValueNonLinked( "/:TxtInput",
                                             localTeam.Name.c_str() );
    if ( localTeam.Name.empty() ) {
        pFlashPlayer->setVariableValue( "/:IsCheckOk", 1 );
        pFlashPlayer->setVariableValue( "/:WordStatus", 2 );
        return;
    }

    if ( gpOnline->getServices().sendTeamExist( pExistRequest, localUserID,
                                                localTeam ) ) {
        showWaitPopup();
        state = CS_WaitNameCheck;
    }
}

void GMClub::onDescriptionEntered() {
    // FUN_007b0260 ("wdck")
    char text[0x80];
    pFlashPlayer->getVariableAsString( "/:WordToCheck", text );
    if ( !pFlashPlayer->getVariableAsString( "/:TxtInput", text ) ) {
        return;
    }

    localTeam.Description = ConvertToAscii( text );
    TrimSpaces( localTeam.Description );
    pFlashPlayer->setVariableValueNonLinked( "/:TxtInput",
                                             localTeam.Description.c_str() );
    pFlashPlayer->setVariableValue( "/:WordStatus",
                                    localTeam.Description.empty() ? 2 : 1 );
}

void GMClub::onCreateValidated() {
    // FUN_007b0260 ("cbva")
    char name[0x80];
    char description[0x80];
    pFlashPlayer->getVariableAsString( "/:ClubName", name );
    pFlashPlayer->getVariableAsString( "/:ClubDescription", description );
    localTeam.Name = ConvertToAscii( name );
    localTeam.Description = ConvertToAscii( description );
    TrimSpaces( localTeam.Name );
    TrimSpaces( localTeam.Description );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubName",
                                             localTeam.Name.c_str() );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubDescription",
                                             localTeam.Description.c_str() );
    localTeam.Level =
        uint32_t( pFlashPlayer->getVariableAsInt( "/:ClubLevel" ) );
    localTeam.Reputation =
        uint32_t( pFlashPlayer->getVariableAsInt( "/:ClubRep" ) );
    // FUN_004168e0
    localTeam.Field60 = gpPlayerData->getLoadedSave()->getDriver()->getLocale();

    if ( gpOnline->getServices().sendTeamAdd( pAddRequest, localUserID,
                                              localTeam ) ) {
        showWaitPopup();
        state = CS_WaitTeamAdd;
    }
}

void GMClub::onNameCheckReply() {
    // FUN_007ad2f0 (case 5)
    if ( !pExistRequest->bDone ) {
        return;
    }

    pFlashPlayer->setVariableValue( "/:IsCheckOk", 1 );
    pFlashPlayer->setVariableValue( "/:WordStatus",
                                    pExistRequest->bSuccess ? 1 : 0 );
    hideWaitPopup( false );
    state = CS_Idle;
}

void GMClub::onTeamAddReply() {
    // FUN_007ad2f0 (case 6)
    if ( !pAddRequest->bDone ) {
        return;
    }

    if ( !pAddRequest->bSuccess ) {
        hideWaitPopup( false );
        state = CS_Idle;
        return;
    }

    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    pSave->getExtraChallenges()->countClubMembership( true );
    state = CS_Idle;
    localTeam = pAddRequest->Team;

    SetDriverClub( pSave->getDriver(), localTeam );

    removeCreationCost();
    pSave->getNewsList()->clear();
    DiscoverSpotRoad(
        gpScenaric->getSpotList().getSpotMap( localTeam.SpotHashcode ) );
    pSave->getAchievements()->notify( ACF_Collection, false );

    if ( gpOnline->getServices().sendTeamMemberDetails(
             pMemberRequest, localUserID, localUserID ) ) {
        state = CS_WaitCreatorDetails;
        startClubSession();
        return;
    }
    hideWaitPopup( false );
    startClubSession();
}

void GMClub::onCreatorDetailsReply() {
    // FUN_007ad2f0 (case 7)
    if ( !pMemberRequest->bDone ) {
        return;
    }

    if ( pMemberRequest->bSuccess ) {
        state = CS_Idle;
        localMember = pMemberRequest->Member;
        *pMemberRequest = TeamRequestStatus();
        resetMemberList();
        if ( gpOnline->getServices().sendTeamMemberEnum(
                 pMemberList, localUserID, localTeam.TeamID ) ) {
            state = CS_WaitCreatorMembers;
            return;
        }
        hideWaitPopup( false );
        return;
    }

    hideWaitPopup( false );
    state = CS_Idle;
    *pMemberRequest = TeamRequestStatus();
    pFlashPlayer->showFrame( "club_house_nc", "/", true );
}

void GMClub::onEditValidated() {
    // FUN_007b0260 ("cbch")
    char name[0x80];
    char description[0x80];
    pFlashPlayer->getVariableAsString( "/:ClubName", name );
    pFlashPlayer->getVariableAsString( "/:ClubDescription", description );
    localTeam.Name = ConvertToAscii( name );
    localTeam.Description = ConvertToAscii( description );
    TrimSpaces( localTeam.Name );
    TrimSpaces( localTeam.Description );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubName",
                                             localTeam.Name.c_str() );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubDescription",
                                             localTeam.Description.c_str() );
    localTeam.Level =
        uint32_t( pFlashPlayer->getVariableAsInt( "/:ClubLevel" ) );
    localTeam.Reputation =
        uint32_t( pFlashPlayer->getVariableAsInt( "/:ClubRep" ) );

    if ( gpOnline->getServices().sendTeamUpdate( pUpdateRequest, localUserID,
                                                 localTeam ) ) {
        showWaitPopup();
        state = CS_WaitTeamUpdate;
    }
}

void GMClub::onTeamUpdateReply() {
    // FUN_007ad2f0 (case 0x17)
    if ( !pUpdateRequest->bDone ) {
        return;
    }
    hideWaitPopup( false );
    state = CS_Idle;
}

void GMClub::onLocalTeamReply() {
    // FUN_007ad2f0 (case 2)
    if ( !pTeamRequest->bDone ) {
        return;
    }

    if ( !pTeamRequest->bSuccess ) {
        *pTeamRequest = TeamRequestStatus();
        hideWaitPopup( false );
        state = CS_Idle;
        return;
    }

    state = CS_Idle;
    localTeam = pTeamRequest->Team;
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    SetDriverClub( pSave->getDriver(), localTeam );
    DiscoverSpotRoad(
        gpScenaric->getSpotList().getSpotMap( localTeam.SpotHashcode ) );
    pSave->getAchievements()->notify( ACF_Collection, false );
    *pTeamRequest = TeamRequestStatus();
    pFlashPlayer->setVariableValue( "/:IsClub", 1 );

    const uint64_t currentSpot = GetCurrentSpotHashcode();
    OTDU_LOG_DEBUG( "GMClub::_RefreshClubServerMessages(GettingMyTeamDetails) "
                    "=> CUR_SPOT=%llu TEAM_SPOT=%llu\n",
                    (unsigned long long)currentSpot,
                    (unsigned long long)localTeam.SpotHashcode );
    if ( currentSpot != localTeam.SpotHashcode ) {
        hideWaitPopup( false );
        pFlashPlayer->showFrame( "club_house_nc", "/", true );
        return;
    }

    pFlashPlayer->showFrame( "club_house", "/", true );
    showClubDetails();
    resetMemberList();
    startClubSession();
    if ( gpOnline->getServices().sendTeamMemberEnum( pMemberList, localUserID,
                                                     localTeam.TeamID ) ) {
        state = CS_WaitMemberList;
        return;
    }
    hideWaitPopup( false );
}

void GMClub::onCreatorMembersReply() {
    // FUN_007ad2f0 (case 8)
    if ( !pMemberList->bDone ) {
        return;
    }

    if ( pMemberList->bSuccess ) {
        pFlashPlayer->setVariableValue( "/:ClubMembers", getNumMembers() );
        mngClub.getMembersList().resetLines();
    }
    state = CS_Idle;
    refreshFriendList( -1, false );
}

void GMClub::showClubDetails() {
    // FUN_007ad2f0 (inlined in cases 2 / 3)
    pFlashPlayer->setVariableValueNonLinked( "/:ClubName",
                                             localTeam.Name.c_str() );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubDescription",
                                             localTeam.Description.c_str() );
    pFlashPlayer->setVariableValueNonLinked( "/:MemberStatus",
                                             GetMemberStatus( localMember ) );
    pFlashPlayer->setVariableValue( "/:ClubLevel", int32_t( localTeam.Level ) );
    pFlashPlayer->setVariableValue( "/:ClubRep",
                                    int32_t( localTeam.Reputation ) );
}

void GMClub::updateCreationPrice() {
    // FUN_007aab50
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    const int32_t price = GetCreationCost();
    const uint32_t money =
        gpPlayerData->getLoadedSave()->getDriver()->getMoney();
    char priceText[32];
    FormatMoneyString( priceText, price );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubPrice", priceText );
    pFlashPlayer->setVariableValue( "/:EnoughMoney",
                                    ( money >= uint32_t( price ) ) ? 1 : 0 );
}

void GMClub::onQuitRequested() {
    // FUN_007b0260 ("cbqu")
    if ( localMember.Field34 != 0 ) {
        return;
    }

    if ( gpOnline->getServices().sendTeamMemberDelete(
             pMemberDeleteRequest, localUserID, localTeam.TeamID,
             localUserID ) ) {
        showWaitPopup();
        state = CS_WaitQuit;
    }
}

void GMClub::onDeleteRequested() {
    // FUN_007b0260 ("cbde")
    if ( localMember.Field34 == 0 ) {
        return;
    }

    edStore deleted;
    deleted.updateCRC( edNetRPC::EDeleteClub() );
    deleted.writeInteger( int32_t( localTeam.TeamID ) );
    sendClubAction( deleted );
    edNetNews::Entry news =
        makeClubNews( "_DELETE_CLUB_TEXT", kDeleteClubTextHashcode );
    news.Text.Params = {
        { "CLUBNAME", localTeam.Name }
    };
    news.TeamID = localTeam.TeamID;
    if ( gpOnline->getServices().sendCreateNews( pNewsPost, 0u,
                                                 localTeam.TeamID, news ) ) {
        showWaitPopup();
        state = CS_WaitDeleteNews;
        return;
    }
    if ( gpOnline->getServices().sendTeamDelete( pDeleteRequest, localUserID,
                                                 localTeam.TeamID ) ) {
        showWaitPopup();
        state = CS_WaitDelete;
    }
}

void GMClub::showNoClubDetails() {
    // FUN_007ad2f0 (inlined in cases 9 / 0xc)
    pFlashPlayer->setVariableValue( "/:IsClub", 0 );
    updateCreationPrice();
    char buffer[128];
    pFlashPlayer->getVariableAsString( "/:m_NoName", buffer );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubName", buffer );
    pFlashPlayer->getVariableAsString( "/:m_NoDescription", buffer );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubDescription", buffer );
}

void GMClub::onQuitReply() {
    // FUN_007ad2f0 (case 9)
    if ( !pMemberDeleteRequest->bDone ) {
        return;
    }

    if ( !pMemberDeleteRequest->bSuccess ) {
        endClubSession();
        hideWaitPopup( false );
        state = CS_Idle;
        return;
    }

    showNoClubDetails();
    Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    deleteTeamInvitesOnLeavingClub( pDriver->TeamID );
    ClearDriverClub( pDriver );
    endClubSession();
    edNetNews::Entry news =
        makeClubNews( "_LEAVING_MEMBER_TEXT", kLeavingMemberTextHashcode );
    news.Text.Params = {
        {"CLUBNAME", localTeam.Name      },
        {"1",        localMember.Nickname}
    };
    news.TeamID = localMember.TeamID;
    news.TargetID = localMember.UserID;
    const bool bPosted = gpOnline->getServices().sendCreateNews(
        pNewsPost, 0u, localMember.TeamID, news );
    localTeam.TeamID = 0u;
    localMember.UserID = 0u;
    localMember.TeamID = 0u;
    if ( bPosted ) {
        state = CS_WaitLeaveNews;
        return;
    }
    hideWaitPopup( false );
    state = CS_Idle;
}

edNetNews::Entry GMClub::makeClubNews( const char *pTextKey,
                                       const uint64_t textHashcode ) const {
    // FUN_00877e70 call sites: title "_CLUB_TITLE", kind 6, sub kind 1
    edNetNews::Entry entry;
    entry.SenderID = gpPlayerData->getLoadedSave()->getDriver()->ID;
    entry.Title.Text = "_CLUB_TITLE";
    entry.Title.Hashcode = kClubNewsTitleHashcode;
    entry.Text.Text = pTextKey;
    entry.Text.Hashcode = textHashcode;
    entry.Kind = edNetNews::K_Club;
    entry.SubKind = 1u;
    entry.SpotHashcode = localTeam.SpotHashcode;
    entry.ClubName = localTeam.Name;
    return entry;
}

void GMClub::onDeleteReply() {
    // FUN_007ad2f0 (case 0xc)
    if ( !pDeleteRequest->bDone ) {
        return;
    }

    if ( !pDeleteRequest->bSuccess ) {
        hideWaitPopup( false );
        state = CS_Idle;
        return;
    }

    showNoClubDetails();
    Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    deleteTeamInvitesOnLeavingClub( pDriver->TeamID );
    localTeam.TeamID = 0u;
    localMember.UserID = 0u;
    localMember.TeamID = 0u;
    ClearDriverClub( pDriver );
    endClubSession();
    hideWaitPopup( false );
    state = CS_Idle;
}

void GMClub::deleteTeamInvitesOnLeavingClub( const uint32_t teamID ) {
    // FUN_007ab6f0
    OTDU_LOG_DEBUG( "GMClub::_DeleteTeamInvitesOnLeavingClub()\n" );
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    SavedNewsList *pNews = pSave->getNewsList();
    for ( int32_t i = 0; i < SavedNewsList::kNumNews; ) {
        if ( pNews->News[i].Kind == 1u ) {
            pNews->removeNews( i );
        } else {
            i++;
        }
    }
    for ( int32_t i = 0; i < SavedNewsList::kNumTeamInvites; ) {
        if ( pNews->TeamInvites[i].Kind == 2u ) {
            pNews->removeTeamInvite( i );
        } else {
            i++;
        }
    }

    SavedMailbox *pMailbox = pSave->getMailbox();
    const int32_t numMessages = pMailbox->getNumVisibleMessages();
    for ( int32_t i = 0; i < numMessages; i++ ) {
        MailMessage *pMessage = pMailbox->getVisibleMessage( i );
        if ( pMessage->Kind == 6 && pMessage->Category == 6 &&
             pMessage->Param2 == teamID ) {
            pMessage->bFlagged = true;
        }
    }
}

void GMClub::endClubSession() {
    // FUN_007a8de0
    OTDU_LOG_DEBUG( "GMClub::EndClubSession()\n" );
    gpCP2PGameService->setRemoteCarInstallAllowed( true );
    gpCP2PGameService->setClubSessionActive( false );
    gpCP2PGameService->sendLeavingPlayer();
    gpEdNetGamespyManager->deleteSessionMultiChallenge();
    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
    gpCP2PGameService->setSessionListener( this );
}

// FUN_007a7d40
static bool
FindVicePresident( const std::vector<edNetTeam::TeamMemberDetails> &members,
                   int32_t *pOutIndex ) {
    for ( int32_t i = 0; i < int32_t( members.size() ); i++ ) {
        const edNetTeam::TeamMemberDetails &member = members[i];
        if ( ( ( member.Rights >> 1 ) & 1u ) != 0u && member.Field34 != 1 ) {
            if ( pOutIndex != nullptr ) {
                *pOutIndex = i;
            }
            return true;
        }
    }
    return false;
}

bool GMClub::isFriendEntrySelectable( const int32_t absoluteIndex,
                                      const bool bCheckWaitPopup ) const {
    // FUN_007a8480
    if ( getFriendTeam( absoluteIndex ) == nullptr ) {
        return false;
    }
    return !bCheckWaitPopup || !bWaitPopupShown || bHideWaitPopupPending;
}

void GMClub::sendClubAction( const edStore &message ) {
    // FUN_007a9f10 (target -1, reliable)
    if ( gpCP2PGameService != nullptr ) {
        gpCP2PGameService->sendActionToOthers( message );
    }
}

void GMClub::onExcludeRequested() {
    // FUN_007b0260 ("cbex")
    selectedMemberIndex = mngClub.getMembersList().getAbsoluteSelectedIndex();
    if ( selectedMemberIndex < 0 || selectedMemberIndex >= getNumMembers() ) {
        return;
    }
    const edNetTeam::TeamMemberDetails &member =
        getMember( selectedMemberIndex );
    if ( member.UserID == localUserID ) {
        return;
    }

    if ( gpOnline->getServices().sendTeamMemberDelete(
             pMemberDeleteRequest, localUserID, localTeam.TeamID,
             member.UserID ) ) {
        showWaitPopup();
        state = CS_WaitExclude;
    }
}

void GMClub::onHandOverRequested() {
    // FUN_007b0260 ("cbho")
    selectedMemberIndex = mngClub.getMembersList().getAbsoluteSelectedIndex();
    if ( selectedMemberIndex < 0 || selectedMemberIndex >= getNumMembers() ) {
        return;
    }
    edNetTeam::TeamMemberDetails &member =
        pMemberList->Members[selectedMemberIndex];
    if ( member.Field30 == 0 || member.UserID == localUserID ) {
        return;
    }

    member.Field34 = 1;
    member.Rights = edNetTeam::kRightsPresident;
    if ( gpOnline->getServices().sendTeamMemberUpdate( pMemberUpdateRequest,
                                                       localUserID, member ) ) {
        showWaitPopup();
        state = CS_WaitHandOver;
    }
}

void GMClub::onVicePresidentRequested() {
    // FUN_007b0260 ("cbvp")
    const int32_t index = mngClub.getMembersList().getAbsoluteSelectedIndex();
    if ( index < 0 || index >= getNumMembers() ) {
        return;
    }
    edNetTeam::TeamMemberDetails &member = pMemberList->Members[index];
    if ( member.Field30 == 0 || member.UserID == localUserID ) {
        return;
    }

    int32_t vicePresidentIndex = 0;
    if ( FindVicePresident( pMemberList->Members, &vicePresidentIndex ) ) {
        edNetTeam::TeamMemberDetails &vicePresident =
            pMemberList->Members[vicePresidentIndex];
        vicePresident.Rights = edNetTeam::kRightsMember;
        if ( gpOnline->getServices().sendTeamMemberUpdate(
                 pMemberUpdateRequest, localUserID, vicePresident ) ) {
            showWaitPopup();
            state = CS_WaitViceDemote;
        }
        return;
    }

    pendingVicePresidentID = member.UserID;
    member.Rights = edNetTeam::kRightsVicePresident;
    if ( gpOnline->getServices().sendTeamMemberUpdate( pMemberUpdateRequest,
                                                       localUserID, member ) ) {
        showWaitPopup();
        state = CS_WaitVicePromote;
    }
}

void GMClub::onInviteFriendRequested() {
    // FUN_007b0260 ("ivmb")
    const int32_t index = mngClub.getFriendsList().getAbsoluteSelectedIndex();
    if ( getFriendStatus( index ) == 0xd ) {
        TestDrive::DisplayModalPrompt(
            false, kFriendOfflineHashcode, 0xb, nullptr, this, nullptr,
            PID_Popup5, nullptr, true, false, MPT_Warning, gpFlashMessageBox );
        return;
    }
    if ( !isFriendEntrySelectable( index, true ) ) {
        return;
    }
    const edNetTeam::FriendTeam *pFriend = getFriendTeam( index );
    const uint32_t friendID = pFriend->UserID;
    if ( friendID == 0u ) {
        return;
    }

    *pNewsPost = NewsPostStatus();
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    SavedNewsList *pNews = pSave->getNewsList();
    const int32_t inviteIndex = pNews->findTeamInvite( friendID );
    if ( inviteIndex >= 0 && pNews->TeamInvites[inviteIndex].Kind == 2u ) {
        // The friend asked to join: accept him (retail uses his listed team)
        pNews->removeTeamInvite( inviteIndex );
        edNetTeam::TeamMemberDetails member;
        member.UserID = friendID;
        member.TeamID = pFriend->Team.TeamID;
        member.Field30 = 1;
        member.Field34 = 0;
        member.Rights = edNetTeam::kRightsMember;
        if ( gpOnline->getServices().sendTeamMemberAdd(
                 pMemberAddRequest, localUserID, member ) ) {
            showWaitPopup();
            state = CS_WaitFriendRequest;
        }
        return;
    }

    Driver *pDriver = pSave->getDriver();
    char stats[0x20];
    snprintf( stats, sizeof( stats ), "%d/%d/%d/0", getNumMembers(),
              int32_t( localTeam.Reputation ), int32_t( localTeam.Level ) );

    edNetNews::Entry entry;
    entry.SenderID = localUserID;
    entry.Title.Text = "_INVITE_CLUB_TITLE";
    entry.Title.Hashcode = kInviteClubTitleHashcode;
    entry.Text.Text = "_INVITE_CLUB_TEXT";
    entry.Text.Hashcode = kInviteClubTextHashcode;
    entry.Text.Params = {
        {"PLAYER_NAME", pDriver->Nickname},
        {"CLUB_NAME",   pDriver->ClubName}
    };
    entry.Kind = edNetNews::K_Club;
    entry.SubKind = 6u;
    entry.Line1 = stats;
    entry.SpotHashcode = localTeam.SpotHashcode;
    entry.ClubName = localTeam.Name;
    entry.SenderName = localTeam.Description;
    entry.TeamID = localTeam.TeamID;
    entry.TargetID = localTeam.Level;
    if ( !gpOnline->getServices().sendCreateNews( pNewsPost, friendID, 0u,
                                                  entry ) ) {
        return;
    }

    showWaitPopup();
    state = CS_WaitFriendRequest;
    pendingNews.clear();
    pendingNews.ID = friendID;
    pendingNews.Kind = 1u;
    pendingNews.ExpiryDate = GetTeamInviteExpiryDate();
    pendingNews.Param0 = localTeam.TeamID;
    pendingNews.Param1 = 0u;
}

void GMClub::sendNewIncomingMemberNews(
    const edNetTeam::TeamMemberDetails &member ) {
    // FUN_007a85f0
    OTDU_LOG_DEBUG( "GMClub::_SendNewIncomingMemberNews()\n" );
    edNetNews::Entry entry = makeClubNews( "_NEW_INCOMING_MEMBER_TEXT",
                                           kNewIncomingMemberTextHashcode );
    entry.Title.Text = "_NEW_INCOMING_MEMBER_TITLE";
    entry.Title.Hashcode = kNewIncomingMemberTitleHashcode;
    entry.Text.Params = {
        {"CLUBNAME",    localTeam.Name },
        {"PLAYER_NAME", member.Nickname}
    };
    entry.TeamID = localMember.TeamID;
    entry.TargetID = member.UserID;
    gpOnline->getServices().sendCreateNews( pNewsPost, member.UserID,
                                            localMember.TeamID, entry );
}

void GMClub::onFriendRequestReply() {
    // FUN_007ad2f0 (case 0xf)
    if ( pNewsPost->bDone && pNewsPost->bSuccess ) {
        pendingNews.Param1 = pNewsPost->NewsID;
        gpPlayerData->getLoadedSave()->getNewsList()->addNews( pendingNews );
        gpPlayerData->requestSave( 2 );
        hideWaitPopup( false );
        mngClub.getFriendsList().refreshLines();
        state = CS_Idle;
    } else if ( pNewsPost->bDone ) {
        pendingNews.clear();
        hideWaitPopup( false );
        state = CS_Idle;
        infoPopupHashcode = kInviteFailedHashcode;
        bInfoPopupPending = true;
    }

    if ( pMemberAddRequest->bDone && pMemberAddRequest->bSuccess ) {
        const edNetTeam::TeamMemberDetails member = pMemberAddRequest->Member;
        *pMemberAddRequest = TeamRequestStatus();
        state = CS_Idle;
        FlashListClubFriends &friends = mngClub.getFriendsList();
        const int32_t firstLine = friends.getFirstLine();
        pendingFriendIndex = ( firstLine / kFriendsPerPage == friendPageIndex )
                                 ? firstLine + friends.getNumLines()
                                 : firstLine;
        refreshFriendList( friends.getAbsoluteSelectedIndex(), true );
        sendNewIncomingMemberNews( member );
        return;
    }

    if ( pMemberAddRequest->bDone ) {
        const int32_t result = pMemberAddRequest->Result;
        *pMemberAddRequest = TeamRequestStatus();
        hideWaitPopup( false );
        state = CS_Idle;
        if ( result == 1 ) {
            infoPopupHashcode = kMemberAddFailed1Hashcode;
            bInfoPopupPending = true;
        } else if ( result == 2 ) {
            infoPopupHashcode = kMemberAddFailed2Hashcode;
            bInfoPopupPending = true;
        }
    }
}

void GMClub::onExcludeReply() {
    // FUN_007ad2f0 (case 0x10)
    if ( !pMemberDeleteRequest->bDone ) {
        return;
    }
    if ( !pMemberDeleteRequest->bSuccess ) {
        hideWaitPopup( false );
        state = CS_Idle;
        return;
    }

    const edNetTeam::TeamMemberDetails excluded =
        getMember( selectedMemberIndex );
    edStore message;
    message.updateCRC( edNetRPC::EExcludeMember() );
    message.writeInteger( int32_t( excluded.UserID ) );
    sendClubAction( message );

    edNetNews::Entry entry =
        makeClubNews( "_EXCLUDE_MEMBER_TEXT", ( localMember.Field34 == 1 )
                                                  ? kExcludedByPresidentHashcode
                                                  : kExcludedByViceHashcode );
    entry.SenderName = excluded.Nickname;
    entry.TeamID = localMember.TeamID;
    entry.TargetID = 0u;
    if ( gpOnline->getServices().sendCreateNews( pNewsPost, excluded.UserID, 0u,
                                                 entry ) ) {
        state = CS_WaitExcludeNews;
        return;
    }
    state = CS_Idle;
    refreshMemberList();
}

void GMClub::onExcludeNewsPosted() {
    // FUN_007ad2f0 (case 0x11)
    if ( !pNewsPost->bDone ) {
        return;
    }

    const edNetTeam::TeamMemberDetails excluded =
        getMember( selectedMemberIndex );
    edNetNews::Entry entry =
        makeClubNews( "_LEAVING_MEMBER_TEXT", kLeavingMemberTextHashcode );
    entry.Text.Params = {
        {"CLUBNAME", localTeam.Name   },
        {"1",        excluded.Nickname}
    };
    entry.SenderName = excluded.Nickname;
    entry.TeamID = localMember.TeamID;
    entry.TargetID = excluded.UserID;
    if ( gpOnline->getServices().sendCreateNews( pNewsPost, 0u,
                                                 localTeam.TeamID, entry ) ) {
        state = CS_WaitExcludeClubNews;
        return;
    }
    state = CS_Idle;
    refreshMemberList();
}

void GMClub::onHandOverReply() {
    // FUN_007ad2f0 (case 0x13)
    if ( !pMemberUpdateRequest->bDone ) {
        return;
    }
    if ( !pMemberUpdateRequest->bSuccess ) {
        hideWaitPopup( false );
        state = CS_Idle;
        return;
    }

    const edNetTeam::TeamMemberDetails president =
        getMember( selectedMemberIndex );
    pFlashPlayer->setVariableValueNonLinked( "/:MemberStatus", "member" );
    localMember.Field34 = 0;
    localMember.Rights = edNetTeam::kRightsMember;

    edStore message;
    message.updateCRC( edNetRPC::ENamePresident() );
    message.writeInteger( int32_t( localTeam.TeamID ) );
    message.writeInteger( int32_t( president.UserID ) );
    sendClubAction( message );

    edNetNews::Entry entry =
        makeClubNews( "_HAND_OVER_TEXT", kHandOverTextHashcode );
    entry.Text.Params = {
        {"CLUBNAME",     localTeam.Name      },
        {"PLAYER_NAME",  localMember.Nickname},
        {"PLAYER_NAME2", president.Nickname  }
    };
    entry.TeamID = localTeam.TeamID;
    entry.TargetID = president.UserID;
    if ( gpOnline->getServices().sendCreateNews( pNewsPost, 0u,
                                                 localTeam.TeamID, entry ) ) {
        state = CS_WaitHandOverNews;
        return;
    }
    state = CS_Idle;
    refreshMemberList();
}

void GMClub::onViceDemoteReply() {
    // FUN_007ad2f0 (case 0x15)
    if ( !pMemberUpdateRequest->bDone ) {
        return;
    }
    if ( !pMemberUpdateRequest->bSuccess ) {
        hideWaitPopup( false );
        state = CS_Idle;
        return;
    }

    const int32_t index = mngClub.getMembersList().getAbsoluteSelectedIndex();
    if ( index < 0 || index >= getNumMembers() ) {
        hideWaitPopup( false );
        return;
    }
    edNetTeam::TeamMemberDetails &member = pMemberList->Members[index];
    pendingVicePresidentID = member.UserID;
    member.Rights = edNetTeam::kRightsVicePresident;
    if ( gpOnline->getServices().sendTeamMemberUpdate( pMemberUpdateRequest,
                                                       localUserID, member ) ) {
        state = CS_WaitVicePromote;
        return;
    }
    hideWaitPopup( false );
    state = CS_Idle;
}

void GMClub::onVicePromoteReply() {
    // FUN_007ad2f0 (case 0x16)
    if ( !pMemberUpdateRequest->bDone ) {
        return;
    }
    if ( !pMemberUpdateRequest->bSuccess ) {
        hideWaitPopup( false );
        state = CS_Idle;
        return;
    }

    edStore message;
    message.updateCRC( edNetRPC::ENameVicePresident() );
    message.writeInteger( int32_t( localTeam.TeamID ) );
    message.writeInteger( int32_t( pendingVicePresidentID ) );
    sendClubAction( message );
    state = CS_Idle;
    pendingVicePresidentID = 0u;
    refreshMemberList();
}

void GMClub::onJoinFriendClubRequested() {
    // FUN_007b0260 ("jocb")
    const int32_t index = mngClub.getFriendsList().getAbsoluteSelectedIndex();
    if ( getFriendStatus( index ) == 0xd ) {
        TestDrive::DisplayModalPrompt(
            false, kFriendOfflineHashcode, 0xb, nullptr, this, nullptr,
            PID_Popup5, nullptr, true, false, MPT_Warning, gpFlashMessageBox );
        return;
    }
    if ( !isFriendEntrySelectable( index, true ) ) {
        return;
    }
    const edNetTeam::FriendTeam *pFriend = getFriendTeam( index );
    const edNetTeam::TeamDetails team = pFriend->Team;
    const uint32_t friendID = pFriend->UserID;
    if ( team.TeamID == 0u ) {
        return;
    }

    *pNewsPost = NewsPostStatus();
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    SavedNewsList *pNews = pSave->getNewsList();
    const int32_t inviteIndex = pNews->findTeamInvite( friendID );
    if ( inviteIndex >= 0 && pNews->TeamInvites[inviteIndex].Kind == 1u ) {
        pNews->removeTeamInvite( inviteIndex );
        joinFriendTeam( team.TeamID, friendID );
        return;
    }

    char stats[0x20];
    snprintf( stats, sizeof( stats ), "%d/%d/%d/0", getNumMembers(),
              int32_t( localTeam.Reputation ), int32_t( localTeam.Level ) );

    edNetNews::Entry entry;
    entry.SenderID = localUserID;
    entry.Title.Text = "_WANT_TO_JOIN_CLUB_TITLE";
    entry.Title.Hashcode = kWantToJoinTitleHashcode;
    entry.Text.Text = "_WANT_TO_JOIN_CLUB_TEXT";
    entry.Text.Hashcode = kWantToJoinTextHashcode;
    entry.Text.Params = {
        { "PLAYER_NAME", pSave->getDriver()->Nickname }
    };
    entry.Kind = edNetNews::K_Club;
    entry.SubKind = 6u;
    entry.Line1 = stats;
    entry.SpotHashcode = team.SpotHashcode;
    entry.ClubName = team.Name;
    entry.SenderName = team.Description;
    entry.TeamID = team.TeamID;
    entry.TargetID = team.Level;
    if ( !gpOnline->getServices().sendCreateNews( pNewsPost, friendID, 0u,
                                                  entry ) ) {
        return;
    }

    showWaitPopup();
    state = CS_WaitFriendRequest;
    pendingNews.clear();
    pendingNews.ID = friendID;
    pendingNews.Kind = 2u;
    pendingNews.ExpiryDate = GetTeamInviteExpiryDate();
    pendingNews.Param0 = team.TeamID;
    pendingNews.Param1 = 0u;
}

void GMClub::onAcceptInvite() {
    // FUN_007b0260 ("club")
    const int32_t index = mngClub.getFriendsList().getAbsoluteSelectedIndex();
    if ( !isFriendEntrySelectable( index, true ) ) {
        return;
    }
    const edNetTeam::FriendTeam *pFriend = getFriendTeam( index );
    if ( pFriend->Team.TeamID == 0u ) {
        return;
    }
    SavedNewsList *pNews = gpPlayerData->getLoadedSave()->getNewsList();
    const int32_t inviteIndex = pNews->findTeamInvite( pFriend->UserID );
    if ( inviteIndex < 0 || pNews->TeamInvites[inviteIndex].Kind != 1u ) {
        return;
    }
    pNews->removeTeamInvite( inviteIndex );
    joinFriendTeam( pFriend->Team.TeamID, pFriend->UserID );
}

void GMClub::joinFriendTeam( const uint32_t teamID,
                             const uint32_t authorizerID ) {
    // FUN_007b0260 (inlined in "club" / "jocb")
    localMember = edNetTeam::TeamMemberDetails();
    localMember.UserID = localUserID;
    localMember.TeamID = teamID;
    localMember.Field30 = 1;
    localMember.Field34 = 0;
    localMember.Rights = edNetTeam::kRightsMember;
    if ( gpOnline->getServices().sendTeamMemberAdd(
             pMemberAddRequest, authorizerID, localMember ) ) {
        showWaitPopup();
        state = CS_WaitLocalMember;
    }
}

void GMClub::onAcceptJoinRequest() {
    // FUN_007b0260 ("nemb")
    const int32_t index = mngClub.getFriendsList().getAbsoluteSelectedIndex();
    if ( getFriendStatus( index ) == 0xd ) {
        TestDrive::DisplayModalPrompt(
            false, kFriendOfflineHashcode, 0xb, nullptr, this, nullptr,
            PID_Popup5, nullptr, true, false, MPT_Warning, gpFlashMessageBox );
        return;
    }
    if ( !isFriendEntrySelectable( index, true ) ) {
        return;
    }
    const uint32_t friendID = getFriendTeam( index )->UserID;
    if ( friendID == 0u ) {
        return;
    }
    *pNewsPost = NewsPostStatus();
    SavedNewsList *pNews = gpPlayerData->getLoadedSave()->getNewsList();
    const int32_t inviteIndex = pNews->findTeamInvite( friendID );
    if ( inviteIndex < 0 || pNews->TeamInvites[inviteIndex].Kind != 2u ) {
        return;
    }
    pNews->removeTeamInvite( inviteIndex );

    edNetTeam::TeamMemberDetails member;
    member.UserID = friendID;
    member.TeamID = localTeam.TeamID;
    member.Field30 = 1;
    member.Field34 = 0;
    member.Rights = edNetTeam::kRightsMember;
    if ( gpOnline->getServices().sendTeamMemberAdd( pMemberAddRequest,
                                                    localUserID, member ) ) {
        showWaitPopup();
        state = CS_WaitFriendRequest;
    }
}

void GMClub::onJoinedReply() {
    // FUN_007ad2f0 (case 1, member add)
    if ( !pMemberAddRequest->bSuccess ) {
        // The TeamResult survives the retail status reset
        const int32_t result = pMemberAddRequest->Result;
        *pMemberRequest = TeamRequestStatus();
        *pMemberAddRequest = TeamRequestStatus();
        localMember = edNetTeam::TeamMemberDetails();
        hideWaitPopup( false );
        state = CS_Idle;
        showNoClubDetails();
        pFlashPlayer->showFrame( "club_house_nc", "/", true );
        switch ( result ) {
        case 1:
            infoPopupHashcode = kJoinFailed1Hashcode;
            bInfoPopupPending = true;
            break;
        case 2:
            infoPopupHashcode = kJoinFailed2Hashcode;
            bInfoPopupPending = true;
            break;
        case 3:
            infoPopupHashcode = kJoinFailed3Hashcode;
            bInfoPopupPending = true;
            break;
        default:
            break;
        }
        return;
    }

    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    pSave->getExtraChallenges()->countClubMembership( false );
    state = CS_Idle;
    pSave->getNewsList()->clear();
    localMember = pMemberAddRequest->Member;
    *pMemberAddRequest = TeamRequestStatus();
    if ( gpOnline->getServices().sendTeamDetails( pTeamRequest, localUserID,
                                                  localMember.TeamID ) ) {
        state = CS_WaitJoinedTeam;
        return;
    }
    hideWaitPopup( false );
}

void GMClub::onJoinedTeamReply() {
    // FUN_007ad2f0 (case 3)
    if ( !pTeamRequest->bDone ) {
        return;
    }
    if ( !pTeamRequest->bSuccess ) {
        *pTeamRequest = TeamRequestStatus();
        hideWaitPopup( false );
        state = CS_Idle;
        return;
    }

    state = CS_Idle;
    localTeam = pTeamRequest->Team;
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    SetDriverClub( pSave->getDriver(), localTeam );
    pSave->getNewsList()->clear();
    DiscoverSpotRoad(
        gpScenaric->getSpotList().getSpotMap( localTeam.SpotHashcode ) );
    pSave->getAchievements()->notify( ACF_Collection, false );
    *pTeamRequest = TeamRequestStatus();
    startClubSession();
    pFlashPlayer->setVariableValue( "/:IsClub", 1 );

    const uint64_t currentSpot = GetCurrentSpotHashcode();
    sendNewIncomingMemberNews( localMember );

    // DAT_010d7118
    static char gClubMessage[0x40];
    if ( gpMngFlashLocalize != nullptr ) {
        gpMngFlashLocalize->setSysVar( "CLUB_NAME", localTeam.Name.c_str() );
        gpMngFlashLocalize->setDatabaseContext( 0xb );
        gpMngFlashLocalize->makeSentenceFromHashcode(
            gClubMessage, sizeof( gClubMessage ), kJoinedClubMessageHashcode );
        gpMngFlashLocalize->setDatabaseContext( 0 );
        gpMngFlashLocalize->clearAllSysVar();
    } else {
        const char *pMessage =
            gpDatabase->getStringByHashcode( 0xb, kJoinedClubMessageHashcode );
        strncpy( gClubMessage, ( pMessage != nullptr ) ? pMessage : "",
                 sizeof( gClubMessage ) - 1 );
    }
    pFlashPlayer->setVariableValue( "/:msg", gClubMessage );

    if ( currentSpot == localTeam.SpotHashcode ) {
        pFlashPlayer->showFrame( "cb_created_h",
                                 "/ss_menus/club_arrays/friends/msg", true );
        showClubDetails();
        resetMemberList();
        if ( gpOnline->getServices().sendTeamMemberEnum(
                 pMemberList, localUserID, localTeam.TeamID ) ) {
            state = CS_WaitMemberList;
            return;
        }
        hideWaitPopup( false );
        return;
    }

    hideWaitPopup( false );
    pFlashPlayer->showFrame( "cb_created_nh",
                             "/ss_menus/club_arrays/friends/msg", true );
    const SpotMap *pClubSpot =
        gpScenaric->getSpotList().getSpotMap( localTeam.SpotHashcode );
    if ( pClubSpot == nullptr ) {
        return;
    }
    gpScenaric->getObjective( 5 ).Type = "";
    AiRoadLocation location;
    ProjectOnRoad(
        Eigen::Vector4f( pClubSpot->X, pClubSpot->Y, pClubSpot->Z, 1.0f ),
        nullptr, nullptr, false, &location );
    const Eigen::Vector4f roadPosition = location.Frame.row( 3 ).transpose();
    ObjectiveMarker &objective = gpScenaric->getObjective( 1 );
    objective.Position = Eigen::Vector4f( roadPosition.x(), roadPosition.y(),
                                          roadPosition.z(), 1.0f );
    objective.Type = "finish";
}

void GMClub::refreshFriendsListFromNews() {
    // FUN_007aa500
    OTDU_LOG_DEBUG( "GMClub::RefreshFriendsListFromNews()\n" );
    if ( activeList == AL_Friends && state == CS_Idle ) {
        refreshFriendList( mngClub.getFriendsList().getAbsoluteSelectedIndex(),
                           true );
    }
}

bool GMClub::requestLocalMember() {
    // FUN_0087cd70 (inlined) / FUN_007abaf0
    if ( !gpOnline->getServices().sendTeamMemberDetails(
             pMemberRequest, localUserID, localUserID ) ) {
        return false;
    }
    showWaitPopup();
    state = CS_WaitLocalMember;
    return true;
}

void GMClub::refreshImInClubFromNews( const bool bInClub ) {
    // FUN_007abaf0
    OTDU_LOG_DEBUG( "GMClub::RefreshImInClubFromNews(%s)\n",
                    bInClub ? "true" : "false" );
    gpScenaric->setClubChallengeKind( 0 );
    if ( bInClub ) {
        if ( gpOnline->getServices().Team.IP != 0u ) {
            requestLocalMember();
        }
        return;
    }

    Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    deleteTeamInvitesOnLeavingClub( pDriver->TeamID );
    ClearDriverClub( pDriver );
    errorPopupHashcode = kExcludedPopupHashcode;
    bErrorPopupPending = true;
    hideWaitPopup( false );
    state = CS_Idle;
}

void GMClub::refreshClubDeletedFromNews() {
    // FUN_007ab990
    OTDU_LOG_DEBUG( "GMClub::RefreshClubDeletedFromNews()\n" );
    gpScenaric->setClubChallengeKind( 0 );
    Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    deleteTeamInvitesOnLeavingClub( pDriver->TeamID );
    ClearDriverClub( pDriver );
    errorPopupHashcode = kClubDeletedPopupHashcode;
    bErrorPopupPending = true;
    hideWaitPopup( false );
    state = CS_Idle;
}

void GMClub::refreshNewPresidentFromNews( const uint32_t presidentID ) {
    // FUN_007a8e80
    OTDU_LOG_DEBUG( "GMClub::RefreshNewPresidentFromNews(%u)\n", presidentID );
    if ( presidentID != localUserID ||
         localMember.Rights == edNetTeam::kRightsPresident ) {
        return;
    }
    localMember.Rights = edNetTeam::kRightsPresident;
    localMember.Field34 = 1;
    pFlashPlayer->setVariableValueNonLinked( "/:MemberStatus", "president" );
}

void GMClub::actuallyStartClubSession() {
    // FUN_007aac10
    OTDU_LOG_DEBUG( "GMClub::_ActuallyStartClubSession()\n" );
    const bool bInSession = gpCP2PGameService->isClubSessionActive() &&
                            gpCP2PGameService->isInSession();
    if ( localTeam.TeamID != 0u && !bInSession ) {
        showWaitPopup();
        gpCP2PGameService->setRemoteCarInstallAllowed( false );
        if ( setupInitialCreateOrJoin() ) {
            bSearchingSession = true;
        }
        return;
    }

    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex >= 0 ) {
        memberStates[localIndex] = MemberState();
        sendMemberState( -1 );
    }
    hideWaitPopup( false );
}

bool GMClub::setupInitialCreateOrJoin() {
    // FUN_007aa890
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    Driver *pDriver = pSave->getDriver();
    clubSession = edNetSessionFreeRide();
    clubSession.GameID = 0u;
    clubSession.HostAddress = edNetAddress();
    clubSession.ID = uint64_t( pDriver->ID );
    clubSession.Level = uint32_t( pSave->getAchievements()->getPlayerLevel() );
    clubSession.BBox[0] = kClubSessionBBoxMin;
    clubSession.BBox[1] = kClubSessionBBoxMin;
    clubSession.BBox[2] = kClubSessionBBoxMax;
    clubSession.BBox[3] = kClubSessionBBoxMax;
    clubSession.NumPlayers = 1u;
    clubSession.MaxPlayers = uint8_t( kClubSessionMaxPlayers );
    strncpy( clubSession.Protocol, kFreeRideProtocolName,
             edNetSessionFreeRide::kStringLength );
    snprintf( clubSession.Version, sizeof( clubSession.Version ), "CLUB_%u %s",
              localMember.TeamID, gpOnline->getFreeRideVersion() );
    clubSession.Version[edNetSessionFreeRide::kStringLength - 1] = '\0';

    sessionDeadline =
        GetTickCountMs() +
        uint32_t( gNetConfig.getInt( "P2PFR_TIMEOUT_INITIAL_CORJ" ) );

    clubExtraInfos = edNetCreateOrJoinExtraInfos();
    clubExtraInfos.LocalUserID = GetLocalUserID();
    clubExtraInfos.NatType = uint8_t( gpOnline->getNatType() );
    clubExtraInfos.ClientType = uint16_t( TestDrive::CRC::Protocol );
    clubExtraInfos.Language =
        uint8_t( TestDrive::StringToLocale( gpPlayerData->getLanguage() ) );
    clubExtraInfos.DBCarID =
        pSave->getGarage()->pCars[pDriver->CurrentCar].getCarConfigID();
    clubExtraInfos.Level =
        uint8_t( pSave->getAchievements()->getPlayerLevel() );
    clubExtraInfos.Reputation = uint8_t( uint32_t( pDriver->getReputation() ) );

    edNetGamespyKeys keys;
    BuildLocalGamespyKeys( keys );
    clubSession.setKeys( keys );

    return gpCP2PGameService->FreeRideMgr.createOrJoinClub(
        clubSession, clubExtraInfos,
        []( const uint8_t result, const edNetSessionFreeRide &session ) {
            // LAB_00868ab0
            if ( gpTestDriveInstance != nullptr &&
                 gpTestDriveInstance->getActiveGameMode() == GM_Club &&
                 gpActiveGameMode != nullptr ) {
                static_cast<GMClub *>( gpActiveGameMode )
                    ->onCreateOrJoinClub( result, session );
            }
        } );
}

void GMClub::onCreateOrJoinClub( const uint8_t result,
                                 const edNetSessionFreeRide &session ) {
    // FUN_007a9270
    if ( !bSearchingSession ) {
        return;
    }

    if ( result == edNetSessionMaster::COJ_Failed ) {
        OTDU_LOG_DEBUG( "GMClub::OnCreateOrJoinClub() => FAILED\n" );
        hideWaitPopup( false );
        bSearchingSession = false;
        retryCount++;
        if ( retryCount < kMaxSessionRetries ) {
            retryTime = GetTickCountMs() + kSessionRetryDelayMs;
        }
        return;
    }

    if ( result == edNetSessionMaster::COJ_Created ) {
        OTDU_LOG_DEBUG( "GMClub::OnCreateOrJoinClub() => CREATED gameID %u\n",
                        session.GameID );
        gpCP2PGameService->setGameID( session.GameID );
        clubSession.MaxPlayers = session.MaxPlayers;
        bSearchingSession = false;
        retryTime = 0u;
        retryCount = 0;
        hideWaitPopup( false );
        gpCP2PGameService->setMaxPlayers( session.MaxPlayers );
        gpCP2PGameService->changeSessionMode( CP2PGameService::SM_CreateP2P );
        gpCP2PGameService->setClubSessionActive( true );
        return;
    }

    OTDU_LOG_DEBUG( "GMClub::OnCreateOrJoinClub() => JOINED gameID %u\n",
                    session.GameID );
    gpCP2PGameService->setHostAddress( session.HostAddress );
    gpCP2PGameService->setGameID( session.GameID );
    clubSession.MaxPlayers = session.MaxPlayers;
    bSearchingSession = false;
    retryTime = 0u;
    retryCount = 0;
    // Port: the free ride host choice (relay aware) instead of retail's
    // private / public address pick, user decision 2026-11-21
    if ( !gpCP2PGameService->FreeRideMgr.setHostFromKeys( session ) ) {
        hideWaitPopup( false );
        retryTime = GetTickCountMs() + kSessionRetryDelayMs;
        return;
    }
    hideWaitPopup( false );
    gpCP2PGameService->setMaxPlayers( session.MaxPlayers );
    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_JoinP2P );
    gpCP2PGameService->setClubSessionActive( true );
}

void GMClub::actuallyRestartClubSession() {
    // FUN_007a9ed0
    OTDU_LOG_DEBUG( "GMClub::_ActuallyRestartClubSession()\n" );
    showWaitPopup();
    gpCP2PGameService->setClubSessionActive( false );
    startClubSession();
}

void GMClub::tickClubSessionTimers() {
    // FUN_007b2f00 (inlined)
    const uint32_t now = GetTickCountMs();
    if ( bSearchingSession && now > sessionDeadline ) {
        hideWaitPopup( false );
        bSearchingSession = false;
        retryCount++;
        if ( retryCount < kMaxSessionRetries ) {
            retryTime = now + kSessionRetryDelayMs;
        }
    }

    if ( retryTime != 0u && now > retryTime ) {
        retryTime = 0u;
        startClubSession();
    }
}

void GMClub::flushPendingRemoteCars() {
    // FUN_007b2030
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer == nullptr ||
             pPlayer->getCar().getState() != CP2PCar::S_Loading ) {
            continue;
        }
        gpFile->flushPendingAsync();
        pPlayer->getCar().installLoadedCar( i );
    }
}

void GMClub::cancelLobbySession() {
    // FUN_007b2090
    OTDU_LOG_DEBUG( "GMClub::CancelLobbySession()\n" );
    gpScenaric->setClubChallengeKind( 0 );
    pSelectedGame = nullptr;
    flushPendingRemoteCars();
    gpEdNetGamespyManager->deleteSessionMultiChallenge();
    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
    hideWaitPopup( false );
    state = CS_Idle;
    bRestartClubSession = true;
}

void GMClub::onPlayerJoined( const int32_t playerIndex ) {
    // FUN_007aa4c0
    if ( gpScenaric->getClubChallengeKind() != 0 ) {
        return;
    }
    OTDU_LOG_DEBUG( "GMClub::OnIncomingPlayer(%d)\n", playerIndex );
    sendLocalAvatar( playerIndex );
    sendMemberState( playerIndex );
}

void GMClub::onPlayerRemoving( const int32_t playerIndex ) {
    // FUN_007ad1f0
    releaseCineAvatarNetwork( playerIndex );
    if ( playerIndex < 0 || playerIndex >= CP2PGameService::kMaxPlayers ) {
        return;
    }
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    MemberState &removed = memberStates[playerIndex];
    if ( localIndex >= 0 && memberStates[localIndex].Game != 0u &&
         memberStates[localIndex].Game == removed.Game ) {
        if ( removed.Index == 1u ) {
            if ( IsJoiningClubGameState( state ) ) {
                return;
            }
            removed = MemberState();
            leaveInterGroup( true );
            return;
        }
        removed = MemberState();
        updateInterGroup( memberStates[localIndex].Game, true );
        updateGroupClassMask();
        return;
    }
    removed = MemberState();
}

bool GMClub::onGameModeAction( const int32_t senderIndex,
                               edStore &message,
                               edStore &reply ) {
    // FUN_007ac350
    if ( message.compareStreamCRC( edNetRPC::EAvatarConfig() ) == 0 ) {
        return onAvatarMessage( senderIndex, message );
    }
    if ( message.compareStreamCRC( edNetRPC::EMemberState() ) == 0 ) {
        return onMemberStateMessage( senderIndex, message );
    }
    if ( message.compareStreamCRC( edNetRPC::EExcludeMember() ) == 0 ) {
        if ( message.readUInteger() == localUserID ) {
            onExcludedOrDeleted( kExcludedPopupHashcode );
        }
        return true;
    }
    if ( message.compareStreamCRC( edNetRPC::EDeleteClub() ) == 0 ) {
        if ( message.readUInteger() == localTeam.TeamID ) {
            onExcludedOrDeleted( kClubDeletedPopupHashcode );
        }
        return true;
    }
    if ( message.compareStreamCRC( edNetRPC::ENamePresident() ) == 0 ) {
        const uint32_t teamID = message.readUInteger();
        const uint32_t userID = message.readUInteger();
        if ( teamID == localTeam.TeamID && userID == localMember.UserID ) {
            localMember.Field34 = 1;
            localMember.Rights = edNetTeam::kRightsPresident;
            pFlashPlayer->setVariableValueNonLinked( "/:MemberStatus",
                                                     "president" );
        }
        return false;
    }
    if ( message.compareStreamCRC( edNetRPC::ENameVicePresident() ) == 0 ) {
        const uint32_t teamID = message.readUInteger();
        const uint32_t userID = message.readUInteger();
        if ( teamID != localTeam.TeamID ) {
            return false;
        }
        if ( userID == localMember.UserID ) {
            localMember.Rights = edNetTeam::kRightsVicePresident;
            pFlashPlayer->setVariableValueNonLinked( "/:MemberStatus",
                                                     "vice-pres" );
        } else if ( ( localMember.Rights >> 1 ) & 1u ) {
            localMember.Rights = edNetTeam::kRightsMember;
            pFlashPlayer->setVariableValueNonLinked( "/:MemberStatus",
                                                     "member" );
        }
        return false;
    }
    if ( message.compareStreamCRC( edNetRPC::EMemberStateError() ) == 0 ) {
        const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
        if ( localIndex != senderIndex && localIndex != -1 ) {
            onMemberStateError( message );
        }
        return true;
    }
    if ( message.compareStreamCRC( edNetRPC::RFindJoinInterClub() ) == 0 ) {
        return onFindJoinInterClubRequest( senderIndex, message, reply );
    }
    if ( message.compareStreamCRC( edNetRPC::RCreateInterClub() ) == 0 ) {
        return onCreateInterClubRequest( senderIndex, message, reply );
    }
    if ( message.compareStreamCRC( edNetRPC::RJoinInterClub() ) == 0 ) {
        // Retail never sends it: its only builder FUN_007aa110 has no caller,
        // so the wire layout of its session record is unknown
        OTDU_UNIMPLEMENTED_ONCE; // TODO: CLUBS (r_join_inter_club receiver
                                 // 0x7ac8c4)
        return false;
    }
    return false;
}

void GMClub::onActionAnswer( const int32_t senderIndex,
                             const uint16_t requestCRC,
                             const bool bAcked,
                             edStore *pReply ) {
    // FUN_7b22a0
    if ( !bAcked ) {
        if ( requestCRC == edNetRPC::EInterClubInfo() &&
             gpScenaric->getClubChallengeKind() == 2 ) {
            showCannotJoinPopup();
            cancelLobbySession();
        }
        return;
    }
    if ( senderIndex == -1 || pReply == nullptr ) {
        return;
    }

    const uint16_t answerCRC = pReply->getStreamCRC();
    if ( answerCRC == edNetRPC::AJoinInterClub() ) {
        if ( pReply->readByte() < 3u ) {
            numJoinAcks++;
        }
        return;
    }
    if ( answerCRC == edNetRPC::AFindJoinInterClub() ) {
        if ( pReply->readByte() == 1u ) {
            numJoinAcks++;
        }
        return;
    }
    if ( answerCRC != edNetRPC::RInterClubInfo() ) {
        return;
    }
    P2PPlayer *pSender = gpCP2PGameService->getPlayer( senderIndex );
    if ( pSender == nullptr || !pSender->isActive() || pSender->isLocal() ) {
        return;
    }
    const uint8_t result = pReply->readByte();
    if ( result == 0u ) {
        showCannotJoinPopup();
        cancelLobbySession();
        return;
    }
    if ( result != 1u || pSelectedGame == nullptr ) {
        return;
    }
    ClubChallengeContext &context = gpOnline->getClubChallengeContext();
    ClubGameEntry &game = const_cast<ClubGameEntry &>( *pSelectedGame );
    for ( int32_t i = 0; i < ClubChallengeContext::kMaxGroupUsers; i++ ) {
        const uint32_t userID = pReply->readUInteger();
        game.UserIDs[i] = userID;
        context.HostSideUserIDs[i] = userID;
    }
    hideWaitPopup( false );
    state = CS_TeleportToGame;
}

void GMClub::showCannotJoinPopup() {
    // FUN_7b22a0 (inlined)
    TestDrive::DisplayModalPrompt( false, kSessionFullHashcode, 0, nullptr,
                                   this, nullptr, PID_ServerError,
                                   "_Cannot join session,Session full", true,
                                   false, MPT_Warning, gpFlashMessageBox );
}

void GMClub::onSessionLost( const uint32_t gameID, const int32_t reason ) {
    // FUN_007b21e0
    (void)reason;
    if ( state == CS_WaitPlayers && gameID == gpCP2PGameService->getGameID() ) {
        OTDU_LOG_DEBUG( "GMClub::OnSessionLost(%u) while joining\n", gameID );
        if ( bQuickJoin ) {
            pFlashPlayer->showFrame( "no_game", "/ss_menus", true );
            pFlashPlayer->setVariableValue(
                "/:msg",
                gpDatabase->getStringByHashcode( 0, kNoGameHashcode ) );
        }
        cancelLobbySession();
        return;
    }
    endClubSession();
    bRestartClubSession = true;
}

void GMClub::onBecameGameMaster() {
    // FUN_7a8050
    gameMasterTime = GetTickCountMs() + kGameMasterDelayMs;
}

void GMClub::sendMemberState( const int32_t targetIndex ) {
    // FUN_007aa280
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == -1 || localIndex == targetIndex ) {
        return;
    }

    const MemberState &local = memberStates[localIndex];
    edStore message;
    message.updateCRC( edNetRPC::EMemberState() );
    message.writeInteger( int32_t( local.Game ) );
    message.writeInteger( int32_t( local.Index ) );
    message.writeInteger( int32_t( local.Spot ) );
    message.writeByte( local.bHost ? 1u : 0u );
    message.writeByte( local.bLock ? 1u : 0u );
    message.writeUShort( local.ClassMask );
    if ( targetIndex != -1 ) {
        gpCP2PGameService->sendActionToPlayer( targetIndex, message );
    } else {
        gpCP2PGameService->sendActionToOthers( message );
    }
}

bool GMClub::onMemberStateMessage( const int32_t senderIndex,
                                   edStore &message ) {
    // FUN_007ac350
    pFlashPlayer->setVariableValue( "/:CompeteChange", 0 );
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == senderIndex || localIndex == -1 || senderIndex < 0 ||
         senderIndex >= CP2PGameService::kMaxPlayers ) {
        return true;
    }

    MemberState &sender = memberStates[senderIndex];
    sender.Game = message.readUInteger();
    const uint32_t index = message.readUInteger();
    sender.Spot = message.readUInteger();
    sender.bHost = message.readByte() == 1u;
    sender.bLock = message.readByte() == 1u;
    sender.ClassMask = message.readUShort();
    P2PPlayer *pSender = gpCP2PGameService->getPlayer( senderIndex );
    OTDU_LOG_DEBUG( "GMClub::OnMessage(player: %u (%s), msg: "
                    "CRC_E_MEMBER_STATE => gp=%d idx=%d spot=%d host=%d "
                    "lock=%d)\n",
                    uint32_t( senderIndex ),
                    ( pSender != nullptr ) ? pSender->getName() : "",
                    sender.Game, index, sender.Spot, sender.bHost ? 1 : 0,
                    sender.bLock ? 1 : 0 );

    const MemberState &local = memberStates[localIndex];
    if ( local.Game == 0u || sender.Game != local.Game ) {
        if ( index > 0u ) {
            sender.Index = index;
            return true;
        }
        sender = MemberState();
        if ( local.Game != 0u ) {
            updateInterGroup( local.Game, true );
            updateGroupClassMask();
        }
        return true;
    }

    if ( index == sender.Index && index == 1u ) {
        pFlashPlayer->setVariableValue( "/:Compete", sender.bLock ? 2 : 1 );
        return true;
    }

    if ( index > 0u ) {
        if ( findFreeGroupSlot( local.Game ) == index ) {
            updateGroupClassMask();
            sender.Index = index;
            updateInterGroup( local.Game, true );
            return true;
        }
        sender = MemberState();
        if ( local.Index == 1u ) {
            edStore error;
            error.updateCRC( edNetRPC::EMemberStateError() );
            error.writeInteger( senderIndex );
            gpCP2PGameService->sendActionToOthers( error );
            updateInterGroup( local.Game, true );
            sendMemberState( -1 );
            updateGroupClassMask();
        }
        return true;
    }

    sender.bLock = false;
    sender.bHost = false;
    if ( sender.Index == 1u ) {
        sender = MemberState();
        leaveInterGroup( true );
        return true;
    }
    sender = MemberState();
    updateInterGroup( local.Game, true );
    updateGroupClassMask();
    return true;
}

void GMClub::onExcludedOrDeleted( const uint64_t popupHashcode ) {
    // FUN_007ac350 (e_exclude_member / e_delete_club)
    Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    deleteTeamInvitesOnLeavingClub( pDriver->TeamID );
    localTeam.TeamID = 0u;
    localMember.UserID = 0u;
    localMember.TeamID = 0u;
    ClearDriverClub( pDriver );
    errorPopupHashcode = popupHashcode;
    bErrorPopupPending = true;
    hideWaitPopup( false );
    state = CS_Idle;
}

void GMClub::sendLocalAvatar( const int32_t targetIndex ) {
    // FUN_007aa3e0
    if ( gpCP2PGameService->getLocalPlayerIndex() == targetIndex ) {
        return;
    }
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    if ( !pSave->getDriver()->isValid() ) {
        return;
    }

    edStore message;
    message.updateCRC( edNetRPC::EAvatarConfig() );
    pSave->getAvatar()->Config.serializePacked( message );
    if ( targetIndex != -1 ) {
        gpCP2PGameService->sendActionToPlayer( targetIndex, message );
    } else {
        gpCP2PGameService->sendActionToOthers( message );
    }
}

bool GMClub::onAvatarMessage( const int32_t senderIndex, edStore &message ) {
    // FUN_007ac350 (avatarconfig)
    if ( senderIndex >= CinResCollection::kNumNetworkAvatars ) {
        return true;
    }
    P2PPlayer *pSender = gpCP2PGameService->getPlayer( senderIndex );
    OTDU_LOG_DEBUG( "GMClub::OnMessage(player: %u (%s), msg: CRC_AVATAR)\n",
                    uint32_t( senderIndex ),
                    ( pSender != nullptr ) ? pSender->getName() : "" );

    AvatarConfiguration config;
    config.deserializePacked( message );
    EntityAvatar *pAvatar = gpScenaric->getAvatarManager().allocateAvatar(
        uint64_t( int64_t( senderIndex ) ), kNetworkAvatarType );
    if ( pAvatar != nullptr ) {
        pAvatar->installConfiguration( &config, 0, true, false );
        pAvatar->setFlags( pAvatar->getFlags() | kEntityFlagNetworkAvatar );
    }
    for ( EntityCinematic *pCinematic : { pCinematicIntroI, pCinematicLoop } ) {
        if ( pCinematic != nullptr ) {
            pCinematic->getCinResCollection().seatNetworkAvatar( senderIndex,
                                                                 pAvatar );
        }
    }
    return true;
}

void GMClub::releaseCineAvatarNetwork( const int32_t playerIndex ) {
    // FUN_007aada0
    OTDU_LOG_DEBUG( "GMClub::ReleaseCineAvatarNetwork(%d)\n", playerIndex );
    EntityAvatar *pAvatar = nullptr;
    if ( pCinematicIntroI != nullptr ) {
        pAvatar = pCinematicIntroI->getCinResCollection().getNetworkAvatar(
            playerIndex );
    } else if ( pCinematicLoop != nullptr ) {
        pAvatar = pCinematicLoop->getCinResCollection().getNetworkAvatar(
            playerIndex );
    }
    for ( EntityCinematic *pCinematic : { pCinematicIntroI, pCinematicLoop } ) {
        if ( pCinematic != nullptr ) {
            pCinematic->getCinResCollection().setNetworkAvatar( playerIndex,
                                                                nullptr );
        }
    }
    if ( pAvatar == nullptr ) {
        return;
    }

    pAvatar->setFlags( pAvatar->getFlags() & ~kEntityFlagNetworkAvatar );
    static_cast<Animation *>( pAvatar->getAnimation() )->resetChannel( 0 );
    pAvatar->setCineInterface( nullptr ); // +0x1c34 [?]
    gpScenaric->getAvatarManager().releaseAvatar( pAvatar );
}

void GMClub::removeCreationCost() {
    // FUN_007aa710
    OTDU_LOG_DEBUG( "GMClub::_RemoveCreationCost()\n" );
    const int32_t price = GetCreationCost();
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    Driver *pDriver = pSave->getDriver();
    if ( pDriver->getMoney() < uint32_t( price ) ) {
        return;
    }

    pSave->getExtraChallenges()->addCounter( CounterIndex( 0xf0fc ), price );
    pDriver->setPendingMoneyOperation( pDriver->getPendingMoneyOperation() -
                                       price );
    pDriver->startMoneyAnimation();
    gpPlayerData->requestSave( 2 );
}

void GMClub::startClubSession() {
    // FUN_007a8030
    OTDU_LOG_DEBUG( "GMClub::StartClubSession()\n" );
    bClubRefreshPending = true;
}

void GMClub::onMemberListReply() {
    // FUN_007ad2f0 (case 4)
    if ( !pMemberList->bDone ) {
        return;
    }

    if ( pMemberList->bSuccess ) {
        deleteMembersTeamInvites();
        pFlashPlayer->setVariableValue( "/:ClubMembers", getNumMembers() );
        hideWaitPopup( false );
        mngClub.getMembersList().resetLines();
        state = CS_Idle;
        return;
    }

    hideWaitPopup( false );
    state = CS_Idle;
}

void GMClub::deleteMembersTeamInvites() {
    // FUN_007ab5e0
    OTDU_LOG_DEBUG( "GMClub::_DeleteMembersTeamInvites()\n" );
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    for ( const edNetTeam::TeamMemberDetails &member : pMemberList->Members ) {
        SavedNewsList *pNews = pSave->getNewsList();
        const int32_t newsIndex = pNews->findNews( member.UserID );
        const int32_t inviteIndex = pNews->findTeamInvite( member.UserID );
        if ( inviteIndex >= 0 ) {
            pNews->removeTeamInvite( inviteIndex );

            SavedMailbox *pMailbox = pSave->getMailbox();
            const int32_t numMessages = pMailbox->getNumVisibleMessages();
            for ( int32_t i = 0; i < numMessages; i++ ) {
                MailMessage *pMessage = pMailbox->getVisibleMessage( i );
                if ( pMessage->Kind == 6 && pMessage->Category == 6 &&
                     pMessage->Param0 == member.UserID ) {
                    pMessage->bFlagged = true;
                }
            }
        }
        if ( newsIndex >= 0 ) {
            pNews->removeNews( newsIndex );
        }
    }
}

void GMClub::refreshMemberList() {
    // FUN_007a9a50
    OTDU_LOG_DEBUG( "GMClub::RefreshMemberList()\n" );
    if ( gpOnline->getServices().sendTeamMemberEnum( pMemberList, localUserID,
                                                     localTeam.TeamID ) ) {
        showWaitPopup();
        state = CS_WaitMemberList;
        return;
    }
    hideWaitPopup( false );
}

void GMClub::onAskMatch() {
    // FUN_007b0260 ("askh")
    pFlashPlayer->showFrame( ( localTeam.TeamID == 0u ) ? "join_match"
                                                        : "invite_match",
                             "/ss_menus/club_arrays/friends/msg", true );
}

void GMClub::onFriendClubRequested() {
    // FUN_007b0260 ("cbda")
    const int32_t index = mngClub.getFriendsList().getAbsoluteSelectedIndex();
    if ( !bFriendListRequested || !isFriendEntrySelectable( index, true ) ) {
        return;
    }

    const edNetTeam::FriendTeam *pFriend = getFriendTeam( index );
    const uint32_t teamID = pFriend->Team.TeamID;
    if ( teamID == 0u ) {
        *pFriendClubMembers = TeamRequestStatus();
        mngClub.showFriendClubInfos();
        return;
    }
    if ( gpOnline->getServices().sendTeamMemberEnum(
             pFriendClubMembers, pFriend->UserID, teamID ) ) {
        showWaitPopup();
        state = CS_WaitFriendClubMembers;
    }
}

void GMClub::onFriendClubMembersReply() {
    // FUN_007ad2f0 (case 0x1b)
    if ( !pFriendClubMembers->bDone ) {
        return;
    }
    hideWaitPopup( false );
    pFlashPlayer->showFrame( "club_infos_ok", "/ss_menus", true );
    mngClub.showFriendClubInfos();
    bFriendListRequested = false;
    state = CS_Idle;
}

void GMClub::onShowGameDetails() {
    // FUN_007b0260 ("chda")
    if ( activeList == AL_MemberGames ) {
        const int32_t index =
            mngClub.getMemberGamesList().getAbsoluteSelectedIndex();
        if ( index >= 0 && index < getNumMembers() ) {
            pSelectedGame =
                findGameByNickname( getMember( index ).Nickname.c_str() );
            if ( pSelectedGame != nullptr ) {
                mngClub.showGameDetails( *pSelectedGame );
                pSelectedGame = nullptr;
            } else {
                OTDU_LOG_DEBUG( "\n**GMClub::FlashMessage('chda')=> INVALID "
                                "GAME ENTRY!\n" );
                refreshGameList();
            }
        }
    } else {
        const int32_t index =
            mngClub.getInterGamesList().getAbsoluteSelectedIndex();
        if ( index >= 0 ) {
            pSelectedGame = getJoinableGame( index );
            if ( pSelectedGame != nullptr ) {
                mngClub.showGameDetails( *pSelectedGame );
                pSelectedGame = nullptr;
            }
        }
    }
    pFlashPlayer->showFrame( "challenge_datas_ok", "/ss_menus", true );
}

void GMClub::onGameLineValidated() {
    // FUN_007b0260 ("evli")
    const int32_t index =
        mngClub.getMemberGamesList().getAbsoluteSelectedIndex();
    if ( index < 0 || index >= getNumMembers() ) {
        return;
    }
    pSelectedGame = findGameByNickname( getMember( index ).Nickname.c_str() );
    if ( pSelectedGame != nullptr ) {
        pFlashPlayer->showFrame( "join_game", "/ss_menus/club_arrays/games/msg",
                                 true );
        return;
    }
    OTDU_LOG_DEBUG( "\n**GMClub::FlashMessage('evli')=> INVALID GAME "
                    "ENTRY!\n" );
    pFlashPlayer->showFrame( "no_more_game", "/ss_menus/club_arrays/games/msg",
                             true );
    refreshGameList();
}

void GMClub::onBackSound() {
    // FUN_007b0260 ("sndp:back")
    FlashListClubInterGames &interGames = mngClub.getInterGamesList();
    if ( interGames.isOpened() ) {
        interGames.open();
    }
    activeList = AL_None;
    bShowSpotCircle = false;
}

void GMClub::refreshGameList() {
    // FUN_007a9900
    if ( state == CS_WaitGameMembers || state == CS_WaitIntraSearch ||
         state == CS_IntraResults || state == 0x1c || state == 0x1d ) {
        return;
    }
    OTDU_LOG_DEBUG( "GMClub::RefreshGameList()\n" );
    if ( gpOnline->getServices().sendTeamMemberEnum( pMemberList, localUserID,
                                                     localTeam.TeamID ) ) {
        bInterGroup = false;
        showWaitPopup();
        state = CS_WaitGameMembers;
        return;
    }
    hideWaitPopup( false );
}

bool GMClub::searchIntraGames() {
    // FUN_007a9870
    return gpEdNetGamespyManager->enumerateSessionsMultiIntraclub(
        gpPlayerData->getLoadedSave()->getDriver()->TeamID, kMaxGameResults );
}

void GMClub::startQosLookup() {
    // FUN_007a7d20
    OTDU_LOG_DEBUG( "GMClub::_StartQosLookup()\n" );
    numGames = 0;
}

void GMClub::computeGames( const bool bInterClub ) {
    // FUN_007a89a0 (_ComputeGamesAndMembers) / FUN_007a8770
    // (_ComputeQosInterClub)
    OTDU_LOG_DEBUG( "GMClub::%s()\n", bInterClub ? "_ComputeQosInterClub"
                                                 : "_ComputeGamesAndMembers" );
    numGames = 0;
    const std::vector<edNetSessionMaster::SearchReply::Row> &rows =
        gpEdNetGamespyManager->getSessionResults();
    const int32_t numRows =
        std::min( int32_t( rows.size() ), int32_t( kMaxGameResults ) );
    for ( int32_t i = 0; i < numRows && numGames < kMaxGames; i++ ) {
        const edNetSessionMaster::SearchReply::Row &row = rows[i];
        const edNetSessionTDU &session = row.Session;
        if ( session.GameID == 0u || session.NumPlayers >= session.MaxPlayers ||
             !session.HostAddress.isValid() ) {
            continue;
        }
        if ( bInterClub && session.ClubReservation != 0 ) {
            continue;
        }

        GameEntry &entry = games[numGames];
        entry = GameEntry();
        entry.ResultIndex = i;
        entry.Session = session;
        entry.MaxPlayers = session.MaxPlayers;
        entry.SpotHashcode = session.SpotHashcode;
        entry.GameType = session.Theme;
        entry.bIntraClub = !bInterClub;
        entry.NumPlayers = uint32_t(
            std::min( row.Members.size(), size_t( GameEntry::kMaxPlayers ) ) );
        for ( uint32_t j = 0; j < entry.NumPlayers; j++ ) {
            strncpy( entry.PlayerNames[j], row.Members[j].c_str(),
                     sizeof( entry.PlayerNames[j] ) - 1 );
        }
        if ( bInterClub ) {
            strncpy( entry.Name, session.HostName, sizeof( entry.Name ) - 1 );
            entry.OwnerClubID = session.ClubID;
        }

        const SpotMap *pSpot =
            gpScenaric->getSpotList().getSpotMap( session.SpotHashcode );
        if ( pSpot == nullptr ) {
            entry.NumPlayers = 0u;
        } else {
            const char *pName =
                gpDatabase->getStringByHashcode( 7, pSpot->NameHashcode );
            entry.pSpotName = ( pName != nullptr ) ? pName : "----";
        }
        numGames++;
    }
}

void GMClub::onGameMembersReply() {
    // FUN_007ad2f0 (case 0x18)
    if ( !pMemberList->bDone ) {
        return;
    }
    if ( !pMemberList->bSuccess ) {
        hideWaitPopup( false );
        state = CS_Idle;
        return;
    }

    state = CS_Idle;
    pFlashPlayer->setVariableValue( "/:nb_members", getNumMembers() );
    if ( searchIntraGames() ) {
        state = CS_WaitIntraSearch;
        return;
    }
    hideWaitPopup( false );
    state = CS_Idle;
}

void GMClub::onIntraSearchProgress() {
    // FUN_007ad2f0 (case 0x19)
    const int32_t progress = gpEdNetGamespyManager->getSessionProgress();
    if ( progress == edNetGamespyManager::SPR_Enumerated ) {
        gpEdNetGamespyManager->resetSessionProgress();
        startQosLookup();
        state = CS_IntraResults;
    } else if ( progress == edNetGamespyManager::SPR_Failed ) {
        gpEdNetGamespyManager->resetSessionProgress();
        hideWaitPopup( false );
        state = CS_Idle;
    }
}

void GMClub::onIntraResults() {
    // FUN_007ad2f0 (case 0x1a)
    hideWaitPopup( false );
    state = CS_Idle;
    computeGames( false );
    OTDU_LOG_DEBUG( "GMClub: %d intra-club game(s) listed (%zu search row(s), "
                    "club %u)\n",
                    numGames, gpEdNetGamespyManager->getSessionResults().size(),
                    gpPlayerData->getLoadedSave()->getDriver()->TeamID );
    if ( bInvitedGame ) {
        bInvitedGame = false;
        static constexpr const char *kGamesMessagePath =
            "/ss_menus/club_arrays/games/msg";
        if ( pSelectedGame->UserIDs[0] != pendingGameID ) {
            pFlashPlayer->showFrame( "no_more_game", kGamesMessagePath, true );
        } else if ( pSelectedGame->NumPlayers < pSelectedGame->MaxPlayers ) {
            pFlashPlayer->showFrame( "join_game", kGamesMessagePath, true );
            pendingGameID = 0u;
            return;
        } else {
            pFlashPlayer->showFrame( "no_more_place", kGamesMessagePath, true );
        }
        mngClub.onMemberGamesLoaded();
        pendingGameID = 0u;
        return;
    }
    mngClub.onMemberGamesLoaded();
}

uint32_t GMClub::findFreeInterGroup() const {
    // FUN_007a7b40
    uint32_t counts[kMaxInterGroups + 1] = {};
    for ( const MemberState &member : memberStates ) {
        if ( member.Game == 0u || member.Game > kMaxInterGroups ) {
            continue;
        }
        if ( member.bLock ) {
            counts[member.Game] = kMaxGroupMembers;
        } else {
            counts[member.Game]++;
        }
    }
    for ( uint32_t group = 1u; group <= kMaxInterGroups; group++ ) {
        if ( counts[group] < kMaxGroupMembers ) {
            return group;
        }
    }
    return 0u;
}

uint32_t GMClub::findFreeGroupSlot( const uint32_t group ) const {
    // FUN_007a7ac0
    bool bTaken[kMaxGroupMembers] = {};
    for ( const MemberState &member : memberStates ) {
        if ( member.Game == group && member.Index > 0u &&
             member.Index <= kMaxGroupMembers ) {
            bTaken[member.Index - 1u] = true;
        }
    }
    for ( uint32_t slot = 0u; slot < kMaxGroupMembers; slot++ ) {
        if ( !bTaken[slot] ) {
            return slot + 1u;
        }
    }
    return 0u;
}

void GMClub::updateGroupClassMask() {
    // FUN_007a83c0
    groupClassMask = 0xffff;
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == -1 ) {
        state = CS_Idle;
        return;
    }
    const uint32_t group = memberStates[localIndex].Game;
    if ( group == 0u ) {
        return;
    }
    for ( const MemberState &member : memberStates ) {
        if ( member.Game == group ) {
            groupClassMask &= member.ClassMask;
        }
    }
}

void GMClub::updateInterGroup( const uint32_t group, const bool /*bRefresh*/ ) {
    // FUN_007abea0
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex < 0 ) {
        return;
    }
    const MemberState &local = memberStates[localIndex];
    pFlashPlayer->setVariableValue( "/:Entry", int32_t( local.Index ) );

    bool bSlotUsed[kMaxGroupMembers] = {};
    int32_t numMembers = 0;
    char path[64];
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        const MemberState &member = memberStates[i];
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( group == 0u || member.Game != group || pPlayer == nullptr ||
             !pPlayer->isActive() ) {
            continue;
        }
        numMembers++;
        if ( member.Index == 0u || member.Index > kMaxGroupMembers ) {
            continue;
        }
        bSlotUsed[member.Index - 1u] = true;
        snprintf( path, sizeof( path ), "/:Entry%u", member.Index );
        pFlashPlayer->setVariableValue( path, 1 );
        // Retail links the player name (FUN_004437f0)
        snprintf( path, sizeof( path ), "/:Challenger%u", member.Index );
        pFlashPlayer->setVariableValueNonLinked( path, pPlayer->getName() );
        snprintf( path, sizeof( path ), "/ss_menus/ssm_inter/line%u/:member",
                  member.Index );
        pFlashPlayer->setVariableValueNonLinked( path, pPlayer->getName() );
    }

    for ( uint32_t slot = 1u; slot <= kMaxGroupMembers; slot++ ) {
        if ( bSlotUsed[slot - 1u] ) {
            continue;
        }
        snprintf( path, sizeof( path ), "/:Entry%u", slot );
        pFlashPlayer->setVariableValue( path, 0 );
        snprintf( path, sizeof( path ), "/:Challenger%u", slot );
        pFlashPlayer->setVariableValueNonLinked( path, "" );
    }

    const bool bCompete = numMembers >= 2;
    if ( !bCompete || pFlashPlayer->getVariableAsInt( "/:Compete" ) != 1 ) {
        pFlashPlayer->setVariableValue( "/:Compete", bCompete ? 1 : 0 );
        pFlashPlayer->setVariableValue( "/:CompeteChange", 1 );
    }

    if ( !bSlotUsed[0] && group > 0u && local.Game == group &&
         !IsJoiningClubGameState( state ) ) {
        leaveInterGroup( true );
    }
}

void GMClub::joinInterGroup() {
    // FUN_007ac2c0
    OTDU_LOG_DEBUG( "GMClub::_JoinInterGroup()\n" );
    bInterGroup = true;
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == -1 ) {
        state = CS_Idle;
        return;
    }
    const uint32_t group = findFreeInterGroup();
    MemberState &local = memberStates[localIndex];
    local = MemberState();
    local.Game = group;
    local.Index = findFreeGroupSlot( group );
    local.ClassMask = garageClassMask;
    sendMemberState( -1 );
    updateInterGroup( group, false );
}

void GMClub::leaveInterGroup( const bool bHostQuit ) {
    // FUN_007abcb0
    OTDU_LOG_DEBUG( "GMClub::_LeaveInterGroup()\n" );
    bInterGroup = false;
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == -1 ) {
        state = CS_Idle;
        return;
    }
    MemberState &local = memberStates[localIndex];
    local.Index = 0u;
    sendMemberState( -1 );
    local = MemberState();
    gpScenaric->setClubChallengeKind( 0 );
    updateInterGroup( kNoInterGroup, false );
    if ( bHostQuit ) {
        TestDrive::DisplayModalPrompt(
            false, kHostQuitHashcode, 0, nullptr, this, nullptr, PID_HostQuit,
            "_Host has quit", true, false, MPT_Warning, gpFlashMessageBox );
    }
}

void GMClub::computeGarageClassMask() {
    // FUN_007b2900 (inlined)
    garageClassMask = 0u;
    const DBEntryList &carDatabase = gpDatabase->getGameDB().Databases[1];
    Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
    for ( int32_t slot = 0; slot < Garage::kNumCarSlots; slot++ ) {
        GarageSlot &car = pGarage->pCars[slot];
        if ( !car.isValid() || car.state == CarDesc::eState::CDS_PutOnEbay ) {
            continue;
        }
        const DBEntryCarPhysicsData *pEntry =
            gpDatabase->getCarDBEntry( int32_t( car.getCarConfigID() ) );
        if ( pEntry == nullptr ) {
            continue;
        }
        const uint64_t groupHashcode =
            carDatabase.getHashcodeForString( pEntry->CarGroup.pAsString );
        int32_t classIndex = -1;
        for ( int32_t i = 0; i < 7; i++ ) {
            if ( groupHashcode == kGameParameterCarCategoryOptions[i] ) {
                classIndex = i;
                break;
            }
        }
        if ( classIndex == -1 ) {
            for ( int32_t i = 0; i < 2; i++ ) {
                if ( groupHashcode == kGameParameterBikeCategoryOptions[i] ) {
                    classIndex = i + 8;
                    break;
                }
            }
        }
        if ( classIndex != -1 ) {
            garageClassMask |= uint16_t( 1u << classIndex );
        }
    }
}

void GMClub::onMemberStateError( edStore &message ) {
    // FUN_007ac350 (gmclub::memberstate_error)
    const int32_t member = message.readInteger();
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == -1 || memberStates[localIndex].Game == 0u ||
         member < 0 || member >= CP2PGameService::kMaxPlayers ) {
        return;
    }
    memberStates[member] = MemberState();
    if ( member == localIndex ) {
        leaveInterGroup( false );
        return;
    }
    updateInterGroup( memberStates[localIndex].Game, true );
    updateGroupClassMask();
}

void GMClub::setClubChallengeContext( const bool bHostSide,
                                      const bool bCreate ) {
    // FUN_007a80b0
    OTDU_LOG_DEBUG( "GMClub::_SetInterClubLobbyInfo(%s, %s)\n",
                    bHostSide ? "true" : "false", bCreate ? "true" : "false" );
    ClubChallengeContext &context = gpOnline->getClubChallengeContext();
    std::fill( std::begin( context.HostSideUserIDs ),
               std::end( context.HostSideUserIDs ), 0u );
    std::fill( std::begin( context.JoinSideUserIDs ),
               std::end( context.JoinSideUserIDs ), 0u );
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex < 0 ) {
        return;
    }
    const uint32_t group = memberStates[localIndex].Game;
    if ( group == 0u ) {
        return;
    }

    context.GroupClassMask = groupClassMask;
    context.bInterGameCreated = false;
    context.bClubHost = bCreate && bHostSide;
    context.bHostSide = bHostSide;
    context.TeamLevel = localTeam.Level;
    context.TeamField60 = localTeam.Field60;
    context.Group = group;

    auto fillGroupUserIDs = [&]( uint32_t *pOutUserIDs ) {
        int32_t numUserIDs = 0;
        for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers &&
                             numUserIDs < ClubChallengeContext::kMaxGroupUsers;
              i++ ) {
            if ( memberStates[i].Game != group ) {
                continue;
            }
            P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
            pOutUserIDs[numUserIDs++] =
                ( pPlayer != nullptr ) ? pPlayer->getUserID() : 0u;
        }
    };

    if ( bHostSide ) {
        fillGroupUserIDs( context.HostSideUserIDs );
        memset( context.OpponentClubName, 0,
                sizeof( context.OpponentClubName ) );
        context.OpponentClubID = 0u;
        return;
    }

    context.OpponentClubID = pSelectedGame->OwnerClubID;
    strncpy( context.OpponentClubName, pSelectedGame->Name,
             sizeof( context.OpponentClubName ) - 1 );
    const uint32_t numUserIDs =
        std::min( pSelectedGame->NumPlayers,
                  uint32_t( ClubChallengeContext::kMaxGroupUsers ) );
    for ( uint32_t i = 0; i < numUserIDs; i++ ) {
        context.HostSideUserIDs[i] = pSelectedGame->UserIDs[i];
    }
    fillGroupUserIDs( context.JoinSideUserIDs );
}

void GMClub::requestRestartClubSession() {
    // FUN_007a8010
    OTDU_LOG_DEBUG( "GMClub::RestartClubSession()\n" );
    bRestartClubSession = true;
}

int32_t GMClub::countGroupMembers( const uint32_t group ) const {
    // FUN_007a7a90
    int32_t numMembers = 0;
    for ( const MemberState &member : memberStates ) {
        if ( member.Game == group ) {
            numMembers++;
        }
    }
    return numMembers;
}

void GMClub::onHostClubGameRequested( const bool bInterClub ) {
    // FUN_007b0260 ("cbhs" / "cbhm" after the map viewer)
    if ( bInterClub ) {
        setClubChallengeContext( true, true );
    }
    pSpotTarget = const_cast<SpotMap *>( gpMngMapViewer->getSelectedSpot() );
    gpScenaric->setClubChallengeKind( bInterClub ? 2 : 1 );
    if ( !bInterClub ) {
        gpOnline->getClubChallengeContext().bClubHost = true;
    }
    EntityCinematic *pLoop = ( gpActiveGMScene != nullptr )
                                 ? gpActiveGMScene->getCinematicLoop()
                                 : nullptr;
    if ( pLoop != nullptr ) {
        pLoop->stop( true );
    }
    hideWaitPopup( false );
    state = CS_TeleportToGame;
}

void GMClub::teleportToGame() {
    // FUN_007ad2f0 (case 0x1c)
    if ( pSpotTarget == nullptr ) {
        gpScenaric->setClubChallengeKind( 0 );
        state = CS_Idle;
        return;
    }

    EntityCinematic *pLoop = ( gpActiveGMScene != nullptr )
                                 ? gpActiveGMScene->getCinematicLoop()
                                 : nullptr;
    if ( pLoop != nullptr ) {
        pLoop->stop( true );
    }

    Eigen::Vector4f position( pSpotTarget->X, pSpotTarget->Y, pSpotTarget->Z,
                              1.0f );
    if ( gpWorld->isAreaStreamingEnabled() ) {
        gpWorld->setStreamingPositionPtr( nullptr );
        if ( gpWorldStreaming->isStreamingActive() ) {
            gpWorldStreaming->setStreamCenter( nullptr );
        }
    }
    gpWorld->setStreamingPosition( &position );
    if ( gpWorldStreaming->isStreamingActive() ) {
        gpWorldStreaming->setStreamCenter( nullptr );
        gpWorldStreaming->setStreamCenterPosition( position );
        gpWorldStreaming->updateStreaming();
    }

    StreamingManager *pStreaming = gpWorld->getStreamingManager();
    pStreaming->sectorManager.bNeedStreamUpdate = true;
    pStreaming->sectorManager.bDrawSector = false;
    pStreaming->sectorManager.bStreamSector = true;
    gpWorldStreaming->updateStreaming();

    PlaceLocalCarOnRoad( position );

    gpScenaric->setCurrentSpotIndex(
        gpScenaric->getSpotList().getSpotMapIndex( pSpotTarget->Hashcode ) );
    setTransitionFlags( 0x32 );
    setTransitionTime( 8.0f ); // DAT_00f41ac4
    LaunchSpotLevel( pSpotTarget, true );
    state = CS_WaitSpotLaunch;
    gpCP2PGameService->setKeepAliveTolerance(
        gNetConfig.getInt( "P2P_INITIALTIMEOUT" ) );
}

void GMClub::onJoinIntraGameRequested() {
    // FUN_007b0260 ("cbjs")
    mngClub.getMemberGamesList().setInputEnabled( true );
    if ( pSelectedGame == nullptr ) {
        return;
    }
    if ( pSelectedGame->NumPlayers >= pSelectedGame->MaxPlayers ) {
        TestDrive::DisplayModalPrompt( false, kSessionFullHashcode, 0, nullptr,
                                       this, nullptr, PID_ServerError, nullptr,
                                       true, false, MPT_Warning,
                                       gpFlashMessageBox );
        state = CS_Idle;
        return;
    }

    const edNetSessionTDU &session = pSelectedGame->Session;
    if ( !IsCarAllowedInSession( GetLobbyCurrentCar(), session ) ) {
        const int32_t carIndex = FindGarageCarForSession( session );
        if ( carIndex < 0 ) {
            TestDrive::DisplayModalPrompt(
                false, kNoAllowedCarHashcode, 0, nullptr, this, nullptr,
                PID_ServerError, nullptr, true, false, MPT_Warning,
                gpFlashMessageBox );
            state = CS_Idle;
            pSelectedGame = nullptr;
            pFlashPlayer->showFrame( "no_more_game",
                                     "/ss_menus/club_arrays/games/msg", true );
            return;
        }
        Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
        SwapLocalCar( nullptr, *pGarage->getCarAtIndex( carIndex, 0ull, false ),
                      false );
    }

    pSpotTarget =
        gpScenaric->getSpotList().getSpotMap( pSelectedGame->SpotHashcode );
    endClubSession();
    showWaitPopup();
    state = CS_JoinGame;
}

void GMClub::joinSelectedGame() {
    // FUN_007ad2f0 (case 0x1e)
    gpScenaric->getAvatarManager().releaseOtherAvatars();
    gpEdNetGamespyManager->getSessionDesc() = pSelectedGame->Session;
    gpEdNetGamespyManager->joinSessionMultiChallenge(
        pSelectedGame->Session.GameID, nullptr );
    gpCP2PGameService->setGameID( pSelectedGame->Session.GameID );
    waitPopupShowTime = CP2PGameService::GetTimeMs();
    state = CS_WaitJoin;
}

void GMClub::onJoinGameProgress() {
    // FUN_007ad2f0 (case 0x1f)
    const int32_t progress = gpEdNetGamespyManager->getSessionProgress();
    if ( progress == edNetGamespyManager::SPR_Joined ) {
        OTDU_LOG_DEBUG( "GMClub: GetProgressState()==SPR_Joined\n" );
        gpEdNetGamespyManager->resetSessionProgress();
        const edNetSessionTDU &host = gpEdNetGamespyManager->getJoinedSession();
        gpCP2PGameService->setHostAddress( host.HostAddress );
        gpCP2PGameService->setMaxPlayers( host.MaxPlayers );
        gpCP2PGameService->changeSessionMode( CP2PGameService::SM_JoinP2P );
        gpScenaric->setClubChallengeKind( bInterGroup ? 2 : 1 );
        EntityCinematic *pLoop = ( gpActiveGMScene != nullptr )
                                     ? gpActiveGMScene->getCinematicLoop()
                                     : nullptr;
        if ( pLoop != nullptr ) {
            pLoop->stop( true );
        }
        waitPopupShowTime = CP2PGameService::GetTimeMs();
        state = CS_WaitPlayers;
        return;
    }
    if ( progress != edNetGamespyManager::SPR_Failed ) {
        return;
    }

    OTDU_LOG_DEBUG( "GMClub: GetProgressState()==SPR_Failed\n" );
    gpEdNetGamespyManager->resetSessionProgress();
    if ( bQuickJoin ) {
        pFlashPlayer->showFrame( "no_game", "/ss_menus", true );
        pFlashPlayer->setVariableValue(
            "/:msg", gpDatabase->getStringByHashcode( 0, kNoGameHashcode ) );
    }
    hideWaitPopup( false );
    pSelectedGame = nullptr;
    state = CS_Idle;
    requestRestartClubSession();
}

void GMClub::onWaitGamePlayers() {
    // FUN_007ad2f0 (case 0x20)
    if ( gpCP2PGameService->getSessionPlayerCount() < 2 ) {
        return;
    }
    if ( gpCP2PGameService->isProbeInProgress() ) {
        waitPopupShowTime = CP2PGameService::GetTimeMs();
        return;
    }
    if ( gpScenaric->getClubChallengeKind() == 2 ) {
        sendInterClubInfo();
        return;
    }
    hideWaitPopup( false );
    state = CS_TeleportToGame;
}

void GMClub::sendFindJoinInterClub( const int32_t targetIndex ) {
    // FUN_007a9fd0
    numJoinAcks = 0;
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == targetIndex || localIndex == -1 ) {
        return;
    }
    edStore request;
    request.updateCRC( edNetRPC::RFindJoinInterClub() );
    request.writeInteger( int32_t( memberStates[localIndex].Game ) );
    request.writeInteger( int32_t( pSelectedGame->Session.GameID ) );
    request.writeByte( 0 );
    if ( targetIndex == -1 ) {
        gpCP2PGameService->sendActionToOthers( request );
    } else {
        gpCP2PGameService->sendActionToPlayer( targetIndex, request );
    }
}

static bool IsGameClassAllowed( const edNetSessionTDU &session,
                                const uint16_t classMask ) {
    // FUN_007b0260 ("cbjm", inlined)
    if ( uint32_t( session.CategoryMax ) >= 0x7fffffffu ) {
        return true;
    }
    const bool bCars = session.TypeMin == 0 || session.TypeMin == 1;
    const bool bBikes = session.TypeMax == 2 || session.TypeMax == 0x7fffffff;
    uint32_t gameMask = 0u;
    for ( uint32_t category = uint32_t( session.CategoryMin );
          category <= uint32_t( session.CategoryMax ); category++ ) {
        if ( bCars ) {
            gameMask |= 1u << category;
        }
        if ( bBikes ) {
            gameMask |= 1u << ( category + 8u );
        }
    }
    return ( gameMask & classMask ) != 0u;
}

void GMClub::showJoinErrorPopup( const uint64_t hashcode ) {
    // FUN_007b0260 (inlined)
    TestDrive::DisplayModalPrompt( false, hashcode, 0, nullptr, this, nullptr,
                                   PID_ServerError, nullptr, true, false,
                                   MPT_Warning, gpFlashMessageBox );
    state = CS_Idle;
}

void GMClub::onJoinInterGameRequested() {
    // FUN_007b0260 ("cbjm")
    FlashListClubInterGames &interGames = mngClub.getInterGamesList();
    interGames.setInputEnabled( true );
    bQuickJoin = false;
    const int32_t index = interGames.getAbsoluteSelectedIndex();
    if ( index < 0 ) {
        return;
    }
    pSelectedGame = getJoinableGame( index );
    if ( pSelectedGame == nullptr ) {
        showJoinErrorPopup( kSessionFullHashcode );
        return;
    }

    const edNetSessionTDU &session = pSelectedGame->Session;
    const bool bClassOk = IsGameClassAllowed( session, groupClassMask );
    // GSOnline +0xaec0 (single player games allowed) is never set in retail
    const bool bPlayersOk = pSelectedGame->NumPlayers > 1u;
    if ( pSelectedGame->NumPlayers >= pSelectedGame->MaxPlayers ||
         !bPlayersOk ) {
        showJoinErrorPopup( kSessionFullHashcode );
        return;
    }
    if ( !bClassOk ) {
        showJoinErrorPopup( kGameClassHashcode );
        return;
    }
    if ( !IsCarAllowedInSession( GetLobbyCurrentCar(), session ) ) {
        const int32_t carIndex = FindGarageCarForSession( session );
        if ( carIndex < 0 ) {
            showJoinErrorPopup( kNoAllowedCarHashcode );
            return;
        }
        Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
        SwapLocalCar( nullptr, *pGarage->getCarAtIndex( carIndex, 0ull, false ),
                      false );
    }

    pSpotTarget = gpScenaric->getSpotList().getSpotMap( session.SpotHashcode );
    sendFindJoinInterClub( -1 );
    setClubChallengeContext( false, false );
    showWaitPopup();
    state = CS_WaitGroupJoin;
}

void GMClub::onWaitGroupJoin() {
    // FUN_007ad2f0 (case 0x25)
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == -1 ) {
        pSelectedGame = nullptr;
        state = CS_Idle;
        return;
    }
    const MemberState &local = memberStates[localIndex];
    if ( local.Index == 1u &&
         numJoinAcks < countGroupMembers( local.Game ) - 1 ) {
        return;
    }
    numJoinAcks = 0;
    byIDRetryTime = 0u;
    endClubSession();
    waitPopupShowTime = CP2PGameService::GetTimeMs();
    state = CS_JoinGame;
}

void GMClub::sendInterClubInfo() {
    // FUN_007ad2f0 (case 0x20, kind 2)
    const Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    edStore info;
    info.updateCRC( edNetRPC::EInterClubInfo() );
    info.writeInteger( int32_t( pDriver->ID ) );
    info.writeInteger( int32_t( pDriver->TeamID ) );
    info.writeString( pDriver->ClubName );
    sendClubAction( info );
    waitPopupShowTime = CP2PGameService::GetTimeMs();
    state = CS_WaitInterClubInfo;
}

bool GMClub::onFindJoinInterClubRequest( const int32_t senderIndex,
                                         edStore &message,
                                         edStore &reply ) {
    // FUN_007ac350 (gmclub::r_find_join_inter_club)
    reply.updateCRC( edNetRPC::AFindJoinInterClub() );
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == senderIndex || localIndex == -1 || senderIndex < 0 ||
         senderIndex >= CP2PGameService::kMaxPlayers ) {
        reply.writeByte( 0 );
        return true;
    }
    P2PPlayer *pSender = gpCP2PGameService->getPlayer( senderIndex );
    OTDU_LOG_DEBUG( "\nGMClub::OnMessage(player: %u (%s), msg: "
                    "CRC_R_FIND_JOIN_INTER_CLUB)\n",
                    uint32_t( senderIndex ),
                    ( pSender != nullptr ) ? pSender->getName() : "" );
    const MemberState &sender = memberStates[senderIndex];
    if ( sender.Index != 1u ) {
        reply.writeByte( 0 );
        return true;
    }
    const uint32_t group = message.readUInteger();
    if ( group == 0u || memberStates[localIndex].Game != group ||
         sender.Game != group ) {
        reply.writeByte( 0 );
        return true;
    }

    const uint32_t gameID = message.readUInteger();
    ClubChallengeContext &context = gpOnline->getClubChallengeContext();
    context.bHostSide = message.readByte() == 1u;
    showWaitPopup();
    if ( context.bHostSide ) {
        byIDRetryTime = CP2PGameService::GetTimeMs();
        byIDRetries = 0;
        state = CS_ByIDDelay;
        pendingGameID = gameID;
    } else {
        state = CS_SearchingByID;
        gpEdNetGamespyManager->enumerateSessionsMultiByID( gameID );
    }
    OTDU_LOG_DEBUG( "GMClub::OnMessage(CRC_R_FIND_JOIN_INTER_CLUB)(session "
                    "%u) ==> ok\n",
                    gameID );
    reply.writeByte( 1 );
    return true;
}

bool GMClub::onCreateInterClubRequest( const int32_t senderIndex,
                                       edStore &message,
                                       edStore &reply ) {
    // FUN_007ac350 (gmclub::r_create_inter_club): validated and logged only,
    // always answered with 0
    reply.updateCRC( edNetRPC::ACreateInterClub() );
    reply.writeByte( 0 );
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == senderIndex || localIndex == -1 || senderIndex < 0 ||
         senderIndex >= CP2PGameService::kMaxPlayers ) {
        return true;
    }
    P2PPlayer *pSender = gpCP2PGameService->getPlayer( senderIndex );
    OTDU_LOG_DEBUG( "\nGMClub::OnMessage(player: %u (%s), msg: "
                    "CRC_E_CREATE_INTER_CLUB)\n",
                    uint32_t( senderIndex ),
                    ( pSender != nullptr ) ? pSender->getName() : "" );
    if ( memberStates[senderIndex].Index != 1u ) {
        return true;
    }
    const uint32_t group = message.readUInteger();
    if ( group != 0u && memberStates[localIndex].Game == group &&
         memberStates[senderIndex].Game == group ) {
        OTDU_LOG_DEBUG( "GMClub::OnMessage(CRC_E_CREATE_INTER_CLUB) ==> "
                        "Unserialize_OK\n" );
    }
    return true;
}

void GMClub::onByIDDelay() {
    // FUN_007ad2f0 (case 0x26)
    waitPopupShowTime = CP2PGameService::GetTimeMs();
    if ( CP2PGameService::GetTimeMs() - byIDRetryTime <= kByIDRetryDelayMs ) {
        return;
    }
    byIDRetryTime = 0u;
    state = CS_SearchingByID;
    gpEdNetGamespyManager->enumerateSessionsMultiByID( pendingGameID );
}

void GMClub::onByIDSearchFailed() {
    // FUN_007ad2f0 (case 0x27, inlined)
    pendingGameID = 0u;
    byIDRetries = 0;
    hideWaitPopup( false );
    showJoinErrorPopup( kGameClassHashcode );
}

void GMClub::onSearchByIDProgress() {
    // FUN_007ad2f0 (case 0x27)
    const int32_t progress = gpEdNetGamespyManager->getSessionProgress();
    if ( progress == edNetGamespyManager::SPR_Enumerated ) {
        gpEdNetGamespyManager->resetSessionProgress();
        startQosLookup();
        computeGames( true );
        pSelectedGame = getJoinableGame( 0 );
        if ( pSelectedGame != nullptr ) {
            OTDU_LOG_DEBUG( "\n**GMClub=>Refresh(e_ClubState_SearchingInterID) "
                            "==> FOUND\n" );
            pendingGameID = 0u;
            byIDRetries = 0;
            pSpotTarget = gpScenaric->getSpotList().getSpotMap(
                pSelectedGame->SpotHashcode );
            setClubChallengeContext(
                gpOnline->getClubChallengeContext().bHostSide, false );
            waitPopupShowTime = CP2PGameService::GetTimeMs();
            state = CS_WaitGroupJoin;
            return;
        }
        byIDRetries++;
        OTDU_LOG_DEBUG( "\n**GMClub=>Refresh(e_ClubState_SearchingInterID) ==> "
                        "NOT FOUND (%d)\n",
                        byIDRetries );
        if ( byIDRetries < kMaxByIDRetries ) {
            byIDRetryTime = CP2PGameService::GetTimeMs();
            state = CS_ByIDDelay;
            return;
        }
        onByIDSearchFailed();
        return;
    }
    if ( progress != edNetGamespyManager::SPR_Failed ) {
        return;
    }

    byIDRetries++;
    OTDU_LOG_DEBUG( "\n**GMClub=>Refresh(e_ClubState_SearchingInterID) ==> "
                    "FAILED (%d)\n",
                    byIDRetries );
    if ( byIDRetries < kMaxByIDRetries ) {
        byIDRetryTime = CP2PGameService::GetTimeMs();
        state = CS_ByIDDelay;
        return;
    }
    OTDU_LOG_DEBUG(
        "\n**GMClub=>Refresh(e_ClubState_SearchingInterID) ==> FAILED\n" );
    gpEdNetGamespyManager->resetSessionProgress();
    onByIDSearchFailed();
}

void GMClub::searchInterGame() {
    // FUN_007aa540
    if ( state == CS_WaitInterSearch || state == CS_InterResults ||
         state == 0x1c || state == 0x1d ) {
        return;
    }
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == -1 ) {
        pSelectedGame = nullptr;
        state = CS_Idle;
        return;
    }

    OTDU_LOG_DEBUG( "GMClub::SearchInterGame()\n" );
    memberStates[localIndex].bLock = true;
    sendMemberState( -1 );
    if ( gpEdNetGamespyManager->enumerateSessionsMultiInterclub(
             gpPlayerData->getLoadedSave()->getDriver()->TeamID,
             kMaxGameResults ) ) {
        showWaitPopup();
        state = CS_WaitInterSearch;
        return;
    }
    hideWaitPopup( false );
    state = CS_Idle;
}

void GMClub::onInterSearchProgress() {
    // FUN_007ad2f0 (case 0x23)
    const int32_t progress = gpEdNetGamespyManager->getSessionProgress();
    if ( progress == edNetGamespyManager::SPR_Enumerated ) {
        gpEdNetGamespyManager->resetSessionProgress();
        startQosLookup();
        waitPopupShowTime = CP2PGameService::GetTimeMs();
        state = CS_InterResults;
        return;
    }
    if ( progress != edNetGamespyManager::SPR_Failed ) {
        return;
    }

    gpEdNetGamespyManager->resetSessionProgress();
    hideWaitPopup( false );
    if ( !bQuickJoin ) {
        mngClub.getInterGamesList().resetLines();
        state = CS_Idle;
        return;
    }
    pFlashPlayer->showFrame( "no_game", "/ss_menus", true );
    pFlashPlayer->setVariableValue(
        "/:msg", gpDatabase->getStringByHashcode( 0, kNoGameHashcode ) );
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex >= 0 ) {
        memberStates[localIndex].bLock = false;
        sendMemberState( -1 );
    }
    state = CS_Idle;
}

void GMClub::onInterResults() {
    // FUN_007ad2f0 (case 0x24)
    const bool bStale =
        CP2PGameService::GetTimeMs() - waitPopupShowTime > kInterResultsStaleMs;
    state = CS_Idle;
    computeGames( true );
    OTDU_LOG_DEBUG( "GMClub: %d inter-club game(s) listed (%zu search "
                    "row(s))\n",
                    numGames,
                    gpEdNetGamespyManager->getSessionResults().size() );
    if ( !bQuickJoin ) {
        hideWaitPopup( false );
        mngClub.onInterGamesLoaded();
        return;
    }
    pSelectedGame = bStale ? nullptr : getJoinableGame( 0 );
    if ( pSelectedGame != nullptr ) {
        pSpotTarget =
            gpScenaric->getSpotList().getSpotMap( pSelectedGame->SpotHashcode );
        sendFindJoinInterClub( -1 );
        setClubChallengeContext( false, false );
        waitPopupShowTime = CP2PGameService::GetTimeMs();
        state = CS_WaitGroupJoin;
        return;
    }
    hideWaitPopup( false );
    pFlashPlayer->showFrame( "no_game", "/ss_menus", true );
    pFlashPlayer->setVariableValue(
        "/:msg", gpDatabase->getStringByHashcode( 0, kNoGameHashcode ) );
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex >= 0 ) {
        memberStates[localIndex].bLock = false;
        sendMemberState( -1 );
    }
}

const GMClub::GameEntry *GMClub::getJoinableGame( const int32_t index ) const {
    // FUN_007a79f0
    int32_t numFound = 0;
    for ( int32_t i = 0; i < numGames && i < kMaxGames - 1; i++ ) {
        const GameEntry &entry = games[i];
        if ( entry.NumPlayers != 0u && entry.NumPlayers < entry.MaxPlayers ) {
            numFound++;
            if ( numFound == index + 1 ) {
                return &entry;
            }
        }
    }
    return nullptr;
}

int32_t GMClub::getNumJoinableGames() const {
    // FUN_007a7a50
    int32_t numJoinable = 0;
    for ( int32_t i = 0; i < numGames && i < kMaxGames - 1; i++ ) {
        if ( games[i].NumPlayers != 0u &&
             games[i].NumPlayers < games[i].MaxPlayers ) {
            numJoinable++;
        }
    }
    return numJoinable;
}

const GMClub::GameEntry *
GMClub::findGameByNickname( const char *pNickname ) const {
    // FUN_007a7c10
    for ( int32_t i = 0; i < numGames && i < kMaxGames; i++ ) {
        const GameEntry &entry = games[i];
        for ( uint32_t j = 0; j < entry.NumPlayers; j++ ) {
            if ( StringCmpI( pNickname, entry.PlayerNames[j] ) == 0 ) {
                return &entry;
            }
        }
    }
    return nullptr;
}

void GMClub::refreshFriendList( const int32_t absoluteIndex,
                                const bool bForce ) {
    // FUN_007a9b70
    if ( state == 6 || state == 7 || state == 8 ) {
        return;
    }

    OTDU_LOG_DEBUG( "GMClub::RefreshFriendList()\n" );
    const int32_t page = absoluteIndex / kFriendsPerPage;
    bFriendListRequested = true;
    if ( absoluteIndex != -1 && page == friendPageIndex && !bForce ) {
        hideWaitPopup( false );
        return;
    }

    if ( !gpEdNetGamespyManager->areFriendIDsSynced() ) {
        showWaitPopup();
        state = CS_WaitBuddies;
        return;
    }

    const std::vector<edNetFriends::Friend> &buddies =
        gpEdNetGamespyManager->getBuddies();
    const int32_t numBuddies = int32_t( buddies.size() );
    if ( numBuddies <= absoluteIndex ) {
        return;
    }

    if ( friendPageIndex < page ) {
        friendPageSlot = ( friendPageSlot + 1 ) % kNumFriendPages;
    } else if ( page < friendPageIndex ) {
        friendPageSlot = ( friendPageSlot + 2 ) % kNumFriendPages;
    }
    friendPageIndex = page;
    const int32_t firstBuddy = page * kFriendsPerPage;
    friendPageCount = ( firstBuddy + kFriendsPerPage - 1 < numBuddies )
                          ? kFriendsPerPage
                          : numBuddies - firstBuddy;

    const FriendIDsStatus &friendIDs = gpOnline->getServices().getFriendIDs();
    std::vector<uint32_t> &userIDs = friendUserIDs[friendPageSlot];
    userIDs.clear();
    for ( int32_t i = 0; i < friendPageCount; i++ ) {
        const int64_t profileID = int32_t( buddies[firstBuddy + i].ProfileID );
        userIDs.push_back( friendIDs.findUserID( uint64_t( profileID ) ) );
    }

    if ( gpOnline->getServices().sendFriendsTeams(
             friendTeamPages[friendPageSlot], localUserID, userIDs ) ) {
        showWaitPopup();
        state = CS_WaitFriendTeams;
        return;
    }
    hideWaitPopup( false );
}

int32_t GMClub::getFriendStatus( const int32_t absoluteIndex ) {
    // FUN_007a8b90
    const bool bInClub = localMember.TeamID > 0u;
    const edNetTeam::FriendTeam *pEntry = getFriendTeam( absoluteIndex );
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    const uint32_t level =
        uint32_t( pSave->getAchievements()->getPlayerLevel() );
    const uint32_t reputation =
        uint32_t( int32_t( pSave->getDriver()->getReputation() ) );
    if ( pEntry == nullptr || pEntry->UserID == 0u ) {
        return 1;
    }

    const edNetTeam::TeamDetails &team = pEntry->Team;
    if ( bInClub ) {
        if ( getNumMembers() >= kMaxMembers ) {
            return 9;
        }
    } else {
        if ( pEntry->NumMembers >= kMaxMembers ) {
            return 10;
        }
        if ( team.TeamID == 0u ) {
            return 2;
        }
    }

    SavedNewsList *pNews = pSave->getNewsList();
    const int32_t newsIndex = pNews->findNews( pEntry->UserID );
    const int32_t inviteIndex = pNews->findTeamInvite( pEntry->UserID );
    if ( bInClub ) {
        if ( team.TeamID == localTeam.TeamID ) {
            if ( inviteIndex >= 0 ) {
                pNews->removeTeamInvite( inviteIndex );
            }
            if ( newsIndex >= 0 ) {
                pNews->removeNews( newsIndex );
            }
            return 3;
        }
    } else {
        if ( team.Level > level ) {
            return 0xb;
        }
        if ( team.Reputation > reputation ) {
            return 0xc;
        }
    }

    if ( inviteIndex >= 0 ) {
        const uint8_t kind = pNews->TeamInvites[inviteIndex].Kind;
        if ( bInClub ) {
            if ( kind == 2u ) {
                return 7;
            }
        } else if ( kind == 1u ) {
            return 6;
        }
    }

    if ( newsIndex >= 0 ) {
        const uint8_t kind = pNews->News[newsIndex].Kind;
        if ( bInClub ) {
            if ( kind == 1u ) {
                return 4;
            }
        } else if ( kind == 2u ) {
            return 5;
        }
    }

    return ( pNews->NumNews < uint32_t( SavedNewsList::kNumNews ) ) ? 0 : 8;
}

void GMClub::onNoClub() {
    // FUN_007ad2f0 (case 1, TeamResult 6)
    ClearDriverClub( gpPlayerData->getLoadedSave()->getDriver() );
    *pMemberRequest = TeamRequestStatus();
    *pMemberAddRequest = TeamRequestStatus();
    localMember = edNetTeam::TeamMemberDetails();
    hideWaitPopup( false );

    state = CS_Idle;
    pFlashPlayer->setVariableValue( "/:IsClub", 0 );
    updateCreationPrice();
    pFlashPlayer->showFrame( "club_house_nc", "/", true );

    char buffer[128];
    pFlashPlayer->getVariableAsString( "/:m_NoName", buffer );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubName", buffer );
    pFlashPlayer->getVariableAsString( "/:m_NoDescription", buffer );
    pFlashPlayer->setVariableValueNonLinked( "/:ClubDescription", buffer );
}
