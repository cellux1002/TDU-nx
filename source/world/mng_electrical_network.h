#pragma once

#include "game/mng_base.h"

#include "render/2db.h"
#include "render/2dm.h"
#include "render/draw_list.h"
#include "render/frustum.h"
#include "render/camera/camera_base.h"

#ifdef OTDU_SWITCH
#include <condition_variable>
#include <mutex>
#include <thread>
#endif

class Sector;
struct Material;

// One attach point of a wire-bundle layout (offset relative to the post).
struct ElectricalWireAttach {
    float OffsetX;
    float OffsetY;
    float OffsetZ;
    float __PADDING__;
};
OTDU_SIZE_MUST_MATCH( ElectricalWireAttach, 0x10 );

// One wire-bundle layout from the global electrical layout stream
// ('CPEN' + 'LAYO'): the per-post attach points of a bundle and which wire
// size class (small/big tunable pairs) it uses.
struct ElectricalWireLayout {
    int32_t SizeClass; // 0 = small wires, 1 = big wires
    int32_t NumWires;
    int32_t __PADDING__[2];

    const ElectricalWireAttach *getAttachPoints() const {
        return reinterpret_cast<const ElectricalWireAttach *>( this + 1 );
    }
};
OTDU_SIZE_MUST_MATCH( ElectricalWireLayout, 0x10 );

// One pylon from a sector electrical stream ('POST' section).
struct ElectricalPost {
    float X;
    float Y;
    float Z;
    float RotationX;
    float RotationY;
    float RotationZ;
};
OTDU_SIZE_MUST_MATCH( ElectricalPost, 0x18 );

// One wire bundle between two posts ('LINK' section).
struct ElectricalLinkDef {
    uint16_t PostA;
    uint16_t LayoutA;
    uint16_t PostB;
    uint16_t LayoutB;
};
OTDU_SIZE_MUST_MATCH( ElectricalLinkDef, 0x8 );

// Parsed *.pen file
struct WorldPEN {
    const uint8_t *pBlob = nullptr;
    const int32_t *pPosts = nullptr;
    const int32_t *pLinks = nullptr;

    int32_t getNumPosts() const { return pPosts != nullptr ? *pPosts : 0; }
    int32_t getNumLinks() const { return pLinks != nullptr ? *pLinks : 0; }

    const ElectricalPost *getPost( const int32_t index ) const {
        if ( index >= getNumPosts() ) {
            return nullptr;
        }
        return reinterpret_cast<const ElectricalPost *>(
            reinterpret_cast<const uint8_t *>( pPosts ) + 0x10 +
            index * sizeof( ElectricalPost ) );
    }

    const ElectricalLinkDef *getLinkDef( const int32_t index ) const {
        return reinterpret_cast<const ElectricalLinkDef *>(
            reinterpret_cast<const uint8_t *>( pLinks ) + 0x10 +
            index * sizeof( ElectricalLinkDef ) );
    }
};

// One wire bundle registered in a network quadtree
struct ElectricalWireLink {
    uint32_t Flags = 0;
    const ElectricalLinkDef *pDef = nullptr;
    const WorldPEN *pStream = nullptr;
    float DistanceToCamera = 0.0f;
    void getBounds( Eigen::Vector4f &outMin, Eigen::Vector4f &outMax ) const;
};

struct ElectricalQTreeEntry {
    ElectricalQTreeEntry *pNext = nullptr;
    ElectricalWireLink *pLink = nullptr;
};

// 2D (XZ) quadtree node with a per-node Y extent.
struct ElectricalQTreeNode {
    ElectricalQTreeEntry *pObjects;
    ElectricalQTreeEntry **ppAppend;
    int32_t NumObjects;
    ElectricalQTreeNode *pChildren[4];
    float MinY;
    float MaxY;
};

class ElectricalQTreePool {
public:
    static constexpr int32_t kMaxNodes = 0x600;
    static constexpr int32_t kMaxEntries = 0xc00;

public:
    int32_t NumNodesInUse = 0;
    int32_t NumEntriesInUse = 0;

public:
    void initialize();
    ElectricalQTreeNode *allocateNode();
    void releaseNode( ElectricalQTreeNode *pNode );
    ElectricalQTreeEntry *allocateEntry();
    void releaseEntry( ElectricalQTreeEntry *pEntry );

private:
    ElectricalQTreeNode nodes[kMaxNodes];
    ElectricalQTreeNode *pFreeNodes[kMaxNodes];
    int32_t numFreeNodes = 0;

    ElectricalQTreeEntry entries[kMaxEntries];
    ElectricalQTreeEntry *pFreeEntries[kMaxEntries];
    int32_t numFreeEntries = 0;
};

// Axis-aligned query box passed down the quadtree traversal ({min, max},
// the Y range is patched per node from its stored extent).
struct ElectricalQTreeBox {
    Eigen::Vector4f Min = Eigen::Vector4f::Zero();
    Eigen::Vector4f Max = Eigen::Vector4f::Zero();
};

struct ElectricalNetwork {
    static constexpr int32_t kMaxLinks = 400;

    WorldPEN Stream;
    const Sector *pSector = nullptr;
    Eigen::Vector4f BoundsA = Eigen::Vector4f::Zero();
    Eigen::Vector4f BoundsB = Eigen::Vector4f::Zero();
    ElectricalQTreeBox QueryBounds;
    int32_t QTreeMinSubdiv = 3;
    int32_t QTreeMaxSubdiv = 5;
    int32_t QTreeMaxObjPerLeaf = 1;
    ElectricalQTreePool *pPool = nullptr;
    ElectricalQTreeNode *pRoot = nullptr;

    std::array<ElectricalWireLink, kMaxLinks> Links;
    bool bActive = false;
};

// Per-tick frustum query state
struct ElectricalQTreeQuery {
    static constexpr int32_t kMaxResults = 400;

    Eigen::Vector4f CameraPosition = Eigen::Vector4f::Zero();
    Eigen::Vector4f CameraDirection = Eigen::Vector4f::Zero();
    Eigen::Vector4f Planes[6];
    std::array<ElectricalWireLink *, kMaxResults> Results;
    int32_t NumResults = 0;

    // Returns 0xF (visit all children) or 0 (culled).
    uint32_t testNode( const ElectricalQTreeBox &box ) const;

    // Collect facing, not-yet-collected links with their distance to the
    // camera.
    void visitObjects( const ElectricalQTreeEntry *pEntry );
};

// Power-line renderer: builds animated (wind + sag) triangle-strip wire
// meshes between pylons streamed with the sectors, culled through per-sector
// quadtrees.
class MngElectricalNetwork : public Manager {
public:
    const char *getName() const override {
        // FUN_00431920
        return "ElectricalNetworkMng";
    }

    inline void setActivated( const bool bEnabled ) { bActivated = bEnabled; }

public:
    MngElectricalNetwork();
    ~MngElectricalNetwork();

    bool initialize( TestDriveGameInstance * ) override;
    void tick( float, float ) override;
    void terminate() override;
    void draw() override;

    int32_t registerNetwork( const Sector *pSector, const void *pStream );
    void releaseNetwork( int32_t slotIndex );

private:
    bool parseLayoutStream( const void *pStream );
    bool initResources();
    void unloadResources();

    bool buildQuadTree( ElectricalNetwork &network, int32_t numLinks );
    void subdivideNode( ElectricalNetwork &network,
                        ElectricalQTreeNode *pNode,
                        const ElectricalQTreeBox &box,
                        ElectricalQTreeEntry *pEntries,
                        int32_t numEntries,
                        int32_t depth );
    void releaseNodeRecursive( ElectricalNetwork &network,
                               ElectricalQTreeNode *pNode );

    // Output context for the wire geometry build (allows building into a
    // background buffer on another thread).
    struct WireBuildContext {
        Eigen::Vector3f *pVertices = nullptr;
        uint16_t *pIndices = nullptr;
        int32_t numVertices = 0;
        int32_t numIndices = 0;
        const class WeatherConfig *pWeather = nullptr;
        Eigen::Vector4f CameraDirection = Eigen::Vector4f::Zero();
        float streamShiftX = 0.0f;
        float streamShiftZ = 0.0f;
    };

    void buildVisibleWires( const Eigen::Vector4f &cameraPosition,
                            ElectricalNetwork &network,
                            const Eigen::Vector4f *pPlanes,
                            WireBuildContext &ctx );
    void emitWire( WireBuildContext &ctx,
                   const Eigen::Vector4f &start,
                   const Eigen::Vector4f &end,
                   const Eigen::Vector4f &diagonal,
                   const ElectricalWireLink &link );

private:
    static constexpr int32_t kNumNetworks = 7;
    static constexpr int32_t kMaxNumVertex = 0x1d4c; // 7500
    static constexpr int32_t kMaxNumIndex = 0x30d4;  // 12500
    static constexpr int32_t kNumLayouts = 32;

private:
    bool bResLoaded;
    bool bActivated;

    const void *pLayoutBlob;
    const void *pLayoutSection;
    const ElectricalWireLayout *pLayouts[kNumLayouts];

    ElectricalNetwork networks[kNumNetworks];

    Eigen::Vector4f cameraPosition;
    Eigen::Vector4f cameraDirection;
    Eigen::Vector4f cameraUp;
    Frustum frustum;
    Camera camera;

    ElectricalQTreePool qtreePool;

    // Tweakable variables (dumped from FUN_006d4f60)
    float qtreeCamFarPlane;
    int32_t qtreeMinSubdiv;
    int32_t qtreeMaxSubdiv;
    int32_t qtreeMaxObjPerLeaf;
    float unknownDistance;
    int32_t wireNbSubdiv;
    float wireDY[2];
    float maxWireDY;
    float wireHalfWidth[2];
    float wireWidthResizer[2];
    float wireWindCoeff[2];
    float enWireWindSpeedLimit;
    float wireWeight[2];
    bool bAAEnabled;

    int32_t numVertices;
    int32_t numIndices;
    int32_t maxNumVertices;
    int32_t maxNumIndices;

    Render2DM wire2DM;
    void *p2DMBuffer;
    Material *pWireMaterial;
    DrawList drawList;
    Render2DB wire2DB;

    uint16_t *pScratchIndices;
    Eigen::Vector3f *pScratchVertices;
    float *pFadeAlphaParams;
    float fadeAlphaNeutralDist;
    float fadeAlphaMinAlpha;

#ifdef OTDU_SWITCH
    // Wire geometry is built on a worker thread (core 1/0), one frame behind:
    // the main thread only consumes the finished vertex/index scratch buffers
    // and fills the draw list.
    struct WireJob {
        Eigen::Vector4f CameraPosition = Eigen::Vector4f::Zero();
        Eigen::Vector4f CameraDirection = Eigen::Vector4f::Zero();
        Eigen::Vector4f CameraUp = Eigen::Vector4f::Zero();
        Frustum CameraFrustum;
        Eigen::Vector4f StreamShift = Eigen::Vector4f::Zero();
        bool bStreamingEnabled = false;
        float FarPlane = 0.0f;
    };

    void switchStartWorker();
    void switchStopWorker();
    void switchWorkerMain();
    void switchRunJob( const WireJob &job,
                       int32_t &outNumVertices,
                       int32_t &outNumIndices );

    std::thread switchWorkerThread;
    std::mutex switchWorkerMutex;
    std::condition_variable switchWorkerCondition;
    bool bSwitchWorkerStop = false;
    bool bSwitchJobPending = false;
    bool bSwitchJobRunning = false;
    bool bSwitchResultReady = false;
    WireJob switchPendingJob;
    int32_t switchResultNumVertices = 0;
    int32_t switchResultNumIndices = 0;
    class WeatherConfig *pSwitchWeatherCopy = nullptr;
    uint16_t *pScratchIndicesBack = nullptr;
    Eigen::Vector3f *pScratchVerticesBack = nullptr;
#endif
};

extern MngElectricalNetwork *gpMngElectricalNetwork;
