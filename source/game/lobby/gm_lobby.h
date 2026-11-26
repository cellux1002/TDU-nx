#pragma once

#include "game/gm_world.h"

#include "core/popup_callback.h"
#include "game/map/map_screenshot_bank.h"
#include "game/map/mng_map_viewer.h"
#include "game/map/mng_trac_road.h"
#include "game/mission/map_cursor.h"
#include "game/mng_logo_display.h"
#include "game/scenaric/mng_spots.h"
#include "online/mng_chat.h"
#include "online/p2p_game_service.h"
#include "render/mng_cam_gps.h"

#include "lobby_cameras.h"
#include "mng_custom_race.h"
#include "mng_lobby.h"

class EntityCheckPoint;
class FlashPlayer;
struct Material;

// Challenge spot lobby
class GMLobby : public GameModeWorldBase,
                public PopupCallback,
                public IP2PSessionListener {
public:
    enum eLobbyState : int32_t {
        LS_None = -1,
        LS_TrackPreview = 0,
        LS_PlayersView = 1,
        LS_SpectatorView = 2,
    };

    enum eStateProcess : int32_t {
        SP_Init = 0xc0c0,
        SP_Update = 0xc0c1,
        SP_Term = 0xc0c2,
    };

    // Event game types
    enum eEventGameType : int32_t {
        EGT_TimeAttack = 0,
        EGT_Speed = 1,
        EGT_Driving = 2,
        EGT_Race = 3,
    };

    // Event spot types
    enum eEventSpotType : int32_t {
        EST_Solo = 0xc0c0,
        EST_Multi = 0xc0c1,
        EST_Club = 0xc0c2,
    };

public:
    inline bool isSpectatorMode() const { return bSpectatorMode; }
    inline void setSpectatorMode( const bool value ) { bSpectatorMode = value; }
    inline bool isReturningToSession() const { return bReturningToSession; }
    inline void setReturningToSession( const bool value ) {
        bReturningToSession = value;
    }
    inline MngFade &getFade() { return mngFade; }
    inline SpotMap *getSpot() const { return pSpot; }
    inline MngTracRoadMap &getTracRoadMap() { return mngTracRoadMap; }
    inline float getRouteDistanceKm() const { return routeDistanceKm; }
    inline void setInfoSpot( SpotMap *pInfoSpot ) {
        // FUN_0075bfb0
        pPendingLureSpot = ( pInfoSpot != nullptr ) ? pInfoSpot : pSpot;
    }
    inline void restorePlayersViewTarget() {
        playersViewCamera.restoreTarget();
    }
    void focusPlayersViewOnSlot( const int32_t playerIndex );
    inline void setLobbyState( const int32_t state ) { stateChange( state ); }
    inline bool isSpotChangeAllowed() const { return bSpotChangeAllowed; }
    bool isPlayersViewStreamed() const;
    void showLocalPlayerCar( const bool bShow );
    inline void setPreviewCameraEnabled( const bool bEnabled ) {
        if ( pPreviewCamera != nullptr ) {
            pPreviewCamera->setEnabled( bEnabled );
        }
    }
    inline void releasePreviewCamera() {
        if ( pPreviewCamera != nullptr ) {
            pPreviewCamera->term();
            pPreviewCamera = nullptr;
        }
    }

public:
    GMLobby();
    ~GMLobby();

    void initialize() override;
    void reset() override;
    void tick( float deltaTime, float totalTime ) override;
    void draw( float deltaTime, float totalTime ) override;
    void pause() override;
    void destroy() override;
    bool onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) override;

    void onClose( ePopupAnswer answer, void *pData, int32_t userData ) override;

    // IP2PSessionListener (retail GMLobby +0xffdc0, vtable 0xf3526c)
    void onPlayerJoined( const int32_t playerIndex ) override;
    void onPlayerRemoving( const int32_t playerIndex ) override;
    void onPlayerRemoved( const int32_t playerIndex ) override;
    bool onGameModeAction( const int32_t senderIndex,
                           edStore &message,
                           edStore &reply ) override;
    void onSessionLost( const uint32_t gameID, const int32_t reason ) override;
    void onActionAnswer( const int32_t senderIndex,
                         const uint16_t requestCRC,
                         const bool bAcked,
                         edStore *pReply ) override;
    bool onInterClubInfo( const int32_t senderIndex,
                          edStore &message,
                          edStore &reply );
    void onPlayerState( const int32_t playerIndex ) override {}
    void onBecameGameMaster() override {}

    bool sendUpdateSession( const int32_t playerIndex );
    void tickDebugSession();
    void leaveLobbySession();

    void showPlayersView();
    void showTrackPreview();
    void snapStreamingToPlayerSpawn();
    void quitLobby();
    void onMapSpotChanged();
    void changeSpot();

    EntityCheckPoint *findCheckpoint( const int32_t index );
    inline int32_t getMaxCheckpointIndex() const { return maxCheckpointIndex; }
    inline MngLobby &getMngLobby() { return mngLobby; }
    void updateLevelAndCarLocks();

    // OTDU_ADDITION: Custom Race (see game/mission/custom_race.h)
    void applyCustomRace( const bool bEnabled,
                          const CustomRace::Settings &settings );
    // A vehicle was picked from the vehicle list
    void onVehicleChanged();

private:
    static constexpr int32_t kNumGridSlots = 8;

private:
    bool stateChange( const int32_t state );
    bool stateProcess( const int32_t state,
                       const float deltaTime,
                       const eStateProcess process );

    static void OnPlayersViewFadeOut( void *pData, void *pSource );
    static void OnTrackPreviewFadeOut( void *pData, void *pSource );
    static bool OnLurePictureLoaded( MapScreenshotBank *pBank,
                                     void *pUserData );
    static void LurePictureDrawCallback( FlashRECT *pViewport,
                                         float depth,
                                         DrawList *pDrawList,
                                         void *pUserData,
                                         FlashResource *pResource,
                                         const char *pClipName );

    inline void requestPlaceCar() {
        bPlaceCarRequest = true;
        placeCarRequestTime = 0u;
    }

    void quitToSpotOrFreeRide();
    void returnToSession( const bool bClubJoin );
    void resetCheckpoints();
    bool loadPlayerCar();
    void placeLocalPlayerCar();
    bool refreshChallengeInfos();
    void updateTrackPreview( SpotMap *pTargetSpot );
    bool updateNbGames();
    void updateRecordsAndRewards();
    void updateLurePicture();
    void onLurePictureLoaded();
    void releaseLurePictures();

    // OTDU_ADDITION: Custom Race
    void tickCustomRace();
    void drawCustomRacePrompt();
    void refreshCustomRaceInfos();
    void onCustomRaceMenuClosed( const bool bValidated,
                                 const CustomRace::Settings &settings );

private:
    int32_t curState;
    int32_t prevState;
    int32_t nextState;
    float stateInitTime;

    SpotMap *pSpot;
    bool bSpectatorMode;
    LobbyCamera *pPreviewCamera;
    LobbyCameraRoutePreview routePreviewCamera;
    LobbyCameraStartOrbit startOrbitCamera;
    LobbyCameraCheckpointFlyby checkpointFlybyCamera;

    FlashPlayer *pFlashPlayer;
    bool bReturningToSession;

    MngLobby mngLobby;
    MngLogoDisplay mngLogoDisplay;
    MngTracRoadMap mngTracRoadMap;
    MngCamGPS mngCamGPS;
    MngChat mngChat;
    MngSpots mngSpots;
    MngMapViewer mngMapViewer;
    MapCursor mapCursor;
    MapScreenshotBank lurePictureBank;

    ScenaricBank *pCheckpointBank;
    int32_t gameType;
    int32_t spotType;
    int32_t maxCheckpointIndex;
    float routeDistanceKm;

    Material *pLurePicture;
    bool bLureReleasePending; // OTDU_ADDITION (see updateLurePicture)
    SpotMap *pPendingLureSpot;

    LobbyCameraPlayersView playersViewCamera;

    SpotMap *pPendingTeamSpot;
    bool bExitPending;
    bool bShowNoSessionPopup;
    SpotScreensBank fallbackLureBank;
    bool bPlaceCarRequest;
    bool bPlayersViewStreamed;
    uint32_t placeCarRequestTime;
    uint32_t nbGamesRefreshTime;
    uint32_t spotChangeTimeout;
    bool bSpotChangeAllowed;
    uint32_t unknown0x11a59c;
    bool bQuickmatchJoin;

    // OTDU_ADDITION: Custom Race
    MngCustomRace mngCustomRace;
    bool bCustomRacePromptVisible = false;
    bool bCustomRacePromptInMovie = false;
    // The vehicle list was opened to start the custom race
    bool bCustomRaceVehiclePending = false;
    bool bCustomRaceVehicleListSeen = false;
    bool bCustomRaceVehicleAccepted = false;
};

// GM_Lobby when it is the active game mode and not exiting
GMLobby *GetActiveLobby();
void ShowLobbyPlayerCar( const int32_t playerIndex, const bool bShow );
