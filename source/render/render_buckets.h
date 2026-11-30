#pragma once

#include "core/ed_std_allocator.h"
#include "core/recycling_allocator.h"
#include "instance.h"

#include <cmath>
#include <list>

struct Primitive;
class DrawList;
class SetupGraph;
class LightSetupNode;
struct Material;
struct BucketConfiguration;

// Rebuilt every frame on the render thread; nodes are recycled instead of
// going through malloc/free (retail uses fixed-size pools).
template <class T> using edFrameList = std::list<T, edRecyclingAllocator<T>>;

enum eRenderBucket : uint16_t {
    RB_Car = 0x00,
    RB_CarAlphaTest = 0x01,
    RB_Avatar = 0x02,
    RB_AvatarAlphaTest = 0x03,
    RB_Building = 0x04,
    RB_BuildingAlphaTest = 0x05,
    RB_Vegetation = 0x06,
    RB_VegetationAlphaTest = 0x07,
    RB_Opaque = 0x08,
    RB_AlphaTest = 0x09,
    RB_Road = 0x0a,
    RB_Heightmap = 0x0b,
    RB_HeightmapAlphaTest = 0x0c,
    RB_HeightmapAlpha = 0x0d,
    RB_WaterSea = 0x0e,
    RB_Water = 0x0f,
    RB_WaterFullAlpha = 0x10,
    RB_Cloud = 0x11,
    RB_CloudFullAlpha = 0x12,
    RB_RoadPatch = 0x13,
    RB_Shadow = 0x14,
    RB_HardInst = 0x15,
    RB_FullAlphaFar = 0x16,
    RB_Impostor = 0x17,
    RB_ImpostorFar = 0x18,
    RB_TallGrass = 0x19,
    RB_Electrical = 0x1a,
    RB_AvatarAlpha = 0x1b,
    RB_BuildingAlpha = 0x1c,
    RB_BuildingFullAlpha = 0x1d,
    RB_AvatarFullAlpha0 = 0x1e,
    RB_AvatarFullAlpha1 = 0x1f,
    RB_AvatarFullAlpha2 = 0x20,
    RB_AvatarFullAlpha3 = 0x21,
    RB_CarAlpha = 0x22,
    RB_VegetationAlpha = 0x23,
    RB_VegetationFullAlpha = 0x24,
    RB_ShadowPlane = 0x25,
    RB_Alpha = 0x26,
    RB_ShadowInt = 0x27,
    RB_FullAlpha = 0x28,
    RB_Sun = 0x29,
    RB_FrontEnd = 0x2a,
    RB_Video = 0x2b,
    RB_Profile = 0x2c,

    RB_Invalid = 0x2d
};

static constexpr int32_t kNumRenderBuckets = 0x2d; // DAT_00faf470

template <typename... Ts>
static constexpr uint64_t BucketMask( Ts... buckets ) {
    return ( ... | ( 1ULL << static_cast<uint64_t>( buckets ) ) );
}

struct RenderBucket {
    uint16_t TransparencyOrder;
    const char *pName;
    uint32_t Flags;
    float Time;
};

extern RenderBucket gRenderBuckets[kNumRenderBuckets]; // DAT_00f71ef8

// OTDU_ADDITION: front-to-back ordering of opaque buckets
struct RenderBucketData;
static constexpr bool kOpaqueDepthSort = false;
static constexpr float kNoSortDepth = 3.402823466e+38f;
bool IsOpaqueDepthSortBucket( const uint32_t bucketIndex );
void SortBucketFrontToBack( RenderBucketData &bucket );

// OTDU_ADDITION: LOD crossfade
static constexpr uint32_t kLODDitherEnabled = 1u;
static constexpr uint32_t kLODDitherOutgoing = 2u;
static constexpr uint32_t kLODDitherIncoming = 4u;
static constexpr float kLODCrossfadeBand = 0.25f;
static constexpr float kLODCrossfadeMinSphereDistance = 2.0f;
static constexpr int32_t kLODCrossfadeLevels = 8;
inline int32_t GetLODCrossfadeLevel( const float crossfade ) {
    const int32_t level =
        static_cast<int32_t>( std::ceil( crossfade * kLODCrossfadeLevels ) );
    return level < 1
               ? 1
               : ( level > kLODCrossfadeLevels ? kLODCrossfadeLevels : level );
}
inline float GetLODCrossfadeLevelThreshold( const int32_t level ) {
    return static_cast<float>( level ) / kLODCrossfadeLevels;
}

struct LODCrossfade {
    int32_t LODIndex = -1; // -1 = the instance's active LOD
    float Threshold = 0.0f;
    uint32_t Flags = 0u; // kLODDither*
};

extern bool gbLODCrossfade;
extern LODCrossfade gPendingLODCrossfade;

struct TransformMatrixCommand {
    Matrix4x4f_t ModelMatrix = Matrix4x4f_t::Identity();
    int32_t NumInstances = -1;
    uint32_t Unknown = 0;
    DrawList *pDrawList = nullptr;
    Instance *pInstance = nullptr;
    const SetupGraph *pSetup = nullptr;
    float SortDepth = kNoSortDepth; // OTDU_ADDITION (see kOpaqueDepthSort)
    LODCrossfade Crossfade;         // OTDU_ADDITION

    void
    execute( uint32_t isHeightmap, Primitive *param_3, InstanceLOD *param_4 );
};
extern edStdAllocator<TransformMatrixCommand> gTransformMatCommandAllocator;

struct DrawCommand {
    uint32_t IsHeightmap = 0;
    uint32_t Unknown = 0;
    Primitive *pPrimitive = nullptr;
    InstanceLOD *pActiveLOD = nullptr;
    edFrameList<TransformMatrixCommand> Matrices;
    float MinSortDepth = kNoSortDepth; // OTDU_ADDITION

    void execute( bool param_2, uint32_t param_3 );
};
extern edStdAllocator<DrawCommand> gDrawCommandAllocator;

struct DrawCommandMaterial {
    uint32_t Unknown = 0;
    float ZSort = 0.0f;
    Material *pMaterial = nullptr;
    edFrameList<DrawCommand> DrawCommands;
    float MinSortDepth = kNoSortDepth; // OTDU_ADDITION

    void execute();
};
extern edStdAllocator<DrawCommandMaterial> gDrawCommandMatAllocator;

struct SceneSetupCommand {
    LightSetupNode *pLightSetupNode = nullptr;
    edFrameList<DrawCommandMaterial> MaterialCommands;

    void execute();
};
extern edStdAllocator<SceneSetupCommand> gSceneSetupCmdAllocator;

struct RenderBucketData {
    uint32_t Index = 0;
    uint32_t Flags = 0;
    char pName[0x20] = "";

    edFrameList<DrawCommand> DrawCommands;
    edFrameList<SceneSetupCommand> SceneSetupCommands;

    SceneSetupCommand *allocateSceneSetupCommand( LightSetupNode *param_2 );
};

bool AllocateRenderBuckets( BucketConfiguration *param_1 );
void FreeRenderBuckets();
void FUN_00601d10( Material *param_1 );
void FUN_00601d70( Material *param_1 );

void AddPrimToBucket( Material *param_1,
                      Instance *param_2,
                      Primitive *param_3,
                      const uint32_t isHeightmap,
                      Eigen::Vector4f &boundingSphereAndRadius,
                      InstanceLOD *param_6 );
void AddPrimToBucket( Material *param_1,
                      DrawList *param_2,
                      const Matrix4x4f_t &param_3,
                      Primitive *param_4,
                      SetupGraph *param_5,
                      const uint32_t isHeightmap );

extern RenderBucketData *gRenderBucketDatas;
extern uint32_t gNumRenderBuckets;
extern LightSetupNode DAT_00fe89f8;
