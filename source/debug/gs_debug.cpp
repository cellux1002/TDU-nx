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

#ifdef OTDU_USE_IMGUI
#include "imgui.h"
#endif

#include <SDL3/SDL.h>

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
    bool bComboDownNow = false;
    for ( uint32_t i = 0; i < gEdDev.MaxNumJoystick; i++ ) {
        DeviceJoystick *pJoystick = gEdDev.getConnectedJoystick( i );
        if ( pJoystick == nullptr || !pJoystick->isGamepad() ) {
            continue;
        }
        if ( pJoystick->isGamepadButtonDown(
                 SDL_GAMEPAD_BUTTON_LEFT_STICK ) &&
             pJoystick->isGamepadButtonDown(
                 SDL_GAMEPAD_BUTTON_RIGHT_STICK ) ) {
            bComboDownNow = true;
            break;
        }
    }

    const uint64_t nowMs = SDL_GetTicks();
    if ( bComboDownNow && !bComboDown ) {
        comboDownStartMs = nowMs;
        bComboTriggered = false;
    }
    bComboDown = bComboDownNow;

    if ( bComboDownNow && !bComboTriggered &&
         nowMs - comboDownStartMs >= kOverlayComboHoldMs ) {
        bComboTriggered = true;
        if ( bOverlayVisible ) {
            setOverlayVisible( false );
        } else {
            setOverlayVisible( true );
        }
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
    }

    if ( bGMDebugMenuVisible && gpActiveGameMode != nullptr ) {
        if ( ImGui::Begin( "Game Mode Debug Menu" ) ) {
            gpActiveGameMode->drawDebug( deltaTime );
        }
        ImGui::End();
    }

    if ( bLegacyDebugVisible ) {
        gpTestDriveInstance->drawDebugMenu( deltaTime );
    }
#endif
}

#ifdef OTDU_USE_IMGUI
void GSDebug::drawOverlay( float deltaTime ) {
    const ImGuiViewport *pViewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos( pViewport->GetCenter(), ImGuiCond_Appearing,
                             ImVec2( 0.5f, 0.5f ) );
    ImGui::SetNextWindowSize( ImVec2( 560.0f, 0.0f ), ImGuiCond_Appearing );
    if ( bOverlayJustOpened ) {
        ImGui::SetNextWindowFocus();
    }

    if ( !ImGui::Begin( "TDU-nx", nullptr,
                        ImGuiWindowFlags_NoCollapse |
                            ImGuiWindowFlags_NoResize ) ) {
        ImGui::End();
        return;
    }

    const bool bJustOpened = bOverlayJustOpened;
    bOverlayJustOpened = false;

    if ( ImGui::Button( "Resume" ) ) {
        setOverlayVisible( false );
    }
    if ( bJustOpened ) {
        ImGui::SetItemDefaultFocus();
    }
    ImGui::SameLine();
    ImGui::TextDisabled( "D-Pad: move  A: select  B: close  L3+R3: toggle" );

    ImGui::Separator();
    ImGui::Text( "%s", TestDrive::GetVersion() );
    const std::string &profileName = gUserProfileRegister.getActiveProfileName();
    ImGui::Text( "Profile: %s",
                 profileName.empty() ? "(none)" : profileName.c_str() );
    if ( gpTestDriveInstance != nullptr ) {
        const eGameMode activeGameMode =
            gpTestDriveInstance->getActiveGameMode();
        if ( activeGameMode >= 0 && activeGameMode < GM_Count ) {
            ImGui::Text( "Game mode: %s", kGameModeNames[activeGameMode] );
        }
    }

    ImGui::SeparatorText( "Options" );
    if ( ImGui::Checkbox( "Pause while overlay is open",
                          &bPauseWhileOverlayOpen ) ) {
        // Re-evaluate the timer with the new setting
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
    if ( ImGui::Checkbox( "Game mode debug tools (F3)",
                          &bGMDebugMenuVisible ) ) {
        updateImguiFocus();
    }
    if ( ImGui::Checkbox( "Full debug menu (F11)", &bLegacyDebugVisible ) ) {
        updateImguiFocus();
    }

    ImGui::SeparatorText( "Input" );
    if ( ImGui::Button( "Reapply input template" ) ) {
        if ( gpPlayerData != nullptr ) {
            gpPlayerData->reapplyInputBindings();
        }
    }

    if ( gpTestDriveInstance != nullptr &&
         ImGui::CollapsingHeader( "Switch game mode" ) ) {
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
                        gpTestDriveInstance->setNextGameMode( eGameMode( n ) );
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
