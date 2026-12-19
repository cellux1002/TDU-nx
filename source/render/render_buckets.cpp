#include "shared.h"
#include "render_buckets.h"

#include "core/maths_helper.h"

#include "render/2dm.h"
#include "render/3dd.h"
#include "render/3dg.h"
#include "render/draw_list.h"
#include "render/ed_render.h"
#include "render/gs_render.h"
#include "render/hiearchy_node.h"
#include "render/material.h"
#include "render/render_context.h"
#include "render/render_device.h"
#include "render/scene_renderer.h"
#include "render/setup_node.h"
#include "render/shaders/shader_binary_cache.h"
#include "world/otdu_lights.h"
#include "game/gm_base.h"

#if defined( OTDU_SWITCH )
#include <chrono>
static inline uint64_t SwitchExecNowUs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch() )
            .count() );
}
#endif

// Default (or global) Light Setup?
LightSetupNode DAT_00fe89f8; // DAT_00fe89f8

// DAT_00f71ef8
RenderBucket gRenderBuckets[kNumRenderBuckets] = {
    RenderBucket{0x00, "CAR",                  0, 0.0f},
    RenderBucket{0x01, "CAR_ALPHATEST",        0, 0.0f},
    RenderBucket{0x02, "AVATAR",               0, 0.0f},
    RenderBucket{0x03, "AVATAR_ALPHATEST",     0, 0.0f},
    RenderBucket{0x04, "BUILDING",             0, 0.0f},
    RenderBucket{0x05, "BUILDING_ALPHATEST",   0, 0.0f},
    RenderBucket{0x06, "VEGETATION",           8, 0.0f},
    RenderBucket{0x07, "VEGETATION_ALPHATEST", 8, 0.0f},
    RenderBucket{0x08, "OPAQUE",               0, 0.0f},
    RenderBucket{0x09, "ALPHATEST",            0, 0.0f},
    RenderBucket{0x0a, "ROAD",                 0, 0.0f},
    RenderBucket{0x0b, "HEIGHTMAP",            0, 0.0f},
    RenderBucket{0x0c, "HEIGHTMAP_ALPHATEST",  0, 0.0f},
    RenderBucket{0x0d, "HEIGHTMAP_ALPHA",      0, 0.0f},
    RenderBucket{0x0e, "WATER_SEA",            0, 0.0f},
    RenderBucket{0x0f, "WATER",                0, 0.0f},
    RenderBucket{0x10, "WATER_FULLALPHA",      0, 0.0f},
    RenderBucket{0x11, "CLOUD",                0, 0.0f},
    RenderBucket{0x12, "CLOUD_FULLALPHA",      0, 0.0f},
    RenderBucket{0x13, "ROAD_PATCH",           0, 0.0f},
    RenderBucket{0x14, "SHADOW",               0, 0.0f},
    RenderBucket{0x15, "HARDINST",             0, 0.0f},
    RenderBucket{0x16, "FULLALPHA_FAR",        0, 0.0f},
    RenderBucket{0x17, "IMPOSTOR",             0, 0.0f},
    RenderBucket{0x18, "IMPOSTOR_FAR",         0, 0.0f},
    RenderBucket{0x19, "TALLGRASS",            0, 0.0f},
    RenderBucket{0x1a, "ELECTRICAL",           0, 0.0f},
    RenderBucket{0x1b, "AVATAR_ALPHA",         0, 0.0f},
    RenderBucket{0x1c, "BUILDING_ALPHA",       0, 0.0f},
    RenderBucket{0x1d, "BUILDING_FULLALPHA",   0, 0.0f},
    RenderBucket{0x1e, "AVATAR_FULLALPHA_0",   0, 0.0f},
    RenderBucket{0x1f, "AVATAR_FULLALPHA_1",   0, 0.0f},
    RenderBucket{0x20, "AVATAR_FULLALPHA_2",   0, 0.0f},
    RenderBucket{0x21, "AVATAR_FULLALPHA_3",   0, 0.0f},
    RenderBucket{0x22, "CAR_ALPHA",            0, 0.0f},
    RenderBucket{0x23, "VEGETATION_ALPHA",     8, 0.0f},
    RenderBucket{0x24, "VEGETATION_FULLALPHA", 8, 0.0f},
    RenderBucket{0x25, "SHADOW_PLANE",         0, 0.0f},
    RenderBucket{0x26, "ALPHA",                0, 0.0f},
    RenderBucket{0x27, "SHADOW_INT",           0, 0.0f},
    RenderBucket{0x28, "FULLALPHA",            0, 0.0f},
    RenderBucket{0x29, "SUN",                  0, 0.0f},
    RenderBucket{0x2a, "FRONTEND",             4, 0.0f},
    RenderBucket{0x2b, "VIDEO",                4, 0.0f},
    RenderBucket{0x2c, "PROFILE",              4, 0.0f},
};

uint32_t gNumRenderBuckets = 0;                    // DAT_00faf470
RenderBucketSelector_t gpBucketSelector = nullptr; // DAT_00faf474
RenderBucketData *gRenderBucketDatas = nullptr;    // DAT_00faf478

edStdAllocator<DrawCommand> gDrawCommandAllocator; // DAT_00faf4dc
edStdAllocator<TransformMatrixCommand>
    gTransformMatCommandAllocator; // DAT_00faf4bc

bool gbLODCrossfade = true;
LODCrossfade gPendingLODCrossfade;
edStdAllocator<DrawCommandMaterial> gDrawCommandMatAllocator; // DAT_00faf49c
edStdAllocator<SceneSetupCommand> gSceneSetupCmdAllocator;    // DAT_00faf47c

static uint32_t gNumActiveMaterials = 0; // DAT_00fe8a10

static constexpr uint64_t kOpaqueDepthSortBuckets =
    BucketMask( RB_Car,
                RB_CarAlphaTest,
                RB_Avatar,
                RB_AvatarAlphaTest,
                RB_Building,
                RB_BuildingAlphaTest,
                RB_Vegetation,
                RB_VegetationAlphaTest,
                RB_Opaque,
                RB_AlphaTest,
                RB_Heightmap,
                RB_HeightmapAlphaTest );

bool IsOpaqueDepthSortBucket( const uint32_t bucketIndex ) {
    return bucketIndex < 64u &&
           ( ( kOpaqueDepthSortBuckets >> bucketIndex ) & 1ull ) != 0ull;
}

void SortBucketFrontToBack( RenderBucketData &bucket ) {
    for ( SceneSetupCommand &setupCmd : bucket.SceneSetupCommands ) {
        for ( DrawCommandMaterial &materialCmd : setupCmd.MaterialCommands ) {
            for ( DrawCommand &drawCmd : materialCmd.DrawCommands ) {
                drawCmd.Matrices.sort( []( const TransformMatrixCommand &lhs,
                                           const TransformMatrixCommand &rhs ) {
                    return lhs.SortDepth < rhs.SortDepth;
                } );
            }
            materialCmd.DrawCommands.sort(
                []( const DrawCommand &lhs, const DrawCommand &rhs ) {
                    return lhs.MinSortDepth < rhs.MinSortDepth;
                } );
        }
        setupCmd.MaterialCommands.sort( []( const DrawCommandMaterial &lhs,
                                            const DrawCommandMaterial &rhs ) {
            return lhs.MinSortDepth < rhs.MinSortDepth;
        } );
    }
}

inline RenderBucketData &GetBucket( const uint16_t param_1 ) {
    return gRenderBucketDatas[param_1];
}

inline DrawCommandMaterial *InsertBasedOnDepth( SceneSetupCommand *sceneSetup,
                                                float z ) {
    // FUN_005f1900
    DrawCommandMaterial cmd;

    for ( auto it = sceneSetup->MaterialCommands.begin();
          it != sceneSetup->MaterialCommands.end(); it++ ) {
        if ( it->ZSort > z ) {
            auto insertIt = sceneSetup->MaterialCommands.insert( it, cmd );
            return &*insertIt;
        }
    }

    return &sceneSetup->MaterialCommands.emplace_back( cmd );
}

void AddPrimToBucket( Material *param_1,
                      DrawList *param_2,
                      const Matrix4x4f_t &param_3,
                      Primitive *param_4,
                      SetupGraph *param_5,
                      const uint32_t isHeightmap ) {
    // FUN_005f23c0
    RenderBucketData &pBucket = GetBucket( param_1->OT );
    SceneSetupCommand *peVar2 =
        pBucket.allocateSceneSetupCommand( &DAT_00fe89f8 );
    DrawCommandMaterial *puVar4 = param_1->pOTNode;
    if ( ( puVar4 == nullptr ) || ( ( pBucket.Flags >> 2 & 1 ) != 0 ) ) {
        puVar4 = &peVar2->MaterialCommands.emplace_back();

        puVar4->pMaterial = param_1;
        puVar4->Unknown = 0x0;
        param_1->pOTNode = puVar4;
    }

    DrawCommand *puVar6 = &puVar4->DrawCommands.emplace_back();
    puVar6->pActiveLOD = nullptr;
    puVar6->Unknown = 0;
    puVar6->IsHeightmap = isHeightmap;
    puVar6->pPrimitive = param_4;

    TransformMatrixCommand *pfVar6 = &puVar6->Matrices.emplace_back();
    pfVar6->NumInstances = 1;
    pfVar6->Unknown = 0;
    pfVar6->ModelMatrix = param_3;
    pfVar6->pDrawList = param_2;
    pfVar6->pInstance = nullptr;
    pfVar6->pSetup = param_5;
}

bool AllocateRenderBuckets( BucketConfiguration *param_1 ) {
    // FUN_005f1950
    gRenderBucketDatas = new ( AllocateFromRenderPool(
        param_1->NumBuckets * sizeof( RenderBucketData ) ) )
        RenderBucketData[param_1->NumBuckets];
    if ( gRenderBucketDatas == nullptr ) {
        return false;
    }
    gNumRenderBuckets = param_1->NumBuckets;

    void *pDrawCmdMemory = AllocateFromRenderPool( param_1->MaxNumDrawCommand *
                                                   sizeof( DrawCommand ) );
    gDrawCommandAllocator.initialize( pDrawCmdMemory,
                                      param_1->MaxNumDrawCommand );

    void *pTransformCmdMemory =
        AllocateFromRenderPool( param_1->MaxNumTransformMatrixCommand *
                                sizeof( TransformMatrixCommand ) );
    gTransformMatCommandAllocator.initialize(
        pTransformCmdMemory, param_1->MaxNumTransformMatrixCommand );

    void *pDrawMatCmdMemory = AllocateFromRenderPool(
        param_1->MaxNumDrawCommandMaterial * sizeof( DrawCommandMaterial ) );
    gDrawCommandMatAllocator.initialize( pDrawMatCmdMemory,
                                         param_1->MaxNumDrawCommandMaterial );

    void *pSceneSetupCmdMemory = AllocateFromRenderPool(
        param_1->MaxNumSceneSetupCommand * sizeof( SceneSetupCommand ) );
    gSceneSetupCmdAllocator.initialize( pSceneSetupCmdMemory,
                                        param_1->MaxNumSceneSetupCommand );

    gpBucketSelector = param_1->pBucketSelector;
    if ( gNumRenderBuckets < 1 ) {
        return true;
    }
    uint32_t iVar5 = 0;
    while ( iVar5 < gNumRenderBuckets ) {
        gRenderBucketDatas[iVar5].Index =
            param_1->pBuckets[iVar5].TransparencyOrder;
        gRenderBucketDatas[iVar5].Flags = param_1->pBuckets[iVar5].Flags;
        strcpy( gRenderBucketDatas[iVar5].pName,
                param_1->pBuckets[iVar5].pName );
        iVar5++;
    }

    return true;
}

void FreeRenderBuckets() {
    OTDU_ASSERT( gRenderBucketDatas != nullptr );
    delete[] gRenderBucketDatas;
    gRenderBucketDatas = nullptr;
}

void FUN_00601d10( Material *param_1 ) {
    // FUN_00601d10
    param_1->OT =
        ( gpBucketSelector != nullptr ) ? gpBucketSelector( param_1 ) : 0;
    gpRenderContext->retrieveShadersForMaterial( param_1, 0 );

    if ( param_1->NumParams != 0 &&
         param_1->getParameterByIndex( 0 )->Flags.bAffectedByFog ) {
        param_1->FXFlags2 |= 1;
        gNumActiveMaterials++;
        return;
    }

    gNumActiveMaterials++;
}

void FUN_00601d70( Material *param_1 ) {
    // FUN_00601d70
    gNumActiveMaterials--;
}

void AddPrimToBucket( Material *param_1,
                      Instance *param_2,
                      Primitive *param_3,
                      const uint32_t isHeightmap,
                      Eigen::Vector4f &boundingSphereAndRadius,
                      InstanceLOD *param_6 ) {
    // FUN_005f21b0
    if ( isHeightmap == 0 &&
         ( param_3->NumVertex == 0 || param_3->NumIndex == 0 ) ) {
        return;
    }

    // OTDU_ADDITION
    LODCrossfade crossfade = gPendingLODCrossfade;
    if ( ( param_1->FXFlags & 4 ) != 0 && crossfade.Flags != 0u ) {
        if ( ( crossfade.Flags & kLODDitherIncoming ) != 0u ) {
            return;
        }
        crossfade = LODCrossfade();
    }

    RenderBucketData &pBucket = GetBucket( param_1->OT );
    SceneSetupCommand *peVar2 =
        pBucket.allocateSceneSetupCommand( &DAT_00fe89f8 );
    DrawCommandMaterial *peVar3 = nullptr;

    bool bBindNodeToMaterial = true;
    if ( ( pBucket.Flags >> 2 & 1 ) == 0 ) { // No Z sort?
        if ( ( pBucket.Flags & 3 ) == 0 ) {  // Use shared/global cmd?
            peVar3 = param_1->pOTNode;
            if ( peVar3 == nullptr ) {
                peVar3 = &peVar2->MaterialCommands.emplace_back();
            } else {
                bBindNodeToMaterial = false;
            }
        } else {
            Eigen::Vector4f local_30 = { boundingSphereAndRadius.x(),
                                         boundingSphereAndRadius.y(),
                                         boundingSphereAndRadius.z(), 0.0f };

            Eigen::Vector4f local_40 =
                TDUMat4x4MulVec( param_2->getModelMatrix(), local_30 );
            local_30 = TDUMat4x4MulVec( gActiveCamToWorld, local_40 );

            float local_34 = local_30.z();
            if ( ( pBucket.Flags >> 1 & 1 ) !=
                 0 ) { // Back to front/front to back sort flag?
                local_34 = local_30.z() * -1.0f;
            }
            peVar3 = InsertBasedOnDepth( peVar2, local_34 );
            peVar3->ZSort = local_34;
        }
    } else {
        peVar3 = &peVar2->MaterialCommands.emplace_back();
    }

    if ( bBindNodeToMaterial ) {
        peVar3->pMaterial = param_1;
        peVar3->Unknown = 0x0;
        param_1->pOTNode = peVar3;
    }

    DrawCommand *puVar6 = param_3->pOTNode;
    if ( puVar6 == nullptr || param_3->pOTNodeMaterial != peVar3 ) {
        puVar6 = &peVar3->DrawCommands.emplace_back();
        puVar6->pActiveLOD = param_6;
        puVar6->Unknown = 0;
        puVar6->IsHeightmap = isHeightmap;
        puVar6->pPrimitive = param_3;
        param_3->pOTNode = puVar6;
        param_3->pOTNodeMaterial = peVar3;
    }

    TransformMatrixCommand *pfVar6 = &puVar6->Matrices.emplace_back();
    pfVar6->NumInstances = 1;
    pfVar6->Unknown = 0;
    pfVar6->ModelMatrix = param_2->getModelMatrix();
    pfVar6->pDrawList = nullptr;
    pfVar6->pInstance = param_2;
    pfVar6->pSetup = param_2->getSetup();
    pfVar6->Crossfade = crossfade; // OTDU_ADDITION

    if ( kOpaqueDepthSort && IsOpaqueDepthSortBucket( param_1->OT ) ) {
        const Eigen::Vector4f localCenter = {
            boundingSphereAndRadius.x(), boundingSphereAndRadius.y(),
            boundingSphereAndRadius.z(), 0.0f };
        const Eigen::Vector4f worldCenter =
            Mat4x4fTransform( param_2->getModelMatrix(), localCenter );
        const Eigen::Vector4f viewCenter = Mat4x4fTransform(
            gpRenderContext->getActiveCamera()->getWorldToCam(), worldCenter );
        const float depth = -viewCenter.z() - boundingSphereAndRadius.w() *
                                                  param_2->getBoundingScale();
        pfVar6->SortDepth = depth;
        puVar6->MinSortDepth = Min( puVar6->MinSortDepth, depth );
        peVar3->MinSortDepth = Min( peVar3->MinSortDepth, depth );
    }
}

void DrawCommand::execute( bool param_2, uint32_t param_3 ) {
    // FUN_005f1d30
    if ( param_2 ) {
        if ( IsHeightmap == 0 ) {
            gpRenderContext->bindPrimitive( pPrimitive, pActiveLOD );
        } else if ( IsHeightmap == 1 ) {
            gpRenderContext->bindHeightmap( pPrimitive, pActiveLOD );
        }

        if ( !Matrices.empty() ) {
            if ( ( param_3 & 4 ) != 0 ) {
#if defined( OTDU_SWITCH )
                const uint64_t instStart = SwitchExecNowUs();
                gGameFlushPhaseAccum.ExecInstancedDraws++;
#endif
                gSceneRenderer.bindPrimitiveInstance( pPrimitive,
                                                      &Matrices.front() );

                size_t uVar2 = Matrices.size();
                size_t iVar3 = 0ull;
                for ( TransformMatrixCommand &puVar1 : Matrices ) {
                    bool bVar1 = gInstanceRenderer.uploadInstance(
                        puVar1.pInstance, &puVar1, iVar3 == uVar2 - 1 );
                    if ( !bVar1 ) {
                        gpRenderContext->drawIndexedPrimitive( pPrimitive );
                    }
                    iVar3++;
                }

                gInstanceRenderer.unbind();
                SetupGraph::Unbind( 1 );
#if defined( OTDU_SWITCH )
                gGameFlushPhaseAccum.ExecInstBindUs +=
                    SwitchExecNowUs() - instStart;
#endif
            } else {
                for ( TransformMatrixCommand &cmd : Matrices ) {
                    cmd.execute( IsHeightmap, pPrimitive, pActiveLOD );
                }
            }
        }
    }
    Matrices.clear();
}

void DrawCommandMaterial::execute() {
    // FUN_005f1e60
#if defined( OTDU_SWITCH )
    const uint64_t matStart = SwitchExecNowUs();
#else
    const uint64_t matStart = 0;
#endif
    gSceneRenderer.reset();
    const bool bMaterialBound = gpRenderContext->bindMaterial( pMaterial );
#if defined( OTDU_SWITCH )
    const uint64_t matAfterBind = SwitchExecNowUs();
    gGameFlushPhaseAccum.ExecMatBindUs += matAfterBind - matStart;
#endif
    gSceneRenderer.bindMaterial( pMaterial );
#if defined( OTDU_SWITCH )
    gGameFlushPhaseAccum.ExecMatSceneUs += SwitchExecNowUs() - matAfterBind;
#endif

    for ( DrawCommand &drawCmd : DrawCommands ) {
        drawCmd.execute( bMaterialBound, pMaterial->FXFlags );

        drawCmd.pPrimitive->pOTNode = nullptr;
        drawCmd.pPrimitive->pOTNodeMaterial = nullptr;
    }
    DrawCommands.clear();
}

void SceneSetupCommand::execute() {
    // FUN_005f2150
    pLightSetupNode->execute(); // FUN_00513950 (inlined)

    for ( DrawCommandMaterial &materialCmd : MaterialCommands ) {
        materialCmd.execute();

        materialCmd.pMaterial->pOTNode = nullptr;
    }
    MaterialCommands.clear();
}

SceneSetupCommand *
RenderBucketData::allocateSceneSetupCommand( LightSetupNode *param_2 ) {
    // FUN_00fe89f8
    if ( param_2 == nullptr ) {
        param_2 = &DAT_00fe89f8;
    }

    for ( auto &setupCmd : SceneSetupCommands ) {
        if ( setupCmd.pLightSetupNode == param_2 ) {
            return &setupCmd;
        }
    }

    SceneSetupCommand cmd;
    cmd.pLightSetupNode = param_2;
    return &SceneSetupCommands.emplace_back( cmd );
}

void TransformMatrixCommand::execute( uint32_t isHeightmap,
                                      Primitive *param_3,
                                      InstanceLOD *param_4 ) {
    // FUN_005f17d0
#if defined( OTDU_SWITCH )
    const uint64_t execStart = SwitchExecNowUs();
    gGameFlushPhaseAccum.ExecMatrixDraws++;
#endif
    gSceneRenderer.pActiveInstance = pInstance;
    gSceneRenderer.pActiveDrawList = pDrawList;
    gSceneRenderer.pActiveTransform = this;
    gSceneRenderer.ActiveLODOverride = Crossfade.LODIndex; // OTDU_ADDITION

    pSetup->bind( 1 );
#if defined( OTDU_SWITCH )
    uint64_t execT = SwitchExecNowUs();
    gGameFlushPhaseAccum.ExecSetupBindUs += execT - execStart;
#endif
    if ( -1 < NumInstances && NumInstances < 2 ) {
        gpRenderContext->bindInstance( this, this->pInstance );
    }
#if defined( OTDU_SWITCH )
    {
        const uint64_t t = SwitchExecNowUs();
        gGameFlushPhaseAccum.ExecInstBindUs += t - execT;
        execT = t;
    }
#endif

    // Apply scissor override (if any)
    gpScissorOverride = nullptr;
    if ( pSetup->applyScissor() ) {
        OTDU_ASSERT( pSetup );
        gEdRender.pRenderDevice->setScissor( *gpScissorOverride );
    }

    // OTDU_ADDITION: night lit windows (per instance profile and seed) and
    // emissive signs.
    BindOTDUWindowConstants( pInstance );
    BindOTDUEmissiveConstants();
    if ( Crossfade.Flags != 0u ) {
        gEdRender.pRenderDevice->setLODDither( Crossfade.Threshold,
                                               Crossfade.Flags );
    }

    if ( isHeightmap == 0 ) {
        // OTDU_ADDITION: draw list primitives drawn by their owner
        DrawListCustomDraw *pCustomDraw =
            ( pDrawList != nullptr ) ? pDrawList->findCustomDraw( param_3 )
                                     : nullptr;
        if ( pCustomDraw != nullptr ) {
            pCustomDraw->draw( param_3 );
        } else {
            gpRenderContext->drawIndexedPrimitive( param_3 );
        }
    } else if ( isHeightmap == 1 ) {
        gpRenderContext->drawHeightmap( param_3, param_4 );
    }
#if defined( OTDU_SWITCH )
    {
        const uint64_t t = SwitchExecNowUs();
        gGameFlushPhaseAccum.ExecDrawCmdUs += t - execT;
        execT = t;
    }
#endif
    UnbindOTDUEmissiveConstants();
    if ( Crossfade.Flags != 0u ) {
        gEdRender.pRenderDevice->setLODDither( 0.0f, 0u );
    }
    gSceneRenderer.ActiveLODOverride = -1;

    SetupGraph::Unbind( 1 );
}
