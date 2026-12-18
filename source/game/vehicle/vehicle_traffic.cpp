#include "shared.h"
#include "vehicle_traffic.h"
#include "core/frame_hitch_tracker.h"

#include <chrono>
#include <unordered_map>

#include "bank_vehicle.h"
#include "car_state.h"
#include "physics/vehicle/physics_vehicle.h"

#include "render/2db.h"
#include "render/instance.h"
#include "render/material.h"
#include "render/render_context.h"

#include "gs_car_state.h"
#include "gs_car_common.h"
#include "gs_car_display.h"

#include "render/camera/gs_camera.h"
#include "render/gs_render.h"

#include "world/weather/gs_weather.h"

#include "core/maths_helper.h"

namespace {
    // OTDU_ADDITION: HiearchyNode::findChild walks the whole pNext chain (every
    // node of the hierarchy) per lookup. Setting up a traffic vehicle does ~25
    // lookups, so build a hashcode -> node map once per hierarchy instead.
    using HierarchyNodeMap = std::unordered_map<uint64_t, HiearchyNode *>;

    HiearchyNode *FindNodeInHierarchyMap( const HierarchyNodeMap &nodeMap,
                                          uint64_t hashcode ) {
        auto it = nodeMap.find( hashcode );
        return ( it != nodeMap.end() ) ? it->second : nullptr;
    }
} // namespace

static constexpr int32_t kTrafficNumMaterials = 29;
static constexpr const char kTrafficMaterialNames[kTrafficNumMaterials][0x10] =
    { // DAT_00f7cc58
        "TIRES", "HO",  "RO",  "CHASSIS", "BODY", "F",   "R",   "FL",
        "FR",    "RL",  "RR",  "ML",      "MR",   "BF",  "BR",  "BFL",
        "BFR",   "BRL", "BRR", "DF",      "DR",   "DRL", "DRR", "DFL",
        "DFR",   "SP1", "SP2", "SP3",     "SP4" };

static constexpr int32_t kTrafficNumPrimitives = 0x16;
static constexpr const char *kTrafficPrimitiveNames[kTrafficNumPrimitives] = {
    // DAT_00f7cb50
    "D_CAR",   "D_SHADOW", "D_SPLANE", "BODY_LR", "DISC_FL",  "DISC_FR",
    "DISC_RL", "DISC_RR",  "WLR_FL",   "WLR_FR",  "WLR_RL",   "WLR_RR",
    "FORK_FL", "FORK_FR",  "FORK_RL",  "FORK_RR", "D_SPLANB", "RIM_L1",
    "RIM_L2",  "RIM_R1",   "RIM_R2",   "PERSO" };

static uint64_t gTrafficMatHashes[kTrafficNumMaterials * 2]; // DAT_010c4608
static bool bInitializedTrafficMatHashes = false;            // DAT_010e74a5
static uint64_t gTrafficGlassMatHashes[4];                   // DAT_010c45e8

static constexpr float
    kVehicleTrafficLODDistances[VehicleBase::eLOD::VBL_Count] =
        { // DAT_00f7ce28
            500.0f, 60.0f, 30.0f, 0.0f, 0.0f };

static uint64_t gGyroHashcode = 0;             // DAT_010c45e0
static constexpr float FLOAT_00f7ce3c = 0.15f; // DAT_00f7ce3c
static bool DAT_016a2d2e = false;              // DAT_016a2d2e

VehicleTraffic::VehicleTraffic()
    : VehicleBase(),
      pMaterialLogo( nullptr ),
      pMaterialGyro( nullptr ),
      shaderParameterScalars( Eigen::Vector4f::Zero() ),
      pRemorkNode( nullptr ),
      pBeneNode( nullptr ),
      pSplanBNode( nullptr ),
      pMemoryPool( nullptr ),
      bEnableGyro( false ),
      bHasBeenDamaged( false ) {
    // FUN_008c2410
    shaderSetup.setFlags( 0x103 );

    static constexpr uint64_t kShaderHashcodes[kNumShaderParams] = {
        0x183157b81c6c7357, 0x1b38348331d3942a, 0xc288dfc455ae5ef8,
        0xb39c35015789e65c, 0x69f07f72719bf862, 0xcab12190a00d5c4e };

    for ( int32_t i = 0; i < kNumShaderParams; i++ ) {
        pShaderParams[i].ShaderHashcode = kShaderHashcodes[i];
        pShaderParams[i].pMaterial = nullptr;
        pShaderParams[i].ParameterID = 0xdf;
        pShaderParams[i].pParameters = shaderParameterScalars.data();
        pShaderParams[i].NumParameters = 1;
        pShaderParams[i].bBindToPixelShader = false;
    }

    shaderSetup.bindParameters( pShaderParams.data(), kNumShaderParams );

    pMaterialInstances.fill( nullptr );
    pMaterialInstances2.fill( nullptr );
    bUseDamagedMaterial.fill( false );
    policeGyroRedNodes.fill( nullptr );
    policeGyroGreenNodes.fill( nullptr );
    policeGyroBlueNodes.fill( nullptr );
    policeGyroAlphaNodes.fill( nullptr );
    pPoliceGyroGateNode = nullptr;
}

VehicleTraffic::~VehicleTraffic() {
    // FUN_008c23c0
}

void VehicleTraffic::initialize() {
    // FUN_008c4050
    reset();
    VehicleBase::setupLights();
    VehicleTraffic::InitializeMaterialHashes();
}

void VehicleTraffic::reset() {
    // FUN_008c23a0
    VehicleBase::reset();
    pMaterialLogo = nullptr;
}

void VehicleTraffic::tick( float param_2, float param_3 ) {
    // FUN_008c2670
    if ( bVisible && bValidPosition ) {
        updateLOD( kVehicleTrafficLODDistances );
        updateDamageLogic();
        applyLOD();
        setFlareValue( eFlareType::FT_Reverse, 0.0f );

        float fVar2 = pCarState->getBody()->bIsBraking ? 1.0f : 0.0f;
        setFlareValue( VehicleBase::eFlareType::FT_Brake, fVar2 );

        fVar2 = pCarState->getBody()->bIndicatingLeft ? 1.0f : 0.0f;
        setFlareValue( VehicleBase::eFlareType::FT_BlinkL, fVar2 );

        fVar2 = pCarState->getBody()->bIndicatingRight ? 1.0f : 0.0f;
        setFlareValue( VehicleBase::eFlareType::FT_BlinkR, fVar2 );

        fVar2 = pCarState->getBody()->bHeadlightsOn ? 1.0f : 0.0f;
        setFlareValue( VehicleBase::eFlareType::FT_Headlights, fVar2 );

        fVar2 = pCarState->getBody()->bHeadlightsOn ? 1.0f : 0.0f;
        setFlareValue( VehicleBase::eFlareType::FT_HeadlightsRear, fVar2 );

        fVar2 = pCarState->getBody()->bHazardLightsOn ? 1.0f : 0.0f;
        setFlareValue( VehicleBase::eFlareType::FT_Warnings, fVar2 );

        bEnableGyro = pCarState->getBody()->bPoliceGyroEnabled;

        for ( uint32_t i = 0; i < kNumFlares; i++ ) {
            if ( bLightEnabled[i] ) {
                eFlareType EVar1 = (eFlareType)i;
                setFlareValue( EVar1, 0.0f );
            }
        }

        if ( bPaintChange ) {
            onPaintChanged();
        }

        if ( pMaterialGyro != nullptr ) {
            updateGyro( param_3 );
        }
    }

    updateRendering( param_2, param_3 );
}

void VehicleTraffic::onEvent( CarState *param_1,
                              float param_2,
                              void *param_3 ) {
    // FUN_008c4250
    if ( displayInstances.empty() || displayInstances[0].pNode == nullptr ) {
        return;
    }

    if ( bNeedToUnstream ) {
        return;
    }

    PhysicsVehicle *pPhysicsVehicle = param_1->getPhysicsVehicle();
    if ( pPhysicsVehicle == nullptr || !pPhysicsVehicle->isActive() ) {
        return;
    }

    updateBodyAndWheelsTransform( param_1, param_2 );
    updateAttachments();

    if ( pCarState->getBody()->bHasBrokenPart == false ) {
        updateVisibilityFlag( kVehicleTrafficLODDistances[0] );
        if ( bVisible == false ) {
            return;
        }
    } else {
        bVisible = true;
    }

    param_1->retrieveLights( &mainLight, &mainLightInterior );

    shaderParameterScalars.x() = currentEnvFactor;
    shaderParameterScalars.z() = currentEnvFactorBackFace;

    if ( gpWeather->isConfigDirty() ) {
        gpWeather->updateActiveConfig();
    }

    mainLight.Direction = gpWeather->getActiveWeatherConfig().getSunDirection();

    bLightsDirty = true;
    bUseHQInterior = true;
}

void VehicleTraffic::InitializeMaterialHashes() {
    // FUN_008c1300
    if ( bInitializedTrafficMatHashes ) {
        return;
    }

    for ( int32_t i = 0; i < kTrafficNumMaterials; i++ ) {
        std::string local_10 = "P_";
        local_10 += kTrafficMaterialNames[i];

        gTrafficMatHashes[i * 2 + 0] =
            GetIdentifier64bit( kTrafficMaterialNames[i] );
        gTrafficMatHashes[i * 2 + 1] = GetIdentifier64bit( local_10.c_str() );
    }

    gTrafficGlassMatHashes[0] = GetIdentifier64bit( "GLASS_F" );
    gTrafficGlassMatHashes[1] = GetIdentifier64bit( "GLASS_R" );
    gTrafficGlassMatHashes[2] = GetIdentifier64bit( "GLASS_ML" );
    gTrafficGlassMatHashes[3] = GetIdentifier64bit( "GLASS_MR" );

    bInitializedTrafficMatHashes = true;
}

void VehicleTraffic::setModelMatrix( Matrix4x4f_t &matrix ) {
    // FUN_008c3a30
    if ( bNeedToUnstream ) {
        return;
    }

    propagateNodeTransform( 0u, matrix, 2 );

    if ( displayInstances[1].pNode != nullptr ) {
        propagateShadowDummyTransform( matrix );
    }

    setRVModelMatrix( matrix );
    setShadowPlaneMatrix( matrix );

    if ( pRemorkNode != nullptr ) {
        updateRemorkMatrix();
    }
}

void VehicleTraffic::applyLOD() {
    // FUN_008c21e0
    eLOD DVar1 = currentLOD;
    eLOD DVar3 = DVar1;
    if ( !pCarState->getBody()->bHasBrokenPart && !bHasBeenDamaged &&
         2 < DVar1 ) {
        DVar3 = eLOD::VBL_Lvl2;
    }

    if ( displayInstances[3].pNode != nullptr ) {
        if ( DVar1 == eLOD::VBL_Lvl0 ) {
            displayInstances[0].pNode->setAndPropagateFlags( 4 );
        } else {
            if ( DVar3 < 3 ) {
                displayInstances[0].pNode->setAndPropagateFlags( 4 );
                displayInstances[3].pNode->unsetAndPropagateFlags( 4 );

                if ( displayInstances[0x15].pNode != nullptr ) {
                    displayInstances[0x15].pNode->unsetAndPropagateFlags( 4 );
                }
            } else {
                displayInstances[0].pNode->unsetAndPropagateFlags( 4 );
                displayInstances[3].pNode->setAndPropagateFlags( 4 );
            }

            if ( ( DVar1 == eLOD::VBL_Lvl3 ) || ( DVar1 == eLOD::VBL_Lvl4 ) ) {
                displayInstances[4].pNode->unsetAndPropagateFlags( 4 );
                displayInstances[5].pNode->unsetAndPropagateFlags( 4 );
                displayInstances[6].pNode->unsetAndPropagateFlags( 4 );
                displayInstances[7].pNode->unsetAndPropagateFlags( 4 );

                if ( displayInstances[8].pNode != nullptr ) {
                    displayInstances[8].pNode->setAndPropagateFlags( 4 );
                }
                if ( displayInstances[9].pNode != nullptr ) {
                    displayInstances[9].pNode->setAndPropagateFlags( 4 );
                }
                if ( displayInstances[10].pNode != nullptr ) {
                    displayInstances[10].pNode->setAndPropagateFlags( 4 );
                }
                if ( displayInstances[0xb].pNode != nullptr ) {
                    displayInstances[0xb].pNode->setAndPropagateFlags( 4 );
                }
            } else if ( ( DVar1 == eLOD::VBL_Lvl1 ) ||
                        ( DVar1 == eLOD::VBL_Lvl2 ) ) {
                if ( displayInstances[8].pNode != nullptr ) {
                    displayInstances[8].pNode->unsetAndPropagateFlags( 4 );
                }
                if ( displayInstances[9].pNode != nullptr ) {
                    displayInstances[9].pNode->unsetAndPropagateFlags( 4 );
                }
                if ( displayInstances[10].pNode != nullptr ) {
                    displayInstances[10].pNode->unsetAndPropagateFlags( 4 );
                }
                if ( displayInstances[0xb].pNode != nullptr ) {
                    displayInstances[0xb].pNode->unsetAndPropagateFlags( 4 );
                }
            }

            if ( displayInstances[0x11].pNode != nullptr ) {
                displayInstances[0x11].pNode->unsetAndPropagateFlags( 4 );
            }

            if ( displayInstances[0x12].pNode != nullptr ) {
                displayInstances[0x12].pNode->unsetAndPropagateFlags( 4 );
            }

            if ( displayInstances[0x13].pNode != nullptr ) {
                displayInstances[0x13].pNode->unsetAndPropagateFlags( 4 );
            }

            if ( displayInstances[0x14].pNode != nullptr ) {
                displayInstances[0x14].pNode->unsetAndPropagateFlags( 4 );
            }
        }
    }
}

void VehicleTraffic::draw() {
    // FUN_008c3310
    if ( !bShouldDraw || !bVisible || !bValidPosition || bNeedToUnstream ||
         displayInstances.empty() || displayInstances[0].pNode == nullptr ||
         ( ( gpCamera->getActiveCamera()->getFlags() & 1 ) == 0 &&
           pCarState->FUN_00406ce0() ) ) {
        return;
    }
    VehicleBase::draw();

    eRenderPass iVar3 = getRenderPassWithAlpha();
    RenderScene *peVar1 = gpRender->getRenderPassAtIndex( iVar3 ).pScene;
    if ( alphaSlotIndex == -1 || bAlphaCacheInUse == false ) {
        peVar1->enqueueDynamicHiearchy( getNodeByIndex( 0 ) );
    } else {
        for ( Instance *pAlphaInstance : alphaInstances ) {
            peVar1->enqueueDynamicInstance( pAlphaInstance );
        }
    }
    if ( bDisableShadow == false ) {
        HiearchyNode *peVar4 = getNodeByIndex( 2 );
        if ( peVar4 != nullptr ) {
            iVar3 = getRenderPassWithAlpha();
            peVar4 = getNodeByIndex( 2 );
            gpRender->getRenderPassAtIndex( iVar3 )
                .pScene->enqueueDynamicHiearchy( peVar4 );
        }
        if ( pRemorkNode != nullptr ) {
            peVar4 = getNodeByIndex( 0x10 );
            if ( peVar4 != nullptr ) {
                gpRender->getRenderPassAtIndex( iVar3 )
                    .pScene->enqueueDynamicHiearchy( peVar4 );
            }
        }
    }
}

void VehicleTraffic::unstream() {
    // FUN_008c3ef0
    VehicleBase::unstream();
    resetGyroResources();

    pRemorkNode = nullptr;
    pBeneNode = nullptr;
    if ( pSplanBNode != nullptr ) {
        bodyResource.Collection3D.uninstantiate( pSplanBNode );
        pSplanBNode = nullptr;
    }

    if ( bodyResource.pResourceBank != nullptr &&
         bodyResource.pResourceBank->isLoaded() ) {
        removeShaderSetup( displayInstances[0].pNode, &shaderSetup );
        if ( pParentNode != nullptr ) {
            removeLightSetup( pParentNode );
            bodyResource.Collection3D.uninstantiate( pParentNode );
            pParentNode = nullptr;
        }

        bodyResource.release( bShared );

        if ( gpCarState != nullptr && pCarState != nullptr ) {
            gpCarState->unregisterCallback( pCarState, this );
            pCarState = nullptr;
        }
        if ( bShared == false ) {
            bodyResource.pResourceBank->unload();
        } else {
            bodyResource.pResourceBank = nullptr;
            interiorResource.pResourceBank = nullptr;
            wheelsFront.pResourceBank = nullptr;
            wheelsRear.pResourceBank = nullptr;
        }

        for ( int32_t iVar6 = 0; iVar6 < kTrafficNumMaterials; iVar6++ ) {
            if ( pMaterialInstances2[iVar6] != nullptr ) {
                bodyResource.Collection2D.unregister2DM( &materials[iVar6] );
                materials[iVar6].destroy();

                pMaterialInstances2[iVar6] = nullptr;
                pMaterialInstances[iVar6] = nullptr;
            }
        }

        if ( pMemoryPool != nullptr ) {
            gpCarDisplay->releaseTrafficMaterial( pMemoryPool );
            pMemoryPool = nullptr;
        }
    }

    particles.setState( true );
    reset();
}

void VehicleTraffic::instantiate( CarState *pCarState,
                                  StreamedInBankVehicle *pExterior ) {
    // FUN_008c4340
    bNeedToUnstream = false;
    bShared = pCarState->getOwner() == CarState::eOwner::CSO_Traffic;
    pRimsRearBank = nullptr;
    pRimsFrontBank = nullptr;
    pExteriorBank = pExterior;
    pInteriorBank = nullptr;
    bodyResource.pResourceBank = pExterior->pBankInstance;
    interiorResource.pResourceBank = nullptr;
    wheelsFront.pResourceBank = nullptr;
    wheelsRear.pResourceBank = nullptr;
    this->pCarState = pCarState;
    bLightsDirty = true;
    bInitialized = false;
    pMaterialGyro = nullptr;
    policeGyroRedNodes.fill( nullptr );
    policeGyroGreenNodes.fill( nullptr );
    policeGyroBlueNodes.fill( nullptr );
    policeGyroAlphaNodes.fill( nullptr );
    pPoliceGyroGateNode = nullptr;

    bool bVar2 = instantiateGeometry();
    if ( bVar2 ) {
        {
            ScopedHitchTrace traceHierarchy( "traf.hierarchy", 2.0 );
            setupHiearchy();
        }
        bInitialized = true;
        pMemoryPool = nullptr;
        {
            ScopedHitchTrace traceMaterials( "traf.materials", 2.0 );
            setupMaterials();
        }
        {
            ScopedHitchTrace traceFUN( "traf.setup", 2.0 );
            FUN_008c2a80();
        }
    }
    uint64_t uVar5 = GetIdentifier64bit( "GYRO" );
    gGyroHashcode = uVar5;

    RenderFile::Section *peVar3 = bodyResource.Resource2DM.getMaterial( uVar5 );

    Material *peVar4 = nullptr;
    if ( peVar3 != nullptr ) {
        peVar4 = (Material *)( peVar3 + 1 );
    }
    pMaterialGyro = peVar4;
    bEnableGyro = false;
    bLightEnabled.fill( false );

    {
        ScopedHitchTrace traceFlares( "traf.flares", 2.0 );
        setupFlares();
    }
    if ( displayInstances[0].pInstance != nullptr ) {
        for ( HiearchyNode *peVar2 = displayInstances[0].pNode;
              peVar2 != nullptr; peVar2 = peVar2->pNext ) {
            if ( peVar2->pInstance != nullptr ) {
                peVar2->pInstance->addSetupToGraph( &shaderSetup );
            }
        }
    }
    {
        ScopedHitchTrace traceLogo( "traf.logo", 2.0 );
        setupLogo();
    }
}

bool VehicleTraffic::instantiateGeometry() {
    // FUN_008c3470
    if ( bodyResource.pResourceBank != nullptr &&
         bodyResource.pResourceBank->isLoaded() ) {

        ScopedHitchTrace traceGeom( "traf.geometry", 2.0 );
        bool bVar4 = bodyResource.loadResources2D( bShared );
        bool bVar5 = bodyResource.loadResources3D( bShared );
        if ( bVar4 && bVar5 ) {
            bodyResource.Resource3DD.bindMaterialsBank(
                &bodyResource.Resource2DM );
        }

        if ( pCarState != nullptr ) {
            gpCarState->registerCallback( pCarState, this, nullptr );
            pCarState->getBody()->Name = bodyResource.pResourceBank->getName();
        }

        return true;
    }

    pCarState = nullptr;
    return false;
}

void VehicleTraffic::setupHiearchy() {
    // FUN_008c4070
    bHasBeenDamaged = false;
    type = eType::VBT_TrafficCar;
    numHiearchyNodes = kTrafficNumPrimitives;

    uint64_t uVar12 = GetIdentifier64bit( kTrafficPrimitiveNames[0] );
#if defined( OTDU_SWITCH )
    uint64_t traceNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch() )
            .count() );
#endif
    HiearchyNode *peVar3 = bodyResource.Collection3D.instantiate( uVar12 );
    pParentNode = peVar3;
#if defined( OTDU_SWITCH )
    {
        // Split point 1: Collection3D.instantiate alone (the recursive
        // hierarchy instantiate + findNode over all registered 3DDs).
        const uint64_t nowNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch() )
                .count() );
        if ( nowNs - traceNs >= 2000000ull ) {
            HitchTrace( "traf.hier.collect_instantiate",
                        uint32_t( ( nowNs - traceNs ) / 100000 ) );
        }
        traceNs = nowNs;
    }
#endif

    HierarchyNodeMap hierarchyMap;
    if ( pParentNode != nullptr ) {
        for ( HiearchyNode *pIt = pParentNode; pIt != nullptr;
              pIt = pIt->pNext ) {
            if ( pIt->pInstance != nullptr ) {
                hierarchyMap.emplace( pIt->pInstance->getHashcode(), pIt );
            }
        }
    }
#if defined( OTDU_SWITCH )
    {
        const uint64_t nowNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch() )
                .count() );
        if ( nowNs - traceNs >= 2000000ull ) {
            HitchTrace( "traf.hier.mapbuild",
                        uint32_t( ( nowNs - traceNs ) / 100000 ) );
        }
        traceNs = nowNs;
    }
#endif

    displayInstances.resize( numHiearchyNodes );
    // Log each missing primitive only once per process: traffic spawns happen
    // every few seconds and a warning per spawn means a synchronous log line
    // (nxlink/SD) per missing node per spawn — on Switch that's a hitch.
    static bool sbMissingPrimitiveLogged[kTrafficNumPrimitives] = {};
    for ( int32_t i = 0; i < kTrafficNumPrimitives; i++ ) {
        uVar12 = GetIdentifier64bit( kTrafficPrimitiveNames[i] );

        displayInstances[i].pNode =
            FindNodeInHierarchyMap( hierarchyMap, uVar12 );
        if ( displayInstances[i].pNode != nullptr ) {
            displayInstances[i].InstanceMatrix =
                displayInstances[i].pNode->TransformMatrix;
            displayInstances[i].pInstance =
                displayInstances[i].pNode->pInstance;
        } else if ( !sbMissingPrimitiveLogged[i] ) {
            sbMissingPrimitiveLogged[i] = true;
            OTDU_LOG_WARN( "Failed to find node '%s' (hashcode %llu)\n",
                           kTrafficPrimitiveNames[i], uVar12 );
        }
    }
#if defined( OTDU_SWITCH )
    {
        const uint64_t nowNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch() )
                .count() );
        if ( nowNs - traceNs >= 2000000ull ) {
            HitchTrace( "traf.hier.findchild",
                        uint32_t( ( nowNs - traceNs ) / 100000 ) );
        }
        traceNs = nowNs;
    }
#endif

    if ( !bNeedToUnstream ) {
        for ( uint32_t iVar4 = 0; iVar4 < kMaxNumWheels; iVar4++ ) {
            HiearchyNode *peVar3 = displayInstances[0xc + iVar4].pNode;
            if ( peVar3 != nullptr ) {
                Instance *iVar1 = peVar3->pInstance;
                if ( iVar1 != nullptr ) {
                    auto &modelMat = iVar1->getModelMatrix();
                    // local_54.Scalars[0][0] = (iVar1->Matrix).Scalars[3][3];
                    // TODO: Probably missing something in context
                    pWheelOffsets[iVar4] = modelMat( 3, 1 );
                }
            }
        }
    }

    Matrix4x4f_t identity = Matrix4x4f_t::Identity();
    setModelMatrix( identity );

    HiearchyNode *peVar5 =
        ( !bNeedToUnstream ) ? displayInstances[0].pNode : nullptr;

    if ( peVar5->pParent != nullptr ) {
        Instance *peVar3 = peVar5->pParent->pInstance;

        Matrix4x4f_t local_50 =
            peVar5->TransformMatrix * peVar3->getModelMatrix();
        peVar5->pInstance->setModelMatrix( local_50 );
    } else {
        peVar5->pInstance->setModelMatrix( peVar5->TransformMatrix );
    }

    peVar5->pInstance->calculateBiggestScale();
    peVar5->pInstance->calculateDeterminant();
    peVar5->propagateTransformMatrices();

    instantiateShadowPlane();
#if defined( OTDU_SWITCH )
    {
        const uint64_t nowNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch() )
                .count() );
        if ( nowNs - traceNs >= 2000000ull ) {
            HitchTrace( "traf.hier.shadowplane",
                        uint32_t( ( nowNs - traceNs ) / 100000 ) );
        }
        traceNs = nowNs;
    }
#endif
    setupAttachments( hierarchyMap );
#if defined( OTDU_SWITCH )
    {
        const uint64_t nowNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch() )
                .count() );
        if ( nowNs - traceNs >= 2000000ull ) {
            HitchTrace( "traf.hier.attachments",
                        uint32_t( ( nowNs - traceNs ) / 100000 ) );
        }
    }
#endif
}

void VehicleTraffic::setupAttachments( const HierarchyNodeMap &hierarchyMap ) {
    // FUN_008c1af0
    uint64_t uVar7 = GetIdentifier64bit( "REMORK" ); // DAT_00f14ac4
    HiearchyNode *peVar3 = FindNodeInHierarchyMap( hierarchyMap, uVar7 );
    pRemorkNode = peVar3;

    uVar7 = GetIdentifier64bit( "BENE_LR" ); // DAT_00f14abc
    peVar3 = FindNodeInHierarchyMap( hierarchyMap, uVar7 );
    pBeneNode = peVar3;

    uVar7 = GetIdentifier64bit( "D_SPLANB" ); // DAT_00f14ab0
    peVar3 = FindNodeInHierarchyMap( hierarchyMap, uVar7 );
    pSplanBNode = peVar3;

    displayInstances[0x10].pNode = peVar3;
    if ( peVar3 != nullptr ) {
        peVar3->Flags |= 1;
        displayInstances[0x10].InstanceMatrix =
            displayInstances[0x10].pNode->TransformMatrix;

        float fVar1 = displayInstances[0x10].InstanceMatrix( 3, 1 );
        float fVar2 = displayInstances[0x10].InstanceMatrix( 3, 3 );

        displayInstances[0x10].InstanceMatrix( 3, 0 ) = 0.0f;
        displayInstances[0x10].InstanceMatrix( 3, 1 ) = fVar1;
        displayInstances[0x10].InstanceMatrix( 3, 2 ) = 0.0f;
        displayInstances[0x10].InstanceMatrix( 3, 3 ) = fVar2;

        displayInstances[0x10].pInstance =
            displayInstances[0x10].pNode->pInstance;
    }
}

void VehicleTraffic::setupMaterials() {
    // FUN_008c2c00
    pMaterialInstances.fill( nullptr );
    pMaterialGlassInstances.fill( nullptr );

    uint32_t numMaterials = bodyResource.Resource2DM.getNumMaterials();
    Render2DMHashEntry *pIt = bodyResource.Resource2DM.getHashTableHead();
    for ( uint32_t i = 0; i < numMaterials; i++ ) {
        uint64_t materialHashcode = pIt->Hashcode;
        for ( uint32_t j = 0; j < kTrafficNumMaterials; j++ ) {
            if ( gTrafficMatHashes[j * 2] == materialHashcode ||
                 gTrafficMatHashes[j * 2 + 1] == materialHashcode ) {
                RenderFile::Section *pMaterialSection = pIt->pEntry;
                pMaterialInstances[j] = (Material *)( pMaterialSection + 1 );

                if ( pMaterialInstances[j] != nullptr ) {
                    MaterialParameter *peVar10 =
                        pMaterialInstances[j]->getParameterByIndex( 0 );
                    if ( peVar10 != nullptr &&
                         peVar10->Hashcode != 0x6638348331d66466 ) {
                        pMaterialInstances[j] = nullptr;
                    }
                }
                break;
            }
        }

        for ( int32_t j = 0; j < 4; j++ ) {
            if ( gTrafficGlassMatHashes[j] == materialHashcode ) {
                RenderFile::Section *pMaterialSection = pIt->pEntry;
                pMaterialGlassInstances[j] =
                    (Material *)( pMaterialSection + 1 );
                if ( pMaterialGlassInstances[j] != nullptr ) {
                    MaterialParameter *peVar10 =
                        pMaterialGlassInstances[j]->getParameterByIndex( 0 );
                    if ( peVar10 != nullptr &&
                         peVar10->Flags.pCustomFlags[5] != '\0' ) {
                        peVar10->Flags.NumUVMaps--;
                        peVar10->Flags.pCustomFlags[5] = '\0';

                        MaterialLayer *peVar14 = peVar10->getLayer( 0 );
                        pTexturesGlass[j] =
                            peVar14->pLayerTextures[1].pTextureSection;
                        hashcodesGlass[j] = peVar14->pLayerTextures[1].Hashcode;

                        peVar14->pLayerTextures[1].Hashcode = 0;
                        peVar14->pLayerTextures[1].pTextureSection = nullptr;

                        gpRenderContext->retrieveShadersForMaterial(
                            pMaterialGlassInstances[j], 0 );
                    }
                    break;
                }
            }
        }
    }

    pMemoryPool = gpCarDisplay->allocateTrafficMaterialsFromPool();
    if ( pMemoryPool != nullptr ) {
        uint32_t local_18 = 0;
        for ( uint32_t local_10 = 0; local_10 < kTrafficNumMaterials;
              local_10++ ) {
            bUseDamagedMaterial[local_10] = false;
            if ( pMaterialInstances[local_10] != nullptr ) {
                pMaterialInstances2[local_10] = nullptr;
                Material *peVar9 = Render2DM::Create(
                    reinterpret_cast<uint8_t *>( pMemoryPool ) + local_18,
                    0xabcdeffedcbaabcd, 6, 6, 0x60, 1 );
                pMaterialInstances2[local_10] = peVar9;

                if ( peVar9 != nullptr ) {
                    peVar9->DepthWrite =
                        pMaterialInstances[local_10]->DepthWrite;
                    peVar9->BackfaceCullingMode =
                        pMaterialInstances[local_10]->BackfaceCullingMode;
                    peVar9->AlphaTest = pMaterialInstances[local_10]->AlphaTest;
                    peVar9->AlphaRef = pMaterialInstances[local_10]->AlphaRef;
                    peVar9->SrcBlend = pMaterialInstances[local_10]->SrcBlend;
                    peVar9->DstBlend = pMaterialInstances[local_10]->DstBlend;
                    peVar9->BlendOP = pMaterialInstances[local_10]->BlendOP;
                    peVar9->DiffuseColor =
                        pMaterialInstances[local_10]->DiffuseColor;
                    peVar9->SpecularColor =
                        pMaterialInstances[local_10]->SpecularColor;
                    peVar9->EmissiveColor =
                        pMaterialInstances[local_10]->EmissiveColor;

                    MaterialShaderParameterArray *peVar10 =
                        (MaterialShaderParameterArray *)
                            peVar9->getParameterByIndex( 0 );
                    MaterialParameter *peVar11 =
                        pMaterialInstances[local_10]->getParameterByIndex( 0 );

                    ( peVar10->Flags ).NumPrelight = '\x01';
                    ( peVar10->Flags ).NumUVMaps = ( peVar11->Flags ).NumUVMaps;
                    ( peVar10->Flags ).bUsingNormals = '\x01';
                    ( peVar10->Flags ).pCustomFlags[0] = '\x01';
                    ( peVar10->Flags ).pCustomFlags[1] = '\x01';
                    ( peVar10->Flags ).pCustomFlags[2] =
                        ( peVar11->Flags ).pCustomFlags[2];
                    ( peVar10->Flags ).pCustomFlags[3] =
                        ( peVar11->Flags ).pCustomFlags[3];
                    ( peVar10->Flags ).pCustomFlags[4] =
                        ( peVar11->Flags ).pCustomFlags[4];
                    ( peVar10->Flags ).pCustomFlags[5] =
                        ( peVar11->Flags ).pCustomFlags[5];
                    ( peVar10->Flags ).pCustomFlags[6] =
                        ( peVar11->Flags ).pCustomFlags[6];
                    ( peVar10->Flags ).pCustomFlags[7] =
                        ( peVar11->Flags ).pCustomFlags[7];

                    ( peVar10->Flags ).bUsingTangent = '\x01';
                    ( peVar10->Flags ).bUsingBinormal = '\x01';
                    ( peVar10->Flags ).bUsingReflection = '\x01';
                    ( peVar10->Flags ).bUsingSpecular = '\x01';

                    MaterialShaderParameter *peVar12 =
                        peVar10->getParameterByIndex( 0 );
                    peVar12->Size = 0x10;
                    peVar12->bBindToVS = 1;
                    peVar12->Format = 2;
                    peVar12->Type = 0x7c;

                    peVar12 = peVar10->getParameterByIndex( 1 );
                    peVar12->Size = 0x10;
                    peVar12->bBindToVS = 1;
                    peVar12->Format = 2;
                    peVar12->Type = 0x7a;

                    peVar12 = peVar10->getParameterByIndex( 2 );
                    peVar12->Size = 0x10;
                    peVar12->bBindToVS = 1;
                    peVar12->Format = 2;
                    peVar12->Type = 0x7b;

                    peVar12 = peVar10->getParameterByIndex( 3 );
                    peVar12->Size = 0x10;
                    peVar12->bBindToVS = 1;
                    peVar12->Format = 2;
                    peVar12->Type = 0x1b;

                    peVar12 = peVar10->getParameterByIndex( 4 );
                    peVar12->Size = 0x10;
                    peVar12->bBindToVS = 1;
                    peVar12->Format = 2;
                    peVar12->Type = 0x3e;

                    peVar12 = peVar10->getParameterByIndex( 5 );
                    peVar12->Size = 0x10;
                    peVar12->bBindToVS = 0;
                    peVar12->Format = 2;
                    peVar12->Type = 0x4e;

                    MaterialLayer *peVar14 = peVar10->getLayer( 0 );
                    MaterialLayer *peVar15 = peVar11->getLayer( 0 );

                    for ( int32_t i = 0; i < MaterialLayer::kMaxNumTextures;
                          i++ ) {
                        peVar14->pLayerTextures[i].SamplerAddress[0] =
                            peVar15->pLayerTextures[i].SamplerAddress[0];
                        peVar14->pLayerTextures[i].SamplerAddress[1] =
                            peVar15->pLayerTextures[i].SamplerAddress[1];

                        peVar14->pLayerTextures[i].Hashcode =
                            peVar15->pLayerTextures[i].Hashcode;

                        peVar14->pLayerTextures[i].pTextureSection =
                            peVar15->pLayerTextures[i].pTextureSection;
                    }

                    materials[local_10].initialize(
                        reinterpret_cast<uint8_t *>( pMemoryPool ) + local_18 );
                    bodyResource.Collection2D.register2DM(
                        &materials[local_10] );

                    for ( uint32_t uVar16 = 0; uVar16 < 6; uVar16++ ) {
                        float *dstData =
                            (float *)peVar10->getParameterDataByIndex( uVar16 );
                        float *srcData =
                            (float *)( (MaterialShaderParameterArray *)peVar11 )
                                ->getParameterDataByIndex( uVar16 );
                        dstData[0] = srcData[0];
                        dstData[1] = srcData[1];
                        dstData[2] = srcData[2];
                        dstData[3] = srcData[3];
                    }
                }
            }
            local_18 += gpCarDisplay->getDeformableMaterialSize();
        }

        for ( int32_t iVar5 = 0; iVar5 < kNumMaterials; iVar5++ ) {
            bindDamagedPermutation( false, iVar5 );
        }
    }
}

void VehicleTraffic::FUN_008c2a80() {
    // FUN_008c2a80
    for ( uint32_t local_4 = 0;
          local_4 < bodyResource.Resource2DM.getNumMaterials(); local_4++ ) {
        Material *puVar6 =
            bodyResource.Resource2DM.getMaterialAtIndex( local_4 );

        MaterialShaderParameterArray *peVar3 =
            (MaterialShaderParameterArray *)puVar6->getParameterByIndex( 0 );

        if ( peVar3->Hashcode == 0x183157b81c6c7357 ||
             peVar3->Hashcode == 0xabcdeffedcbaabcd ) {
            uint32_t uVar8 = 0;
            MaterialShaderParameter *peVar5 =
                peVar3->getParameter( 0x3e, &uVar8 );

            if ( uVar8 != peVar3->NumParameters && peVar5 != nullptr ) {
                float *pfVar4 =
                    (float *)peVar3->getParameterDataByIndex( uVar8 );
                pfVar4[2] = 1.0f;
                pfVar4[3] = 1.0f;
            }
        }
    }
}

void VehicleTraffic::setupFlares() {
    // FUN_008c2820
    static constexpr const char *kFlareNodeNames[] = {
        "FA_G_R1", "FA_G_G1", "FA_G_B1", "FA_G_A1", "FA_G_R2", "FA_G_G2",
        "FA_G_B2", "FA_G_A2", "FA_G_R3", "FA_G_G3", "FA_G_B3", "FA_G_A3",
        "FA_G_R4", "FA_G_G4", "FA_G_B4", "FA_G_A4",
    };

    for ( int32_t local_44 = 0; local_44 < 4; local_44++ ) {
        uint64_t uVar15 =
            GetIdentifier64bit( kFlareNodeNames[local_44 * 4 + 0] );
        policeGyroRedNodes[local_44] =
            displayInstances[0].pNode->findChild( uVar15 );

        uVar15 = GetIdentifier64bit( kFlareNodeNames[local_44 * 4 + 1] );
        policeGyroGreenNodes[local_44] =
            displayInstances[0].pNode->findChild( uVar15 );

        uVar15 = GetIdentifier64bit( kFlareNodeNames[local_44 * 4 + 2] );
        policeGyroBlueNodes[local_44] =
            displayInstances[0].pNode->findChild( uVar15 );

        uVar15 = GetIdentifier64bit( kFlareNodeNames[local_44 * 4 + 3] );
        policeGyroAlphaNodes[local_44] =
            displayInstances[0].pNode->findChild( uVar15 );
    }

    if ( policeGyroRedNodes[0] != nullptr ) {
        uint64_t uVar15 = GetIdentifier64bit( "SP4" );
        pPoliceGyroGateNode = displayInstances[0].pNode->findChild( uVar15 );
    }

    uint64_t uVar15 = GetIdentifier64bit( "FRL_G" );
    RenderFile::Section *peVar4 =
        bodyResource.Resource2DM.getMaterial( uVar15 );
    if ( peVar4 != nullptr ) {
        Material *pMat = (Material *)( peVar4 + 1 );
        MaterialShaderParameterArray *peVar5 =
            (MaterialShaderParameterArray *)pMat->getParameterByIndex( 0 );

        uint32_t pfVar14 = 0;
        MaterialShaderParameter *peVar9 =
            peVar5->getParameter( 0x7a, &pfVar14 );
        if ( pfVar14 != peVar5->NumParameters && peVar9 != nullptr ) {
            peVar9->bBindToVS = 0;
        }
    }

    policeGyroAnimDuration = FLOAT_00f7ce3c * 4.0f;

    float local_44 = 0.0f;
    for ( int32_t iVar10 = 0; iVar10 < 4; iVar10++ ) {
        policeGyroLightOrder[iVar10] = 0;

        int32_t iVar7 = rand() & 0x7fff;
        policeGyroLightTime[iVar10] = static_cast<float>( iVar7 ) *
                                      3.051851e-05f * policeGyroAnimDuration;

        local_44 += FLOAT_00f7ce3c;
        policeGyroLightStartTime[iVar10] = local_44;

        bPoliceGyroFlareEnabled[iVar10] = false;
    }

    int32_t iVar10 = 0;
    int32_t *piVar12 = policeGyroLightOrder.data();
    do {
        int32_t iVar7 = rand() & 0x7fff;
        bool bVar2 = false;
        int32_t iVar11 = (int32_t)( (float)iVar7 * 3.051851e-05f * 4.0f );

        int32_t *piVar8 = policeGyroLightOrder.data();
        iVar7 = iVar10;
        if ( iVar10 < 1 ) {
        LAB_008c2a60:
            *piVar12 = iVar11;
            iVar10 = iVar10 + 1;
            piVar12 = piVar12 + 1;
        } else {
            do {
                if ( *piVar8 == iVar11 ) {
                    bVar2 = true;
                }
                iVar7 = iVar7 + -1;
                piVar8 = piVar8 + 1;
            } while ( iVar7 != 0 );
            if ( !bVar2 )
                goto LAB_008c2a60;
        }
        if ( 3 < iVar10 ) {
            return;
        }
    } while ( true );
}

void VehicleTraffic::setupLogo() {
    // FUN_008c25c0
    uint64_t uVar6 = GetIdentifier64bit( "LOGO" );
    pMaterialLogo = nullptr;

    for ( Render2DM *p2DM : bodyResource.Collection2D.Render2DMs ) {
        RenderFile::Section *peVar4 = p2DM->getMaterial( uVar6 );
        if ( peVar4 != nullptr ) {
            pMaterialLogo = (Material *)( peVar4 + 1 );
            break;
        }
    }
}

void VehicleTraffic::setLogoVariant( const int32_t variant ) {
    // FUN_008c14b0
    static constexpr const char *kLogoVariantNames[kNumLogoVariants] = {
        "SWITCH1", "SWITCH2", "SWITCH3" }; // PTR_s_SWITCH1_00fab498

    if ( variant >= kNumLogoVariants || pMaterialLogo == nullptr ) {
        return;
    }

    Render2DB *pLogo = gpCarCommon->getRender2DB(
        GetIdentifier64bit( kLogoVariantNames[variant] ) );
    if ( pLogo == nullptr || pLogo->getBitmapSection() == nullptr ) {
        return;
    }

    MaterialParameter *pParameter = pMaterialLogo->getParameterByIndex( 0 );
    if ( pParameter->NumLayers == 0 ) {
        return;
    }
    pParameter->getLayer( 0 )->pLayerTextures[0].pTextureSection =
        pLogo->getBitmapSection();
}

void VehicleTraffic::updateDamageLogic() {
    // FUN_008c1e80
    static constexpr float kMinDamageEnergy = 500.0f; // DAT_00f417f4

    if ( pCarState == nullptr ) {
        return;
    }

    for ( const CollisionEvent &event :
          pCarState->getBody()->CollisionEvents ) {
        if ( event.Energy < kMinDamageEnergy ) {
            continue;
        }

        const int32_t partIndex =
            static_cast<int32_t>( event.CarMaterial ) -
            static_cast<int32_t>( eMaterialType::MT_Tires );
        switch ( event.CarMaterial ) {
        case eMaterialType::MT_Hood:
            bindDamagedPermutation( true, partIndex );
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            setGlassBroken( 0, true );
            break;
        case eMaterialType::MT_Roof:
            bindDamagedPermutation( true, partIndex );
            setGlassBroken( 0, true );
            setGlassBroken( 2, true );
            setGlassBroken( 3, true );
            setGlassBroken( 1, true );
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            break;
        case eMaterialType::MT_BodyR:
            bindDamagedPermutation( true, partIndex );
            setGlassBroken( 1, true );
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            break;
        case eMaterialType::MT_BodyFL:
            bindDamagedPermutation( true, partIndex );
            setGlassBroken( 0, true );
            setGlassBroken( 2, true );
            bLightEnabled[0xf] = true;
            bLightEnabled[1] = true;
            bLightEnabled[5] = true;
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            break;
        case eMaterialType::MT_BodyFR:
            bindDamagedPermutation( true, partIndex );
            setGlassBroken( 0, true );
            setGlassBroken( 3, true );
            bLightEnabled[0x10] = true;
            bLightEnabled[2] = true;
            bLightEnabled[6] = true;
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            break;
        case eMaterialType::MT_BodyRL:
            bindDamagedPermutation( true, partIndex );
            setGlassBroken( 2, true );
            setGlassBroken( 1, true );
            bLightEnabled[0x12] = true;
            bLightEnabled[4] = true;
            bLightEnabled[5] = true;
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            break;
        case eMaterialType::MT_BodyRR:
            bindDamagedPermutation( true, partIndex );
            setGlassBroken( 1, true );
            setGlassBroken( 3, true );
            bLightEnabled[0x11] = true;
            bLightEnabled[3] = true;
            bLightEnabled[6] = true;
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            break;
        case eMaterialType::MT_BodyML:
            bindDamagedPermutation( true, partIndex );
            setGlassBroken( 2, true );
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            break;
        case eMaterialType::MT_BodyMR:
            bindDamagedPermutation( true, partIndex );
            setGlassBroken( 3, true );
            bLightEnabled[0x12] = true;
            bLightEnabled[4] = true;
            bLightEnabled[0x11] = true;
            bLightEnabled[3] = true;
            bLightEnabled[5] = true;
            bLightEnabled[6] = true;
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            break;
        case eMaterialType::MT_DoorR:
            bindDamagedPermutation( true, partIndex );
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            setGlassBroken( 1, true );
            break;
        case eMaterialType::MT_BumperF:
        case eMaterialType::MT_BumperRL:
        case eMaterialType::MT_BumperRR:
        case eMaterialType::MT_SP1:
            bindDamagedPermutation( true, partIndex );
            setDeformAmount( pMaterialInstances[partIndex], 1.0f );
            break;
        default:
            break;
        }
    }
}

void VehicleTraffic::setDeformAmount( Material *pMaterial, float amount ) {
    // FUN_008c1d50
    if ( pMaterial == nullptr ) {
        return;
    }

    bHasBeenDamaged = true;

    MaterialShaderParameterArray *pParams =
        (MaterialShaderParameterArray *)pMaterial->getParameterByIndex( 0 );
    if ( pParams == nullptr ) {
        return;
    }

    uint32_t paramIndex = 0;
    if ( pParams->getParameter( 0x3e, &paramIndex ) == nullptr ) {
        return;
    }

    float *pData = (float *)pParams->getParameterDataByIndex( paramIndex );
    if ( pData != nullptr ) {
        pData[2] = amount;
    }
}

void VehicleTraffic::setGlassBroken( int32_t index, bool bBroken ) {
    // FUN_008c13e0
    if ( bBroken ) {
        bHasBeenDamaged = true;
    }

    Material *pGlass = pMaterialGlassInstances[index];
    if ( pGlass == nullptr ) {
        return;
    }

    MaterialParameter *pParam = pGlass->getParameterByIndex( 0 );
    const bool bLayerBound = pParam->Flags.pCustomFlags[5] != '\0';
    MaterialLayer *pLayer = nullptr;
    if ( bBroken ) {
        if ( bLayerBound ) {
            return;
        }
        pParam->Flags.NumUVMaps++;
        pParam->Flags.pCustomFlags[5] = '\1';

        pLayer = pParam->getLayer( 0 );
        pLayer->pLayerTextures[1].Hashcode = hashcodesGlass[index];
        pLayer->pLayerTextures[1].pTextureSection = pTexturesGlass[index];
    } else {
        if ( !bLayerBound ) {
            return;
        }
        pParam->Flags.NumUVMaps--;
        pParam->Flags.pCustomFlags[5] = '\0';

        pLayer = pParam->getLayer( 0 );
        pTexturesGlass[index] = pLayer->pLayerTextures[1].pTextureSection;
        hashcodesGlass[index] = pLayer->pLayerTextures[1].Hashcode;
        pLayer->pLayerTextures[1].Hashcode = 0;
        pLayer->pLayerTextures[1].pTextureSection = nullptr;
    }

    gpRenderContext->retrieveShadersForMaterial( pGlass, 0 );
}

void VehicleTraffic::bindDamagedPermutation( bool param_1, int param_2 ) {
    // FUN_008c1da0
    Material *peVar5 = pMaterialInstances2[param_2];
    if ( bUseDamagedMaterial[param_2] == false ) {
        if ( param_1 ) {
            peVar5 = pMaterialInstances[param_2];
        }
    } else if ( param_1 ) {
        return;
    }

    if ( peVar5 == nullptr ) {
        return;
    }

    bUseDamagedMaterial[param_2] = param_1;

    RenderFile::Section *pMatBank =
        bodyResource.Resource3DD.getMaterialBankArray();
    if ( pMatBank == nullptr ) {
        return;
    }

    uint8_t *pArrayEnd = (uint8_t *)pMatBank + pMatBank->Size;
    uint8_t *pFirstBank = (uint8_t *)pMatBank + pMatBank->DataSize;
    if ( pArrayEnd <= pFirstBank ) {
        return;
    }

    for ( Render3DDHashEntry *pIt =
              (Render3DDHashEntry *)( (RenderFile::Section *)pFirstBank + 1 );
          *(uint32_t *)pIt != kObjectArrayMagic; pIt++ ) {
        if ( pIt->Hashcode == gTrafficMatHashes[param_2 * 2] ||
             pIt->Hashcode == gTrafficMatHashes[param_2 * 2 + 1] ) {
            // NOTE: Minus one to bind the material w/ its section header
            pIt->pEntry = (RenderFile::Section *)peVar5 - 1;
            gpRenderContext->retrieveShadersForMaterial( peVar5, 0 );
            break;
        }
    }
}

static inline void SetGyroNodeVisible( HiearchyNode *pNode, bool bVisible ) {
    // FUN_0050e570 / FUN_0050e5a0
    if ( pNode == nullptr ) {
        return;
    }
    if ( bVisible ) {
        pNode->unsetAndPropagateFlags( 4 );
    } else {
        pNode->setAndPropagateFlags( 4 );
    }
}

void VehicleTraffic::updateGyro( float param_2 ) {
    // FUN_008c15b0
    for ( float &pfVar4 : policeGyroLightTime ) {
        pfVar4 += param_2;
        if ( policeGyroAnimDuration <= pfVar4 &&
             pfVar4 != policeGyroAnimDuration ) {
            pfVar4 -= policeGyroAnimDuration;
        }
    }

    MaterialShaderParameterArray *peVar3 =
        (MaterialShaderParameterArray *)pMaterialGyro->getParameterByIndex( 0 );
    uint32_t uVar10 = 0;
    peVar3->getParameter( 0x4e, &uVar10 );
    float *pfVar4 = (float *)peVar3->getParameterDataByIndex( uVar10 );
    if ( uVar10 != peVar3->NumParameters && pfVar4 != nullptr ) {
        pfVar4[0] = 0.0f;
        pfVar4[1] = 0.0f;
        pfVar4[2] = 0.0f;
        pfVar4[3] = 0.0f;

        if ( bEnableGyro && pPoliceGyroGateNode != nullptr &&
             ( pPoliceGyroGateNode->Flags & 1u ) == 0 ) {
            for ( int32_t i = 0; i < 4; i++ ) {
                float lightTime = policeGyroLightTime[i];
                int32_t lightIdx = policeGyroLightOrder[i];
                if ( lightTime < policeGyroLightStartTime[0] ) {
                    pfVar4[lightIdx] = 1.0f;
                    bPoliceGyroFlareEnabled[lightIdx] = true;
                } else if ( lightTime < policeGyroLightStartTime[1] ) {
                    pfVar4[lightIdx] = 0.0f;
                } else if ( lightTime < policeGyroLightStartTime[2] ) {
                    pfVar4[lightIdx] = 1.0f;
                    bPoliceGyroFlareEnabled[lightIdx] = false;
                } else if ( lightTime < policeGyroLightStartTime[3] ) {
                    pfVar4[lightIdx] = 0.0f;
                }
            }
        }

        // Variants 1-2 are the flare nodes, 3-4 the solid ones
        const std::array<HiearchyNode *, 4> *pChannelNodes[4] = {
            &policeGyroRedNodes, &policeGyroGreenNodes, &policeGyroBlueNodes,
            &policeGyroAlphaNodes };
        for ( int32_t variant = 0; variant < 4; variant++ ) {
            const bool bFlareVariant = variant < 2;
            for ( int32_t channel = 0; channel < 4; channel++ ) {
                const bool bVisible =
                    pfVar4[channel] == 1.0f &&
                    bPoliceGyroFlareEnabled[channel] == bFlareVariant;
                SetGyroNodeVisible( ( *pChannelNodes[channel] )[variant],
                                    bVisible );
            }
        }
    }
}

void VehicleTraffic::onPaintChanged() {
    // FUN_008c1be0
    for ( int32_t i = 0; i < kTrafficNumMaterials; i++ ) {
        if ( pMaterialInstances2[i] == nullptr ) {
            continue;
        }

        Material *ppeVar8 = pMaterialInstances2[i];
        Material *ppeVar9 = pMaterialInstances[i];

        MaterialShaderParameterArray *peVar1 =
            (MaterialShaderParameterArray *)ppeVar8->getParameterByIndex( 0 );
        MaterialShaderParameterArray *peVar2 =
            (MaterialShaderParameterArray *)ppeVar9->getParameterByIndex( 0 );

        ppeVar8->DiffuseColor = ppeVar9->DiffuseColor;
        ppeVar8->SpecularColor = ppeVar9->SpecularColor;
        ppeVar8->EmissiveColor = ppeVar9->EmissiveColor;

        for ( int32_t j = 0; j < 6; j++ ) {
            float *puVar4 = (float *)peVar1->getParameterDataByIndex( j );
            float *puVar3 = (float *)peVar2->getParameterDataByIndex( j );

            *puVar4 = *puVar3;
            puVar4[1] = puVar3[1];
            puVar4[2] = puVar3[2];
            puVar4[3] = puVar3[3];
        }
    }
}

void VehicleTraffic::updateAttachments() {
    // FUN_00413ac0
    if ( pRemorkNode == nullptr || pBeneNode == nullptr ) {
        return;
    }

    pBeneNode->TransformMatrix = pRemorkNode->TransformMatrix;
    propagateNodeTransform( pBeneNode, pRemorkNode->TransformMatrix, 1 );
}

void VehicleTraffic::updateBodyAndWheelsTransform( CarState *param_2,
                                                   float param_3 ) {
    // FUN_008c3b90
    if ( displayInstances.empty() || displayInstances[0].pNode == nullptr ||
         bNeedToUnstream ) {
        return;
    }

    if ( !param_2->body.bUseWheelMatrix ) {
        uint32_t uVar2 = param_2->numWheels;
        for ( uint32_t local_cc = 0; local_cc < uVar2; local_cc++ ) {
            HiearchyNode *local_c4 = displayInstances[0xc + local_cc].pNode;
            WheelState &pfVar5 = param_2->wheels[local_cc];
            float fVar11 =
                static_cast<float>( EIGEN_TWO_PI ) / numSpokesRim * 0.33f;
            float fVar10 = pfVar5.CamberAngle;
            float fVar1 = pfVar5.CamberBreak;
            float fVar9 = pfVar5.Omega * param_3;
            if ( fVar9 <= fVar11 ) {
                if ( fVar9 < 0.0f - fVar11 ) {
                    fVar9 = ( 0.0f - fVar11 ) -
                            (float)( rand() & 0x7fff ) * 4.8829615e-06f;
                }
            } else {
                fVar9 = (float)( rand() & 0x7fff ) * 4.8829615e-06f + fVar11;
            }
            pfVar5.WheelAngle += fVar9;
            fVar9 = pfVar5.WheelAngle;

            Matrix4x4f_t local_b0 = Matrix4x4f_t::Identity();
            uint32_t uVar4 = uVar2 / 2 - 1u & local_cc;
            if ( uVar4 != 0 && DAT_016a2d2e != '\0' ) {
                MatrixRotateZ( local_b0, -fVar1 );
                MatrixRotateX( local_b0, -fVar9 );
                fVar10 = -fVar10;
            } else {
                MatrixRotateZ( local_b0, fVar1 );
                MatrixRotateX( local_b0, fVar9 );
            }
            MatrixRotateZ( local_b0, fVar10 );

            HiearchyNode *discNode = displayInstances[local_cc + 4].pNode;
            if ( discNode != nullptr ) {
                discNode->TransformMatrix =
                    local_b0 * displayInstances[local_cc + 4].InstanceMatrix;
            }

            local_b0.setIdentity();
            if ( uVar4 == 0 || DAT_016a2d2e != '\0' ) {
                fVar10 = pfVar5.SteerAngle;
            } else {
                fVar10 = -pfVar5.SteerAngle;
            }
            MatrixRotateY( local_b0, fVar10 );

            Eigen::Vector4f TStack_70 = Eigen::Vector4f::Zero();
            TStack_70.y() = ( pfVar5.Position + pfVar5.SuspensionTravelLength +
                              param_2->body.BodyDimensions.y() * 0.5f ) -
                            pWheelOffsets[local_cc];
            local_b0.row( 3 ) += TStack_70;

            if ( local_c4 != nullptr ) {
                local_c4->TransformMatrix =
                    local_b0 * displayInstances[0xc + local_cc].InstanceMatrix;
            }
        }
    }

    updateBodyTransform( param_2 );
}

void VehicleTraffic::updateRemorkMatrix() {
    // FUN_008c3510
    if ( pCarState == nullptr || bNeedToUnstream ||
         displayInstances[0x10].pNode == nullptr ) {
        return;
    }

    static constexpr float kShadowPlaneHeightOffset = 0.04f; // DAT_00f41980

    HiearchyNode *pSPlanB = displayInstances[0x10].pNode;
    const int32_t numWheels = static_cast<int32_t>( pCarState->getNumWheels() );
    PhysicsVehicle *pPhysicsVehicle = pCarState->getPhysicsVehicle();
    if ( numWheels > 3 && pPhysicsVehicle != nullptr &&
         ( !pPhysicsVehicle->isPaused() || bForceDrawShadow ) ) {
        const int32_t wheelA = 1 << ( numWheels / 2 - 1 );
        const int32_t wheelB = numWheels / 4 + wheelA;
        const Eigen::Vector4f &groundA =
            pCarState->getWheel( wheelA ).ProjectedPositionOnGround;
        const Eigen::Vector4f &groundB =
            pCarState->getWheel( wheelB ).ProjectedPositionOnGround;
        const Eigen::Vector4f center = ( groundB + groundA ) * 0.5f;

        const Matrix4x4f_t &remorkMatrix =
            pRemorkNode->pInstance->getModelMatrix();
        const Eigen::Vector4f remorkForward = remorkMatrix.row( 2 );
        const Eigen::Vector4f remorkPosition = remorkMatrix.row( 3 );
        const float remorkDistance = ( remorkPosition - center ).norm();

        Eigen::Vector4f position = center - remorkForward * remorkDistance;
        position.y() += kShadowPlaneHeightOffset;

        const Eigen::Vector4f forward = ( center - position ).normalized();
        const Eigen::Vector4f side = ( groundA - groundB ).normalized();
        const Eigen::Vector4f up = Vector4DCross( forward, side ).normalized();

        Matrix4x4f_t planeMatrix;
        planeMatrix.row( 0 ) = side;
        planeMatrix.row( 1 ) = up;
        planeMatrix.row( 2 ) = forward;
        planeMatrix.row( 3 ) = position;

        Matrix4x4f_t localMatrix = displayInstances[0x10].InstanceMatrix;
        localMatrix.row( 3 ) = Eigen::Vector4f( 0.0f, 0.0f, 0.0f, 1.0f );
        pSPlanB->TransformMatrix = localMatrix * planeMatrix;
    } else {
        Matrix4x4f_t local_50 = pRemorkNode->pInstance->getModelMatrix();
        float fY =
            displayInstances[2].pNode->pInstance->getModelMatrix()( 3, 1 );
        local_50( 3, 1 ) = fY;

        pSPlanB->TransformMatrix =
            displayInstances[0x10].InstanceMatrix * local_50;
    }

    if ( pSPlanB->pParent != nullptr ) {
        Matrix4x4f_t modelMat = pSPlanB->TransformMatrix *
                                pSPlanB->pParent->pInstance->getModelMatrix();
        pSPlanB->pInstance->setModelMatrix( modelMat );
    } else {
        pSPlanB->pInstance->setModelMatrix( pSPlanB->TransformMatrix );
    }
    pSPlanB->propagateTransformMatricesNoScale();
}

void VehicleTraffic::resetGyroResources() {
    // FUN_008c1290
    policeGyroRedNodes.fill( nullptr );
    policeGyroGreenNodes.fill( nullptr );
    policeGyroBlueNodes.fill( nullptr );
    policeGyroAlphaNodes.fill( nullptr );
}
