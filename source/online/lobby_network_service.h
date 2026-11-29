#pragma once

#include "online/p2p_game_service.h"

// Told about every Database (USERDATABASE) reply by FUN_008854a0
class IDatabaseListener {
public:
    virtual ~IDatabaseListener() {}

    virtual void onActionComplete( const uint16_t replyID,
                                   const uint8_t status,
                                   const int32_t requestID ) = 0;
    virtual void onRequestFailed( const int32_t requestID ) = 0;
};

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

    // Create/join request state (game invite, quickmatch, club join)
    enum eJoinState : int32_t {
        JS_None = 0,
        JS_Requested = 1,
        JS_JoinPending = 2,
        JS_JoinAsync = 3,
        JS_JoinP2P = 4, // "_create_join_session_state == JoinP2P"
        JS_Unknown6 = 6,
    };

    static constexpr uint32_t kOnlineEventField124 = 0xc0c0c0de;

    CLobbyNetworkService();

    void initialize();
    void refresh();
    void terminate();
    bool startGame();
    void setSpectatorOrPlayerOnJoin();
    void resetCreateJoinRequestState();
    void launchInviteSpot();
    void declareEvent( const uint16_t eventID,
                       const CP2PGameService::LobbyEventParams &params );
    void onNetworkEvent( const uint16_t eventID,
                         const int32_t senderIndex,
                         const CP2PGameService::LobbyEventParams &params );

    inline bool areServicesActive() const { return bServicesActive; }
    inline int32_t getJoinState() const { return joinState; }
    inline void setJoinState( const int32_t state ) { joinState = state; }
    inline void setSessionListener( IP2PSessionListener *pListener ) {
        pSessionListener = pListener;
    }
    inline IDatabaseListener *getDatabaseListener() const {
        return pDatabaseListener;
    }
    inline void setDatabaseListener( IDatabaseListener *pListener ) {
        pDatabaseListener = pListener;
    }

private:
    IDatabaseListener *pDatabaseListener;  // +0x8
    bool bInitialized;                     // +0x8258
    int32_t joinState;                     // +0x825c
    edNetAddress inviteHostAddress;        // +0x8270
    int32_t inviteMaxPlayers;              // +0x82c0
    uint32_t inviteGameID;                 // +0x82d8
    uint64_t inviteSpotHashcode;           // +0x84d8
    IP2PSessionListener *pSessionListener; // +0x8560
    bool bWaitingPopupShown;               // +0x8564
    bool bServicesActive;                  // +0x85cc
    bool bP2PInit;                         // +0x85cd
};

extern CLobbyNetworkService gLobbyNetworkService;
