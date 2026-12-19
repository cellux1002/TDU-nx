#include "shared.h"
#include "gs_debug.h"

#include "gs_timer.h"
#include "render/text_renderer.h"
#include "gs_imgui.h"
#include "game/gm_base.h"
#include "input/ed_dev.h"
#include "input/devices/joystick.h"
#include "player_data/gs_playerdata.h"
#include "player_data/opentdu_settings.h"
#include "player_data/user_profile.h"
#include "render/gs_render.h"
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

    if ( bShowFPSGraph ) {
        updateFPSGraph( deltaTime );
        gpImgui->requestOverlayFrame();
        drawFPSGraph();
    }
#endif
}

#ifdef OTDU_USE_IMGUI
void GSDebug::updateFPSGraph( float /*deltaTime*/ ) {
    if ( gpTimer == nullptr ) {
        return;
    }

    // Real (unscaled by GameSpeed) frame time, in milliseconds
    const float frameMs = gpTimer->SystemDeltaTime * 1000.0f;
    fpsFrameTimesMs[fpsFrameWriteIndex] = frameMs;
    fpsFrameWriteIndex = ( fpsFrameWriteIndex + 1 ) % kFPSGraphHistory;
    if ( fpsFrameCount < kFPSGraphHistory ) {
        fpsFrameCount++;
    }
}

void GSDebug::drawFPSGraph() {
    if ( fpsFrameCount <= 0 || gpImgui == nullptr ) {
        return;
    }

    float worstMs = 0.0f;
    float sumMs = 0.0f;
    for ( int32_t i = 0; i < fpsFrameCount; i++ ) {
        const float ms = fpsFrameTimesMs[i];
        sumMs += ms;
        if ( ms > worstMs ) {
            worstMs = ms;
        }
    }
    const float avgMs = sumMs / static_cast<float>( fpsFrameCount );
    const float avgFps = ( avgMs > 0.0f ) ? ( 1000.0f / avgMs ) : 0.0f;

    const ImGuiViewport *pViewport = ImGui::GetMainViewport();
    if ( bOverlayVisible ) {
        // Keep the overlay's header (top-left) readable
        ImGui::SetNextWindowPos(
            ImVec2( pViewport->WorkPos.x + pViewport->WorkSize.x - 12.0f,
                    pViewport->WorkPos.y + 12.0f ),
            ImGuiCond_Always, ImVec2( 1.0f, 0.0f ) );
    } else {
        ImGui::SetNextWindowPos(
            ImVec2( pViewport->WorkPos.x + 12.0f,
                    pViewport->WorkPos.y + 12.0f ),
            ImGuiCond_Always, ImVec2( 0.0f, 0.0f ) );
    }
    ImGui::SetNextWindowBgAlpha( 0.35f );

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_AlwaysAutoResize;
    ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 6.0f, 4.0f ) );
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( 4.0f, 2.0f ) );

    char text[64];
    snprintf( text, sizeof( text ), "%.0f FPS   %.1f ms", avgFps, avgMs );
    if ( ImGui::Begin( "##fps_graph", nullptr, flags ) ) {
        ImGui::TextUnformatted( text );
        if ( gGameFramePhaseTimes.WindowFps > 0.0f ) {
            ImGui::Text( "tick %.1f  draw %.1f  flush %.1f  inst %.1f ms",
                         gGameFramePhaseTimes.TickMs,
                         gGameFramePhaseTimes.DrawMs,
                         gGameFramePhaseTimes.FlushMs,
                         gGameFramePhaseTimes.InstMs );
            ImGui::Text( "  tick: svc %.1f  gm %.1f  mgr %.1f",
                         gGameFramePhaseTimes.ServicesMs,
                         gGameFramePhaseTimes.GameModeMs,
                         gGameFramePhaseTimes.ManagersMs );
            ImGui::Text( "  world: center %.1f  spot %.1f  sectors %.1f  maps %.1f  seams %.1f  gather %.1f",
                         gGameFramePhaseTimes.WorldCenterMs,
                         gGameFramePhaseTimes.WorldSpotMs,
                         gGameFramePhaseTimes.WorldSectorsMs,
                         gGameFramePhaseTimes.WorldMapsMs,
                         gGameFramePhaseTimes.WorldSeamsMs,
                         gGameFramePhaseTimes.WorldGatherMs );
            ImGui::Text( "         sector: hmap %.1f  impostor %.1f  rebase %.1f  total %.1f",
                         gGameFramePhaseTimes.WorldSectorHeightmapMs,
                         gGameFramePhaseTimes.WorldSectorImpostorMs,
                         gGameFramePhaseTimes.WorldSectorRebaseMs,
                         gGameFramePhaseTimes.WorldSectorTickMs );
            ImGui::Text( "  input: poll %.1f  devupdate %.1f  devtick %.1f  actions %.1f  ffb %.1f",
                         gGameFramePhaseTimes.PollEventsMs,
                         gGameFramePhaseTimes.DeviceUpdateMs,
                         gGameFramePhaseTimes.DeviceDevTickMs,
                         gGameFramePhaseTimes.DeviceActionsMs,
                         gGameFramePhaseTimes.DeviceFfbMs );
            ImGui::Text( "  flush: begin %.1f  record %.1f  end %.1f",
                         gGameFramePhaseTimes.FlushBeginMs,
                         gGameFramePhaseTimes.FlushRecordMs,
                         gGameFramePhaseTimes.FlushEndMs );
            ImGui::Text( "         present %.1f  prep %.1f",
                         gGameFramePhaseTimes.FlushPresentMs,
                         gGameFramePhaseTimes.FlushPrepareMs );
            ImGui::Text( "  record: fill %.1f  exec %.1f  mip %.1f  postfx %.1f",
                         gGameFramePhaseTimes.RecordFillMs,
                         gGameFramePhaseTimes.RecordExecMs,
                         gGameFramePhaseTimes.RecordMipMs,
                         gGameFramePhaseTimes.RecordPostFxMs );
            ImGui::Text( "  draws %.0f  matbinds %.0f (per frame)",
                         gGameFramePhaseTimes.DrawCalls,
                         gGameFramePhaseTimes.MaterialBinds );
            ImGui::Text( "  exec: mat %.1f  setup %.1f  instbind %.1f  drawcmd %.1f",
                         gGameFramePhaseTimes.ExecMatBindMs,
                         gGameFramePhaseTimes.ExecSetupBindMs,
                         gGameFramePhaseTimes.ExecInstBindMs,
                         gGameFramePhaseTimes.ExecDrawCmdMs );
            ImGui::Text( "        instanced %.0f  matrix %.0f draws",
                         gGameFramePhaseTimes.ExecInstancedDraws,
                         gGameFramePhaseTimes.ExecMatrixDraws );
            ImGui::Text( "        mat: bind %.1f  scene %.1f | inst: uva %.1f  const %.1f  light %.1f",
                         gGameFramePhaseTimes.ExecMatBindMs,
                         gGameFramePhaseTimes.ExecMatSceneMs,
                         gGameFramePhaseTimes.ExecInstUvaMs,
                         gGameFramePhaseTimes.ExecInstConstMs,
                         gGameFramePhaseTimes.ExecInstLightMs );
            ImGui::Text( "  drawcmd: prepare %.1f  heightmap %.1f  record %.1f",
                         gGameFramePhaseTimes.ExecPrepareMs,
                         gGameFramePhaseTimes.ExecHeightmapMs,
                         gGameFramePhaseTimes.ExecRecordMs );
            ImGui::Text( "  prep: cpu %.1f  pipe %.1f(%0.f)  vb %.1f(%.0f)  desc %.1f(%0.f)  push %.1f(%.0f)",
                         gGameFramePhaseTimes.PrepCpuMs,
                         gGameFramePhaseTimes.PrepPipeMs,
                         gGameFramePhaseTimes.PrepPipeBinds,
                         gGameFramePhaseTimes.PrepVbMs,
                         gGameFramePhaseTimes.PrepVbBinds,
                         gGameFramePhaseTimes.PrepDescMs,
                         gGameFramePhaseTimes.PrepDescBinds,
                         gGameFramePhaseTimes.PrepPushMs,
                         gGameFramePhaseTimes.PrepPushBinds );
            for ( int32_t i = 0;
                  i < GameFramePhaseTimes::kNumTopServices; i++ ) {
                if ( gGameFramePhaseTimes.TopServiceName[i][0] != '\0' ) {
                    ImGui::Text( "  svc%d %.1f %s", i,
                                 gGameFramePhaseTimes.TopServiceMs[i],
                                 gGameFramePhaseTimes.TopServiceName[i] );
                }
            }
            for ( int32_t i = 0; i < GameFramePhaseTimes::kNumTopScenes; i++ ) {
                if ( gGameFramePhaseTimes.TopSceneName[i][0] != '\0' ) {
                    ImGui::Text( "  scene%d %.1f %s", i,
                                 gGameFramePhaseTimes.TopSceneMs[i],
                                 gGameFramePhaseTimes.TopSceneName[i] );
                }
            }
            for ( int32_t i = 0;
                  i < GameFramePhaseTimes::kNumTopManagers; i++ ) {
                if ( gGameFramePhaseTimes.TopManagerName[i][0] != '\0' ) {
                    ImGui::Text( "  mgr%d %.1f %s", i,
                                 gGameFramePhaseTimes.TopManagerMs[i],
                                 gGameFramePhaseTimes.TopManagerName[i] );
                }
            }
        }

        // 60 FPS line as baseline; expand when frames are worse than 30 FPS
        const float scaleMax = std::max( 20.0f, std::min( worstMs, 200.0f ) );
        ImGui::PushStyleColor( ImGuiCol_FrameBg, ImVec4( 0.0f, 0.0f, 0.0f, 0.25f ) );
        ImGui::PushStyleColor(
            ImGuiCol_PlotLines,
            ( avgFps >= 55.0f ) ? ImVec4( 0.30f, 0.90f, 0.40f, 1.0f )
                                : ( ( avgFps >= 28.0f )
                                        ? ImVec4( 0.95f, 0.80f, 0.25f, 1.0f )
                                        : ImVec4( 0.95f, 0.30f, 0.25f, 1.0f ) ) );
        ImGui::PlotLines( "##fps_lines", fpsFrameTimesMs, fpsFrameCount,
                          fpsFrameWriteIndex % kFPSGraphHistory, nullptr, 0.0f,
                          scaleMax, ImVec2( 150.0f, 36.0f ) );
        ImGui::PopStyleColor( 2 );
    }
    ImGui::End();

    ImGui::PopStyleVar( 2 );
}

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
            ImGui::Checkbox( "FPS counter / frame time graph", &bShowFPSGraph );

            ImGui::SeparatorText( "Rendering" );
            {
                float renderScale = OpenTDUSettings::GetRenderScale();
                if ( ImGui::SliderFloat( "3D render scale", &renderScale, 0.5f,
                                         1.0f, "%.2f" ) ) {
                    OpenTDUSettings::SetRenderScale( renderScale );
                    OpenTDUSettings::Save();
                }
                ImGui::SameLine();
                if ( ImGui::SmallButton( "1.0" ) ) {
                    OpenTDUSettings::SetRenderScale( 1.0f );
                    OpenTDUSettings::Save();
                }
                if ( gpRender != nullptr && gpRender->isInitialized() ) {
                    ImGui::Text( "Scene: %ux%u (UI %ux%u)",
                                 gpRender->getSceneWidth(),
                                 gpRender->getSceneHeight(), gWindowWidth,
                                 gWindowHeight );
                }
            }

            ImGui::SeparatorText( "Input" );
            {
#ifdef OTDU_SWITCH
                bool bSwapGearButtons = OpenTDUSettings::GetSwapGearButtons();
                if ( ImGui::Checkbox( "Swap LB/RB gear shift (driving)",
                                      &bSwapGearButtons ) ) {
                    OpenTDUSettings::SetSwapGearButtons( bSwapGearButtons );
                    OpenTDUSettings::Save();
                }
#endif
            }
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
