#pragma once

#include <atomic>

#include "core/event.h"
#include "core/mutex.h"
#include "core/thread.h"

#include "game/gm_base.h"

class GameSystem;
class TestDriveThread;
class TestDriveEvent;
class TestDriveMutex;
class StreamedResource;

namespace TestDrive {
    int32_t InitAndRun( const char **pCmdLineArgs, const int32_t argCount );
    const char *GetVersion();
    const char *GetVersionID();
    // Short form shown in the Flash main menu version line.
    const char *GetMenuVersion();
    // Parts of GetMenuVersion() for the Flash login screen fields.
    const char *GetTduNxVersionLabel();   // "TDU-nx v0.2.1"
    const char *GetOpenTduVersionLabel(); // "OpenTDU v0.2"
    bool IsBetaVersion();
    // OTDU_ADDITION: quits, then relaunches with the same command line
    void RequestRestart();
} // namespace TestDrive

class TestDriveGameInstance {
public:
    struct MainLoopInfos {
        TestDriveEvent Event;
        int32_t CoreIndex;
        float DeltaTime;
        float Time;
        uint8_t bDone : 1;
        uint8_t bDirtyServices : 1;
        uint8_t bDirtyManagers : 1;

        MainLoopInfos()
            : Event(),
              CoreIndex( 0 ),
              DeltaTime( 0.0f ),
              Time( 0.0f ),
              bDone( false ),
              bDirtyServices( false ),
              bDirtyManagers( false ) {}

        ~MainLoopInfos() { Event.destroy(); }
    };

    struct FileInstanciationWorkerInfos {
        TestDriveEvent Event;
        TestDriveThread *pThread;

        StreamedResource *pCurrentFile;
        StreamedResource *pNextFile;

        std::atomic<bool> bDone;

        FileInstanciationWorkerInfos()
            : Event(),
              pThread( nullptr ),
              pCurrentFile( nullptr ),
              pNextFile( nullptr ),
              bDone( true ) {}

        ~FileInstanciationWorkerInfos() { Event.destroy(); }
    };

public:
    inline eGameMode getWishedGameMode() const { return wishedGameMode; }
    inline eGameMode getActiveGameMode() const { return activeGameMode; }
    inline eGameMode getPreviousGameMode() const { return previousGameMode; }
    inline void requestExit() { bRequestedExit = true; }
    inline bool hasRequestedExit() const { return bRequestedExit; }
    inline void clearGMChangeInProgressFlag() {
        bPendingGameModeChange = false;
    }
    inline void setGMChangeInProgressFlag() { bPendingGameModeChange = true; }
    inline bool isUsingDVDVFS() { return bUseDVDVFS; }
    inline bool hasPendingInstanciation() const {
        return !pendingStreamedResources.empty() || !fileInstanciation.bDone;
    }
    inline bool
    isInstanciatingResource( const StreamedResource *param_1 ) const {
        return !fileInstanciation.bDone &&
               fileInstanciation.pCurrentFile == param_1;
    }

public:
    TestDriveGameInstance( const char **argv, const int32_t argc );
    ~TestDriveGameInstance();

    void terminate();
    void mainLoop();
    void setGameMode( eGameMode newGameMode );
    void setNextGameMode( eGameMode nextGameMode );
    void switchToWishedGameMode();

    void flushPendingFileInstanciation( bool param_2 );

    void tickServices( float param_2,
                       float param_3,
                       uint32_t param_4,
                       bool param_5 );
    void drawServices( float deltaTime );

    void tickGameMode( float param_1,
                       float param_2,
                       float deltaTime,
                       float totalTime );

    void FUN_0097c8b0();
    void FUN_009b4650();

    void updateFileInstanciation();
    bool pushResourceToStream( StreamedResource *param_2 );
    bool popResourceFromStream( StreamedResource *param_2 );

#ifdef OTDU_USE_IMGUI
    void drawDebugMenu( float deltaTime );
    // OTDU_ADDITION: body of the legacy debug menu (drawn inside the overlay
    // tab).
    void drawDebugMenuContents( float deltaTime );
    const std::vector<GameSystem *> &getServices() const {
        return registeredServices;
    }
#endif

private:
    std::vector<GameSystem *> registeredServices;
    std::vector<GameSystem *> servicesInitOrder;

    uint32_t argc;
    const char **argv;

    uint8_t bUseDVDVFS : 1;
    uint8_t bNoAudio : 1;
    uint8_t bNoSfx : 1;
    uint8_t bProfile : 1;
    uint8_t bMemCheck : 1;
    uint8_t bFileTOC : 1;
    uint8_t bSkip : 1;
    uint8_t bPendingGameModeChange : 1;
    uint8_t bRequestedExit : 1;
    uint8_t bPendingInstantiation : 1;

    eGameMode wishedGameMode;
    uint32_t memCheckSize;
    eGameMode activeGameMode;
    eGameMode previousGameMode;

    TestDriveThread mainLoopThread;
    MainLoopInfos mainLoopInfos;

    TestDriveThread instanciationThread;
    FileInstanciationWorkerInfos fileInstanciation;
    TestDriveMutex stackFileMutex;
    std::list<StreamedResource *> pendingStreamedResources;
    StreamedResource
        *pUnkownResource; // TODO: Why do they keep this pointer aside?

    uint32_t gameInitStep;

#ifdef OTDU_USE_IMGUI
    char pServiceLookTextBuffer[256];
#endif

private:
    bool initialize();
    bool initializeBaseServices();
    bool initializeGameServices();
    void resetServices();
    void pauseAndResetServices();

    template <typename TGS> bool registerService( TGS *pSystem = nullptr );
    void reorderService( GameSystem *pService, GameSystem *pTickBefore );
    void moveServiceToTickBack( GameSystem *pService );
};

extern TestDriveGameInstance *gpTestDriveInstance;

extern bool gbLoadingInProgress; // DAT_010e72ec
extern bool gbRequestedExit;     // DAT_010e72f7
extern uint64_t gAvailableMemory;
extern eGameMode gGameModeOverride;