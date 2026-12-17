#include "shared.h"
#include "gm_living.h"

#include "tdu_instance.h"

#include "core/time.h"
#include "flash/flash_callbacks_register.h"
#include "flash/gs_flash.h"
#include "flash/mng_fade.h"
#include "flash/implementation/flash_player.h"
#include "flash/implementation/flash_sprite.h"
#include "game/mng_music.h"
#include "game/cinematic/mng_cinematics.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/entity/entity_cinematic.h"
#include "game/scenaric/spots.h"
#include "player_data/achievements_data.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/achievement_checks.h"
#include "player_data/saved_extra_challenges.h"
#include "player_data/saved_mailbox.h"
#include "player_data/saved_news.h"
#include "player_data/saved_road_discovery.h"
#include "database/gs_database.h"
#include "flash/modal_message_box.h"
#include "online/gs_online.h"
#include "world/details/gs_details.h"
#include "world/gs_world.h"
#include "world/gs_world_streaming.h"
#include "world/mng_ocean.h"
#include "world/streaming_manager.h"
#include "physics/gs_physics.h"
#include "render/camera/camera_first_person.h"
#include "render/camera/gs_camera.h"

#ifdef OTDU_USE_IMGUI
#include "imgui.h"
#endif

bool gbEnteringLivingHub = false;                       // BOOL_00f94778
static constexpr float kArrestedTimeReset = -144000.0f; // DAT_00f41a00

static constexpr int32_t kLivingMenuInfos = 1;
static constexpr int32_t kLivingMenuETrade = 3;
static constexpr const char *kLivingIdleLabels[] = { "hall_stop", "default" };
static constexpr const char *kLivingReturnLabel = "living_in";

static inline void BuildHouseBankName( const SpotMap *pSpot,
                                       char ( &outName )[9] ) {
    memcpy( outName, &pSpot->SourceHashcode, sizeof( pSpot->SourceHashcode ) );
    outName[8] = '\0';
    outName[0] = 'L';
}

GMLiving::GMLiving()
    : GameModeWorldBase(),
      tradingMenu(),
      mngReflection(),
      mngLogoDisplay(),
      mngCollection(),
      mngRankings(),
      mngSpotPicture(),
      sceneLiving(),
      newsWidget(),
      firstPerson(),
      pFlashPlayer( nullptr ),
      resetTime( 0.0f ),
      bSceneResumeAllowed( false ),
      bHouseSpotInstalled( false ),
      houseSpotWaitStartTime( -1.0f ),
      bRadialMenuOpen( false ),
      pendingHouseSpotIndex( -1 ),
      pClubMemberAddRequest( std::make_shared<TeamRequestStatus>() ),
      bClubMemberAddPending( false ),
      pClubTeamDetailsRequest( std::make_shared<TeamRequestStatus>() ),
      bClubTeamDetailsPending( false ),
      pClubNewsPost( std::make_shared<NewsPostStatus>() ),
      clubMailIndex( -1 ),
      bClubPromptPending( false ),
      mngNetResource() {
    // FUN_0076a6f0
    registerManager( &mngReflection );
    registerManager( &tradingMenu.getScene().getShowcaseControl() );

    registerManager( &mngLogoDisplay );
    registerManager( &mngCollection );
    registerManager( &mngRankings );
    registerManager( &mngSpotPicture );

    mngCollection.setGameMode( this );
    mngRankings.setGameMode( this );

    firstPerson.setMessageHandler( [this]( const FlashMessage message ) {
        return onFirstPersonMessage( message );
    } );
    firstPerson.setAutoEnterCondition(
        [this]() { return pFlashPlayer; },
        [this]() {
            return pFlashPlayer != nullptr && !tradingMenu.isOpen() &&
                   bSceneResumeAllowed &&
                   std::any_of( std::begin( kLivingIdleLabels ),
                                std::end( kLivingIdleLabels ),
                                [this]( const char *pLabel ) {
                                    return pFlashPlayer->isClipAtLabel(
                                        "/", pLabel );
                                } );
        } );

    setTransitionFlags( 0x27 );

    resolveHouseSpot();

    gpCP2PGameService->getNewsPopup().backdateMailCheck( 40000u );
}

GMLiving::~GMLiving() {
    // FUN_0076a580
    gFlashCallbacksRegister.removeAllSynonyms(
        &MngSpotPicture::PictureDrawCallback );
}

void GMLiving::resolveHouseSpot() {
    if ( gpScenaric == nullptr || gpPlayerData == nullptr ||
         gpPlayerData->getLoadedSave() == nullptr ) {
        return;
    }

    Spots &spots = gpScenaric->getSpotList();
    Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();

    int32_t spotIndex = gpScenaric->getCurrentSpotIndex();
    SpotMap *pSpot =
        ( spotIndex != -1 ) ? spots.getWorldSpotChecked( spotIndex ) : nullptr;

    if ( pSpot == nullptr || pSpot->Type != eSpotType::ST_House ) {
        const uint64_t houseHashcode = pDriver->getCurrentHouse();

        spotIndex = spots.getSpotMapIndex( houseHashcode );
        pSpot = spots.getWorldSpotChecked( spotIndex );

        if ( spotIndex == -1 ) {
            pSpot = spots.findSpotMapByType( eSpotType::ST_House, 2, 0,
                                             &spotIndex );
        }
    }

    gpScenaric->setCurrentSpotIndex( spotIndex );

    if ( pSpot != nullptr ) {
        OTDU_LOG_DEBUG( "House spot resolved: index %d, hashcode 0x%016llx, "
                        "position %.1f %.1f %.1f\n",
                        spotIndex, (unsigned long long)pSpot->Hashcode,
                        pSpot->X, pSpot->Y, pSpot->Z );
        pDriver->selectCurrentHouse( pSpot->Hashcode );
    }
}

bool GMLiving::isHouseSpotReady() {
    // OTDU_ADDITION
    static constexpr float kMaxHouseSpotWaitSeconds = 5.0f;

    const eGameMode previousGM = gpTestDriveInstance->getPreviousGameMode();
    if ( previousGM != GM_BootMenu && previousGM != GM_Login &&
         previousGM != GM_IntroDemo ) {
        return true;
    }

    Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    Spots &spots = gpScenaric->getSpotList();
    SpotMap *pHouse = spots.getWorldSpotChecked(
        spots.getSpotMapIndex( pDriver->getCurrentHouse() ) );
    const SpotSector *pHouseSector =
        ( pHouse != nullptr ) ? spots.getSpotSector( pHouse->Hashcode )
                              : nullptr;
    if ( pHouseSector == nullptr ||
         FindStreamedSpotBank( pHouseSector ) != nullptr ) {
        return true;
    }

    const float currentTime = GetTimeSeconds();
    if ( houseSpotWaitStartTime < 0.0f ) {
        houseSpotWaitStartTime = currentTime;
    }
    if ( currentTime - houseSpotWaitStartTime < kMaxHouseSpotWaitSeconds ) {
        return false;
    }

    return true;
}

void GMLiving::installHouseSpot() {
    // FUN_00769770
    SceneInterior *pInterior = sceneLiving.getContent();

    installCinematics( pInterior->getSourceSpot(), &pInterior->getBank() );

    const eGameMode previousGM = gpTestDriveInstance->getPreviousGameMode();
    if ( previousGM != GM_BootMenu && previousGM != GM_Login &&
         previousGM != GM_IntroDemo ) {
        return;
    }

    Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    Spots &spots = gpScenaric->getSpotList();

    const int32_t houseIndex =
        spots.getSpotMapIndex( pDriver->getCurrentHouse() );
    SpotMap *pHouse = spots.getWorldSpotChecked( houseIndex );
    if ( pHouse == nullptr ) {
        return;
    }

    const SpotSector *pHouseSector = spots.getSpotSector( pHouse->Hashcode );
    if ( pHouseSector == nullptr ) {
        return;
    }

    pCinematicIntroE =
        FindStreamedSpotCinematic( pHouseSector, "C_INTRO_SHORT" );
    if ( pCinematicIntroE == nullptr ) {
        return;
    }

    pCinematicIntroE->setStopWhenSkipped( false );
    pCinematicIntroE->installMusicBanks();
    pCinematicIntroE->clearEnded();

    if ( gpMngFade != nullptr ) {
        gpMngFade->setTransitionFlags( gpMngFade->getTransitionFlags() | 8u );
    }
}

#ifdef OTDU_DEVBUILD
void GMLiving::requestHouseSwitch( int32_t spotIndex ) {
    pendingHouseSpotIndex = spotIndex;
}

void GMLiving::switchHouse( int32_t spotIndex ) {
    if ( gpScenaric == nullptr ) {
        return;
    }

    SpotMap *pSpot = gpScenaric->getSpotList().getWorldSpotChecked( spotIndex );
    if ( pSpot == nullptr || pSpot->Type != eSpotType::ST_House ) {
        return;
    }

    char bankName[9];
    BuildHouseBankName( pSpot, bankName );
    OTDU_LOG_INFO( "Switching to house spot %d '%s' at (%.1f %.1f %.1f)\n",
                   spotIndex, bankName, pSpot->X, pSpot->Y, pSpot->Z );

    firstPerson.leave();

    if ( pCinematicIntroI != nullptr ) {
        pCinematicIntroI->stop( true );
    }
    if ( pCinematicLoop != nullptr ) {
        pCinematicLoop->stop( true );
    }
    pCinematicLoop = nullptr;
    pCinematicIntroI = nullptr;

    sceneLiving.suspend();
    sceneLiving.terminate();

    gpScenaric->setCurrentSpotIndex( spotIndex );
    if ( gpPlayerData != nullptr && gpPlayerData->getLoadedSave() != nullptr ) {
        gpPlayerData->getLoadedSave()->getDriver()->selectCurrentHouse(
            pSpot->Hashcode );
    }

    sceneLiving.initialize();
    bHouseSpotInstalled = false;
    houseSpotWaitStartTime = -1.0f;
}
#endif

#ifdef OTDU_USE_IMGUI
void GMLiving::drawDebug( float deltaTime ) {
    if ( gpScenaric == nullptr ) {
        return;
    }

    SceneInterior *pInterior = sceneLiving.getContent();
    Spots &spots = gpScenaric->getSpotList();

    ImGui::SeparatorText( "House" );

    const int32_t currentIndex = gpScenaric->getCurrentSpotIndex();
    SpotMap *pCurrentSpot = spots.getWorldSpotChecked( currentIndex );
    if ( pCurrentSpot != nullptr ) {
        char bankName[9];
        BuildHouseBankName( pCurrentSpot, bankName );
        ImGui::Text( "Spot %d '%s'  hashcode 0x%016llx", currentIndex, bankName,
                     (unsigned long long)pCurrentSpot->Hashcode );
        ImGui::Text( "Origin %.1f %.1f %.1f", pCurrentSpot->X, pCurrentSpot->Y,
                     pCurrentSpot->Z );
    } else {
        ImGui::Text( "No house spot resolved (index %d)", currentIndex );
    }

    ImGui::Text( "Scene state %d (4 = Live), root node %p",
                 (int32_t)pInterior->getState(),
                 (void *)pInterior->getRootNode() );

#ifdef OTDU_DEVBUILD
    ImGui::SeparatorText( "Jump to house" );
    if ( ImGui::BeginChild( "HouseList", ImVec2( 0.0f, 200.0f ),
                            ImGuiChildFlags_Borders ) ) {
        const uint32_t numSpots = spots.getNumWorldSpots();
        int32_t numHouses = 0;
        for ( uint32_t i = 0; i < numSpots; i++ ) {
            SpotMap *pSpot = spots.getWorldSpotChecked( (int32_t)i );
            if ( pSpot == nullptr || pSpot->Type != eSpotType::ST_House ) {
                continue;
            }
            numHouses++;

            char bankName[9];
            BuildHouseBankName( pSpot, bankName );

            char label[96];
            snprintf( label, sizeof( label ),
                      "%s##%u   lvl %u   %.0f %.0f %.0f", bankName, i,
                      (uint32_t)pSpot->MinLevelRequired, pSpot->X, pSpot->Y,
                      pSpot->Z );

            const bool bSelected = ( (int32_t)i == currentIndex );
            if ( ImGui::Selectable( label, bSelected ) && !bSelected ) {
                requestHouseSwitch( (int32_t)i );
            }
        }

        if ( numHouses == 0 ) {
            ImGui::TextUnformatted( "No house spots loaded yet." );
        }
    }
    ImGui::EndChild();
#endif

    ImGui::SeparatorText( "Camera" );

    ImGui::Text( "First Person Mode Active: %i", firstPerson.isActive() );
    if ( ImGui::Button( firstPerson.isActive() ? "Leave first person"
                                               : "Enter first person" ) ) {
        if ( firstPerson.isActive() ) {
            firstPerson.leave();
        } else {
            firstPerson.enter( pInterior, pCinematicLoop );
        }
    }

    const Eigen::Vector4f &hullMin = firstPerson.getHullMin();
    const Eigen::Vector4f &hullMax = firstPerson.getHullMax();
    ImGui::Text( "Hull %u triangles", firstPerson.getHullNumTriangles() );
    ImGui::Text( "  min %.1f %.1f %.1f", hullMin.x(), hullMin.y(),
                 hullMin.z() );
    ImGui::Text( "  max %.1f %.1f %.1f", hullMax.x(), hullMax.y(),
                 hullMax.z() );

    if ( gpCamera != nullptr && gpCamera->getRenderCamera() != nullptr ) {
        const Eigen::Vector3f renderPos =
            gpCamera->getRenderCamera()->getWorldPosition();
        ImGui::Text( "Render camera %.1f %.1f %.1f", renderPos.x(),
                     renderPos.y(), renderPos.z() );
    }

    ImGui::Checkbox( "Draw collision wireframe (gDrawCollisionVis)",
                     &gDrawCollisionVis );

    firstPerson.drawInteractorsEditor( mngFlash, pFlashPlayer );
}
#endif

void GMLiving::initialize() {
    // FUN_0076b1c0
    GameModeWorldBase::initialize();

    if ( gpMngOcean != nullptr ) {
        gbOceanEnabled = true;
    }

    mngWorld.setDisableStreamingOnCar( true );
    mngWorld.setStreamEnabled( false );

    sceneLiving.initialize();

    sceneLiving.getContent()->setModeActive( true );
    tradingMenu.setLiving( this );

    StreamingManager *pStreaming = gpWorld->getStreamingManager();
    pStreaming->sectorManager.bNeedStreamUpdate = true;
    pStreaming->sectorManager.bDrawSector = false;

    pStreaming->areaGrid.bNeedStreamUpdate = true;
    pStreaming->areaGrid.bDrawArea = false;

    pStreaming->setActiveRenderLayers( 1 );

    if ( gpMngMusic != nullptr ) {
        gpMngMusic->setPlayFlags( 1 );
    }
}

void GMLiving::reset() {
    // FUN_00769a10
    GameModeScene::reset();

    if ( gpDetails != nullptr ) {
        TDUDetail *pBirds = gpDetails->getDetailByHash( 0x62697264 ); // "bird"
        if ( pBirds != nullptr ) {
            pBirds->setEnabled( false );
        }

        TDUDetail *pPapers = gpDetails->getDetailByHash( 0x70617072 ); // "papr"
        if ( pPapers != nullptr ) {
            pPapers->setEnabled( false );
        }
    }

    pFlashPlayer = gpFlash->getFlashPlayer( "HOME" );
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    newsWidget.pMovie = pFlashPlayer;
    SavedMailbox *pMailbox = gpPlayerData->getLoadedSave()->getMailbox();
    newsWidget.pTarget = pMailbox;
    pMailbox->subscribe( &newsWidget );

    pFlashPlayer->showFrame( "living_in", "/", true );

    const eGameMode previousGM = gpTestDriveInstance->getPreviousGameMode();
    if ( previousGM == GM_Garage ) {
        pFlashPlayer->setVariableValueNonLinked( "/:WhereFrom", "garage" );
    } else if ( previousGM == GM_Dressing ) {
        pFlashPlayer->setVariableValueNonLinked( "/:WhereFrom", "avatar" );
    }

    tradingMenu.setFlashPlayer( pFlashPlayer );
    tradingMenu.setFlashManager( &mngFlash );
    tradingMenu.setupTables();

    if ( gpWorldStreaming != nullptr &&
         gpWorldStreaming->isStreamingActive() ) {
        gpWorldStreaming->setStreamCenter( nullptr );
    }

    resetTime = GetTimeSeconds();

    gpPlayerData->resetArrestState( kArrestedTimeReset );

    bRadialMenuOpen = false;
    bSceneResumeAllowed = true;

    AchievementsData *pAchievements =
        gpPlayerData->getLoadedSave()->getAchievements();
    pAchievements->notify( ACF_Challenge | ACF_Road | ACF_Collection, false );
}

void GMLiving::tick( float deltaTime, float totalTime ) {
    // FUN_0076abe0
#ifdef OTDU_DEVBUILD
    if ( pendingHouseSpotIndex >= 0 ) {
        const int32_t spotIndex = pendingHouseSpotIndex;
        pendingHouseSpotIndex = -1;
        switchHouse( spotIndex );
    }
#endif

    if ( !tradingMenu.isOpen() && bSceneResumeAllowed &&
         gpTestDriveInstance != nullptr ) {
        const eGameMode previousGM = gpTestDriveInstance->getPreviousGameMode();
        if ( previousGM != GM_BootMenu && previousGM != GM_Login &&
             previousGM != GM_IntroDemo ) {
            sceneLiving.resume();

            if ( gbEnteringLivingHub ) {
                gbEnteringLivingHub = false;
            }
        }
    }

    mngNetResource.tick( deltaTime, totalTime );

    GameModeScene::tick( deltaTime, totalTime );

    if ( gpScenaric != nullptr && gpScenaric->getCurrentSpotIndex() == -1 &&
         gpScenaric->getSpotList().getNumWorldSpots() > 0 ) {
        resolveHouseSpot();
    }

    sceneLiving.tick( deltaTime, totalTime );

    tradingMenu.tick( deltaTime );

    const Eigen::Vector4f playerPosition =
        gpWorld->getPreviousTransform().row( 3 ).transpose();
    if ( !bHouseSpotInstalled &&
         gpWorld->isStreamedAround( &playerPosition, false, false ) &&
         sceneLiving.getContent()->getState() == SceneInterior::SIS_Live &&
         isHouseSpotReady() ) {
        installHouseSpot();
        bHouseSpotInstalled = true;
    }

    firstPerson.tick( sceneLiving.getContent(), pCinematicLoop );
    firstPerson.dispatchTriggeredMessage( mngFlash, pFlashPlayer );

    tickClubReplies();
}

bool GMLiving::uploadPhoto( const char *pTitle,
                            const char *pResourceName,
                            const char *pFileName,
                            uint8_t *pBuffer,
                            const uint32_t size,
                            const bool bOwnsBuffer ) {
    // FUN_00769710
    if ( mngNetResource.isPopupOpen() ) {
        return false;
    }
    mngNetResource.setDownloadTitle( pTitle );
    mngNetResource.setResourceName( pResourceName );
    mngNetResource.setOwnsBuffer( bOwnsBuffer );
    mngNetResource.setPopupMinDuration( 3000u );
    return mngNetResource.startUpload( pFileName, pBuffer, size, false );
}

static constexpr uint64_t kClubServerUnavailableHashcode = 0x5d5114ull;
static constexpr uint64_t kClubRequestFailedHashcode = 0x522d84ull;
static constexpr uint64_t kClubLevelTooLowHashcode = 0x54eca4ull;
static constexpr uint64_t kClubReputationTooLowHashcode = 0x567344ull;
static constexpr uint64_t kJoinRefusedTitleHashcode = 0x5ab904ull;
static constexpr uint64_t kJoinRefusedTextHashcode = 0x5c3fa4ull;
static constexpr uint64_t kInviteRefusedTitleHashcode = 0x5dc644ull;
static constexpr uint64_t kInviteRefusedTextHashcode = 0x5f4ce4ull;
static constexpr uint64_t kWantToJoinTitleHashcode = 0x549e84ull;
static constexpr uint64_t kJoinFailed1Hashcode = 0x5c8dc4ull;
static constexpr uint64_t kJoinFailed2Hashcode = 0x5f9b04ull;
static constexpr uint64_t kJoinFailed3Hashcode = 0x598084ull;
static constexpr uint64_t kClubJoinOtherFailedHashcode = 0x38ce6f2ull;
static constexpr uint64_t kMemberAddFailed1Hashcode = 0x5b0724ull;
static constexpr uint64_t kMemberAddFailed2Hashcode = 0x5e1464ull;
static constexpr uint64_t kNewIncomingMemberTitleHashcode = 0x57abc4ull;
static constexpr uint64_t kNewIncomingMemberTextHashcode = 0x3423c54ull;

static void ShowClubPrompt( const uint64_t hashcode, const int32_t database ) {
    TestDrive::DisplayModalPrompt( false, hashcode, database, nullptr, nullptr,
                                   nullptr, 0, nullptr, true, false,
                                   MPT_Warning, gpFlashMessageBox );
}

static void ShowClubServerErrorPrompt() {
    ShowClubPrompt( ( gpOnline->getServices().Team.IP == 0u )
                        ? kClubServerUnavailableHashcode
                        : kClubRequestFailedHashcode,
                    0xb );
}

void GMLiving::onClubAnswer() {
    // FUN_00769c90 ("answ")
    const int32_t index = pFlashPlayer->getVariableAsInt( "/:num_news" ) - 1;
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    MailMessage *pMail = pSave->getMailbox()->getVisibleMessage( index );
    if ( pMail == nullptr || pMail->Category == 0 ) {
        return;
    }

    char choice[0x40] = {};
    pFlashPlayer->getVariableAsString( "/:Choice", choice );
    if ( bClubMemberAddPending ||
         pSave->getNewsList()->findTeamInvite( pMail->Param0 ) < 0 ) {
        return;
    }

    if ( strcmp( choice, "yes" ) == 0 ) {
        if ( pMail->Kind == 3 ) {
            OTDU_LOG_DEBUG( "GMLiving::FlashMessage(answ) ==> Old Club news "
                            "answer, IGNORED!\n" );
            pMail->bFlagged = true;
            return;
        }

        // bRead: the news is a join request to my club
        if ( !pMail->bRead ) {
            const int32_t level = pSave->getAchievements()->getPlayerLevel();
            const int32_t reputation =
                int32_t( pSave->getDriver()->getReputation() );
            int32_t numMembers = 0;
            int32_t clubReputation = 0;
            int32_t clubLevel = 0;
            sscanf( pMail->Sender, "%d/%d/%d", &numMembers, &clubReputation,
                    &clubLevel );
            if ( clubLevel > level ) {
                bClubPromptPending = true;
                clubMailIndex = index;
                ShowClubPrompt( kClubLevelTooLowHashcode, 0xb );
                return;
            }
            if ( clubReputation > reputation ) {
                bClubPromptPending = true;
                clubMailIndex = index;
                ShowClubPrompt( kClubReputationTooLowHashcode, 0xb );
                return;
            }
        }

        edNetTeam::TeamMemberDetails member;
        member.UserID = pMail->bRead ? pMail->Param0 : pMail->Param1;
        member.TeamID = pMail->Param2;
        member.Field30 = 1;
        member.Field34 = 0;
        member.Rights = edNetTeam::kRightsMember;
        const uint32_t authorizerID =
            pMail->bRead ? pMail->Param1 : pMail->Param0;
        if ( gpOnline->getServices().sendTeamMemberAdd(
                 pClubMemberAddRequest, authorizerID, member ) ) {
            clubMailIndex = index;
            bClubMemberAddPending = true;
            return;
        }
        ShowClubServerErrorPrompt();
        return;
    }

    Driver *pDriver = pSave->getDriver();
    edNetNews::Entry entry;
    entry.SenderID = pDriver->ID;
    if ( pMail->bRead ) {
        entry.Title.Text = "_JOIN_REFUSED_TITLE";
        entry.Title.Hashcode = kJoinRefusedTitleHashcode;
        entry.Text.Text = "_JOIN_REFUSED_TEXT";
        entry.Text.Hashcode = kJoinRefusedTextHashcode;
        entry.Text.Params = {
            { "CLUB_NAME", pDriver->ClubName }
        };
    } else {
        entry.Title.Text = "_INVITE_REFUSED_TITLE";
        entry.Title.Hashcode = kInviteRefusedTitleHashcode;
        entry.Text.Text = "_INVITE_REFUSED_TEXT";
        entry.Text.Hashcode = kInviteRefusedTextHashcode;
        entry.Text.Params = {
            { "PLAYER_NAME", pDriver->Nickname }
        };
    }
    entry.Kind = edNetNews::K_Club;
    entry.SubKind = 1u;
    if ( !gpOnline->getServices().sendCreateNews( pClubNewsPost, pMail->Param0,
                                                  0u, entry ) ) {
        ShowClubServerErrorPrompt();
    }
}

void GMLiving::tickClubReplies() {
    // FUN_0076abe0 (club replies)
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    Driver *pDriver = pSave->getDriver();
    if ( bClubTeamDetailsPending && pClubTeamDetailsRequest->bDone ) {
        bClubTeamDetailsPending = false;
        if ( pClubTeamDetailsRequest->bSuccess ) {
            const edNetTeam::TeamDetails &team = pClubTeamDetailsRequest->Team;
            const SpotMap *pSpot =
                gpScenaric->getSpotList().getSpotMap( team.SpotHashcode );
            pDriver->TeamSpotID = uint32_t( team.SpotHashcode );
            pDriver->field4_0x24 = uint32_t( team.SpotHashcode >> 32 );
            DiscoverSpotRoad( pSpot );
            strncpy( pDriver->ClubName, team.Name.c_str(),
                     Driver::kClubNameLength );
            pDriver->ClubName[Driver::kClubNameLength] = '\0';
        } else {
            pDriver->TeamSpotID = 0u;
            pDriver->field4_0x24 = 0u;
            pDriver->ClubName[0] = '\0';
        }
    }

    if ( bClubMemberAddPending && pClubMemberAddRequest->bDone ) {
        bClubMemberAddPending = false;
        MailMessage *pMail =
            ( clubMailIndex >= 0 )
                ? pSave->getMailbox()->getVisibleMessage( clubMailIndex )
                : nullptr;
        clubMailIndex = -1;
        if ( pMail != nullptr ) {
            onClubMemberAddReply( *pMail );
        }
    }

    if ( bClubPromptPending ) {
        bClubPromptPending = false;
        MailMessage *pMail =
            ( clubMailIndex >= 0 )
                ? pSave->getMailbox()->getVisibleMessage( clubMailIndex )
                : nullptr;
        clubMailIndex = -1;
        if ( pMail != nullptr ) {
            pMail->bFlagged = false;
            pFlashPlayer->showFrame(
                "question", "/ss_menu/news/news_layout/question", true );
        }
    }
}

void GMLiving::onClubMemberAddReply( MailMessage &mail ) {
    // FUN_0076abe0 (member add reply)
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    const edNetTeam::TeamMemberDetails &member = pClubMemberAddRequest->Member;
    if ( !pClubMemberAddRequest->bSuccess ) {
        switch ( pClubMemberAddRequest->Result ) {
        case 3: {
            const char *pJoinTitle = gpDatabase->getStringByHashcode(
                0xb, kWantToJoinTitleHashcode );
            if ( pJoinTitle != nullptr &&
                 strcmp( mail.Title, pJoinTitle ) == 0 ) {
                ShowClubPrompt( kJoinFailed3Hashcode, 0xb );
            } else {
                ShowClubPrompt( kClubJoinOtherFailedHashcode, 0 );
            }
        } break;
        case 1:
            ShowClubPrompt( mail.bRead ? kMemberAddFailed1Hashcode
                                       : kJoinFailed1Hashcode,
                            0xb );
            break;
        case 2:
            ShowClubPrompt( mail.bRead ? kMemberAddFailed2Hashcode
                                       : kJoinFailed2Hashcode,
                            0xb );
            break;
        default:
            break;
        }
        mail.bFlagged = false;
        pFlashPlayer->showFrame( "question",
                                 "/ss_menu/news/news_layout/question", true );
        return;
    }

    if ( !mail.bRead ) {
        // I accepted an invite: I am the new member
        pSave->getExtraChallenges()->countClubMembership( false );
        pSave->getDriver()->TeamID = member.TeamID;
        pSave->getNewsList()->clear();
        pSave->getAchievements()->notify( ACF_Collection, false );
        if ( gpOnline->getServices().sendTeamDetails(
                 pClubTeamDetailsRequest, member.UserID, member.TeamID ) ) {
            bClubTeamDetailsPending = true;
        }
    }

    const char *pClubName = reinterpret_cast<const char *>( mail.Blob0 );
    edNetNews::Entry entry;
    entry.SenderID = pSave->getDriver()->ID;
    entry.Title.Text = "_NEW_INCOMING_MEMBER_TITLE";
    entry.Title.Hashcode = kNewIncomingMemberTitleHashcode;
    entry.Text.Text = "_NEW_INCOMING_MEMBER_TEXT";
    entry.Text.Hashcode = kNewIncomingMemberTextHashcode;
    entry.Text.Params = {
        {"CLUBNAME",    pClubName      },
        {"PLAYER_NAME", member.Nickname}
    };
    entry.Kind = edNetNews::K_Club;
    entry.SubKind = 1u;
    entry.SpotHashcode = mail.Hashcode;
    entry.ClubName = pClubName;
    entry.TeamID = member.TeamID;
    entry.TargetID = member.UserID;
    if ( !gpOnline->getServices().sendCreateNews( pClubNewsPost, member.UserID,
                                                  member.TeamID, entry ) ) {
        return;
    }

    mail.bFlagged = true;
    SavedNewsList *pNews = pSave->getNewsList();
    const int32_t inviteIndex = pNews->findTeamInvite( mail.Param0 );
    if ( inviteIndex >= 0 ) {
        pNews->removeTeamInvite( inviteIndex );
    }
}

bool GMLiving::onFirstPersonMessage( const FlashMessage message ) {
    bool bSelected = false;
    switch ( message ) {
    case InteriorInteractor::kOpenInfos:
        bSelected = selectLivingMenu( kLivingMenuInfos, "diary" );
        break;
    case InteriorInteractor::kOpenETrade:
        bSelected = selectLivingMenu( kLivingMenuETrade, "trading" );
        break;
    default:
        return false;
    }

    if ( bSelected ) {
        firstPerson.resumeOnClipLabels(
            pFlashPlayer, "/",
            std::vector<const char *>( std::begin( kLivingIdleLabels ),
                                       std::end( kLivingIdleLabels ) ),
            [this]() { return !tradingMenu.isOpen() && bSceneResumeAllowed; },
            kLivingReturnLabel );
    }
    return true;
}

bool GMLiving::selectLivingMenu( const int32_t menuIndex,
                                 const char *pWhereFrom ) {
    const bool bIdle =
        pFlashPlayer != nullptr &&
        std::any_of( std::begin( kLivingIdleLabels ),
                     std::end( kLivingIdleLabels ),
                     [this]( const char *pLabel ) {
                         return pFlashPlayer->isClipAtLabel( "/", pLabel );
                     } );
    if ( !bIdle || pFlashPlayer->getVariableAsInt( "/:release_button" ) != 0 ) {
        return false;
    }

    FlashSounds *pSounds = gpFlash->getFlashSound();
    auto isLocked = [this]( const int32_t index ) {
        char variable[32];
        snprintf( variable, sizeof( variable ), "/menu:lock_%d", index );
        return pFlashPlayer->getVariableAsInt( variable ) != 0;
    };
    auto playLabel = [this]( const int32_t index, const char *pSubClip,
                             const char *pLabel, const bool bPlay ) {
        char path[64];
        snprintf( path, sizeof( path ), "/menu/c_0%d%s", index, pSubClip );
        FlashClip clip;
        if ( pFlashPlayer->getClipPlayer( path, &clip ) ) {
            clip.goToLabelAndPlay( pLabel, bPlay );
        }
    };

    const bool bLocked = isLocked( menuIndex );

    // Release
    pFlashPlayer->setVariableValue( "/:num_menu", menuIndex );
    pFlashPlayer->setVariableValue( "/:release_button", 1 );
    pFlashPlayer->setVariableValueNonLinked( "/:WhereFrom", pWhereFrom );
    pFlashPlayer->setVariableValue( "/:rent_test", 0 );
    pFlashPlayer->setVariableValueNonLinked( "/:AfterValid", "scene_change" );

    if ( bLocked ) {
        pSounds->playFrontEndSound( "wrong", 0, false );
        FlashClip message;
        if ( pFlashPlayer->getClipPlayer( "/message", &message ) ) {
            message.goToLabelAndPlay( "locked", true );
        }
        return false;
    }

    const int32_t numMenus = pFlashPlayer->getVariableAsInt( "/:nb_menus" );
    for ( int32_t i = 1; i <= numMenus; i++ ) {
        playLabel( i, "", isLocked( i ) ? "off_lock" : "off", false );
        playLabel( i, "/cart", "off", false );
    }
    playLabel( menuIndex, "", "on", false );

    pSounds->playFrontEndSound( "bigvalid", 0, false );
    playLabel( menuIndex, "", "up", false );
    playLabel( menuIndex, "/cart", "up", false );

    FlashClip root;
    if ( !pFlashPlayer->getClipPlayer( "/", &root ) ) {
        return false;
    }
    root.goToLabelAndPlay( "scene_change", true );
    return true;
}

void GMLiving::pause() {
    // FUN_007698b0
    firstPerson.leave();
    firstPerson.rearmAutoEnter();

    sceneLiving.suspend();

    newsWidget.detach();
    tradingMenu.detachObservers();

    GameModeScene::pause();
}

void GMLiving::destroy() {
    // FUN_00769bd0
    firstPerson.leave();

    mngNetResource.terminate();

    gpPlayerData->getLoadedSave()->getMailbox()->detachPictures();

    mngWorld.setDisableStreamingOnCar( false );

    tradingMenu.terminate();

    sceneLiving.pause();
    sceneLiving.getContent()->setModeActive( false );
    sceneLiving.terminate();

    StreamingManager *pStreaming = gpWorld->getStreamingManager();
    pStreaming->sectorManager.bNeedStreamUpdate = true;
    pStreaming->sectorManager.bDrawSector = false;

    pStreaming->areaGrid.bNeedStreamUpdate = true;
    pStreaming->areaGrid.bDrawArea = false;

    pStreaming->setActiveRenderLayers( 1 );

    GameModeWorldBase::destroy();
}

void GMLiving::restartLoopCinematic() {
    // FUN_007698f0
    StopActiveForegroundCinematic();

    if ( pCinematicLoop == nullptr ) {
        return;
    }

    pCinematicLoop->setGameModeInterface( this );
    pCinematicLoop->launchSpotCine( sceneLiving.getContent()->getSourceSpot(),
                                    0.0f );
}

bool GMLiving::executeAction( int32_t param_2, void *param_3, void *pData ) {
    // FUN_0076ab80
    if ( param_2 == CE_Stopping && pCinematicIntroE != nullptr &&
         pCinematicIntroE == param_3 ) {
        sceneLiving.resume();

        if ( gbEnteringLivingHub ) {
            gbEnteringLivingHub = false;
        }
    }

    return GameModeScene::executeAction( param_2, param_3, pData );
}

bool GMLiving::onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) {
    // FUN_00769c90
    switch ( *pMessage ) {
    case FlashMessage( "gofr" ): { // the "go driving" door
        gpScenaric->setDemoModeActive( false );
        requestExit();
        gpTestDriveInstance->setNextGameMode( GM_FreeRide );

        SpotMap *pSourceSpot = sceneLiving.getContent()->getSourceSpot();
        if ( pSourceSpot != nullptr ) {
            gpScenaric->setNextIntro( "level\\hawai\\spots\\", nullptr,
                                      "C_OUTRO", GM_FreeRide, pSourceSpot );
        }

        pFlashPlayer->stopClip( "/" );
        return true;
    }

    case FlashMessage( "gain" ): // the garage door
        transitionFlags &= ~0x20u;
        requestExit();
        gpTestDriveInstance->setNextGameMode( GM_Garage );
        pFlashPlayer->stopClip( "/" );
        return true;

    case FlashMessage( "avin" ): // the wardrobe door
        requestExit();
        gpTestDriveInstance->setNextGameMode( GM_Dressing );
        pFlashPlayer->stopClip( "/" );
        return true;

    case FlashMessage( "liou" ): // back out to the house exterior
        requestExit();
        gpTestDriveInstance->setNextGameMode( GM_Home );
        pFlashPlayer->stopClip( "/" );
        return true;

    case FlashMessage( "mahe" ): { // the mailbox help line
        char helpText[32];
        snprintf( helpText, sizeof( helpText ), "There's no new mail" );
        pFlashPlayer->setVariableValueNonLinked( "/:mails_help ", helpText );
        return true;
    }

    case FlashMessage( "rain" ): // ranking in
        bRadialMenuOpen = true;
        mngRankings.onMessage( pMessage );
        return true;

    case FlashMessage( "raou" ): // ranking out
        bRadialMenuOpen = false;
        mngRankings.onMessage( pMessage );
        return true;

    case FlashMessage( "rsdm" ):
        // Restart game with cheats enabled. NOTE: unreachable in retail game
        // (no flash movie send this message AFAIK)
        gpPlayerData->newGame( true );
        return true;

    case FlashMessage( "news" ): { // open a news item
        gpOnline->setNewsReaderOpen( true );

        SavedMailbox *pMailbox = gpPlayerData->getLoadedSave()->getMailbox();
        const int32_t newsIndex =
            pFlashPlayer->getVariableAsInt( "/:num_news" ) - 1;
        if ( newsIndex >= 0 ) {
            MailMessage *pMessage = pMailbox->getVisibleMessage( newsIndex );
            if ( pMessage->Category != 0 ) {
                pMessage->fillNewsLayout( pFlashPlayer );
                mngSpotPicture.setTarget(
                    pFlashPlayer, "ss_menu/news/news_layout/spot_datas/pict" );
                mngSpotPicture.showSpot( gpScenaric->getSpotList().getSpotMap(
                    pMessage->Hashcode ) );
            }
        }
        return true;
    }

    case FlashMessage( "nehe" ): // news item closed
    case FlashMessage( "newq" ):
        gpOnline->setNewsReaderOpen( false );
        return true;

    case FlashMessage( "nede" ): { // delete the selected news item
        SavedMailbox *pMailbox = gpPlayerData->getLoadedSave()->getMailbox();
        const int32_t newsIndex =
            pFlashPlayer->getVariableAsInt( "/:num_news" ) - 1;
        if ( pMailbox->getVisibleMessage( newsIndex )->Category != 0 ) {
            pMailbox->removeVisibleMessage( newsIndex );
        }
        return true;
    }

    case FlashMessage( "locs" ): { // locate the news item's spot on the map
        SavedMailbox *pMailbox = gpPlayerData->getLoadedSave()->getMailbox();
        const int32_t newsIndex =
            pFlashPlayer->getVariableAsInt( "/:num_news" ) - 1;
        const MailMessage *pMessage = pMailbox->getVisibleMessage( newsIndex );
        if ( pMessage->Category != 0 ) {
            pMessage->locateOnMap( pFlashPlayer );
        }
        return true;
    }

    case FlashMessage( "vgcd" ):
        if ( gpOnline->isNewsReaderOpen() ) {
            return true;
        }
        break;

    case FlashMessage( "answ" ):
        onClubAnswer();
        return true;

    default:
        break;
    }

    return tradingMenu.onMessage( pMessage ) ||
           mngCollection.onMessage( pMessage ) ||
           mngRankings.onMessage( pMessage );
}
