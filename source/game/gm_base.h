#pragma once

class DrawList;
class Manager;
class TestDriveGameInstance;
struct FlashMessage;
class FlashPlayer;

typedef enum eGameMode : int32_t {
    GM_BootMenu = 0,
    GM_FreeRide = 1,
    GM_Map = 2,
    GM_Home = 3,
    GM_Shop = 4,
    GM_Mission = 5,
    GM_GameModeEdit = 6,
    GM_CarShowCase = 7,
    GM_InstantChallenge = 8,
    GM_TestCar = 9,
    GM_Garage = 10,
    GM_Living = 11,
    GM_Sandbox = 12,
    GM_Goodies = 13,
    GM_AvatarShowcase = 14,
    GM_DriveIn = 15,
    GM_Dressing = 16,
    GM_AfterMarket = 17,
    GM_VideoBumper = 18,
    GM_AITrainer = 19,
    GM_CinViewer = 20,
    GM_Estates = 21,
    GM_Club = 22,
    GM_Lobby = 23,
    GM_Login = 24,
    GM_OnlineReplay = 25,
    GM_Intro = 26,
    GM_OutroDemo = 27,
    GM_BoatTour = 28,
    GM_Jail = 29,
    GM_IntroDemo = 30,
    GM_Count = 31,

    GM_Invalid = -1
} eGameMode;

static constexpr const char *kGameModeNames[eGameMode::GM_Count] = {
    "BOOTMENU",     "FREE RIDE",    "MAP",
    "HOME",         "SHOP",         "MISSION",
    "GameModeEdit", "CAR SHOWCASE", "InstantChallenge",
    "TestCar",      "GARAGE",       "LIVING",
    "SandBox",      "Goodies",      "AVATAR SHOWCASE",
    "DRIVE IN",     "DRESSING",     "AFTER MARKET",
    "VIDEO BUMPER", "AI TRAINER",   "CIN VIEWER",
    "ESTATES",      "CLUB",         "LOBBY",
    "LOGIN",        "ONLINEREPLAY", "INTRO",
    "OUTRO DEMO",   "BOATTOUR",     "JAIL",
    "INTRO DEMO" };

// Used by .ini parser to do game mode lookup (e.g. game mode mix register).
static constexpr const char *kGameModeIniNames[eGameMode::GM_Count] =
    { // DAT_00f7a060
        "BOOTMENU",    "FREERIDE",     "MAP",
        "HOME",        "SHOP",         "MISSION",
        "EDITOR",      "CARSHOWCASE",  "INSTANTCHALLENGE",
        "TESTCAR",     "GARAGE",       "LIVING",
        "SANDBOX",     "GOODIES",      "AVATARSHOWCASE",
        "DRIVEIN",     "DRESSING",     "AFTMARKT",
        "VIDEOBUMPER", "AITRAINER",    "CINVIEWER",
        "ESTATES",     "CLUB",         "LOBBY",
        "LOGIN",       "ONLINEREPLAY", "INTRO",
        "OUTRO_DEMO",  "BOAT_TOUR",    "JAIL",
        "INTRO_DEMO" };

class GameMode {
public:
    inline eGameMode getCurrentGameMode() const { return currentGameMode; }
    inline bool isMessageBoxVisible() const { return bMessageBoxVisible; }
    inline void setfield7_0x1c( const bool param_1 ) { field7_0x1c = param_1; }
    inline void setsMessageBoxVisible( const bool param_1 ) {
        bMessageBoxVisible = param_1;
    }
    inline uint32_t getTransitionFlags() const { return transitionFlags; }
    inline float getTransitionTime() const { return transitionTime; }
    inline void setTransitionTime( const float time ) { transitionTime = time; }
    inline bool hasRequestedExit() const { return bExitRequested; }
    inline bool isDrawEnabled() const { return bDraw; }
    inline void setDrawEnabled( const bool bEnabled ) { bDraw = bEnabled; }

public:
    GameMode();
    virtual ~GameMode();

    virtual void initialize() {}
    virtual void reset() {}
    virtual void tick( float deltaTime, float totalTime ) {}
    virtual void draw( float deltaTime, float totalTime ) {}
    virtual void pause() {}
    virtual void destroy() {}
    virtual bool onMessage( FlashMessage *, FlashPlayer * ) { return false; }

    bool initializeAsync();
    void mainLoop( TestDriveGameInstance *param_1 );
    void stepLogic( float param_1, float deltaTime, float totalTime );
    void submitDrawCommands( float deltaTime, float totalTime );

    void setTransitionFlags( const uint32_t flags );
    void tickManagers( float param_2,
                       float param_3,
                       uint32_t param_4,
                       bool param_5 );
    void requestExit();

#ifdef OTDU_USE_IMGUI
    virtual void drawDebug( float deltaTime ) {}
#endif

protected:
    uint32_t transitionFlags;
    float transitionTime;
    uint32_t numTicksPerTransition;
    eGameMode currentGameMode;
    DrawList *pTransitionDrawList;

    std::vector<Manager *> registeredManagers;

    uint8_t bExitRequested : 1;
    uint8_t bMessageBoxVisible : 1;
    uint8_t bAsync : 1;
    uint8_t bLoadedAsync : 1;
    uint8_t bDraw : 1;
    uint8_t bSaveMessageDisplayed : 1;
    uint8_t field7_0x1c : 1;

protected:
    void registerManager( Manager *pManager );
    void registerManagerFirst( Manager *pManager );
    void drawLoadingScreen();
    bool FUN_0097ed60();
};

extern GameMode *gpActiveGameMode;

// Main-thread per-frame phase timings (Switch diagnostics, shown in the debug
// overlay; no logging involved).
struct GameFramePhaseTimes {
    float TickMs = 0.0f;
    float ServicesMs = 0.0f;
    float GameModeMs = 0.0f;
    float ManagersMs = 0.0f;
    float WorldCenterMs = 0.0f;
    float WorldSpotMs = 0.0f;
    float WorldSectorsMs = 0.0f;
    float WorldMapsMs = 0.0f;
    float WorldSeamsMs = 0.0f;
    float WorldGatherMs = 0.0f;
    float WorldSectorTickMs = 0.0f;
    float WorldSectorHeightmapMs = 0.0f;
    float WorldSectorImpostorMs = 0.0f;
    float WorldSectorRebaseMs = 0.0f;
    float PollEventsMs = 0.0f;
    float DeviceUpdateMs = 0.0f;
    float DeviceDevTickMs = 0.0f;
    float DeviceActionsMs = 0.0f;
    float DeviceFfbMs = 0.0f;
    float DrawMs = 0.0f;
    float FlushMs = 0.0f;
    float FlushBeginMs = 0.0f;
    float FlushRecordMs = 0.0f;
    float FlushEndMs = 0.0f;
    float FlushPresentMs = 0.0f;
    float FlushPrepareMs = 0.0f;
    float RecordFillMs = 0.0f;
    float RecordExecMs = 0.0f;
    float RecordMipMs = 0.0f;
    float RecordPostFxMs = 0.0f;
    float InstMs = 0.0f;
    float WindowFps = 0.0f;
    float DrawCalls = 0.0f;
    float MaterialBinds = 0.0f;
    float ExecMatBindMs = 0.0f;
    float ExecSetupBindMs = 0.0f;
    float ExecInstBindMs = 0.0f;
    float ExecDrawCmdMs = 0.0f;
    float ExecInstancedDraws = 0.0f;
    float ExecMatrixDraws = 0.0f;
    float ExecMatSceneMs = 0.0f;
    float ExecInstUvaMs = 0.0f;
    float ExecInstConstMs = 0.0f;
    float ExecInstLightMs = 0.0f;
    float ExecPrepareMs = 0.0f;
    float ExecHeightmapMs = 0.0f;
    float ExecRecordMs = 0.0f;
    float PrepCpuMs = 0.0f;
    float PrepPipeMs = 0.0f;
    float PrepVbMs = 0.0f;
    float PrepDescMs = 0.0f;
    float PrepPushMs = 0.0f;
    float PrepPipeBinds = 0.0f;
    float PrepVbBinds = 0.0f;
    float PrepDescBinds = 0.0f;
    float PrepPushBinds = 0.0f;
    // Top per-service tick times (ms/frame)
    static constexpr int32_t kNumTopServices = 4;
    char TopServiceName[kNumTopServices][32] = {};
    float TopServiceMs[kNumTopServices] = {};
    // Top per-scene execute times (ms/frame)
    static constexpr int32_t kNumTopScenes = 5;
    char TopSceneName[kNumTopScenes][32] = {};
    float TopSceneMs[kNumTopScenes] = {};
    // Top per-manager tick times (ms/frame)
    static constexpr int32_t kNumTopManagers = 4;
    char TopManagerName[kNumTopManagers][32] = {};
    float TopManagerMs[kNumTopManagers] = {};
};
extern GameFramePhaseTimes gGameFramePhaseTimes;

// Per-scene render execute accumulator (filled by FrameGraph on Switch,
// drained by gm_base.cpp at the end of each measurement window).
struct GameSceneTimeEntry {
    const void *pScene = nullptr;
    const char *pName = nullptr;
    uint64_t ExecUs = 0;
    uint64_t FillUs = 0;
};
static constexpr int32_t kMaxGameSceneTimes = 96;
extern GameSceneTimeEntry gGameSceneTimes[kMaxGameSceneTimes];
extern int32_t gNumGameSceneTimes;

// Per-manager tick accumulator (filled by GameMode::tickManagers on Switch,
// drained by gm_base.cpp at the end of each measurement window).
struct GameManagerTimeEntry {
    const void *pManager = nullptr;
    const char *pName = nullptr;
    uint64_t Us = 0;
};

// Per-service tick timing accumulator (filled by
// TestDriveGameInstance::tickServices on Switch, drained by gm_base.cpp at the
// end of each measurement window).
struct GameServiceTimeEntry {
    const void *pService = nullptr;
    const char *pName = nullptr;
    uint64_t Us = 0;
};
static constexpr int32_t kMaxGameServiceTimes = 128;
extern GameServiceTimeEntry gGameServiceTimes[kMaxGameServiceTimes];
extern int32_t gNumGameServiceTimes;
extern GameManagerTimeEntry gGameManagerTimes[kMaxGameServiceTimes];
extern int32_t gNumGameManagerTimes;

// Accumulators for the tick sub-phases (filled by TestDriveGameInstance on
// Switch, drained by gm_base.cpp at the end of each measurement window).
struct GameTickPhaseAccum {
    uint64_t ServicesUs = 0;
    uint64_t GameModeUs = 0;
    uint64_t ManagersUs = 0;
    // Service:World (StreamingManager::tick) sub-steps
    uint64_t WorldCenterUs = 0;
    uint64_t WorldSpotUs = 0;
    uint64_t WorldSectorsUs = 0;
    uint64_t WorldMapsUs = 0;
    uint64_t WorldSeamsUs = 0;
    uint64_t WorldGatherUs = 0;
    uint64_t WorldSectorTickUs = 0;
    uint64_t WorldSectorHeightmapUs = 0;
    uint64_t WorldSectorImpostorUs = 0;
    uint64_t WorldSectorRebaseUs = 0;
    // Input (GSSystem pollEvents + GSDevice tick) sub-steps
    uint64_t PollEventsUs = 0;
    uint64_t DeviceUpdateUs = 0;
    uint64_t DeviceDevTickUs = 0;
    uint64_t DeviceActionsUs = 0;
    uint64_t DeviceFfbUs = 0;
};
extern GameTickPhaseAccum gGameTickPhaseAccum;

// Accumulators for the flush sub-phases (filled by edRender::flushDrawCommands
// on Switch, drained by gm_base.cpp at the end of each measurement window).
struct GameFlushPhaseAccum {
    uint64_t BeginUs = 0;
    uint64_t RecordUs = 0;
    uint64_t EndUs = 0;
    uint64_t PresentUs = 0;
    uint64_t PrepareUs = 0;
    // Record breakdown (FrameGraph::submitDrawCommands)
    uint64_t SceneFillUs = 0;
    uint64_t SceneExecUs = 0;
    uint64_t SceneMipUs = 0;
    uint64_t PostFxUs = 0;
    uint64_t RecordMiscUs = 0;
    // Per-frame counters
    uint32_t DrawCalls = 0;
    uint32_t MaterialBinds = 0;
    // Exec breakdown (DrawCommandMaterial / DrawCommand / TransformMatrixCommand)
    uint64_t ExecMatBindUs = 0;
    uint64_t ExecDrawUs = 0;
    uint64_t ExecSetupBindUs = 0;
    uint64_t ExecInstBindUs = 0;
    uint64_t ExecDrawCmdUs = 0;
    uint32_t ExecInstancedDraws = 0;
    uint32_t ExecMatrixDraws = 0;
    // mat/instbind breakdown
    uint64_t ExecMatSceneUs = 0;
    uint64_t ExecInstUvaUs = 0;
    uint64_t ExecInstConstUs = 0;
    uint64_t ExecInstLightUs = 0;
    // drawcmd breakdown
    uint64_t ExecPrepareUs = 0;
    uint64_t ExecHeightmapUs = 0;
    uint64_t ExecRecordUs = 0;
    // prepareDrawCall breakdown
    uint64_t PrepCpuUs = 0;
    uint64_t PrepPipeUs = 0;
    uint64_t PrepVbUs = 0;
    uint64_t PrepDescUs = 0;
    uint64_t PrepPushUs = 0;
    uint32_t PrepPipeBinds = 0;
    uint32_t PrepVbBinds = 0;
    uint32_t PrepDescBinds = 0;
    uint32_t PrepPushBinds = 0;
};
extern GameFlushPhaseAccum gGameFlushPhaseAccum;

namespace TestDrive {
    void RequestGameExit();
} // namespace TestDrive
