#include "shared.h"
#include <chrono>
#include "ai_pool.h"
#include "switch_dbg.h"
#include "core/frame_hitch_tracker.h"
#include "switch/spawn_profiler.h"
#include "ai/ai_debug_draw.h"

#include "ai/ai_bot_manager.h"
#include "ai/ai_config.h"
#include "ai/ai_cop_manager.h"
#include "ai/ai_road_buckets.h"
#include "ai/ai_sim_bubble.h"
#include "ai/gs_ai.h"
#include "ai/ai_road_map.h"
#include "player_data/gs_playerdata.h"
#include "ai/ai_veh_nav_opponent.h"
#include "ai/ai_road_query.h"
#include "core/arg_parser.h"
#include "core/maths_helper.h"
#include "database/gs_database.h"
#include "game/game_object.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/vehicle/bank_vehicle.h"
#include "game/vehicle/car_state.h"
#include "game/vehicle/gs_car_display.h"
#include "game/vehicle/gs_car_state.h"
#include "audio/vehicle/gs_vehicle_sound.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "render/camera/camera_game.h"
#include "render/camera/gs_camera.h"
#include "world/gs_world.h"
#include "gs_timer.h"
#include "online/p2p_game_service.h"

static constexpr float kMinSpawnDistanceSq = 2500.0f; // DAT_00faa9d8
static constexpr float kMaxPhysicsOriginDistanceSq =
    63999900.0f;                                           // DAT_00f41cac
static constexpr float kCopPhysicsDistanceSq = 160000.0f;  // DAT_00f41ca8
static constexpr float kCopKinematicDistanceSq = 90000.0f; // DAT_00f41ca4
static constexpr int32_t kFallbackCarID = 999;
static constexpr int32_t kFallbackBikeID = 666;
static constexpr int32_t kFallbackCarPhysicsID = 223;
static constexpr int32_t kFallbackBikePhysicsID = 1502;

// Disable AI traffic
static bool gbDisableAITraffic = false;
static CmdLineArg CmdLineArgNoTraffic( "notraffic", []( const char *pArg ) {
    gbDisableAITraffic = true;
} );

bool AiVehicleList::contains( const AiVehicle *pVehicle ) const {
    for ( int32_t i = 0; i < Count; i++ ) {
        if ( Items[i] == pVehicle ) {
            return true;
        }
    }
    return false;
}

void AiVehicleList::add( AiVehicle *pVehicle ) {
    // FUN_0040bd80
    if ( Count < kCapacity && !contains( pVehicle ) ) {
        Items[Count++] = pVehicle;
    }
}

void AiVehicleList::remove( AiVehicle *pVehicle ) {
    // FUN_0040bdc0
    for ( int32_t i = 0; i < Count; i++ ) {
        if ( Items[i] != pVehicle ) {
            continue;
        }
        for ( int32_t j = i + 1; j < Count; j++ ) {
            Items[j - 1] = Items[j];
        }
        Count--;
        Items[Count] = nullptr;
        return;
    }
}

void AiVehicleList::clear() {
    Items.fill( nullptr );
    Count = 0;
}

void AiLODSorter::clear() {
    for ( Node &node : Nodes ) {
        node.pNext = nullptr;
    }
    pHead = nullptr;
    Count = 0;
}

void AiLODSorter::insert( AiVehicle *pVehicle ) {
    // FUN_009200b0
    if ( Count >= kCapacity ) {
        return;
    }

    Node &node = Nodes[Count];
    node.pVehicle = pVehicle;
    Eigen::Vector4f delta =
        pVehicle->getInfos().GroundMatrix.row( 3 ) - Reference.row( 3 );
    delta.y() = 0.0f;
    node.DistanceSq = delta.squaredNorm();
    node.pNext = nullptr;

    Node *pPrevious = nullptr;
    for ( Node *pIt = pHead;
          pIt != nullptr && node.DistanceSq > pIt->DistanceSq;
          pIt = pIt->pNext ) {
        pPrevious = pIt;
    }
    if ( pPrevious != nullptr ) {
        node.pNext = pPrevious->pNext;
        pPrevious->pNext = &node;
    } else {
        node.pNext = pHead;
        pHead = &node;
    }
    Count++;
}

AiPool::AiPool()
    : traffic( &random ),
      trafficScale( 1.0f ),
      field_0x7c( true ),
      bIgnoreZoneDensity( false ),
      policeScale( 0.0f ),
      bForceDensity( false ),
      field_0x85( true ),
      random(),
      removalQueue(),
      numRemovals( 0 ),
      removalReasons{},
      pUsedVehicles(),
      pFreeVehicles(),
      numUsedVehicles( 0 ),
      bVehicleUsed(),
      vehicles(),
      lists(),
      roadShapes(),
      spawnRequest(),
      opponentPickFrame( 0 ),
      nextOpponentIndex( -1 ),
      nextController1Index( -1 ),
      netSendCursor( 0 ),
      lastNetSendTime( 0.0f ) {
    // FUN_0091ead0
    random.setSeed( 0x3039 );
    removalQueue.fill( nullptr );
    pUsedVehicles.fill( nullptr );
    bVehicleUsed.fill( false );
    for ( int32_t i = 0; i < kMaxNumVehicles; i++ ) {
        pFreeVehicles[i] = &vehicles[i];
    }
}

void AiPool::initialize() {
    // FUN_0091db80
    traffic.initialize();
    for ( int32_t i = 0; i < kMaxNumVehicles; i++ ) {
        vehicles[i].setCarStateIndex(
            static_cast<int32_t>( kFirstCarStateSlot ) + i );
        vehicles[i].setRandomSeed( random.getRandomUint32() );
    }
}

void AiPool::terminate() {
    // FUN_0091fbc0
    traffic.terminate();
    removeAllVehicles( true );
}

AiRoadShape *AiPool::getUnusedShape() {
    // FUN_0091e170
    int32_t leastRecentIndex = 0;
    int32_t leastRecentUse = static_cast<int32_t>( roadShapes[0].LastUse );
    for ( int32_t i = 1; i < kNumRoadShapes; i++ ) {
        const int32_t lastUse = static_cast<int32_t>( roadShapes[i].LastUse );
        if ( lastUse < leastRecentUse ) {
            leastRecentUse = lastUse;
            leastRecentIndex = i;
        }
    }

    AiRoadShape *pShape = &roadShapes[leastRecentIndex];
    if ( leastRecentUse != 0 ) {
        pShape->clear();
    }
    return pShape;
}

AiVehicle *AiPool::allocVehicleSlot() {
    // FUN_0040ba60
    if ( kMaxNumVehicles - numUsedVehicles <= 0 ) {
        return nullptr;
    }
    const int32_t freeIndex = kMaxNumVehicles - 1 - numUsedVehicles;
    AiVehicle *pVehicle = pFreeVehicles[freeIndex];
    pFreeVehicles[freeIndex] = nullptr;
    pUsedVehicles[numUsedVehicles] = pVehicle;
    bVehicleUsed[pVehicle - vehicles.data()] = true;
    numUsedVehicles++;
    return pVehicle;
}

void AiPool::releaseVehicleSlot( AiVehicle *pVehicle ) {
    // FUN_0040b810
    const ptrdiff_t index = pVehicle - vehicles.data();
    if ( index < 0 || index >= kMaxNumVehicles ) {
        return;
    }
    for ( int32_t i = 0; i < numUsedVehicles; i++ ) {
        if ( pUsedVehicles[i] != pVehicle ) {
            continue;
        }
        pFreeVehicles[kMaxNumVehicles - numUsedVehicles] = pVehicle;
        for ( int32_t j = i + 1; j < numUsedVehicles; j++ ) {
            pUsedVehicles[j - 1] = pUsedVehicles[j];
        }
        pUsedVehicles[numUsedVehicles - 1] = nullptr;
        bVehicleUsed[index] = false;
        numUsedVehicles--;
        return;
    }
}

void AiPool::addToSubLists( AiVehicle *pVehicle ) {
    // FUN_00915d80
    const int32_t category = static_cast<int32_t>( pVehicle->getCategory() );
    if ( category >= 0 && category < 9 ) {
        lists[AVL_FirstCategory + category].add( pVehicle );
    }
    const int32_t behaviour = pVehicle->getBehaviourType();
    if ( behaviour >= 0 && behaviour < 5 ) {
        lists[AVL_FirstBehaviour + behaviour].add( pVehicle );
    }
    const int32_t controller = pVehicle->getControllerType();
    if ( controller >= 0 && controller < 9 ) {
        lists[AVL_FirstController + controller].add( pVehicle );
    }
    const int32_t navigation = pVehicle->getNavigationType();
    if ( navigation >= 0 && navigation < 4 ) {
        lists[AVL_FirstNavigation + navigation].add( pVehicle );
    }
    const int32_t locomotion = pVehicle->getLocomotionType();
    if ( locomotion >= 0 && locomotion < 3 ) {
        lists[AVL_FirstLocomotion + locomotion].add( pVehicle );
    }
    lists[( pVehicle->getTemplate() != nullptr ) ? AVL_WithTemplate
                                                 : AVL_WithoutTemplate]
        .add( pVehicle );
    if ( pVehicle->getCategory() == eAiVehicleCategory::AVC_Traffic &&
         pVehicle->getCarState() != nullptr ) {
        lists[IsLocallyOwned( pVehicle->getCarState() ) ? AVL_LocalTraffic
                                                        : AVL_DistantTraffic]
            .add( pVehicle );
    }
}

void AiPool::addVehicle( AiVehicle *pVehicle ) {
    // FUN_00915e60
    lists[AVL_All].add( pVehicle );
    addToSubLists( pVehicle );
}

void AiPool::removeFromLists( AiVehicle *pVehicle ) {
    // FUN_009159b0
    for ( AiVehicleList &list : lists ) {
        list.remove( pVehicle );
    }
}

CarState *AiPool::installVehicle( AiPoolTraffic::Template *pTemplate,
                                  AiVehicle *pVehicle,
                                  const bool bLinkAiToCarState,
                                  const Matrix4x4f_t &physicsSpawnMatrix ) {
    // FUN_0091d0f0
    VehicleBaseResources *pResource = pTemplate->pResource;
    if ( pResource == nullptr ) {
        return nullptr;
    }

    CarState *pCarState = nullptr;
    const int32_t slot = pVehicle->getCarStateIndex();
    if ( slot == -1 ) {
        for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
            if ( !gpCarState->isCarStateUsed( static_cast<int32_t>( i ) ) ) {
                pCarState = &gpCarState->grabCarState( i );
                break;
            }
        }
        if ( pCarState == nullptr ) {
            return nullptr;
        }
    } else {
        pCarState = &gpCarState->grabCarState( static_cast<uint32_t>( slot ) );
    }

    CarState &carState = *pCarState;
    carState.reset();
    carState.owner = CarState::eOwner::CSO_Traffic;
    carState.simulationType = CarState::eSimulationType::CSST_Local;
    carState.bUseShowcaseControl = false;
    carState.carID = pResource->CarID;
    carState.tireID = pResource->TireID;
    carState.rimID = pResource->RimID;
    carState.body.BackOnTrackState = 0;
    carState.body.resetBackOnTrack();

    DBEntryCarPhysicsData *pCarData =
        gpDatabase->getCarDBEntry( pResource->CarID );
    if ( pCarData == nullptr ) {
        pCarData = gpDatabase->getCarDBEntry( kFallbackCarID );
    } else if ( ( pCarData->BitField & 1 ) == 0 || pCarData->Brand == nullptr ||
                ( pCarData->Brand->Flags & 1 ) == 0 ) {
        const char *pBikeCategory =
            gpDatabase->getStringByHashcode( 1, kBikeCategoryHashcode );
        const bool bBike = ( pBikeCategory == pCarData->Category.pAsString );
        pCarData = gpDatabase->getCarDBEntry( bBike ? kFallbackBikeID
                                                    : kFallbackCarID );
    }
    const DBEntryAftermarketPack *pPack =
        gpDatabase->getAftermarketPack( pResource->PackHashcode );

    HitchTrace( "spawn.display.begin", uint32_t( carState.carID ) );
#if defined( OTDU_SWITCH )
    const auto instStartTime = std::chrono::steady_clock::now();
    SPAWN_PROFILE_BEGIN( carState.carID );
#endif
    VehicleTraffic *pDisplay =
        gpCarDisplay->instantiateTraffic( &carState, &pResource->Exterior );
#if defined( OTDU_SWITCH )
    const auto instDisplayEnd = std::chrono::steady_clock::now();
#endif
    HitchTrace( "spawn.display.end" );
    HitchTrace( "spawn.physics.begin" );

    PhysicsVehicle *pPhysics = nullptr;
    if ( pResource->bUseGamePhysics != 0 && gpPhysics != nullptr ) {
        DBEntryCarPhysicsData *pPhysicsData = pCarData;
        if ( carState.carID == kFallbackCarID ) {
            pPhysicsData = gpDatabase->getCarDBEntry( kFallbackCarPhysicsID );
            pPack = nullptr;
        } else if ( carState.carID == kFallbackBikeID ) {
            pPhysicsData = gpDatabase->getCarDBEntry( kFallbackBikePhysicsID );
            pPack = nullptr;
        }

        BankVehicle *pBank = pResource->Exterior.pBankInstance;
        PhysFactory *pFactory =
            ( pBank != nullptr ) ? pBank->getPhysFactory() : nullptr;
        const void *pTorqueBinary =
            ( pBank != nullptr ) ? pBank->getTorqueBinary() : nullptr;
        if ( pPhysicsData != nullptr ) {
            pPhysics = gpPhysics->createVehicle( pFactory, physicsSpawnMatrix,
                                                 *pPhysicsData, pTorqueBinary,
                                                 pPack, true, false );
        }
        if ( pPhysics != nullptr ) {
            PhysicsLock lock;
            pPhysics->pauseSimulation();
        }
    }

    HitchTrace( "spawn.physics.end" );
    HitchTrace( "spawn.sound.begin" );
    VehicleSoundInstance *pSound = nullptr;
    if ( pResource->bSoundResource && gpVehicleSound != nullptr ) {
        pSound = gpVehicleSound->createInstance( &carState );
    }
    HitchTrace( "spawn.sound.end" );
#if defined( OTDU_SWITCH )
    {
        const auto instEnd = std::chrono::steady_clock::now();
        const double displayMs =
            std::chrono::duration<double, std::milli>(
                instDisplayEnd - instStartTime )
                .count();
        const double totalMs =
            std::chrono::duration<double, std::milli>(
                instEnd - instStartTime )
                .count();
        SPAWN_PROFILE_COMPLETE(
            static_cast<uint64_t>( displayMs * 1000.0 ),
            static_cast<uint64_t>( totalMs * 1000.0 ) );
        if ( totalMs >= 5.0 ) {
            SwDbg( "Spawn installVehicle car=%d: total %.1f ms (display "
                   "%.1f ms, physics+sound %.1f ms)\n",
                   carState.carID, totalMs, displayMs,
                   totalMs - displayMs );
        }
    }
#endif

    carState.pVehicleBase = pDisplay;
    carState.bIsIndoor = false;
    carState.pVehicleSound = pSound;
    carState.setPhysicsVehicle( pPhysics );
    carState.pResource = pResource;
    pResource->RefCount++;
    carState.field_0x39cc = bLinkAiToCarState ? pVehicle : nullptr;

    pVehicle->setTemplate( pTemplate );
    pVehicle->setCarState( &carState );
    pVehicle->getSignals().pCarState = &carState;
    pVehicle->getSignals().reset();
    pTemplate->NumTotalUsed++;
    pTemplate->NumUsed++;
    return &carState;
}

void AiPool::releaseTemplateCar( AiVehicle *pVehicle ) {
    // FUN_0091ce10
    if ( pVehicle->getCarState() != nullptr ) {
        gpCarState->releaseCarState( pVehicle->getCarState(), true );
        pVehicle->detachCarState();
    }
    pVehicle->setTemplate( nullptr );
}

int32_t AiPool::getMaxTraffic() const {
    // FUN_0091db20
    if ( gbDisableAITraffic ) {
        return 0;
    }
    if ( !field_0x7c ) {
        return 0;
    }
    const int32_t count = static_cast<int32_t>(
        static_cast<float>( gAIConfig.MaxNumTrafficVehicle ) * trafficScale +
        0.5f );
    if ( count < 0 ) {
        return 0;
    }
    return std::min( count, gAIConfig.MaxNumTrafficVehicle );
}

int32_t AiPool::getMaxPolice() const {
    // FUN_0091dad0
    if ( !field_0x85 || gpAI->isOnlineSession() ) {
        return 0;
    }
    const int32_t count = static_cast<int32_t>(
        static_cast<float>( gAIConfig.MaxNumPoliceVehicle ) * policeScale +
        0.5f );
    if ( count < 0 ) {
        return 0;
    }
    return std::min( count, gAIConfig.MaxNumPoliceVehicle );
}

bool AiPool::spawnTrafficOnRoad( const AiRoadIt &candidate,
                                 const bool bPolice ) {
    // FUN_0091e880
    AiRoadIt roadIt = candidate;
    AiRoadMap::Road *pRoad = roadIt.pRoad;
    if ( pRoad->MinLeftLane == 0 ) {
        roadIt.setWay( true );
    } else if ( pRoad->MinRightLane == 0 || pRoad->pJunctionEnd == nullptr ||
                pRoad->pJunctionEnd->NumNeighbors < 2 ) {
        roadIt.setWay( false );
    } else if ( pRoad->pJunctionBegin == nullptr ||
                pRoad->pJunctionBegin->NumNeighbors < 2 ) {
        roadIt.setWay( true );
    }

    const AiRoadMap::Entity *pEntity = roadIt.getEntity();
    const int32_t numLanes =
        roadIt.bWay ? pEntity->NumRightLanes : pEntity->NumLeftLanes;
    int32_t lane = static_cast<int32_t>(
        RandomBelow( random, static_cast<uint32_t>( numLanes ) ) );
    lane = std::max( lane, 0 );
    lane = std::min( lane, numLanes - 1 );

    Matrix4x4f_t frame;
    if ( !roadIt.computeFrame( frame, lane ) ) {
        return false;
    }
    pRoad->getShape();

    AiRoadBuckets::Bucket *pBucket =
        gpAI->getRoadBuckets().getRoadBucket( pRoad->ID );
    if ( pBucket != nullptr ) {
        for ( GameObject *pObject = pBucket->pFirstObject; pObject != nullptr;
              pObject = pObject->getNextInBucket() ) {
            const Eigen::Vector4f delta =
                frame.row( 3 ).transpose() - pObject->getWorldPosition();
            if ( delta.squaredNorm() < kMinSpawnDistanceSq ) {
                return false;
            }
        }
    }
    return requestTraffic( frame, roadIt, lane, bPolice );
}

bool AiPool::requestTraffic( const Matrix4x4f_t &frame,
                             const AiRoadIt &roadIt,
                             const int32_t lane,
                             const bool bPolice ) {
    // FUN_0091ddc0
    if ( !spawnRequest.isIdle() ) {
        return false;
    }
    const int32_t numParked =
        lists[AVL_FirstCategory +
              static_cast<int32_t>( eAiVehicleCategory::AVC_Parked )]
            .Count;
    if ( lists[AVL_WithTemplate].Count - numParked >=
         gAIConfig.MaxNumTrafficVehicle ) {
        return false;
    }

    AiVehicle *pVehicle = allocVehicleSlot();
    if ( pVehicle == nullptr ) {
        return false;
    }
    spawnRequest.fillTraffic( pVehicle, frame, roadIt, lane, bPolice );
    return true;
}

bool AiPool::requestNetworkCar( edStore &message,
                                const float latency,
                                const bool bSpawnMessage,
                                P2PPlayer *pOwner,
                                const uint32_t netID ) {
    // FUN_0091dd70
    if ( !spawnRequest.isIdle() ) {
        return false;
    }
    AiVehicle *pVehicle = allocVehicleSlot();
    if ( pVehicle == nullptr ) {
        return false;
    }
    spawnRequest.fillNetwork( pVehicle, message, latency, bSpawnMessage, pOwner,
                              netID );
    return true;
}

void AiPool::queueRemoval( AiVehicle *pVehicle, const char *pReason ) {
    // FUN_0091d980
    for ( int32_t i = 0; i < numRemovals; i++ ) {
        if ( removalQueue[i < kMaxNumRemovals ? i : 0] == pVehicle ) {
            return;
        }
    }
    const int32_t index = ( numRemovals < kMaxNumRemovals ) ? numRemovals : 0;
    strncpy( removalReasons[index], pReason, AiVehicle::kRemovalReasonLength );
    removalReasons[index][AiVehicle::kRemovalReasonLength - 1] = '\0';
    removalQueue[index] = pVehicle;
    numRemovals++;
}

bool AiPool::togglePlayerAutopilot( const bool bOpponent ) {
    // FUN_0091f0b0
    CarState *pCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pCar == nullptr ||
         pCar->getSimulationType() != CarState::eSimulationType::CSST_Local ||
         pCar->getOwner() != CarState::eOwner::CSO_LocalPlayer ) {
        return false;
    }

    AiVehicle *pVehicle = static_cast<AiVehicle *>( pCar->getAIController() );
    if ( pVehicle != nullptr ) {
        pVehicle->setPlayerCar( false );
        removeFromLists( pVehicle );
        pVehicle->release();
        pVehicle->getSignals().reset();
        pVehicle->getSignals().pCarState = nullptr;
        pVehicle->getSignals().reset();
        releaseVehicleSlot( pVehicle );
        pCar->setAIController( nullptr );

        gpPlayerData->applyDrivingOptions();
        gpCamera->setDrivingOptions( gpPlayerData->getCameraShake(),
                                     gpPlayerData->getRadialBlurIntensity() );
        PhysicsVehicle *pPhysics = pCar->getPhysicsVehicle();
        pPhysics->setDrivingControl( gpPhysics ); // +0x4388
        pPhysics->setDrivingControlArgument(
            gpPhysics->getVehicleSlotIndex( pPhysics ) );
        gpPhysics->setPhase( 1 );
        pPhysics->setAIDriven( false ); // +0xd34
        pPhysics->setVirtualFlag( false );
        pPhysics->setAutoReverseAllowed( true ); // +0x335
        {
            PhysicsLock lock;
            pPhysics->setPostponedPause( 2 );
        }
        gpCarState->setPoliceStateJob(
            pCar, &gpScenaric->getLocalPlayer().getInfringementCheck() );
        return false;
    }

    pVehicle = allocVehicleSlot();
    if ( pVehicle == nullptr ) {
        return false;
    }
    addVehicle( pVehicle );
    if ( PhysicsVehicle *pPhysics = pCar->getPhysicsVehicle();
         pPhysics != nullptr ) {
        pPhysics->applyAIDrivingOptions();
    }
    pCar->setAIController( pVehicle );

    CarBodyState *pBody = pCar->getBody();
    AiRoadMap &roadMap = gpAI->getRoadMap();
    AiRoadMap::Road *pRoad =
        ( pBody->ActiveRoadID != 0 )
            ? roadMap.getRoad( uint32_t( pBody->ActiveRoadID ) )
            : roadMap.findNearestRoad( pBody->WorldMatrix.row( 3 ).transpose(),
                                       true );
    AiRoadIt location;
    ProjectOnRoadShape( pBody->WorldMatrix, location, nullptr, false,
                        pRoad->getShape() );

    Eigen::Vector4f side = location.computeSideDirection();
    Eigen::Vector4f offset = location.computeOffsetPosition( 0.0f, 0.0f ) -
                             pBody->WorldMatrix.row( 3 ).transpose();
    side.w() = 0.0f;
    offset.w() = 0.0f;
    side.normalize();
    const AiRoadProfile *pProfile = location.getEntity()->pProfile;
    const float widthRatio = std::clamp(
        side.dot( offset ) / ( pProfile->InnerWidth * 0.5f ), -1.0f, 1.0f );
    const int32_t lane =
        pProfile->computeLaneFromWidthRatio( location.bWay, widthRatio );

    if ( bOpponent ) {
        // FUN_009288f0
        pVehicle->initialize( eAiVehicleCategory::AVC_Opponent, pCar, location,
                              lane, AiVehicle::kBehaviourNone, 7, 1, 1, true );
    } else {
        // FUN_00928930
        pVehicle->initialize( eAiVehicleCategory::AVC_Autopilot, pCar, location,
                              lane, AiVehicle::kBehaviourNone, 8, 1, 1, true );
    }
    pVehicle->getDPC().DPCPattern.bRespectWay = gAIConfig.bNavOppRespectLane;
    pVehicle->getSignals().bHeadlightActivated = false; // +0x200
    pVehicle->setRemovable( false );                    // +0x22e4
    pVehicle->setPlayerCar( true );                     // +0x22f2
    if ( pVehicle->getNavigationType() == 1 ) {
        pVehicle->getOpponentNavigation().requestState(
            AiVehNavOpponent::NS_LineEnded );
    }
    return true;
}

void AiPool::updateArrestedCar( const eArrestStep step, CarState *pCar ) {
    // FUN_0091ebe0
    static constexpr int32_t kArrestControllerType = 6;

    switch ( step ) {
    case AS_TakeOver: {
        pCar->setAILockFlags( CarState::kAILockArrest );
        AiVehicle *pVehicle = allocVehicleSlot();
        if ( pVehicle == nullptr ) {
            return;
        }
        addVehicle( pVehicle );
        PhysicsVehicle *pPhysics = pCar->getPhysicsVehicle();
        pPhysics->setDrivingControl( nullptr ); // +0x4388
        pPhysics->setDrivingControlArgument( 0 );
        pPhysics->setSteerControlUsed( false ); // +0x550
        pCar->setAIController( pVehicle );
        const Matrix4x4f_t startFrame = pCar->getBody()->OffsetedWorldMatrix;
        pVehicle->initializeOpponent( pCar, startFrame, kArrestControllerType,
                                      AiRoadIt() );
        {
            // Postponed velocity request
            PhysicsLock lock;
            pPhysics->setVelocity( Eigen::Vector3f::Zero(), true, 0 );
        }
        pVehicle->setRemovable( false );
        pCar->getPoliceState().setArrested( true );
        pVehicle->getLocomotion()->setManualInputs( 0.0f, 0.0f, 1.0f, 0.0f,
                                                    0.0f );

        AiVehicleList &cops =
            lists[AVL_FirstCategory +
                  static_cast<int32_t>( eAiVehicleCategory::AVC_Cop )];
        for ( int32_t i = 0; i < cops.Count; i++ ) {
            AiVehBhvPolice &police = cops.Items[i]->getPoliceBehaviour();
            if ( police.getTarget() == pCar ) {
                police.requestState( AiVehBhvPolice::PS_Patrol );
            }
        }
        gpAI->getCopManager().startArrestFade();
        pCar->getPoliceState().setPlayingArrestCinematic( true );
        return;
    }
    case AS_ReleaseAI: {
        AiVehicle *pVehicle =
            static_cast<AiVehicle *>( pCar->getAIController() );
        if ( pVehicle == nullptr ) {
            return;
        }
        removeFromLists( pVehicle );
        pVehicle->release();
        pVehicle->detachCarState();
        releaseVehicleSlot( pVehicle );
        pCar->setAIController( nullptr );
        return;
    }
    case AS_RestoreControl: {
        pCar->getPoliceState().setArrested( false );
        PhysicsVehicle *pPhysics = pCar->getPhysicsVehicle();
        if ( pPhysics != nullptr ) {
            gpPlayerData->applyDrivingOptions();
            pPhysics->setDrivingControl( gpPhysics ); // +0x4388
            pPhysics->setDrivingControlArgument(
                gpPhysics->getVehicleSlotIndex( pPhysics ) );
            gpPhysics->setPhase( 1 );
            pPhysics->setVirtualFlag( false ); // +0xdd4
            {
                PhysicsLock lock;
                pPhysics->setPostponedPause( 2 );
            }
            pCar->getPoliceState().setAfterCaptureGraceTime(
                gAIConfig.InfACGraceDelay + gpTimer->GameTotalTime );
        }
        pCar->clearAILockFlags( CarState::kAILockArrest );
        return;
    }
    default:
        return;
    }
}

void AiPool::removeVehicle( AiVehicle *pVehicle,
                            const char *pReason,
                            const bool bReleaseCar ) {
    // FUN_0091ee60
    OTDU_LOG_DEBUG( "AI vehicle removed: %s\n", pReason );
    CarState *pCarState = pVehicle->getCarState();
    if ( pCarState == nullptr ) {
        removeFromLists( pVehicle );
        pVehicle->release();
        if ( bReleaseCar && pVehicle->getTemplate() != nullptr ) {
            releaseTemplateCar( pVehicle );
        }
        return;
    }

    RecordRemovedAiVehicle( pVehicle, pReason );
    if ( IsLocallyOwned( pCarState ) && gpCP2PGameService != nullptr &&
         gpCP2PGameService->getLocalPlayer() != nullptr ) {
        if ( pVehicle->getCategory() == eAiVehicleCategory::AVC_Traffic ) {
            gpAI->getSimBubble().refundOnlineSpawnCredit();
        }
        edStore &message = gGameObjectDico.beginNetMessage();
        message.writeInteger( int32_t( pCarState->getNetID() ) );
        message.writeByte( GameObjectDico::NA_DeleteAI );
        gGameObjectDico.sendNetMessage( nullptr );
    }

    removeFromLists( pVehicle );
    pVehicle->release();
    pCarState->setAIController( nullptr );
    if ( bReleaseCar ) {
        if ( pVehicle->getTemplate() != nullptr ) {
            releaseTemplateCar( pVehicle );
        } else if ( pVehicle->getCategory() == eAiVehicleCategory::AVC_Bot ) {
            VehicleBaseResources *pResource = pCarState->getResource();
            gpCarState->releaseCarState( pCarState, true );
            if ( pResource != nullptr ) {
                pResource->unload();
                gpCarState->releaseResourceEntry( pResource );
            }
        }
    }
    pVehicle->detachCarState();
    releaseVehicleSlot( pVehicle );
}

void AiPool::removeVehiclesWithCar( const int32_t carID ) {
    // FUN_0091f940
    spawnRequest.flush();
    for ( int32_t i = lists[AVL_All].Count - 1; i >= 0; i-- ) {
        AiVehicle *pVehicle = lists[AVL_All].Items[i];
        if ( pVehicle != nullptr && pVehicle->getTemplate() != nullptr &&
             pVehicle->getTemplate()->IDCar == carID ) {
            removeVehicle( pVehicle, "model rsc removed", true );
        }
    }
}

void AiPool::removeAllVehicles( const bool bResetPool ) {
    // FUN_0091f9e0
    spawnRequest.flush();
    while ( lists[AVL_All].Count > 0 ) {
        removeVehicle( lists[AVL_All].Items[0], "all AI removed", true );
    }
    numRemovals = 0;
    if ( bResetPool ) {
        traffic.unloadAll();
    }
}

void AiPool::removeCategory( const eAiVehicleCategory category,
                             const char *pReason ) {
    AiVehicleList &list =
        lists[AVL_FirstCategory + static_cast<int32_t>( category )];
    while ( list.Count > 0 ) {
        AiVehicle *pVehicle = list.Items[0];
        if ( pVehicle == nullptr ) {
            break;
        }
        pVehicle->setRemovable( true );
        removeVehicle( pVehicle, pReason, true );
    }
}

void AiPool::removeBots() {
    // FUN_0091f5f0
    removeCategory( eAiVehicleCategory::AVC_Bot, "bots disabled" );
}

void AiPool::removeCops() {
    // FUN_0091f630
    removeCategory( eAiVehicleCategory::AVC_Cop, "cops disabled" );
    removeCategory( eAiVehicleCategory::AVC_CopDam, "cop dams disabled" );
}

void AiPool::removeParkedVehicles() {
    // FUN_0091f6b0
    removeCategory( eAiVehicleCategory::AVC_Parked, "parked disabled" );
}

void AiPool::removeOpponents() {
    // FUN_0091f6f0
    removeCategory( eAiVehicleCategory::AVC_Opponent, "opponent disabled" );
}

void AiPool::removeTraffic() {
    // FUN_0091f730
    std::array<AiVehicle *, kMaxNumRemovals> kept = {};
    int32_t numKept = 0;
    for ( int32_t i = 0; i < numRemovals; i++ ) {
        AiVehicle *pVehicle = removalQueue[i < kMaxNumRemovals ? i : 0];
        if ( pVehicle != nullptr &&
             pVehicle->getCategory() != eAiVehicleCategory::AVC_Traffic ) {
            kept[numKept++] = pVehicle;
        }
    }
    removalQueue = kept;
    numRemovals = numKept; // sic: the reasons are not compacted

    AiVehicleList &traffic =
        lists[AVL_FirstCategory +
              static_cast<int32_t>( eAiVehicleCategory::AVC_Traffic )];
    while ( traffic.Count > 0 ) {
        removeVehicle( traffic.Items[0], "traffic removed", true );
    }
}

bool AiPool::wantsPhysics( AiVehicle *pVehicle,
                           const AiLODSorter &sorter,
                           const int32_t maxPhysics,
                           const float distanceSq,
                           int32_t &numPhysics ) const {
    // FUN_0091fef0
    CarState *pCarState = pVehicle->getCarState();
    if ( pCarState == nullptr ) {
        return false;
    }

    const Eigen::Vector4f position = pCarState->getWorldPosition();
    const Eigen::Vector4f localPosition =
        position - GSPhysics::GetShiftOrigin();
    if ( localPosition.head<3>().squaredNorm() > kMaxPhysicsOriginDistanceSq ) {
        return false;
    }
    if ( gpWorld == nullptr ||
         !gpWorld->isStreamedAround( &position, false, false ) ) {
        return false;
    }

    auto isInPhysicsRange = [&]() {
        return pVehicle->isPhysicsDriven()
                   ? distanceSq < kCopPhysicsDistanceSq
                   : distanceSq <= kCopKinematicDistanceSq;
    };

    switch ( pVehicle->getCategory() ) {
    case eAiVehicleCategory::AVC_Cop:
        return isInPhysicsRange();
    case eAiVehicleCategory::AVC_Opponent:
        if ( sorter.bNoOpponentPhysics ) {
            return false;
        }
        if ( pVehicle->getOpponentNavigation().getState() ==
                 AiVehNavOpponent::NS_Idle ||
             pVehicle->getOpponentNavigation().getState() ==
                 AiVehNavOpponent::NS_Grid ) {
            return true;
        }
        return isInPhysicsRange();
    case eAiVehicleCategory::AVC_Cinematic:
        return true;
    case eAiVehicleCategory::AVC_Traffic:
        if ( pVehicle->getInfos().bCrashed &&
             pVehicle->getInfos().Speed > 1.0f ) {
            return true;
        }
        [[fallthrough]];
    default:
        if ( sorter.PhysicsRadiusSq > distanceSq && numPhysics < maxPhysics ) {
            numPhysics++;
            return true;
        }
        return false;
    }
}

void AiPool::updateLOD( AiLODSorter &sorter ) {
    // FUN_00920310
    const float now = gpTimer->GameTotalTime;
    if ( sorter.LastLODTime >= 0.0f && now >= sorter.LastLODTime &&
         now - sorter.LastLODTime < gAIConfig.LODPeriod ) {
        return;
    }
    sorter.LastLODTime = now;

    int32_t numPhysics = 0;
    for ( AiLODSorter::Node *pNode = sorter.pHead; pNode != nullptr;
          pNode = pNode->pNext ) {
        AiVehicle *pVehicle = pNode->pVehicle;
        const bool bPhysics =
            wantsPhysics( pVehicle, sorter, gAIConfig.MaxNumPhysicsVehicle,
                          pNode->DistanceSq, numPhysics );
        if ( pVehicle->getLocomotion() != nullptr ) {
            pVehicle->getLocomotion()->setPhysicsActive( bPhysics, false );
        }

        if ( pVehicle->isRemovalPending() ) {
            // sic: retail removes as soon as Visibility <= 1
            if ( 1.0f >= pVehicle->getInfos().Visibility ||
                 ( pVehicle->getRemovalTime() > 0.0f &&
                   now >= pVehicle->getRemovalTime() ) ) {
                queueRemoval( pVehicle, pVehicle->getRemovalReason() );
            }
        } else if ( pVehicle->getCategory() ==
                        eAiVehicleCategory::AVC_Traffic &&
                    IsLocallyOwned( pVehicle->getCarState() ) &&
                    pVehicle->isRemovable() &&
                    pNode->DistanceSq >= sorter.CullRadiusSq ) {
            queueRemoval( pVehicle, "culling: traffic outside bubble" );
        }
    }
}

void AiPool::tickNetwork( const float totalTime ) {
    // FUN_0091e460
    static constexpr float kNetSendInterval = 0.07f; // DAT_00f41f58

    if ( lastNetSendTime == 0.0f || lastNetSendTime > totalTime ) {
        lastNetSendTime = totalTime;
    }
    AiVehicleList &localTraffic = lists[AVL_LocalTraffic];
    const int32_t numLocalTraffic = localTraffic.Count;
    if ( numLocalTraffic != 0 &&
         totalTime - lastNetSendTime > kNetSendInterval ) {
        netSendCursor = ( netSendCursor + 1 ) % numLocalTraffic;
    }

    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    for ( int32_t i = 0; i < numLocalTraffic; i++ ) {
        AiVehicle *pVehicle = ( i < localTraffic.Count )
                                  ? localTraffic.Items[i]
                                  : localTraffic.Items[0];
        CarState *pCarState = pVehicle->getCarState();
        if ( pCarState == nullptr || pLocal == nullptr ) {
            continue;
        }
        if ( pCarState->getNetOwner() == nullptr ||
             !pCarState->hasNetSerial() ) {
            pCarState->setNetOwner( pLocal, 0u );
            if ( pCarState->hasNetSerial() ) {
                gGameObjectDico.getNetCounters().ClaimedNetIDs++;
                OTDU_LOG_DEBUG( "claim car %d netid 0x%08X\n",
                                pCarState->getCarID(), pCarState->getNetID() );
            }
        }
        if ( IsLocallyOwned( pCarState ) && netSendCursor == i &&
             totalTime - lastNetSendTime > kNetSendInterval ) {
            lastNetSendTime = totalTime;
            pVehicle->sendNetState( totalTime );
        }
    }
}

void AiPool::refreshTraffic( const float totalTime ) {
    // FUN_0091dc50
    AiVehicleList &distantTraffic = lists[AVL_DistantTraffic];
    const int32_t numDistantTraffic = distantTraffic.Count;
    for ( int32_t i = 0; i < numDistantTraffic; i++ ) {
        AiVehicle *pVehicle = ( i < distantTraffic.Count )
                                  ? distantTraffic.Items[i]
                                  : distantTraffic.Items[0];
        if ( !( totalTime - pVehicle->getNetReceiveTime() >
                gAIConfig.NetTimeout ) ) {
            continue;
        }
        CarState *pCarState = pVehicle->getCarState();
        if ( pCarState != nullptr ) {
            OTDU_LOG_DEBUG( "AiPool::_RefreshTraffic()=> Removed car ID=%d  "
                            "NetID=0x%04X\n",
                            pCarState->getID(), pCarState->getNetID() );
        }
        queueRemoval( pVehicle, "inactive networked traffic" );
    }
}

static int32_t FindPlayerIndex( const P2PPlayer *pPlayer ) {
    // FUN_008536d0
    CP2PGameService *pService = gpCP2PGameService;
    for ( int32_t i = 0; i < pService->getMaxPlayers(); i++ ) {
        P2PPlayer *pCandidate = pService->getPlayer( i );
        if ( pCandidate == pPlayer && pCandidate->isActive() ) {
            return i;
        }
    }
    return -1;
}

static bool IsLocalAIGroupLeader() {
    CP2PGameService *pService = gpCP2PGameService;
    P2PPlayer *pLocal = pService->getLocalPlayer();
    return pLocal != nullptr &&
           pLocal->getAIGroup() == pService->getLocalPlayerIndex();
}

void AiPool::rebuildSubLists() {
    // FUN_00915eb0
    // FUN_00915950
    for ( int32_t i = AVL_FirstCategory; i < kNumVehicleLists; i++ ) {
        lists[i].clear();
    }
    AiVehicleList &allVehicles = lists[AVL_All];
    const int32_t numVehicles = allVehicles.Count;
    for ( int32_t i = 0; i < numVehicles; i++ ) {
        addToSubLists( ( i < allVehicles.Count ) ? allVehicles.Items[i]
                                                 : allVehicles.Items[0] );
    }
}

void AiPool::transferOwner( AiVehicle *pVehicle, P2PPlayer *pNewOwner ) {
    // FUN_0091da10
    if ( pVehicle == nullptr ) {
        return;
    }
    CarState *pCarState = pVehicle->getCarState();
    if ( pCarState == nullptr || pNewOwner == nullptr ) {
        return;
    }
    P2PPlayer *pOldOwner = pCarState->getNetOwner();
    if ( pOldOwner == pNewOwner ) {
        return;
    }
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    const bool bWasLocal = pOldOwner == pLocal;
    const bool bBecomesLocal = pNewOwner == pLocal;
    pCarState->setNetOwner( pNewOwner, pCarState->getNetID() );
    OTDU_LOG_DEBUG( "transfer netid 0x%08X -> slot %d\n", pCarState->getNetID(),
                    FindPlayerIndex( pNewOwner ) );
    if ( bWasLocal || bBecomesLocal ) {
        pVehicle->swapNetClocks();
    }
}

void AiPool::rebalanceOwnership( const float totalTime ) {
    // FUN_0091e1d0
    static constexpr float kMinOwnershipAge = 2.0f;         // DAT_00f416b0
    static constexpr float kNoDistance = 1000000.0f;        // DAT_00f41814
    static constexpr float kOrphanTimeoutScale = 0.5f;      // DAT_00f41674
    static constexpr float kTransferDistanceMargin = 10.0f; // DAT_00f4166c

    CP2PGameService *pService = gpCP2PGameService;
    P2PPlayer *pLocal = pService->getLocalPlayer();
    if ( pLocal == nullptr || !IsLocalAIGroupLeader() ) {
        return;
    }

    AiVehicleList &trafficList =
        lists[AVL_FirstCategory +
              static_cast<int32_t>( eAiVehicleCategory::AVC_Traffic )];
    const int32_t numTraffic = trafficList.Count;
    bool bChanged = false;
    for ( int32_t i = 0; i < numTraffic; i++ ) {
        AiVehicle *pVehicle = ( i < trafficList.Count ) ? trafficList.Items[i]
                                                        : trafficList.Items[0];
        if ( pVehicle == nullptr ) {
            continue;
        }
        CarState *pCarState = pVehicle->getCarState();
        if ( pCarState == nullptr ||
             pCarState->getOwnershipAge() < kMinOwnershipAge ) {
            continue;
        }

        const Eigen::Vector4f carPosition =
            pCarState->getWorldMatrix().row( 3 ).transpose();
        P2PPlayer *pOwner = pCarState->getNetOwner();
        float ownerDistance = kNoDistance;
        bool bOrphan = true;
        if ( pOwner != nullptr && pOwner->getCarState() != nullptr ) {
            ownerDistance =
                ( pOwner->getCarState()->getWorldMatrix().row( 3 ).transpose() -
                  carPosition )
                    .norm();
            bOrphan = pOwner != pLocal &&
                      totalTime - pVehicle->getNetReceiveTime() >
                          gAIConfig.NetTimeout * kOrphanTimeoutScale;
        }

        P2PPlayer *pClosest = nullptr;
        float closestDistance = kNoDistance;
        for ( int32_t j = 0; j < pService->getMaxPlayers(); j++ ) {
            P2PPlayer *pPlayer = pService->getPlayer( j );
            if ( pPlayer == nullptr || !pPlayer->isActive() ||
                 pPlayer->getCarState() == nullptr || pPlayer == pOwner ) {
                continue;
            }
            const float distance = ( pPlayer->getCarState()
                                         ->getWorldMatrix()
                                         .row( 3 )
                                         .transpose() -
                                     carPosition )
                                       .norm();
            if ( closestDistance > distance || pClosest == nullptr ) {
                closestDistance = distance;
                pClosest = pPlayer;
            }
        }
        if ( pClosest != nullptr &&
             ( bOrphan ||
               ownerDistance - closestDistance > kTransferDistanceMargin ) ) {
            bChanged = true;
            transferOwner( pVehicle, pClosest );
        }
    }

    if ( bChanged ) {
        rebuildSubLists();
        gpAI->getDistribution().sendOwnership();
    }
}

void AiPool::writeOwnershipTable( edStore &message ) {
    // FUN_0091e0c0
    AiVehicleList &trafficList =
        lists[AVL_FirstCategory +
              static_cast<int32_t>( eAiVehicleCategory::AVC_Traffic )];
    const int32_t numTraffic = trafficList.Count;
    for ( int32_t i = 0; i < numTraffic; i++ ) {
        AiVehicle *pVehicle = ( i < trafficList.Count ) ? trafficList.Items[i]
                                                        : trafficList.Items[0];
        if ( pVehicle == nullptr ) {
            continue;
        }
        CarState *pCarState = pVehicle->getCarState();
        if ( pCarState == nullptr || pCarState->getNetOwner() == nullptr ) {
            continue;
        }
        message.writeByte( 1 );
        message.writeInteger( int32_t( pCarState->getNetID() ) );
        message.writeInteger( FindPlayerIndex( pCarState->getNetOwner() ) );
    }
    message.writeByte( 0 );
}

void AiPool::applyOwnershipTable( edStore &message ) {
    // FUN_0091e010
    CP2PGameService *pService = gpCP2PGameService;
    bool bChanged = false;
    bool bMore = message.readByte() != 0;
    while ( bMore ) {
        const uint32_t netID = message.readUInteger();
        const int32_t ownerIndex = message.readInteger();
        bMore = message.readByte() != 0;

        GameObject *pObject = gGameObjectDico.findByNetID( netID );
        if ( pObject == nullptr || pObject->getType() != 0 ) {
            continue;
        }
        CarState *pCarState = static_cast<CarState *>( pObject );
        AiVehicle *pVehicle =
            static_cast<AiVehicle *>( pCarState->getAIController() );
        P2PPlayer *pNewOwner = pService->getPlayer( ownerIndex );
        if ( pVehicle == nullptr || pNewOwner == nullptr ||
             pCarState->getNetOwner() == pNewOwner ) {
            continue;
        }
        transferOwner( pVehicle, pNewOwner );
        bChanged = true;
    }
    if ( bChanged ) {
        rebuildSubLists();
    }
}

void AiPool::claimUnownedTraffic() {
    // FUN_00969110 (head)
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        return;
    }
    AiVehicleList &trafficList =
        lists[AVL_FirstCategory +
              static_cast<int32_t>( eAiVehicleCategory::AVC_Traffic )];
    const int32_t numTraffic = trafficList.Count;
    for ( int32_t i = 0; i < numTraffic; i++ ) {
        AiVehicle *pVehicle = ( i < trafficList.Count ) ? trafficList.Items[i]
                                                        : trafficList.Items[0];
        CarState *pCarState =
            ( pVehicle != nullptr ) ? pVehicle->getCarState() : nullptr;
        if ( pCarState == nullptr ) {
            continue;
        }
        if ( pCarState->getNetOwner() == nullptr ||
             !pCarState->hasNetSerial() ) {
            pCarState->setNetOwner( pLocal, 0u );
        }
    }
}

void AiPool::tick( const float deltaTime, const float totalTime ) {
    // FUN_0091fbf0
    if ( deltaTime <= 0.0f ) {
        return;
    }

    // FUN_0091f860
    {
        ScopedHitchTrace traceSpawnRequest( "ai.spawnreq", 2.0 );
        spawnRequest.tick( false );
    }
    if ( gpCP2PGameService != nullptr && gpCP2PGameService->isInSession() ) {
        rebalanceOwnership( totalTime );
    }
    {
        ScopedHitchTrace traceTraffic( "ai.traffic", 2.0 );
        traffic.tick();
    }

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    Matrix4x4f_t reference = Matrix4x4f_t::Identity();
    if ( pLocalCar != nullptr && !gpAI->getSimBubble().isCullingFromCamera() ) {
        reference = pLocalCar->getWorldMatrix();
    } else if ( gpCamera != nullptr ) {
        reference = gpCamera->getRenderCamera()->getCamToWorld();
    }

    tickNetwork( totalTime );
    {
        ScopedHitchTrace traceRefresh( "ai.refreshtraffic", 2.0 );
        refreshTraffic( totalTime );
    }

    AiLODSorter &sorter = gpAI->getLODSorter();
    sorter.Reference = reference;
    sorter.clear();
    for ( AiVehicle *pVehicle : lists[AVL_All] ) {
        sorter.insert( pVehicle );
    }
    {
        ScopedHitchTrace traceLod( "ai.lod", 2.0 );
        updateLOD( sorter );
    }

    for ( int32_t i = 0; i < numRemovals; i++ ) {
        const int32_t index = ( i < kMaxNumRemovals ) ? i : 0;
        removeVehicle( removalQueue[index], removalReasons[index], true );
    }
    numRemovals = 0;

    for ( int32_t i = 1; i < kNumVehicleLists; i++ ) {
        lists[i].clear();
    }
    for ( AiVehicle *pVehicle : lists[AVL_All] ) {
        addToSubLists( pVehicle );
    }

    updateOpponentRoundRobin();
    updateController1RoundRobin();

    {
        ScopedHitchTrace traceVehicles( "ai.vehicles", 2.0 );
        for ( int32_t i = 0; i < lists[AVL_All].Count; i++ ) {
            lists[AVL_All].Items[i]->tick( deltaTime, totalTime );
        }
    }
}

// Next CarState slot after the current one (cyclic over the 32 slots)
static int32_t PickNextCarStateSlot( const AiVehicleList &list,
                                     const int32_t current ) {
    static constexpr int32_t kNumCarStateSlots = 32;

    if ( list.Count == 0 ) {
        return -1;
    }
    if ( list.Count == 1 ) {
        return list.Items[0]->getCarStateIndex();
    }

    const int32_t from = ( current == -1 ) ? kNumCarStateSlots : current;
    int32_t bestDistance = kNumCarStateSlots;
    int32_t next = list.Count;
    for ( int32_t i = 0; i < list.Count; i++ ) {
        const int32_t slot = list.Items[i]->getCarStateIndex();
        if ( slot == from ) {
            continue;
        }
        const int32_t distance =
            ( slot > from ) ? slot - from : slot - from + kNumCarStateSlots;
        if ( distance < bestDistance ) {
            bestDistance = distance;
            next = slot;
        }
    }
    return next;
}

void AiPool::updateOpponentRoundRobin() {
    // FUN_0091def0
    static constexpr int32_t kNumPickFrames = 8;

    opponentPickFrame++;
    if ( opponentPickFrame == kNumPickFrames ) {
        opponentPickFrame = 0;
        return;
    }
    nextOpponentIndex = PickNextCarStateSlot( lists[AVL_FirstNavigation + 1],
                                              nextOpponentIndex );
}

void AiPool::updateController1RoundRobin() {
    // FUN_0091de30
    nextController1Index = PickNextCarStateSlot( lists[AVL_FirstController + 1],
                                                 nextController1Index );
}

AiVehicle *AiPool::addOpponent( CarState *pCar,
                                const Matrix4x4f_t &startFrame,
                                const AiRoadIt &startHint,
                                const int32_t missionType ) {
    // FUN_0091f020
    static constexpr int32_t kMissionTypeRace = 5;

    if ( missionType != kMissionTypeRace ) {
        return nullptr;
    }
    AiVehicle *pVehicle = allocVehicleSlot();
    if ( pVehicle == nullptr ) {
        return nullptr;
    }
    pVehicle->initializeOpponent( pCar, startFrame, 2, startHint );
    addVehicle( pVehicle );
    return pVehicle;
}

AiVehicle *AiPool::addCinematicVehicle( CarState *pCar ) {
    // FUN_0091efe0
    AiVehicle *pVehicle = allocVehicleSlot();
    if ( pVehicle == nullptr ) {
        return nullptr;
    }
    pVehicle->initializeCinematic( pCar );
    addVehicle( pVehicle );
    return pVehicle;
}

AiVehicle *AiPool::addTrainingDriver( const Matrix4x4f_t &startFrame,
                                      const AiRoadIt &startHint ) {
    // FUN_0091f070
    AiVehicle *pVehicle = allocVehicleSlot();
    if ( pVehicle == nullptr ) {
        return nullptr;
    }
    pVehicle->initializeTrainingDriver( startFrame, startHint );
    addVehicle( pVehicle );
    return pVehicle;
}

bool AiPool::requestBot( const AiRoadIt &candidate ) {
    // FUN_0091fa40
    static constexpr float kSplitEntryWidthRatio = 0.5f;    // DAT_00f41674
    static constexpr float kSplitCrossedWidthRatio = -0.5f; // DAT_00f4186c
    static constexpr float kMinBotSpawnDistanceSq = 100.0f; // DAT_00f41708

    AiRoadIt roadIt = candidate;
    AiRoadMap::Road *pRoad = roadIt.pRoad;
    float widthRatio = 0.0f;
    pRoad->getShape();
    if ( pRoad->isOncomingOvertakeForbidden() ) {
        widthRatio =
            roadIt.bWay ? kSplitEntryWidthRatio : kSplitCrossedWidthRatio;
    }
    const AiRoadProfile *pProfile = roadIt.getEntity()->pProfile;
    const int32_t lane =
        pProfile->computeLaneFromWidthRatio( roadIt.bWay, widthRatio );

    Matrix4x4f_t frame;
    if ( !roadIt.computeFrame( frame, lane ) ) {
        return false;
    }

    const int32_t botIndex =
        PickRandomBotInZone( gpAI->getBotManager().computeRoadZone( roadIt ) );
    if ( botIndex == -1 ) {
        return false;
    }

    AiRoadBuckets::Bucket *pBucket =
        gpAI->getRoadBuckets().getRoadBucket( pRoad->ID );
    if ( pBucket != nullptr ) {
        for ( GameObject *pObject = pBucket->pFirstObject; pObject != nullptr;
              pObject = pObject->getNextInBucket() ) {
            const Eigen::Vector4f delta =
                frame.row( 3 ).transpose() - pObject->getWorldPosition();
            if ( delta.squaredNorm() < kMinBotSpawnDistanceSq ) {
                return false;
            }
        }
    }
    return spawnBot( botIndex, frame, roadIt, lane );
}

bool AiPool::spawnBot( const int32_t botIndex,
                       const Matrix4x4f_t &frame,
                       const AiRoadIt &roadIt,
                       const int32_t lane ) {
    // FUN_0091f8c0
    if ( !spawnRequest.isIdle() || getNumBots() >= gAIConfig.MaxNumBots ) {
        return false;
    }
    AiVehicle *pVehicle = allocVehicleSlot();
    if ( pVehicle == nullptr ) {
        return false;
    }
    if ( spawnRequest.fillBot( pVehicle, frame, roadIt, lane, botIndex ) ) {
        return true;
    }
    releaseVehicleSlot( pVehicle );
    return false;
}

AiVehicle *AiPool::requestParked( const Matrix4x4f_t &frame,
                                  const int32_t colorIndex,
                                  EntityCarPlayer *pOwner ) {
    // FUN_0091dd00
    const int32_t numParked =
        lists[AVL_FirstCategory +
              static_cast<int32_t>( eAiVehicleCategory::AVC_Parked )]
            .Count;
    if ( !spawnRequest.isIdle() || numParked >= gAIConfig.MaxNumParkedVehicle ||
         traffic.getNumLoadedTemplates() <= 0 ) {
        return nullptr;
    }

    AiVehicle *pVehicle = allocVehicleSlot();
    if ( pVehicle == nullptr ) {
        return nullptr;
    }
    spawnRequest.fillParked( pVehicle, frame, colorIndex, pOwner );
    return isVehicleSlotUsed( pVehicle ) ? pVehicle : nullptr;
}

AiVehicle *AiPool::requestCopDam( const AiRoadIt &roadIt,
                                  const float lateralRatio ) {
    // FUN_0091e670
    static constexpr float kMaxYawJitter = 0.4f; // 0x3ecccccd

    if ( !spawnRequest.isIdle() || traffic.getNumLoadedTemplates() <= 0 ) {
        return nullptr;
    }
    AiVehicle *pVehicle = allocVehicleSlot();
    if ( pVehicle == nullptr || roadIt.pRoad == nullptr ) {
        return nullptr;
    }

    pVehicle->getInfos().LastRoadPos = roadIt;
    float lateral = 0.0f;
    float height = 0.0f;
    roadIt.getEntity()->pProfile->computeWidthOffset( lateralRatio, lateral,
                                                      height );
    const Eigen::Vector4f position =
        roadIt.computeOffsetPosition( lateral, height );
    const Eigen::Vector4f side = roadIt.computeSideDirection();
    float yaw = std::atan2( -side.x(), side.z() );
    if ( random.getRandomUint32() < 0x7fffffffu ) {
        yaw += RandomUnit( random ) * kMaxYawJitter;
    } else {
        yaw -= RandomUnit( random ) * kMaxYawJitter;
    }

    Matrix4x4f_t frame = Matrix4x4f_t::Identity();
    MatrixRotateY( frame, -yaw );
    frame( 3, 0 ) = position.x();
    frame( 3, 1 ) = position.y();
    frame( 3, 2 ) = position.z();
    spawnRequest.fillCopDam( pVehicle, frame );
    return pVehicle;
}

bool AiPool::isVehicleSlotUsed( const AiVehicle *pVehicle ) const {
    // FUN_0040bac0
    const ptrdiff_t index = pVehicle - vehicles.data();
    if ( index < 0 || index >= kMaxNumVehicles ) {
        return false;
    }
    for ( int32_t i = 0; i < numUsedVehicles; i++ ) {
        if ( pUsedVehicles[i] == pVehicle ) {
            return true;
        }
    }
    return false;
}
