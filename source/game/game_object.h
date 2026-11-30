#pragma once

#include "ai/ai_road_map.h"
#include "core/ed_store.h"

#include <array>

struct AiRoadIt;
class DrawList;

struct ObjectLocationRoad {
    uint32_t RoadID = 0;
    float FractionMin = 0.0f;
    float FractionMax = 0.0f;
    float LateralMin = 0.0f;
    float LateralMax = 0.0f;
};

struct ObjectLocationOther {
    uint32_t RoadID = 0;
    float PositionX = 0.0f;
    float PositionZ = 0.0f;
};

struct ObjectWorldLocation {
    enum eLocationType : uint8_t {
        OWL_None = 0,
        OWL_Road = 1,
        OWL_Junction = 2,
        OWL_OffRoad = 3,
    };

    float VelocityX;
    float VelocityZ;
    uint8_t LocationType : 2;
    uint8_t bWay : 1;
    uint8_t bNearJunction : 1;

    union {
        ObjectLocationRoad LocationRoad;
        ObjectLocationOther LocationOther;
    };

    ObjectWorldLocation()
        : VelocityX( 0.0f ),
          VelocityZ( 0.0f ),
          LocationType( OWL_None ),
          bWay( 0 ),
          bNearJunction( 0 ),
          LocationRoad() {}

    void computeWorldPosition( Eigen::Vector4f &outPosition ) const;
    bool isChangingLane() const;
    bool overlapsLaterally( const ObjectWorldLocation &other ) const;
    bool isObjectAhead( const ObjectWorldLocation &other ) const;
    bool isMovingSameDirection( const ObjectWorldLocation &other ) const;
    float computeFractionGap( const ObjectWorldLocation &other ) const;
};

class P2PPlayer;
class Camera;

class GameObject {
public:
    inline uint32_t getID() const { return objectID; }
    inline uint32_t getParentID() const { return parentID; }
    inline uint32_t getNetID() const { return netID; }
    inline P2PPlayer *getNetOwner() const { return pNetOwner; }
    inline bool hasNetSerial() const { return ( netID & 0xffffu ) != 0u; }
    inline GameObject *getNextInDico() const { return pNextDico; }
    inline GameObject *getNextInBucket() const { return pNextInBucket; }
    inline const ObjectWorldLocation &getWorldLocation() const {
        return worldLocation;
    }

public:
    GameObject();
    ~GameObject();

    bool isInFrustum( Camera *param_2,
                      float inSphereRadius,
                      Eigen::Vector4f *pSpherePos );

    void setRoadLocation( const AiRoadIt &it, DrawList *pDebugDrawList );
    void setJunctionLocation( const Matrix4x4f_t &worldMatrix,
                              const AiRoadMap::Junction *pJunction );
    void setOffRoadLocation();

    void setNetOwner( P2PPlayer *pOwner, uint32_t newNetID );
    void resetNet();
    float getOwnershipAge() const;

    virtual int32_t getType() = 0;
    virtual Matrix4x4f_t &getWorldMatrix() = 0;
    virtual Eigen::Vector4f getWorldPosition() = 0;
    virtual void retrieveBoundingSphere( Eigen::Vector4f *pOutSpherePosition,
                                         float *pOutSphereRadius ) = 0;
    virtual Eigen::Vector4f &getLinearVelocity();
    virtual Eigen::Vector4f &getDimensions() = 0;
    virtual void retrieveBoundingBox( Matrix4x4f_t &pOutBoundingBox ) = 0;
    virtual void retrieveAcceleration( Eigen::Vector4f &param_1 ) = 0;

protected:
    friend class GameObjectDico;
    friend class AiRoadBuckets;

    uint32_t objectID;
    uint32_t parentID;
    GameObject *pNextDico;
    GameObject *pNextInBucket;
    ObjectWorldLocation worldLocation;
    uint32_t netID;       // +0x34 (owner slot << 16 | serial)
    P2PPlayer *pNetOwner; // +0x38
    float ownershipTime;  // +0x3c
};

bool IsLocallyOwned( const GameObject *pObject );

// Registry of the located game objects (DAT_01449428)
class GameObjectDico {
public:
    // CRC_E_GAMEOBJECT_DICO subtypes
    enum eNetAction : uint8_t {
        NA_SpawnTraffic = 0,
        NA_DeleteAI = 1,
        NA_AIState = 2,
        NA_Visibility = 3,
        NA_TrafficTemplates = 4,
        NA_Ownership = 5,
        NA_SpawnCredits = 6,
        NA_NetTest = 7
    };

    // netID field of the group level actions (subtypes 3 to 7)
    static constexpr uint32_t kGroupActionNetID = 1u;

    struct NetCounters {
        uint32_t SentBytes = 0u;
        uint32_t ReceivedBytes = 0u;
        uint32_t ClaimedNetIDs = 0u;
        uint32_t StatesSent = 0u;
        uint32_t StatesReceived = 0u;
        uint32_t SpawnsSent = 0u;
        uint32_t SpawnsReceived = 0u;
    };

    enum eNetTestState : int32_t {
        NTS_Stopped = 0,
        NTS_Sender = 1,
        NTS_Receiver = 2,
    };

    struct NetTest {
        int32_t State = NTS_Stopped; // +0x0
        uint64_t StartCounter = 0u;  // +0x8
        uint64_t BaseClockMs = 0u;   // +0x10
        uint64_t ClockMs = 0u;       // +0x18
        float LastTime = 0.0f;       // +0x20
        float SendPeriod = 0.0f;     // +0x24
        int32_t Counter = 0;         // +0x28
    };

public:
    GameObjectDico();

    void registerObject( GameObject *pObject );
    void unregisterObject( GameObject *pObject );
    GameObject *findObject( const uint32_t id ) const;
    inline GameObject *getFirstObject() const { return pFirstObject; }

    void updateLocations( const float deltaTime, DrawList *pDebugDrawList );
    void locate( GameObject *pObject,
                 AiRoadMap::Road *pRoadHint,
                 DrawList *pDebugDrawList );

    uint32_t allocNetID( const GameObject *pObject ) const;
    GameObject *findByNetID( const uint32_t id ) const;

    edStore &beginNetMessage();
    void sendNetMessage( P2PPlayer *pTarget );
    bool onUnreliableAction( edStore &message, const int32_t senderIndex );

    inline NetCounters &getNetCounters() { return netCounters; }
    inline const NetTest &getNetTest() const { return netTest; }
    void resetNetTest( const eNetTestState state );

private:
    void removeOverlapping();
    void tickNetTest();
    void onNetTestReceived( edStore &message );

private:
    uint32_t idCounter;
    GameObject *pFirstObject;
    int32_t numObjects;
    static constexpr uint32_t kNetMessageCapacity = 0x800;
    std::array<uint8_t, kNetMessageCapacity> netMessageBuffer;
    edStore netMessage;
    NetCounters netCounters;
    NetTest netTest;
};

float GetSessionTime();

extern GameObjectDico gGameObjectDico;
extern bool gbPauseOnOverlap;
