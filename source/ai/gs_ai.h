#pragma once

#include "game/gs_base.h"

#include "core/tcb_spline.h"

#include "ai/ai_bot_manager.h"
#include "ai/ai_bot_personality.h"
#include "ai/ai_config.h"
#include "ai/ai_cop_manager.h"
#include "ai/ai_game_session.h"
#include "ai/ai_path.h"
#include "ai/ai_race.h"
#include "ai/ai_pedestrians.h"
#include "ai/ai_road_buckets.h"
#include "ai/ai_road_map.h"
#include "ai/ai_sim_bubble.h"

struct AiDebugDraw;
class AiPathOptimiser;
class AiPool;
struct AiLODSorter;
class Bank;
class CarState;
class P2PPlayer;
class RandomGen;

// DAT_00fa90a0
struct AiCullingShape {
    float FirstRadius;
    float SecondRadius;
    float FovDistance;
    float FovHalfAngle;
    float FirstRadiusSq;
    float SecondRadiusSq;
    float FovDistanceSq;
};

struct AiDistribution {
    bool bInitialized = false; // +0x00
    float LastRunTime = 0.0f;  // +0x04
    int32_t MemberCursor = 0;  // +0x08
    int32_t LastLeader = -1;
    int32_t LastMembers = -1;

    void initialize();
    void tick( const float deltaTime, const float totalTime );
    void distribute( const float totalTime );
    void forceDistribute();
    void sendSpawnCredits();
    void sendTemplates();
    void sendOwnership();
    P2PPlayer *nextGroupMember();

    static bool IsNearGroupMember( const int32_t senderIndex,
                                   const Eigen::Vector4f &position );
};

struct AiNetInterpolation {
    CarState *pCar = nullptr;                                           // +0x00
    int32_t Method = 0;                                                 // +0x08
    float StartTime = 0.0f;                                             // +0x0c
    float EndTime = 0.0f;                                               // +0x10
    Eigen::Vector4f ShiftOrigin = Eigen::Vector4f::Zero();              // +0x20
    TCBSplineRotation RotationSpline;                                   // +0x30
    Eigen::Vector4f StartVelocity = Eigen::Vector4f::Zero();            // +0x50
    Eigen::Vector4f StartPosition = Eigen::Vector4f::Zero();            // +0x60
    Eigen::Quaternionf StartRotation = Eigen::Quaternionf::Identity();  // +0x70
    Eigen::Vector4f TargetVelocity = Eigen::Vector4f::Zero();           // +0x80
    Eigen::Vector4f TargetPosition = Eigen::Vector4f::Zero();           // +0x90
    Eigen::Quaternionf TargetRotation = Eigen::Quaternionf::Identity(); // +0xa0
    Matrix4x4f_t TargetMatrix = Matrix4x4f_t::Identity();               // +0xb0
    float TargetTime = 0.0f;                                            // +0xf0
    Eigen::Vector4f Position = Eigen::Vector4f::Zero();    // +0x100
    Matrix4x4f_t DisplayMatrix = Matrix4x4f_t::Identity(); // +0x120
    float TargetDistance = 0.0f;                           // +0x160
    Eigen::Vector4f EndPosition = Eigen::Vector4f::Zero(); // +0x1a0
    Eigen::Vector4f Coefs[3] = { Eigen::Vector4f::Zero(),  // +0x1b0
                                 Eigen::Vector4f::Zero(),
                                 Eigen::Vector4f::Zero() };

    void start( CarState *pCarState,
                const Matrix4x4f_t &oldMatrix,
                const Eigen::Vector4f &oldVelocity,
                const Matrix4x4f_t &newMatrix,
                const Eigen::Vector4f &newVelocity,
                const int32_t method,
                const float timeOffset );
    void retarget( const Matrix4x4f_t &matrix,
                   const Eigen::Vector4f &velocity,
                   const float time );
    void computeCoefficients();
    void update( const float deltaTime, const float totalTime );
    void release();
};

struct AiNetInterpolationPool {
    static constexpr int32_t kNumSlots = 64;

    bool bInitialized = false;           // +0x00
    AiNetInterpolation Slots[kNumSlots]; // +0x10

    void initialize();
    void terminate();
    void tick( const float deltaTime, const float totalTime );
    int32_t getNumActive() const;
    AiNetInterpolation *acquire( CarState *pCarState,
                                 const Matrix4x4f_t &oldMatrix,
                                 const Eigen::Vector4f &oldVelocity,
                                 const Matrix4x4f_t &newMatrix,
                                 const Eigen::Vector4f &newVelocity,
                                 const float timeOffset );
};

class GSAI : public GameSystem {
public:
    const char *getName() const override { return "Service : AI"; }
    inline AiRoadMap &getRoadMap() { return roadMap; }
    inline AiPool *getAIPool() const { return pAIPool; }
    inline AiPathPool &getPathPool() { return pathPool; }
    inline AiPathSolver &getPathSolver() { return pathSolver; }
    inline AiRoadBuckets &getRoadBuckets() { return roadBuckets; }
    inline bool isRoadMapLoaded() const { return bRoadMapLoaded; }
    inline void setDisableCops( const bool bDisable ) {
        bDisableCops = bDisable;
    }
    inline void setDisableBots( const bool bDisable ) {
        bDisableBots = bDisable;
    }
    inline void setPauseTraffic( const bool bPause ) { bPauseTraffic = bPause; }
    inline void setOnlineSession( const bool bOnline ) {
        bOnlineSession = bOnline;
    }
    inline bool isOnlineSession() const { return bOnlineSession; }
    inline AiDistribution &getDistribution() { return distribution; }
    inline AiNetInterpolationPool &getNetInterpolationPool() {
        return netInterpolationPool;
    }
    inline void setCopsActive( const bool bActive ) {
        pCopManager->setEnabled( bActive );
    }
    void setCopsLevel( const float scale,
                       const bool bHighLevel,
                       const bool bMaxLevel );
    void onRemotePlayerJoined();
    void claimTrafficAndDistribute();
    inline void setBotsActive( const bool bActive ) {
        pBotManager->setActive( bActive );
    }
    inline AiBotManager &getBotManager() { return *pBotManager; }
    inline AiCopMng &getCopManager() { return *pCopManager; }
    inline AiPathFloodSolver &getFloodSolver() { return floodSolver; }
    inline bool areBotsDisabled() const { return bDisableBots; }
    inline bool areCopsActive() const {
        // FUN_00968cf0
        return pCopManager->isEnabled() && !bDisableCops;
    }
    inline bool isTrafficPaused() const { return bPauseTraffic; }
    inline bool areLocationsFromCarState() const {
        return bLocationsFromCarState;
    }
    inline void setLocationsFromCarState( const bool bEnabled ) {
        bLocationsFromCarState = bEnabled;
    }
    inline void setCullFromCamera( const bool bEnabled ) {
        pSimBubble->setCullFromCamera( bEnabled );
    }
    inline AiSimBubble &getSimBubble() { return *pSimBubble; }
    inline AiLODSorter &getLODSorter() { return *pLODSorter; }
    inline AiPedestrianManager &getPedestrianManager() {
        return pedestrianManager;
    }
    inline float *getSignalSyncTime() const { return pSignalSyncTime; }
    inline const AiBotPersonalities &getBotPersonalities() const {
        return *pBotPersonalities;
    }
    inline RandomGen &getRandom() const { return *pRandom; }
    inline AiRaceDescriptor *getRace() const { return pRace; }
    inline GameSessionOffline &getGameSession() { return gameSession; }
    inline void setRace( AiRaceDescriptor *pNewRace ) { pRace = pNewRace; }
    inline AiDebugDraw *getDebugDraw() const { return pDebugDraw; }
    inline const AiCullingShape &getCullingShape() const {
        return *pCullingShape;
    }

public:
    GSAI();
    ~GSAI();

    bool initialize( TestDriveGameInstance * ) override;
    void tick( float totalTime, float deltaTime ) override;
    void draw( float deltaTime ) override;
    void terminate() override;
    void pause() override;
    void reset() override;

    void loadRoadMap( Bank &levelBank );
    void loadAIConfig();
    void loadBotPersonalities();
    void setTrafficCategories( const bool bResetPool,
                               const uint32_t categoryMask );
    void resumeTraffic( const Eigen::Vector4f *pBubblePosition );
    void scheduleTrafficResume( const uint32_t delayMs );
    void drawDebug( float deltaTime ) override;
    void broadcastRaceMessage( const AiRaceMessage &message );
    void setOpponentsHidden( const bool bHidden );
    bool spawnDebugTraffic();
    void spawnDebugParked();
    void serializeForReplay();
    void unserializeForReplay();

private:
    AiRoadBuckets roadBuckets;
    AiPathPool pathPool;
    AiPathSolver pathSolver;
    AiPathFloodSolver floodSolver;
    AiPool *pAIPool;
    AiLODSorter *pLODSorter;
    AiBotPersonalities *pBotPersonalities;
    AiSimBubble *pSimBubble;
    RandomGen *pRandom;
    AiRoadMap roadMap;
    AiPedestrianManager pedestrianManager;
    bool bRoadMapLoaded;
    void *pRoadMapStream;
    void *pRoadDetailsStream;

    void *pUpgradedRoadMap;
    void *pUpgradedRoadDetails;

    bool bOnlineSession = false; // +0x2a9a4
    bool bDisableCops;
    bool bDisableBots;
    bool bPauseTraffic;
    bool bTrafficResumePending = false; // +0x2a9a8
    uint32_t TrafficResumeStartMs = 0u; // +0x2a9ac
    uint32_t TrafficResumeDelayMs = 0u; // +0x2a9b0

    AiCopMng *pCopManager;
    AiBotManager *pBotManager;
    bool bLocationsFromCarState; // Object locations are updated by GSCarState
                                 // instead
    float *pSignalSyncTime;
    AiRaceDescriptor *pRace;
    GameSessionOffline gameSession;
    AiPathOptimiser *pPathOptimiser;
    AiCullingShape *pCullingShape;
    AiDebugDraw *pDebugDraw;
    AiDistribution distribution;                 // +0x1390
    AiNetInterpolationPool netInterpolationPool; // +0x1398
    void *pReplayBuffer = nullptr;
    uint32_t replayBufferSize = 0;
};

bool IsAIOnlineSessionWanted();

// Returns the traffic signal bulb mask (red 0x1, orange 0x2, green 0x4).
uint32_t GetTrafficSignalState( int32_t synchro, float *pSyncTime );

extern GSAI *gpAI;
extern GSAI gGSAI;

extern std::vector<std::string> gForcedCarModels;

extern bool gbDisablePathOpt;
extern bool gbDisableObstacleParser;
