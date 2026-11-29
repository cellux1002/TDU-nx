#include "shared.h"
#include "jolt_debug_renderer.h"

#ifdef JPH_DEBUG_RENDERER
#include "core/color.h"
#include "render/draw_list.h"
#include "render/gs_render.h"
#include "render/render_scene.h"

#include <Jolt/Physics/PhysicsSystem.h>

static constexpr uint32_t kMaxJoltDebugVertices = 262144u;

JoltDebugRenderer::JoltDebugRenderer() : JPH::DebugRendererSimple() {
    vertices.reserve( kMaxJoltDebugVertices );
}

JoltDebugRenderer::~JoltDebugRenderer() {
    if ( pDrawList != nullptr ) {
        pDrawList->destroy();
        delete pDrawList;
        pDrawList = nullptr;
    }
}

void JoltDebugRenderer::capture(
    JPH::PhysicsSystem &system, const Eigen::Vector4f &cameraShiftedPosition ) {
    vertices.clear();
    SetCameraPos( JPH::RVec3( cameraShiftedPosition.x(),
                              cameraShiftedPosition.y(),
                              cameraShiftedPosition.z() ) );

    JPH::BodyManager::DrawSettings settings;
    settings.mDrawShapeWireframe = true;
    system.DrawBodies( settings, this );
    system.DrawConstraints( this );
    NextFrame();
}

void JoltDebugRenderer::submit( Material *pMaterial ) {
    if ( vertices.empty() || gpRender == nullptr ) {
        return;
    }

    if ( pDrawList == nullptr ) {
        pDrawList = new DrawList();
        if ( !pDrawList->initialize( 1, kMaxJoltDebugVertices, 0, true, nullptr,
                                     "JoltDebug", false ) ) {
            pDrawList->destroy();
            delete pDrawList;
            pDrawList = nullptr;
            return;
        }
    }

    pDrawList->reset();
    pDrawList->setIdentityTransform();
    pDrawList->setActiveMaterial( pMaterial );
    if ( !pDrawList->beginPrimitive(
             ePrimitiveType::PT_Line,
             static_cast<int32_t>( vertices.size() ) ) ) {
        return;
    }
    for ( const LineVertex &vertex : vertices ) {
        pDrawList->setDiffuse( 0, ColorRGBA( vertex.Color ) );
        pDrawList->pushVertex( vertex.X, vertex.Y, vertex.Z );
    }
    pDrawList->commitPrimitive();

    gpRender->getRenderPass<eRenderPass::RP_Near>()
        .pScene->enqueueDynamicDrawList( pDrawList );
}

void JoltDebugRenderer::DrawLine( JPH::RVec3Arg inFrom,
                                  JPH::RVec3Arg inTo,
                                  JPH::ColorArg inColor ) {
    if ( vertices.size() + 2 > kMaxJoltDebugVertices ) {
        return;
    }
    const uint32_t color =
        ColorRGBA( inColor.b, inColor.g, inColor.r, inColor.a ).Color;
    vertices.push_back( { float( inFrom.GetX() ), float( inFrom.GetY() ),
                          float( inFrom.GetZ() ), color } );
    vertices.push_back( { float( inTo.GetX() ), float( inTo.GetY() ),
                          float( inTo.GetZ() ), color } );
}

void JoltDebugRenderer::DrawText3D( JPH::RVec3Arg /*inPosition*/,
                                    const std::string_view & /*inString*/,
                                    JPH::ColorArg /*inColor*/,
                                    float /*inHeight*/ ) {}
#endif
