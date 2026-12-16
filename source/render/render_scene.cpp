#include "shared.h"
#include "render_scene.h"

#include "render/2dm.h"
#include "render/3dd.h"
#include "render/3dg.h"
#include "render/draw_list.h"
#include "render/ed_render.h"
#include "render/frame_graph.h"
#include "render/gs_render.h"
#include "render/hiearchy_node.h"
#include "render/instance.h"
#include "render/light.h"
#include "render/material.h"
#include "render/render_buckets.h"
#include "render/render_context.h"
#include "render/setup_node.h"

#include "core/mutex.h"
#include "core/frame_hitch_tracker.h"

static TestDriveMutex gDynamicDrawListMutex( "DynDrawList" ); // DAT_00fac6a0
static TestDriveMutex gDynamicInstancesMutex( "DynInstances" );
static TestDriveMutex gDynamicHiearchyMutex( "DynHiearchy" ); // DAT_00fac820
static TestDriveMutex
    gDynamicInstancesOverloadMutex( "DynInstOverload" ); // DAT_00fac760
static TestDriveMutex
    gDynamicInstancesArrayMutex( "DynInstArray" ); // DAT_00fac7c0

RenderScene::RenderScene()
    : RenderObjectBase(),
      frustum(),
      fogDesc(),
      pActiveCamera( nullptr ),
      pActiveViewport( nullptr ),
      flags( 0u ),
      bucketsMask( 0xffffffffffffffff ),
      activeVertexShaderIndex( 0u ),
      activePixelShaderIndex( 0u ),
      pDrawCommands( nullptr ),
      bOrthoProjection( false ) {
    memset( vectorRegister, 0,
            sizeof( Eigen::Vector4f * ) * kMaxNumCustomUniforms );
}

RenderScene::~RenderScene() {}

void RenderScene::destroy() {
    // FUN_0050b1e0
    while ( SetupNode *pLightNode = sceneSetup.findLightNode() ) {
        sceneSetup.removeNode( pLightNode );
    }

    while ( SetupNode *pClipPlaneNode = sceneSetup.findClipPlaneNode() ) {
        sceneSetup.removeNode( pClipPlaneNode );
    }

    freeDrawCommands();
    gEdRender.pFrameGraph->removeObject( this );
}

void RenderScene::create( Camera *param_2,
                          Viewport *param_3,
                          FramebufferAttachments *param_4,
                          uint32_t param_5,
                          const char *param_6,
                          bool param_7,
                          RenderScene *param_8,
                          RenderScene *param_9 ) {
    // FUN_0050b140
    if ( param_9 == nullptr ) {
        initialize( param_2, param_3, param_4, param_5, param_6 );
    } else {
        copy( param_9, param_6 );
        flags = flags | param_5;
        if ( param_2 != nullptr ) {
            pActiveCamera = param_2;
            frustum.setCamera( param_2, bOrthoProjection );
        }
        if ( param_3 != nullptr ) {
            pActiveViewport = param_3;
        }
        if ( param_4 != nullptr ) {
            framebufferAttachments = param_4;
        }
    }

    if ( param_8 != nullptr ) {
        gEdRender.pFrameGraph->insertAfterObject( this, param_8 );
        return;
    }

    gEdRender.pFrameGraph->pushObject( this, param_7 );
}

void RenderScene::enqueueDynamicDrawList( DrawList *pDrawList ) {
    // FUN_00403080
    ScopedMutexLock lock( &gDynamicDrawListMutex );
    pDrawCommands->DynamicDrawLists.push_front( pDrawList );
}

void RenderScene::enqueueDynamicInstance( Instance *pInstance ) {
    // FUN_00413b30
    ScopedMutexLock lock( &gDynamicInstancesMutex );
    pDrawCommands->DynamicInstances.push_front( pInstance );
}

void RenderScene::enqueueDynamicHiearchy( HiearchyNode *pNode ) {
    // FUN_00411200
    ScopedMutexLock lock( &gDynamicHiearchyMutex );
    pDrawCommands->DynamicHiearchies.push_front( pNode );
}

void RenderScene::enqueueStaticHiearchy( HiearchyNode *pNode ) {
    // FUN_00410d80
    ScopedMutexLock lock( &gDynamicHiearchyMutex );
    pDrawCommands->StaticHiearchies.push_front( pNode );
}

void RenderScene::removeStaticHiearchy( HiearchyNode *pNode ) {
    // FUN_00410cc0
    ScopedMutexLock lock( &gDynamicHiearchyMutex );

    for ( auto it = pDrawCommands->StaticHiearchies.begin();
          it != pDrawCommands->StaticHiearchies.end(); ++it ) {
        if ( *it == pNode ) {
            pDrawCommands->StaticHiearchies.erase( it );
            return;
        }
    }
}

void RenderScene::enqueueDynamicInstanceArray(
    std::vector<Instance *> *pInstances ) {
    ScopedMutexLock lock( &gDynamicInstancesArrayMutex );
    pDrawCommands->DynamicInstancesArrays.push_back( pInstances );
}

void RenderScene::enqueueDynamicInstanceWithCustomMaterial(
    Instance *pInstance, Material *pMaterial ) {
    ScopedMutexLock lock( &gDynamicInstancesOverloadMutex );
    pDrawCommands->DynamicInstancesWithCustomMat.emplace_front( pInstance,
                                                                pMaterial );
}

void RenderScene::initialize( Camera *param_2,
                              Viewport *param_3,
                              FramebufferAttachments *param_4,
                              uint32_t param_5,
                              const char *param_6 ) {
    // FUN_00508ac0
    setName( ( param_6 != nullptr ) ? param_6 : "Scn-Anonymous" );

    pActiveCamera = param_2;
    frustum.setCamera( param_2, false );
    pActiveViewport = param_3;
    framebufferAttachments = param_4;
    bOrthoProjection = false;
    flags = param_5;

    pDrawCommands = new RenderSceneCommands();
    pDrawCommands->RefCount++;
}

void RenderScene::copy( RenderScene *param_2, const char *param_3 ) {
    // FUN_00508b90
    setName( ( param_3 != nullptr ) ? param_3 : param_2->getName() );

    pActiveCamera = param_2->pActiveCamera;
    pActiveViewport = param_2->pActiveViewport;
    framebufferAttachments = param_2->framebufferAttachments;
    flags = 0;
    frustum.setCamera( param_2->pActiveCamera, param_2->bOrthoProjection );
    bOrthoProjection = param_2->bOrthoProjection;
    flags = flags | param_2->flags;

    if ( pDrawCommands != nullptr ) {
        pDrawCommands->RefCount--;
    }

    pDrawCommands = param_2->pDrawCommands;
    pDrawCommands->RefCount++;
}

void RenderScene::setSceneType( bool param_1 ) {
    bOrthoProjection = param_1;
    frustum.setCamera( pActiveCamera, bOrthoProjection );
}

void RenderScene::setShaderIndexes( uint32_t vsIndex, uint32_t psIndex ) {
    activeVertexShaderIndex = vsIndex;
    activePixelShaderIndex = psIndex;
}

void RenderScene::addLightSetup( LightSetupNode *param_2 ) {
    // FUN_0050b110
    if ( param_2 != nullptr ) {
        sceneSetup.addNode( param_2 );
    }
}

void RenderScene::copyDrawCommands( RenderScene *param_2 ) {
    // FUN_00508a90
    if ( param_2 != nullptr ) {
        if ( pDrawCommands != nullptr ) {
            pDrawCommands->RefCount--;
        }
        pDrawCommands = param_2->pDrawCommands;
        pDrawCommands->RefCount++;
    }
}

void RenderScene::freeDrawCommands() {
    // FUN_00508a40
    if ( pDrawCommands != nullptr && pDrawCommands->RefCount != 0 ) {
        pDrawCommands->RefCount--;
    }

    pDrawCommands = nullptr;
}

void RenderScene::removeDynamicDrawCommands() {
    // FUN_00508f10
    pDrawCommands->DynamicDrawLists.clear();
    pDrawCommands->DynamicHiearchies.clear();
    pDrawCommands->DynamicInstances.clear();
    pDrawCommands->DynamicInstancesArrays.clear();
    pDrawCommands->DynamicInstancesWithCustomMat.clear();
}

void RenderScene::submitDrawCommands( uint32_t param_2 ) {
    // FUN_00508c10
    gpRenderContext->beginRenderScene( this );
#ifdef OTDU_SWITCH
    const auto submitStart = std::chrono::steady_clock::now();
    auto markPhase = [&]( const char *pTag, const double sinceMs ) {
        if ( sinceMs >= 2.0 ) {
            HitchTrace( pTag, uint32_t( sinceMs * 10.0 ) );
        }
    };
#endif

    for ( DrawList *peVar2 : pDrawCommands->StaticDrawLists ) {
        gpRenderContext->submitDrawListToBucket( peVar2 );
    }
#ifdef OTDU_SWITCH
    const double staticListsMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - submitStart )
            .count();
    markPhase( "submit.staticlists", staticListsMs );
#endif

    for ( Instance *peVar2 : pDrawCommands->StaticInstances ) {
        gpRenderContext->submitInstance( peVar2 );
    }
#ifdef OTDU_SWITCH
    const double staticInstancesMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - submitStart )
            .count();
    markPhase( "submit.staticinstances", staticInstancesMs );
#endif

    for ( HiearchyNode *peVar5 : pDrawCommands->StaticHiearchies ) {
        for ( uint16_t iVar13 = peVar5->NumChildren + 1; iVar13 != 0;
              iVar13 = iVar13 + -1 ) {
            gpRenderContext->submitInstance( peVar5->pInstance );
            peVar5 = peVar5->pNext;
        }
    }
#ifdef OTDU_SWITCH
    const double staticHierMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - submitStart )
            .count();
    markPhase( "submit.statichier", staticHierMs );
#endif

    for ( DrawList *peVar2 : pDrawCommands->DynamicDrawLists ) {
        gpRenderContext->submitDrawListToBucket( peVar2 );
    }

    for ( Instance *peVar2 : pDrawCommands->DynamicInstances ) {
        gpRenderContext->submitInstance( peVar2 );
    }

    for ( InstanceWithCustomMaterial &peVar6 :
          pDrawCommands->DynamicInstancesWithCustomMat ) {
        Instance *peVar7 = peVar6.pInstance;
        if ( ( ( peVar7->getFlags() >> 2 & 1 ) == 0 ) &&
             ( peVar7->getNumLODs() != 0 ) ) {
            if ( ( peVar7->getFlags() >> 1 & 1 ) != 0 ) {
                peVar7->calculateLOD( gpRenderContext->getActiveCamera() );
            }

            if ( peVar7->getActiveLODIndex() < kMaxNumLOD ) {
                void *piVar8 = peVar7->getLOD( peVar7->getActiveLODIndex() )
                                   .pHashcode->pEntry;

                uint32_t pMagic = *(uint32_t *)piVar8;
                if ( pMagic == kObjectMagic ) {
                    RenderObject *pObj =
                        (RenderObject *)( (uint8_t *)piVar8 + 0x10 );
                    gpRenderContext->submitInstanceWithCustomMaterial(
                        pObj, &peVar6 );
                }
            }
        }
    }

    for ( auto &peVar10 : pDrawCommands->DynamicInstancesArrays ) {
        for ( Instance *peVar2 : *peVar10 ) {
            gpRenderContext->submitInstance( peVar2 );
        }
    }

    for ( HiearchyNode *peVar5 : pDrawCommands->DynamicHiearchies ) {
        for ( uint16_t iVar13 = peVar5->NumChildren + 1; iVar13 != 0;
              iVar13 = iVar13 + -1 ) {
            gpRenderContext->submitInstance( peVar5->pInstance );
            peVar5 = peVar5->pNext;
        }
    }
#ifdef OTDU_SWITCH
    {
        const double submitEndMs =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - submitStart )
                .count();
        if ( submitEndMs >= 2.0 ) {
            HitchTrace( "submit.end", uint32_t( submitEndMs * 10.0 ) );
        }
    }
#endif
}

bool RenderScene::FUN_00508930( Material *param_2 ) const {
    // FUN_00508930
    return ( ( 1ull << param_2->OT ) & bucketsMask ) != 0;
}
