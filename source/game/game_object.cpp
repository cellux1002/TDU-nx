#include "shared.h"
#include "ai/ai_vehicle.h"
#include "game_object.h"

#include "ai/ai_debug_draw.h"
#include "ai/ai_oriented_box.h"
#include "ai/ai_pool.h"
#include "ai/ai_road_shape.h"
#include "ai/gs_ai.h"
#include "game/vehicle/car_state.h"
#include "gs_timer.h"
#include "core/time.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "online/net/ed_net_rpc.h"
#include "online/p2p_game_service.h"
#include "render/camera/camera_base.h"
#include "render/draw_list.h"

GameObjectDico gGameObjectDico; // DAT_01449428
bool gbPauseOnOverlap = false;  // DAT_010e73aa

static constexpr float kJunctionSearchRadiusSq = 10000.0f;
static constexpr float kJunctionOutlineDistance = 3.0f;
static constexpr float kMaxDropBelowRoad = -1.0f;

static Eigen::Vector4f kDefaultVelocity = Eigen::Vector4f::Zero();

void ObjectWorldLocation::computeWorldPosition(
    Eigen::Vector4f &outPosition ) const {
    // FUN_0096ae20
    AiRoadMap::Road *pRoad = gpAI->getRoadMap().getRoad( LocationRoad.RoadID );
    if ( pRoad == nullptr ) {
        return;
    }
    const float fraction = std::clamp(
        ( LocationRoad.FractionMin + LocationRoad.FractionMax ) * 0.5f, 0.0f,
        1.0f );
    const float lateral = std::clamp(
        ( LocationRoad.LateralMin + LocationRoad.LateralMax ) * 0.5f, 0.0f,
        1.0f );
    pRoad->getShape()->computeLateralPosition( fraction, lateral, outPosition );
}

bool ObjectWorldLocation::isChangingLane() const {
    // FUN_0096a0a0
    static constexpr float kLaneChangeLateralVelocity = 0.4f; // DAT_00faa77c

    if ( LocationType != OWL_Road ) {
        return false;
    }
    return VelocityZ < -kLaneChangeLateralVelocity ||
           VelocityZ > kLaneChangeLateralVelocity;
}

bool ObjectWorldLocation::overlapsLaterally(
    const ObjectWorldLocation &other ) const {
    // FUN_0096a840
    if ( other.LocationType != OWL_Road || LocationType != OWL_Road ||
         other.LocationRoad.RoadID != LocationRoad.RoadID ) {
        return false;
    }
    return LocationRoad.LateralMax > other.LocationRoad.LateralMin &&
           other.LocationRoad.LateralMax > LocationRoad.LateralMin;
}

bool ObjectWorldLocation::isObjectAhead(
    const ObjectWorldLocation &other ) const {
    // FUN_0096a920
    if ( other.LocationType != OWL_Road || LocationType != OWL_Road ||
         other.LocationRoad.RoadID != LocationRoad.RoadID ) {
        return false;
    }
    if ( bWay ) {
        return other.LocationRoad.FractionMax > LocationRoad.FractionMax;
    }
    return LocationRoad.FractionMin > other.LocationRoad.FractionMin;
}

bool ObjectWorldLocation::isMovingSameDirection(
    const ObjectWorldLocation &other ) const {
    // FUN_0096a890
    static constexpr float kStillVelocity = 0.001f;     // DAT_00f4167c
    static constexpr float kStillVelocityNeg = -0.001f; // DAT_00f41a4c

    if ( other.LocationType != OWL_Road || LocationType != OWL_Road ||
         other.LocationRoad.RoadID != LocationRoad.RoadID ) {
        return false;
    }
    if ( bWay == other.bWay ) {
        if ( other.VelocityX <= kStillVelocity &&
             VelocityX <= kStillVelocity ) {
            return true;
        }
        return other.VelocityX >= kStillVelocityNeg &&
               VelocityX >= kStillVelocityNeg;
    }
    if ( other.VelocityX <= kStillVelocity && VelocityX >= kStillVelocity ) {
        return true;
    }
    return other.VelocityX >= kStillVelocityNeg &&
           VelocityX <= kStillVelocityNeg;
}

float ObjectWorldLocation::computeFractionGap(
    const ObjectWorldLocation &other ) const {
    // FUN_0096a7e0
    static constexpr float kNoGap = 1000000.0f; // DAT_00f41814

    if ( other.LocationType != OWL_Road || LocationType != OWL_Road ||
         other.LocationRoad.RoadID != LocationRoad.RoadID ) {
        return kNoGap;
    }
    if ( LocationRoad.FractionMin > other.LocationRoad.FractionMax ) {
        return LocationRoad.FractionMin - other.LocationRoad.FractionMax;
    }
    if ( other.LocationRoad.FractionMin > LocationRoad.FractionMax ) {
        return other.LocationRoad.FractionMin - LocationRoad.FractionMax;
    }
    return 0.0f;
}

GameObject::GameObject()
    : objectID( 0 ),
      parentID( 0 ),
      pNextDico( nullptr ),
      pNextInBucket( nullptr ),
      worldLocation(),
      netID( 0 ),
      pNetOwner( nullptr ),
      ownershipTime( 0.0f ) {}

GameObject::~GameObject() {}

void GameObject::setNetOwner( P2PPlayer *pOwner, uint32_t newNetID ) {
    // FUN_0096acd0
    pNetOwner = pOwner;
    if ( newNetID == 0u ) {
        newNetID = gGameObjectDico.allocNetID( this );
    }
    netID = newNetID;
    if ( newNetID == 0u ) {
        pNetOwner = nullptr;
    }
    ownershipTime = gpTimer->GameTotalTime;
}

void GameObject::resetNet() {
    // FUN_0096a760
    pNetOwner = nullptr;
    netID = 0u;
    ownershipTime = gpTimer->GameTotalTime;
}

float GameObject::getOwnershipAge() const {
    // FUN_0096a6d0
    static constexpr float kFutureOwnershipAge = 1000.0f; // DAT_00f41718

    const float now = gpTimer->GameTotalTime;
    if ( ownershipTime > now ) {
        return kFutureOwnershipAge;
    }
    return now - ownershipTime;
}

bool IsLocallyOwned( const GameObject *pObject ) {
    // FUN_0096a700
    P2PPlayer *pLocal = ( gpCP2PGameService != nullptr )
                            ? gpCP2PGameService->getLocalPlayer()
                            : nullptr;
    if ( pLocal == nullptr || pObject->getNetOwner() == nullptr ||
         !pObject->hasNetSerial() ) {
        return true;
    }
    return pObject->getNetOwner() == pLocal;
}

float GetSessionTime() {
    // FUN_0096a980
    float offset = 0.0f;
    CP2PGameService *pService = gpCP2PGameService;
    if ( pService != nullptr && pService->isInSession() ) {
        const P2PPlayer *pLocal = pService->getLocalPlayer();
        offset = pLocal->getNetStats()
                     .getPeerClock( pService->getGameMasterIndex() )
                     .OffsetMean;
    }
    return float( CP2PGameService::GetTimeSeconds() ) + offset;
}

bool GameObject::isInFrustum( Camera *param_2,
                              float inSphereRadius,
                              Eigen::Vector4f *pSpherePos ) {
    // FUN_0096abd0
    Eigen::Vector4f spherePosition = Eigen::Vector4f::Zero();
    float sphereRadius = 0.0f;
    if ( ( inSphereRadius < 0.0f ) || ( pSpherePos == nullptr ) ) {
        retrieveBoundingSphere( &spherePosition, &sphereRadius );
    } else {
        spherePosition = *pSpherePos;
        sphereRadius = inSphereRadius;
    }

    int32_t iVar1 = param_2->sphereInFrustum( &spherePosition, sphereRadius );
    return iVar1 != 0;
}

Eigen::Vector4f &GameObject::getLinearVelocity() {
    // FUN_00406f20
    return kDefaultVelocity;
}

void GameObject::setRoadLocation( const AiRoadIt &it,
                                  DrawList *pDebugDrawList ) {
    // FUN_0096b1b0
    const AiRoadShape *pShape = it.pRoad->getShape();
    Matrix4x4f_t box;
    retrieveBoundingBox( box );
    const Eigen::Vector4f center = it.computeOffsetPosition( 0.0f, 0.0f );

    Eigen::Vector4f direction = it.computeDirection();
    if ( !it.bWay ) {
        direction = -direction;
    }
    Eigen::Vector4f side = it.computeSideDirection();
    if ( ( side.array().square() <= 1.0e-10f ).all() ) {
        side = Eigen::Vector4f( direction.z(), 0.0f, -direction.x(), 0.0f );
    }
    // FUN_00406fa0 (side x direction)
    const Eigen::Vector3f up3 = side.head<3>().cross( direction.head<3>() );
    Eigen::Vector4f up( up3.x(), up3.y(), up3.z(), side.w() );
    if ( up.y() < 0.0f ) {
        side = -side;
        up = -up;
    }

    const float fraction = pShape->computeRoadFraction( it );
    const AiRoadProfile *pProfile = it.getEntity()->pProfile;
    const float halfInnerWidth = pProfile->InnerWidth * 0.5f;
    const Eigen::Vector4f toBox = box.row( 3 ).transpose() - center;
    const float lateralCenter =
        ( toBox.x() * side.x() + toBox.z() * side.z() ) / halfInnerWidth;

    Matrix4x4f_t roadFrame;
    roadFrame.row( 0 ) = ( side * halfInnerWidth ).transpose();
    roadFrame.row( 1 ) = ( direction * pShape->TotalLength ).transpose();
    roadFrame.row( 2 ) = up.transpose();
    roadFrame.row( 3 ) = Eigen::Vector4f( 0.0f, 0.0f, 0.0f, 1.0f ).transpose();

    const Matrix4x4f_t invRoadFrame = roadFrame.inverse();

    box.row( 3 ) = Eigen::Vector4f( 0.0f, 0.0f, 0.0f, 1.0f ).transpose();
    const Matrix4x4f_t boxInRoad = box * invRoadFrame;
    float minX = 1.0f;
    float maxX = -1.0f;
    float minY = 1.0f;

    float maxY = 0.0f;
    for ( int32_t i = 0; i < 8; i++ ) {
        const Eigen::RowVector4f corner( ( i & 1 ) ? 0.5f : -0.5f,
                                         ( i & 4 ) ? 0.5f : -0.5f,
                                         ( i & 2 ) ? 0.5f : -0.5f, 1.0f );
        const Eigen::RowVector4f point = corner * boxInRoad;
        minX = std::min( minX, point.x() );
        maxX = std::max( maxX, point.x() );
        minY = std::min( minY, point.y() );
        maxY = std::max( maxY, point.y() );
    }

    const float lateralLimit = pProfile->OuterWidth / pProfile->InnerWidth;
    const bool bRebucket =
        !( worldLocation.LocationType == ObjectWorldLocation::OWL_Road &&
           worldLocation.LocationRoad.RoadID == it.pRoad->ID );
    if ( bRebucket ) {
        gpAI->getRoadBuckets().removeObject( this );
    }
    worldLocation.LocationRoad.RoadID = it.pRoad->ID;
    worldLocation.LocationType = ObjectWorldLocation::OWL_Road;
    worldLocation.bWay = it.bWay ? 1 : 0;
    worldLocation.bNearJunction = 0;
    worldLocation.LocationRoad.FractionMin =
        std::clamp( fraction + minY, 0.0f, 1.0f );
    worldLocation.LocationRoad.FractionMax =
        std::clamp( fraction + maxY, 0.0f, 1.0f );
    worldLocation.LocationRoad.LateralMin =
        std::clamp( lateralCenter + minX, -lateralLimit, lateralLimit );
    worldLocation.LocationRoad.LateralMax =
        std::clamp( lateralCenter + maxX, -lateralLimit, lateralLimit );
    if ( bRebucket ) {
        gpAI->getRoadBuckets().insertObject( this );
    }

    const Eigen::RowVector4f velocity =
        getLinearVelocity().transpose() * invRoadFrame;
    worldLocation.VelocityX = velocity.y();
    worldLocation.VelocityZ = velocity.x();

    if ( pDebugDrawList != nullptr ) {
        Matrix4x4f_t debugFrame = roadFrame;
        debugFrame.row( 3 ) =
            ( center + Eigen::Vector4f( 0.0f, 2.0f, 0.0f, 0.0f ) ).transpose();
        pDebugDrawList->setActiveTransformMatrix( debugFrame );
        pDebugDrawList->setActiveMaterial( nullptr );
        if ( pDebugDrawList->beginPrimitive( PT_Line, 10 ) ) {
            pDebugDrawList->setDiffuse( 0, ToDiffuse( 0xffff0000 ) );
            pDebugDrawList->pushVertex( 0.0f, 0.0f, 0.0f );
            pDebugDrawList->pushVertex( 1.0f, 0.0f, 0.0f );
            pDebugDrawList->setDiffuse( 0, ToDiffuse( 0xff00ff00 ) );
            pDebugDrawList->pushVertex( 0.0f, 0.0f, 0.0f );
            pDebugDrawList->pushVertex( 0.0f, 1.0f, 0.0f );
            pDebugDrawList->setDiffuse( 0, ToDiffuse( 0xff0000ff ) );
            pDebugDrawList->pushVertex( 0.0f, 0.0f, 0.0f );
            pDebugDrawList->pushVertex( 0.0f, 0.0f, 1.0f );
            pDebugDrawList->setDiffuse( 0, ToDiffuse( 0xffff00ff ) );
            pDebugDrawList->pushVertex( 0.0f, 0.0f, 1.0f );
            pDebugDrawList->pushVertex( 0.0f, worldLocation.VelocityX, 1.0f );
            pDebugDrawList->setDiffuse( 0, ToDiffuse( 0xffffff00 ) );
            pDebugDrawList->pushVertex( 0.0f, 0.0f, 1.0f );
            pDebugDrawList->pushVertex( worldLocation.VelocityZ, 0.0f, 1.0f );
            pDebugDrawList->commitPrimitive();
        }
    }
}

void GameObject::setOffRoadLocation() {
    // FUN_00960d20 (inlined)
    gpAI->getRoadBuckets().removeObject( this );
    worldLocation.LocationType = ObjectWorldLocation::OWL_OffRoad;
    worldLocation.bNearJunction = 0;
    gpAI->getRoadBuckets().insertObject( this );
}

void GameObject::setJunctionLocation( const Matrix4x4f_t &worldMatrix,
                                      const AiRoadMap::Junction *pJunction ) {
    // FUN_0096ab20
    const bool bRebucket =
        !( worldLocation.LocationType == ObjectWorldLocation::OWL_Junction &&
           worldLocation.LocationOther.RoadID == pJunction->ID );
    if ( bRebucket ) {
        gpAI->getRoadBuckets().removeObject( this );
    }
    worldLocation.LocationOther.RoadID = pJunction->ID;
    worldLocation.LocationOther.PositionX =
        worldMatrix( 3, 0 ) - pJunction->Position.X;
    worldLocation.LocationOther.PositionZ =
        worldMatrix( 3, 2 ) - pJunction->Position.Z;
    worldLocation.LocationType = ObjectWorldLocation::OWL_Junction;
    worldLocation.bNearJunction = 0;
    if ( bRebucket ) {
        gpAI->getRoadBuckets().insertObject( this );
    }
}

GameObjectDico::GameObjectDico()
    : idCounter( 0 ),
      pFirstObject( nullptr ),
      numObjects( 0 ),
      netMessageBuffer{},
      netMessage(),
      netCounters(),
      netTest() {}

static constexpr float kNetTestSendPeriod = 1.0f; // FLOAT_00f4165c

void GameObjectDico::resetNetTest( const eNetTestState state ) {
    // FUN_0096a450
    netTest.State = state;
    netTest.BaseClockMs = 0u;
    netTest.ClockMs = 0u;
    netTest.StartCounter = GetTimeMonotonic();
    netTest.LastTime = gpTimer->GameTotalTime;
    netTest.Counter = 0;
    netTest.SendPeriod = kNetTestSendPeriod;
}

void GameObjectDico::onNetTestReceived( edStore &message ) {
    // FUN_0096a4c0
    const float time = gpTimer->GameTotalTime;
    message.readInteger();
    const uint64_t remoteClockMs = message.readULongLong();
    const float remoteElapsed = message.readFloat();

    const float elapsed = std::max( time - netTest.LastTime, remoteElapsed );
    const uint64_t clockMs =
        remoteClockMs +
        static_cast<uint64_t>( ( elapsed - remoteElapsed ) * 1000.0f );

    if ( netTest.State != NTS_Receiver ) {
        resetNetTest( NTS_Receiver );
    }
    netTest.StartCounter = GetTimeMonotonic();
    netTest.BaseClockMs = clockMs;
    netTest.ClockMs = clockMs;
    netTest.LastTime = time;
}

void GameObjectDico::tickNetTest() {
    // FUN_0096ad10
    if ( netTest.State == NTS_Stopped ) {
        return;
    }

    const float elapsed = gpTimer->GameTotalTime - netTest.LastTime;
    if ( netTest.State == NTS_Sender && netTest.SendPeriod <= elapsed ) {
        netTest.LastTime = gpTimer->GameTotalTime;
        edStore &message = beginNetMessage();
        message.writeInteger( kGroupActionNetID );
        message.writeByte( NA_NetTest );
        message.writeInteger( netTest.Counter );
        message.writeULongLong( netTest.ClockMs );
        message.writeFloat( elapsed );
        sendNetMessage( nullptr );
        netTest.Counter++;
    }

    netTest.ClockMs = static_cast<uint64_t>( MonotonicToMs(
                          GetTimeMonotonic() - netTest.StartCounter ) ) +
                      netTest.BaseClockMs;
}

void GameObjectDico::registerObject( GameObject *pObject ) {
    // FUN_0084a5d0 (inlined)
    if ( pObject->objectID != 0 ) {
        return;
    }
    pObject->pNextDico = pFirstObject;
    pFirstObject = pObject;
    numObjects++;
    pObject->objectID = ++idCounter;
    pObject->worldLocation.LocationType = ObjectWorldLocation::OWL_None;
    pObject->worldLocation.bNearJunction = 0;
}

void GameObjectDico::unregisterObject( GameObject *pObject ) {
    // FUN_0084391b (inlined)
    if ( pObject->objectID == 0 ) {
        return;
    }
    pObject->resetNet();
    gpAI->getRoadBuckets().removeObject( pObject );
    pObject->worldLocation.LocationType = ObjectWorldLocation::OWL_None;
    pObject->worldLocation.bNearJunction = 0;

    GameObject **ppLink = &pFirstObject;
    while ( *ppLink != nullptr ) {
        if ( ( *ppLink )->objectID == pObject->objectID ) {
            *ppLink = pObject->pNextDico;
            numObjects--;
            break;
        }
        ppLink = &( *ppLink )->pNextDico;
    }
    pObject->pNextDico = nullptr;
    pObject->objectID = 0;
}

uint32_t GameObjectDico::allocNetID( const GameObject *pObject ) const {
    // FUN_0096aa00
    if ( pObject->pNetOwner == nullptr ) {
        return 0u;
    }
    const uint32_t first = uint32_t( pObject->pNetOwner->getSlotIndex() ) << 16;
    const uint32_t last = first + 0xffffu;
    for ( uint32_t candidate = first + 1u; candidate < last; candidate++ ) {
        if ( findByNetID( candidate ) == nullptr ) {
            return candidate;
        }
    }
    return 0u;
}

GameObject *GameObjectDico::findByNetID( const uint32_t id ) const {
    // FUN_0096a130
    for ( GameObject *pObject = pFirstObject; pObject != nullptr;
          pObject = pObject->pNextDico ) {
        if ( pObject->netID == id ) {
            return pObject;
        }
    }
    return nullptr;
}

edStore &GameObjectDico::beginNetMessage() {
    // FUN_0096ac80
    netMessage.bindExternalBuffer( netMessageBuffer.data(),
                                   kNetMessageCapacity );
    netMessage.updateCRC( edNetRPC::EGameObjectDico() );
    netMessage.writeInteger( int32_t( gpCP2PGameService->getGameID() ) );
    netMessage.writeFloat( GetSessionTime() );
    return netMessage;
}

void GameObjectDico::sendNetMessage( P2PPlayer *pTarget ) {
    // FUN_0096a5b0
    CP2PGameService *pService = gpCP2PGameService;
    if ( pService == nullptr ) {
        return;
    }
    // OTDU_ADDITION: never send a message truncated by a full buffer
    if ( netMessage.getStatus() != 0 ) {
        OTDU_LOG_WARN( "GameObjectDico: dropped an oversized message\n" );
        return;
    }
    const uint32_t size = netMessage.getWrittenSize();
    if ( pTarget != nullptr ) {
        netCounters.SentBytes += size;
        pService->sendUnreliableToPlayer( pTarget->getSlotIndex(), netMessage );
        return;
    }

    P2PPlayer *pLocal = pService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        return;
    }
    const int32_t group = pLocal->getAIGroup();
    const int32_t localIndex = pService->getLocalPlayerIndex();
    for ( int32_t i = 0; i < pService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = pService->getPlayer( i );
        if ( pPlayer == nullptr || !pPlayer->isActive() || i == localIndex ||
             pPlayer->getAIGroup() != group ) {
            continue;
        }
        pService->netStats.addSentBytes( size );
        netCounters.SentBytes += size;
        pService->sendUnreliableToPlayer( i, netMessage );
    }
}

static AiVehicle *FindNetAIVehicle( const uint32_t netID ) {
    GameObject *pObject = gGameObjectDico.findByNetID( netID );
    if ( pObject == nullptr || pObject->getType() != 0 ) {
        return nullptr;
    }
    return static_cast<AiVehicle *>(
        static_cast<CarState *>( pObject )->getAIController() );
}

bool GameObjectDico::onUnreliableAction( edStore &message,
                                         const int32_t senderIndex ) {
    // FUN_0096bfe0
    static constexpr float kMaxSessionLatency = 30.0f; // DAT_00f416e0
    static constexpr float kOneThird = 1.0f / 3.0f;    // DAT_00f41764

    CP2PGameService *pService = gpCP2PGameService;
    netCounters.ReceivedBytes += message.getWrittenSize();

    const float stamp = message.readFloat();
    const uint32_t objectNetID = message.readUInteger();
    P2PPlayer *pFrom = pService->getPlayer( senderIndex );
    if ( ( objectNetID & 0xffffu ) == 0u ) {
        if ( pFrom != nullptr ) {
            OTDU_LOG_DEBUG( "**WARNING** from %s[%s] received a message from "
                            "an invalid gameobject netid(netid=%u)\n",
                            pFrom->getName(),
                            pFrom->getAddress().toString().c_str(),
                            objectNetID );
        }
        return false;
    }

    const uint8_t action = message.readByte();
    P2PPlayer *pLocal = pService->getLocalPlayer();
    if ( pFrom == nullptr || pFrom == pLocal || pLocal == nullptr ) {
        return false;
    }
    if ( pLocal->getAIGroup() != pFrom->getAIGroup() ) {
        return false;
    }

    float latency = stamp;
    switch ( gAIConfig.NetTimeCorrectionMethod ) {
    case 0:
    case 4:
        latency = 0.0f;
        break;
    case 1: {
        const P2PNetStats &stats = pFrom->getNetStats();
        latency = ( stats.ArrivalIntervals[0] + stats.ArrivalIntervals[1] +
                    stats.ArrivalIntervals[2] ) *
                  kOneThird;
        break;
    }
    case 2:
    case 5:
        latency =
            pLocal->getNetStats().getPeerClock( senderIndex ).RoundTripMean;
        break;
    case 3:
        latency = std::min( GetSessionTime() - stamp, kMaxSessionLatency );
        break;
    default:
        break;
    }

    AiPool *pPool = gpAI->getAIPool();
    switch ( action ) {
    case NA_SpawnTraffic:
        netCounters.SpawnsReceived++;
        pPool->requestNetworkCar( message, latency, true, pFrom, objectNetID );
        return true;
    case NA_DeleteAI: {
        AiVehicle *pVehicle = FindNetAIVehicle( objectNetID );
        if ( pVehicle != nullptr ) {
            pPool->queueRemoval( pVehicle, "network msg delete_ia" );
        }
        return true;
    }
    case NA_AIState: {
        netCounters.StatesReceived++;
        if ( findByNetID( objectNetID ) != nullptr ) {
            message.readInteger();
            message.readInteger();
            const float sinceLastSend = message.readFloat();
            AiVehicle *pVehicle = FindNetAIVehicle( objectNetID );
            if ( pVehicle != nullptr ) {
                pVehicle->applyNetState( message, latency, sinceLastSend );
            }
            return true;
        }

        const uint32_t cursor = message.getReadCursor();
        AiVehicleInfo info;
        message.readInteger();
        message.readInteger();
        message.readFloat();
        info.netRead( message );
        message.seek( cursor );
        CarState *pLocalCar = pLocal->getCarState();
        PhysicsVehicle *pLocalPhysics =
            ( pLocalCar != nullptr ) ? pLocalCar->getPhysicsVehicle() : nullptr;
        if ( pLocalPhysics == nullptr ) {
            return true;
        }
        const Eigen::Vector4f localPosition =
            pLocalPhysics->getPhysicsMatrix().row( 3 ).transpose() +
            GSPhysics::GetShiftOrigin();
        if ( AiDistribution::IsNearGroupMember( senderIndex, localPosition ) ) {
            pPool->requestNetworkCar( message, latency, false, pFrom,
                                      objectNetID );
        }
        return true;
    }
    case NA_Visibility:
        pFrom->getCar().readDistantCarVisibility( message );
        return true;
    case NA_TrafficTemplates:
        // FUN_00916b50
        if ( pLocal->getAIGroup() == senderIndex &&
             senderIndex != pService->getLocalPlayerIndex() ) {
            pPool->getTraffic().applyLeaderTemplates( message );
        }
        return true;
    case NA_Ownership:
        // FUN_00916670
        if ( pLocal->getAIGroup() == senderIndex &&
             senderIndex != pService->getLocalPlayerIndex() ) {
            pPool->applyOwnershipTable( message );
        }
        return true;
    case NA_SpawnCredits: {
        const int32_t credits = message.readByte();
        gpAI->getSimBubble().setOnlineSpawnCredits( credits );
        OTDU_LOG_DEBUG( "credits=%d\n", credits );
        return true;
    }
    case NA_NetTest:
        onNetTestReceived( message );
        return true;
    default:
        OTDU_LOG_DEBUG(
            "Warning GameObjectDico::OnUnreliableAction unknown message\n" );
        return false;
    }
}

GameObject *GameObjectDico::findObject( const uint32_t id ) const {
    for ( GameObject *pObject = pFirstObject; pObject != nullptr;
          pObject = pObject->pNextDico ) {
        if ( pObject->objectID == id ) {
            return pObject;
        }
    }
    return nullptr;
}

void GameObjectDico::updateLocations( const float deltaTime,
                                      DrawList *pDebugDrawList ) {
    // FUN_0096c640
    if ( deltaTime <= 0.0f ) {
        return;
    }
    for ( GameObject *pObject = pFirstObject; pObject != nullptr;
          pObject = pObject->pNextDico ) {
        const CarState *pCar = ( pObject->getType() == 0 )
                                   ? static_cast<const CarState *>( pObject )
                                   : nullptr;
        const AiVehicle *pAI =
            ( pCar != nullptr )
                ? static_cast<const AiVehicle *>( pCar->getAIController() )
                : nullptr;
        if ( pAI != nullptr ) {
            const eAiVehicleCategory category = pAI->getCategory();
            const uint8_t locationType = pObject->worldLocation.LocationType;
            const bool bLocate =
                category == eAiVehicleCategory::AVC_CopDam ||
                ( category == eAiVehicleCategory::AVC_Network &&
                  ( locationType == ObjectWorldLocation::OWL_None ||
                    locationType == ObjectWorldLocation::OWL_OffRoad ) ) ||
                pAI->getInfos().bCrashed;
            if ( !bLocate ) {
                continue;
            }
        }
        locate( pObject, nullptr, pDebugDrawList );
    }
    tickNetTest();
    removeOverlapping();
}

static bool IsRemovableOnOverlap( const AiVehicle *pVehicle ) {
    if ( pVehicle == nullptr || !pVehicle->isRemovable() ) {
        return false;
    }
    const AiVehLocomotion *pLoco = pVehicle->getLocomotion();
    return pLoco != nullptr && !pLoco->isPhysicsDriven();
}

void GameObjectDico::removeOverlapping() {
    // FUN_0096c3f0
    for ( GameObject *pObject = pFirstObject; pObject != nullptr;
          pObject = pObject->pNextDico ) {
        Matrix4x4f_t box;
        pObject->retrieveBoundingBox( box );
        if ( pObject->getType() != 0 || !IsLocallyOwned( pObject ) ) {
            continue;
        }
        for ( GameObject *pOther = pObject->pNextDico; pOther != nullptr;
              pOther = pOther->pNextDico ) {
            Matrix4x4f_t otherBox;
            pOther->retrieveBoundingBox( otherBox );
            if ( !TestOrientedBoxesOverlap( box, otherBox ) ) {
                continue;
            }
            if ( gbPauseOnOverlap ) {
                if ( gpTimer->PreviousGameSpeed != gpTimer->GameSpeed &&
                     gpTimer->GameSpeed != 0.0f ) {
                    gpTimer->PreviousGameSpeed = gpTimer->GameSpeed;
                }
                gpTimer->GameSpeed = 0.0f;
                break;
            }

            AiVehicle *pVehicle = static_cast<AiVehicle *>(
                static_cast<CarState *>( pObject )->getAIController() );
            AiVehicle *pOtherVehicle =
                ( pOther->getType() == 0 )
                    ? static_cast<AiVehicle *>(
                          static_cast<CarState *>( pOther )->getAIController() )
                    : nullptr;
            const bool bRemovable = IsRemovableOnOverlap( pVehicle );
            const bool bOtherRemovable = IsRemovableOnOverlap( pOtherVehicle );
            if ( !bRemovable && !bOtherRemovable ) {
                break;
            }
            AiVehicle *pVictim = pOtherVehicle;
            if ( bRemovable &&
                 ( !bOtherRemovable || pOtherVehicle->getInfos().Visibility >
                                           pVehicle->getInfos().Visibility ) ) {
                pVictim = pVehicle;
            }
            gpAI->getAIPool()->removeVehicle(
                pVictim, "intersects another vehicle", true );
            break;
        }
    }
}

void GameObjectDico::locate( GameObject *pObject,
                             AiRoadMap::Road *pRoadHint,
                             DrawList *pDebugDrawList ) {
    // FUN_0096b9b0
    AiRoadMap &roadMap = gpAI->getRoadMap();
    if ( pRoadHint == nullptr && pObject->parentID != 0 ) {
        const GameObject *pParent = findObject( pObject->parentID );
        if ( pParent != nullptr && pParent->worldLocation.LocationType ==
                                       ObjectWorldLocation::OWL_Road ) {
            pRoadHint =
                roadMap.getRoad( pParent->worldLocation.LocationRoad.RoadID );
        }
    }

    auto fitsRoad = [pObject]( const AiRoadIt &candidate,
                               const Matrix4x4f_t &frame,
                               float &outDistanceSq ) {
        const Eigen::Vector4f position = pObject->getWorldPosition();
        const Eigen::Vector4f onRoad = frame.row( 3 ).transpose();
        outDistanceSq = ( onRoad - position ).squaredNorm();
        const float width = candidate.getEntity()->pProfile->OuterWidth +
                            pObject->getDimensions().x();
        return outDistanceSq <= width * width * 0.25f &&
               position.y() - onRoad.y() > kMaxDropBelowRoad;
    };

    AiRoadIt it;
    bool bFound = false;
    if ( pRoadHint != nullptr ) {
        Matrix4x4f_t frame;
        ProjectOnRoadShape( pObject->getWorldMatrix(), it, &frame, false,
                            pRoadHint->getShape() );
        float distanceSq = 0.0f;
        if ( !std::isnan( it.T ) && fitsRoad( it, frame, distanceSq ) ) {
            bFound = true;
        }
    }

    AiPool *pPool = gpAI->getAIPool();
    if ( !bFound ) {
        float bestDistanceSq = -1.0f;
        for ( int32_t s = 0; s < AiPool::kNumRoadShapes; s++ ) {
            const AiRoadShape &shape = pPool->getShape( s );
            if ( shape.LastUse == 0 ) {
                continue;
            }
            for ( const AiRoadBuckets::PhantomNode *pNode = shape.pFirstPhantom;
                  pNode != nullptr; pNode = pNode->pNext ) {
                if ( pNode->pObject != nullptr &&
                     pNode->pObject->getID() != pObject->getID() ) {
                    continue;
                }

                AiRoadMap::Road *pRoad =
                    roadMap.getRoad( static_cast<uint32_t>( pNode->RoadID ) );
                AiRoadShape *pRoadShape =
                    ( pRoad != nullptr && pRoad->pDetail != nullptr )
                        ? pRoad->getShape()
                        : nullptr;
                if ( pRoadShape == nullptr ) {
                    continue;
                }
                AiRoadIt candidate;
                Matrix4x4f_t frame;
                ProjectOnRoadShape( pObject->getWorldMatrix(), candidate,
                                    &frame, false, pRoadShape );
                if ( !( 0.0f < candidate.T && candidate.T < 1.0f ) ) {
                    continue;
                }
                float distanceSq = 0.0f;
                if ( !fitsRoad( candidate, frame, distanceSq ) ) {
                    continue;
                }
                bFound = true;
                if ( bestDistanceSq < 0.0f || distanceSq < bestDistanceSq ) {
                    bestDistanceSq = distanceSq;
                    it = candidate;
                }
            }
        }
    }

    if ( bFound ) {
        pObject->setRoadLocation( it, pDebugDrawList );
        return;
    }

    const Eigen::Vector4f position = pObject->getWorldPosition();
    bool bNearJunction = false;
    for ( int32_t s = 0; s < AiPool::kNumRoadShapes; s++ ) {
        const AiRoadShape &shape = pPool->getShape( s );
        if ( shape.LastUse == 0 ) {
            continue;
        }
        for ( const AiRoadMap::Junction *pJunction :
              { shape.pRoad->pJunctionEnd, shape.pRoad->pJunctionBegin } ) {
            if ( pJunction == nullptr ||
                 !( ( pJunction->Position.toVector4() - position )
                        .squaredNorm() < kJunctionSearchRadiusSq ) ) {
                continue;
            }
            if ( position.y() - pJunction->Position.Y > kMaxDropBelowRoad &&
                 pJunction->containsPoint(
                     Eigen::Vector2f( position.x(), position.z() ) ) ) {
                pObject->setJunctionLocation( pObject->getWorldMatrix(),
                                              pJunction );
                return;
            }
            float distance = 0.0f;
            if ( pJunction->findClosestOutlinePoint( position,
                                                     kJunctionOutlineDistance,
                                                     &distance, nullptr ) ) {
                bNearJunction = true;
            }
        }
    }

    gpAI->getRoadBuckets().removeObject( pObject );
    pObject->worldLocation.LocationType = ObjectWorldLocation::OWL_OffRoad;
    pObject->worldLocation.bNearJunction = bNearJunction ? 1 : 0;
    gpAI->getRoadBuckets().insertObject( pObject );
}
