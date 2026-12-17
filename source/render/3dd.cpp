#include "shared.h"
#include "3dd.h"

#include "2dm.h"
#include "3dg.h"
#include "render/scene_upgrader.h"
#include "switch/spawn_profiler.h"

#include <cstdlib>

static constexpr uint32_t kMaterialBankArrayMagic =
    0x414e424d; // MBNA (Material BaNk Array)
static constexpr uint32_t kMaterialBankMagic =
    0x4b4e424d; // MBNK (Material BaNK)
static constexpr uint32_t kHiearchyArrayMagic =
    0x41454948; // HIEA (HIEarchy Array)
static constexpr uint32_t kInstanceArrayMagic =
    0x41534e49; // INSA (INStance Array)

Render3DD::Render3DD()
    : pMatBankArray( nullptr ),
      pObjectArray( nullptr ),
      pInstanceArray( nullptr ),
      pHiearchyArray( nullptr ) {}

Render3DD::~Render3DD() {}

void Render3DD::buildLookupCaches() {
#if defined( OTDU_SWITCH )
    SpawnProfilerSnapshot &spawnSnap = SpawnProfilerCurrent().snap;
    const uint64_t cacheStartNs = SpawnProfilerNowNs();
    spawnSnap.cacheBuildCalls += 1;
#endif
    if ( pCachedHiearchyArray != pHiearchyArray ) {
        pCachedHiearchyArray = pHiearchyArray;
        hiearchyNodeCache.clear();
        if ( pHiearchyArray != nullptr ) {
            uint8_t *piVar1 =
                (uint8_t *)pHiearchyArray + pHiearchyArray->DataSize;
            RenderFile::Section *pHashcodeSection =
                (RenderFile::Section *)piVar1;
            OTDU_ASSERT( pHashcodeSection->Type == kHashcodesMagic );
            const uint32_t numHashcodes =
                ( pHashcodeSection->Size - 0x10 ) /
                sizeof( Render3DDHashEntry );
            Render3DDHashEntry *pIterator =
                (Render3DDHashEntry *)( pHashcodeSection + 1 );
            hiearchyNodeCache.reserve( numHashcodes );
            for ( uint32_t i = 0; i < numHashcodes; i++ ) {
                hiearchyNodeCache.emplace( pIterator->Hashcode,
                                           pIterator->pEntry );
                pIterator++;
            }
        }
    }

    if ( pCachedInstanceArray != pInstanceArray ) {
        pCachedInstanceArray = pInstanceArray;
        instanceCacheByHash.clear();
        instanceHashBySection.clear();
        if ( pInstanceArray != nullptr ) {
            uint8_t *piVar1 =
                (uint8_t *)pInstanceArray + pInstanceArray->DataSize;
            RenderFile::Section *pHashcodeSection =
                (RenderFile::Section *)piVar1;
            OTDU_ASSERT( pHashcodeSection->Type == kHashcodesMagic );
            const uint32_t numHashcodes =
                ( pHashcodeSection->Size - 0x10 ) /
                sizeof( Render3DDHashEntry );
            Render3DDHashEntry *pIterator =
                (Render3DDHashEntry *)( pHashcodeSection + 1 );
            instanceCacheByHash.reserve( numHashcodes );
            instanceHashBySection.reserve( numHashcodes );
            for ( uint32_t i = 0; i < numHashcodes; i++ ) {
                instanceCacheByHash.emplace( pIterator->Hashcode,
                                             pIterator->pEntry );
                instanceHashBySection.emplace( pIterator->pEntry,
                                               pIterator->Hashcode );
                pIterator++;
            }
        }
    }
#if defined( OTDU_SWITCH )
    spawnSnap.cacheBuildUs +=
        ( SpawnProfilerNowNs() - cacheStartNs ) / 1000ull;
#endif
}

bool Render3DD::initialize( void *pStream ) {
    // FUN_0050a320
    pCachedHiearchyArray = nullptr;
    pCachedInstanceArray = nullptr;
    hiearchyNodeCache.clear();
    instanceCacheByHash.clear();
    instanceHashBySection.clear();
    parseHeader( pStream );

#if OTDU_NATIVE_3DD
    // Repack a raw (32-bit-pointer) disk blob into an owned native-layout blob
    // and parse that instead. Already-native blobs pass through. parseFile()
    // then runs with no relocation to do (the upgraded blob carries no REAL
    // section).
    if ( ( pHeader->Flags & kNativeLayoutFlag ) == 0 ) {
        void *pNative = UpgradeSceneBlob( pStream );
        if ( pNative == nullptr ) {
            OTDU_LOG_ERROR( "Failed to upgrade 3DD!\n" );
            return false;
        }
        pUpgradedBuffer = pNative;
        parseHeader( pNative );
    }
#endif

    pMatBankArray = nullptr;
    pObjectArray = nullptr;
    pInstanceArray = nullptr;
    pHiearchyArray = nullptr;

    return parseFile();
}

#if OTDU_NATIVE_3DD
void Render3DD::destroy() {
    pCachedHiearchyArray = nullptr;
    pCachedInstanceArray = nullptr;
    hiearchyNodeCache.clear();
    instanceCacheByHash.clear();
    instanceHashBySection.clear();
    RenderFile::destroy(); // unparse() + reset()
    if ( pUpgradedBuffer != nullptr ) {
        TestDrive::FreeAligned( pUpgradedBuffer );
        pUpgradedBuffer = nullptr;
    }
}
#endif

bool Render3DD::parseSection( RenderFile::Section *pSection ) {
    switch ( pSection->Type ) {
    case kMaterialBankArrayMagic:
        pMatBankArray = pSection;
        return true;

    case kHiearchyArrayMagic:
        pHiearchyArray = pSection;
        return true;

    case kObjectArrayMagic:
        pObjectArray = pSection;
        return true;

    case kInstanceArrayMagic:
        pInstanceArray = pSection;
        return true;

    default:
        return true;
    };
}

void Render3DD::bindMaterialsBank( Render2DM *param_2 ) {
    // FUN_0050a480
    if ( pMatBankArray != nullptr ) {
        uint8_t *puVar2 = (uint8_t *)pMatBankArray + pMatBankArray->Size;
        uint8_t *puVar6 = (uint8_t *)pMatBankArray + pMatBankArray->DataSize;
        if ( puVar6 < puVar2 && puVar6 != nullptr ) {
            RenderFile::Section *uVar1 = (RenderFile::Section *)puVar6;
            while ( uVar1->Type == kMaterialBankMagic ) {
                uint32_t numMaterials =
                    ( uVar1->Size - sizeof( RenderFile::Section ) ) /
                    sizeof( Render3DDHashEntry );

                Render3DDHashEntry *pMaterials =
                    (Render3DDHashEntry *)( uVar1 + 1 );
                for ( uint32_t uVar4 = 0; uVar4 < numMaterials; uVar4++ ) {
                    RenderFile::Section *peVar6 =
                        param_2->getMaterial( pMaterials[uVar4].Hashcode );
                    if ( peVar6 != nullptr ) {
                        pMaterials[uVar4].pEntry = peVar6;
                    }
                }

                puVar6 += uVar1->Size;
                uVar1 = (RenderFile::Section *)puVar6;
            }
        }
    }
}

void Render3DD::rebindMaterial( uint64_t hashcode,
                                RenderFile::Section *pMaterial ) {
    // FUN_008ba480 (inlined)
    if ( pMatBankArray == nullptr || pMaterial == nullptr ) {
        return;
    }

    uint8_t *pArrayEnd = (uint8_t *)pMatBankArray + pMatBankArray->Size;
    uint8_t *pIterator = (uint8_t *)pMatBankArray + pMatBankArray->DataSize;
    if ( pIterator >= pArrayEnd ) {
        return;
    }

    RenderFile::Section *pBank = (RenderFile::Section *)pIterator;
    while ( pBank->Type == kMaterialBankMagic ) {
        const uint32_t numMaterials =
            ( pBank->Size - (uint32_t)sizeof( RenderFile::Section ) ) /
            (uint32_t)sizeof( Render3DDHashEntry );
        Render3DDHashEntry *pEntries = (Render3DDHashEntry *)( pBank + 1 );

        for ( uint32_t i = 0; i < numMaterials; i++ ) {
            if ( pEntries[i].Hashcode == hashcode ) {
                pEntries[i].pEntry = pMaterial;
            }
        }

        pIterator += pBank->Size;
        pBank = (RenderFile::Section *)pIterator;
    }
}

void Render3DD::bindGeometryReferences( Render3DG *param_2 ) {
    // FUN_0050a350
    if ( pObjectArray == nullptr ) {
        return;
    }
    uint8_t *piVar1 = (uint8_t *)pObjectArray + pObjectArray->DataSize;
    RenderFile::Section *pHashcodeSection = (RenderFile::Section *)piVar1;
    OTDU_ASSERT( pHashcodeSection->Type == kHashcodesMagic );

    uint32_t numHashcodes =
        ( pHashcodeSection->Size - 0x10 ) / sizeof( Render3DDHashEntry );
    Render3DDHashEntry *pIterator =
        (Render3DDHashEntry *)( pHashcodeSection + 1 );

    for ( uint32_t i = 0; i < numHashcodes; i++ ) {
        RenderFile::Section *pGeometry =
            param_2->findGeometryForHashcode( pIterator->Hashcode );
        if ( pGeometry != nullptr ) {
            RenderObject *pRenderObject =
                (RenderObject *)( (RenderFile::Section *)( pIterator->pEntry ) +
                                  1 );
            pRenderObject->GeometrySection = pGeometry;
            pRenderObject->PrimitiveSection = ( pGeometry + 1 );
        }

        pIterator++;
    }
}

RenderFile::Section *Render3DD::findHiearchyNode( uint64_t hashcode ) {
    // FUN_0050a1c0
    if ( pHiearchyArray == nullptr ) {
        return nullptr;
    }

    if ( pCachedHiearchyArray != pHiearchyArray ) {
        buildLookupCaches();
    }
    auto it = hiearchyNodeCache.find( hashcode );
    return ( it != hiearchyNodeCache.end() ) ? it->second : nullptr;
}

uint64_t Render3DD::findInstanceHashcode( RenderFile::Section *pSection ) {
    // FUN_00419270
    if ( pInstanceArray == nullptr ) {
        return 0ull;
    }

    if ( pCachedInstanceArray != pInstanceArray ) {
        buildLookupCaches();
    }
#if defined( OTDU_SWITCH )
    SpawnProfilerSnapshot &spawnSnap = SpawnProfilerCurrent().snap;
    SPAWN_PROFILE_TIMER( spawnSnap.findHashUs, spawnSnap.findHashMaxUs,
                         spawnSnap.findHashCalls );
#endif
    auto it = instanceHashBySection.find( pSection );
    return ( it != instanceHashBySection.end() ) ? it->second : 0ull;
}

RenderFile::Section *Render3DD::getInstanceEntry( uint32_t param_2 ) {
    // FUN_00410f30
    if ( pInstanceArray == nullptr ) {
        return nullptr;
    }

    uint8_t *piVar1 = (uint8_t *)pInstanceArray + pInstanceArray->DataSize;
    RenderFile::Section *pHashcodeSection = (RenderFile::Section *)piVar1;
    OTDU_ASSERT( pHashcodeSection->Type == kHashcodesMagic );

    uint32_t numHashcodes =
        ( pHashcodeSection->Size - 0x10 ) / sizeof( Render3DDHashEntry );
    Render3DDHashEntry *pTableEntries =
        (Render3DDHashEntry *)( pHashcodeSection + 1 );

    if ( param_2 >= numHashcodes ) {
        return nullptr;
    }

    Render3DDHashEntry &pEntry = pTableEntries[param_2];
    return pEntry.pEntry;
}

uint32_t Render3DD::getNumInstances() {
    // FUN_00410f70
    if ( pInstanceArray == nullptr ) {
        return 0;
    }

    uint8_t *piVar1 = (uint8_t *)pInstanceArray + pInstanceArray->DataSize;
    RenderFile::Section *pHashcodeSection = (RenderFile::Section *)piVar1;

    return ( pHashcodeSection->Size - 0x10 ) / sizeof( Render3DDHashEntry );
}

uint32_t Render3DD::getNumHiearchy() {
    if ( pHiearchyArray == nullptr ) {
        return 0;
    }

    uint8_t *piVar1 = (uint8_t *)pHiearchyArray + pHiearchyArray->DataSize;
    RenderFile::Section *pHashcodeSection = (RenderFile::Section *)piVar1;

    return ( pHashcodeSection->Size - 0x10 ) / sizeof( Render3DDHashEntry );
}

RenderFile::Section *Render3DD::getHiearchyEntry( uint32_t index ) {
    if ( pHiearchyArray == nullptr ) {
        return nullptr;
    }

    uint8_t *piVar1 = (uint8_t *)pHiearchyArray + pHiearchyArray->DataSize;
    RenderFile::Section *pHashcodeSection = (RenderFile::Section *)piVar1;
    OTDU_ASSERT( pHashcodeSection->Type == kHashcodesMagic );

    uint32_t numHashcodes =
        ( pHashcodeSection->Size - 0x10 ) / sizeof( Render3DDHashEntry );
    Render3DDHashEntry *pTableEntries =
        (Render3DDHashEntry *)( pHashcodeSection + 1 );

    if ( index >= numHashcodes ) {
        return nullptr;
    }

    return pTableEntries[index].pEntry;
}

uint64_t Render3DD::getHiearchyHashcode( uint32_t index ) {
    if ( pHiearchyArray == nullptr ) {
        return 0ull;
    }

    uint8_t *piVar1 = (uint8_t *)pHiearchyArray + pHiearchyArray->DataSize;
    RenderFile::Section *pHashcodeSection = (RenderFile::Section *)piVar1;
    OTDU_ASSERT( pHashcodeSection->Type == kHashcodesMagic );

    uint32_t numHashcodes =
        ( pHashcodeSection->Size - 0x10 ) / sizeof( Render3DDHashEntry );
    Render3DDHashEntry *pTableEntries =
        (Render3DDHashEntry *)( pHashcodeSection + 1 );

    if ( index >= numHashcodes ) {
        return 0ull;
    }

    return pTableEntries[index].Hashcode;
}

RenderFile::Section *Render3DD::findInstance( uint64_t hashcode ) {
    // FUN_00413960
    if ( pInstanceArray == nullptr ) {
        return nullptr;
    }

    if ( pCachedInstanceArray != pInstanceArray ) {
        buildLookupCaches();
    }
    auto it = instanceCacheByHash.find( hashcode );
    return ( it != instanceCacheByHash.end() ) ? it->second : nullptr;
}

void Render3DD::replaceAllMaterialInstances( uint64_t hashcode,
                                             Material *pReplacement ) {

    uint8_t *piVar1 = (uint8_t *)pMatBankArray + pMatBankArray->DataSize;

    // Hashtable entries point to the section header so we need to seek back.
    RenderFile::Section *pReplacementWithHeader =
        (RenderFile::Section *)( (uint8_t *)pReplacement -
                                 sizeof( RenderFile::Section ) );
    uint32_t numReplaced = 0; // Debug counter

    for ( uint32_t i = 0x10; i < pMatBankArray->Size; ) {
        RenderFile::Section *pMatBankSection = (RenderFile::Section *)piVar1;
        OTDU_ASSERT( pMatBankSection->Type == kMaterialBankMagic );

        uint32_t numEntries =
            ( pMatBankSection->Size - 0x10 ) / sizeof( Render3DDHashEntry );

        Render3DDHashEntry *pMaterials =
            (Render3DDHashEntry *)( piVar1 + 0x10 );

        for ( uint32_t j = 0; j < numEntries; j++ ) {
            if ( pMaterials[j].Hashcode == hashcode ) {
                pMaterials[j].pEntry = pReplacementWithHeader;
                numReplaced++;
            }
        }

        piVar1 += pMatBankSection->Size;
        i += pMatBankSection->Size;
    }

    OTDU_LOG_DEBUG( "Replaced %u instances of material %p\n", numReplaced,
                    hashcode );
}
