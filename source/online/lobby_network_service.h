#pragma once

#include "online/p2p_game_service.h"

class CLobbyNetworkService {
public:
    // clobby::r_declare_event events
    enum eLobbyEvent : uint16_t {
        LE_PlayerIsReady = 1,
        LE_CarHasChanged = 2,
        LE_Launch = 3,
        LE_HostQuit = 4,
        LE_Kick = 7,
    };

    static constexpr uint32_t kOnlineEventField124 = 0xc0c0c0de;

    CLobbyNetworkService();

    void initialize();
    void refresh();
    void terminate();
    bool startGame();
    void setSpectatorOrPlayerOnJoin();
    void declareEvent( const uint16_t eventID,
                       const CP2PGameService::LobbyEventParams &params );
    void onNetworkEvent( const uint16_t eventID,
                         const int32_t senderIndex,
                         const CP2PGameService::LobbyEventParams &params );

    inline bool areServicesActive() const { return bServicesActive; }

private:
    bool bInitialized;    // +0x8258
    bool bServicesActive; // +0x85cc
    bool bP2PInit;        // +0x85cd
};

extern CLobbyNetworkService gLobbyNetworkService;
