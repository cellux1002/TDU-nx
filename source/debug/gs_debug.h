#pragma once

#include "game/gs_base.h"

class GSDebug : public GameSystem {
public:
    const char *getName() const override { return "Service : Debug"; }

public:
    GSDebug();
    ~GSDebug();

    bool initialize( TestDriveGameInstance * ) override;
    void tick( float totalTime, float deltaTime ) override;
    void terminate() override;

private:
    void tickKeyboardShortcuts();
    void tickGamepadCombo();
    void setOverlayVisible( bool bVisible );
    void setLegacyDebugVisible( bool bVisible );
    void setGMDebugMenuVisible( bool bVisible );
    void updatePauseState();
    void updateImguiFocus();
    bool isOverlayActive() const {
        return bOverlayVisible || bLegacyDebugVisible || bGMDebugMenuVisible;
    }

#ifdef OTDU_USE_IMGUI
    void drawOverlay( float deltaTime );
    void updateFPSGraph( float deltaTime );
    void drawFPSGraph();
#endif

private:
    bool bGamePaused = false;
    bool bPauseTriggered = false;

    bool bF1Triggered = false;
    bool bF3Triggered = false;
    bool bF11Triggered = false;

    bool bOverlayVisible = false;     // controller overlay (F1 / L3+R3)
    bool bLegacyDebugVisible = false; // legacy debug menu (F11 / overlay)
    bool bGMDebugMenuVisible = false; // game mode debug menu (F3 / overlay)
    bool bOverlayJustOpened = false;

    bool bPauseWhileOverlayOpen = true;
    float savedGameSpeed = 1.0f;
    bool bOverlayPauseApplied = false;

    // Gamepad combo (D-Pad Up + R3 press edge) toggles the overlay
    bool bComboLatch = false;

    // FPS counter & frame-time graph (toggleable from the overlay)
    bool bShowFPSGraph = false;
    static constexpr int32_t kFPSGraphHistory = 120;
    float fpsFrameTimesMs[kFPSGraphHistory] = {};
    int32_t fpsFrameWriteIndex = 0;
    int32_t fpsFrameCount = 0;
};
