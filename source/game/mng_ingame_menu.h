#pragma once

#include <array>

#include <cstdint>

#include "game/mng_base.h"
#include "online/p2p_limits.h"

class FlashPlayer;
class TestDriveGameInstance;
struct FlashMessage;

// State of the in-game menu open/close animation
enum eInGameMenuState : int32_t {
    IGMS_Closed = 0,
    IGMS_Opening = 1,
    IGMS_Open = 2,
    IGMS_Closing = 3,
};

// Which in-game menu page is currently open
enum eInGameMenu : int32_t {
    IGM_None = 0,
    IGM_Players = 1, // "players"
    IGM_Radio = 2,   // "radio"
    IGM_Driving = 3, // "driving"
    IGM_Windows = 4, // "windows"
    IGM_Chrono = 5,  // "chrono"
};

// MngInGameMenu — the in-game (pause / interaction) menu manager.
class MngInGameMenu : public Manager {
public:
    inline int32_t getWindowsDirection() const { return WindowsDirection; }
    void resetWindowsDirection();
    inline eInGameMenuState getState() const { return StateMenu; }
    inline eInGameMenu getOpenedMenu() const { return OpenedMenu; }

public:
    MngInGameMenu();
    ~MngInGameMenu();

    void tick( float, float ) override;
    void reset() override;
    void pause() override;
    bool onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer = nullptr );

    inline void setEnabled( const bool bValue ) { bEnabled = bValue; }
    inline void setFlashPlayer( FlashPlayer *pPlayer ) {
        pFlashVariable = pPlayer;
    }

    bool onAskLockStateWith( const int32_t playerIndex );
    void onAnswerLockStateWith( const int32_t playerIndex,
                                const int32_t answer );
    void onAskIsolate( const int32_t playerIndex );
    void onAnswerIsolate( const int32_t playerIndex, const bool bAccepted );

    void refreshDrivingHelpLabel();
    bool canOpenMenu();
    bool changeMenu( eInGameMenu menu );
    void updateMenuTimeout();
    void close();

    inline void clearAskingToLockWith( const int32_t playerIndex ) {
        pbAskingToLockWith[playerIndex] = false;
    }

private:
    FlashPlayer *pFlashVariable;
    bool bEnabled;
    eInGameMenuState StateMenu;
    eInGameMenu OpenedMenu;
    float MenuCloseTimeLeft;
    int32_t CurrentPlayer;
    eInGameMenuState LockStateMenu;
    bool pbAskingToLockWith[kP2PMaxPlayers];
    float pTimeoutAskingToLockWith[kP2PMaxPlayers];
    int32_t CurrentAskingLockPlayer;
    float TimeoutAskingLockPlayer;
    bool pbAcceptedToIsolateWith[kP2PMaxPlayers];
    float TimeoutAskingToIsolate;
    int32_t CurrentAskingToIsolate;
    float TimeoutAskingIsolate;
    bool bMustSaveOnClose;
    int32_t WindowsDirection;
    bool bHasWindows;
    float MaxSpeedImperial;
    float Counter;
    bool bDrivingModeEnabled;

    // OTDU: the menu movie has 8 player rows (+ the "menu" row). Above 8
    // session players the rows list the local player and the 7 nearest.
    static constexpr int32_t kNumMenuPlayerRows = 8;
    std::array<int32_t, kNumMenuPlayerRows> menuRowPlayers;
    int32_t numMenuRowPlayers;
    int32_t menuRowsSessionCount;

private:
    int32_t findMenuPlayer( const int32_t menuSlot ) const;
    void refreshMenuRows();
    void updateInput();
    bool canOpenMap();
    void toggleWindows( bool bPlayAnim );
    void changeDrivingMode( bool bNext, bool bPlayAnim );
    void updatePlayersMenu( FlashPlayer *pPlayer );
    void updateLockIsolateTimeouts();
    void showPlayerPromptAnswer( const int32_t playerIndex,
                                 const bool bAccepted );
    void updateChronoMenu();
    void setChronoTime( float time );
    void setChronoAccelerateMessage();
};

extern MngInGameMenu *gpMngInGameMenu;
