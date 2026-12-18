#pragma once

#include <vector>

#include "area_geometry.h"
#include "game/scenaric/mng_actor.h"
#include "impostor.h"
#include "render/2db.h"
#include "render/2dm.h"
#include "render/3dd.h"
#include "render/3dg.h"
#include "render/uva.h"
#include "render/file_collection_2d.h"
#include "render/file_collection_3d.h"
#include "render/heightmap_renderer.h"
#include "render/hiearchy_node.h"

class RenderScene;
class RenderPST;
struct Material;

// Per-sector spatial entity grid (used by .PMI and other world entities)
struct SectorEntityGrid {
    float cellSize = 0.0f; // Units per cell
    float originX = 0.0f;
    float originZ = 0.0f;
    int32_t stride = 0; // Row stride (incl. border)
    bool bValid = false;

    std::vector<std::vector<Entity *>> cells;
};

struct DynamicPropStream {
    static constexpr uint32_t kNumCells = 0x199; // 409 clipmap tiles

    std::array<std::vector<Entity *>, kNumCells> buckets;
    std::vector<Entity *> active;
    bool bValid = false;

    void reset() {
        for ( std::vector<Entity *> &cell : buckets ) {
            cell.clear();
        }
        active.clear();
        bValid = false;
    }
};

class SectorGeometry {
public:
    // A render resource paired with the bank entry it was instanciated from
    // (mirrors BankVehicle::ResourcesToLoad).
    template <typename T> struct ResourcesToLoad {
        T Resource = T();
        void *pResourceMemory = nullptr;
    };

public:
    static constexpr uint32_t kMaxNum2DB = 256;
    static constexpr uint32_t kMaxNumUVA = 0x80;

    // The sector's impostor billboard render set.
    struct ImpostorRenderSet {
        Render3DD render3DD;
        Render3DG render3DG;
        Render2DM render2DM;
        std::array<ResourcesToLoad<Render2DB>, kMaxNum2DB> set2DB;
        std::array<RenderUVA, kMaxNumUVA> setUVA;
        uint32_t num2DB = 0;
        uint32_t numUVA = 0;
        FileCollection3D collection;
        bool bValid = false;
    };

    static constexpr uint32_t kMaxRoadResourceSlots = 16;

    struct RoadResourceEntry {
        void *pResource = nullptr; // bank resource data
        uint32_t size = 0;
        void *pContextA = nullptr;
        void *pContextB = nullptr;
        bool bValid = false;
    };

    struct RoadResourceList {
        std::array<RoadResourceEntry, kMaxRoadResourceSlots> slots;
        int32_t count = 0;
    };

    struct RoadResourceRegistry {
        int32_t bufferToggle = 0;
        RoadResourceList type4[2];
        RoadResourceList type1b[2];
        RoadResourceList network[2];
        RoadResourceList block[2];
    };

public:
    SectorGeometry();

    int32_t gatherEntities( const Eigen::Vector4f &refPos,
                            int32_t cellRadius,
                            int32_t entityType,
                            Entity **pOut,
                            int32_t maxCount ) const;

    void rebaseRenderInstances( const Eigen::Vector4f &streamOrigin );
    void rebaseHeightmapInstance( const Eigen::Vector4f &streamOrigin );
    void rebaseImpostors( const Eigen::Vector4f &streamOrigin );
    void shiftImpostors( const Eigen::Vector4f &offset,
                         const Eigen::Vector4f &streamOrigin );
    static void WriteImpostorUVOrigin( Material *pMaterial,
                                       float originX,
                                       float originZ,
                                       bool bInit );
    void instanciateObjectNodes( float offsetX,
                                 float offsetZ,
                                 const Eigen::Vector4f &streamOrigin );
    void rebaseObjectNodes( const Eigen::Vector4f &streamOrigin );
    void submitObjectNodes( RenderScene *pScene );
    void submitObjectNodeInstances( RenderScene *pScene );
    void uninstanciateObjectNodes();

    void instanciateHeightmapEnvInstances( InstanceEntry *pInstanceEntry,
                                           uint64_t hashcode,
                                           eTerrainTier tier );
    void releaseHeightmapEnvInstances();
    Instance *getHeightmapInstance( uint32_t index ) const;
    void submitHeightmapInstance( RenderScene *pScene, uint32_t index );
    void patchObjectsGroupMaterials( const Eigen::Vector4f &worldCorner,
                                     const Eigen::Vector4f &streamOrigin );
    void rebaseDetail2Materials( const Eigen::Vector4f &streamOrigin );

    // OTDU_ADDITION: the stream origin only changes on a sector shift; the
    // per-frame rebase loops (impostors/object nodes/detail materials) are
    // skipped while it stays the same.
    bool needsRebase( const Eigen::Vector4f &streamOrigin ) const {
        return !bHasRebasedOrigin || rebasedOrigin != streamOrigin;
    }
    void markRebased( const Eigen::Vector4f &streamOrigin ) {
        rebasedOrigin = streamOrigin;
        bHasRebasedOrigin = true;
    }

    void registerRoadType4( void *pResource,
                            uint32_t size,
                            void *pCtxA,
                            void *pCtxB );
    void registerRoadType1b( void *pResource,
                             uint32_t size,
                             void *pCtxA,
                             void *pCtxB );
    void registerRoadNetwork( void *pResource, uint32_t size );
    void registerRoadBlock( void *pBlock );

public:
    MngActor mngActor;
    Render3DD render3DD;
    Render3DG render3DG;
    Render2DM render2DM;
    std::array<ResourcesToLoad<Render2DB>, kMaxNum2DB> set2DB;
    uint32_t num2DB;
    FileCollection3D collection;
    HiearchyNode *pRenderNode = nullptr;
    std::vector<Instance *> renderInstances;
    std::vector<Eigen::Vector4f> renderInstanceAbsPos;

    Instance *pHeightmapInstance = nullptr;
    Eigen::Vector4f heightmapAbsPos = Eigen::Vector4f::Zero();

    std::array<uint8_t, kHeightmapNumRealTile * kHeightmapNumRealTile>
        heightmapTileMask = {};
    // Previous frame's computed per-tile LOD, written back by drawHeightmap so
    // the differ-check seam stitch can compare edges (see Instance LOD cache).
    std::array<uint8_t, kHeightmapNumRealTile * kHeightmapNumRealTile>
        heightmapLODCache = {};
    std::array<uint8_t, kHeightmapNumRealTile * kHeightmapNumRealTile>
        heightmapWorkGrid = {};
    std::array<uint8_t, kHeightmapNumCoarseCell> heightmapCoarseVis = {};
    bool bHeightmapVisible = false;

    static constexpr uint32_t kNumHeightmapEnvInstances = 2;
    std::array<Instance *, kNumHeightmapEnvInstances> heightmapEnvInstances = {
        nullptr, nullptr };
    std::array<
        std::array<uint8_t, kHeightmapNumRealTile * kHeightmapNumRealTile>,
        kNumHeightmapEnvInstances>
        heightmapEnvLODCaches = {};
    std::vector<uint8_t> heightmapEnvMaterialBank;
    Material *pHeightmapEnvMaterial = nullptr;

    std::vector<Instance *> envImpostorInstances;

    const char *pNetworkString;
    const char *pBlockString;

    HiearchyNode *pObjectNodes[2] = { nullptr, nullptr };
    bool bObjectNodeVisible[2] = { true, true };
    Eigen::Vector4f objectNodeAbsPos[2] = { Eigen::Vector4f::Zero(),
                                            Eigen::Vector4f::Zero() };

    static constexpr int32_t kMaxDetail2Materials = 0x20;
    std::vector<Material *> detail2Materials;
    Eigen::Vector4f detail2AbsOrigin = Eigen::Vector4f::Zero();
    Eigen::Vector4f impostorUVAbsOrigin = Eigen::Vector4f::Zero();

    AssetPtr<RenderFile::Section> pStaticShadowSection = {};

    // Sector electrical network ('SPEN' stream). The slot index is assigned
    // by MngElectricalNetwork; the stream pointer is set by the sector bank
    // loader.
    int32_t electricalNetworkSlot = -1;
    void *pElectricalStream = nullptr;

    void *pRoadType4Stream = nullptr;
    void *pRoadNetworkStream = nullptr;
    void *pRoadType1bStream = nullptr;
    RoadResourceRegistry roadRegistry;

    SectorEntityGrid entityGrid;
    DynamicPropStream dynamicProps;
    ImpostorGrid impostorGrids[2];
    std::array<uint8_t, ImpostorGrid::kNumCells> wooshCellFlags = {};
    ImpostorRenderSet impostorRenderSet;
    FileCollection3D *pInstanceDefManager = nullptr;
    FileCollection2D *pGroundBitmapCollection = nullptr;
    FileCollection2D *pCommonBitmapCollection = nullptr;
    const RenderPST *pImpostorTable = nullptr;

    Eigen::Vector4f rebasedOrigin = Eigen::Vector4f::Zero();
    bool bHasRebasedOrigin = false;
};
