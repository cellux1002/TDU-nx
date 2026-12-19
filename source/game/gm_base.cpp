#include "shared.h"
#include "gm_base.h"
#include "switch_dbg.h"
#include "core/time.h"
#include "core/frame_hitch_tracker.h"

#include "gs_timer.h"
#include "render/draw_list.h"
#include "render/ed_render.h"
#include "render/gs_render.h"
#include "system/ed_sys.h"
#include "tdu_instance.h"

#include "audio/implementation/ed_audio.h"
#include "flash/gs_flash.h"
#include "flash/implementation/ed_flash.h"
#include "flash/implementation/flash_action.h"
#include "flash/implementation/flash_resource.h"
#include "game/mng_base.h"

#include "core/locale.h"
#include "database/gs_database.h"
#include "filesystem/gs_file.h"
#include "flash/mng_flash_localize.h"
#include "flash/modal_message_box.h"
#include "player_data/gs_playerdata.h"
#include "player_data/save_game_manager.h"
#include "render/particles/gs_particles.h"
#include "online/mng_chat.h"
#include "ai/gs_ai.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/vehicle/car_state.h"
#include "input/ed_dev.h"
#include "input/gs_device.h"
#include "physics/vehicle/physics_vehicle.h"
#include "render/render_device.h"

GameFramePhaseTimes gGameFramePhaseTimes;
GameTickPhaseAccum gGameTickPhaseAccum;
GameFlushPhaseAccum gGameFlushPhaseAccum;
GameServiceTimeEntry gGameServiceTimes[kMaxGameServiceTimes];
int32_t gNumGameServiceTimes = 0;
GameSceneTimeEntry gGameSceneTimes[kMaxGameSceneTimes];
int32_t gNumGameSceneTimes = 0;
GameManagerTimeEntry gGameManagerTimes[kMaxGameServiceTimes];
int32_t gNumGameManagerTimes = 0;

#if defined( OTDU_SWITCH )
#include <chrono>
namespace {
    // OTDU_ADDITION: per-frame phase timings (Switch diagnostics). Shows where
    // the single main thread spends its time (game tick vs. draw vs. flush).
    struct FramePhaseTimes {
        uint64_t tickUs = 0;
        uint64_t drawUs = 0;
        uint64_t flushUs = 0;
        uint64_t instUs = 0;
        uint32_t frames = 0;
        uint64_t windowStartUs = 0;
    };
    FramePhaseTimes gFramePhaseTimes;
    bool gbGameFramePhaseTimesReset = false;

    inline uint64_t NowSteadyUs() {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch() )
                .count() );
    }

    void LogFramePhaseTimes() {
        const uint64_t now = NowSteadyUs();
        FramePhaseTimes &t = gFramePhaseTimes;
        if ( !gbGameFramePhaseTimesReset ) {
            gbGameFramePhaseTimesReset = true;
            gGameFramePhaseTimes = GameFramePhaseTimes();
        }
        if ( t.windowStartUs == 0 ) {
            t.windowStartUs = now;
            return;
        }
        if ( now - t.windowStartUs < 500000ull ) {
            return;
        }
        const double numFrames =
            t.frames != 0 ? static_cast<double>( t.frames ) : 1.0;
        const double windowS =
            static_cast<double>( now - t.windowStartUs ) / 1e6;
        // Publish the averaged main-thread phase split (debug overlay).
        gGameFramePhaseTimes.TickMs =
            static_cast<float>( double( t.tickUs ) / numFrames / 1000.0 );
        gGameFramePhaseTimes.DrawMs =
            static_cast<float>( double( t.drawUs ) / numFrames / 1000.0 );
        gGameFramePhaseTimes.FlushMs =
            static_cast<float>( double( t.flushUs ) / numFrames / 1000.0 );
        auto avgMs = [numFrames]( const uint64_t us ) {
            return static_cast<float>( double( us ) / numFrames / 1000.0 );
        };
        gGameFramePhaseTimes.ServicesMs = avgMs( gGameTickPhaseAccum.ServicesUs );
        gGameFramePhaseTimes.GameModeMs = avgMs( gGameTickPhaseAccum.GameModeUs );
        gGameFramePhaseTimes.ManagersMs = avgMs( gGameTickPhaseAccum.ManagersUs );
        gGameFramePhaseTimes.WorldCenterMs = avgMs( gGameTickPhaseAccum.WorldCenterUs );
        gGameFramePhaseTimes.WorldSpotMs = avgMs( gGameTickPhaseAccum.WorldSpotUs );
        gGameFramePhaseTimes.WorldSectorsMs = avgMs( gGameTickPhaseAccum.WorldSectorsUs );
        gGameFramePhaseTimes.WorldMapsMs = avgMs( gGameTickPhaseAccum.WorldMapsUs );
        gGameFramePhaseTimes.WorldSeamsMs = avgMs( gGameTickPhaseAccum.WorldSeamsUs );
        gGameFramePhaseTimes.WorldGatherMs = avgMs( gGameTickPhaseAccum.WorldGatherUs );
        gGameFramePhaseTimes.WorldSectorTickMs = avgMs( gGameTickPhaseAccum.WorldSectorTickUs );
        gGameFramePhaseTimes.WorldSectorHeightmapMs = avgMs( gGameTickPhaseAccum.WorldSectorHeightmapUs );
        gGameFramePhaseTimes.WorldSectorImpostorMs = avgMs( gGameTickPhaseAccum.WorldSectorImpostorUs );
        gGameFramePhaseTimes.WorldSectorRebaseMs = avgMs( gGameTickPhaseAccum.WorldSectorRebaseUs );
        gGameFramePhaseTimes.PollEventsMs = avgMs( gGameTickPhaseAccum.PollEventsUs );
        gGameFramePhaseTimes.DeviceUpdateMs = avgMs( gGameTickPhaseAccum.DeviceUpdateUs );
        gGameFramePhaseTimes.DeviceDevTickMs = avgMs( gGameTickPhaseAccum.DeviceDevTickUs );
        gGameFramePhaseTimes.DeviceActionsMs = avgMs( gGameTickPhaseAccum.DeviceActionsUs );
        gGameFramePhaseTimes.DeviceFfbMs = avgMs( gGameTickPhaseAccum.DeviceFfbUs );
        gGameFramePhaseTimes.FlushBeginMs = avgMs( gGameFlushPhaseAccum.BeginUs );
        gGameFramePhaseTimes.FlushRecordMs = avgMs( gGameFlushPhaseAccum.RecordUs );
        gGameFramePhaseTimes.FlushEndMs = avgMs( gGameFlushPhaseAccum.EndUs );
        gGameFramePhaseTimes.FlushPresentMs = avgMs( gGameFlushPhaseAccum.PresentUs );
        gGameFramePhaseTimes.FlushPrepareMs = avgMs( gGameFlushPhaseAccum.PrepareUs );
        gGameFramePhaseTimes.RecordFillMs = avgMs( gGameFlushPhaseAccum.SceneFillUs );
        gGameFramePhaseTimes.RecordExecMs = avgMs( gGameFlushPhaseAccum.SceneExecUs );
        gGameFramePhaseTimes.RecordMipMs = avgMs( gGameFlushPhaseAccum.SceneMipUs );
        gGameFramePhaseTimes.RecordPostFxMs = avgMs( gGameFlushPhaseAccum.PostFxUs );
        gGameFramePhaseTimes.DrawCalls =
            static_cast<float>( double( gGameFlushPhaseAccum.DrawCalls ) /
                                numFrames );
        gGameFramePhaseTimes.MaterialBinds =
            static_cast<float>( double( gGameFlushPhaseAccum.MaterialBinds ) /
                                numFrames );
        gGameFramePhaseTimes.ExecMatBindMs =
            avgMs( gGameFlushPhaseAccum.ExecMatBindUs );
        gGameFramePhaseTimes.ExecSetupBindMs =
            avgMs( gGameFlushPhaseAccum.ExecSetupBindUs );
        gGameFramePhaseTimes.ExecInstBindMs =
            avgMs( gGameFlushPhaseAccum.ExecInstBindUs );
        gGameFramePhaseTimes.ExecDrawCmdMs =
            avgMs( gGameFlushPhaseAccum.ExecDrawCmdUs );
        gGameFramePhaseTimes.ExecInstancedDraws =
            static_cast<float>( double( gGameFlushPhaseAccum.ExecInstancedDraws ) /
                                numFrames );
        gGameFramePhaseTimes.ExecMatrixDraws =
            static_cast<float>( double( gGameFlushPhaseAccum.ExecMatrixDraws ) /
                                numFrames );
        gGameFramePhaseTimes.ExecMatSceneMs =
            avgMs( gGameFlushPhaseAccum.ExecMatSceneUs );
        gGameFramePhaseTimes.ExecInstUvaMs =
            avgMs( gGameFlushPhaseAccum.ExecInstUvaUs );
        gGameFramePhaseTimes.ExecInstConstMs =
            avgMs( gGameFlushPhaseAccum.ExecInstConstUs );
        gGameFramePhaseTimes.ExecInstLightMs =
            avgMs( gGameFlushPhaseAccum.ExecInstLightUs );
        gGameFramePhaseTimes.ExecPrepareMs =
            avgMs( gGameFlushPhaseAccum.ExecPrepareUs );
        gGameFramePhaseTimes.ExecHeightmapMs =
            avgMs( gGameFlushPhaseAccum.ExecHeightmapUs );
        gGameFramePhaseTimes.ExecRecordMs =
            avgMs( gGameFlushPhaseAccum.ExecRecordUs );
        gGameFramePhaseTimes.PrepCpuMs = avgMs( gGameFlushPhaseAccum.PrepCpuUs );
        gGameFramePhaseTimes.PrepPipeMs = avgMs( gGameFlushPhaseAccum.PrepPipeUs );
        gGameFramePhaseTimes.PrepVbMs = avgMs( gGameFlushPhaseAccum.PrepVbUs );
        gGameFramePhaseTimes.PrepDescMs = avgMs( gGameFlushPhaseAccum.PrepDescUs );
        gGameFramePhaseTimes.PrepPushMs = avgMs( gGameFlushPhaseAccum.PrepPushUs );
        auto avgCount = [numFrames]( const uint32_t count ) {
            return static_cast<float>( double( count ) / numFrames );
        };
        gGameFramePhaseTimes.PrepPipeBinds = avgCount( gGameFlushPhaseAccum.PrepPipeBinds );
        gGameFramePhaseTimes.PrepVbBinds = avgCount( gGameFlushPhaseAccum.PrepVbBinds );
        gGameFramePhaseTimes.PrepDescBinds = avgCount( gGameFlushPhaseAccum.PrepDescBinds );
        gGameFramePhaseTimes.PrepPushBinds = avgCount( gGameFlushPhaseAccum.PrepPushBinds );
        gGameTickPhaseAccum = GameTickPhaseAccum();
        gGameFlushPhaseAccum = GameFlushPhaseAccum();
        {
            // Top per-service tick times for this window
            int32_t topIdx[GameFramePhaseTimes::kNumTopServices];
            for ( int32_t k = 0; k < GameFramePhaseTimes::kNumTopServices;
                  k++ ) {
                topIdx[k] = -1;
            }
            for ( int32_t i = 0; i < gNumGameServiceTimes; i++ ) {
                for ( int32_t k = 0; k < GameFramePhaseTimes::kNumTopServices;
                      k++ ) {
                    if ( topIdx[k] < 0 ||
                         gGameServiceTimes[i].Us >
                             gGameServiceTimes[topIdx[k]].Us ) {
                        for ( int32_t j =
                                  GameFramePhaseTimes::kNumTopServices - 1;
                              j > k; j-- ) {
                            topIdx[j] = topIdx[j - 1];
                        }
                        topIdx[k] = i;
                        break;
                    }
                }
            }
            for ( int32_t k = 0; k < GameFramePhaseTimes::kNumTopServices;
                  k++ ) {
                if ( topIdx[k] < 0 || gGameServiceTimes[topIdx[k]].Us == 0 ) {
                    gGameFramePhaseTimes.TopServiceName[k][0] = '\0';
                    gGameFramePhaseTimes.TopServiceMs[k] = 0.0f;
                    continue;
                }
                const GameServiceTimeEntry &e = gGameServiceTimes[topIdx[k]];
                snprintf( gGameFramePhaseTimes.TopServiceName[k],
                          sizeof( gGameFramePhaseTimes.TopServiceName[k] ),
                          "%s", e.pName ? e.pName : "?" );
                gGameFramePhaseTimes.TopServiceMs[k] = avgMs( e.Us );
            }
            gNumGameServiceTimes = 0;
        }
        {
            // Top per-scene execute times for this window
            int32_t topIdx[GameFramePhaseTimes::kNumTopScenes];
            for ( int32_t k = 0; k < GameFramePhaseTimes::kNumTopScenes;
                  k++ ) {
                topIdx[k] = -1;
            }
            for ( int32_t i = 0; i < gNumGameSceneTimes; i++ ) {
                for ( int32_t k = 0; k < GameFramePhaseTimes::kNumTopScenes;
                      k++ ) {
                    if ( topIdx[k] < 0 ||
                         gGameSceneTimes[i].ExecUs >
                             gGameSceneTimes[topIdx[k]].ExecUs ) {
                        for ( int32_t j =
                                  GameFramePhaseTimes::kNumTopScenes - 1;
                              j > k; j-- ) {
                            topIdx[j] = topIdx[j - 1];
                        }
                        topIdx[k] = i;
                        break;
                    }
                }
            }
            for ( int32_t k = 0; k < GameFramePhaseTimes::kNumTopScenes;
                  k++ ) {
                if ( topIdx[k] < 0 || gGameSceneTimes[topIdx[k]].ExecUs == 0 ) {
                    gGameFramePhaseTimes.TopSceneName[k][0] = '\0';
                    gGameFramePhaseTimes.TopSceneMs[k] = 0.0f;
                    continue;
                }
                const GameSceneTimeEntry &e = gGameSceneTimes[topIdx[k]];
                snprintf( gGameFramePhaseTimes.TopSceneName[k],
                          sizeof( gGameFramePhaseTimes.TopSceneName[k] ),
                          "%s", e.pName ? e.pName : "?" );
                gGameFramePhaseTimes.TopSceneMs[k] = avgMs( e.ExecUs );
            }
            gNumGameSceneTimes = 0;
        }
        {
            // Top per-manager tick times for this window
            int32_t topIdx[GameFramePhaseTimes::kNumTopManagers];
            for ( int32_t k = 0; k < GameFramePhaseTimes::kNumTopManagers;
                  k++ ) {
                topIdx[k] = -1;
            }
            for ( int32_t i = 0; i < gNumGameManagerTimes; i++ ) {
                for ( int32_t k = 0; k < GameFramePhaseTimes::kNumTopManagers;
                      k++ ) {
                    if ( topIdx[k] < 0 ||
                         gGameManagerTimes[i].Us >
                             gGameManagerTimes[topIdx[k]].Us ) {
                        for ( int32_t j =
                                  GameFramePhaseTimes::kNumTopManagers - 1;
                              j > k; j-- ) {
                            topIdx[j] = topIdx[j - 1];
                        }
                        topIdx[k] = i;
                        break;
                    }
                }
            }
            for ( int32_t k = 0; k < GameFramePhaseTimes::kNumTopManagers;
                  k++ ) {
                if ( topIdx[k] < 0 ||
                     gGameManagerTimes[topIdx[k]].Us == 0 ) {
                    gGameFramePhaseTimes.TopManagerName[k][0] = '\0';
                    gGameFramePhaseTimes.TopManagerMs[k] = 0.0f;
                    continue;
                }
                const GameManagerTimeEntry &e =
                    gGameManagerTimes[topIdx[k]];
                snprintf( gGameFramePhaseTimes.TopManagerName[k],
                          sizeof( gGameFramePhaseTimes.TopManagerName[k] ),
                          "%s", e.pName ? e.pName : "?" );
                gGameFramePhaseTimes.TopManagerMs[k] = avgMs( e.Us );
            }
            gNumGameManagerTimes = 0;
        }
        gGameFramePhaseTimes.InstMs =
            static_cast<float>( double( t.instUs ) / numFrames / 1000.0 );
        gGameFramePhaseTimes.WindowFps =
            static_cast<float>( windowS > 0.0
                                    ? static_cast<double>( t.frames ) / windowS
                                    : 0.0 );
        t = FramePhaseTimes();
        t.windowStartUs = now;
    }
} // namespace
#endif

GameMode *gpActiveGameMode = nullptr; // DAT_010e72f0

bool DAT_010e72fb = false;

// Loading screen fade to color
uint8_t DAT_010e72f4 = 0; // R
uint8_t DAT_010e72f5 = 0; // G
uint8_t DAT_010e72f6 = 0; // B

uint32_t DAT_01691498[2] = { 0, 0 };
uint32_t DAT_016914a0 = 0;
uint32_t DAT_016914a4 = 0;

// DAT_00f77dac
static constexpr const char *kLoadingPleaseMessages[10] = {
    "Loading... Please wait...",
    "Chargement en cours, veuillez patienter...",
    "Caricamento in corso... Attendere...",
    "Es wird geladen ... Bitte warten ...",
    "Cargando... Un momento, por favor...",
    "_no trad", // TODO:
    "_no trad", // TODO:
    "_no trad", // TODO:
    "_no trad",
    "_no trad",
};

// 'Saving... Please wait...'
static constexpr uint64_t kSavingMessageHashcode = 0x37ba8e2ull;

GameMode::GameMode()
    : transitionFlags( 0x39 ),
      transitionTime( 1000.0f ),
      numTicksPerTransition( 60 ),
      currentGameMode( GM_Invalid ),
      pTransitionDrawList( new DrawList() ),
      bExitRequested( false ),
      bMessageBoxVisible( false ),
      bAsync( false ),
      bLoadedAsync( false ),
      bDraw( true ),
      bSaveMessageDisplayed( false ),
      field7_0x1c( true ) {
    // FUN_0097e6c0
    if ( gpTestDriveInstance != nullptr ) {
        currentGameMode = gpTestDriveInstance->getActiveGameMode();
    }

    gpActiveGameMode = this;

    DrawStreams transitionStreams;
    transitionStreams.Tangent = '\0';
    transitionStreams.Binormal = '\0';
    transitionStreams.bIndex16 = '\1';
    transitionStreams.Custom = '\0';
    transitionStreams.Normals = '\0';
    transitionStreams.Diffuse = '\1';
    transitionStreams.Specular = '\0';
    transitionStreams.UVMap = '\0';

    pTransitionDrawList->initialize( 10, 100, 0, true, &transitionStreams,
                                     "Trans_rlist2d", false );
}

GameMode::~GameMode() {
    // FUN_0097e5e0
    pTransitionDrawList->destroy();
    delete pTransitionDrawList;

    gpActiveGameMode = nullptr;
}

bool GameMode::initializeAsync() {
    // FUN_0097e390
    this->initialize();
    return false;
}

void GameMode::mainLoop( TestDriveGameInstance *param_1 ) {
    // FUN_0097f260
    gpTimer->PreviousGameSpeed = 1.0;
    gpTimer->GameSpeed = 1.0;
    gpTimer->GameDeltaTime = 0.0;
    gpTimer->GameTotalTime = 0.0;
    gpTimer->PrevGameTime = 0.0;

    bExitRequested = false;
    bMessageBoxVisible = false;

    do {
        gEdSys.pollEvents();
        gEdRender.flushDrawCommands( false );
    } while ( !gEdSys.isWindowActivated() );
    gEdRender.flushDrawCommands( false );

    if ( !bLoadedAsync ) {
#if defined( OTDU_SWITCH )
        const uint64_t initStartNs = GetTimeMonotonic();
        SwDbg( "GMMainLoop: init begin mode=%s managers=%zu\n",
               kGameModeNames[currentGameMode], registeredManagers.size() );
#endif
        // TODO: Not sure what's the point
        // (I suspect it's either platform specific or scrapped late)
        bool bVar1 = initializeAsync();
        while ( bVar1 ) {
            bVar1 = initializeAsync();
        }
#if defined( OTDU_SWITCH )
        SwDbg( "GMMainLoop: initializeAsync %llu ms\n",
               (unsigned long long)( ( GetTimeMonotonic() - initStartNs ) /
                                     1000000 ) );
#endif

        for ( Manager *pManager : registeredManagers ) {
#if defined( OTDU_SWITCH )
            const uint64_t mgrStartNs = GetTimeMonotonic();
#endif
            bool bVar2 = pManager->initializeAsync( param_1 );
            while ( bVar2 ) {
                bVar2 = pManager->initializeAsync( param_1 );
            }
#if defined( OTDU_SWITCH )
            {
                const uint64_t mgrNs = GetTimeMonotonic() - mgrStartNs;
                if ( mgrNs >= 200000000ull ) {
                    SwDbg( "GMMainLoop: manager init '%s' %llu ms\n",
                           pManager->getName(),
                           (unsigned long long)( mgrNs / 1000000 ) );
                }
            }
#endif
        }

#if defined( OTDU_SWITCH )
        {
            const uint64_t t = GetTimeMonotonic();
            this->reset();
            SwDbg( "GMMainLoop: reset %llu ms\n",
                   (unsigned long long)( ( GetTimeMonotonic() - t ) / 1000000 ) );
        }
#else
        this->reset();
#endif

        for ( Manager *pManager : registeredManagers ) {
#if defined( OTDU_SWITCH )
            const uint64_t mgrStartNs = GetTimeMonotonic();
#endif
            pManager->reset();
#if defined( OTDU_SWITCH )
            {
                const uint64_t mgrNs = GetTimeMonotonic() - mgrStartNs;
                if ( mgrNs >= 200000000ull ) {
                    SwDbg( "GMMainLoop: manager reset '%s' %llu ms\n",
                           pManager->getName(),
                           (unsigned long long)( mgrNs / 1000000 ) );
                }
            }
#endif
        }
#if defined( OTDU_SWITCH )
        SwDbg( "GMMainLoop: init done in %llu ms\n",
               (unsigned long long)( ( GetTimeMonotonic() - initStartNs ) /
                                     1000000 ) );
#endif

        gpTestDriveInstance->flushPendingFileInstanciation( false );
        if ( ( transitionFlags & 1 ) != 0 ) {
            int32_t iVar6 = numTicksPerTransition;
            while ( iVar6 != 0 ) {
                stepLogic( 0.0f, gpTimer->GameDeltaTime,
                           gpTimer->GameTotalTime );
                iVar6--;
            }

            transitionFlags &= 0xfffffffe;
        }
    }

    gbRequestedExit = false;
    int32_t iVar6 = gEdRender.flushDrawCommands( false );
    if ( iVar6 == 4 ) {
        bExitRequested = true;
        gbRequestedExit = true;
        param_1->requestExit();
    } else {
        drawLoadingScreen();
    }

    static bool sbDrawOnce = false;
    if ( gpMngChat != nullptr && !sbDrawOnce ) {
#if defined( OTDU_SWITCH )
        gpMngChat->addLine( "Work In Progress Build", TestDrive::GetVersion(),
                            0 );
        gpMngChat->addLine( "(D-Pad Up + R3) Debug Menu", "Switch shortcuts",
                            2 );
#else
        gpMngChat->addLine( "Work In Progress Build", TestDrive::GetVersion(),
                            0 );
#ifdef OTDU_DEVBUILD
        gpMngChat->addLine(
            "(F1 or L3+R3) Debug Overlay / (F2) Freeze Time / (F3) GM "
            "Debug Menu / (F11) Full Debug Menu",
            "Devbuild shortcuts", 2 );
#endif
#endif
        sbDrawOnce = true;
    }

#if defined( OTDU_SWITCH )
    HitchTraceBeginFrame();
#endif
    while ( ( bExitRequested != true || ( bMessageBoxVisible != false ) ) ) {
#if defined( OTDU_SWITCH )
        HitchTrace( "begin" );
        const uint64_t phaseT0 = NowSteadyUs();
#endif
        stepLogic( 0.0f, gpTimer->GameDeltaTime, gpTimer->GameTotalTime );
#if defined( OTDU_SWITCH )
        HitchTrace( "tick.end" );
        const uint64_t phaseT1 = NowSteadyUs();
        gFramePhaseTimes.tickUs += phaseT1 - phaseT0;
        uint64_t phaseT2 = phaseT1;
#endif
        if ( !bDraw ) {
            iVar6 = gEdRender.flushDrawCommands( false );
#if defined( OTDU_SWITCH )
            HitchTrace( "flush.end" );
            phaseT2 = NowSteadyUs();
            gFramePhaseTimes.flushUs += phaseT2 - phaseT1;
#endif
            if ( iVar6 == 4 ) {
                gbRequestedExit = true;
            }
            HitchTrace( "inst.begin" );
            gpTestDriveInstance->flushPendingFileInstanciation( true );
            iVar6 = DAT_016914a4;
            DAT_016914a4 = DAT_016914a0;
        } else {
            submitDrawCommands( gpTimer->GameDeltaTime,
                                gpTimer->GameTotalTime );
#if defined( OTDU_SWITCH )
            HitchTrace( "draw.end" );
            const uint64_t phaseDrawEnd = NowSteadyUs();
            gFramePhaseTimes.drawUs += phaseDrawEnd - phaseT1;
#endif
            iVar6 = gEdRender.flushDrawCommands( true );
#if defined( OTDU_SWITCH )
            HitchTrace( "flush.end" );
            phaseT2 = NowSteadyUs();
            gFramePhaseTimes.flushUs += phaseT2 - phaseDrawEnd;
#endif
            if ( iVar6 == 4 ) {
                gbRequestedExit = true;
            }
            HitchTrace( "inst.begin" );
            gpTestDriveInstance->flushPendingFileInstanciation( true );
            iVar6 = DAT_016914a4;
            DAT_016914a4 = DAT_016914a0;
        }
#if defined( OTDU_SWITCH )
        HitchTrace( "inst.end" );
        gFramePhaseTimes.instUs += NowSteadyUs() - phaseT2;
        gFramePhaseTimes.frames++;
        LogFramePhaseTimes();
#endif

        DAT_016914a0 = iVar6;
        DAT_01691498[iVar6] = 0;
        if ( !gbUseSaveThread ) {
            gSavegameManager.doSaveBlocking();
        }
        if ( gbRequestedExit != false ) {
            gpTestDriveInstance->requestExit();
            bExitRequested = true;
        }
    }

    gpFlash->getMouse()->field12_0x30 = true;
    FUN_0097ed60();

    bool bNeedToExit = gEdRender.pRenderDevice->isDeviceLost() ||
                       gEdRender.flushDrawCommands( false ) == 4;
    if ( bNeedToExit ) {
        bExitRequested = true;
        gpTestDriveInstance->requestExit();
    }
    gbRequestedExit = true;

    do {
        gEdSys.pollEvents();
        gEdRender.flushDrawCommands( false );
    } while ( !gEdSys.isWindowActivated() );
    gEdRender.flushDrawCommands( false );

    gpFile->flushPendingAsync();
    if ( gpParticles ) {
        gpParticles->stopAllParticleSystems();
    }
    gpTestDriveInstance->flushPendingFileInstanciation( false );

    for ( Manager *pMVar4 : registeredManagers ) {
        pMVar4->pause();
    }
    this->pause();

    for ( Manager *pMVar4 : registeredManagers ) {
        pMVar4->terminate();
    }
    this->destroy();
}

void GameMode::stepLogic( float param_1, float deltaTime, float totalTime ) {
    // FUN_0097e860
    CarState *pLocalCar = ( gpScenaric != nullptr )
                              ? gpScenaric->getLocalPlayer().getCarState()
                              : nullptr;
    PhysicsVehicle *pVehicle =
        ( pLocalCar != nullptr ) ? pLocalCar->getPhysicsVehicle() : nullptr;

    if ( gDevice.isReplaySaving() ) {
        gEdDev.writeToReplayBuffer( reinterpret_cast<uint8_t *>( &deltaTime ),
                                    sizeof( float ) );
        Matrix4x4f_t frame = ( pVehicle != nullptr )
                                 ? pVehicle->getChassisWorldMatrix()
                                 : Matrix4x4f_t::Identity();
        gEdDev.writeToReplayBuffer( reinterpret_cast<uint8_t *>( frame.data() ),
                                    sizeof( Matrix4x4f_t ) );
        gGSAI.serializeForReplay();
    } else if ( gDevice.isReplayLoading() ) {
        float *pReplayDeltaTime = gDevice.getReplayGameDeltaTime();
        gEdDev.readFromReplayBuffer(
            reinterpret_cast<uint8_t *>( pReplayDeltaTime ), sizeof( float ) );
        gpTimer->GameDeltaTime = *pReplayDeltaTime;
        deltaTime = *pReplayDeltaTime;

        Matrix4x4f_t frame;
        gEdDev.readFromReplayBuffer(
            reinterpret_cast<uint8_t *>( frame.data() ),
            sizeof( Matrix4x4f_t ) );
        if ( pVehicle != nullptr ) {
            pVehicle->requestPostponedMatrix( frame, false );
        }
        gGSAI.unserializeForReplay();
    }

    gpTestDriveInstance->tickGameMode( param_1, 0.0f, deltaTime, totalTime );
}

void GameMode::submitDrawCommands( float deltaTime, float totalTime ) {
    // FUN_0097e7c0
    gpTestDriveInstance->drawServices( deltaTime );
    this->draw( deltaTime, totalTime );
    for ( Manager *pMVar1 : registeredManagers ) {
        pMVar1->draw();
    }
    gpTestDriveInstance->updateFileInstanciation();
}

void GameMode::registerManager( Manager *pManager ) {
    pManager->setIndex( 0 );
    registeredManagers.push_back( pManager );
    OTDU_LOG_DEBUG( "Registered manager '%s' (for game mode '%s')\n",
                    pManager->getName(), kGameModeNames[currentGameMode] );
}

void GameMode::registerManagerFirst( Manager *pManager ) {
    pManager->setIndex( 0 );
    registeredManagers.insert( registeredManagers.begin(), pManager );
    OTDU_LOG_DEBUG( "Registered manager '%s' first (for game mode '%s')\n",
                    pManager->getName(), kGameModeNames[currentGameMode] );
}

void GameMode::drawLoadingScreen() {
    // FUN_0097e990
    float local_20 = transitionTime;
    bool bVar9 = true;

    uint32_t local_c = 0;
    uint32_t local_10 = 0;
    uint32_t local_14 = 0;
    uint32_t local_18 = 0;
    FlashPlayer *peVar15 = nullptr;
    while ( true ) {
        bool bVar12 =
            gpFlash->getFlashMovieIndex( &local_18, &local_14, "GENERAL" );
        MoviePlayer *pMVar13 =
            bVar12 ? gpFlash->getMoviePlayer( local_18, local_14 ) : nullptr;
        if ( pMVar13 != nullptr && pMVar13->MovieBank.isLoaded() &&
             pMVar13->MovieBank.getFlashPlayer() != nullptr ) {
            bVar12 =
                gpFlash->getFlashMovieIndex( &local_10, &local_c, "GENERAL" );
            if ( bVar12 ) {
                pMVar13 = gpFlash->getMoviePlayer( local_10, local_c );
                peVar15 =
                    ( ( pMVar13 == nullptr || !pMVar13->MovieBank.isLoaded() )
                          ? nullptr
                          : pMVar13->MovieBank.getFlashPlayer() );
            } else {
                peVar15 = nullptr;
            }

            if ( peVar15 != nullptr &&
                 peVar15->getBoundFlashResource() != nullptr ) {
                ScopedMutexLock lock = gpFlash->scopedLock();

                FlashResource *pFVar10 = gpActiveFlashResource;
                gpActiveFlashResource = peVar15->getBoundFlashResource();
                FlashSprite *local_8 =
                    gpActiveFlashResource->getActiveClip().pSprite;

                FlashClip &pClip = gpActiveFlashResource->getActiveClip();

                FlashSprite *puVar2 = gpActiveFlashResource->getRoot();
                gpPreviousActiveFlashResource = gpActiveFlashResource;
                gpActiveFlashResource->getRoot()
                    ->getDisplayList()
                    ->setFlashSprite( puVar2 );
                pClip.pSprite = puVar2;

                bool bVar11 =
                    pClip.retrieveSpriteFromPath( "/", nullptr, nullptr );
                if ( bVar11 ) {
                    flash::actions::gotoAndStop( "default" );
                    flash::actions::stop();
                }
                gpActiveFlashResource->getActiveClip().pSprite = local_8;
                gpPreviousActiveFlashResource = pFVar10;
                gpActiveFlashResource = pFVar10;
            }

            gbLoadingInProgress = false;
        }

        uint32_t uVar4 = transitionFlags;
        if ( ( ( uVar4 >> 3 & 1 ) == 0 ) && ( ( uVar4 >> 1 & 1 ) == 0 ) ) {
            break;
        }

        float local_1c = -1.0f;
        float peVar7 = -1.0f;
        if ( ( ( uVar4 >> 3 & 1 ) == 0 ) &&
             ( peVar7 = local_1c, ( uVar4 >> 1 & 1 ) != 0 ) ) {
            peVar7 = 0.0f;
        }
        local_1c = peVar7;

        float fVar17 = gpTimer->GameDeltaTime;
        if ( gpTimer->GameDeltaTime == 0.0f ) {
            fVar17 = 0.033333335f;
        }
        local_20 = local_20 - fVar17 * 1000.0f;
        if ( 0.0f <= local_20 ) {
            fVar17 = 1.0f - local_20 / transitionTime;
        } else {
            local_20 = transitionTime;
            transitionFlags = uVar4 & 0xfffffff5;
            bVar9 = false;
            fVar17 = 1.0f;
        }

        gEdAudio.setVolume( fVar17 );
        float local_4 = ( local_20 / transitionTime ) * 255.0f;
        pTransitionDrawList->reset();
        pTransitionDrawList->beginPrimitive( ePrimitiveType::PT_TriangleStrip,
                                             4 );

        uint8_t iVar14 = (uint8_t)local_4;
        if ( iVar14 < 0 ) {
            iVar14 = 0;
        } else if ( 0xff < iVar14 ) {
            iVar14 = 0xff;
        }
        pTransitionDrawList->setDiffuse(
            0, ColorRGBA( DAT_010e72f4, DAT_010e72f5, DAT_010e72f6, iVar14 ) );

        const Viewport &viewport2D = gpRender->getViewport2D();
        pTransitionDrawList->pushVertex( 0.0f, 0.0f, local_1c );
        pTransitionDrawList->pushVertex( viewport2D.Width, 0.0f, local_1c );
        pTransitionDrawList->pushVertex( 0.0f, viewport2D.Height, local_1c );
        pTransitionDrawList->pushVertex( viewport2D.Width, viewport2D.Height,
                                         local_1c );
        pTransitionDrawList->commitPrimitive();

        RenderScene *peVar16 =
            gpRender->getRenderPass<eRenderPass::RP_After2D>().pScene;
        if ( ( ( transitionFlags >> 3 & 1 ) != 0 ) ||
             ( peVar16 =
                   gpRender->getRenderPass<eRenderPass::RP_Before2D>().pScene,
               ( transitionFlags >> 1 & 1 ) != 0 ) ) {
            peVar16->enqueueDynamicDrawList( pTransitionDrawList );
        }
        if ( !bVar9 ) {
            return;
        }
        stepLogic( 0.0f, gpTimer->GameDeltaTime, gpTimer->GameTotalTime );
        submitDrawCommands( gpTimer->GameDeltaTime, gpTimer->GameTotalTime );

        iVar14 = gEdRender.flushDrawCommands( true );
        if ( iVar14 == 4 ) {
            bExitRequested = true;
            gbRequestedExit = true;
            gpTestDriveInstance->requestExit();
            return;
        }
    }

    gEdAudio.setVolume( 1.0f );
}

bool GameMode::FUN_0097ed60() {
    // FUN_0097ed60
    float local_18 = transitionTime;
    bool bVar8 = true;
    bool bVar11 = false;
    while ( true ) {
        if ( !bSaveMessageDisplayed && gpPlayerData->FUN_00897990() &&
             gbSaveAllowed ) {
            bSaveMessageDisplayed = gpFlashMessageBox->display(
                kSavingMessageHashcode, 3.0f, 0, nullptr, nullptr, false );
        }

        uint32_t uVar3 = transitionFlags;
        if ( ( ( uVar3 >> 4 & 1 ) == 0 ) && ( ( uVar3 >> 2 & 1 ) == 0 ) ) {
            gEdAudio.setVolume( 0.0f );
            return bVar11;
        }

        float local_c = -1.0f;
        float peVar6 = -1.0f;
        if ( ( ( uVar3 >> 4 & 1 ) == 0 ) &&
             ( peVar6 = local_c, ( uVar3 >> 2 & 1 ) != 0 ) ) {
            peVar6 = 0.0f;
        }
        local_c = peVar6;
        float fVar17 = 1.0f / transitionTime;
        int32_t local_14 = (int32_t)( 255.0 - fVar17 * local_18 * 255.0 );
        if ( local_14 < 0x100 ) {
            if ( local_14 < 0 ) {
                local_14 = 0;
            }
        } else {
            local_14 = 0xff;
        }

        float fVar18 = gpTimer->GameDeltaTime;
        if ( gpTimer->GameDeltaTime == 0.0f ) {
            fVar18 = 0.033333335f;
        }

        if ( !field7_0x1c ) {
            local_14 = 0;
        } else {
            local_18 = local_18 - fVar18 * 1000.0f;
        }

        if ( ( 0.0f <= local_18 ) || ( local_14 != 0xff ) ) {
            fVar17 = fVar17 * local_18;
        } else {
            local_18 = transitionTime;
            transitionFlags = uVar3 & 0xffffffeb;
            bVar8 = false;
            fVar17 = 0.0;
        }

        gEdAudio.setVolume( fVar17 );

        FlashPlayer *pMVar14 = gpFlash->getFlashPlayer( "GENERAL" );

        const char *pcVar19 = nullptr;
        if ( ( ( ( transitionFlags >> 5 & 1 ) != 0 ) &&
               ( local_18 - fVar18 * 1000.0 <= 0.0 ) ) &&
             ( pMVar14 != ( nullptr ) ) && ( field7_0x1c != false ) ) {
            bVar11 = ( bSaveMessageDisplayed || gpPlayerData->FUN_00897990() );

            if ( gpFlashMessageBox->getInputState() ==
                 ModalMessageBox::eInputState::MMBIS_None ) {
                bVar11 = false;
            }

            if ( !gpDatabase->isInitialized() ) {
                int32_t iVar15 = 0;

                eLocale eVar13 = GetLocaleFromSystem();
                switch ( eVar13 ) {
                case L_Japanese:
                    iVar15 = 5;
                    break;
                default:
                    iVar15 = 0;
                    break;
                case L_French:
                    iVar15 = 1;
                    break;
                case L_Spanish:
                    iVar15 = 4;
                    break;
                case L_German:
                    iVar15 = 3;
                    break;
                case L_Italian:
                    iVar15 = 2;
                    break;
                case L_Russian:
                    iVar15 = 8;
                    break;
                case L_Polish:
                    iVar15 = 9;
                    break;
                };

                pcVar19 = ( !bVar11 ) ? kLoadingPleaseMessages[iVar15] : " ";
                FlashPlayer *peVar14 = gpFlash->getFlashPlayer( "GENERAL" );
                peVar14->setVariableValue( "/:msg_loading", pcVar19 );
                pcVar19 = "loading_start";
            } else {
                if ( gpMngFlashLocalize != nullptr ) {
                    pcVar19 = "loading";
                    if ( bVar11 ) {
                        gpMngFlashLocalize->setVarLocalized( pMVar14, " ",
                                                             "/:msg_loading" );
                    } else {
                        gpMngFlashLocalize->setVarLocalized(
                            pMVar14, "/:msg_loading", 0x36c66a2 );
                    }
                }
                pcVar19 = "loading";
            }

            pMVar14->showFrame( pcVar19, "/", false );
            gbLoadingInProgress = true;
        }

        pTransitionDrawList->reset();
        pTransitionDrawList->beginPrimitive( ePrimitiveType::PT_TriangleStrip,
                                             4 );
        pTransitionDrawList->setDiffuse(
            0,
            ColorRGBA( DAT_010e72f4, DAT_010e72f5, DAT_010e72f6, local_14 ) );

        const Viewport &viewport2D = gpRender->getViewport2D();
        pTransitionDrawList->pushVertex( 0.0f, 0.0f, local_c );
        pTransitionDrawList->pushVertex( viewport2D.Width, 0.0f, local_c );
        pTransitionDrawList->pushVertex( 0.0f, viewport2D.Height, local_c );
        pTransitionDrawList->pushVertex( viewport2D.Width, viewport2D.Height,
                                         local_c );
        pTransitionDrawList->commitPrimitive();

        RenderScene *peVar16 =
            gpRender->getRenderPass<eRenderPass::RP_After2D>().pScene;
        if ( ( ( transitionFlags >> 4 & 1 ) != 0 ) ||
             ( peVar16 =
                   gpRender->getRenderPass<eRenderPass::RP_Before2D>().pScene,
               ( transitionFlags >> 2 & 1 ) != 0 ) ) {
            peVar16->enqueueDynamicDrawList( pTransitionDrawList );
        }
        bVar11 = true;
        if ( !bVar8 ) {
            return true;
        }
        stepLogic( 1.4013e-45f, gpTimer->GameDeltaTime,
                   gpTimer->GameTotalTime );
        submitDrawCommands( gpTimer->GameDeltaTime, gpTimer->GameTotalTime );

        int32_t iVar15 = gEdRender.flushDrawCommands( true );
        if ( iVar15 == 4 ) {
            bExitRequested = true;
            gbRequestedExit = true;
            gpTestDriveInstance->requestExit();
            return true;
        }
    }

    // Unreachable
    return false;
}

void GameMode::setTransitionFlags( const uint32_t flags ) {
    transitionFlags = flags;
}

void GameMode::tickManagers( float param_2,
                             float param_3,
                             uint32_t param_4,
                             bool param_5 ) {
    // FUN_0097e630
    (void)param_5;
    for ( Manager *manager : registeredManagers ) {
        if ( manager->getIndex() == param_4 ) {
#if defined( OTDU_SWITCH )
            const auto traceStart = std::chrono::steady_clock::now();
            manager->tick( param_2, param_3 );
            const double traceMs =
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - traceStart )
                    .count();
            const uint64_t ticksUs =
                static_cast<uint64_t>( traceMs * 1000.0 );
            int32_t slot = -1;
            for ( int32_t i = 0; i < gNumGameManagerTimes; i++ ) {
                if ( gGameManagerTimes[i].pManager == manager ) {
                    slot = i;
                    break;
                }
            }
            if ( slot < 0 && gNumGameManagerTimes < kMaxGameServiceTimes ) {
                slot = gNumGameManagerTimes++;
                gGameManagerTimes[slot].pManager = manager;
                gGameManagerTimes[slot].pName = manager->getName();
                gGameManagerTimes[slot].Us = 0;
            }
            if ( slot >= 0 ) {
                gGameManagerTimes[slot].Us += ticksUs;
            }
#else
            manager->tick( param_2, param_3 );
#endif
        }
    }
}

void GameMode::requestExit() { bExitRequested = true; }

void TestDrive::RequestGameExit() {
    // FUN_0074dad0
    GameMode *pGameMode = gpActiveGameMode;
    TestDriveGameInstance *pInstance = gpTestDriveInstance;

    if ( pGameMode != nullptr ) {
        pGameMode->setsMessageBoxVisible( false );
        pGameMode->requestExit();
    }

    if ( pInstance != nullptr ) {
        pInstance->requestExit();
    }
}
