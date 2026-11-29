#pragma once

#include <Jolt/Jolt.h>

#ifdef JPH_DEBUG_RENDERER
#include <Jolt/Renderer/DebugRendererSimple.h>

#include <vector>

class DrawList;
struct Material;

namespace JPH {
    class PhysicsSystem;
}

class JoltDebugRenderer final : public JPH::DebugRendererSimple {
public:
    JoltDebugRenderer();
    ~JoltDebugRenderer() override;

    void capture( JPH::PhysicsSystem &system,
                  const Eigen::Vector4f &cameraShiftedPosition );
    void submit( Material *pMaterial );

    void DrawLine( JPH::RVec3Arg inFrom,
                   JPH::RVec3Arg inTo,
                   JPH::ColorArg inColor ) override;
    void DrawText3D( JPH::RVec3Arg inPosition,
                     const std::string_view &inString,
                     JPH::ColorArg inColor,
                     float inHeight ) override;

private:
    struct LineVertex {
        float X;
        float Y;
        float Z;
        uint32_t Color;
    };

    std::vector<LineVertex> vertices;
    DrawList *pDrawList = nullptr;
};
#endif
