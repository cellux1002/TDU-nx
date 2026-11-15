#pragma once

#include "render/draw_list.h"

class CameraGame;
class CarState;
class P2PPlayer;
class VehicleBase;

// Spectator camera controller
class SpectatorController {
public:
    inline bool isActive() const { return bActive; }
    inline void setSwitchAllowed( const bool bAllowed ) {
        bSwitchAllowed = bAllowed;
    }
    inline void requestSwitch( const bool bToPrevious ) {
        bSwitchRequested = true;
        bSwitchToPrevious = bToPrevious;
    }

public:
    SpectatorController();
    virtual ~SpectatorController() {}

    bool initialize();
    void terminate();

    bool enter();
    void exit();
    void scheduleAutoSwitch();
    void selectPlayer( const int32_t playerIndex );
    void draw();

private:
    void setFade( const uint8_t r,
                  const uint8_t g,
                  const uint8_t b,
                  const uint8_t alpha );
    void selectNextPlayer();
    void selectPreviousPlayer();
    void update();
    void encodeFade();

private:
    bool bActive;             // +0x10
    bool bInitialized;        // +0x11
    int32_t unknown0x18;      // +0x18
    uint32_t autoSwitchTick;  // +0x1c
    uint32_t lastSwitchTick;  // +0x24
    uint32_t fadeStartTick;   // +0x28
    uint8_t fadeTargetAlpha;  // +0x31
    uint8_t fadeAlpha;        // +0x32
    uint8_t fadeR;            // +0x33
    uint8_t fadeG;            // +0x34
    uint8_t fadeB;            // +0x35
    bool bFadeEncoded;        // +0x36
    DrawList fadeDrawList;    // +0x40
    bool unknown0x784;        // +0x784
    bool bSwitchRequested;    // +0x785
    bool bSwitchAllowed;      // +0x786
    CameraGame *pSavedCamera; // +0x788
    bool bLocalCarWasPaused;  // +0x78c
    bool bSwitchToPrevious;   // +0x78d
    bool bSavedMouseCam;      // +0x78e
    bool bLocalCarHidden;     // +0x78f
    uint32_t lastValidTick;   // +0x794
};
