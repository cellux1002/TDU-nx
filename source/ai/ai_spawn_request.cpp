#include "shared.h"
#include "core/frame_hitch_tracker.h"
#include "ai_spawn_request.h"

#include "game/vehicle/vehicle_traffic.h"

#include "ai/ai_bot_manager.h"
#include "ai/ai_cop_manager.h"
#include "ai/ai_oriented_box.h"
#include "ai/ai_pool.h"
#include "ai/ai_vehicle.h"
#include "ai/gs_ai.h"
#include "database/gs_database.h"
#include "game/avatar/avatar_configuration.h"
#include "game/avatar/gs_avatar.h"
#include "game/game_object.h"
#include "game/scenaric/entity/entity_avatar.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/vehicle/car_state.h"
#include "game/vehicle/gs_car_state.h"
#include "game/vehicle/paint.h"
#include "game/vehicle/vehicle_base.h"
#include "filesystem/gs_file.h"
#include "gs_timer.h"
#include "online/p2p_game_service.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"

static constexpr int32_t kMinTrafficColor = 1;
static constexpr int32_t kMaxTrafficColor = 11;

static inline Matrix4x4f_t LiftSpawnMatrix( const CarState *pCarState,
                                            const Matrix4x4f_t &matrix ) {
    Matrix4x4f_t lifted = matrix;
    lifted( 3, 1 ) += pCarState->getBody()->BodyDimensions.y() * 0.5f +
                      pCarState->getWheel( 0 ).WheelRadius;
    return lifted;
}

AiSpawnRequest::AiSpawnRequest()
    : kind( ASK_Traffic ),
      state( ASS_Idle ),
      pAiVehicle( nullptr ),
      pCarState( nullptr ),
      spawnMatrix( Matrix4x4f_t::Identity() ),
      roadIt(),
      lane( 0 ),
      bPolice( false ),
      botDBIndex( -1 ),
      colorIndex( 0 ),
      pParkedOwner( nullptr ),
      pBotResource( nullptr ),
      netMessageBuffer{},
      netMessage(),
      netLatency( 0.0f ),
      bNetSpawnMessage( false ),
      pNetOwner( nullptr ),
      netID( 0u ) {
    // FUN_00921f80
}

void AiSpawnRequest::fillTraffic( AiVehicle *pVehicle,
                                  const Matrix4x4f_t &matrix,
                                  const AiRoadIt &spawnRoadIt,
                                  const int32_t laneIndex,
                                  const bool bPoliceCar ) {
    // FUN_00921e60
    if ( state != ASS_Idle ) {
        gpAI->getAIPool()->releaseVehicleSlot( pVehicle );
        return;
    }

    pAiVehicle = pVehicle;
    kind = ASK_Traffic;
    state = ASS_Ready;
    spawnMatrix = matrix;
    roadIt = spawnRoadIt;
    lane = laneIndex;
    bPolice = bPoliceCar;
    execute();
}

void AiSpawnRequest::fillParked( AiVehicle *pVehicle,
                                 const Matrix4x4f_t &matrix,
                                 const int32_t newColorIndex,
                                 EntityCarPlayer *pOwner ) {
    // FUN_00921e00
    if ( state != ASS_Idle ) {
        gpAI->getAIPool()->releaseVehicleSlot( pVehicle );
        return;
    }
    kind = ASK_Parked;
    state = ASS_Ready;
    pAiVehicle = pVehicle;
    spawnMatrix = matrix;
    colorIndex = newColorIndex;
    pParkedOwner = pOwner;
    execute();
}

void AiSpawnRequest::fillCopDam( AiVehicle *pVehicle,
                                 const Matrix4x4f_t &matrix ) {
    // FUN_00921da0
    bPolice = true;
    if ( state != ASS_Idle ) {
        gpAI->getAIPool()->releaseVehicleSlot( pVehicle );
        return;
    }
    pAiVehicle = pVehicle;
    kind = ASK_CopDam;
    state = ASS_Ready;
    spawnMatrix = matrix;
    colorIndex = -1;
    execute();
}

bool AiSpawnRequest::fillBot( AiVehicle *pVehicle,
                              const Matrix4x4f_t &matrix,
                              const AiRoadIt &spawnRoadIt,
                              const int32_t laneIndex,
                              const int32_t botIndex ) {
    // FUN_009232c0
    if ( state != ASS_Idle ) {
        gpAI->getAIPool()->releaseVehicleSlot( pVehicle );
        return false;
    }

    pAiVehicle = pVehicle;
    kind = ASK_Bot;
    state = ASS_WaitResource;
    spawnMatrix = matrix;
    roadIt = spawnRoadIt;
    lane = laneIndex;
    bPolice = false;
    botDBIndex = botIndex;
    if ( !loadBotResource() ) {
        state = ASS_Idle;
        return false;
    }
    return true;
}

void AiSpawnRequest::fillNetwork( AiVehicle *pVehicle,
                                  const edStore &message,
                                  const float latency,
                                  const bool bSpawnMessage,
                                  P2PPlayer *pOwner,
                                  const uint32_t newNetID ) {
    // FUN_00921ee0
    if ( state != ASS_Idle ) {
        gpAI->getAIPool()->releaseVehicleSlot( pVehicle );
        return;
    }

    pAiVehicle = pVehicle;
    kind = ASK_Network;
    state = ASS_Ready;
    // FUN_0040b8b0
    const uint32_t size =
        std::min( message.getWrittenSize(), kNetMessageCapacity );
    memcpy( netMessageBuffer.data(), message.getBuffer(), size );
    netMessage.bindExternalBuffer( netMessageBuffer.data(),
                                   kNetMessageCapacity );
    netMessage.setWrittenSize( size );
    netMessage.seek( message.getReadCursor() );
    netLatency = latency;
    bNetSpawnMessage = bSpawnMessage;
    pNetOwner = pOwner;
    netID = newNetID;
    execute();
}

bool AiSpawnRequest::loadBotResource() {
    // FUN_009231e0
    ScopedHitchTrace traceLoad( "ai.bot.loadresource", 2.0 );
    const DBEntryBot *pBot = GetBotDBEntry( botDBIndex );
    const DBEntryCarPhysicsData *pBotCar =
        ( pBot != nullptr ) ? static_cast<const DBEntryCarPhysicsData *>(
                                  pBot->BotCar.pAsRawPointer )
                            : nullptr;
    const int32_t carID = ( pBotCar != nullptr ) ? pBotCar->CarID : -1;

    const DBEntryCarPhysicsData *pCarData = gpDatabase->getCarDBEntry( carID );
    if ( pCarData == nullptr || ( pCarData->BitField & 1 ) == 0 ||
         pCarData->Brand == nullptr || ( pCarData->Brand->Flags & 1 ) == 0 ) {
        return false;
    }

    pBotResource = gpCarState->grabFreeResourceEntry();
    if ( pBotResource != nullptr &&
         !pBotResource->load( carID, 0, 0, 0, ~0ull, 1,
                              eVehicleResourceType::VRT_Traffic ) ) {
        gpCarState->releaseResourceEntry( pBotResource );
        pBotResource = nullptr;
    }
    colorIndex = GetBotColorIndex( botDBIndex );
    return true;
}

bool AiSpawnRequest::executeBot() {
    // FUN_00922160
    ScopedHitchTrace traceExec( "ai.bot.execute", 2.0 );
    pCarState = nullptr;
    if ( pBotResource != nullptr ) {
        VehicleSpawnParams params;
        params.bAddPhysicsPaused = true;
        params.PhantomMode = 1;
        pCarState =
            gpCarState->installVehicle( pBotResource, params, VIT_Opponent,
                                        pAiVehicle->getCarStateIndex() );
    }
    pBotResource = nullptr;
    if ( pCarState == nullptr ) {
        gpAI->getAIPool()->releaseVehicleSlot( pAiVehicle );
        return false;
    }
    pCarState->setAIController( pAiVehicle );
    return true;
}

void AiSpawnRequest::finalizeBot() {
    // FUN_00922c00
    ScopedHitchTrace traceFinal( "ai.bot.finalize", 2.0 );
    pCarState->getWorldMatrix() = spawnMatrix;
    pAiVehicle->assignBotPersonality( botDBIndex );
    pAiVehicle->initialize( eAiVehicleCategory::AVC_Bot, pCarState, roadIt,
                            lane, 3, 7, 1, 1, false );
    pAiVehicle->setRemovable( false );
    pAiVehicle->getSignals().bHeadlightActivated = false;
    if ( pCarState != nullptr ) {
        installBotDriver();
    }

    gpAI->getAIPool()->addVehicle( pAiVehicle );
    if ( pCarState != nullptr && pAiVehicle != nullptr ) {
        pCarState->setAIController( pAiVehicle );
    }

    VehicleBase *pDisplay = pCarState->getVehicleInstance();
    if ( pDisplay != nullptr ) {
        pDisplay->applyPaint( static_cast<uint32_t>( pCarState->getCarID() ),
                              ePaintType::PT_Default, colorIndex, 0, 0, nullptr,
                              nullptr, nullptr, nullptr );
    }
}

void AiSpawnRequest::installBotDriver() {
    // FUN_00922c00 (driver avatar)
    ScopedHitchTrace traceDriver( "ai.bot.driver", 2.0 );
    static constexpr int32_t kBotAvatarType = 3;

    int32_t clotheSet = 0;
    const VehicleBaseResources *pResource = pCarState->getResource();
    if ( pResource != nullptr ) {
        DBEntryCarPhysicsData *pCarData =
            gpDatabase->getCarDBEntry( pResource->CarID );
        if ( pCarData != nullptr && gpDatabase->isBike( pCarData ) ) {
            clotheSet = 1;
        }
    }

    AvatarConfiguration config;
    const DBEntryBot *pBot = GetBotDBEntry( botDBIndex );
    const DBEntryPNJ *pPNJ =
        ( pBot != nullptr )
            ? static_cast<const DBEntryPNJ *>( pBot->PNJ.pAsRawPointer )
            : nullptr;
    if ( pPNJ == nullptr ||
         !gpAvatar->applyPNJConfiguration( config, *pPNJ ) ) {
        config = gpAvatar->getDefaultConfiguration( 0 );
    }

    AvatarManager &avatarManager = gpScenaric->getAvatarManager();
    EntityAvatar *pAvatar =
        avatarManager.allocateAvatar( ~0ull, kBotAvatarType );
    if ( pAvatar == nullptr ) {
        return;
    }

    const int32_t activeClotheSet = pAvatar->getPooledEntry()->ActiveClotheSet;
    if ( activeClotheSet == kNoClotheSet ) {
        gpAvatar->bakeAvatar( pAvatar, &config, clotheSet, true, false );
    } else if ( activeClotheSet != clotheSet ) {
        gpAvatar->installClothes( pAvatar, &config, clotheSet, true, false );
    }

    if ( !gpScenaric->placeDriver( pCarState, pAvatar->getDriver() ) ) {
        avatarManager.releaseAvatar( pAvatar );
    }
}

bool AiSpawnRequest::executeParked() {
    // FUN_009224f0
    AiPool *pPool = gpAI->getAIPool();
    AiPoolTraffic::Template *pTemplate =
        pPool->getTraffic().pickTemplateForSpawn( -1, true );
    pCarState =
        ( pTemplate != nullptr )
            ? pPool->installVehicle( pTemplate, pAiVehicle, false, spawnMatrix )
            : nullptr;
    if ( pCarState == nullptr ) {
        pPool->releaseVehicleSlot( pAiVehicle );
        return false;
    }
    return true;
}

void AiSpawnRequest::finalizeParked() {
    // FUN_009228d0
    applyRandomTrafficColor();
    const Matrix4x4f_t frame = LiftSpawnMatrix( pCarState, spawnMatrix );
    {
        PhysicsLock lock;
        pCarState->getPhysicsVehicle()->resetToTransform( frame, true );
    }
    pCarState->getWorldMatrix() = frame;
    pAiVehicle->initializeParked( pCarState );
    gpAI->getAIPool()->addVehicle( pAiVehicle );
    if ( pCarState != nullptr && pAiVehicle != nullptr ) {
        pCarState->setAIController( pAiVehicle );
    }
    if ( pAiVehicle != nullptr ) {
        pAiVehicle->getParkedLocomotion().setOwnerEntity( pParkedOwner );
    }
}

bool AiSpawnRequest::executeCopDam() {
    // FUN_00922490
    AiPool *pPool = gpAI->getAIPool();
    AiPoolTraffic::Template *pTemplate = pPool->getTraffic().findLoadedTemplate(
        AiPoolTraffic::kMandatoryCarID );
    pCarState =
        ( pTemplate != nullptr )
            ? pPool->installVehicle( pTemplate, pAiVehicle, false, spawnMatrix )
            : nullptr;
    bPolice = ( pCarState != nullptr );
    if ( pCarState == nullptr ) {
        pPool->releaseVehicleSlot( pAiVehicle );
        return false;
    }
    return true;
}

void AiSpawnRequest::finalizeCopDam() {
    // FUN_009227d0
    const Matrix4x4f_t frame = LiftSpawnMatrix( pCarState, spawnMatrix );
    PhysicsVehicle *pPhysics = pCarState->getPhysicsVehicle();
    pPhysics->setCopDam( true );
    pPhysics->setTrafficBody( false );
    {
        PhysicsLock lock;
        pPhysics->resetToTransform( frame, true );
    }
    pCarState->getWorldMatrix() = frame;
    pAiVehicle->initializeCopDam( pCarState );
    gpAI->getAIPool()->addVehicle( pAiVehicle );
    if ( pCarState != nullptr && pAiVehicle != nullptr ) {
        pCarState->setAIController( pAiVehicle );
    }
    gAiCopMng.incrementNumPoliceDams();
}

void AiSpawnRequest::execute() {
    // FUN_00922740
    if ( state != ASS_Ready ) {
        return;
    }
    HitchTrace( "spawn.execute.begin" );
    state = ASS_Executing;

    bool bSuccess = false;
    switch ( kind ) {
    case ASK_Traffic:
        bSuccess = executeTraffic();
        break;
    case ASK_Parked:
        bSuccess = executeParked();
        break;
    case ASK_Bot:
        bSuccess = executeBot();
        break;
    case ASK_CopDam:
        bSuccess = executeCopDam();
        break;
    case ASK_Network:
        bSuccess = executeNetwork();
        break;
    default:
        state = ASS_Idle;
        return;
    }

    if ( !bSuccess ) {
        state = ASS_Idle;
        return;
    }

    if ( pCarState != nullptr && pCarState->getVehicleInstance() != nullptr ) {
        pCarState->getVehicleInstance()->setShouldDraw( false );
    }
    HitchTrace( "spawn.execute.end" );
    state = ASS_WaitPhysics;
}

bool AiSpawnRequest::peekNetworkSpawnFrame( Matrix4x4f_t &outFrame ) {
    const uint32_t cursor = netMessage.getReadCursor();
    bool bValid = true;
    outFrame = Matrix4x4f_t::Identity();
    if ( bNetSpawnMessage ) {
        AiRoadIt location;
        location.netRead( netMessage );
        const int32_t laneIndex = netMessage.readInteger();
        bValid =
            location.pRoad != nullptr && location.pRoad->pDetail != nullptr;
        if ( bValid ) {
            location.computeFrame( outFrame, laneIndex );
        }
    } else {
        AiVehicleInfo info;
        info.netRead( netMessage );
        outFrame = info.GroundMatrix;
    }
    netMessage.seek( cursor );
    return bValid;
}

bool AiSpawnRequest::executeNetwork() {
    // FUN_00922540
    AiPool *pPool = gpAI->getAIPool();
    const int32_t carID = netMessage.readInteger();
    colorIndex = netMessage.readInteger();
    if ( !bNetSpawnMessage ) {
        netMessage.readFloat();
    }

    AiPoolTraffic::Template *pTemplate =
        pPool->getTraffic().findLoadedTemplate( carID );
    Matrix4x4f_t frame;
    pCarState = nullptr;
    if ( pTemplate == nullptr ) {
        OTDU_LOG_DEBUG( "net spawn netid 0x%08X car %d skipped: template not "
                        "loaded\n",
                        netID, carID );
    } else if ( !peekNetworkSpawnFrame( frame ) ) {
        OTDU_LOG_DEBUG( "net spawn netid 0x%08X car %d skipped: road not "
                        "streamed\n",
                        netID, carID );
    } else {
        pCarState =
            pPool->installVehicle( pTemplate, pAiVehicle, false, frame );
    }
    if ( pCarState == nullptr ) {
        pPool->releaseVehicleSlot( pAiVehicle );
        return false;
    }
    pCarState->setNetOwner( pNetOwner, netID );
    return true;
}

bool AiSpawnRequest::executeTraffic() {
    // FUN_009225e0
    AiPool *pPool = gpAI->getAIPool();
    AiPoolTraffic &traffic = pPool->getTraffic();

    pCarState = nullptr;
    if ( bPolice ) {
        AiPoolTraffic::Template *pTemplate =
            traffic.findLoadedTemplate( AiPoolTraffic::kMandatoryCarID );
        if ( pTemplate != nullptr ) {
            pCarState = pPool->installVehicle( pTemplate, pAiVehicle, false,
                                               spawnMatrix );
        }
        bPolice = ( pCarState != nullptr );
        if ( pCarState != nullptr ) {
            pCarState->getPhysicsVehicle()->setTrafficBody( false );
        }
    }

    if ( pCarState == nullptr ) {
        const int32_t zone = roadIt.getEntity()->DensityZoneIndice;
        AiPoolTraffic::Template *pTemplate =
            traffic.pickTemplateForSpawn( zone, false );
        if ( pTemplate != nullptr ) {
            pCarState = pPool->installVehicle( pTemplate, pAiVehicle, false,
                                               spawnMatrix );
        }
    }

    if ( pCarState == nullptr ) {
        pPool->releaseVehicleSlot( pAiVehicle );
        return false;
    }

    pCarState->getWorldMatrix() = spawnMatrix;
    Matrix4x4f_t boundingBox;
    pCarState->retrieveBoundingBox( boundingBox );

    for ( GameObject *pObject = gGameObjectDico.getFirstObject();
          pObject != nullptr; pObject = pObject->getNextInDico() ) {
        if ( pObject->getID() == pCarState->getID() ||
             pObject->getParentID() == pCarState->getID() ) {
            continue;
        }

        Matrix4x4f_t otherBox;
        pObject->retrieveBoundingBox( otherBox );
        if ( TestOrientedBoxesOverlap( boundingBox, otherBox ) ) {
            if ( pAiVehicle->getTemplate() != nullptr ) {
                pPool->releaseTemplateCar( pAiVehicle );
            }
            pPool->releaseVehicleSlot( pAiVehicle );
            pCarState = nullptr;
            return false;
        }
    }
    return true;
}

void AiSpawnRequest::tick( const bool bCancel ) {
    // FUN_00922ee0
    switch ( state ) {
    case ASS_WaitResource:
        if ( pBotResource != nullptr && pBotResource->isLoaded() ) {
            state = ASS_Ready;
            execute();
        } else if ( pBotResource == nullptr ) {
            gpAI->getAIPool()->releaseVehicleSlot( pAiVehicle );
            state = ASS_Idle;
        }
        break;
    case ASS_WaitPhysics:
        if ( bCancel ) {
            gpAI->getAIPool()->addVehicle( pAiVehicle );
            state = ASS_Idle;
        } else {
            HitchTrace( "spawn.finalize.begin" );
            state = ASS_Finalized;
            finalize();
            HitchTrace( "spawn.finalize.end" );
        }
        break;
    case ASS_Finalized:
        if ( pCarState != nullptr &&
             pCarState->getVehicleInstance() != nullptr ) {
            pCarState->getVehicleInstance()->setShouldDraw( true );
        }
        state = ASS_Idle;
        break;
    default:
        break;
    }
}

void AiSpawnRequest::flush() {
    // FUN_00922f80
    while ( state != ASS_Idle ) {
        if ( state == ASS_WaitResource ) {
            if ( pBotResource != nullptr ) {
                while ( !pBotResource->isLoaded() ) {
                    gpFile->tick( 0.0f, 0.0f );
                }
                pBotResource->unload();
                gpCarState->releaseResourceEntry( pBotResource );
                pBotResource = nullptr;
            }
            gpAI->getAIPool()->releaseVehicleSlot( pAiVehicle );
            state = ASS_Idle;
            break;
        }
        tick( true );
    }
}

void AiSpawnRequest::finalize() {
    // FUN_00922e90
    switch ( kind ) {
    case ASK_Traffic:
        finalizeTraffic();
        break;
    case ASK_Parked:
        finalizeParked();
        break;
    case ASK_Bot:
        finalizeBot();
        break;
    case ASK_CopDam:
        finalizeCopDam();
        break;
    case ASK_Network:
        finalizeNetwork();
        break;
    default:
        break;
    }
}

void AiSpawnRequest::finalizeNetwork() {
    // FUN_00922b50
    char colorName[32];
    snprintf( colorName, sizeof( colorName ), "TR_%02d", colorIndex );
    VehicleBase *pDisplay = pCarState->getVehicleInstance();
    if ( pDisplay != nullptr ) {
        pDisplay->setVehiclePartColor( CCP_BodyColor, colorName );
    }
    pAiVehicle->initNetwork( pCarState, netMessage, bNetSpawnMessage );
    pAiVehicle->fastForward( netLatency, gpTimer->GameTotalTime );
    gpAI->getAIPool()->addVehicle( pAiVehicle );
    pCarState->setNetOwner( pNetOwner, netID );
    if ( pCarState != nullptr && pAiVehicle != nullptr ) {
        pCarState->setAIController( pAiVehicle );
    }
    OTDU_LOG_DEBUG( "net spawn netid 0x%08X car %d\n", netID,
                    pCarState->getCarID() );
}

void AiSpawnRequest::finalizeTraffic() {
    // FUN_009229c0
    if ( !bPolice ) {
        applyRandomTrafficColor();
    }
    pCarState->getWorldMatrix() = spawnMatrix;
    const uint32_t randomSeed = pAiVehicle->getRandom().getSeed();

    if ( bPolice ) {
        pAiVehicle->initializeCop( pCarState, roadIt, lane );
    } else {
        pAiVehicle->initialize( eAiVehicleCategory::AVC_Traffic, pCarState,
                                roadIt, lane, 2, 0, 0, 0, false );
    }

    sendSpawnTraffic( randomSeed );

    gpAI->getAIPool()->addVehicle( pAiVehicle );
    if ( pCarState != nullptr && pAiVehicle != nullptr ) {
        pCarState->setAIController( pAiVehicle );
    }
}

void AiSpawnRequest::sendSpawnTraffic( const uint32_t randomSeed ) {
    // FUN_009229c0
    CP2PGameService *pService = gpCP2PGameService;
    P2PPlayer *pLocal =
        ( pService != nullptr ) ? pService->getLocalPlayer() : nullptr;
    if ( pLocal == nullptr ) {
        return;
    }
    pCarState->setNetOwner( pLocal, 0u );
    edStore &message = gGameObjectDico.beginNetMessage();
    message.writeInteger( int32_t( pCarState->getNetID() ) );
    message.writeByte( GameObjectDico::NA_SpawnTraffic );
    message.writeInteger( pCarState->getResource()->CarID );
    message.writeInteger( pCarState->getColorID() );
    roadIt.netWrite( message );
    message.writeInteger( lane );
    message.writeInteger( int32_t( randomSeed ) );
    gGameObjectDico.sendNetMessage( nullptr );
    gGameObjectDico.getNetCounters().SpawnsSent++;
}

void AiSpawnRequest::applyRandomTrafficColor() {
    // FUN_00921ff0
    RandomGen &random = gpAI->getAIPool()->getRandom();
    const int32_t carID = pCarState->getCarID();

    int32_t color = 0;
    bool bHasColor = false;
    const int32_t numColors = gpDatabase->getNumColors( carID );
    if ( numColors > 0 ) {
        const int32_t index = RandomRange( random, 0, numColors - 1 );
        const DBEntryCarColor *pColor =
            gpDatabase->getColorByIndex( carID, index );
        const char *pName =
            ( pColor != nullptr ) ? pColor->ColorID1.pAsString : nullptr;
        if ( pName != nullptr && strlen( pName ) >= 2 ) {
            color = std::clamp( atoi( pName + strlen( pName ) - 2 ),
                                kMinTrafficColor, kMaxTrafficColor );
            bHasColor = true;
        }
    }
    if ( !bHasColor ) {
        color = RandomRange( random, kMinTrafficColor, kMaxTrafficColor );
    }

    char colorName[32];
    snprintf( colorName, sizeof( colorName ), "TR_%02d", color );
    VehicleBase *pDisplay = pCarState->getVehicleInstance();
    if ( pDisplay != nullptr ) {
        pDisplay->setVehiclePartColor( CCP_BodyColor, colorName );
    }
    pCarState->colorID = color;

    if ( pDisplay != nullptr &&
         pDisplay->getType() == VehicleBase::eType::VBT_TrafficCar ) {
        static_cast<VehicleTraffic *>( pDisplay )
            ->setLogoVariant( RandomRange( random, 0, 2 ) );
    }
}
