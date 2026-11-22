#pragma once

#include "flash/mng_flash.h"
#include "core/notifier.h"
#include "flash/entities/flash_panel.h"
#include "game/vehicle/car_desc.h"

#include "game/scenaric/parameters/game_parameter.h"
#include "lobby_list_games.h"
#include "lobby_list_parameters.h"
#include "lobby_list_vehicles.h"

class CarDesc;
class P2PPlayer;
class FlashPlayer;
class GMLobby;

// MngLobby +0x6798: the session slots shown in the lobby player list and their
// display order.
struct LobbyListPlayer {
    static constexpr int32_t kMaxPlayers = 16;

    int32_t Slots[kMaxPlayers];  // +0x00, -1 = empty row
    FlashPanelCarSpecs carSpecs; // +0x40
    CarDesc car;                 // +0xa8
    int32_t Ranks[kMaxPlayers];  // +0x11c

    LobbyListPlayer();

    inline int32_t getSortedSlot( const int32_t row ) const {
        return Slots[Ranks[row]];
    }

    void clear();
    void sortByLobbyScore();
    int32_t findRow( const int32_t slot ) const;
    void kickSelectedPlayer( MngLobby &lobby );
    void addSelectedPlayerAsFriend( MngLobby &lobby );
    void showPlayerInfo( MngLobby &lobby );
    void toggleIgnoreSelectedPlayer( MngLobby &lobby );

private:
    P2PPlayer *getPlayerAtRow( const int32_t row ) const;
};

// Flash listener of the CHALLENG movie: event setup lists, session browser,
// lobby player list and the commands that leave the lobby.
// Search collisions filter options (any / on / off), DAT_00f942e8
extern const uint64_t kPrefCollisionsOptions[3];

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

    inline void setGamesListOpen( const bool bOpen ) { bGamesListOpen = bOpen; }
    inline void setHeadLineSelected( const bool bSelected ) {
        bHeadLineSelected = bSelected;
    }
    inline LobbyListGames &getGamesList() { return gamesList; }
    void storeSearchPrefs();
    void loadSearchPrefs();
    void resetSessionParams();
    void loadSessionParams();
    inline GameParameterList &getSessionParameters() {
        return sessionParameters;
    }
    inline GameParameterList &getPrefParameters() { return prefParameters; }
    inline GameParameterBool &getPrivateSetting() { return privateSetting; }
    void onGamesListLoaded( const int32_t numGames );

    void onPlayerListChanged( const int32_t code );
    void onHostGameResult( const bool bSuccess );
    // GMLobby onActionAnswer FUN_0075c2d0: one inter-club answer received
    inline void onInterClubAnswer() {
        if ( interClubAnswersPending > 0 ) {
            interClubAnswersPending--;
        }
    }
    void onJoinSessionResult( const bool bSuccess, const bool bFromLobby );
    void selectFirstSessionCar();
    void swapLocalCar( const CarDesc &car, const bool bOnline );
    void showHostedSession();
    void startInterClubHostSession();
    static void reinstallLocalCar( const CarDesc &car );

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
    void showPlayers();
    void declareLocalCar( const CarDesc &car );
    void onHostGame();
    void refreshGamesList();
    void joinSelectedGame();
    void onReady();
    void onHostLaunch();
    void onHostQuit();
    void onPlayerQuit();
    void retrievePassword();
    void onRentalReturnCheck( const bool bJoining );
    void fillSessionRestrictions( edNetSessionTDU &desc );
    void refreshPlayerSlots();
    void clearPlayerRow( const int32_t row );
    void hidePlayerInfo();
    void cancelSessionSettings();
    void applySessionSettings();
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
    bool bInterClubWait;             // +0x7590
    int32_t interClubAnswersPending; // +0x75d4
    uint32_t interClubWaitStart;     // +0x75d8

    // GameData session settings ("sett" list) and search preferences ("pref")
    GameParameterChoice setting0x88;        // +0x88 (not listed)
    GameParameterChoice vehicleTypeSetting; // +0x188 "VETY"
    GameParameterVehicleRestriction vehicleRestrictionSetting; // +0x208 "VEH0"
    GameParameterChoice levelMinSetting;       // +0x640 (not listed)
    GameParameterChoice levelMaxSetting;       // +0x6c0 (not listed)
    GameParameterBool privateSetting;          // +0x740 "Lpce"
    GameParameterPassword passwordSetting;     // +0x7b0 "Lppp"
    GameParameterBool offroadSetting;          // +0x868 "Lofr" (driving gauge)
    GameParameterBool setting0x8d8;            // +0x8d8 (not listed)
    GameParameterBool collisionsSetting;       // +0x948 "Lcol" (no collisions)
    GameParameterChoice drivingAidsSetting;    // +0x9b8 "LDrA"
    GameParameterNumber playersSetting;        // +0xa38 "Lply"
    GameParameterBool prefAllChallenges;       // +0xad0 "allc"
    bool bPrefByTheme = false;                 // +0xb40
    GameParameterChoice prefCollisionsSetting; // +0xb48 "colf"
    int32_t prefCollisions = 0;                // +0xbc8 (0 any, 1 on, 2 off)
    GameParameterBool prefFilterVehicle;       // +0xbd0 "allv"
    bool bPrefFilterVehicle = false;           // +0xc40
    bool bPrefPrivate = false;                 // +0xc41
    GameParameterList sessionParameters;       // +0xc58
    GameParameterList prefParameters;          // +0xc64
    LobbyListGames gamesList;                  // +0xc70
    LobbyListParameters settingsList;          // 'sett' ("para" widget)
    LobbyListParameters prefsList;             // 'pref'
    LobbyListVehicles vehicleList;
    LobbyListPlayer listPlayer;
    GameDataNotifier gameDataNotifier;
};
