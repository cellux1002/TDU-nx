#pragma once

#include "ai/ai_road_iterator.h"
#include "core/ed_store.h"

#include <array>

class EntityCarPlayer;

class AiVehicle;
class CarState;
class P2PPlayer;
struct VehicleBaseResources;

class AiSpawnRequest {
public:
    enum eKind : int32_t {
        ASK_Traffic = 0,
        ASK_Network = 1,
        ASK_Parked = 2,
        ASK_CopDam = 3,
        ASK_Bot = 4,
    };

    enum eState : int32_t {
        ASS_Idle = 0,
        ASS_WaitResource = 1,
        ASS_Ready = 2,
        ASS_Executing = 3,
        ASS_WaitPhysics = 4,
        ASS_Finalized = 5,
    };

public:
    inline bool isIdle() const { return state == ASS_Idle; }
    inline eState getState() const { return state; }
    inline const Matrix4x4f_t &getSpawnMatrix() const { return spawnMatrix; }

public:
    AiSpawnRequest();

    void fillTraffic( AiVehicle *pVehicle,
                      const Matrix4x4f_t &matrix,
                      const AiRoadIt &roadIt,
                      const int32_t laneIndex,
                      const bool bPoliceCar );
    void fillParked( AiVehicle *pVehicle,
                     const Matrix4x4f_t &matrix,
                     const int32_t newColorIndex,
                     EntityCarPlayer *pOwner );
    void fillCopDam( AiVehicle *pVehicle, const Matrix4x4f_t &matrix );
    bool fillBot( AiVehicle *pVehicle,
                  const Matrix4x4f_t &matrix,
                  const AiRoadIt &spawnRoadIt,
                  const int32_t laneIndex,
                  const int32_t botIndex );
    void fillNetwork( AiVehicle *pVehicle,
                      const edStore &message,
                      const float latency,
                      const bool bSpawnMessage,
                      P2PPlayer *pOwner,
                      const uint32_t newNetID );
    void execute();
    void tick( const bool bCancel );
    void flush();

private:
    eKind kind;
    eState state;
    AiVehicle *pAiVehicle;
    CarState *pCarState;
    Matrix4x4f_t spawnMatrix;
    AiRoadIt roadIt;
    int32_t lane;
    bool bPolice;
    int32_t botDBIndex;
    int32_t colorIndex;
    EntityCarPlayer *pParkedOwner;
    VehicleBaseResources *pBotResource;

    static constexpr uint32_t kNetMessageCapacity = 0x800;
    std::array<uint8_t, kNetMessageCapacity> netMessageBuffer;
    edStore netMessage;    // +0x80
    float netLatency;      // +0x628
    bool bNetSpawnMessage; // +0x62c
    P2PPlayer *pNetOwner;  // +0x630
    uint32_t netID;        // +0x634

private:
    bool executeTraffic();
    bool executeParked();
    void finalizeParked();
    bool executeCopDam();
    void finalizeCopDam();
    void finalize();
    void finalizeTraffic();
    bool loadBotResource();
    bool executeBot();
    void finalizeBot();
    void installBotDriver();
    void applyRandomTrafficColor();
    bool executeNetwork();
    void finalizeNetwork();
    bool peekNetworkSpawnFrame( Matrix4x4f_t &outFrame );
    void sendSpawnTraffic( const uint32_t randomSeed );
};
