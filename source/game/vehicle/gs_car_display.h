#pragma once

#include "game/gs_base.h"
#include "online/p2p_limits.h"
#include "bank_vehicle.h"

#include "vehicle_traffic.h"
#include "vehicle_car.h"
#include "vehicle_bike.h"

struct PoolEntry {
    void *pMemory = nullptr;
    void *pBankData = nullptr;
    eVehicleResourceType Type = eVehicleResourceType::VRT_Unknown;
    bool bIsFree = false;
};

struct StreamedInBankVehicle;
struct VehicleBaseResources;

class GSCarDisplay : public GameSystem {
public:
    const char *getName() const override {
        // FUN_00413de0
        return "Service : CarDisplay";
    }

    inline HiearchyNode *getHelmetNode() const { return pHelmet; }
    inline uint8_t *getInteriorMaterialPool() const {
        return (uint8_t *)pMatInteriorPool;
    }
    inline uint32_t getInteriorMaterialSize() const {
        return sizeMaterialInterior;
    }
    inline uint8_t *getInteriorMaterialSpecialPool() const {
        return (uint8_t *)pMatInteriorSpecialPool;
    }
    inline uint32_t getInteriorMaterialSpecialSize() const {
        return sizeMaterialInteriorSpecial;
    }

public:
    GSCarDisplay();
    ~GSCarDisplay();

    bool initialize( TestDriveGameInstance * ) override;
    void terminate() override;
    void tick( float totalTime, float deltaTime ) override;
    void draw( float deltaTime ) override;
    void reset() override;

    void freeResources();
    static uint32_t GetBankCapacity( eVehicleResourceType type );
    bool allocateFromPool( eVehicleResourceType type,
                           StreamedInBankVehicle *pOutEntry );
    void releaseEntry( StreamedInBankVehicle *pEntry );
    void releaseVehicle( CarState *pVehicle );
    void stopVehicleParticles( bool bImmediate );

    static void SetRealTimeEnvMappedCar( VehicleBase *pCar );

    VehicleCar *instantiateCar( CarState *pCarState,
                                StreamedInBankVehicle *pExterior,
                                StreamedInBankVehicle *pInterior,
                                StreamedInBankVehicle *pRimsFront,
                                StreamedInBankVehicle *pRimsRear );
    VehicleBike *instantiateBike( CarState *pCarState,
                                  StreamedInBankVehicle *pExterior,
                                  StreamedInBankVehicle *pInterior,
                                  StreamedInBankVehicle *pRimsFront,
                                  StreamedInBankVehicle *pRimsRear );
    VehicleTraffic *instantiateTraffic( CarState *pCarState,
                                        StreamedInBankVehicle *pExterior );

    // OTDU_ADDITION: pre-upload the GPU resources of a vehicle model (geometry
    // buffers + textures) ahead of a spawn, so the first draw doesn't hitch.
    void preloadVehicleResources( VehicleBaseResources *pResource );

    void *allocate2DMFromPool();
    void *allocate3DDFromPool();
    Material *allocateTrafficMaterialsFromPool();
    inline uint32_t getDeformableMaterialSize() const {
        return sizeMaterialDeformation;
    }

    void release3DDPoolEntry( void *pEntry );
    void release2DMPoolEntry( void *pEntry );
    void releaseTrafficMaterial( Material *pEntry );

#ifdef OTDU_USE_IMGUI
    void drawDebug( float deltaTime ) override;
#endif

private:
    BankVehicle field_0x1c;

    std::array<VehicleCar, kMaxNumVehicles> cars;
    std::array<VehicleBike, kMaxNumVehicles> bikes;
    std::array<VehicleTraffic, kMaxNumVehicles> trafficVehicles;

    static constexpr int32_t kNumRetailPoolEntries = 39;
    static constexpr int32_t kNumRetailSmallPoolEntries = 0x10;
    static constexpr int32_t kMaxExtraPoolEntries = 4 * kP2PMaxPlayers;
    static constexpr int32_t kMaxExtraSmallPoolEntries = kP2PMaxPlayers;

    std::array<PoolEntry, kNumRetailPoolEntries + kMaxExtraPoolEntries>
        resourcePool;
    std::array<PoolEntry,
               kNumRetailSmallPoolEntries + kMaxExtraSmallPoolEntries>
        resource2DMPool;
    std::array<PoolEntry,
               kNumRetailSmallPoolEntries + kMaxExtraSmallPoolEntries>
        resource3DDPool;
    int32_t numPoolEntries;
    int32_t numSmallPoolEntries;
    void *pExtraBankPool;
    void *pExtra2DMPool;
    void *pExtra3DDPool;

    void *pMemoryPool;
    void *p2DMMemoryPool;
    void *p3DDMemoryPool;

    void *pMatInteriorPool;
    void *pMatInteriorSpecialPool;

    // NOTE: Each entry represents an array of
    // materials (not a ptr to a single material
    // instance!)
    std::array<Material *, kMaxNumVehicles> pDeformableMaterials; // retail 32

    Material *pHelmetGlassMaterial;
    Material *pHelmetMaskMaterial;
    HiearchyNode *pHelmet;

    uint32_t numCars;
    uint32_t numBikes;
    uint32_t numTrafficVehicles;
    uint32_t sizeMaterialInterior;
    uint32_t sizeArrayMaterialInterior;
    uint32_t sizeMaterialInteriorSpecial;
    uint32_t sizeArrayMaterialInteriorSpecial;
    uint32_t sizeMaterialDeformation;
    uint32_t sizeArrayMaterialDeformation;

    std::array<bool, kMaxNumVehicles> bDeformableMaterialUsed;

    int32_t poolUsageIndex;

    uint8_t bEnabled : 1;

private:
    void reservePoolRange( eVehicleResourceType type, int32_t numEntries );
    void allocateMinPoolRange( void **param_1 );
};

extern GSCarDisplay *gpCarDisplay;
extern bool BOOL_010e74f4;

extern float gSunGlobalFactor;
extern float gGlobalEnvValue;
extern float gSunLumMin;
extern float gSunLumMax;
extern float gSunAmbientFactor;
extern float gDiffuseFactor;
extern float gSpecularFactor;
extern float gReflectionFactor;
