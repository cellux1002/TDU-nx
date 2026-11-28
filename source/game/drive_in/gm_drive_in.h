#pragma once

#include "game/lobby/gm_lobby_base.h"

#include "flash/mng_flash.h"
#include "game/map/map_screenshot_bank.h"
#include "game/mng_net_resource.h"
#include "online/lobby_network_service.h"
#include "render/mng_reflection.h"

#include "drive_in_challenge_list.h"
#include "scene_drive_in.h"

class DrawList;
class FlashPlayer;
class FlashResource;
class GMDriveIn;
struct Material;
struct FlashRECT;

class MngDriveIn : public MngFlash {
public:
    inline void setOwner( GMDriveIn *pNewOwner ) { pOwner = pNewOwner; }
    inline FlashPlayer *getMovie() const { return pFlashPlayer; }

public:
    MngDriveIn();

    const char *getName() const override { return "MngDriveIn"; }
    bool initialize( TestDriveGameInstance * ) override;
    void reset() override;
    void terminate() override;
    bool onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) override;

private:
    GMDriveIn *pOwner;         // +0x70
    FlashPlayer *pFlashPlayer; // +0x74
};

class DriveInNetResource : public MngNetResource {
public:
    inline void setOwner( GMDriveIn *pNewOwner ) { pOwner = pNewOwner; }
    inline void setUpload( const bool bUpload ) { bIsUpload = bUpload; }
    inline bool isUpload() const { return bIsUpload; }

protected:
    void onResourceComplete( const bool bSuccess ) override;

private:
    GMDriveIn *pOwner = nullptr; // +0x1b84
    bool bIsUpload = false;      // +0x1b88
};

struct DriveInIGESlot {
    static constexpr uint32_t kBufferSize = edNetCustomChallenge::kMaxFileSize;

    enum eState : uint32_t {
        S_Empty = 0,
        S_Loaded = 1,
    };

    uint8_t pData[kBufferSize] = {}; // +0x0000
    uint32_t ChallengeID = 0u;       // +0x1fa0
    uint32_t Size = 0u;              // +0x1fa4
    uint32_t State = S_Empty;        // +0x1fa8
    DriveInNetResource Resource;     // +0x1fb0
};

class DriveInIGECache {
public:
    static constexpr int32_t kNumSlots = 16;

public:
    DriveInIGECache();

    void setOwner( GMDriveIn *pOwner );
    void reset();
    DriveInIGESlot *find( const uint32_t challengeID );
    DriveInIGESlot *findByResource( const MngNetResource *pResource );
    DriveInIGESlot *acquire( const uint32_t challengeID );
    void cancelAll();
    void tick( float deltaTime, float totalTime );

private:
    DriveInIGESlot slots[kNumSlots];
    int32_t nextSlot; // +0x3b400
};

class GMDriveIn : public GMLobbyBase, public IDatabaseListener {
public:
    // GSTutorial::displayHelp contexts shown once per visit, also the open
    // panel
    enum eTutorialHelp : int32_t {
        TH_None = 0,
        TH_List = 1,
        TH_Upload = 2,
    };

public:
    inline FlashPlayer *getMovie() const { return pFlashPlayer; }
    inline void closePanel() { tutorialHelp = TH_None; }

public:
    GMDriveIn();
    ~GMDriveIn() override;

    void initialize() override;
    void reset() override;
    void tick( float deltaTime, float totalTime ) override;
    void pause() override;
    void destroy() override;
    bool onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) override;

    void onActionComplete( const uint16_t replyID,
                           const uint8_t status,
                           const int32_t requestID ) override;
    void onRequestFailed( const int32_t requestID ) override;

    void onTransferFinished( DriveInNetResource *pResource,
                             const bool bSuccess,
                             const uint32_t size );
    void openPanel( const eTutorialHelp panel );
    void refreshOwnChallenge();
    void loadSpotPicture();
    void resetIGECache();
    void hideDetails();
    void requestDetails( const DriveInChallengeRecord &record );

private:
    static constexpr uint32_t kOwnChallengePollMs = 10000u;
    static constexpr uint32_t kLaunchPollDelayMs = 1000u;
    static constexpr uint32_t kLaunchTimeoutMs = 5000u;
    static constexpr int32_t kVehicleRestrictionLength = 0x7f;
    static constexpr int32_t kBriefingLength = 0x40;

    enum eUploadState : uint32_t {
        US_Idle = 0,
        US_Checking = 1,
        US_Rejected = 2,
        US_Accepted = 3,
    };

private:
    void tickTutorialHelp();
    void tickOwnChallenge();
    void onSceneStreamed();
    void setupCarPark();
    void cancelTransfers();

    void showDetails();
    void fillDetails( const DriveInIGESlot *pSlot,
                      const DriveInUploadEntry *pUploadEntry );
    void applyDetails( const uint32_t challengeID, const bool bRequireLoaded );
    void refreshDetails();
    void tickBriefing();
    void setCreatorCard( const char *pName, const bool bShow );
    void setBestDriverCard( const char *pName, const bool bShow );
    void resetLaunchButtons();
    void launchChallenge();
    void showLaunchWaiting();
    void stopLaunchWaiting();
    bool tickLaunch();
    void requestUpload();
    void startTextCheck( const char *pText );
    void stopUploadWaiting();
    void tickUpload();
    void startOwnUpload();
    void onOwnUploadFinished( const bool bSuccess );
    void resetUploadButton();

    static bool OnSpotPictureLoaded( MapScreenshotBank *pBank,
                                     void *pUserData );
    static void SpotPictureDrawCallback( FlashRECT *pViewport,
                                         float depth,
                                         DrawList *pDrawList,
                                         void *pUserData,
                                         FlashResource *pResource,
                                         const char *pClipName );

private:
    FlashPlayer *pFlashPlayer;          // +0xffdc8
    Material *pSpotPictureMaterial;     // +0xffdcc
    MapScreenshotBank spotPictureBank;  // +0xffdd0
    MngDriveIn mngDriveIn;              // +0x116ea0
    DriveInNetResource ownResource;     // +0x116f20
    uint32_t ownUploadCRC;              // +0x118aa0 (ownResource +0x1b80)
    MngReflection mngReflection;        // +0x118ab0
    DriveInChallengeList challengeList; // +0x119190
    DriveInUploadList uploadList;       // +0x119630
    SceneDriveIn sceneDriveIn;          // +0x123320
    DriveInIGECache igeCache;           // +0x1240a0
    bool bIGEContextOpened;             // +0x15f4b0
    bool bLaunchPending;                // +0x15f4b1
    uint32_t launchRequestTime;         // +0x15f4b4, also the upload wait
    eUploadState uploadState;           // +0x15f4b8
    uint32_t uploadIGESize;             // +0x15f4bc
    bool bUploadWaiting;                // +0x15f4c0
    bool bSceneStreamed;                // +0x15f4c1
    uint32_t tutorialHelpTime;          // +0x15f4c4
    uint32_t ownChallengePollTime;      // +0x15f4c8
    bool bLaunchBlocked;                // +0x15f4cc, only ever cleared
    eTutorialHelp tutorialHelp;         // +0x15f4d0
    bool bOwnChallengeWatch;            // +0x15f4d4
    bool bTutorialHelpPending;          // +0x15f4d5
    bool bListHelpShown;                // +0x15f4d6
    bool bUploadHelpShown;              // +0x15f4d7
    bool bBriefingPending;              // +0x15f4d8
    bool bDetailsShown;                 // +0x15f4d9
    bool bUploadPopupOpen;              // +0x15f4da
    int32_t bestDriverRequestID;        // +0x15f4dc
    int32_t creatorRequestID;           // +0x15f4e0
    char pVehicleRestriction[kVehicleRestrictionLength + 1]; // +0x15f4e4
    char pBriefing[kBriefingLength + 1];                     // +0x15f564
};
