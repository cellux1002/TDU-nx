#include "shared.h"
#include "gm_drive_in.h"

#include "tdu_instance.h"

#include "ai/ai_road_query.h"
#include "core/format.h"
#include "core/binary_helpers.h"
#include "core/hash/crc32.h"
#include "core/time.h"
#include "database/gs_database.h"
#include "filesystem/gs_file.h"
#include "flash/flash_callbacks_register.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/implementation/flash_sprite.h"
#include "flash/modal_message_box.h"
#include "flash/movie_player.h"
#include "game/gs_tutorial.h"
#include "game/instant_challenge/gm_instant_challenge.h"
#include "game/mng_hud.h"
#include "game/mng_music.h"
#include "game/scenaric/avatar_manager.h"
#include "game/scenaric/entity/entity_avatar.h"
#include "game/scenaric/event_parameters.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/ige_file.h"
#include "game/scenaric/spots.h"
#include "game/vehicle/car_desc.h"
#include "game/vehicle/car_state.h"
#include "game/vehicle/gs_brand_car.h"
#include "game/vehicle/gs_car_display.h"
#include "game/vehicle/vehicle_base.h"
#include "online/gs_online.h"
#include "online/net/ed_net_config.h"
#include "online/net/ed_net_rpc.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "player_data/achievements_data.h"
#include "player_data/driver.h"
#include "player_data/saved_extra_challenges.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "render/camera/camera_game.h"
#include "render/camera/gs_camera.h"
#include "render/draw_list.h"
#include "render/mng_shadow.h"
#include "system/system_shared.h"
#include "world/gs_world.h"
#include "world/mng_ocean.h"
#include "world/mng_world.h"
#include "world/streaming_manager.h"
#include "world/weather/gs_weather.h"

static constexpr const char *kDriveInMovie = "DRIVE_IN";
static constexpr wchar_t kIGEContextDisplayName[] = L"Game Mode Editor Files";
static constexpr const char *kNoDriverName = "--";

// TDU_Menu (database 11)
static constexpr uint64_t kDownloadNameHashcode = 0x59a794ull;
static constexpr uint64_t kDownloadDoneHashcode = 0x5cb4d4ull;
static constexpr uint64_t kTransferErrorHashcode = 0x5e3b74ull;
static constexpr uint64_t kLaunchBusyHashcode = 0x5d5114ull;
static constexpr uint64_t kUploadNameHashcode = 0x5b2e34ull;
static constexpr uint64_t kUploadFileErrorHashcode = 0x5601fcull;
static constexpr uint64_t kUploadNoMoneyHashcode = 0x5b7c54ull;
static constexpr uint64_t kUploadUntestedHashcode = 0x57889cull;
static constexpr uint64_t kUploadTextRefusedHashcode = 0x5a43d4ull;
// Database 0
static constexpr uint64_t kOfficialCreatorHashcode = 0x38c9cbaull;
static constexpr uint64_t kNotEnoughMoneyHashcode = 0x37e19e2ull;
static constexpr uint64_t kHardcoreForbiddenHashcode = 0x38a04aaull;
static constexpr uint64_t kHardcoreOnlyHashcode = 0x37ac26aull;

static constexpr uint8_t kHardcoreForbidden = 1u; // record +0x88
static constexpr uint8_t kHardcoreOnly = 2u;
static constexpr int32_t kDefaultLevel = 7;
static constexpr int32_t kNumCups = 4;
static constexpr uint32_t kDownloadPopupMinMs = 3000u;

static uint32_t GetTickCountMs() {
    // FUN_00606ed0
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

static const char *GetMenuString( const uint64_t hashcode ) {
    return gpDatabase->getStringByHashcode( 11, hashcode );
}

static void ShowWarning( const uint64_t hashcode,
                         const int32_t databaseIndex,
                         const char *pDefaultMessage = nullptr ) {
    // FUN_009a03e0
    TestDrive::DisplayModalPrompt( false, hashcode, databaseIndex, nullptr,
                                   nullptr, nullptr, 0, pDefaultMessage, true,
                                   false, MPT_Warning, gpFlashMessageBox );
}

static void SetClipVisible( FlashPlayer *pPlayer,
                            const char *pClipPath,
                            const bool bVisible ) {
    FlashClip clip;
    if ( !pPlayer->getClipPlayer( pClipPath, &clip ) ) {
        return;
    }
    ScopedMutexLock lock = gpFlash->scopedLock();
    gpPreviousActiveFlashResource = gpActiveFlashResource;
    uint32_t &flags = clip.pSprite->getDisplayList()->getFlagsRW();
    if ( bVisible ) {
        flags |= 1u;
    } else {
        flags &= ~1u;
    }
}

static const char *GetBriefingText( EventParameters &eventParameters ) {
    // FUN_00738820
    GameParameterDBString &databaseDescription =
        eventParameters.getDatabaseDescription();
    return ( int32_t( databaseDescription.getValue() ) < 0 )
               ? eventParameters.getDescriptionBuffer()
               : databaseDescription.getDisplayText();
}

MngDriveIn::MngDriveIn()
    : MngFlash(), pOwner( nullptr ), pFlashPlayer( nullptr ) {
    // FUN_0079e060
}

bool MngDriveIn::initialize( TestDriveGameInstance * ) {
    // FUN_0063f2b0
    return true;
}

void MngDriveIn::terminate() {
    // FUN_0063f2b0
}

void MngDriveIn::reset() {
    // FUN_0079e0a0
    if ( gpMngShadow != nullptr ) {
        gpMngShadow->setReceiversEnabled( false );
    }

    uint32_t levelIndex = 0u;
    uint32_t movieIndex = 0u;
    if ( gpFlash->getFlashMovieIndex( &levelIndex, &movieIndex,
                                      kDriveInMovie ) ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( int32_t( levelIndex ),
                                                       int32_t( movieIndex ) );
        if ( pMovie != nullptr ) {
            pMovie->pEntityInstance = this;
        }
    }
    pFlashPlayer = gpFlash->getFlashPlayer( kDriveInMovie );
}

bool MngDriveIn::onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) {
    // FUN_0079e020
    if ( pOwner != nullptr && pOwner->onMessage( pMessage, pPlayer ) ) {
        return true;
    }
    // Widgets and the generic exits (MngFlash FUN_007188a0)
    return MngFlash::onMessage( pMessage, pPlayer );
}

void DriveInNetResource::onResourceComplete( const bool bSuccess ) {
    // FUN_0079bb00
    setResourceName( GetMenuString( bSuccess ? kDownloadDoneHashcode
                                             : kTransferErrorHashcode ) );
    if ( pOwner != nullptr ) {
        pOwner->onTransferFinished( this, bSuccess,
                                    bSuccess ? getTransferredSize() : 0u );
    }
}

DriveInIGECache::DriveInIGECache() : slots(), nextSlot( 0 ) {
    // FUN_007a1330
}

void DriveInIGECache::setOwner( GMDriveIn *pOwner ) {
    // FUN_007a1120
    for ( DriveInIGESlot &slot : slots ) {
        slot.Resource.setOwner( pOwner );
    }
}

void DriveInIGECache::reset() {
    // FUN_007a1070
    nextSlot = 0;
    for ( DriveInIGESlot &slot : slots ) {
        slot.ChallengeID = 0u;
        slot.State = DriveInIGESlot::S_Empty;
    }
}

DriveInIGESlot *DriveInIGECache::find( const uint32_t challengeID ) {
    // FUN_007a1090
    for ( DriveInIGESlot &slot : slots ) {
        if ( slot.ChallengeID == challengeID ) {
            return &slot;
        }
    }
    return nullptr;
}

DriveInIGESlot *
DriveInIGECache::findByResource( const MngNetResource *pResource ) {
    // FUN_007a10f0
    for ( DriveInIGESlot &slot : slots ) {
        if ( &slot.Resource == pResource ) {
            return &slot;
        }
    }
    return nullptr;
}

DriveInIGESlot *DriveInIGECache::acquire( const uint32_t challengeID ) {
    // FUN_007a1140
    DriveInIGESlot *pSlot = find( challengeID );
    if ( pSlot == nullptr ) {
        pSlot = &slots[nextSlot];
        pSlot->ChallengeID = challengeID;
        nextSlot = ( nextSlot + 1 ) % kNumSlots;
    }
    pSlot->State = DriveInIGESlot::S_Empty;
    pSlot->Resource.terminate();
    return pSlot;
}

void DriveInIGECache::cancelAll() {
    // FUN_007a1210
    for ( DriveInIGESlot &slot : slots ) {
        slot.Resource.terminate();
    }
}

void DriveInIGECache::tick( float deltaTime, float totalTime ) {
    // FUN_007a1290
    for ( DriveInIGESlot &slot : slots ) {
        slot.Resource.tick( deltaTime, totalTime );
    }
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
    pVehicle->setPostponedPause( 2 );
}

static Eigen::Vector4f GetDriveInSpotPosition() {
    const SpotMap *pSpot = gpScenaric->getDriveInData().pSpot;
    if ( pSpot == nullptr ) {
        return Eigen::Vector4f( 0.0f, 0.0f, 0.0f, 1.0f );
    }
    return Eigen::Vector4f( pSpot->X, pSpot->Y, pSpot->Z, 1.0f );
}

GMDriveIn::GMDriveIn()
    : GMLobbyBase(),
      IDatabaseListener(),
      pFlashPlayer( nullptr ),
      pSpotPictureMaterial( nullptr ),
      spotPictureBank(),
      mngDriveIn(),
      ownResource(),
      ownUploadCRC( 0u ),
      mngReflection(),
      challengeList(),
      uploadList(),
      sceneDriveIn(),
      igeCache(),
      bIGEContextOpened( false ),
      bLaunchPending( false ),
      launchRequestTime( 0u ),
      uploadState( US_Idle ),
      uploadIGESize( 0u ),
      bUploadWaiting( false ),
      bSceneStreamed( false ),
      tutorialHelpTime( 0u ),
      ownChallengePollTime( 0u ),
      bLaunchBlocked( false ),
      tutorialHelp( TH_None ),
      bOwnChallengeWatch( false ),
      bTutorialHelpPending( false ),
      bListHelpShown( false ),
      bUploadHelpShown( false ),
      bBriefingPending( false ),
      bDetailsShown( false ),
      bUploadPopupOpen( false ),
      bestDriverRequestID( 0 ),
      creatorRequestID( 0 ),
      pVehicleRestriction{},
      pBriefing{} {
    // FUN_0079efd0
    mngDriveIn.setOwner( this );
    ownResource.setOwner( this );
    challengeList.setOwner( this );
    uploadList.setOwner( this );
    igeCache.setOwner( this );
    setTransitionFlags( 0x27 );
    registerManager( &mngDriveIn );
    registerManager( &mngReflection );
}

GMDriveIn::~GMDriveIn() {
    // FUN_0079eea0
}

void GMDriveIn::initialize() {
    // FUN_007a0f50
    GameModeWorldBase::initialize();
    sceneDriveIn.loadBank();

    gpMngMusic->setPlayFlags( 1 );
    if ( gpMngWorld != nullptr ) {
        gpMngWorld->setDisableStreamingOnCar( true );
    }

    Eigen::Vector4f position = GetDriveInSpotPosition();
    gpWorld->setPlayerPosition( &position );
    gpScenaric->getLocalPlayer().setLastPosition( position );
    if ( gpMngOcean != nullptr ) {
        gbOceanEnabled = true;
    }

    const eGameMode activeGM = gpTestDriveInstance->getActiveGameMode();
    if ( activeGM > GM_Invalid && activeGM < GM_Count ) {
        gpWeather->setCurrentWeatherDesc(
            gpWeather->getWeatherDescName( activeGM ) );
    }
    gpWorld->setStreamingPosition( &position );

    bIGEContextOpened =
        gpFile->openContextAsCurrent( "IGE", kIGEContextDisplayName, true );
    spotPictureBank.setBuffer(
        TestDrive::AllocAligned( MapScreenshotBank::kBufferSize, 0x10 ) );
    bScenarioTutorialMustReactivateFlash = false;
}

void GMDriveIn::reset() {
    // FUN_0079f220
    GameModeScene::reset();
    gLobbyNetworkService.setDatabaseListener( this );

    pFlashPlayer = gpFlash->getFlashPlayer( kDriveInMovie );
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    DriveInData &data = gpScenaric->getDriveInData();
    data.ID = 0;
    data.Fee = 0;
    challengeList.setPlayer( pFlashPlayer, "/array_list" );
    uploadList.setPlayer( pFlashPlayer, "/array_upload" );
    mngDriveIn.addWidget( "scch", &challengeList );
    mngDriveIn.addWidget( "upch", &uploadList );

    CameraGame *pCamera =
        gpCamera->findCameraWithMode( 1, gpCamera->getBoundCarState() );
    if ( pCamera != nullptr ) {
        const Eigen::Vector4f cameraPosition( 0.0f, 0.0f, 0.0f, 1.0f );
        const Eigen::Vector4f cameraTarget( 0.0f, 0.0f, 1.0f, 1.0f );
        const Eigen::Vector4f cameraUp( 0.0f, 1.0f, 0.0f, 0.0f );
        pCamera->setPosition( cameraPosition );
        pCamera->setTarget( cameraTarget );
        pCamera->setUp( cameraUp );
        pCamera->updateMatrix( cameraPosition.head<3>(), cameraUp.head<3>(),
                               cameraTarget.head<3>() );
    }

    pSpot = gpScenaric->getSpotList().getWorldSpotChecked(
        gpScenaric->getCurrentSpotIndex() );
    bOwnChallengeWatch = true;
    gpOnline->sendCustomChallengeIsValid();

    PlaceLocalCarOnRoad( GetDriveInSpotPosition() );

    pFlashPlayer->setVariableValue(
        "/:MaxFeeDriveIn", uint32_t( gNetConfig.getInt( "DRIVEIN_MAX_FEE" ) ) );
    pFlashPlayer->setVariableValue(
        "/:MaxRewardDriveIn",
        uint32_t( gNetConfig.getInt( "DRIVEIN_MAX_BASE_REWARD" ) ) );
    pFlashPlayer->setVariableValue(
        "/:MaxDurationDriveIn",
        uint32_t( gNetConfig.getInt( "DRIVEIN_MAX_DURATION" ) ) );
}

void GMDriveIn::tick( float deltaTime, float totalTime ) {
    // FUN_007a0e40
    GameModeScene::tick( deltaTime, totalTime );
    sceneDriveIn.tickScene();
    ownResource.tick( deltaTime, totalTime );
    igeCache.tick( deltaTime, totalTime );
    if ( uploadList.isDirty() && uploadList.getListLength() > 0 ) {
        uploadList.tickSelection();
    }

    tickTutorialHelp();
    tickLaunch();
    tickBriefing();
    tickOwnChallenge();
    tickUpload();

    if ( !bSceneStreamed ) {
        const Eigen::Vector4f position = GetDriveInSpotPosition();
        if ( gpWorld->isStreamedAround( &position, true, true ) &&
             sceneDriveIn.getState() == SceneInterior::SIS_Live ) {
            onSceneStreamed();
            bSceneStreamed = true;
        }
    }
}

void GMDriveIn::onSceneStreamed() {
    // FUN_007a0e00
    RefreshIGEFileList( &gIGEFileRequest, false, false );
    uploadList.refreshFiles();
    setupCarPark();
    installCinematics( sceneDriveIn.getSourceSpot(), &sceneDriveIn.getBank() );
}

void GMDriveIn::setupCarPark() {
    // FUN_0079da80
    CarDesc *pCurrentCar = gpPlayerData->getCurrentCar();
    gpBrandCar->reserveSlots( 1 );

    LocalPlayer &localPlayer = gpScenaric->getLocalPlayer();
    CarState *pLocalCar = localPlayer.getCarState();
    if ( pLocalCar == nullptr ) {
        RespawnLocalPlayerCar( gpWorld->getPreviousTransform() );
        pLocalCar = localPlayer.getCarState();
        if ( pLocalCar == nullptr ) {
            return;
        }
    } else {
        PhysicsVehicle *pPhysicsVehicle = pLocalCar->getPhysicsVehicle();
        if ( pPhysicsVehicle != nullptr ) {
            PhysicsLock lock;
            pPhysicsVehicle->setPostponedPause( 2 );
        }

        VehicleBase *pVehicleBase = pLocalCar->getVehicleInstance();
        if ( pVehicleBase != nullptr &&
             ( pVehicleBase->getType() == VehicleBase::eType::VBT_Car ||
               pVehicleBase->getType() == VehicleBase::eType::VBT_Bike ) ) {
            GSCarDisplay::SetRealTimeEnvMappedCar( pVehicleBase );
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
                if ( gpScenaric->placeDriver( pLocalCar,
                                              pAvatar->getDriver() ) ) {
                    pAvatar->addInstanceReference();
                } else {
                    avatarManager.releaseAvatar( pAvatar );
                }
            }
        }
    }

    if ( pCurrentCar != nullptr && pCurrentCar->isValid() &&
         pLocalCar->getVehicleInstance() != nullptr ) {
        pLocalCar->getVehicleInstance()->applyGaragePaint( *pCurrentCar );
    }
    gpPlayerData->applyDrivingOptions();
    gpCamera->setDrivingOptions( gpPlayerData->getCameraShake(),
                                 gpPlayerData->getRadialBlurIntensity() );
    pLocalCar->openConvertibleWindows();
}

void GMDriveIn::tickTutorialHelp() {
    // FUN_007a0220
    if ( !bTutorialHelpPending || pFlashPlayer == nullptr ) {
        return;
    }
    bTutorialHelpPending = false;
    if ( tutorialHelp == TH_List && !bListHelpShown ) {
        bListHelpShown = true;
        gpTutorial->displayHelp( pFlashPlayer, TH_List );
    } else if ( tutorialHelp == TH_Upload && !bUploadHelpShown ) {
        bUploadHelpShown = true;
        gpTutorial->displayHelp( pFlashPlayer, TH_Upload );
    }
}

void GMDriveIn::tickOwnChallenge() {
    // FUN_0079e550
    DriveInData &data = gpScenaric->getDriveInData();
    if ( data.bOwnAnswered && bOwnChallengeWatch && !hasRequestedExit() ) {
        refreshOwnChallenge();
        data.bOwnAnswered = false;
    }

    const uint32_t nowMs = GetTickCountMs();
    if ( nowMs - ownChallengePollTime < kOwnChallengePollMs ) {
        return;
    }
    ownChallengePollTime = nowMs;
    gpOnline->sendCustomChallengeIsValid();
}

void GMDriveIn::refreshOwnChallenge() {
    // FUN_0079e440
    FlashPlayer *pDriveInMovie = gpFlash->getFlashPlayer( kDriveInMovie );
    if ( pDriveInMovie == nullptr ) {
        return;
    }
    const DriveInData &data = gpScenaric->getDriveInData();
    const char *pState = "3";
    if ( gpOnline->getServices().isDriveInAvailable() ) {
        if ( !data.bOwnValid ) {
            pState = "1";
        } else {
            pState = ( data.Popularity == 0u ) ? "2" : "0";
        }
    }
    pDriveInMovie->setVariableValueNonLinked( "/:IsUploadOK", pState );
}

void GMDriveIn::openPanel( const eTutorialHelp panel ) {
    // FUN_0079e6f0
    tutorialHelp = panel;
    if ( pFlashPlayer != nullptr ) {
        pFlashPlayer->setVariableValue( "/:InfosLoaded", 0 );
    }
    tutorialHelpTime = GetTickCountMs();
    bTutorialHelpPending = true;
}

void GMDriveIn::resetIGECache() {
    // FUN_007a1070 (inlined)
    igeCache.reset();
}

void GMDriveIn::hideDetails() {
    // FUN_0079e8c0
    gFlashCallbacksRegister.removeAllSynonyms(
        &GMDriveIn::SpotPictureDrawCallback );
    pSpotPictureMaterial = nullptr;
    spotPictureBank.release();
    if ( pFlashPlayer == nullptr ) {
        return;
    }
    pFlashPlayer->setVariableValueNonLinked( "/:WhatSpot", "" );
    pFlashPlayer->setVariableValue( "/:InfosLoaded", 1 );
}

void GMDriveIn::requestDetails( const DriveInChallengeRecord &selected ) {
    // FUN_007a0ba0
    const edNetCustomChallenge::ListRecord &record = selected.Record;
    DriveInData &data = gpScenaric->getDriveInData();

    DriveInIGESlot *pSlot = igeCache.find( record.ChallengeID );
    if ( pSlot != nullptr && pSlot->State == DriveInIGESlot::S_Loaded ) {
        data.ID = int32_t( record.ChallengeID );
        applyDetails( record.ChallengeID, false );
        loadSpotPicture();
        return;
    }

    pSlot = igeCache.acquire( record.ChallengeID );
    DriveInNetResource &resource = pSlot->Resource;
    resource.setDownloadTitle( GetMenuString( kDownloadNameHashcode ) );
    resource.setResourceName( GetMenuString( kDownloadNameHashcode ) );
    resource.setUpload( false );
    resource.setShowPopup( false );
    resource.setPopupMinDuration( kDownloadPopupMinMs );
    resource.setOwnsBuffer( false );
    data.ID = int32_t( record.ChallengeID );

    char fileName[0x20];
    if ( record.bFileByID ) {
        snprintf( fileName, sizeof( fileName ), "CC%05d", record.ChallengeID );
    } else {
        strncpy( fileName, edNetCustomChallenge::kFileName,
                 sizeof( fileName ) - 1u );
        fileName[sizeof( fileName ) - 1u] = '\0';
    }
    resource.startDownload( fileName, record.CreatorID, pSlot->pData,
                            DriveInIGESlot::kBufferSize, false );
}

void GMDriveIn::applyDetails( const uint32_t challengeID,
                              const bool bRequireLoaded ) {
    // FUN_007a01d0
    DriveInIGESlot *pSlot = igeCache.find( challengeID );
    if ( pSlot == nullptr ) {
        return;
    }
    if ( pSlot->State == DriveInIGESlot::S_Loaded || !bRequireLoaded ) {
        fillDetails( pSlot, nullptr );
    }
}

void GMDriveIn::fillDetails( const DriveInIGESlot *pSlot,
                             const DriveInUploadEntry *pUploadEntry ) {
    // FUN_0079fe90
    if ( pFlashPlayer == nullptr ) {
        return;
    }
    pFlashPlayer->setVariableValue( "/:InfosLoaded", 0 );
    if ( pSlot == nullptr && pUploadEntry == nullptr ) {
        hideDetails();
        return;
    }

    EventParameters eventParameters;
    if ( pSlot != nullptr ) {
        ParseIGEFile( &eventParameters, pSlot->pData, nullptr, &mngActor,
                      pSlot->Size, true );
    } else {
        // FUN_00802280 (IGE context opened as current) / FUN_00802450
        LoadUserIGEFile( nullptr, &mngActor, pUploadEntry->pFileName,
                         &eventParameters, true );
    }

    eventParameters.setNameVariable( pFlashPlayer, "/:SpotName" );
    pFlashPlayer->setVariableValue( "/:MyCup", kNumCups );
    pFlashPlayer->setVariableValue( "/:WhatCup", kNumCups );

    const int32_t gameType = eventParameters.getGameType();
    const char *pGameTypeName =
        ( gameType > 7 ) ? nullptr
                         : GMInstantChallenge::GetGameModeName( gameType );
    pFlashPlayer->setVariableValueNonLinked(
        "/:WhatSpot", ( pGameTypeName != nullptr ) ? pGameTypeName : "" );
    pFlashPlayer->setVariableValueNonLinked( "/:Adress", "" );
    pFlashPlayer->setVariableValueNonLinked( "/:Distance", "" );
    pFlashPlayer->setVariableValue(
        "/:IsSolo",
        ( eventParameters.getSpotType() == EventParameters::EST_Solo ) ? 1
                                                                       : 0 );

    const int32_t level = int32_t( eventParameters.getLevel().getValue() );
    pFlashPlayer->setVariableValue( "/:Level",
                                    ( level != 0 ) ? level : kDefaultLevel );

    eventParameters.buildVehicleRestrictionText(
        pVehicleRestriction, kVehicleRestrictionLength, false );
    eventParameters.setGroupRestrictionVars( pFlashPlayer );
    pFlashPlayer->setVariableValue( "/:vehicle_restriction",
                                    pVehicleRestriction );

    char rewardText[64];
    if ( pSlot != nullptr ) {
        const edNetCustomChallenge::ListRecord &record =
            challengeList.getSelectedRecord().Record;
        pFlashPlayer->setVariableValue( "/:IsSpecialEvent",
                                        record.bFileByID ? 1 : 0 );
        FormatMoneyString( rewardText, int32_t( record.Reward ) );
    } else {
        pFlashPlayer->setVariableValue( "/:IsSpecialEvent", 0 );
        FormatMoneyString( rewardText, int32_t( pUploadEntry->Reward ) );
    }
    pFlashPlayer->setVariableValueNonLinked( "/:GoldReward", rewardText );

    bool bLevelTooLow = false;
    bool bCurrentCarOK = false;
    bool bOtherCarOK = false;
    eventParameters.checkRequirements( &bLevelTooLow, &bCurrentCarOK,
                                       &bOtherCarOK );
    pFlashPlayer->setVariableValue( "/:IsLevelOK", bLevelTooLow ? 0 : 1 );
    pFlashPlayer->setVariableValue( "/:IsCarOK",
                                    ( bCurrentCarOK || bOtherCarOK ) ? 1 : 0 );
    pFlashPlayer->setVariableValue( "/:InfosLoaded", 1 );
}

void GMDriveIn::refreshDetails() {
    // FUN_007a0520
    if ( pFlashPlayer != nullptr ) {
        pFlashPlayer->setVariableValue( "/:InfosLoaded", 0 );
    }
    if ( tutorialHelp != TH_List ) {
        const DriveInUploadEntry *pEntry = uploadList.getSelectedEntry();
        if ( pEntry != nullptr ) {
            fillDetails( nullptr, pEntry );
        } else {
            hideDetails();
        }
        return;
    }

    if ( challengeList.getListLength() <= 0 ) {
        if ( !challengeList.isLoading() ) {
            hideDetails();
        }
        return;
    }

    DriveInIGESlot *pSlot =
        igeCache.find( challengeList.getSelectedRecord().Record.ChallengeID );
    if ( pSlot != nullptr && pSlot->State == DriveInIGESlot::S_Loaded ) {
        fillDetails( pSlot, nullptr );
    }
}

void GMDriveIn::setCreatorCard( const char *pName, const bool bShow ) {
    // FUN_0079e820
    if ( pFlashPlayer == nullptr ) {
        return;
    }
    pFlashPlayer->setVariableValue( "/:IsCreatorCard", bShow ? 1u : 0u );
    pFlashPlayer->setVariableValueNonLinked( "/:name_creator", pName );
    SetClipVisible( pFlashPlayer, "/array_list/details/creator", bShow );
}

void GMDriveIn::setBestDriverCard( const char *pName, const bool bShow ) {
    // FUN_0079e780
    if ( pFlashPlayer == nullptr ) {
        return;
    }
    pFlashPlayer->setVariableValue( "/:IsBestDriverCard", bShow ? 1u : 0u );
    pFlashPlayer->setVariableValueNonLinked( "/:best_driver", pName );
    SetClipVisible( pFlashPlayer, "/array_list/details/best_driver", bShow );
}

void GMDriveIn::showDetails() {
    // FUN_0079e910
    bDetailsShown = true;
    challengeList.setInputEnabled( false );
    const edNetCustomChallenge::ListRecord &record =
        challengeList.getSelectedRecord().Record;

    setBestDriverCard( kNoDriverName, false );
    if ( record.BestDriverID != 0u ) {
        bestDriverRequestID =
            gpOnline->sendGetDriverInfos( record.BestDriverID );
    }

    setCreatorCard( kNoDriverName, false );
    if ( !record.bFileByID ) {
        creatorRequestID = gpOnline->sendGetDriverInfos( record.CreatorID );
    } else if ( pFlashPlayer != nullptr ) {
        pFlashPlayer->setVariableValue(
            "/:name_creator",
            gpDatabase->getStringByHashcode( 0, kOfficialCreatorHashcode ) );
    }

    if ( pFlashPlayer == nullptr ) {
        return;
    }

    char scoreText[32];
    FormatDriveInScore( scoreText, sizeof( scoreText ), record.GameType,
                        record.BestScore );
    pFlashPlayer->setVariableValueNonLinked( "/:best_score", scoreText );

    const CarConfig *pBestCar = nullptr;
    for ( const CarConfig &car : gpDatabase->getCarList() ) {
        if ( uint32_t( car.Hash ) == record.BestCarID ) {
            pBestCar = &car;
            break;
        }
    }
    if ( pBestCar != nullptr ) {
        pFlashPlayer->setVariableValue( "/:best_car",
                                        pBestCar->FullName.c_str() );
    } else {
        pFlashPlayer->setVariableValueNonLinked( "/:best_car", "" );
    }

    strcpy( pBriefing, kNoDriverName );
    pFlashPlayer->setVariableValue( "/:Briefing", pBriefing );
    bBriefingPending = true;
    pFlashPlayer->setVariableValue( "/:Popularity", record.Popularity );
}

void GMDriveIn::tickBriefing() {
    // FUN_0079ede0
    const DriveInData &data = gpScenaric->getDriveInData();
    if ( !bBriefingPending || data.ID == 0 ) {
        return;
    }
    DriveInIGESlot *pSlot = igeCache.find( uint32_t( data.ID ) );
    if ( pSlot == nullptr || pSlot->State != DriveInIGESlot::S_Loaded ) {
        return;
    }
    bBriefingPending = false;

    EventParameters eventParameters;
    if ( !ParseIGEFile( &eventParameters, pSlot->pData, nullptr, &mngActor,
                        pSlot->Size, true ) ) {
        return;
    }
    strncpy( pBriefing, GetBriefingText( eventParameters ), kBriefingLength );
    pBriefing[kBriefingLength] = '\0';
    if ( pFlashPlayer != nullptr ) {
        pFlashPlayer->setVariableValue( "/:Briefing", pBriefing );
    }
}

void GMDriveIn::loadSpotPicture() {
    // FUN_007a07b0
    if ( spotPictureBank.isReady() ) {
        pSpotPictureMaterial = nullptr;
        spotPictureBank.release();
    }
    if ( spotPictureBank.isLoading() || spotPictureBank.isReady() ||
         pSpot == nullptr ) {
        return;
    }

    char sourceName[9] = {};
    memcpy( sourceName, &pSpot->SourceHashcode,
            sizeof( pSpot->SourceHashcode ) );

    GridPos2D sectorCell;
    GridPos2D areaCell;
    gpWorld->getStreamingManager()->sectorManager.computeCell(
        Eigen::Vector4f( pSpot->X, pSpot->Y, pSpot->Z, 1.0f ), sectorCell,
        areaCell );

    char bankName[0x40];
    snprintf( bankName, sizeof( bankName ), "%s_%d%d%d%d", sourceName,
              areaCell.posX, areaCell.posY, sectorCell.posX, sectorCell.posY );
    spotPictureBank.load( bankName, MapScreenshotBank::C_Spots,
                          &GMDriveIn::OnSpotPictureLoaded, this );
}

bool GMDriveIn::OnSpotPictureLoaded( MapScreenshotBank *pBank,
                                     void *pUserData ) {
    // FUN_0079e430 / FUN_0079e3e0
    if ( pBank == nullptr ) {
        return true;
    }
    GMDriveIn *pGameMode = static_cast<GMDriveIn *>( pUserData );
    pGameMode->pSpotPictureMaterial =
        pBank->isReady() ? pBank->getMaterial() : nullptr;
    if ( pGameMode->pSpotPictureMaterial != nullptr ) {
        gFlashCallbacksRegister.add(
            "picture", &GMDriveIn::SpotPictureDrawCallback, pGameMode );
    }
    return true;
}

void GMDriveIn::SpotPictureDrawCallback( FlashRECT * /*pViewport*/,
                                         float /*depth*/,
                                         DrawList *pDrawList,
                                         void *pUserData,
                                         FlashResource *pResource,
                                         const char * /*pClipName*/ ) {
    // FUN_0079e320
    GMDriveIn *pGameMode = static_cast<GMDriveIn *>( pUserData );
    if ( pGameMode->pFlashPlayer == nullptr ) {
        return;
    }

    FlashClip pictureClip;
    if ( !pGameMode->pFlashPlayer->getClipPlayer( "spotname/picture",
                                                  &pictureClip ) ) {
        return;
    }

    FlashRECT viewport;
    pictureClip.getPropertyViewport( eFlashProperty::FP_Viewport, viewport );
    if ( pGameMode->pSpotPictureMaterial == nullptr ) {
        return;
    }

    pDrawList->setActiveMaterial( pGameMode->pSpotPictureMaterial );
    pDrawList->setDiffuse( 0, 0xffffffffu );
    DrawGaugeQuad( 0.0f, 0.0f, 1.0f, 1.0f, viewport.X, viewport.Y,
                   viewport.X + viewport.Width, viewport.Y + viewport.Height,
                   pResource );
}

void GMDriveIn::resetLaunchButtons() {
    if ( pFlashPlayer == nullptr ) {
        return;
    }
    pFlashPlayer->showFrame( "open", "title", true );
    pFlashPlayer->showFrame( "solo", "/", true );
}

void GMDriveIn::launchChallenge() {
    // FUN_0079f540
    if ( bLaunchBlocked ) {
        resetLaunchButtons();
        ShowWarning( kLaunchBusyHashcode, 11 );
        return;
    }

    DriveInData &data = gpScenaric->getDriveInData();
    if ( data.ID == 0 ) {
        resetLaunchButtons();
        return;
    }

    const edNetCustomChallenge::ListRecord &record =
        challengeList.getSelectedRecord().Record;
    if ( record.Hardcore != 0u && gpPlayerData->hasHardcoreMode() ) {
        if ( record.Hardcore == kHardcoreForbidden && gbSimuModeEnabled ) {
            resetLaunchButtons();
            ShowWarning( kHardcoreForbiddenHashcode, 0,
                         "_Entry in this challenge is not allowed to players "
                         "in Hardcore mode" );
            return;
        }
        if ( record.Hardcore == kHardcoreOnly && !gbSimuModeEnabled ) {
            resetLaunchButtons();
            ShowWarning( kHardcoreOnlyHashcode, 0,
                         "_Entry in this challenge is restricted to players "
                         "in Hardcore mode" );
            return;
        }
    }

    const uint32_t money =
        gpPlayerData->getLoadedSave()->getDriver()->getMoney();
    if ( int32_t( money ) < data.Fee ) {
        ShowWarning( kNotEnoughMoneyHashcode, 0 );
        resetLaunchButtons();
        return;
    }

    DriveInIGESlot *pSlot = igeCache.find( uint32_t( data.ID ) );
    if ( pSlot == nullptr || pSlot->State == DriveInIGESlot::S_Empty ) {
        showLaunchWaiting();
        return;
    }

    data.BestScore = record.BestScore;
    data.BestDriverID = record.BestDriverID;
    data.BestCarID = record.BestCarID;
    data.GameType = record.GameType;
    gpScenaric->setCustomChallengeIGE( pSlot->pData, pSlot->Size );

    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    eventParameters.setRequestedName( "CUSTOMCHA" );
    eventParameters.setSource( EventParameters::ES_CustomChallenge );
    eventParameters.setField124( 0x1020304 );
    gpScenaric->setFromDriveIn( true );
    requestExit();
    gpTestDriveInstance->setNextGameMode( GM_Lobby );
}

void GMDriveIn::showLaunchWaiting() {
    // FUN_0079e5b0
    if ( bLaunchPending ) {
        return;
    }
    FlashPlayer *pGeneral = gpFlash->getFlashPlayer( "GENERAL" );
    if ( pGeneral == nullptr ) {
        return;
    }
    bLaunchPending = true;
    launchRequestTime = GetTickCountMs();
    pGeneral->setVariableValue( "/:msg",
                                GetMenuString( kDownloadNameHashcode ) );
    pGeneral->showFrame( "waiting_more", "/waiting", true );
}

void GMDriveIn::stopLaunchWaiting() {
    // FUN_0079e2d0
    if ( !bLaunchPending ) {
        return;
    }
    bLaunchPending = false;
    FlashPlayer *pGeneral = gpFlash->getFlashPlayer( "GENERAL" );
    if ( pGeneral != nullptr ) {
        pGeneral->showFrame( "w_out", "/waiting", false );
    }
}

bool GMDriveIn::tickLaunch() {
    // FUN_007a03f0
    if ( !bLaunchPending ) {
        return true;
    }
    if ( bLaunchBlocked ) {
        stopLaunchWaiting();
        resetLaunchButtons();
        ShowWarning( kLaunchBusyHashcode, 11 );
        return false;
    }

    const uint32_t elapsedMs = GetTickCountMs() - launchRequestTime;
    if ( elapsedMs < kLaunchPollDelayMs ) {
        return true;
    }

    const DriveInIGESlot *pSlot =
        igeCache.find( uint32_t( gpScenaric->getDriveInData().ID ) );
    if ( pSlot != nullptr && pSlot->State == DriveInIGESlot::S_Loaded ) {
        stopLaunchWaiting();
        launchChallenge();
        return true;
    }
    if ( elapsedMs > kLaunchTimeoutMs ) {
        stopLaunchWaiting();
        resetLaunchButtons();
        ShowWarning( kTransferErrorHashcode, 11 );
        return false;
    }
    return true;
}

void GMDriveIn::cancelTransfers() {
    // FUN_0079e280
    ownResource.terminate();
    igeCache.cancelAll();
}

void GMDriveIn::pause() {
    // FUN_007a0710
    bOwnChallengeWatch = false;
    cancelTransfers();
    gLobbyNetworkService.setDatabaseListener( nullptr );
    CarState *pDriverCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pDriverCar != nullptr ) {
        // FUN_0079d880
        ReleaseLocalPlayerDriver( pDriverCar );
    }

    mngDriveIn.removeWidget( &challengeList );
    mngDriveIn.removeWidget( &uploadList );
    GameModeScene::pause();

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar != nullptr && pLocalCar->getPhysicsVehicle() != nullptr ) {
        PhysicsLock lock;
        pLocalCar->getPhysicsVehicle()->setPostponedPause( 1 );
    }
}

void GMDriveIn::destroy() {
    // FUN_0079fdb0
    if ( bIGEContextOpened ) {
        gpFile->closeCurrentContext();
    }
    bIGEContextOpened = false;
    gFlashCallbacksRegister.removeAllSynonyms(
        &GMDriveIn::SpotPictureDrawCallback );
    pSpotPictureMaterial = nullptr;
    pFlashPlayer = nullptr;
    spotPictureBank.release();
    if ( spotPictureBank.getBuffer() != nullptr ) {
        TestDrive::FreeAligned( spotPictureBank.getBuffer() );
        spotPictureBank.setBuffer( nullptr );
    }
    sceneDriveIn.terminate();
    mngWorld.setDisableStreamingOnCar( false );

    StreamingManager *pStreaming = gpWorld->getStreamingManager();
    pStreaming->sectorManager.bNeedStreamUpdate = true;
    pStreaming->sectorManager.bDrawSector = false;
    pStreaming->areaGrid.bNeedStreamUpdate = true;
    pStreaming->areaGrid.bDrawArea = false;
    pStreaming->setActiveRenderLayers( 1 );

    GameModeWorldBase::destroy();
}

bool GMDriveIn::onMessage( FlashMessage *pMessage, FlashPlayer * /*pPlayer*/ ) {
    // FUN_007a0630
    switch ( *pMessage ) {
    case FlashMessage( "crcd" ):
    case FlashMessage( "bdcd" ):
        return true;
    case FlashMessage( "cdou" ):
        bDetailsShown = false;
        bBriefingPending = false;
        challengeList.setInputEnabled( true );
        return true;
    case FlashMessage( "dech" ):
        showDetails();
        return true;
    case FlashMessage( "goch" ):
        launchChallenge();
        return true;
    case FlashMessage( "spin" ):
        refreshDetails();
        return true;
    case FlashMessage( "upin" ):
        bUploadPopupOpen = true;
        return true;
    case FlashMessage( "upou" ):
        bUploadPopupOpen = false;
        return true;
    case FlashMessage( "upch" ):
        requestUpload();
        return true;
    default:
        return false;
    }
}

void GMDriveIn::onActionComplete( const uint16_t replyID,
                                  const uint8_t status,
                                  const int32_t requestID ) {
    // FUN_0079ed00
    if ( hasRequestedExit() ) {
        return;
    }
    if ( replyID == edNetRPC::AGetDriverInfos() && status == 1u ) {
        const char *pName =
            gpPlayerData->getLoadedSave()->getDriverInfos()->pName;
        if ( creatorRequestID == requestID ) {
            setCreatorCard( pName, true );
        }
        if ( bestDriverRequestID == requestID ) {
            setBestDriverCard( pName, true );
        }
    }
    if ( replyID == edNetRPC::ACustomChallengeCount() ) {
        challengeList.onCountAnswer();
    }
    if ( replyID == edNetRPC::ACustomChallengeList() ) {
        challengeList.onListAnswer();
    }
    if ( replyID == edNetRPC::ALoginChanged() && bDetailsShown ) {
        showDetails();
    }
}

void GMDriveIn::onRequestFailed( const int32_t /*requestID*/ ) {
    // FUN_0079ec20
    // NOP (deadcode)
}

void GMDriveIn::onTransferFinished( DriveInNetResource *pResource,
                                    const bool bSuccess,
                                    const uint32_t size ) {
    // FUN_007a08a0
    if ( hasRequestedExit() ) {
        return;
    }
    bOwnChallengeWatch = true;
    if ( pResource->isUpload() ) {
        onOwnUploadFinished( bSuccess );
        return;
    }
    if ( !bSuccess ) {
        return;
    }

    DriveInIGESlot *pSlot = igeCache.findByResource( pResource );
    if ( pSlot == nullptr ) {
        return;
    }
    pSlot->Size = size;
    if ( int32_t( pSlot->ChallengeID ) == gpScenaric->getDriveInData().ID ) {
        applyDetails( pSlot->ChallengeID, false );
        loadSpotPicture();
    }
    pSlot->State = DriveInIGESlot::S_Loaded;
}

void GMDriveIn::resetUploadButton() {
    if ( pFlashPlayer != nullptr ) {
        pFlashPlayer->showFrame( "upload", "/", true );
    }
}

static uint32_t ReadMovieAmount( FlashPlayer *pPlayer, const char *pVariable ) {
    // FUN_004409c0 + FUN_00718f20
    char text[0x40] = {};
    pPlayer->getVariableAsString( pVariable, text );
    return uint32_t( int64_t( StringToFloat( text ) ) );
}

void GMDriveIn::requestUpload() {
    // FUN_0079f9d0
    if ( pFlashPlayer == nullptr ) {
        return;
    }
    const uint32_t reward = ReadMovieAmount( pFlashPlayer, "/:reward_cha" );
    bOwnChallengeWatch = false;
    uploadState = US_Idle;
    OTDU_LOG_INFO( "Drive-in upload requested: reward %u, money %u\n", reward,
                   gpPlayerData->getLoadedSave()->getDriver()->getMoney() );

    if ( !gpOnline->getServices().isDriveInAvailable() ) {
        refreshOwnChallenge();
        resetUploadButton();
        return;
    }

    const DriveInUploadEntry *pEntry = uploadList.getSelectedEntry();
    if ( pEntry == nullptr ) {
        ShowWarning( kUploadFileErrorHashcode, 11 );
        resetUploadButton();
        return;
    }
    if ( gpPlayerData->getLoadedSave()->getDriver()->getMoney() < reward ) {
        ShowWarning( kUploadNoMoneyHashcode, 11 );
        resetUploadButton();
        return;
    }
    if ( pEntry->bTested == 0u ) {
        ShowWarning( kUploadUntestedHashcode, 11 );
        resetUploadButton();
        return;
    }

    gpScenaric->releaseIGEBuffer();
    char fileName[0x80];
    snprintf( fileName, sizeof( fileName ), "%s.%s", pEntry->pFileName, "IGE" );
    void *pContent = nullptr;
    uint32_t size = 0u;
    bool bLoaded = gpFile->loadFileFromContext(
        bIGEContextOpened ? "CURRENT" : "IGE", fileName, &pContent, &size );
    if ( bLoaded ) {
        // CRC32 of the payload at +4, CRC32 of the rest at +0
        const uint8_t *pBytes = static_cast<const uint8_t *>( pContent );
        bLoaded = size >= 8u &&
                  ReadUint32( pBytes + 4 ) ==
                      TestDriveCRC32Unfolded( pBytes + 8, size - 8u ) &&
                  ReadUint32( pBytes ) ==
                      TestDriveCRC32Unfolded( pBytes + 4, size - 4u );
        if ( bLoaded ) {
            uploadIGESize = size - 8u;
            void **ppIGEBuffer = gpScenaric->getIGEBufferPointer();
            *ppIGEBuffer = TestDrive::Alloc( uploadIGESize );
            memcpy( *ppIGEBuffer, pBytes + 8, uploadIGESize );
        }
    }
    if ( pContent != nullptr ) {
        TestDrive::Free( pContent );
    }
    if ( !bLoaded ) {
        ShowWarning( kUploadFileErrorHashcode, 11 );
        resetUploadButton();
        return;
    }

    EventParameters eventParameters;
    if ( !ParseIGEFile( &eventParameters, gpScenaric->getIGEBuffer(), nullptr,
                        &mngActor, uploadIGESize, true ) ) {
        ShowWarning( kUploadFileErrorHashcode, 11 );
        resetUploadButton();
        return;
    }

    gpOnline->resetStringCheck();
    uploadState = US_Checking;
    char text[0x100];
    snprintf( text, sizeof( text ), "%s.%s", pEntry->pName,
              GetBriefingText( eventParameters ) );
    startTextCheck( text );
}

void GMDriveIn::startTextCheck( const char *pText ) {
    // FUN_0079e640
    if ( pText == nullptr ) {
        uploadState = US_Rejected;
        return;
    }
    FlashPlayer *pGeneral = gpFlash->getFlashPlayer( "GENERAL" );
    if ( pGeneral != nullptr ) {
        bUploadWaiting = true;
        launchRequestTime = GetTickCountMs();
        pGeneral->setVariableValue( "/:msg",
                                    GetMenuString( kDownloadNameHashcode ) );
        pGeneral->showFrame( "waiting_more", "/waiting", true );
    }
    gpOnline->sendCheckString( gpPlayerData->getLoadedSave()->getDriver()->ID,
                               pText );
}

void GMDriveIn::stopUploadWaiting() {
    if ( !bUploadWaiting ) {
        return;
    }
    FlashPlayer *pGeneral = gpFlash->getFlashPlayer( "GENERAL" );
    if ( pGeneral == nullptr ) {
        return;
    }
    bUploadWaiting = false;
    pGeneral->showFrame( "w_out", "/waiting", false );
}

void GMDriveIn::tickUpload() {
    // FUN_007a02a0
    switch ( uploadState ) {
    case US_Checking: {
        const GSOnline::StringCheck &check = gpOnline->getStringCheck();
        if ( !check.bDone || !check.bAnswered ) {
            return;
        }
        uploadState =
            ( check.bSuccess && !check.bProfane ) ? US_Accepted : US_Rejected;
        return;
    }
    case US_Rejected:
        stopUploadWaiting();
        uploadState = US_Idle;
        ShowWarning( kUploadTextRefusedHashcode, 11 );
        resetUploadButton();
        return;
    case US_Accepted:
        stopUploadWaiting();
        uploadState = US_Idle;
        startOwnUpload();
        return;
    default:
        return;
    }
}

void GMDriveIn::startOwnUpload() {
    // FUN_0079f8b0
    const DriveInUploadEntry *pEntry = uploadList.getSelectedEntry();
    if ( pEntry == nullptr ) {
        ShowWarning( kUploadFileErrorHashcode, 11 );
        resetUploadButton();
        return;
    }

    ownResource.setDownloadTitle( pEntry->pName );
    ownResource.setResourceName( GetMenuString( kUploadNameHashcode ) );
    ownResource.setUpload( true );
    ownResource.setShowPopup( true );
    ownResource.setPopupMinDuration( kDownloadPopupMinMs );
    ownResource.setOwnsBuffer( false );

    DriveInData &data = gpScenaric->getDriveInData();
    strncpy( data.pName, pEntry->pName, sizeof( data.pName ) );
    data.pName[sizeof( data.pName ) - 1u] = '\0';

    const uint8_t *pBuffer = gpScenaric->getIGEBuffer();
    ownUploadCRC = TestDriveCRC32Unfolded( pBuffer, uploadIGESize );
    ownResource.startUpload( edNetCustomChallenge::kFileName, pBuffer,
                             uploadIGESize, false );
}

void GMDriveIn::onOwnUploadFinished( const bool bSuccess ) {
    // FUN_007a08a0 (own upload)
    DriveInData &data = gpScenaric->getDriveInData();
    if ( !bSuccess ) {
        gpOnline->sendCustomChallengeClear();
        data.Popularity = 0u;
        data.bOwnValid = false;
        refreshOwnChallenge();
        resetUploadButton();
        return;
    }
    if ( pFlashPlayer == nullptr ) {
        return;
    }

    char text[0x40] = {};
    pFlashPlayer->getVariableAsString( "/:duration", text );
    uint32_t durationDays = uint32_t( atoi( text ) );
    if ( durationDays == 0u ) {
        durationDays = uint32_t( gNetConfig.getInt( "DRIVEIN_MAX_DURATION" ) );
    }
    const uint32_t fee = ReadMovieAmount( pFlashPlayer, "/:fee_cha" );
    const uint32_t reward = ReadMovieAmount( pFlashPlayer, "/:reward_cha" );
    const DriveInUploadEntry *pEntry = uploadList.getSelectedEntry();
    if ( pEntry == nullptr ) {
        return;
    }
    char name[0x20];
    strncpy( name, pEntry->pName, sizeof( name ) );
    name[sizeof( name ) - 1u] = '\0';

    const uint32_t duration =
        durationDays * edNetCustomChallenge::kSecondsPerDay;
    gpOnline->sendCustomChallengeSet( duration, fee, reward, pEntry->GoldScore,
                                      name, pEntry->GameType, ownUploadCRC );

    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    if ( !data.bOwnValid ) {
        pSave->getAchievements()->countCustomChallengeUploaded();
        pSave->getAchievements()->notify( 7u, false );
    }
    SavedExtraChallenges *pStats = pSave->getExtraChallenges();
    pStats->countCustomChallenge( false );
    pStats->addCounter( CounterIndex( 0xf0d8 ), int32_t( reward ) );
    Driver *pDriver = pSave->getDriver();
    const uint32_t moneyBefore = pDriver->getMoney();
    pDriver->setMoneyAndNotify( int32_t( moneyBefore ) - int32_t( reward ) );
    OTDU_LOG_INFO( "Drive-in challenge '%s' posted: %u day(s), fee %u, reward "
                   "%u, money %u -> %u\n",
                   name, durationDays, fee, reward, moneyBefore,
                   pDriver->getMoney() );

    data.OwnFee = fee;
    data.Popularity = 0u;
    data.OwnReward = reward;
    data.OwnGameType = pEntry->GameType;
    data.TimeLeft = duration;
    data.bOwnValid = true;
    DriveInChallengeList::InvalidateCache();
    refreshOwnChallenge();
    resetUploadButton();
}
