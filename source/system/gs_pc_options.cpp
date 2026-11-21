#include "shared.h"
#include "gs_pc_options.h"

#include "ai/ai_cop_manager.h"
#include "ai/gs_ai.h"
#include "audio/gs_audio.h"
#include "config/gs_config.h"
#include "core/format.h"
#include "flash/gs_flash.h"
#include "flash/flash_mouse.h"
#include "flash/mng_fade.h"
#include "flash/mng_flash_localize.h"
#include "flash/mng_flash_counter.h"
#include "flash/modal_message_box.h"
#include "flash/implementation/flash_player.h"
#include "flash/implementation/flash_resource.h"
#include "flash/implementation/flash_sprite.h"
#include "game/gm_base.h"
#include "game/gs_tutorial.h"
#include "game/freeride/gm_freeride.h"
#include "game/login/gm_login.h"
#include "game/mission/gm_mission.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/vehicle/car_state.h"
#include "game/vehicle/gs_car_display.h"
#include "gs_timer.h"
#include "input/input_device.h"
#include "online/ed_net_gamespy_manager.h"
#include "online/gs_online.h"
#include "online/mng_chat.h"
#include "online/p2p_game_service.h"
#include "physics/vehicle/physics_vehicle.h"
#include "player_data/achievements_data.h"
#include "player_data/driver.h"
#include "player_data/player_save.h"
#include "player_data/gs_playerdata.h"
#include "player_data/save_game_manager.h"
#include "player_data/user_profile.h"
#include "system/mng_opentdu_options.h"
#include "tdu_instance.h"
#include "world/weather/gs_weather.h"

GSPCOptions *gpPCOptions = nullptr; // DAT_01416130

// Hashcodes of the three CONFIGPC main menu confirmations.
static constexpr uint64_t kClearCurrentGameHashcode = 0x3acf5fa;
static constexpr uint64_t kReturnToWindowsHashcode = 0x39db3ba;
static constexpr uint64_t kChangeProfileHashcode = 0x35475ba;
static constexpr uint64_t kConfirmPoliceFineHashcode = 0x3454994;
static constexpr uint64_t kConfirmPoliceFineChasedHashcode = 0x3360754;
static constexpr int32_t kConfirmPoliceFineDatabaseIndex = 0xb;
static constexpr uint64_t kInvalidNicknameHashcode = 0x380b5da;
static constexpr uint64_t kInvalidEmailHashcode = 0x39f3a5a;
static constexpr uint64_t kInvalidPasswordHashcode = 0x38ff81a;
static constexpr uint64_t kProfileAlreadyExistsHashcode = 0x3bdbeda;

static constexpr TimeOfDay kWeatherResumeInterval = { 0.0f, 30.0f, 0.0f };

static constexpr const char *kNotificationClips[] = {
    "/achievement", "/reward",   "/levelup",    "/pop_news",
    "/subtitle",    "/tutorial", "/jail_popup",
};

GSPCOptions::GSPCOptions()
    : GameSystem(),
      FlashEntity(),
      PopupCallback(),
      mngOptions(),
      keymapList(),
      pFlashPlayer( nullptr ),
      nickname{},
      email{},
      password{},
      newProfileName{},
      bConnectOnline( false ),
      bProfileScreenOpened( false ),
      profileScreenMode( 0 ),
      field297_0x188( false ),
      profileConnected{},
      profileNames{},
      pInputActions( nullptr ),
      bCanOpenMainMenu( true ),
      bMainMenuOpened( false ),
      bOptionsRootHidden( false ),
      bMoviesNeedReenable( false ),
      bSavedMouseEnabled( false ),
      bWasGameAlreadyPaused( false ),
      bCloseRequested( false ),
      field23_0x35( false ),
      bPendingPopupAnswer( false ),
      savedAudioMixState( 0u ),
      pendingMenuAction( MA_None ),
      exitCountdown( -1 ),
      pendingPopupAnswer( ePopupAnswer::PA_Unknown ),
      pendingPopupUserData( 0 ),
      activeProfileHashcode( 0ull ) {
    // FUN_007c4f10
    gpPCOptions = this;
}

GSPCOptions::~GSPCOptions() {
    // FUN_0042b380
    gpPCOptions = nullptr;
}

bool GSPCOptions::initialize( TestDriveGameInstance *pInstance ) {
    // FUN_007c4990
    return GameSystem::initialize( pInstance );
}

void GSPCOptions::tick( float totalTime, float deltaTime ) {
    // FUN_007c5b60
    mngOptions.tick( totalTime, deltaTime );

    if ( pFlashPlayer == nullptr ) {
        pFlashPlayer = gpFlash->getFlashPlayer( "CONFIGPC" );
        if ( pFlashPlayer == nullptr ) {
            return;
        }
        gpFlash->bindPlayerEntity( this, "CONFIGPC" );

        pInputActions =
            ( gpConfig != nullptr ) ? gpConfig->pPlayerConfig : nullptr;

        keymapList.bind( pFlashPlayer,
                         &gpPlayerData->getLocalPlayerData().InputBindings,
                         pInputActions );

        mngOptions.bindFlashPlayer( pFlashPlayer, 0 );
        mngOptions.refreshOptionsScreen();
    }

    gpOpenTDUOptions->tick( totalTime, deltaTime ); // OTDU_ADDITION

    if ( bPendingPopupAnswer ) {
        handlePendingPopupAnswer();
        return;
    }

    if ( bMoviesNeedReenable ) {
        const int32_t numMovies = gpFlash->getNumMovies( 1 );
        for ( int32_t movieIndex = 0; movieIndex < numMovies; movieIndex++ ) {
            MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, movieIndex );
            if ( pMovie != nullptr ) {
                pMovie->Flags &= ~1u;
            }
        }
        bMoviesNeedReenable = false;
    }

    // OTDU_ADDITION: the OpenTDU options page handles its own way back
    const bool bMenuQuitPressed = ( pInputActions != nullptr ) &&
                                  IsActionPressed( pInputActions->pMenuQuit ) &&
                                  !gpOpenTDUOptions->isOpen();

    if ( bMenuQuitPressed ) {
        bool bHandled = false;

        if ( gpFlash->FUN_0099b240( "CONFIGPC", 0 ) ) {
            if ( !bMainMenuOpened || bCloseRequested || field23_0x35 ) {
                const bool bPopupDisplayed =
                    ( gpActiveGameMode != nullptr &&
                      gpActiveGameMode->isMessageBoxVisible() ) ||
                    ( gpFlashMessageBox != nullptr &&
                      gpFlashMessageBox->getDisplayState() !=
                          ModalMessageBox::MMBDS_Closed );

                const bool bLeavingGameMode =
                    ( gpActiveGameMode != nullptr &&
                      gpActiveGameMode->hasRequestedExit() ) ||
                    pendingMenuAction == MA_QuitToDesktop;

                const bool bFading =
                    ( gpMngFade != nullptr ) &&
                    ( gpMngFade->getTransitionFlags() & 1 ) != 0;

                if ( bCanOpenMainMenu && !bPopupDisplayed &&
                     !bLeavingGameMode && !bFading ) {
                    openMainMenu( true );
                    bHandled = true;
                }
            } else if ( !bOptionsRootHidden ) {
                pendingMenuAction = MA_QuitToDesktop;
                onMainMenuSelection( MMO_Quit );
                bHandled = true;
            }
        }

        if ( !bHandled ) {
            gpFlash->getFlashSound()->playFrontEndSound( "wrong", 0, false );
        }
    }

    if ( bMainMenuOpened ) {
        keymapList.tick( gpTimer->SystemDeltaTime, gpTimer->SystemTotalTime );
    }

    if ( gSavegameManager.isDwordDiffFromPendingSaveCount() ) {
        return;
    }

    if ( bCloseRequested ) {
        bCloseRequested = false;
        closeOptionsMenu();
    }

    if ( exitCountdown > 0 ) {
        exitCountdown--;
    }

    if ( exitCountdown == 0 &&
         !gSavegameManager.isDwordDiffFromPendingSaveCount() &&
         ( gpFlashMessageBox == nullptr ||
           !gpFlashMessageBox->FUN_00403100() ) ) {
        exitCountdown = -1;
        if ( pendingMenuAction == MA_QuitToDesktop ) {
            TestDrive::RequestGameExit();
            return;
        }

        GMLogin::ChangeProfile( activeProfileHashcode );
    }
}

void GSPCOptions::terminate() {
    // NOP
}

void GSPCOptions::pause() {
    // FUN_007c4830
    mngOptions.terminate();
    gpOpenTDUOptions->unbind(); // OTDU_ADDITION
    exitCountdown = -1;
    pFlashPlayer = nullptr;
}

void GSPCOptions::reset() {
    // FUN_007c4860
    field23_0x35 = false;
    mngOptions.initialize( nullptr );
}

bool GSPCOptions::onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) {
    // FUN_007c5de0
    if ( mngOptions.onMessage( pMessage, pPlayer ) ) {
        return true;
    }

    const char *pTag = pMessage->pAsChar;
    const uint32_t tag = ( (uint32_t)(uint8_t)pTag[0] << 24 ) |
                         ( (uint32_t)(uint8_t)pTag[1] << 16 ) |
                         ( (uint32_t)(uint8_t)pTag[2] << 8 ) |
                         (uint32_t)(uint8_t)pTag[3];

    switch ( tag ) {
    case 0x6d636c73: // "mcls" — the main menu finished closing
        closeMainMenu();
        return true;

    case 0x6d656e75: { // "menu" — a main menu entry was validated
        const eMainMenuOption choice = eMainMenuOption(
            pFlashPlayer->getVariableAsInt( "/options_root/cursor:choice" ) );
        onMainMenuChoice( choice );
        return true;
    }

    case 0x6f707469: // "opti" — enter the options page
        hideOptionsRoot();
        mngOptions.refreshOptionsScreen();
        return true;

    case 0x7265636f: // "reco"
        pendingMenuAction = MA_Resume;
        bCloseRequested = true;
        field23_0x35 = true;
        return true;

    case 0x71756974: // "quit"
        bMainMenuOpened = true;
        pendingMenuAction = MA_QuitToDesktop;
        onMainMenuSelection( MMO_Quit );
        return false;

    case 0x6e67616d: // "ngam" — new game
        onMainMenuSelection( MMO_Continue );
        gbSimuModeEnabled = false;
        return true;

    case 0x73696d75: // "simu" — hardcore mode
        pendingMenuAction = MA_Resume;
        onMainMenuSelection( MMO_HardcoreMode );
        gbSimuModeEnabled = true;
        return true;

    case 0x736c6964: // "slid"
        return FlashSlider::OnMessage( pMessage + 1 );

    case 0x736e6470: // "sndp"
        return gpFlash->getFlashSound()->playFrontEndSound( pMessage[1].pAsChar,
                                                            0, false );

    case 0x67617567: // "gaug"
        if ( gpMngFlashCounter == nullptr ) {
            return false;
        }
        gpMngFlashCounter->onMessage( pMessage + 1, pPlayer );
        return true;

    case 0x68696f75: // "hiou"
    case 0x636b6b79: // "ckky"
    case 0x6869696e: // "hiin"
        if ( gpGMLogin != nullptr && gpActiveGameMode != nullptr &&
             gpActiveGameMode->getCurrentGameMode() == GM_Login ) {
            return gpGMLogin->onMessage( pMessage, pPlayer );
        }
        return false;

    case 0x706f706e: // "popn" — the online profile form was opened
        refreshOnlineProfileScreen();
        return true;

    case 0x70726f66: // "prof" — open the profile screen
        hideOptionsRoot();
        showProfileSelection( 0 );
        return true;

    case 0x6d6f706e: // "mopn" — the main menu asks which entries are selectable
        updateMainMenuVisibility();
        return true;

    case 0x70636c73: // "pcls" — the profile screen was closed
        hideProfileSelection();
        if ( !field23_0x35 ) {
            showOptionsRoot();
        }
        return true;

    case 0x6f706f75: // "opou" — leaving the options page, back to the main menu
        if ( gpPlayerData->getLoadedSave()->getDriver()->isValid() ) {
            gpPlayerData->requestSave( 1 );
        } else {
            const uint64_t profileHashcode =
                gUserProfileRegister.getActiveProfileHashcode();
            std::unique_ptr<LocalPlayerData> pLocalPlayerData =
                std::make_unique<LocalPlayerData>(
                    gpPlayerData->getLocalPlayerData() );
            gSavegameManager.writeCommonDTBlocking( pLocalPlayerData.get(),
                                                    profileHashcode );
        }

        showOptionsRoot();
        return true;

    case 0x7073656c: // "psel" — a profile line was selected
        selectProfile();
        requestPendingProfileChange();
        return true;

    case 0x7064656c: // "pdel" — delete the selected profile
        deleteSelectedProfile();
        return true;

    case 0x706e6577: // "pnew" — the new profile form was validated
        createProfile();
        requestPendingProfileChange();
        return true;

    case 0x7063616e: // "pcan" — the new profile form was cancelled
        if ( cancelProfileCreation() ) {
            beginProfileChange();
        }
        return true;

    case 0x736e6473: // "snds"
        return gpFlash->getFlashSound()->stopGroup( pMessage[1].pAsChar, 0.0f );

    case 0x77696467: // "widg"
        if ( pMessage[1] == FlashMessage( "kmap" ) ) {
            return keymapList.onMessage( pMessage + 2, pPlayer );
        }
        return false;

    default:
        return false;
    }
}

void GSPCOptions::openMainMenu( bool bInGameOverlay ) {
    // FUN_007c52f0
    pFlashPlayer->setVariableValue( "/:IsWrongProfile", uint32_t( 0u ) );

    AchievementsData *pAchievements =
        gpPlayerData->getLoadedSave()->getAchievements();
    const bool bSimuModeLocked = pAchievements->isRewardLocked(
        AchievementsData::kSimuModeRewardHashcode );
    pFlashPlayer->setVariableValue( "/:IsSimuModeAvailable",
                                    int32_t( !bSimuModeLocked ) );

    bMoviesNeedReenable = false;

    const int32_t numMovies = gpFlash->getNumMovies( 1 );
    for ( int32_t movieIndex = 0; movieIndex < numMovies; movieIndex++ ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, movieIndex );
        if ( pMovie != nullptr ) {
            pMovie->Flags |= 1u;
        }
    }

    if ( bInGameOverlay ) {
        for ( int32_t movieIndex = 0; movieIndex < numMovies; movieIndex++ ) {
            MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, movieIndex );
            if ( pMovie != nullptr ) {
                pMovie->field3_0xac8 |= 1;
            }
        }

        for ( int32_t movieIndex = 0; movieIndex < numMovies; movieIndex++ ) {
            MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, movieIndex );
            if ( pMovie == nullptr ) {
                continue;
            }
            pMovie->field5_0xad0 |= 1;

            FlashPlayer *pMoviePlayer = pMovie->MovieBank.getFlashPlayer();
            if ( pMoviePlayer != nullptr &&
                 pMoviePlayer->getBoundFlashResource() != nullptr ) {
                pMoviePlayer->getBoundFlashResource()->setDrawMode(
                    ( pMovie->field5_0xad0 != 0 ) ? 2 : 0 );
            }
        }
    }

    if ( gpFlash->getMouse() != nullptr ) {
        bSavedMouseEnabled = gpFlash->getMouse()->field12_0x30;
        gpFlash->getMouse()->field12_0x30 = false;
    }

    if ( gpActiveGameMode != nullptr ) {
        gpActiveGameMode->setsMessageBoxVisible( true );
    }

    bWasGameAlreadyPaused =
        ( gpTimer != nullptr ) && ( gpTimer->GameSpeed == 0.0f );

    bool bFreezeGame = true;
    if ( gpActiveGameMode != nullptr &&
         gpActiveGameMode->getCurrentGameMode() == GM_Mission ) {
        GMMission *pMission = static_cast<GMMission *>( gpActiveGameMode );
        bFreezeGame = pMission->isSoloEvent();
        if ( !bFreezeGame ) {
            bWasGameAlreadyPaused |= pMission->isPauseMenuActive();
            pMission->pauseOnlineRace();
        }
    } else if ( gpActiveGameMode != nullptr &&
                gpActiveGameMode->getCurrentGameMode() == GM_FreeRide ) {
        GMFreeride::PauseOnlineSession();
    }

    if ( !bWasGameAlreadyPaused ) {
        if ( bFreezeGame ) {
            if ( gpTimer != nullptr ) {
                if ( gpTimer->PreviousGameSpeed != gpTimer->GameSpeed &&
                     gpTimer->GameSpeed != 0.0f ) {
                    gpTimer->PreviousGameSpeed = gpTimer->GameSpeed;
                }
                gpTimer->GameSpeed = 0.0f;
            }
            if ( gpWeather != nullptr ) {
                gpWeather->setUpdateTimerEnabled( false );
            }
        }

        if ( gpAudio != nullptr ) {
            savedAudioMixState = gpAudio->getMixState();
            gpAudio->changeMixState( gpAudio->getMixFlags( "ClientMenuSFX" ) );
        }
    }

    bMainMenuOpened = true;
    bCloseRequested = false;

    showOptionsRoot();
    pFlashPlayer->showFrame( "open", "/options_root", true );
    bOptionsRootHidden = false;

    setNotificationClipsVisible( false );
    pendingMenuAction = MA_None;
}

void GSPCOptions::closeMainMenu() {
    // FUN_007c50b0
    bMainMenuOpened = false;
    field23_0x35 = false;

    const int32_t numMovies = gpFlash->getNumMovies( 1 );
    for ( int32_t movieIndex = 0; movieIndex < numMovies; movieIndex++ ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, movieIndex );
        if ( pMovie == nullptr ) {
            continue;
        }
        pMovie->field5_0xad0 &= ~1;

        FlashPlayer *pMoviePlayer = pMovie->MovieBank.getFlashPlayer();
        if ( pMoviePlayer != nullptr &&
             pMoviePlayer->getBoundFlashResource() != nullptr ) {
            pMoviePlayer->getBoundFlashResource()->setDrawMode(
                ( pMovie->field5_0xad0 != 0 ) ? 2 : 0 );
        }
    }

    for ( int32_t movieIndex = 0; movieIndex < numMovies; movieIndex++ ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( 1, movieIndex );
        if ( pMovie != nullptr ) {
            pMovie->field3_0xac8 &= ~1;
        }
    }

    hideOptionsRoot();
    setNotificationClipsVisible( true );

    if ( gpActiveGameMode != nullptr ) {
        gpActiveGameMode->setsMessageBoxVisible( false );
    }

    if ( gpTestDriveInstance != nullptr &&
         gpTestDriveInstance->getActiveGameMode() != GM_Login ) {
        if ( pendingMenuAction == MA_QuitToDesktop ) {
            gpPlayerData->requestSave( 1 );
            exitCountdown = 10;
            pendingMenuAction = MA_QuitToDesktop;
            return;
        }
        if ( pendingMenuAction == MA_NewGame ) {
            // FUN_016ad000
            GMLogin::RequestNewGame();
            gbScenarioTutorialEnabled = true;
            switchToLoginGameMode();

            if ( BOOL_010e74f4 && gpCarDisplay != nullptr ) {
                gpCarDisplay->freeResources();
            }
            return;
        }
        if ( pendingMenuAction == MA_ChangeProfile ) {
            gpPlayerData->requestSave( 1 );
            exitCountdown = 10;
            pendingMenuAction = MA_ChangeProfile;
            return;
        }
    }

    if ( !bWasGameAlreadyPaused ) {
        bool bRestoreGameSpeed = true;
        if ( gpActiveGameMode != nullptr &&
             gpActiveGameMode->getCurrentGameMode() == GM_Mission ) {
            GMMission *pMission = static_cast<GMMission *>( gpActiveGameMode );
            if ( !pMission->isSoloEvent() ) {
                pMission->resumeOnlineRace();
                bRestoreGameSpeed = false;
            }
        } else if ( gpActiveGameMode != nullptr &&
                    gpActiveGameMode->getCurrentGameMode() == GM_FreeRide ) {
            GMFreeride::ResumeOnlineSession();
        }

        if ( bRestoreGameSpeed ) {
            if ( gpTimer != nullptr ) {
                gpTimer->GameSpeed = gpTimer->PreviousGameSpeed;
            }
            if ( gpWeather != nullptr ) {
                gpWeather->setUpdateTimer( true, kWeatherResumeInterval );
            }
        }

        if ( gpAudio != nullptr ) {
            gpAudio->changeMixState( savedAudioMixState );
        }
    }

    if ( gpFlash->getMouse() != nullptr && bSavedMouseEnabled ) {
        gpFlash->getMouse()->field12_0x30 = true;
    }

    bMoviesNeedReenable = true;
}

void GSPCOptions::onMainMenuChoice( eMainMenuOption choice ) {
    // FUN_007c59d0
    switch ( choice ) {
    case MMO_Continue:
        pendingMenuAction = MA_Resume;
        field23_0x35 = true;
        bCloseRequested = true;
        break;

    case MMO_QuitToDesktop:
        onMainMenuSelection( MMO_Continue );
        break;

    case MMO_ChangeProfile:
        hideOptionsRoot();
        showProfileSelection( 0 );
        break;

    case MMO_Options:
        hideOptionsRoot();
        mngOptions.refreshOptionsScreen();
        break;

    case MMO_Quit:
        bMainMenuOpened = true;
        pendingMenuAction = MA_QuitToDesktop;
        onMainMenuSelection( MMO_Quit );
        break;

    case MMO_HardcoreMode:
        pendingMenuAction = MA_Resume;
        onMainMenuSelection( MMO_HardcoreMode );
        break;

    default:
        break;
    }
}

void GSPCOptions::onMainMenuSelection( eMainMenuOption selection ) {
    // FUN_007c5650
    switch ( selection ) {
    case MMO_Continue:
        if ( gpPlayerData->getSaveLoadState() != 1 &&
             gpTestDriveInstance->getActiveGameMode() == GM_Login ) {
            onClose( ePopupAnswer::PA_Accept, nullptr, 0 );
            return;
        }

        TestDrive::DisplayModalPrompt( true, kClearCurrentGameHashcode, 0,
                                       nullptr, this, nullptr, 0,
                                       "_Clear current game ? Sure ?", true,
                                       false, MPT_Warning, gpFlashMessageBox );
        return;

    case MMO_QuitToDesktop:
        TestDrive::DisplayModalPrompt( true, kReturnToWindowsHashcode, 0,
                                       nullptr, this, nullptr, 1,
                                       "_Return to Windows ?", true, false,
                                       MPT_Warning, gpFlashMessageBox );
        return;

    case MMO_ChangeProfile:
        if ( gpTestDriveInstance->getActiveGameMode() == GM_Login ||
             gUserProfileRegister.getActiveProfileHashcode() ==
                 activeProfileHashcode ) {
            onClose( ePopupAnswer::PA_Accept, nullptr, 2 );
            return;
        }

        TestDrive::DisplayModalPrompt(
            true, kChangeProfileHashcode, 0, nullptr, this, nullptr, 2,
            "_Change profile ?", true, false, MPT_Warning, gpFlashMessageBox );
        return;

    case MMO_HardcoreMode:
        gpFlash->enablePlayer( "CONFIGPC", ModalMessageBox::MMBDS_Closed, false,
                               0 );
        if ( FlashPlayer *pGeneral = gpFlash->getFlashPlayer( "GENERAL" ) ) {
            pGeneral->showFrame( "open", "/simu_avert", true );
        }
        return;

    case MMO_Quit: {
        CarState *pPlayerCar = gpScenaric->getLocalPlayer().getCarState();
        int32_t fine = 0;
        if ( pPlayerCar != nullptr &&
             pPlayerCar->getPoliceState().isWanted() ) {
            AiCopMng &copMng = gpAI->getCopManager();
            copMng.computeFine( pPlayerCar );
            fine = copMng.getCurrentFine().TotalValue;
        }

        const int32_t money = static_cast<int32_t>(
            gpPlayerData->getLoadedSave()->getDriver()->getMoney() );
        if ( money <= fine ) {
            fine = money;
        }

        if ( 0 < fine ) {
            char fineString[32];
            FormatMoneyString( fineString, fine );
            gpMngFlashLocalize->setSysVar( "FINE", fineString );

            const bool bChased =
                pPlayerCar != nullptr &&
                0 < gpAI->getCopManager().countChasers( pPlayerCar );
            const uint64_t messageHashcode =
                bChased ? kConfirmPoliceFineChasedHashcode
                        : kConfirmPoliceFineHashcode;
            if ( gpMngChat != nullptr ) {
                gpMngChat->closeInputPopupIfOpen();
            }
            TestDrive::DisplayModalPrompt(
                true, messageHashcode, kConfirmPoliceFineDatabaseIndex, nullptr,
                this, nullptr, 4, "_Confirm Police Fine ?", true, false,
                MPT_Default, gpFlashMessageBox );
            gpMngFlashLocalize->clearAllSysVar();
            return;
        }

        onMainMenuSelection( ( pendingMenuAction == MA_QuitToDesktop )
                                 ? MMO_QuitToDesktop
                                 : MMO_ChangeProfile );
        return;
    }

    default:
        return;
    }
}

void GSPCOptions::onClose( ePopupAnswer answer, void *, int32_t param_3 ) {
    // FUN_007c47b0
    bPendingPopupAnswer = true;
    pendingPopupAnswer = answer;
    pendingPopupUserData = param_3;
}

void GSPCOptions::handlePendingPopupAnswer() {
    // FUN_007c5a90
    const int32_t userData = pendingPopupUserData;
    const bool bAccepted = ( pendingPopupAnswer == ePopupAnswer::PA_Accept );
    bPendingPopupAnswer = false;

    switch ( userData ) {
    case 0: // "_Clear current game ? Sure ?"
        if ( bAccepted ) {
            field23_0x35 = true;
            bCloseRequested = true;
            pendingMenuAction = MA_NewGame;
        }
        break;

    case 1: // return to Windows
        if ( bAccepted ) {
            settlePoliceFine();
            field23_0x35 = true;
            bCloseRequested = true;
            pendingMenuAction = MA_QuitToDesktop;
        }
        break;

    case 2: // change profile
        if ( bAccepted ) {
            settlePoliceFine();
            beginProfileChange();
        }
        break;

    case 4: // police fine confirmation
        if ( !bAccepted ) {
            pendingMenuAction = MA_None;
            return;
        }
        onMainMenuSelection( ( pendingMenuAction == MA_QuitToDesktop )
                                 ? MMO_QuitToDesktop
                                 : MMO_ChangeProfile );
        break;

    case 5:
        gpFlash->enablePlayer( "CONFIGPC", ModalMessageBox::MMBDS_Closed, true,
                               0 );
        pendingMenuAction = MA_Resume;
        field23_0x35 = true;
        bCloseRequested = true;
        break;

    default:
        break;
    }
}

// OTDU_ADDITION: quits as accepting the "return to Windows" prompt does (case 1
// above): the menu closes, then the exit waits for the pending saves
void GSPCOptions::requestQuitToDesktop() {
    if ( !bMainMenuOpened || gpTestDriveInstance == nullptr ||
         gpTestDriveInstance->getActiveGameMode() == GM_Login ) {
        TestDrive::RequestGameExit();
        return;
    }

    settlePoliceFine();
    field23_0x35 = true;
    bCloseRequested = true;
    pendingMenuAction = MA_QuitToDesktop;
}

void GSPCOptions::hideProfileSelection() {
    // FUN_007c3560
    FlashClip clip;
    if ( pFlashPlayer->getClipPlayer( "/profile", &clip ) &&
         clip.pSprite != nullptr ) {
        clip.setProperty( eFlashProperty::FP_Visible, false );
    }
    bProfileScreenOpened = false;
}

void GSPCOptions::updateMainMenuVisibility() {
    // FUN_007c4fe0
    const int32_t playerDataState = gpPlayerData->getSaveLoadState();

    const eGameMode activeGameMode = gpTestDriveInstance->getActiveGameMode();
    const int32_t bHasGameInProgress =
        int32_t( playerDataState == 1 || activeGameMode != GM_Login );
    const int32_t bNotIntro = int32_t( activeGameMode != GM_Intro );

    pFlashPlayer->setVariableValue( "/options_root:isReco",
                                    bHasGameInProgress );
    pFlashPlayer->setVariableValue( "/options_root:isSimu",
                                    bHasGameInProgress );
    pFlashPlayer->setVariableValue( "/options_root:isNgam", bNotIntro );
    pFlashPlayer->setVariableValue( "/options_root:isProf", bNotIntro );
    pFlashPlayer->setVariableValue( "/options_root:isOpti",
                                    int32_t( playerDataState != 0 ) );
    pFlashPlayer->setVariableValue( "/options_root:isQuit", int32_t( 1 ) );
}

void GSPCOptions::refreshOnlineProfileScreen() {
    // FUN_007c3e80
    const int32_t numProfiles = gUserProfileRegister.getNumProfiles();

    pFlashPlayer->setVariableValueWritableLinked( "/:nickname", nickname );
    pFlashPlayer->setVariableValueWritableLinked( "/:email", email );
    pFlashPlayer->setVariableValueWritableLinked( "/:password", password );

    gatherProfileEntries();
    refreshProfileList();

    if ( numProfiles == 0 || profileScreenMode == 2 ) {
        openNewProfilePopup();
    }
}

void GSPCOptions::gatherProfileEntries() {
    // FUN_0089b6f0
    for ( int32_t i = 0; i < kMaxProfileEntries; i++ ) {
        profileNames[i][0] = '\0';
        profileConnected[i] = false;
    }

    const int32_t numProfiles = gUserProfileRegister.getNumProfiles();
    for ( int32_t i = 0; i < numProfiles && i < kMaxProfileEntries; i++ ) {
        const char *pProfileName =
            gUserProfileRegister.getProfileNameByIndex( i );
        if ( pProfileName == nullptr ) {
            continue;
        }

        strncpy( profileNames[i], pProfileName, kMaxProfileNameLength );
        profileNames[i][kMaxProfileNameLength - 1] = '\0';

        LocalPlayerData profilePlayerData = {};
        if ( gpPlayerData->readProfileOptions(
                 UserProfileRegister::HashProfileName( pProfileName ),
                 profilePlayerData ) ) {
            strncpy( profileNames[i], profilePlayerData.Nickname,
                     kMaxProfileNameLength );
            profileNames[i][kMaxProfileNameLength - 1] = '\0';
            profileConnected[i] = profilePlayerData.bOnlineAccount;
        }
    }
}

int32_t GSPCOptions::refreshProfileList() {
    // FUN_007c3790
    int32_t numProfiles = gUserProfileRegister.getNumProfiles();
    pFlashPlayer->setVariableValue( "/:NoProfile",
                                    int32_t( numProfiles == 0 ) );

    if ( numProfiles < 0 ) {
        numProfiles = 0;
    } else if ( numProfiles > kMaxDisplayedProfiles ) {
        numProfiles = kMaxDisplayedProfiles;
    }
    pFlashPlayer->setVariableValue( "/profile:nb_profiles", numProfiles );

    int32_t selectedProfile = 0;
    for ( int32_t i = 0; i < numProfiles; i++ ) {
        char pVariableName[128];

        sprintf( pVariableName, "/profile:connected_profile%d", i + 1 );
        pFlashPlayer->setVariableValue( pVariableName,
                                        int32_t( profileConnected[i] ) );

        const char *pProfileName =
            gUserProfileRegister.getProfileNameByIndex( i );

        sprintf( pVariableName, "/profile/profile%d:name", i + 1 );
        pFlashPlayer->setVariableValueNonLinked( pVariableName,
                                                 profileNames[i] );

        if ( pProfileName != nullptr &&
             UserProfileRegister::HashProfileName( pProfileName ) ==
                 gUserProfileRegister.getActiveProfileHashcode() ) {
            selectedProfile = i;
        }
    }

    pFlashPlayer->setVariableValue( "/profile:cur_profile",
                                    selectedProfile + 1 );

    pFlashPlayer->setVariableValueNonLinked(
        "/:CurrentProfile",
        ( numProfiles == 0 ) ? "" : profileNames[selectedProfile] );

    return numProfiles;
}

void GSPCOptions::openNewProfilePopup() {
    // FUN_007c35f0
    if ( profileScreenMode == 2 ) {
        const LocalPlayerData &localPlayerData =
            gpPlayerData->getLocalPlayerData();

        strncpy( nickname, localPlayerData.Nickname,
                 sizeof( localPlayerData.Nickname ) );
        nickname[sizeof( localPlayerData.Nickname )] = '\0';
        strncpy( email, localPlayerData.Email,
                 sizeof( localPlayerData.Email ) );
        email[sizeof( localPlayerData.Email )] = '\0';
        strncpy( password, localPlayerData.Password,
                 sizeof( localPlayerData.Password ) );
        password[sizeof( localPlayerData.Password )] = '\0';
    }

    pFlashPlayer->showFrame( "open", "/profile/new_profile", true );
}

void GSPCOptions::showOptionsRoot() {
    // FUN_007c48d0
    FlashClip clip;
    if ( pFlashPlayer->getClipPlayer( "/options_root", &clip ) &&
         clip.pSprite != nullptr ) {
        clip.setProperty( eFlashProperty::FP_Visible, true );
    }
    bOptionsRootHidden = false;
}

void GSPCOptions::hideOptionsRoot() {
    // FUN_007c4930
    FlashClip clip;
    if ( pFlashPlayer->getClipPlayer( "/options_root", &clip ) &&
         clip.pSprite != nullptr ) {
        clip.setProperty( eFlashProperty::FP_Visible, false );
    }
    bOptionsRootHidden = true;
}

void GSPCOptions::showProfileSelection( const int32_t mode ) {
    // FUN_007c3a60
    FlashClip clip;
    if ( pFlashPlayer->getClipPlayer( "/profile", &clip ) &&
         clip.pSprite != nullptr ) {
        clip.setProperty( eFlashProperty::FP_Visible, true );
    }

    pFlashPlayer->showFrame( "profiles_in", "/", true );

    bProfileScreenOpened = true;
    profileScreenMode = mode;
    field297_0x188 = false;

    pFlashPlayer->setVariableValue( "/:ForceSelection",
                                    uint32_t( mode != 0 ? 1u : 0u ) );
}

void GSPCOptions::closeOptionsMenu() {
    // FUN_007c4a10
    field23_0x35 = true;
    pFlashPlayer->showFrame( "close", "/options_root", true );

    if ( bProfileScreenOpened ) {
        pFlashPlayer->showFrame( "close", "/profile", true );
        bProfileScreenOpened = false;
    }

    if ( bSavedMouseEnabled && gpFlash->getMouse() != nullptr ) {
        gpFlash->getMouse()->field12_0x30 = true;
    }
}

void GSPCOptions::setNotificationClipsVisible( bool bVisible ) {
    // FUN_007c4c80
    uint32_t validGM = 0u;
    uint32_t movieIndex = 0u;
    if ( !gpFlash->getFlashMovieIndex( &validGM, &movieIndex, "GENERAL" ) ) {
        return;
    }

    MoviePlayer *pMovie =
        gpFlash->getMoviePlayer( int32_t( validGM ), int32_t( movieIndex ) );
    if ( pMovie == nullptr || !pMovie->MovieBank.isLoaded() ) {
        return;
    }

    FlashPlayer *pGeneral = pMovie->MovieBank.getFlashPlayer();
    if ( pGeneral == nullptr ) {
        return;
    }

    for ( const char *pClipName : kNotificationClips ) {
        FlashClip clip;
        if ( pGeneral->getClipPlayer( pClipName, &clip ) &&
             clip.pSprite != nullptr ) {
            clip.setProperty( eFlashProperty::FP_Visible, bVisible );
        }
    }
}

void GSPCOptions::selectProfile() {
    // FUN_007c36f0
    const int32_t selectedLine =
        Clamp( pFlashPlayer->getVariableAsInt( "/profile:cur_line" ) - 1, 0,
               kMaxDisplayedProfiles - 1 );

    const char *pProfileName =
        gUserProfileRegister.getProfileNameByIndex( selectedLine );
    const uint64_t profileHashcode =
        ( pProfileName != nullptr )
            ? UserProfileRegister::HashProfileName( pProfileName )
            : 0ull;
    const uint64_t activeHashcode =
        gUserProfileRegister.getActiveProfileHashcode();

    if ( profileHashcode == activeHashcode && profileScreenMode == 0 ) {
        field297_0x188 = false;
        activeProfileHashcode = activeHashcode;
        return;
    }

    activeProfileHashcode = profileHashcode;
    field297_0x188 = true;
}

void GSPCOptions::beginProfileChange() {
    // FUN_007c4a70
    pendingMenuAction = MA_ChangeProfile;

    static constexpr const char *kClipsHiddenOnProfileChange[] = {
        "/help", "/profile", "/menus", "/menus/ss_menus/ssm",
        "/menus/ss_menus/ssm2" };

    for ( const char *pClipName : kClipsHiddenOnProfileChange ) {
        FlashClip clip;
        if ( pFlashPlayer->getClipPlayer( pClipName, &clip ) &&
             clip.pSprite != nullptr ) {
            clip.setProperty( eFlashProperty::FP_Visible, false );
        }
    }

    pFlashPlayer->showFrame( "default", "/profile", false );
    hideOptionsRoot();

    gpCP2PGameService->stopProxy();
    if ( gpEdNetGamespyManager->getState() ==
             edNetGamespyManager::S_Connected &&
         gpEdNetGamespyManager->getGPState() ==
             edNetGamespyManager::GPS_LoggedIn ) {
        gOnline.getLobbySessionClient().leave();
        gpEdNetGamespyManager->resetConnect();
    }

    field23_0x35 = true;
    bCloseRequested = true;
}

void GSPCOptions::requestPendingProfileChange() {
    // FUN_007c5a70
    if ( field297_0x188 ) {
        pendingMenuAction = MA_ChangeProfile;
        onMainMenuSelection( MMO_Quit );
    }
}

void GSPCOptions::deleteSelectedProfile() {
    // FUN_007c3670
    const int32_t selectedLine =
        Clamp( pFlashPlayer->getVariableAsInt( "/profile:cur_line" ) - 1, 0,
               kMaxDisplayedProfiles - 1 );

    const char *pProfileName =
        gUserProfileRegister.getProfileNameByIndex( selectedLine );
    if ( UserProfileRegister::HashProfileName( pProfileName ) !=
         gUserProfileRegister.getActiveProfileHashcode() ) {
        gUserProfileRegister.deleteProfile( pProfileName );
    }
}

void GSPCOptions::buildNewProfileName() {
    // FUN_007c3340
    size_t length = 0;
    for ( const char *pChar = nickname; *pChar != '\0'; pChar++ ) {
        const char character = *pChar;
        if ( ( character >= 'a' && character <= 'z' ) ||
             ( character >= 'A' && character <= 'Z' ) ||
             ( character >= '0' && character <= '9' ) ) {
            newProfileName[length++] = character;
        }
    }
    newProfileName[length] = '\0';
}

static bool IsValidNickname( const char *pNickname ) {
    // FUN_007c3420
    const size_t length = strlen( pNickname );
    if ( length == 0 || length > 20 ) {
        return false;
    }

    const char firstChar = pNickname[0];
    if ( firstChar == '@' || firstChar == '+' || firstChar == ':' ||
         firstChar == '#' || firstChar == '.' ||
         ( firstChar >= '0' && firstChar <= '9' ) ) {
        return false;
    }

    for ( size_t i = 0; i < length; i++ ) {
        const char character = pNickname[i];
        if ( character < '"' || character > '~' || character == ',' ||
             character == '\\' ) {
            return false;
        }
    }

    return true;
}

static bool IsValidEmail( const char *pEmail ) {
    // FUN_007c33c0
    const std::string_view email( pEmail );

    const size_t atIndex = email.find( '@' );
    if ( atIndex == std::string_view::npos || atIndex == 0 ) {
        return false;
    }

    const size_t dotIndex = email.find( '.', atIndex + 1 );
    return dotIndex != std::string_view::npos && dotIndex != atIndex + 1 &&
           dotIndex != email.length() - 1;
}

static bool IsStringLengthInRange( const char *pString,
                                   const size_t minLength,
                                   const size_t maxLength ) {
    const size_t length = strlen( pString );
    return length >= minLength && length <= maxLength;
}

bool GSPCOptions::validateNewProfileForm() {
    // FUN_007c3b10
    uint64_t errorHashcode = 0ull;
    if ( !IsStringLengthInRange( newProfileName, 1, 0x1f ) ||
         !IsValidNickname( nickname ) ) {
        errorHashcode = kInvalidNicknameHashcode;
    } else if ( bConnectOnline ) {
        if ( !IsStringLengthInRange( email, 1, 0x33 ) ||
             !IsValidEmail( email ) ) {
            errorHashcode = kInvalidEmailHashcode;
        } else if ( !IsStringLengthInRange( password, 1, 0x1f ) ) {
            errorHashcode = kInvalidPasswordHashcode;
        }
    }

    if ( errorHashcode == 0ull ) {
        int32_t editedProfileIndex = -1;
        if ( profileScreenMode == 2 ) {
            editedProfileIndex = gUserProfileRegister.getProfileIndex(
                gUserProfileRegister.getActiveProfileHashcode() );
        }

        const int32_t numProfiles = gUserProfileRegister.getNumProfiles();
        for ( int32_t i = 0; i < numProfiles; i++ ) {
            if ( i != editedProfileIndex &&
                 StringCmpI( gUserProfileRegister.getProfileNameByIndex( i ),
                             newProfileName ) == 0 ) {
                errorHashcode = kProfileAlreadyExistsHashcode;
                break;
            }
        }

        if ( errorHashcode == 0ull ) {
            return true;
        }
    }

    TestDrive::DisplayModalPrompt( false, errorHashcode, 0, nullptr, nullptr,
                                   nullptr, 0, "_Error in login strings.", true,
                                   false, MPT_Warning, gpFlashMessageBox );
    return false;
}

void GSPCOptions::createProfile() {
    // FUN_007c3cb0
    field297_0x188 = false;
    bConnectOnline = pFlashPlayer->getVariableAsInt(
                         "/profile/new_profile/popup:is_connect" ) != 0;

    buildNewProfileName();
    if ( !validateNewProfileForm() ) {
        return;
    }

    if ( profileScreenMode == 2 ) {
        const std::string activeProfileName =
            gUserProfileRegister.getActiveProfileName();
        gUserProfileRegister.renameProfile( activeProfileName.c_str(),
                                            newProfileName );
    } else {
        if ( gUserProfileRegister.getNumProfiles() >= kMaxDisplayedProfiles ) {
            return;
        }
        gUserProfileRegister.registerProfile( newProfileName );
    }

    const uint64_t profileHashcode =
        UserProfileRegister::HashProfileName( newProfileName );

    std::unique_ptr<LocalPlayerData> pLocalPlayerData =
        std::make_unique<LocalPlayerData>( gpPlayerData->getLocalPlayerData() );
    pLocalPlayerData->bOnlineAccount = bConnectOnline;
    pLocalPlayerData->bOffline = bConnectOnline;
    strncpy( pLocalPlayerData->Nickname, nickname,
             sizeof( pLocalPlayerData->Nickname ) );
    if ( bConnectOnline ) {
        strncpy( pLocalPlayerData->Email, email,
                 sizeof( pLocalPlayerData->Email ) );
        strncpy( pLocalPlayerData->Password, password,
                 sizeof( pLocalPlayerData->Password ) );
    } else {
        pLocalPlayerData->Email[0] = '\0';
        pLocalPlayerData->Password[0] = '\0';
    }

    gSavegameManager.writeCommonDTBlocking( pLocalPlayerData.get(),
                                            profileHashcode );

    field297_0x188 = true;
    activeProfileHashcode = profileHashcode;
    nickname[0] = '\0';
    email[0] = '\0';
    password[0] = '\0';
    newProfileName[0] = '\0';

    pFlashPlayer->showFrame( "close", "/profile/new_profile", true );
}

bool GSPCOptions::cancelProfileCreation() {
    // FUN_007c34c0
    nickname[0] = '\0';
    email[0] = '\0';
    password[0] = '\0';
    newProfileName[0] = '\0';

    if ( profileScreenMode != 2 ||
         !gpPlayerData->getLocalPlayerData().bOffline ||
         gpPlayerData->getLoadedSave()->getDriver()->isValid() ) {
        return false;
    }

    const std::string profileName =
        gUserProfileRegister.getActiveProfileName().substr(
            0, kMaxProfileNameLength );

    activeProfileHashcode = 0ull;
    field297_0x188 = true;

    gUserProfileRegister.initialize( 0ull );
    gUserProfileRegister.deleteProfile( profileName.c_str() );
    return true;
}

void GSPCOptions::switchToLoginGameMode() {
    if ( gpActiveGameMode != nullptr ) {
        gpActiveGameMode->requestExit();
    }

    gpTestDriveInstance->setNextGameMode( GM_Login );
    gpTestDriveInstance->setGMChangeInProgressFlag();
}

void GSPCOptions::settlePoliceFine() {
    // FUN_007c5570
    CarState *pPlayerCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pPlayerCar == nullptr || !pPlayerCar->getPoliceState().isWanted() ) {
        return;
    }

    AiCopMng &copMng = gpAI->getCopManager();
    copMng.computeFine( pPlayerCar );
    if ( 0 < copMng.getCurrentFine().TotalValue ) {
        copMng.applyFine( pPlayerCar, false, true, true, false );
    }
}
