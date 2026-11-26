#include "shared.h"
#include "ai_veh_ctrl_gps.h"

#include "ai/ai_road_shape.h"
#include "ai/ai_vehicle.h"
#include "ai/gs_ai.h"
#include "core/random/bcpl.h"
#include "game/scenaric/gs_scenaric.h"
#include "player_data/saved_road_discovery.h"
#include "world/gs_world.h"
#include "world/streaming_manager.h"

static constexpr int32_t kGPSObjectiveIndex = 1;
static constexpr GridPos2D kWanderArea = { 6, 6 };
static constexpr float kWaypointReachedTolerance = 0.3f; // 0x3e99999a
static constexpr float kMinRoadEndDistance = 16.0f;      // DAT_00f418d8
static constexpr float kMinRoadLength = 32.0f;           // DAT_00f41ae8

static int32_t ClampCellIndex( const float coordinate,
                               const float cellSize,
                               const int32_t lastIndex ) {
    const int32_t index = static_cast<int32_t>( coordinate / cellSize );
    if ( index < 0 ) {
        return 0;
    }
    return ( index <= lastIndex ) ? index : lastIndex;
}

static bool IsRoadCandidateInArea( const GridPos2D &areaCell,
                                   const AiRoadIt &last,
                                   AiRoadIt &candidate ) {
    if ( candidate.pRoad == last.pRoad ) {
        return false;
    }

    GridPos2D sector;
    GridPos2D area;
    gpWorld->getStreamingManager()->sectorManager.computeCell(
        candidate.computeWidthPosition( 0.0f ), sector, area );
    if ( area.posX != areaCell.posX || area.posY != areaCell.posY ) {
        return false;
    }
    return IsRoadAvailable( candidate.pRoad->ID );
}

static void CenterOnShortRoad( AiRoadIt &io ) {
    const float totalLength = io.pRoad->getShape()->TotalLength;
    const float distanceFromStart =
        ComputeRoadDistance( io.pRoad->getShape(), false, io );
    const float distanceToEnd =
        ComputeRoadDistance( io.pRoad->getShape(), true, io );
    if ( kMinRoadEndDistance <= distanceFromStart &&
         kMinRoadEndDistance <= distanceToEnd &&
         kMinRoadLength <= totalLength ) {
        return;
    }
    io.setRoadEntry( io.pRoad, io.bWay );
    io.advanceByDistance( totalLength * 0.5f, true );
}

static bool FindRoadInArea( const GridPos2D &areaCell,
                            const AiRoadIt &last,
                            AiRoadIt &outIt ) {
    // FUN_0090cf80
    const AiRoadMap::EntityArray *pArray = gpAI->getRoadMap().getEntityArray();
    outIt = AiRoadIt();

    const Eigen::Vector4f lastPosition = last.computeWidthPosition( 0.0f );
    const int32_t startColumn = ClampCellIndex(
        lastPosition.x(), pArray->ClusterWidth, pArray->NumColumns - 1 );
    const int32_t startRow = ClampCellIndex(
        lastPosition.z(), pArray->ClusterHeight, pArray->NumRows - 1 );

    const AiRoadMap::EntityCluster *pCluster =
        pArray->pClusters[pArray->NumRows * startColumn + startRow];
    if ( pCluster == nullptr ) {
        return false;
    }

    const int32_t maxRadius = std::max( pArray->NumColumns, pArray->NumRows );

    int32_t radius = 0;
    int32_t firstColumn = startColumn;
    int32_t column = startColumn;
    int32_t row = startRow;
    while ( radius <= maxRadius ) {
        const int32_t rowOffset = row - startRow;
        const bool bInsideRing = std::abs( rowOffset ) < radius &&
                                 std::abs( column - startColumn ) < radius;
        if ( !bInsideRing ) {
            pCluster = pArray->pClusters[pArray->NumRows * column + row];
        }
        if ( pCluster == nullptr ) {
            break;
        }

        if ( !bInsideRing ) {
            for ( uint32_t i = 0; i < pCluster->NumEntities; i++ ) {
                const AiRoadMap::EntityRef &ref = pCluster->Refs[i];
                outIt.pRoad = ref.pRoad;
                outIt.IndEntity = static_cast<int32_t>( ref.EntityIndex );
                outIt.IndWay = 0;
                outIt.bWay = true;
                outIt.T = 0.0f;
                if ( IsRoadCandidateInArea( areaCell, last, outIt ) ) {
                    CenterOnShortRoad( outIt );
                    return true;
                }
            }
        }

        if ( column - startColumn != radius &&
             column + 1 < pArray->NumColumns ) {
            column++;
            continue;
        }

        column = std::max( firstColumn, 0 );
        if ( row + 1 < pArray->NumRows && rowOffset + 1 <= radius ) {
            row++;
            continue;
        }

        radius++;
        firstColumn--;
        row = std::max( startRow - radius, 0 );
        column = std::max( firstColumn, 0 );
    }

    outIt = AiRoadIt();
    return false;
}

AiVehCtrlGPS::AiVehCtrlGPS()
    : AiVehController(),
      AiFsm(),
      pVehicle( nullptr ),
      mode( GM_None ),
      waypoints(),
      numWaypoints( 0 ),
      frontWaypoint( -1 ),
      backWaypoint( 0 ),
      pPath(),
      numWaypointsToRoute( 0 ),
      lastWaypointRouted( 0 ),
      maxRouteElems( kMaxGPSRouteElems ),
      destinationArea( kWanderArea ) {
    // FUN_00964c60
}

void AiVehCtrlGPS::attach( AiVehicle *pOwner ) {
    // FUN_00964be0
    waypoints.assign( kNumWaypoints, AiRoadIt() );
    clearWaypoints();
    pVehicle = pOwner;
    pPath = std::make_unique<AiPath>();
    currentState = GS_Reset;
    bTransitionPending = false;
    nextState = 0;
    stackSize = 0;
    process( FE_Enter );
}

void AiVehCtrlGPS::reset( const bool bFull ) {
    // FUN_00964b80
    if ( bFull && pPath != nullptr ) {
        pPath->clear();
    }
    numWaypointsToRoute = 0;
    lastWaypointRouted = 0;
    mode = GM_None;
    destinationArea = kWanderArea;
    clearWaypoints();
}

void AiVehCtrlGPS::tick( const float deltaTime, const float totalTime ) {
    // FUN_00964a70
    process( FE_Update );
}

void AiVehCtrlGPS::release() {
    // FUN_00964b30
    if ( pPath != nullptr ) {
        pPath->clear();
        pPath.reset();
    }
    reset( true );
    waypoints.clear();
    numWaypoints = 0;
}

bool AiVehCtrlGPS::getFront( AiRoadIt &outFrom, AiRoadIt &outTo ) const {
    // FUN_00964a00
    if ( getCount() < 1 ) {
        outFrom = AiRoadIt();
        outTo = AiRoadIt();
        return false;
    }
    getAt( 0, outFrom, outTo );
    return true;
}

bool AiVehCtrlGPS::getSecond( AiRoadIt &outFrom, AiRoadIt &outTo ) const {
    // FUN_009649a0
    if ( getCount() < 2 ) {
        outFrom = AiRoadIt();
        outTo = AiRoadIt();
        return false;
    }
    getAt( 1, outFrom, outTo );
    return true;
}

int32_t AiVehCtrlGPS::getCount() const {
    // FUN_00964990
    return ( pPath != nullptr ) ? pPath->getNumElems() : 0;
}

void AiVehCtrlGPS::getAt( const int32_t index,
                          AiRoadIt &outFrom,
                          AiRoadIt &outTo ) const {
    // FUN_00964ac0
    const int32_t clampedIndex = std::clamp( index, 0, getCount() );
    const AiRouteElem *pElem = pPath->getHead();
    if ( pElem == nullptr ) {
        return;
    }
    for ( int32_t i = 0; i < clampedIndex && pElem->pNext != nullptr; i++ ) {
        pElem = pElem->pNext;
    }
    pElem->From.unpack( outFrom );
    pElem->To.unpack( outTo );
}

void AiVehCtrlGPS::popFront() {
    // FUN_00965030
    if ( getCount() == 0 ) {
        return;
    }

    if ( numWaypoints > 1 ) {
        AiRoadIt frontEnd;
        pPath->getHead()->To.unpack( frontEnd );
        const AiRoadIt &nextWaypoint =
            waypoints[wrapWaypointIndex( frontWaypoint + 2 )];

        bool bWaypointReached = false;
        if ( frontEnd.isSamePosition( nextWaypoint,
                                      kWaypointReachedTolerance ) ) {
            popWaypoint();
            bWaypointReached = true;
        } else if ( nextWaypoint.pRoad->ID == frontEnd.pRoad->ID ) {
            popWaypoint();
            bWaypointReached = true;
        }

        if ( bWaypointReached ) {
            lastWaypointRouted--;
            if ( mode == GM_Wander || mode == GM_Destination ) {
                refillWaypoints();
            }
        }
    }

    pPath->popFront();
}

void AiVehCtrlGPS::forceNextRoad( const uint32_t roadID ) {
    // FUN_00923360
}

bool AiVehCtrlGPS::chooseNextRoad( const AiRoadIt &last,
                                   AiRoadIt &outFrom,
                                   AiRoadIt &outTo ) {
    // FUN_00964a60
    return false;
}

bool AiVehCtrlGPS::handle( const int32_t event, const int32_t state ) {
    // FUN_00965130
    switch ( state ) {
    case GS_Reset:
        if ( event == FE_Enter ) {
            reset( true );
            return true;
        }
        if ( event == FE_Update ) {
            goTo( GS_Plan );
            return true;
        }
        return event == FE_Exit;
    case GS_Plan:
        if ( event == FE_Enter ) {
            const ObjectiveMarker &objective =
                gpScenaric->getObjective( kGPSObjectiveIndex );
            const AiRoadIt &start = pVehicle->getInfos().LastRoadPos;
            if ( objective.Type != nullptr && objective.Type[0] != '\0' ) {
                mode = GM_Destination;
                setDestinationRoute( start, objective.Position );
            } else {
                mode = GM_Wander;
                setWanderRoute( start );
            }
            return true;
        }
        if ( event == FE_Update ) {
            updateRoute();
            goTo( GS_Follow );
            return true;
        }
        return false;
    case GS_Follow:
        if ( event == FE_Update ) {
            updateRoute();
            return true;
        }
        return false;
    default:
        return false;
    }
}

int32_t AiVehCtrlGPS::wrapWaypointIndex( const int32_t index ) const {
    const int32_t capacity = static_cast<int32_t>( waypoints.size() );
    return ( index < capacity ) ? index : index - capacity;
}

void AiVehCtrlGPS::clearWaypoints() {
    // FUN_009648f0
    numWaypoints = 0;
    frontWaypoint = static_cast<int32_t>( waypoints.size() ) - 1;
    backWaypoint = 0;
}

void AiVehCtrlGPS::pushWaypoint( const AiRoadIt &it ) {
    // FUN_00408020
    const int32_t capacity = static_cast<int32_t>( waypoints.size() );
    if ( numWaypoints >= capacity ) {
        return;
    }
    waypoints[backWaypoint] = it;
    numWaypoints++;
    backWaypoint++;
    if ( backWaypoint >= capacity ) {
        backWaypoint = 0;
    }
}

void AiVehCtrlGPS::popWaypoint() {
    // FUN_00408000
    if ( numWaypoints <= 0 ) {
        return;
    }
    numWaypoints--;
    frontWaypoint++;
    if ( frontWaypoint >= static_cast<int32_t>( waypoints.size() ) ) {
        frontWaypoint = 0;
    }
}

void AiVehCtrlGPS::getWaypoint( const int32_t index, AiRoadIt &outIt ) const {
    // FUN_00964870
    outIt = waypoints[wrapWaypointIndex( index % kNumWaypoints + frontWaypoint +
                                         1 )];
}

void AiVehCtrlGPS::refillWaypoints() {
    // FUN_00964cf0
    gpAI->getRandom().getRandomUint32();

    const int32_t capacity = static_cast<int32_t>( waypoints.size() );
    while ( numWaypoints != capacity ) {
        AiRoadIt last;
        if ( numWaypoints > 0 ) {
            const int32_t lastIndex =
                ( backWaypoint - 1 < 0 ) ? capacity - 1 : backWaypoint - 1;
            last = waypoints[lastIndex];
        }

        AiRoadIt next;
        FindRoadInArea( kWanderArea, last, next );
        if ( next.pRoad == nullptr ) {
            break;
        }
        pushWaypoint( next );
    }
}

void AiVehCtrlGPS::setWanderRoute( const AiRoadIt &start ) {
    // FUN_00964ed0
    clearWaypoints();
    pushWaypoint( start );
    refillWaypoints();
}

void AiVehCtrlGPS::setDestinationRoute( const AiRoadIt &start,
                                        const Eigen::Vector4f &destination ) {
    // FUN_00964df0
    AiRoadIt destinationIt;
    AiRoadMap::Road *pRoad =
        gpAI->getRoadMap().findNearestRoad( destination, true );
    if ( pRoad != nullptr && pRoad->getShape() != nullptr ) {
        Matrix4x4f_t frame = Matrix4x4f_t::Identity();
        frame.row( 3 ) << destination.x(), destination.y(), destination.z(),
            1.0f;
        ProjectOnRoadShape( frame, destinationIt, nullptr, false,
                            pRoad->getShape() );
    }

    clearWaypoints();
    pushWaypoint( start );
    pushWaypoint( destinationIt );

    if ( gpWorld != nullptr && gpWorld->getStreamingManager() != nullptr ) {
        GridPos2D sector;
        gpWorld->getStreamingManager()->sectorManager.computeCell(
            destination, sector, destinationArea );
    }

    refillWaypoints();
}

void AiVehCtrlGPS::updateRoute() {
    // FUN_00964f00
    if ( numWaypointsToRoute == 0 ) {
        numWaypointsToRoute = numWaypoints;
    }
    if ( numWaypointsToRoute <= 0 ) {
        return;
    }

    const int32_t numElems = pPath->getNumElems();
    if ( numElems > maxRouteElems ||
         lastWaypointRouted == numWaypointsToRoute - 1 ) {
        return;
    }

    const int32_t nextWaypoint = lastWaypointRouted + 1;
    AiRoadIt goal;
    getWaypoint( nextWaypoint, goal );

    AiRoadIt start;
    if ( numElems > 0 ) {
        pPath->getTail()->To.unpack( start );
    } else {
        if ( lastWaypointRouted != 0 ) {
            return;
        }
        getWaypoint( 0, start );
    }
    if ( start.pRoad == nullptr || goal.pRoad == nullptr ) {
        return;
    }

    AiPath leg;
    leg.setStart( start, 0 );
    leg.setEnd( goal );
    leg.solve( true );
    pPath->append( leg, true );
    lastWaypointRouted = nextWaypoint;
    leg.clear();
}
