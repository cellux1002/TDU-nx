#include "shared.h"
#include "switch_dbg.h"
#include "core/frame_hitch_tracker.h"
#include "gs_car_display.h"

#include "gs_car_common.h"
#include "render/2db.h"
#include "game/vehicle/bank_vehicle.h"
#include "game/vehicle/vehicle_base.h"
#include "core/arg_parser.h"

#include "render/light.h"
#include "render/setup_node.h"
#include "render/material.h"
#include "render/file_collection_3d.h"

#include "world/weather/gs_weather.h"
#include "game/gs_intro_pool.h"

#include "car_state.h"
#include "player_data/opentdu_settings.h"
#include "filesystem/mod_manager.h"

#include <chrono>
#include <charconv>

#ifdef OTDU_USE_IMGUI
#include "imgui.h"
#endif

DirectionalLight gSunLight = {};           // DAT_00fa94b0
LightSetupNode gCarDisplayLightSetup = {}; // DAT_0147aee0
SetupGraph gCarDisplaySetupGraph = {};     // DAT_0147aed0

GSCarDisplay *gpCarDisplay = nullptr; // DAT_010e74f0
bool BOOL_010e74f4 = false;           // DAT_010e74f4

float gSunGlobalFactor = 100.0f;     // DAT_00f7f178
float gGlobalEnvValue = 0.69999999f; // DAT_00f7f18c
float gSunLumMin = 0.0f;             // DAT_010e74f8
float gSunLumMax = 1.0f;             // DAT_00f7f17c
float gSunAmbientFactor = 0.5f;      // DAT_00f7f180
float gDiffuseFactor = 1.0f;         // DAT_00f7f184
float gSpecularFactor = 0.69999999f; // DAT_00f7f188
float gReflectionFactor = 0.0f;      // DAT_010e74fc

GSCarDisplay::GSCarDisplay()
    : GameSystem(),
      field_0x1c(),
      numPoolEntries( kNumRetailPoolEntries ),
      numSmallPoolEntries( kNumRetailSmallPoolEntries ),
      pExtraBankPool( nullptr ),
      pExtra2DMPool( nullptr ),
      pExtra3DDPool( nullptr ),
      pMemoryPool( nullptr ),
      p2DMMemoryPool( nullptr ),
      p3DDMemoryPool( nullptr ),
      pMatInteriorPool( nullptr ),
      pMatInteriorSpecialPool( nullptr ),
      pHelmetGlassMaterial( nullptr ),
      pHelmetMaskMaterial( nullptr ),
      pHelmet( nullptr ),
      numCars( 0 ),
      numBikes( 0 ),
      numTrafficVehicles( 0 ),
      sizeMaterialInterior( 0 ),
      sizeArrayMaterialInterior( 0 ),
      sizeMaterialInteriorSpecial( 0 ),
      sizeArrayMaterialInteriorSpecial( 0 ),
      sizeMaterialDeformation( 0 ),
      sizeArrayMaterialDeformation( 0 ),
      poolUsageIndex( 0 ),
      bEnabled( true ) {
    // FUN_008b4c50
    pDeformableMaterials.fill( nullptr );
    bDeformableMaterialUsed.fill( false );

    // For some reason, the global pointer to this service is set in
    // initialize()
    gpCarDisplay = nullptr;
}

GSCarDisplay::~GSCarDisplay() {
    // FUN_008b4b80
    numCars = 0;
    numBikes = 0;
    numTrafficVehicles = 0;
    gpCarDisplay = nullptr;
}

uint8_t *puStack_8 = nullptr;
void *puVar10 = nullptr;
uint8_t *puVar9 = nullptr;
void *puVar3 = nullptr;

static constexpr uint32_t kMiB = 1 << 20;
static constexpr std::array<uint32_t, VRT_Unknown> kRetailBankCapacity = {
    0x851eb, 0x300000, 0x87ae1, 0x633333 };
static constexpr std::array<uint32_t, VRT_Unknown> kBigBNKCapacity = {
    4 * kMiB + kMiB / 4, 12 * kMiB + kMiB / 4, 2 * kMiB + kMiB / 4, 25 * kMiB };
static auto gVehicleBankCapacity = kRetailBankCapacity;
static bool gBigBNK = false;

// -bigbnk and contentdesc bigbnk= order
static constexpr eVehicleResourceType kBankCapacityOrder[] = {
    VRT_Exterior, VRT_Interior, VRT_Rims, VRT_Traffic };

static bool ParseBankCapacities( const char *pValue ) {
    static constexpr const auto &kOrder = kBankCapacityOrder;
    std::array<uint32_t, VRT_Unknown> sizes{};
    const char *pEnd = pValue + strlen( pValue );
    if ( pEnd - pValue >= 2 && *pValue == '"' && pEnd[-1] == '"' ) {
        ++pValue;
        --pEnd;
    }
    for ( eVehicleResourceType type : kOrder ) {
        uint32_t sizeMiB = 0;
        const auto result = std::from_chars( pValue, pEnd, sizeMiB );
        if ( result.ec != std::errc() || sizeMiB == 0 || sizeMiB > 64 ) {
            return false;
        }
        sizes[type] = sizeMiB * kMiB;
        if ( type == VRT_Traffic ) {
            if ( result.ptr != pEnd ) {
                return false;
            }
        } else {
            if ( result.ptr == pEnd || *result.ptr != ',' ) {
                return false;
            }
            pValue = result.ptr + 1;
        }
    }
    gVehicleBankCapacity = sizes;
    return true;
}

static CmdLineArg CmdLineBigBNK( "bigbnk", []( const char * ) {
    gBigBNK = true;
    gVehicleBankCapacity = kBigBNKCapacity;
    // The value is in the next argv entry on both Windows and Unix.
    for ( int32_t i = gCmdLineArgCount - 1; i >= 0; --i ) {
        if ( StringCmpI( gpCmdLineArgs[i], "-bigbnk" ) != 0 ) {
            continue;
        }
        if ( i + 1 < gCmdLineArgCount && gpCmdLineArgs[i + 1][0] != '-' &&
             !ParseBankCapacities( gpCmdLineArgs[i + 1] ) ) {
            OTDU_LOG_WARN( "-bigbnk expects body,interior,rims,traffic in "
                           "whole MiB (1 to 64 each). Using defaults.\n" );
        }
        break;
    }
} );

static void ApplyModBankRequirements() {
    gpModManager->refresh();

    std::string packIds;
    const ModPackRequirements requirements =
        gpModManager->getBankRequirements( &packIds );
    if ( requirements.needsBigBNK() ) {
        const bool bWasBigBNK = gBigBNK;
        if ( requirements.bDefaultBigBNK && !gBigBNK ) {
            gVehicleBankCapacity = kBigBNKCapacity;
        }
        gBigBNK = true;

        for ( size_t i = 0; i < std::size( kBankCapacityOrder ); i++ ) {
            const uint32_t required = requirements.BankCapacityMiB[i] * kMiB;
            uint32_t &capacity = gVehicleBankCapacity[kBankCapacityOrder[i]];
            capacity = std::max( capacity, required );
        }

        OTDU_LOG_INFO( "%s by mod(s) %s\n",
                       bWasBigBNK ? "Car bank sizes raised" : "BigBNK enabled",
                       packIds.c_str() );
    }

    std::array<uint32_t, ModPackRequirements::kNumBankTypes> allocated = {};
    for ( size_t i = 0; i < std::size( kBankCapacityOrder ); i++ ) {
        allocated[i] = gVehicleBankCapacity[kBankCapacityOrder[i]];
    }
    gpModManager->setAllocatedBankCapacity( allocated, gBigBNK );
}

static constexpr size_t kExpandedBankHeaderSize =
    ( sizeof( BankVehicle ) + 15 ) & ~size_t( 15 );

uint32_t GSCarDisplay::GetBankCapacity( eVehicleResourceType type ) {
    return gVehicleBankCapacity[type];
}

static size_t GetExpandedBankSlotSize( eVehicleResourceType type ) {
    // Archive reads can round up to a full sector.
    const size_t capacity = GSCarDisplay::GetBankCapacity( type );
    return kExpandedBankHeaderSize +
           ( ( capacity + 0x7ff ) & ~size_t( 0x7ff ) );
}

bool GSCarDisplay::initialize( TestDriveGameInstance * ) {
    // FUN_008b4550
    gCarDisplayLightSetup.addLight( &gSunLight );
    gCarDisplaySetupGraph.addNode( &gCarDisplayLightSetup );
    gpCarDisplay = this;

    for ( VehicleCar &car : cars ) {
        car.initialize();
    }

    for ( VehicleBike &bike : bikes ) {
        bike.initialize();
    }

    for ( VehicleTraffic &traffic : trafficVehicles ) {
        traffic.initialize();
    }

    if ( gpIntroPool->pIntroPool == nullptr ) {
        return false;
    }

    ApplyModBankRequirements();

    if ( gBigBNK ) {
        const size_t poolSize = 10 * GetExpandedBankSlotSize( VRT_Exterior ) +
                                20 * GetExpandedBankSlotSize( VRT_Rims ) +
                                8 * GetExpandedBankSlotSize( VRT_Traffic ) +
                                GetExpandedBankSlotSize( VRT_Interior );
        pMemoryPool = TestDrive::AllocAligned( poolSize, 0x10 );
        if ( pMemoryPool == nullptr ) {
            OTDU_LOG_ERROR(
                "Failed to allocate the expanded vehicle bank pool\n" );
            return false;
        }
        OTDU_LOG_INFO(
            "Vehicle bank pool slots (MiB): body %.2f, interior %.2f, "
            "rims %.2f, traffic %.2f (%.0f MiB for base slots)\n",
            double( GetBankCapacity( VRT_Exterior ) ) / kMiB,
            double( GetBankCapacity( VRT_Interior ) ) / kMiB,
            double( GetBankCapacity( VRT_Rims ) ) / kMiB,
            double( GetBankCapacity( VRT_Traffic ) ) / kMiB,
            double( poolSize ) / kMiB );
    } else {
        pMemoryPool = (uint8_t *)gpIntroPool->pIntroPool + 0xa80000;
        memset( pMemoryPool, 0xdd, 0x00cc261b * sizeof( uint32_t ) );
    }

    puVar9 = (uint8_t *)pMemoryPool;
    puStack_8 = (uint8_t *)pMemoryPool + sizeof( BankVehicle );

    poolUsageIndex = 0;

    reservePoolRange( eVehicleResourceType::VRT_Exterior, 0x06 );
    reservePoolRange( eVehicleResourceType::VRT_Rims, 0x0c );
    reservePoolRange( eVehicleResourceType::VRT_Traffic, 0x08 );
    reservePoolRange( eVehicleResourceType::VRT_Exterior, 0x04 );
    reservePoolRange( eVehicleResourceType::VRT_Rims, 0x08 );
    reservePoolRange( eVehicleResourceType::VRT_Interior, 0x01 );

    p2DMMemoryPool = TestDrive::AllocAligned( 0xc8100, 0x10 );
    if ( p2DMMemoryPool == nullptr ) {
        return false;
    }

    uint32_t *puVar4 = (uint32_t *)p2DMMemoryPool;
    for ( int32_t iVar18 = 0x32040; iVar18 != 0; iVar18 = iVar18 + -1 ) {
        *puVar4 = 0xdddddddd;
        puVar4 = puVar4 + 1;
    }

    uint8_t *pvVar10 = (uint8_t *)p2DMMemoryPool;
    for ( int32_t i = 0; i < kNumRetailSmallPoolEntries; i++ ) {
        PoolEntry &ppvVar5 = resource2DMPool[i];
        ppvVar5.pMemory = pvVar10;
        ppvVar5.pBankData = nullptr;
        ppvVar5.bIsFree = true;
        ppvVar5.Type = eVehicleResourceType::VRT_Unknown;
        pvVar10 = (uint8_t *)pvVar10 + 0xc800;
    }

    p3DDMemoryPool = TestDrive::AllocAligned( 0xc8100, 0x10 );
    if ( p3DDMemoryPool == nullptr ) {
        return false;
    }

    puVar4 = (uint32_t *)p3DDMemoryPool;
    for ( int32_t iVar18 = 0x32040; iVar18 != 0; iVar18 = iVar18 + -1 ) {
        *puVar4 = 0xdddddddd;
        puVar4 = puVar4 + 1;
    }

    pvVar10 = (uint8_t *)p3DDMemoryPool;
    for ( int32_t i = 0; i < kNumRetailSmallPoolEntries; i++ ) {
        PoolEntry &ppvVar5 = resource3DDPool[i];
        ppvVar5.pMemory = pvVar10;
        ppvVar5.pBankData = nullptr;
        ppvVar5.bIsFree = true;
        ppvVar5.Type = eVehicleResourceType::VRT_Unknown;
        pvVar10 = (uint8_t *)pvVar10 + 0xc800;
    }

    const int32_t numExtraEntries =
        std::min( GetExtraVisiblePlayers(), kMaxExtraSmallPoolEntries );
    if ( numExtraEntries > 0 ) {
        static constexpr size_t kSizeExterior = 0x30081c;
        static constexpr size_t kSizeRims = 0x85a07;
        static constexpr size_t kSizeTraffic = 0x882fd;
        size_t extraSize =
            size_t( numExtraEntries ) *
                ( kSizeExterior + 2 * kSizeRims + kSizeTraffic ) +
            8 * sizeof( BankVehicle ) + 0x40;
        if ( gBigBNK ) {
            const size_t bytesPerCar = GetExpandedBankSlotSize( VRT_Exterior ) +
                                       2 * GetExpandedBankSlotSize( VRT_Rims ) +
                                       GetExpandedBankSlotSize( VRT_Traffic );
            if ( bytesPerCar > SIZE_MAX / size_t( numExtraEntries ) ) {
                OTDU_LOG_ERROR(
                    "The BigBNK pool exceeds the addressable size\n" );
                return false;
            }
            extraSize = size_t( numExtraEntries ) * bytesPerCar;
        }
        pExtraBankPool = TestDrive::AllocAligned( extraSize, 0x10 );
        if ( pExtraBankPool == nullptr ) {
            return false;
        }
        if ( !gBigBNK ) {
            memset( pExtraBankPool, 0xdd, extraSize );
        }
        puVar9 = (uint8_t *)pExtraBankPool;
        puStack_8 = (uint8_t *)pExtraBankPool + sizeof( BankVehicle );
        reservePoolRange( eVehicleResourceType::VRT_Exterior, numExtraEntries );
        reservePoolRange( eVehicleResourceType::VRT_Rims, 2 * numExtraEntries );
        reservePoolRange( eVehicleResourceType::VRT_Traffic, numExtraEntries );
        numPoolEntries = kNumRetailPoolEntries + 4 * numExtraEntries;
        OTDU_LOG_INFO( "Vehicle bank pool: +%d cars (%.0f MB, "
                       "-max_visible_players %d)\n",
                       numExtraEntries, double( extraSize ) / ( 1 << 20 ),
                       gMaxVisiblePlayers );
    }

    if ( numExtraEntries > 0 ) {
        const size_t extraSmallSize = size_t( numExtraEntries ) * 0xc800;
        pExtra2DMPool = TestDrive::AllocAligned( extraSmallSize, 0x10 );
        pExtra3DDPool = TestDrive::AllocAligned( extraSmallSize, 0x10 );
        if ( pExtra2DMPool == nullptr || pExtra3DDPool == nullptr ) {
            return false;
        }
        memset( pExtra2DMPool, 0xdd, extraSmallSize );
        memset( pExtra3DDPool, 0xdd, extraSmallSize );
        for ( int32_t i = 0; i < numExtraEntries; i++ ) {
            for ( std::pair<PoolEntry *, void *> pool :
                  { std::make_pair( &resource2DMPool[0], pExtra2DMPool ),
                    std::make_pair( &resource3DDPool[0], pExtra3DDPool ) } ) {
                PoolEntry &entry = pool.first[kNumRetailSmallPoolEntries + i];
                entry.pMemory = (uint8_t *)pool.second + size_t( i ) * 0xc800;
                entry.pBankData = nullptr;
                entry.bIsFree = true;
                entry.Type = eVehicleResourceType::VRT_Unknown;
            }
        }
        numSmallPoolEntries = kNumRetailSmallPoolEntries + numExtraEntries;
    }

    uint32_t uVar4 = Render2DM::CalcSize( 6, 0x60 );
    int32_t iVar16 = 0;

    sizeMaterialInterior = uVar4;
    sizeArrayMaterialInterior = uVar4 * 0x30;
    pMatInteriorPool = TestDrive::AllocAligned( uVar4 * 0x30, 0x10 );

    uVar4 = Render2DM::CalcSize( 6, 0x60 );
    sizeMaterialInteriorSpecial = uVar4;
    sizeArrayMaterialInteriorSpecial = uVar4 * 0x30;
    pMatInteriorSpecialPool = TestDrive::AllocAligned( uVar4 * 0x30, 0x10 );

    uVar4 = Render2DM::CalcSize( 6, 0x60 );
    sizeMaterialDeformation = uVar4;
    sizeArrayMaterialDeformation = uVar4 * 0x30;

    for ( int32_t iVar16 = 0; iVar16 < int32_t( kMaxNumVehicles ); iVar16++ ) {
        pDeformableMaterials[iVar16] = (Material *)TestDrive::AllocAligned(
            sizeArrayMaterialDeformation, 0x10 );
        bDeformableMaterialUsed[iVar16] = false;
    }

    pHelmet = gpCarCommon->getCollection3D().instantiate(
        GetIdentifier64bit( "HELMET" ) );

    pHelmetGlassMaterial =
        gpCarCommon->getMaterial( GetIdentifier64bit( "HELMET_G" ) );
    pHelmetMaskMaterial =
        gpCarCommon->getMaterial( GetIdentifier64bit( "HELMET_M" ) );

    if ( pHelmetGlassMaterial != nullptr ) {
        pHelmetGlassMaterial->OT = 0x28;
    }
    if ( pHelmetMaskMaterial != nullptr ) {
        pHelmetMaskMaterial->OT = 0x28;
    }

    return true;
}

void GSCarDisplay::terminate() {
    // FUN_008b4180
    if ( pHelmet != nullptr ) {
        gpCarCommon->getCollection3D().uninstantiate( pHelmet );
        pHelmet = nullptr;
    }

    pHelmetMaskMaterial = nullptr;
    pHelmetGlassMaterial = nullptr;

    gCarDisplayLightSetup.removeLight( &gSunLight );
    gCarDisplaySetupGraph.removeNode( &gCarDisplayLightSetup );

    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        cars[i].unstream();
        cars[i].popLights();
    }

    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        bikes[i].unstream();
        bikes[i].popLights();
    }

    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        trafficVehicles[i].popLights();
    }

    if ( p2DMMemoryPool != nullptr ) {
        TestDrive::FreeAligned( p2DMMemoryPool );
        p2DMMemoryPool = nullptr;
    }

    if ( p3DDMemoryPool != nullptr ) {
        TestDrive::FreeAligned( p3DDMemoryPool );
        p3DDMemoryPool = nullptr;
    }

    for ( void **ppExtra :
          { &pExtraBankPool, &pExtra2DMPool, &pExtra3DDPool } ) {
        if ( *ppExtra != nullptr ) {
            TestDrive::FreeAligned( *ppExtra );
            *ppExtra = nullptr;
        }
    }
    if ( gBigBNK && pMemoryPool != nullptr ) {
        TestDrive::FreeAligned( pMemoryPool );
    }
    pMemoryPool = nullptr;
    numPoolEntries = kNumRetailPoolEntries;
    numSmallPoolEntries = kNumRetailSmallPoolEntries;

    if ( pMatInteriorPool != nullptr ) {
        TestDrive::FreeAligned( pMatInteriorPool );
        pMatInteriorPool = nullptr;
    }

    if ( pMatInteriorSpecialPool != nullptr ) {
        TestDrive::FreeAligned( pMatInteriorSpecialPool );
        pMatInteriorSpecialPool = nullptr;
    }

    for ( int32_t iVar1 = 0; iVar1 < int32_t( kMaxNumVehicles ); iVar1++ ) {
        if ( pDeformableMaterials[iVar1] != nullptr ) {
            TestDrive::FreeAligned( pDeformableMaterials[iVar1] );
            pDeformableMaterials[iVar1] = nullptr;
            bDeformableMaterialUsed[iVar1] = false;
        }
    }
}

void GSCarDisplay::tick( float totalTime, float deltaTime ) {
    // FUN_008b52e0
    if ( !bEnabled ) {
        return;
    }
    if ( gpWeather->isConfigDirty() ) {
        gpWeather->updateActiveConfig();
    }
    gpWeather->getActiveWeatherConfig().fillDirectionalLight( gSunLight );
    if ( gpWeather->isConfigDirty() ) { // TODO: This is done twice in the
                                        // original game. Why???
        gpWeather->updateActiveConfig();
    }

    auto &weatherCfg = gpWeather->getActiveWeatherConfig();

    gSunGlobalFactor = weatherCfg.getCarGlobalFactor();
    gGlobalEnvValue = weatherCfg.getCarGlobalEnv();
    gSunLumMin = weatherCfg.getCarLumMin();
    gSunLumMax = weatherCfg.getCarLumMax();
    gSunAmbientFactor = weatherCfg.getCarAmbiantFactor();
    gDiffuseFactor = weatherCfg.getCarDiffuseFactor();
    gSpecularFactor = weatherCfg.getCarSpecularFactor();
    gReflectionFactor = weatherCfg.getCarReflectionFactor();

    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( cars[i].isInitialized() ) {
            cars[i].tick( totalTime, deltaTime );
        }

        if ( cars[i].shouldUnstream() ) {
            cars[i].unstream();
        }
    }

    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( bikes[i].isInitialized() ) {
            bikes[i].tick( totalTime, deltaTime );
        }

        if ( bikes[i].shouldUnstream() ) {
            bikes[i].unstream();
        }
    }

    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( trafficVehicles[i].isInitialized() ) {
            trafficVehicles[i].tick( totalTime, deltaTime );
        }

        if ( trafficVehicles[i].shouldUnstream() ) {
            trafficVehicles[i].unstream();
        }
    }
}

void GSCarDisplay::stopVehicleParticles( bool bImmediate ) {
    // FUN_008b40e0
    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( cars[i].isInitialized() ) {
            cars[i].particles.setState( bImmediate );
        }
    }
    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( bikes[i].isInitialized() ) {
            bikes[i].particles.setState( bImmediate );
        }
    }
    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( trafficVehicles[i].isInitialized() ) {
            trafficVehicles[i].particles.setState( bImmediate );
        }
    }
}

void GSCarDisplay::reset() {
    // FUN_008b40c0
    if ( !BOOL_010e74f4 ) {
        void *local_4 = nullptr;
        allocateMinPoolRange( &local_4 );
    }
}

void GSCarDisplay::draw( float deltaTime ) {
    // FUN_008b42c0
    if ( !bEnabled ) {
        return;
    }

    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( cars[i].drawResourcesReady() ) {
            cars[i].draw();
        }
    }

    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( bikes[i].drawResourcesReady() ) {
            bikes[i].draw();
        }
    }

    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( trafficVehicles[i].drawResourcesReady() ) {
            trafficVehicles[i].draw();
        }
    }
}

void GSCarDisplay::freeResources() {
    // FUN_008b3fc0
    BOOL_010e74f4 = false;

    const void *pPattern = &field_0x1c;
    for ( int32_t i = 0; i < 6; i++ ) {
        resourcePool[0 + i].bIsFree = true;
        memcpy( resourcePool[0 + i].pMemory, pPattern, sizeof( BankVehicle ) );
    }
    for ( int32_t i = 0; i < 0xc; i++ ) {
        resourcePool[6 + i].bIsFree = true;
        memcpy( resourcePool[6 + i].pMemory, pPattern, sizeof( BankVehicle ) );
    }
    for ( int32_t i = 0; i < 8; i++ ) {
        resourcePool[0x12 + i].bIsFree = true;
        memcpy( resourcePool[0x12 + i].pMemory, pPattern,
                sizeof( BankVehicle ) );
    }
    for ( int32_t i = kNumRetailPoolEntries; i < numPoolEntries; i++ ) {
        resourcePool[i].bIsFree = true;
        memcpy( resourcePool[i].pMemory, pPattern, sizeof( BankVehicle ) );
    }
}

bool GSCarDisplay::allocateFromPool( eVehicleResourceType type,
                                     StreamedInBankVehicle *pOutEntry ) {
    // FUN_008b3f80
    OTDU_ASSERT( pOutEntry );
    for ( int32_t iVar1 = 0; iVar1 < numPoolEntries; iVar1++ ) {
        if ( resourcePool[iVar1].Type == type && resourcePool[iVar1].bIsFree ) {
            resourcePool[iVar1].bIsFree = false;

            pOutEntry->pBankInstance =
                new ( resourcePool[iVar1].pMemory ) BankVehicle();
            pOutEntry->pBankData = resourcePool[iVar1].pBankData;
            return true;
        }
    }

    return false;
}

void GSCarDisplay::releaseEntry( StreamedInBankVehicle *pEntry ) {
    // FUN_008b3f30
    if ( pEntry->pBankInstance != nullptr ) {
        for ( int32_t iVar1 = 0; iVar1 < numPoolEntries; iVar1++ ) {
            if ( resourcePool[iVar1].pMemory == pEntry->pBankInstance ) {
                resourcePool[iVar1].bIsFree = true;
                memcpy( resourcePool[iVar1].pMemory,
                        static_cast<const void *>( &field_0x1c ),
                        sizeof( BankVehicle ) );
            }
        }
    }
}

void GSCarDisplay::SetRealTimeEnvMappedCar( VehicleBase *pCar ) {
    // FUN_008b4500
    if ( pCar != nullptr ) {
        if ( gpCurEnvMappedCar != nullptr ) {
            gpCurEnvMappedCar->setRealTimeEnvMap( nullptr, false, nullptr );
        }
        pCar->setRealTimeEnvMap( nullptr, true, nullptr );
        gpCurEnvMappedCar = pCar;
        return;
    }

    if ( gpCurEnvMappedCar != nullptr ) {
        gpCurEnvMappedCar->setRealTimeEnvMap( nullptr, false, nullptr );
    }
    gpCurEnvMappedCar = nullptr;
}

void GSCarDisplay::releaseVehicle( CarState *pVehicle ) {
    // FUN_008b4370
    // TODO: Can't we pass the vehicle type here and avoid linearly iterating
    // over each vehicle type pool? (for now we'll keep the logic as is in case
    // the devs had a good reason to do that)
    for ( VehicleCar &car : cars ) {
        if ( car.getCarState() == pVehicle ) {
            if ( gpCurEnvMappedCar != nullptr &&
                 gpCurEnvMappedCar->getCarState() == pVehicle ) {
                gpCurEnvMappedCar = nullptr;
            }
            car.unstream();
            numCars--;
            return;
        }
    }

    for ( VehicleBike &bike : bikes ) {
        if ( bike.getCarState() == pVehicle ) {
            if ( gpCurEnvMappedCar != nullptr &&
                 gpCurEnvMappedCar->getCarState() == pVehicle ) {
                gpCurEnvMappedCar = nullptr;
            }
            bike.unstream();
            numBikes--;
            return;
        }
    }

    for ( VehicleTraffic &traffic : trafficVehicles ) {
        if ( traffic.getCarState() == pVehicle ) {
            traffic.unstream();
            numTrafficVehicles--;
            return;
        }
    }

    OTDU_FATAL_ERROR( "Tried to unstream car state '%p' that's not part of any "
                      "pool (somehow)",
                      pVehicle );
}

VehicleCar *GSCarDisplay::instantiateCar( CarState *pCarState,
                                          StreamedInBankVehicle *pExterior,
                                          StreamedInBankVehicle *pInterior,
                                          StreamedInBankVehicle *pRimsFront,
                                          StreamedInBankVehicle *pRimsRear ) {
    // FUN_008b5510
    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( !cars[i].isInitialized() ) {
            numCars++;
            cars[i].instantiate( pCarState, pExterior, pInterior, pRimsFront,
                                 pRimsRear );
            return &cars[i];
        }
    }
    return nullptr;
}

VehicleBike *GSCarDisplay::instantiateBike( CarState *pCarState,
                                            StreamedInBankVehicle *pExterior,
                                            StreamedInBankVehicle *pInterior,
                                            StreamedInBankVehicle *pRimsFront,
                                            StreamedInBankVehicle *pRimsRear ) {
    // FUN_008b5570
    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( !bikes[i].isInitialized() ) {
            numBikes++;
            bikes[i].instantiate( pCarState, pExterior, pInterior, pRimsFront,
                                  pRimsRear );
            return &bikes[i];
        }
    }
    return nullptr;
}
VehicleTraffic *
GSCarDisplay::instantiateTraffic( CarState *pCarState,
                                  StreamedInBankVehicle *pExterior ) {
    // FUN_008b55d0
    for ( uint32_t i = 0; i < kMaxNumVehicles; i++ ) {
        if ( !trafficVehicles[i].isInitialized() ) {
            numTrafficVehicles++;
            trafficVehicles[i].instantiate( pCarState, pExterior );
            return &trafficVehicles[i];
        }
    }
    return nullptr;
}

#if defined( OTDU_SWITCH )
static void PreloadBankVehicleGpuResources( StreamedInBankVehicle *pEntry ) {
    if ( pEntry == nullptr || pEntry->pBankInstance == nullptr ) {
        return;
    }
    BankVehicle *pBank = pEntry->pBankInstance;
    if ( Render3DG *p3DG = pBank->get3DG() ) {
        p3DG->UploadAllPrimitives();
    }
    for ( uint32_t i = 0; i < pBank->getNum2DB(); i++ ) {
        Render2DB &p2DB = pBank->get2DB( i ).Resource;
        Texture *pTexture = p2DB.getFirstBitmap();
        if ( pTexture == nullptr ) {
            continue;
        }
        if ( pTexture->pTexture == nullptr ) {
            Render2DB::CreateAndUploadTexture( pTexture );
        }
        if ( pTexture->pTexture != nullptr && !pTexture->bUploaded ) {
            Render2DB::PrepareTexture( pTexture );
        }
    }
}
#endif

void GSCarDisplay::preloadVehicleResources( VehicleBaseResources *pResource ) {
#if defined( OTDU_SWITCH )
    if ( pResource == nullptr || !pResource->isLoaded() ) {
        return;
    }
    HitchTrace( "preload.begin", uint32_t( pResource->CarID ) );
    const auto preloadStart = std::chrono::steady_clock::now();
    PreloadBankVehicleGpuResources( &pResource->Exterior );
    PreloadBankVehicleGpuResources( &pResource->Interior );
    PreloadBankVehicleGpuResources( &pResource->FrontRims );
    PreloadBankVehicleGpuResources( &pResource->RearRims );
    HitchTrace( "preload.end" );
    SwDbg( "Preload vehicle resources car=%d: %.1f ms\n", pResource->CarID,
           std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - preloadStart )
               .count() );
#else
    (void)pResource;
#endif
}

void *GSCarDisplay::allocate2DMFromPool() {
    for ( int32_t iVar1 = 0; iVar1 < numSmallPoolEntries; iVar1++ ) {
        if ( resource2DMPool[iVar1].bIsFree ) {
            resource2DMPool[iVar1].bIsFree = false;
            return resource2DMPool[iVar1].pMemory;
        }
    }

    return nullptr;
}

void *GSCarDisplay::allocate3DDFromPool() {
    for ( int32_t iVar1 = 0; iVar1 < numSmallPoolEntries; iVar1++ ) {
        if ( resource3DDPool[iVar1].bIsFree ) {
            resource3DDPool[iVar1].bIsFree = false;
            return resource3DDPool[iVar1].pMemory;
        }
    }

    return nullptr;
}

Material *GSCarDisplay::allocateTrafficMaterialsFromPool() {
    // FUN_008c2f05 (inlined)
    for ( int32_t iVar1 = 0; iVar1 < int32_t( kMaxNumVehicles ); iVar1++ ) {
        if ( !bDeformableMaterialUsed[iVar1] ) {
            bDeformableMaterialUsed[iVar1] = true;
            return pDeformableMaterials[iVar1];
        }
    }

    return nullptr;
}

void GSCarDisplay::release3DDPoolEntry( void *pEntry ) {
    for ( int32_t iVar1 = 0; iVar1 < numSmallPoolEntries; iVar1++ ) {
        if ( resource3DDPool[iVar1].pMemory == pEntry ) {
            resource3DDPool[iVar1].bIsFree = true;
            memset( resource3DDPool[iVar1].pMemory, 0xdd, 0x3200 );
            break;
        }
    }
}

void GSCarDisplay::release2DMPoolEntry( void *pEntry ) {
    for ( int32_t iVar1 = 0; iVar1 < numSmallPoolEntries; iVar1++ ) {
        if ( resource2DMPool[iVar1].pMemory == pEntry ) {
            resource2DMPool[iVar1].bIsFree = true;
            memset( resource2DMPool[iVar1].pMemory, 0xdd, 0x3200 );
            break;
        }
    }
}

void GSCarDisplay::releaseTrafficMaterial( Material *pEntry ) {
    // FUN_008c400c (inlined)
    for ( int32_t iVar1 = 0; iVar1 < int32_t( kMaxNumVehicles ); iVar1++ ) {
        if ( pDeformableMaterials[iVar1] == pEntry ) {
            bDeformableMaterialUsed[iVar1] = false;
            break;
        }
    }
}

#ifdef OTDU_USE_IMGUI
void GSCarDisplay::drawDebug( float deltaTime ) {
    if ( ImGui::Checkbox( "Calibrated custom paint (OpenTDU)",
                          &VehicleBase::bCalibratedDeluxePaint ) ) {
        OpenTDUSettings::Save();
    }

    ImGui::SeparatorText( "Car Pool" );
    for ( uint32_t i = 0; i < numCars; i++ ) {
        std::string carEntry = "Cars[" + std::to_string( i ) + "]";
        if ( ImGui::CollapsingHeader( carEntry.c_str() ) ) {
            ImGui::Text( "WindowsT: %.3f %.3f", cars[i].windowRoll[0],
                         cars[i].windowRoll[1] );
            ImGui::Text( "HeadlightT: %.3f | bPopupHeadlights: %s",
                         cars[i].headlightT,
                         cars[i].bPopupHeadlights ? "true" : "false" );

            ImGui::SliderInt( "WindowState",
                              &cars[i].pCarState->getBody()->WindowState, -1,
                              1 );

            if ( ImGui::Button( "Open Doors" ) ) {
                cars[i].setLeftDoorOpen( -1.0f, true );
                cars[i].setRightDoorOpen( 1.0f, true );
            }
            ImGui::SameLine();
            if ( ImGui::Button( "Close Doors" ) ) {
                cars[i].setLeftDoorOpen( 0.0f, true );
                cars[i].setRightDoorOpen( 0.0f, true );
            }

            bool bHeadlightsOn = cars[i].pCarState->getBody()->bHeadlightsOn;
            if ( ImGui::Checkbox( "bHeadlightsOn", &bHeadlightsOn ) ) {
                cars[i].pCarState->getBody()->bHeadlightsOn = bHeadlightsOn;
            }
            bool bIsBraking = cars[i].pCarState->getBody()->bIsBraking;
            if ( ImGui::Checkbox( "bIsBraking", &bIsBraking ) ) {
                cars[i].pCarState->getBody()->bIsBraking = bIsBraking;
            }
            bool bHazardLightsOn =
                cars[i].pCarState->getBody()->bHazardLightsOn;
            if ( ImGui::Checkbox( "bHazardLightsOn", &bHazardLightsOn ) ) {
                cars[i].pCarState->getBody()->bHazardLightsOn = bHazardLightsOn;
            }
            bool bIndicatingLeft =
                cars[i].pCarState->getBody()->bIndicatingLeft;
            if ( ImGui::Checkbox( "bIndicatingLeft", &bIndicatingLeft ) ) {
                cars[i].pCarState->getBody()->bIndicatingLeft = bIndicatingLeft;
            }
            ImGui::SameLine();
            bool bIndicatingRight =
                cars[i].pCarState->getBody()->bIndicatingRight;
            if ( ImGui::Checkbox( "bIndicatingRight", &bIndicatingRight ) ) {
                cars[i].pCarState->getBody()->bIndicatingRight =
                    bIndicatingRight;
            }

            ImGui::SliderFloat( "Envmap Factor",
                                &cars[i].shaderParameterScalars.x(), 0.0f,
                                1.0f );
            ImGui::SliderFloat( "Envmap Back Factor",
                                &cars[i].shaderParameterScalars.z(), 0.0f,
                                1.0f );

            bool bForceLOD = cars[i].bDebugForceLOD;
            if ( ImGui::Checkbox( "Force LOD", &bForceLOD ) ) {
                cars[i].bDebugForceLOD = bForceLOD;
            }
            if ( !bForceLOD ) {
                ImGui::BeginDisabled();
            }

            ImGui::SliderInt( "LOD", (int32_t *)&cars[i].currentLOD, 1,
                              VehicleBase::eLOD::VBL_Count - 1 );

            if ( !bForceLOD ) {
                ImGui::EndDisabled();
            }

            ImGui::ColorEdit3( "mainLight.Ambient",
                               cars[i].mainLight.Ambient.data() );
            ImGui::ColorEdit3( "mainLight.Diffuse",
                               cars[i].mainLight.Diffuse.data() );
            ImGui::ColorEdit3( "mainLight.Specular",
                               cars[i].mainLight.Specular.data() );
            ImGui::InputFloat4( "mainLight.Direction",
                                cars[i].mainLight.Direction.data() );

            ImGui::ColorEdit3( "mainLightInterior.Ambient",
                               cars[i].mainLightInterior.Ambient.data() );
            ImGui::ColorEdit3( "mainLightInterior.Diffuse",
                               cars[i].mainLightInterior.Diffuse.data() );
            ImGui::ColorEdit3( "mainLightInterior.Specular",
                               cars[i].mainLightInterior.Specular.data() );
            ImGui::InputFloat4( "mainLightInterior.Direction",
                                cars[i].mainLightInterior.Direction.data() );

            bool bForcePrimVisibility = cars[i].bDebugForcePrimVisibility;
            if ( ImGui::Checkbox( "Override Primitive Visibility",
                                  &bForcePrimVisibility ) ) {
                cars[i].bDebugForcePrimVisibility = bForcePrimVisibility;
            }

            if ( !bForcePrimVisibility ) {
                ImGui::BeginDisabled();
            }
            HiearchyNode *pNode = cars[i].displayInstances[0].pNode;
            do {
                if ( pNode->pInstance != nullptr ) {
                    TestDriveString8 hash( pNode->pInstance->getHashcode() );
                    if ( ImGui::CollapsingHeader( hash.AsChar ) ) {
                        bool bVisible = !( pNode->pInstance->getFlags() & 4 );

                        std::string visibleString = "bVisible##";
                        visibleString += hash.AsChar;
                        if ( ImGui::Checkbox( visibleString.c_str(),
                                              &bVisible ) ) {
                            if ( !bVisible ) {
                                pNode->setAndPropagateFlags( 4 );
                            } else {
                                pNode->unsetAndPropagateFlags( 4 );
                            }
                        }
                    }
                }
                pNode = pNode->pNext;
            } while ( pNode != nullptr );

            if ( !bForcePrimVisibility ) {
                ImGui::EndDisabled();
            }
        }
    }
    ImGui::SeparatorText( "Bike Pool" );
    for ( uint32_t i = 0; i < numBikes; i++ ) {
        std::string carEntry = "Bikes[" + std::to_string( i ) + "]";
        if ( ImGui::CollapsingHeader( carEntry.c_str() ) ) {
            bool bForceLOD = bikes[i].bDebugForceLOD;
            if ( ImGui::Checkbox( "Force LOD", &bForceLOD ) ) {
                bikes[i].bDebugForceLOD = bForceLOD;
            }

            if ( !bForceLOD ) {
                ImGui::BeginDisabled();
            }

            ImGui::InputInt( "LOD", (int32_t *)&bikes[i].currentLOD, 0,
                             VehicleBase::eLOD::VBL_Count );

            if ( !bForceLOD ) {
                ImGui::EndDisabled();
            }

            ImGui::ColorEdit4( "mainLight.Ambient",
                               bikes[i].mainLight.Ambient.data() );
            ImGui::ColorEdit4( "mainLight.Diffuse",
                               bikes[i].mainLight.Diffuse.data() );
            ImGui::ColorEdit4( "mainLight.Specular",
                               bikes[i].mainLight.Specular.data() );
            ImGui::InputFloat4( "mainLight.Direction",
                                bikes[i].mainLight.Direction.data() );

            ImGui::ColorEdit4( "mainLightInterior.Ambient",
                               bikes[i].mainLightInterior.Ambient.data() );
            ImGui::ColorEdit4( "mainLightInterior.Diffuse",
                               bikes[i].mainLightInterior.Diffuse.data() );
            ImGui::ColorEdit4( "mainLightInterior.Specular",
                               bikes[i].mainLightInterior.Specular.data() );
            ImGui::InputFloat4( "mainLightInterior.Direction",
                                bikes[i].mainLightInterior.Direction.data() );

            bool bForcePrimVisibility = bikes[i].bDebugForcePrimVisibility;
            if ( ImGui::Checkbox( "Override Primitive Visibility",
                                  &bForcePrimVisibility ) ) {
                bikes[i].bDebugForcePrimVisibility = bForcePrimVisibility;
            }

            if ( !bForcePrimVisibility ) {
                ImGui::BeginDisabled();
            }
            for ( auto &prim : bikes[i].displayInstances ) {
                if ( prim.pInstance == nullptr ) {
                    continue;
                }
                TestDriveString8 hash( prim.pInstance->getHashcode() );
                if ( ImGui::CollapsingHeader( hash.AsChar ) ) {
                    bool bVisible = !( prim.pNode->pInstance->getFlags() & 4 );

                    std::string visibleString = "bVisible##";
                    visibleString += hash.AsChar;
                    if ( ImGui::Checkbox( visibleString.c_str(), &bVisible ) ) {
                        if ( !bVisible ) {
                            prim.pNode->setAndPropagateFlags( 4 );
                        } else {
                            prim.pNode->unsetAndPropagateFlags( 4 );
                        }
                    }
                }
            }

            if ( !bForcePrimVisibility ) {
                ImGui::EndDisabled();
            }
        }
    }
    ImGui::SeparatorText( "Traffic Pool" );
}
#endif

void GSCarDisplay::reservePoolRange( eVehicleResourceType type,
                                     int32_t numEntries ) {

    static constexpr size_t kSizePerType[] = { 0x85a07, 0x30081c, 0x882fd, 0,
                                               0 };
    const void *pPattern = &field_0x1c;

    if ( gBigBNK ) {
        const size_t slotSize = GetExpandedBankSlotSize( type );
        for ( int32_t i = 0; i < numEntries; i++ ) {
            PoolEntry &entry = resourcePool[poolUsageIndex++];
            entry.pMemory = puVar9;
            entry.pBankData = puVar9 + kExpandedBankHeaderSize;
            entry.Type = type;
            entry.bIsFree = true;
            memcpy( entry.pMemory, pPattern, sizeof( BankVehicle ) );
            puVar9 += slotSize;
        }
        return;
    }

    for ( int32_t i = 0; i < numEntries; i++ ) {
        puVar3 = puVar9;

        PoolEntry *ppvVar9 = &resourcePool[poolUsageIndex + i];
        ppvVar9->pMemory = puVar3;
        ppvVar9->pBankData = puStack_8;
        puVar9 = puStack_8;
        // TODO: Fix address alignment
        // if ( ( (uintptr_t)puStack_8 & 0xf ) != 0 ) {
        //     puVar9 = (uint8_t *)( (uintptr_t)puStack_8 + 0xfU &
        //     0xfffffff0 );
        // }
        ppvVar9->pBankData = puVar9;
        ppvVar9->bIsFree = true;
        ppvVar9->Type = type;

        memcpy( puVar3, pPattern, sizeof( BankVehicle ) );

        puStack_8 = puStack_8 + kSizePerType[type];
        puVar9 = (uint8_t *)puVar3 + kSizePerType[type];
    }

    puStack_8 =
        (uint8_t *)puVar3 + ( kSizePerType[type] + sizeof( BankVehicle ) );
    poolUsageIndex += numEntries;
}

void GSCarDisplay::allocateMinPoolRange( void **param_1 ) {
    // FUN_008b4040
    for ( int32_t i = 0; i < 6; i++ ) {
        resourcePool[0 + i].bIsFree = false;
    }
    for ( int32_t i = 0; i < 0xc; i++ ) {
        resourcePool[6 + i].bIsFree = false;
    }
    for ( int32_t i = 0; i < 8; i++ ) {
        resourcePool[0x12 + i].bIsFree = false;
    }
    for ( int32_t i = kNumRetailPoolEntries; i < numPoolEntries; i++ ) {
        resourcePool[i].bIsFree = false;
    }

    *param_1 = (void *)( (uintptr_t)resourcePool[0x1a].pMemory -
                         (uintptr_t)resourcePool[0].pMemory );
    BOOL_010e74f4 = true;
}
