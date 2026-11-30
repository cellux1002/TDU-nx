#pragma once

#include <array>
#include <functional>
#include <vector>

#include "render/2db.h"
#include "render/2dm.h"
#include "render/3dd.h"
#include "render/3dg.h"
#include "render/file_collection_2d.h"
#include "render/file_collection_3d.h"
#include "render/heightmap_renderer.h"
#include "render/hiearchy_node.h"
#include "render/uva.h"

class Instance;
class Bank;
struct InstanceEntry;
class SectorHeightmap;
class RenderScene;
struct Material;

enum eTerrainTier : uint32_t {
    TT_Sector = 1,
    TT_Area = 2,
    TT_World = 4,
};

// Area-tier render geometry (the coarse distant terrain/landmark set). A
// lightweight counterpart to SectorGeometry: it keeps only the 3D render set
// populated by the area bank instanciation, omitting the impostor grids, entity
// grid, electrical-network slot and embedded MngActor that areas do not use.
struct AreaGeometry {
    // A render resource paired with the bank entry it was instanciated from
    // (mirrors SectorGeometry::ResourcesToLoad).
    template <typename T> struct ResourcesToLoad {
        T Resource = T();
        void *pResourceMemory = nullptr;
    };

    static constexpr uint32_t kMaxNum2DB = 256;

    struct ObjectsRenderSet {
        static constexpr uint32_t kMaxNum2DB = 16; // FUN_00706560 2DB cap (0xf)
        static constexpr uint32_t kMaxNumUVA = 4;  // FUN_00706560 UVA cap (3)
        static constexpr uint32_t kNumObjectNodes = 2;
        static constexpr uint32_t kSubGridDim = 8;
        static constexpr uint32_t kMaxSubInstances = 256;

        Render3DD render3DD;
        Render3DG render3DG;
        Render2DM render2DM;
        std::array<ResourcesToLoad<Render2DB>, kMaxNum2DB> set2DB;
        std::array<RenderUVA, kMaxNumUVA> setUVA;
        uint32_t num2DB = 0;
        uint32_t numUVA = 0;
        FileCollection2D collection;
        FileCollection3D collection3D;

        HiearchyNode *pObjectNodes[kNumObjectNodes] = { nullptr, nullptr };
        Eigen::Vector4f objectNodeAbsPos[kNumObjectNodes] = {
            Eigen::Vector4f::Zero(), Eigen::Vector4f::Zero() };
        Instance *subInstances[kNumObjectNodes][kSubGridDim * kSubGridDim] = {};

        bool bValid = false;

        void reset();
    };

    Render3DD render3DD;
    Render3DG render3DG;
    Render2DM render2DM;
    std::array<ResourcesToLoad<Render2DB>, kMaxNum2DB> set2DB;
    uint32_t num2DB = 0;
    ObjectsRenderSet objectsRenderSet;
    FileCollection3D collection;
    HiearchyNode *pRenderNode = nullptr;
    std::vector<Instance *> renderInstances;
    std::vector<Eigen::Vector4f> renderInstanceAbsPos;

    Instance *pHeightmapInstance = nullptr;
    Eigen::Vector4f heightmapAbsPos = Eigen::Vector4f::Zero();

    static constexpr uint32_t kNumHeightmapEnvInstances = 2;
    std::array<Instance *, kNumHeightmapEnvInstances> heightmapEnvInstances = {
        nullptr, nullptr };
    std::array<
        std::array<uint8_t, kHeightmapNumRealTile * kHeightmapNumRealTile>,
        kNumHeightmapEnvInstances>
        heightmapEnvLODCaches = {};
    std::vector<uint8_t> heightmapEnvMaterialBank;
    Material *pHeightmapEnvMaterial = nullptr;

    std::array<uint8_t, kHeightmapNumRealTile * kHeightmapNumRealTile>
        heightmapTileMask = {};
    std::array<uint8_t, kHeightmapNumRealTile * kHeightmapNumRealTile>
        heightmapLODCache = {};
    std::array<uint8_t, kHeightmapNumRealTile * kHeightmapNumRealTile>
        heightmapWorkGrid = {};

    FileCollection3D *pInstanceDefManager = nullptr;
    FileCollection2D *pGroundBitmapCollection = nullptr;

    void rebaseRenderInstances( const Eigen::Vector4f &streamOrigin );
    void rebaseHeightmapInstance( const Eigen::Vector4f &streamOrigin );
    void instanciateHeightmapEnvInstances( InstanceEntry *pInstanceEntry,
                                           uint64_t hashcode,
                                           eTerrainTier tier );
    void releaseHeightmapEnvInstances();
    Instance *getHeightmapInstance( uint32_t index ) const;
    void submitHeightmapInstance( RenderScene *pScene, uint32_t index );
    void instanciateObjectNodes( int32_t areaCoordX,
                                 int32_t areaCoordY,
                                 float offsetX,
                                 float offsetZ,
                                 const Eigen::Vector4f &streamOrigin );
    void rebaseObjectNodes( const Eigen::Vector4f &streamOrigin );
    void submitObjectNodes( RenderScene *pScene,
                            int32_t tilesPerSectorX,
                            int32_t tilesPerSectorZ,
                            const AreaGeometry *pEastArea,
                            uint32_t &numSubmitted );

    void reset();
};

void InstanciateTerrainGeometry( Bank &bank,
                                 AreaGeometry &geometry,
                                 SectorHeightmap &heightmap,
                                 float offsetX,
                                 float offsetZ,
                                 eTerrainTier tier );
Material *InstallHeightmapEnvMaterial( Instance *pInstance,
                                       std::vector<uint8_t> &outBankStorage );

void SetupTerrainMaterial(
    Material *pTerrainMat,
    SectorHeightmap &heightmap,
    eTerrainTier tier,
    const std::function<Render2DB *( uint64_t hashcode )> &resolveBitmap );
void RefreshTerrainMaterialAlphaTest( Material *pTerrainMat );
