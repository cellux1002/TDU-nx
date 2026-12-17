#include "shared.h"
#include "gs_debug.h"

#include "gs_timer.h"
#include "render/text_renderer.h"
#include "gs_imgui.h"
#include "game/gm_base.h"
#include "input/ed_dev.h"
#include "input/devices/joystick.h"
#include "player_data/gs_playerdata.h"
#include "player_data/user_profile.h"
#include "tdu_instance.h"
#include "switch/spawn_profiler.h"

#ifdef OTDU_USE_IMGUI
#include "imgui.h"
#endif

#include <SDL3/SDL.h>

#include <algorithm>

static constexpr uint64_t kOverlayComboHoldMs = 350;

GSDebug::GSDebug() {}

GSDebug::~GSDebug() {}

bool GSDebug::initialize( TestDriveGameInstance * ) { return true; }

void GSDebug::tickKeyboardShortcuts() {
    const bool *pKeyStates = SDL_GetKeyboardState( nullptr );

    const bool bF2Down =
        ( pKeyStates != nullptr ) && pKeyStates[SDL_SCANCODE_F2];
    if ( bF2Down && !bPauseTriggered ) {
        bGamePaused = !bGamePaused;
        if ( !bOverlayPauseApplied && gpTimer != nullptr ) {
            gpTimer->GameSpeed = bGamePaused ? 0.0f : 1.0f;
        }
    }
    bPauseTriggered = bF2Down;

    const bool bF1Down =
        ( pKeyStates != nullptr ) && pKeyStates[SDL_SCANCODE_F1];
    if ( bF1Down && !bF1Triggered ) {
        setOverlayVisible( !bOverlayVisible );
    }
    bF1Triggered = bF1Down;

    const bool bF3Down =
        ( pKeyStates != nullptr ) && pKeyStates[SDL_SCANCODE_F3];
    if ( bF3Down && !bF3Triggered ) {
        setGMDebugMenuVisible( !bGMDebugMenuVisible );
    }
    bF3Triggered = bF3Down;

    const bool bF11Down = ( pKeyStates != nullptr ) &&
                          pKeyStates[SDL_SCANCODE_F11];
    if ( bF11Down && !bF11Triggered ) {
        setLegacyDebugVisible( !bLegacyDebugVisible );
    }
    bF11Triggered = bF11Down;
}

void GSDebug::tickGamepadCombo() {
    // D-Pad Up + R3 (click right stick) toggles the debug overlay.
    // Raw SDL button state is used (DeviceJoystick::isGamepadButtonDown reads
    // SDL directly, so it works while the game input is suppressed by the
    // overlay).
    bool bComboDownNow = false;
    for ( uint32_t i = 0; i < gEdDev.MaxNumJoystick; i++ ) {
        DeviceJoystick *pJoystick = gEdDev.getConnectedJoystick( i );
        if ( pJoystick == nullptr || !pJoystick->isGamepad() ) {
            continue;
        }
        if ( pJoystick->isGamepadButtonDown(
                 SDL_GAMEPAD_BUTTON_DPAD_UP ) &&
             pJoystick->isGamepadButtonDown(
                 SDL_GAMEPAD_BUTTON_RIGHT_STICK ) ) {
            bComboDownNow = true;
            break;
        }
    }

    // Edge-triggered: only the press edge of the combo toggles (holding it
    // must not keep flipping). The gate is independent of the overlay's own
    // visibility changes (closing with B while the combo is held must not
    // re-toggle on the next frame).
    if ( bComboDownNow ) {
        if ( !bComboLatch ) {
            bComboLatch = true;
            if ( bOverlayVisible ) {
                setOverlayVisible( false );
            } else {
                setOverlayVisible( true );
            }
        }
    } else {
        bComboLatch = false;
    }
}

void GSDebug::setOverlayVisible( bool bVisible ) {
    if ( bOverlayVisible == bVisible ) {
        return;
    }
    bOverlayVisible = bVisible;
    bOverlayJustOpened = bVisible;
    if ( bVisible ) {
        bLegacyDebugVisible = false;
#ifdef OTDU_USE_IMGUI
        // ImGui stops receiving frames while the overlay is hidden, so a
        // gamepad button pressed to close it stays "down" in ImGui's input
        // state; on reopen it would immediately cancel again. Clear the
        // stale input state before showing the overlay.
        if ( gpImgui != nullptr ) {
            ImGui::GetIO().ClearInputKeys();
        }
#endif
    }
    updateImguiFocus();
    updatePauseState();
}

void GSDebug::setLegacyDebugVisible( bool bVisible ) {
    if ( bLegacyDebugVisible == bVisible ) {
        return;
    }
    bLegacyDebugVisible = bVisible;
    updateImguiFocus();
}

void GSDebug::setGMDebugMenuVisible( bool bVisible ) {
    if ( bGMDebugMenuVisible == bVisible ) {
        return;
    }
    bGMDebugMenuVisible = bVisible;
    updateImguiFocus();
}

void GSDebug::updateImguiFocus() {
#ifdef OTDU_USE_IMGUI
    if ( gpImgui != nullptr ) {
        gpImgui->setFocus( isOverlayActive() );
    }
#endif
}

void GSDebug::updatePauseState() {
    if ( gpTimer == nullptr ) {
        return;
    }
    if ( bOverlayVisible && !bOverlayPauseApplied ) {
        savedGameSpeed = gpTimer->GameSpeed;
        if ( bPauseWhileOverlayOpen ) {
            gpTimer->GameSpeed = 0.0f;
        }
        bOverlayPauseApplied = true;
    } else if ( !bOverlayVisible && bOverlayPauseApplied ) {
        if ( bPauseWhileOverlayOpen ) {
            gpTimer->GameSpeed = bGamePaused ? 0.0f : savedGameSpeed;
        }
        bOverlayPauseApplied = false;
    }
}

void GSDebug::tick( float totalTime, float deltaTime ) {
    tickKeyboardShortcuts();
    tickGamepadCombo();
    updatePauseState();

    if ( bGamePaused && !bOverlayVisible ) {
        gTextRenderer.setColor( gColorRed );
        gTextRenderer.pushCommand( 256, 5, "[PAUSED]" );
    }

#ifdef OTDU_USE_IMGUI
    if ( gpImgui == nullptr ) {
        return;
    }

    if ( bOverlayVisible ) {
        drawOverlay( deltaTime );
    } else if ( bLegacyDebugVisible ) {
        gpTestDriveInstance->drawDebugMenu( deltaTime );
    }
#endif
}

#ifdef OTDU_USE_IMGUI
void GSDebug::drawOverlay( float deltaTime ) {
    const ImGuiViewport *pViewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos( pViewport->Pos );
    ImGui::SetNextWindowSize( pViewport->Size );
    if ( bOverlayJustOpened ) {
        ImGui::SetNextWindowFocus();
    }
    const bool bJustOpened = bOverlayJustOpened;
    bOverlayJustOpened = false;

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoBringToFrontOnFocus;
    if ( !ImGui::Begin( "TDU-nx Debug", nullptr, flags ) ) {
        ImGui::End();
        return;
    }

    // Header row: version, profile, mode, close hint
    ImGui::Text( "%s", TestDrive::GetVersion() );
    ImGui::SameLine();
    const std::string &profileName = gUserProfileRegister.getActiveProfileName();
    ImGui::TextDisabled( " | Profile: %s",
                          profileName.empty() ? "(none)" : profileName.c_str() );
    ImGui::SameLine();
    if ( gpTestDriveInstance != nullptr ) {
        const eGameMode activeGameMode =
            gpTestDriveInstance->getActiveGameMode();
        if ( activeGameMode >= 0 && activeGameMode < GM_Count ) {
            ImGui::TextDisabled( " | Mode: %s",
                                 kGameModeNames[activeGameMode] );
        }
    }
    ImGui::SameLine();
    ImGui::TextDisabled( "  [D-Pad Up + R3 / B: close]" );

    if ( ImGui::Button( "Resume" ) ) {
        setOverlayVisible( false );
    }
    if ( bJustOpened ) {
        ImGui::SetItemDefaultFocus();
    }

    ImGui::Separator();

    if ( ImGui::BeginTabBar( "##DebugTabs", ImGuiTabBarFlags_None ) ) {
        // --- General ---
        if ( ImGui::BeginTabItem( "General" ) ) {
            ImGui::SeparatorText( "Options" );
            if ( ImGui::Checkbox( "Pause while overlay is open",
                                  &bPauseWhileOverlayOpen ) ) {
                if ( bOverlayPauseApplied && !bPauseWhileOverlayOpen ) {
                    gpTimer->GameSpeed = bGamePaused ? 0.0f : savedGameSpeed;
                } else if ( bOverlayPauseApplied && bPauseWhileOverlayOpen ) {
                    gpTimer->GameSpeed = 0.0f;
                }
            }
            if ( ImGui::Checkbox( "Freeze time (F2)", &bGamePaused ) ) {
                if ( !bOverlayPauseApplied ) {
                    gpTimer->GameSpeed = bGamePaused ? 0.0f : 1.0f;
                }
            }

            ImGui::SeparatorText( "Input" );
            if ( ImGui::Button( "Reapply input template" ) ) {
                if ( gpPlayerData != nullptr ) {
                    gpPlayerData->reapplyInputBindings();
                }
            }

            ImGui::SeparatorText( "Switch game mode" );
            if ( gpTestDriveInstance != nullptr ) {
                const eGameMode activeGameMode =
                    gpTestDriveInstance->getActiveGameMode();
                if ( ImGui::BeginCombo(
                         "##gamemode",
                         ( activeGameMode >= 0 && activeGameMode < GM_Count )
                             ? kGameModeNames[activeGameMode]
                             : "" ) ) {
                    for ( int n = 0; n < GM_Count; n++ ) {
                        const bool bSelected = ( int( activeGameMode ) == n );
                        if ( ImGui::Selectable( kGameModeNames[n], bSelected ) ) {
                            if ( eGameMode( n ) != activeGameMode &&
                                 gpActiveGameMode != nullptr ) {
                                gpActiveGameMode->requestExit();
                                gpTestDriveInstance->setNextGameMode(
                                    eGameMode( n ) );
                                setOverlayVisible( false );
                            }
                        }
                        if ( bSelected ) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            ImGui::EndTabItem();
        }

        // --- Game mode tools ---
        if ( ImGui::BeginTabItem( "Game mode" ) ) {
            if ( gpActiveGameMode != nullptr ) {
                gpActiveGameMode->drawDebug( deltaTime );
            }
            ImGui::EndTabItem();
        }

        // --- Services ---
        if ( ImGui::BeginTabItem( "Services" ) ) {
            static char sLookText[64] = {};
            ImGui::InputText( "Find by name", sLookText, sizeof( sLookText ) );
            for ( GameSystem *pService : gpTestDriveInstance->getServices() ) {
                if ( !pService->hasDebugMenu() ) {
                    continue;
                }
                if ( *sLookText != '\0' ) {
                    std::string serviceNameLowerCase = pService->getName();
                    std::transform( serviceNameLowerCase.begin(),
                                    serviceNameLowerCase.end(),
                                    serviceNameLowerCase.begin(), tolower );
                    if ( serviceNameLowerCase.find( sLookText ) ==
                         std::string::npos ) {
                        continue;
                    }
                }
                if ( ImGui::CollapsingHeader( pService->getName() ) ) {
                    pService->drawDebug( deltaTime );
                }
            }
            ImGui::EndTabItem();
        }

        // --- Full debug menu (legacy) ---
        if ( ImGui::BeginTabItem( "Full debug" ) ) {
            gpTestDriveInstance->drawDebugMenuContents( deltaTime );
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    const ImGuiKey cancelKey = ImGui::GetIO().ConfigNavSwapGamepadButtons
                                   ? ImGuiKey_GamepadFaceDown
                                   : ImGuiKey_GamepadFaceRight;
    if ( ImGui::IsKeyPressed( cancelKey, false ) ||
         ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
        setOverlayVisible( false );
    }

    ImGui::End();
}

#endif

void GSDebug::terminate() {}
