#pragma once

#include "flash/mng_flash.h"
#include "core/notifier.h"

#include "game/scenaric/parameters/game_parameter.h"
#include "lobby_list_vehicles.h"

class CarDesc;
class FlashPlayer;
class GMLobby;

// MngLobby +0x6798: the session slots shown in the lobby player list and their
// display order.
struct LobbyListPlayer {
    static constexpr int32_t kMaxPlayers = 16;

    int32_t Slots[kMaxPlayers]; // +0x00, -1 = empty row
    int32_t Ranks[kMaxPlayers]; // +0x11c

    LobbyListPlayer();

    inline int32_t getSortedSlot( const int32_t row ) const {
        return Slots[Ranks[row]];
    }

    void clear();
    void sortByLobbyScore();
    int32_t findRow( const int32_t slot ) const;
    void kickSelectedPlayer( MngLobby &lobby );
};

// Flash listener of the CHALLENG movie: event setup lists, session browser,
// lobby player list and the commands that leave the lobby.
class MngLobby : public MngFlash {
public:
    // onPlayerListChanged codes: player index (joined), kPlayerLeftCode +
    // player index, kSessionDataChanged.
    static constexpr int32_t kPlayerLeftCode = 0x400;
    static constexpr int32_t kSessionDataChanged = 0x800;

public:
    const char *getName() const override { return "Lobby"; }

    inline void setOwner( GMLobby *pNewOwner ) { pOwner = pNewOwner; }
    inline GMLobby *getOwner() const { return pOwner; }
    inline FlashPlayer *getFlashPlayer() const { return pFlashPlayer; }
    inline void onVehicleListOpened() {
        bInSession = false;
        bShowPlayerInfo = false;
        bVehicleListOpen = true;
    }
    inline void onVehicleListClosed() { bVehicleListOpen = false; }
    inline bool isVehicleListOpen() const { return bVehicleListOpen; }
    inline LobbyListPlayer &getListPlayer() { return listPlayer; }
    inline GameParameter &getOffroadSetting() { return offroadSetting; }
    inline GameParameter &getSetting0x8d8() { return setting0x8d8; }
    inline GameParameter &getCollisionsSetting() { return collisionsSetting; }
    inline GameParameterChoice &getDrivingAidsSetting() {
        return drivingAidsSetting;
    }

    inline bool isShowingPlayerInfo() const { return bShowPlayerInfo; }
    inline void resetVehicleList() { vehicleList.resetList(); }

    void onPlayerListChanged( const int32_t code );
    void onHostGameResult( const bool bSuccess );
    void onJoinSessionResult( const bool bSuccess, const bool bFromLobby );

public:
    MngLobby();
    ~MngLobby();

    bool initialize( TestDriveGameInstance * ) override;
    void tick( float deltaTime, float totalTime ) override;
    void terminate() override;
    void reset() override;
    void pause() override;

    bool onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) override;

private:
    static constexpr int32_t kNumLobbyRows = 8;
    static constexpr uint32_t kJoinResultDelayMs = 3000u;
    static constexpr uint32_t kReadyGuardMs = 2000u;
    static constexpr uint32_t kAutoDeclareDelayMs = 5000u;
    static constexpr uint32_t kDisconnectPopupMs = 5000u;

    // MngLobby +0x70: the CP2PGameService game data observer
    class GameDataNotifier : public Notifier {
    public:
        explicit GameDataNotifier( MngLobby *pLobby ) : pOwner( pLobby ) {}
        void onUpdate( uint32_t param ) override {
            pOwner->onPlayerListChanged( int32_t( param ) );
        }

    private:
        MngLobby *pOwner;
    };

private:
    bool handleMessage( FlashMessage *pMessage, FlashPlayer *pPlayer );
    void resetSessionParams();
    void showPlayers();
    void declareLocalCar( const CarDesc &car );
    void reinstallLocalCar( const CarDesc &car );
    void onReady();
    void onHostLaunch();
    void onHostQuit();
    void clearPlayerRow( const int32_t row );
    void hidePlayerInfo();
    void changeVehicle();

private:
    GMLobby *pOwner;
    FlashPlayer *pFlashPlayer;

    uint32_t disconnectAtMs;
    bool bInSession;
    bool bShowPlayerInfo;
    bool bVehicleListOpen;
    bool bGamesListOpen;
    bool bHeadLineSelected;

    uint32_t readyTimerMs; // +0x7588 ready guard (net time)
    uint32_t readyAtMs;    // +0x758c ready auto-declare (net time)
    bool bPendingConnect;
    bool bJoinPending;
    bool bJoinDone;
    uint32_t joinTick;

    GameParameterBool offroadSetting;       // +0x868 "Lofr"
    GameParameterBool setting0x8d8;         // +0x8d8 (not listed)
    GameParameterBool collisionsSetting;    // +0x948 "Lcol"
    GameParameterChoice drivingAidsSetting; // +0x9b8 "LDrA"
    GameParameterNumber playersSetting;     // +0xa38 "Lply"
    LobbyListVehicles vehicleList;
    LobbyListPlayer listPlayer;
    GameDataNotifier gameDataNotifier;
};
