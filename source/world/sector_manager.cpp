#include "shared.h"
#include "sector_manager.h"
#include "core/frame_hitch_tracker.h"

#include <chrono>

#include "audio/gs_ambiance.h"
#include "core/maths_helper.h"
#include "game/scenaric/entity/base_entity.h"
#include "game/mng_pedestrians.h"
#include "game/entity_mechanism.h"
#include "game/scenaric/gs_scenaric.h"
#include "render/instance.h"
#include "render/material.h"
#include "render/serialized_skinned_model.h"
#include "system/system_shared.h"
#include "tdu_instance.h"
#include "gs_world_streaming.h"
#include "otdu_lights.h"
#include "world/gs_world.h"
#include "world/pmi_format.h"
#include "world/streaming_manager.h"
#include "mng_electrical_network.h"
#include "mng_ocean.h"
#include "mng_tall_grass.h"
#include "world/details/particles.h"
#include "world/details/road_patch.h"
#include "world/pst.h"
#include "physics/gs_physics.h"
#include "switch_dbg.h"

#include <algorithm>
#include <chrono>
#include <thread>

// ".PMI" prop-instance decode constants (the original packs each transform
// component as a 16-bit short scaled by these factors).
constexpr float kRotationFactor =        // DAT_00f41ec4 (0x38c910a4)
    2.0f * 3.14159265358979f / 65536.0f; // radians per short
constexpr float kCellMetricFactor =
    1.0f / 65536.0f; // DAT_00f41678 (0x37800080)

// World-grid cell metrics (original DAT_00f41b78 = 1/0x300, DAT_00f416e8).
static constexpr int32_t kCellSize = 0x300;          // 768 world units
static constexpr float kInvCellSize = 1.0f / 768.0f; // DAT_00f41b78
static constexpr float kHalfCell = 384.0f;           // DAT_00f416e8

constexpr int32_t kGridDim = 16;
constexpr float kGridCellSize = 64.0f;

// Per-grid impostor instance cap and LOD/sphere precompute defaults
// (see FUN_00423330).
constexpr uint32_t kImpostorPoolCap = 4000;
constexpr float kImpostorDefaultMaxLODDist = 1.0e8f; // DAT_00f41a50
constexpr float kImpostorDefaultRadius = 40.0f;      // DAT_00f41b70
constexpr float kSkinnedImpostorRadius = 25.0f;      // DAT_00f41834

constexpr uint64_t kImpostorMaterialHashcode = 0x83078865caca336d;

// Per-sector / per-area streaming pool sizes (AlignedMalloc(size, 0x10)).
static constexpr size_t kSectorPoolSize = 0x480000; // 4.5 MiB
static constexpr size_t kAreaPoolSize = 0x180000;   // 1.5 MiB

// Sector bank entry groups (ParsedBankEntry::Type): the terrain render set is
// group 4; group 5 is props/actors (handled via .PMI / scenaric).
static constexpr int32_t kSectorTerrainGroup = 4;
// Bank entry type of the "ZONE" chunk GSAmbiance reads its emitters from.
static constexpr int32_t kSectorAmbianceZones = 10;

// M = Scale * RotX * RotZ * RotY, then world translation.
static inline Matrix4x4f_t DecodePMITransform( const uint16_t *pInstance,
                                               const float originY,
                                               const float cellSizeY,
                                               const float offsetX,
                                               const float offsetZ ) {
    const float scaleX = pInstance[3] * kPMIScaleFactor;
    const float scaleY = pInstance[4] * kPMIScaleFactor;
    const float scaleZ = pInstance[5] * kPMIScaleFactor;
    const float rotX = pInstance[6] * kRotationFactor;
    const float rotY = pInstance[7] * kRotationFactor;
    const float rotZ = pInstance[8] * kRotationFactor;
    const float posX = pInstance[0] * kPMIPositionFactor - kPMIPositionOffset;
    const float posY = pInstance[1] * cellSizeY + originY;
    const float posZ = pInstance[2] * kPMIPositionFactor - kPMIPositionOffset;

    Eigen::Vector3f scale( scaleX, scaleY, scaleZ );
    Matrix4x4f_t transform = MakeScaleMatrix( scale );
    MatrixRotateX( transform, rotX );
    MatrixRotateZ( transform, rotZ );
    MatrixRotateY( transform, rotY );
    transform.row( 3 ) =
        Eigen::Vector4f( posX + offsetX, posY, posZ + offsetZ, 1.0f );
    return transform;
}

static inline void InstanciatePMI( SectorGeometry &geometry,
                                   const void *pResource,
                                   uint32_t resourceSize,
                                   float offsetX,
                                   float offsetZ ) {
    // FUN_006df010
    const uint16_t *pHeader = static_cast<const uint16_t *>( pResource );
    if ( pHeader == nullptr || resourceSize < 0x1d0 ) {
        return;
    }

    // Validate: tag(+0x00)==0, version(+0x02)==6, magic(+0x0c)==".PMI".
    if ( pHeader[0] != 0 || pHeader[1] != 6 ||
         *reinterpret_cast<const uint32_t *>( pHeader + 6 ) != kPMIMagic ) {
        return;
    }

    const uint16_t *pEnd = pHeader + resourceSize / 2;

    // Y cell metric (header floats @+0x24/+0x28). X/Z are derived (see
    // kGridDim note), so only the Y mapping comes from the header.
    const float originY = *reinterpret_cast<const float *>( pHeader + 0x12 );
    const float cellSizeY =
        ( *reinterpret_cast<const float *>( pHeader + 0x14 ) - originY ) *
        kCellMetricFactor;

    // Set up the spatial grid the readers query through.
    SectorEntityGrid &grid = geometry.entityGrid;
    grid.cells.assign( kGridDim * kGridDim, {} );
    grid.cellSize = kGridCellSize;
    grid.stride = kGridDim;
    grid.originX = offsetX - kPMIPositionOffset;
    grid.originZ = offsetZ - kPMIPositionOffset;
    grid.bValid = true;

    geometry.dynamicProps.reset();
    geometry.dynamicProps.bValid = true;

    const uint32_t numTypes =
        *reinterpret_cast<const uint32_t *>( pHeader + 0x10 );
    const uint16_t *pType = pHeader + 0xe8;

    for ( uint32_t t = 0; t < numTypes; t++ ) {
        if ( pType + 0x10 > pEnd ) {
            break;
        }

        // The type record references its template Entity by 64-bit hashcode
        // (bytes +0x10/+0x14); resolve it across the registered packs.
        const uint64_t hashcode =
            static_cast<uint64_t>(
                *reinterpret_cast<const uint32_t *>( pType + 8 ) ) |
            ( static_cast<uint64_t>(
                  *reinterpret_cast<const uint32_t *>( pType + 0xa ) )
              << 32 );
        Entity *pTemplate = ( gpScenaric != nullptr )
                                ? gpScenaric->findEntityByHashcode( hashcode )
                                : nullptr;

        const uint16_t instanceCount = pType[0xc];
        const uint32_t instanceStride =
            Align( static_cast<uint32_t>( pType[0xd] ) + 0x20, 16 );
        const uint16_t *pInstance = pType + 0x10; // first instance (byte +0x20)

        for ( uint16_t n = 0; n < instanceCount; n++ ) {
            if ( pInstance + 0x0a > pEnd ) {
                break;
            }

            if ( pTemplate != nullptr ) {
                Matrix4x4f_t transform = DecodePMITransform(
                    pInstance, originY, cellSizeY, offsetX, offsetZ );

                Entity *pInstanceEntity =
                    geometry.mngActor.instanciateActor( pTemplate );
                if ( pInstanceEntity != nullptr ) {
                    SerializedSkinnedModel *pModel =
                        static_cast<SerializedSkinnedModel *>(
                            pInstanceEntity->getGeometryData() );
                    if ( pModel != nullptr ) {
                        pModel->MIInpostor.Angle =
                            pInstance[7] * kRotationFactor;
                        pModel->MIInpostor.Scale =
                            pInstance[3] * kPMIScaleFactor;
                    }

                    pInstanceEntity->propagateTransform( transform, true );
                    if ( pInstanceEntity->getMechanism() != nullptr ) {
                        pInstanceEntity->getMechanism()
                            ->setInitialTransformMatrix( transform );
                    }
                    pInstanceEntity->unknownFunc2(
                        const_cast<uint16_t *>( pInstance + 0x10 ) );

                    // Bin into the derived 16x16 grid (cellX = short[0] >>
                    // 12).
                    const int32_t cellX =
                        Min( static_cast<int32_t>( pInstance[0] >> 12 ),
                             kGridDim - 1 );
                    const int32_t cellZ =
                        Min( static_cast<int32_t>( pInstance[2] >> 12 ),
                             kGridDim - 1 );
                    grid.cells[cellZ * kGridDim + cellX].push_back(
                        pInstanceEntity );

                    const int32_t tileIndex =
                        static_cast<int32_t>( pInstance[9] );
                    pInstanceEntity->setTileKey( tileIndex );
                    if ( tileIndex >= 0 &&
                         tileIndex < (int32_t)DynamicPropStream::kNumCells ) {
                        pInstanceEntity->setStreamManaged( true );
                        pInstanceEntity->setStreamActive( false );
                        geometry.dynamicProps.buckets[tileIndex].push_back(
                            pInstanceEntity );
                    }
                }
            }

            pInstance = reinterpret_cast<const uint16_t *>(
                reinterpret_cast<const uint8_t *>( pInstance ) +
                instanceStride );
        }

        pType = pInstance; // next type record follows the last instance
    }
}

static void InstanciateCourtLifeSets( SectorGeometry &geometry,
                                      const void *pResource,
                                      uint32_t resourceSize,
                                      float offsetX,
                                      float offsetZ ) {
    const uint16_t *pHeader = static_cast<const uint16_t *>( pResource );
    if ( pHeader == nullptr || resourceSize < 0x1d0 ||
         !geometry.entityGrid.bValid || !ArePedestriansEnabled() ) {
        return;
    }
    if ( pHeader[0] != 0 || pHeader[1] != 6 ||
         *reinterpret_cast<const uint32_t *>( pHeader + 6 ) != kPMIMagic ) {
        return;
    }

    const uint16_t *pEnd = pHeader + resourceSize / 2;
    const float originY = *reinterpret_cast<const float *>( pHeader + 0x12 );
    const float cellSizeY =
        ( *reinterpret_cast<const float *>( pHeader + 0x14 ) - originY ) *
        kCellMetricFactor;

    SectorEntityGrid &grid = geometry.entityGrid;
    const uint32_t numTypes =
        *reinterpret_cast<const uint32_t *>( pHeader + 0x10 );
    const uint16_t *pType = pHeader + 0xe8;
    for ( uint32_t t = 0; t < numTypes; t++ ) {
        if ( pType + 0x10 > pEnd ) {
            break;
        }

        const uint64_t hashcode =
            static_cast<uint64_t>(
                *reinterpret_cast<const uint32_t *>( pType + 8 ) ) |
            ( static_cast<uint64_t>(
                  *reinterpret_cast<const uint32_t *>( pType + 0xa ) )
              << 32 );
        const uint16_t instanceCount = pType[0xc];
        const uint32_t instanceStride =
            Align( static_cast<uint32_t>( pType[0xd] ) + 0x20, 16 );
        const uint16_t *pInstance = pType + 0x10;

        for ( uint16_t n = 0; n < instanceCount; n++ ) {
            if ( pInstance + 0x0a > pEnd ) {
                break;
            }

            if ( hashcode == kTennisCourtHashcode ) {
                const Matrix4x4f_t transform = DecodePMITransform(
                    pInstance, originY, cellSizeY, offsetX, offsetZ );
                Entity *pLifeSet =
                    CreateCourtLifeSet( geometry.mngActor, transform );
                if ( pLifeSet != nullptr ) {
                    const int32_t cellX =
                        Min( static_cast<int32_t>( pInstance[0] >> 12 ),
                             kGridDim - 1 );
                    const int32_t cellZ =
                        Min( static_cast<int32_t>( pInstance[2] >> 12 ),
                             kGridDim - 1 );
                    grid.cells[cellZ * kGridDim + cellX].push_back( pLifeSet );
                }
            }

            pInstance = reinterpret_cast<const uint16_t *>(
                reinterpret_cast<const uint8_t *>( pInstance ) +
                instanceStride );
        }

        pType = pInstance;
    }
}

static void BuildImpostorRenderSet( BankInstance &bank,
                                    SectorGeometry &geometry ) {
    // FUN_006fe410 + FUN_006fe390
    SectorGeometry::ImpostorRenderSet &set = geometry.impostorRenderSet;
    set.num2DB = 0;
    set.numUVA = 0;
    bool bHas3DD = false, bHas3DG = false, bHas2DM = false;

    const int32_t numEntries = bank.getNumElements();
    for ( int32_t i = 0; i < numEntries; i++ ) {
        ParsedBankEntry entry;
        if ( bank.getEntry( i, entry ) != 0 ) {
            break;
        }
        if ( entry.Type != 5 ) { // impostor / prop billboard render group
            continue;
        }
        switch ( entry.SubType ) {
        case AT_3DD:
            bHas3DD = set.render3DD.initialize( entry.pData );
            break;
        case AT_3DG:
            bHas3DG = set.render3DG.initialize( entry.pData );
            break;
        case AT_2DM:
            bHas2DM = set.render2DM.initialize( entry.pData );
            break;
        case AT_2DB:
            if ( set.num2DB < SectorGeometry::kMaxNum2DB ) {
                auto &slot = set.set2DB[set.num2DB];
                slot.pResourceMemory = entry.pData;
                if ( slot.Resource.initialize( entry.pData ) ) {
                    set.num2DB++;
                }
            }
            break;
        case AT_UVA: // UV-animation tracks (waterfall/beach-foam wave scroll)
            if ( set.numUVA < SectorGeometry::kMaxNumUVA ) {
                if ( set.setUVA[set.numUVA].initialize( entry.pData,
                                                        entry.Size ) ) {
                    set.numUVA++;
                }
            }
            break;
        default:
            break;
        }
    }

    if ( bHas3DG ) {
        set.collection.register3DG( &set.render3DG );
    }
    if ( bHas3DD ) {
        set.collection.register3DD( &set.render3DD );
        if ( bHas2DM ) {
            set.render3DD.bindMaterialsBank( &set.render2DM );
            for ( uint32_t b = 0; b < set.num2DB; b++ ) {
                set.render2DM.bindBitmapReference( &set.set2DB[b].Resource );
            }
            for ( uint32_t b = 0; b < geometry.num2DB; b++ ) {
                set.render2DM.bindBitmapReference(
                    &geometry.set2DB[b].Resource );
            }
            for ( uint32_t u = 0; u < set.numUVA; u++ ) {
                set.render2DM.bindUVAnimationReference( &set.setUVA[u] );
            }
            if ( geometry.pGroundBitmapCollection != nullptr ) {
                geometry.pGroundBitmapCollection->bindBitmapReferences(
                    &set.render2DM );
            }
            if ( geometry.pCommonBitmapCollection != nullptr ) {
                geometry.pCommonBitmapCollection->bindBitmapReferences(
                    &set.render2DM );
            }
        }
    }
    set.bValid = bHas3DD && bHas2DM;
}

static void DecodeImpostorInstance( const uint16_t *pInst,
                                    uint32_t gridIndex,
                                    float originY,
                                    float cellSizeY,
                                    const Eigen::Vector4f &gridOrigin,
                                    Matrix4x4f_t &outMatrix,
                                    ColorRGBA &outColor,
                                    uint16_t &outTileIndex,
                                    float &outScale,
                                    float &outAngle ) {
    // FUN_00700900
    const float rotX = pInst[6] * kRotationFactor;
    const float rotY = pInst[7] * kRotationFactor;
    const float rotZ = pInst[8] * kRotationFactor;
    const float scaleY = pInst[4] * kPMIScaleFactor;
    const float localX = pInst[0] * kPMIPositionFactor - kPMIPositionOffset;
    const float localZ = pInst[2] * kPMIPositionFactor - kPMIPositionOffset;
    const float localY = static_cast<float>( pInst[1] ) * cellSizeY + originY;

    // Grid 0 (impostor billboards) scales uniformly by scaleY; grid 1 (dynamic
    // objects) keeps the per-axis scale.
    Eigen::Vector3f scale =
        ( gridIndex == 0 )
            ? Eigen::Vector3f( scaleY, scaleY, scaleY )
            : Eigen::Vector3f( pInst[3] * kPMIScaleFactor, scaleY,
                               pInst[5] * kPMIScaleFactor );

    // M = Scale * RotX * RotZ * RotY, then world translation (rebased into the
    // streaming frame by adding gridOrigin).
    Matrix4x4f_t m = MakeScaleMatrix( scale );
    MatrixRotateX( m, rotX );
    MatrixRotateZ( m, rotZ );
    MatrixRotateY( m, rotY );
    m.row( 3 ) =
        Eigen::Vector4f( localX + gridOrigin.x(), localY + gridOrigin.y(),
                         localZ + gridOrigin.z(), 1.0f );
    outMatrix = m;

    const uint8_t c = static_cast<uint8_t>( pInst[10] );
    outColor = ColorRGBA( c, c, c, 0xff );
    outTileIndex = pInst[9];
    outScale = scaleY;
    outAngle = rotY;
}

void ForEachPMIInstance(
    const void *pPMI,
    uint32_t pmiSize,
    uint32_t gridIndex,
    const Eigen::Vector4f &worldCorner,
    const std::function<bool( uint64_t )> &acceptType,
    const std::function<void( uint64_t, const Matrix4x4f_t & )> &callback ) {
    const uint16_t *pHeader = static_cast<const uint16_t *>( pPMI );
    if ( pHeader == nullptr || pmiSize < 0x1d0 || pHeader[0] != 0 ||
         pHeader[1] != 6 ||
         *reinterpret_cast<const uint32_t *>( pHeader + 6 ) != kPMIMagic ) {
        return;
    }

    const uint16_t *pEnd = pHeader + pmiSize / 2;
    const float originY = *reinterpret_cast<const float *>( pHeader + 0x12 );
    const float cellSizeY =
        ( *reinterpret_cast<const float *>( pHeader + 0x14 ) - originY ) *
        kCellMetricFactor;
    const uint32_t numTypes =
        *reinterpret_cast<const uint32_t *>( pHeader + 0x10 );

    const uint16_t *pType = pHeader + 0xe8;
    for ( uint32_t t = 0; t < numTypes && pType + 0x10 <= pEnd; t++ ) {
        const uint64_t hashcode =
            static_cast<uint64_t>(
                *reinterpret_cast<const uint32_t *>( pType + 8 ) ) |
            ( static_cast<uint64_t>(
                  *reinterpret_cast<const uint32_t *>( pType + 0xa ) )
              << 32 );
        const uint16_t instanceCount = pType[0xc];
        const uint32_t instanceStride =
            Align( static_cast<uint32_t>( pType[0xd] ) + 0x20, 16 );
        const uint8_t kind = static_cast<uint8_t>( pType[0xf] );
        const uint16_t *pInstance = pType + 0x10;
        const uint16_t *pNextType = reinterpret_cast<const uint16_t *>(
            reinterpret_cast<const uint8_t *>( pInstance ) +
            static_cast<size_t>( instanceStride ) * instanceCount );

        if ( kind != 0 && kind != 2 && acceptType( hashcode ) ) {
            for ( uint16_t n = 0; n < instanceCount; n++ ) {
                const uint16_t *pCurrent = reinterpret_cast<const uint16_t *>(
                    reinterpret_cast<const uint8_t *>( pInstance ) +
                    static_cast<size_t>( instanceStride ) * n );
                if ( pCurrent + 0x0b > pEnd ) {
                    break;
                }
                Matrix4x4f_t m;
                ColorRGBA color;
                uint16_t tileIndex = 0;
                float scaleY = 0.0f, angleY = 0.0f;
                DecodeImpostorInstance( pCurrent, gridIndex, originY, cellSizeY,
                                        worldCorner, m, color, tileIndex,
                                        scaleY, angleY );
                callback( hashcode, m );
            }
        }
        pType = pNextType;
    }
}

static Matrix4x4f_t OrthonormalizeInstanceMatrix( const Matrix4x4f_t &param_1,
                                                  const float param_2,
                                                  Eigen::Vector3f &param_3 ) {
    // FUN_00849df0:139
    const Eigen::Vector3f row0 = param_1.row( 0 ).head<3>();
    const Eigen::Vector3f row1 = param_1.row( 1 ).head<3>();
    const Eigen::Vector3f row2 = param_1.row( 2 ).head<3>();

    const Eigen::Vector3f axisY = row1.normalized();
    const Eigen::Vector3f axisX = axisY.cross( row2 ).normalized();
    const Eigen::Vector3f axisZ = axisX.cross( axisY ).normalized();

    if ( !axisX.allFinite() || !axisY.allFinite() || !axisZ.allFinite() ) {
        param_3 = Eigen::Vector3f::Ones();
        return MakeRotationMatY( param_2 );
    }

    Matrix4x4f_t param_1_00 = Matrix4x4f_t::Identity();
    param_1_00.row( 0 ).head<3>() = axisX;
    param_1_00.row( 1 ).head<3>() = axisY;
    param_1_00.row( 2 ).head<3>() = axisZ;

    param_3 = Eigen::Vector3f( axisX.dot( row0 ), axisY.dot( row1 ),
                               axisZ.dot( row2 ) );
    return param_1_00;
}

static RenderObject *GetLODRenderObject( Instance *pInstance,
                                         const uint32_t lodIndex ) {
    Render3DDHashEntry *pHashcode = pInstance->getLOD( lodIndex ).pHashcode;
    if ( pHashcode == nullptr ) {
        return nullptr;
    }
    uint8_t *pEntry = (uint8_t *)pHashcode->pEntry;
    if ( pEntry == nullptr ) {
        return nullptr;
    }
    return (RenderObject *)( pEntry + 0x10 );
}

static void OverrideSkinnedImpostorRadius( Instance *pInstance ) {
    // FUN_00700c80:115
    const uint32_t numLOD = pInstance->getNumLODs();
    for ( uint32_t i = 0; i < numLOD; i++ ) {
        RenderObject *pObject = GetLODRenderObject( pInstance, i );
        if ( pObject != nullptr ) {
            pObject->BoundingSphere.w() = kSkinnedImpostorRadius;
        }
    }
}

bool InstallImpostorMaterial( MassInstanceImpostor &mi ) {
    // FUN_00700240
    Instance *pInstance = mi.pInstance;
    mi.pMaterial = nullptr;

    const uint32_t numLOD = pInstance->getNumLODs();
    if ( numLOD <= 1 ) {
        return false;
    }
    RenderObject *pObject = GetLODRenderObject( pInstance, numLOD - 1 );
    if ( pObject == nullptr ) {
        return false;
    }
    RenderFile::Section *pPrimitiveSection = pObject->PrimitiveSection;
    if ( pPrimitiveSection == nullptr ) {
        return false;
    }
    const Primitive *pPrimitive =
        reinterpret_cast<const Primitive *>( pPrimitiveSection + 1 );

    RenderFile::Section *pBank = pInstance->getMaterialBank();
    if ( pBank == nullptr ) {
        return false;
    }
    const uint32_t numMaterials =
        ( pBank->DataSize - 0x10 ) / (uint32_t)sizeof( Render3DDHashEntry );
    if ( numMaterials <= pPrimitive->MaterialID ) {
        return false;
    }
    Render3DDHashEntry *pEntries =
        reinterpret_cast<Render3DDHashEntry *>( pBank + 1 );
    RenderFile::Section *pMaterialSection =
        pEntries[pPrimitive->MaterialID].pEntry;
    if ( pMaterialSection == nullptr ) {
        return false;
    }

    Material *pMaterial = reinterpret_cast<Material *>( pMaterialSection + 1 );
    mi.pMaterial = pMaterial;
    pMaterial->BackfaceCullingMode = eCullMode::CM_Disabled;
    pInstance->getFlagsWrite() |= 0x30;

    MaterialParameter *pParameter = pMaterial->getParameterByIndex( 0 );
    return pParameter != nullptr &&
           pParameter->Hashcode == kImpostorMaterialHashcode;
}

void PreComputeImpostorLODAndSphere( MassInstanceImpostor &mi,
                                     float biggerScale ) {
    // FUN_00423330
    mi.MaxLODDist = kImpostorDefaultMaxLODDist;
    mi.Radius = kImpostorDefaultRadius;

    Instance *pInstance = mi.pInstance;
    const uint32_t numLOD = pInstance->getNumLODs();
    if ( numLOD == 0 ) {
        return;
    }

    const float lastLODDist = pInstance->getLOD( numLOD - 1 ).Distances[0];
    if ( 0.0f < lastLODDist ) {
        mi.MaxLODDist = lastLODDist * biggerScale * biggerScale;
    }

    RenderObject *pObject = GetLODRenderObject( pInstance, 0 );
    if ( pObject != nullptr ) {
        mi.Radius = pObject->BoundingSphere.w();
        mi.SpherePos = Mat4x4fTransform( pInstance->getModelMatrix(),
                                         pObject->BoundingSphere );
    }
}

void PreComputeImpostorDeltaXZ( MassInstanceImpostor &mi ) {
    // FUN_00700310
    Instance *pInstance = mi.pInstance;
    RenderObject *pObject = GetLODRenderObject( pInstance, 0 );
    if ( pObject == nullptr ) {
        return;
    }

    const RenderPSTEntry *pSprite = nullptr;
    if ( gpWorld != nullptr && gpWorld->getStreamingManager() != nullptr ) {
        pSprite =
            gpWorld->getStreamingManager()->getLevel().getRenderPST().find(
                pInstance->getHashcode() );
    }
    if ( pSprite != nullptr ) {
        mi.SpriteSizeDelta = pSprite->SpriteSizeDelta;
        pObject->BoundingSphere = pSprite->BoundingSphere;
        mi.StretchUV = pSprite->StretchUV;
        return;
    }

    const Eigen::Vector4f &boundingSphere = pObject->BoundingSphere;
    mi.SpriteSizeDelta = sqrtf( boundingSphere.z() * boundingSphere.z() +
                                boundingSphere.x() * boundingSphere.x() );
}

static constexpr uint64_t kImpostorDetail2Hash = 0xb0f1234b0f123473ull;
static constexpr uint32_t kImpostorUVMaterialCap = 0x40; // FUN_006ffd60 cap

static Material *RegisterImpostorUVMaterial(
    ImpostorGrid &grid,
    std::vector<std::pair<Material *, Material *>> &dedup,
    Material *pOrig,
    float originX,
    float originZ ) {
    // FUN_006ffd60
    for ( const std::pair<Material *, Material *> &e : dedup ) {
        if ( e.first == pOrig ) {
            return e.second;
        }
    }
    if ( grid.uvOriginMaterials.size() >= kImpostorUVMaterialCap ) {
        return nullptr;
    }
    const uint32_t size = pOrig->FUN_00504bc0( 2 );
    if ( size == 0 ) {
        return nullptr;
    }
    grid.materialCopies.emplace_back( size + 0x10 );
    Material *pCopy = pOrig->copyTo( grid.materialCopies.back().data(), 2 );
    if ( pCopy == nullptr ) {
        grid.materialCopies.pop_back();
        return nullptr;
    }
    SectorGeometry::WriteImpostorUVOrigin( pCopy, originX, originZ, true );
    dedup.emplace_back( pOrig, pCopy );
    grid.uvOriginMaterials.push_back( pCopy );
    return pCopy;
}

static void SetupImpostorGrid1Materials(
    ImpostorGrid &grid,
    MassInstanceImpostor &inst,
    std::vector<std::pair<Material *, Material *>> &dedup,
    float originX,
    float originZ ) {
    // FUN_006fff20
    Instance *pInstance = inst.pInstance;
    if ( pInstance == nullptr ) {
        return;
    }
    const uint32_t bankSize = pInstance->getMaterialBankSize();
    if ( bankSize <= 0x10 ) {
        return;
    }
    const uint32_t numMat =
        ( bankSize - 0x10 ) / (uint32_t)sizeof( Render3DDHashEntry );
    bool bBankPrivatized = false;

    for ( uint32_t i = 0; i < numMat; i++ ) {
        Material *pMat = pInstance->getMaterial( i );
        if ( pMat == nullptr ) {
            continue;
        }
        MaterialParameter *pParam = pMat->getParameterByIndex( 0 );
        if ( pParam == nullptr || pParam->Hashcode != kImpostorDetail2Hash ) {
            continue;
        }

        // Give this instance a private MBNK table before repointing entries so
        // the shared template (used by other sectors) is not modified.
        if ( !bBankPrivatized ) {
            grid.materialBankCopies.emplace_back( bankSize );
            RenderFile::Section *pCopyBank = pInstance->copyMaterialBank(
                grid.materialBankCopies.back().data() );
            if ( pCopyBank == nullptr ) {
                grid.materialBankCopies.pop_back();
                return;
            }
            pInstance->setMaterialBank( pCopyBank );
            bBankPrivatized = true;
        }

        Material *pCopy =
            RegisterImpostorUVMaterial( grid, dedup, pMat, originX, originZ );
        if ( pCopy != nullptr ) {
            Render3DDHashEntry *pEntries =
                (Render3DDHashEntry *)( pInstance->getMaterialBank() + 1 );
            pEntries[i].pEntry = (RenderFile::Section *)pCopy - 1;
        }
    }
}

static void SortImpostorCell( std::vector<MassInstanceImpostor *> &cell ) {
    // FUN_006fd550
    std::stable_sort( cell.begin(), cell.end(),
                      []( const MassInstanceImpostor *pLeft,
                          const MassInstanceImpostor *pRight ) {
                          return pLeft->MaxLODDist > pRight->MaxLODDist;
                      } );
}

static void SortImpostorCells( ImpostorGrid &grid ) {
    // FUN_0042f950
    for ( std::vector<MassInstanceImpostor *> &cell : grid.cells ) {
        if ( cell.size() > 1 ) {
            SortImpostorCell( cell );
        }
    }
}

static void BuildImpostorGrid( SectorGeometry &geometry,
                               Sector *pOwner,
                               uint32_t gridIndex,
                               const void *pPMI,
                               uint32_t pmiSize,
                               const Eigen::Vector4f &gridOrigin,
                               const Eigen::Vector4f &buildOrigin ) {
    // FUN_00700c80
    SectorGeometry::ImpostorRenderSet &set = geometry.impostorRenderSet;
    ImpostorGrid &grid = geometry.impostorGrids[gridIndex];
    grid.reset();

    std::vector<std::pair<Material *, Material *>> uvDedup;

    const uint16_t *pHeader = static_cast<const uint16_t *>( pPMI );
    if ( pHeader == nullptr || pmiSize < 0x1d0 ) {
        return;
    }

    if ( pHeader[0] != 0 || pHeader[1] != 6 ||
         *reinterpret_cast<const uint32_t *>( pHeader + 6 ) != kPMIMagic ) {
        return;
    }

    const uint16_t *pEnd = pHeader + pmiSize / 2;
    const float originY = *reinterpret_cast<const float *>( pHeader + 0x12 );
    const float cellSizeY =
        ( *reinterpret_cast<const float *>( pHeader + 0x14 ) - originY ) *
        kCellMetricFactor;
    const uint32_t numTypes =
        *reinterpret_cast<const uint32_t *>( pHeader + 0x10 );

    auto advanceInstances = []( const uint16_t *pInst, uint32_t stride,
                                uint32_t count ) -> const uint16_t * {
        return reinterpret_cast<const uint16_t *>(
            reinterpret_cast<const uint8_t *>( pInst ) +
            static_cast<size_t>( stride ) * count );
    };

    // Reserve the pool up front (capped) so the per-cell instance pointers stay
    // valid as the pool grows.
    uint32_t declared = 0;
    {
        const uint16_t *pType = pHeader + 0xe8;
        for ( uint32_t t = 0; t < numTypes && pType + 0x10 <= pEnd; t++ ) {
            const uint16_t instCount = pType[0xc];
            const uint32_t instStride =
                Align( static_cast<uint32_t>( pType[0xd] ) + 0x20, 16 );
            declared += instCount;
            pType = advanceInstances( pType + 0x10, instStride, instCount );
        }
    }
    grid.instances.reserve( Min<uint32_t>( declared, kImpostorPoolCap ) );

#if defined( OTDU_SWITCH )
    // OTDU_ADDITION: this runs on the streaming InstanciationWorker thread.
    // Jolt must not be touched from here (the main thread steps physics and
    // would wait on the mutex): collect the scenery placements and post one
    // closure that creates the bodies on the physics tick.
    struct ImpostorSceneryPlacement {
        uint64_t Hashcode;
        Matrix4x4f_t WorldTransform;
        Eigen::Vector3f ObjectOrigin;
        Eigen::Vector3f InstanceScale;
    };
    std::vector<ImpostorSceneryPlacement> sceneryPlacements;
    // accumulated per-step cost of the instance loop.
    uint64_t traceInstantiateNs = 0;
    uint64_t tracePhysicsNs = 0;
    uint64_t traceMaterialNs = 0;
    uint64_t traceFindDefNs = 0;
    uint64_t traceDecodeNs = 0;
    uint32_t traceNumTypes = 0;
    uint32_t traceNumInstances = 0;
    auto traceNs = []() {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch() )
                .count() );
    };
#endif

    const uint16_t *pType = pHeader + 0xe8;
    for ( uint32_t t = 0; t < numTypes; t++ ) {
        if ( pType + 0x10 > pEnd ) {
            break;
        }

        const uint64_t hashcode =
            static_cast<uint64_t>(
                *reinterpret_cast<const uint32_t *>( pType + 8 ) ) |
            ( static_cast<uint64_t>(
                  *reinterpret_cast<const uint32_t *>( pType + 0xa ) )
              << 32 );
        const uint16_t instanceCount = pType[0xc];
        const uint32_t instanceStride =
            Align( static_cast<uint32_t>( pType[0xd] ) + 0x20, 16 );
        const uint8_t kind = static_cast<uint8_t>( pType[0xf] );
        const uint16_t *pInstance = pType + 0x10;

#if defined( OTDU_SWITCH )
        traceNumTypes++;
        const uint64_t traceFindT0 = traceNs();
#endif
        RenderFile::Section *pDef = nullptr;
        if ( geometry.pInstanceDefManager != nullptr ) {
            Render3DD *pTemplate3DD = nullptr;
            pDef = geometry.pInstanceDefManager->findInstance( hashcode,
                                                               &pTemplate3DD );
        }
        if ( pDef == nullptr ) {
            pDef = set.render3DD.findInstance( hashcode );
        }
#if defined( OTDU_SWITCH )
        traceFindDefNs += traceNs() - traceFindT0;
#endif

        if ( pDef == nullptr || kind == 0 || kind == 2 ) {
            pType =
                advanceInstances( pInstance, instanceStride, instanceCount );
            continue;
        }

        int32_t lightModelIndex = -1;
        FindOTDULightModel( hashcode, &lightModelIndex );

        for ( uint16_t n = 0; n < instanceCount; n++ ) {
            if ( pInstance + 0x0b > pEnd ) {
                break;
            }
            if ( grid.instances.size() >= kImpostorPoolCap ) {
                break;
            }

#if defined( OTDU_SWITCH )
            traceNumInstances++;
            const uint64_t traceDecodeT0 = traceNs();
#endif
            Matrix4x4f_t m;
            ColorRGBA color;
            uint16_t tileIndex = 0;
            float scaleY = 0.0f, angleY = 0.0f;
            DecodeImpostorInstance( pInstance, gridIndex, originY, cellSizeY,
                                    gridOrigin, m, color, tileIndex, scaleY,
                                    angleY );

            // OTDU_ADDITION: night lights attached to this model.
            if ( lightModelIndex >= 0 ) {
                PlaceOTDULight( grid, lightModelIndex, m, buildOrigin );
            }
#if defined( OTDU_SWITCH )
            traceDecodeNs += traceNs() - traceDecodeT0;
#endif

#if defined( OTDU_SWITCH )
            const uint64_t traceT0 = traceNs();
#endif
            Instance *pInst = set.collection.instantiate(
                reinterpret_cast<InstanceEntry *>( pDef + 1 ), hashcode );
#if defined( OTDU_SWITCH )
            traceInstantiateNs += traceNs() - traceT0;
#endif
            if ( pInst != nullptr ) {
                // Bind bones for skinned near-props (eg. railguards), then
                // widen their bounding sphere to cover the deformed pose.
                if ( kind == 3 ) {
                    pInst->setBones(
                        reinterpret_cast<Matrix4x4f_t *>( const_cast<uint8_t *>(
                            reinterpret_cast<const uint8_t *>( pInstance ) +
                            0x20 ) ) );
                    OverrideSkinnedImpostorRadius( pInst );
                }

                pInst->setColor( color );
                pInst->setModelMatrix( m );
                pInst->getFlagsWrite() = ( pInst->getFlags() | 0x30 ) & ~0x3u;
                pInst->calculateBiggestScale();

                if ( gpPhysics != nullptr ) {
#if defined( OTDU_SWITCH )
                    const uint64_t tracePhysT0 = traceNs();
#endif
                    const InstanceEntry *pIE =
                        reinterpret_cast<const InstanceEntry *>( pDef + 1 );
                    const Eigen::Vector3f objectOrigin =
                        pIE->Matrix.row( 3 ).head<3>();

                    Eigen::Vector3f instScale = Eigen::Vector3f::Ones();
                    Matrix4x4f_t worldM =
                        OrthonormalizeInstanceMatrix( m, angleY, instScale );
                    worldM( 3, 0 ) = m( 3, 0 ) + buildOrigin.x();
                    worldM( 3, 1 ) = m( 3, 1 ) + buildOrigin.y();
                    worldM( 3, 2 ) = m( 3, 2 ) + buildOrigin.z();
#if defined( OTDU_SWITCH )
                    sceneryPlacements.push_back(
                        { hashcode, worldM, objectOrigin, instScale } );
#else
                    gpPhysics->placeSceneryInstance(
                        &geometry, hashcode, worldM, objectOrigin, instScale );
#endif
#if defined( OTDU_SWITCH )
                    (void)tracePhysT0;
#endif
                }

                MassInstanceImpostor inst{};
                inst.pInstance = pInst;
                inst.TileIndex = tileIndex;
                inst.DrawFlags = 0xffff;
                inst.Scale = scaleY;
                inst.Angle = angleY;
                inst.AbsPos = Eigen::Vector4f(
                    m( 3, 0 ) + buildOrigin.x(), m( 3, 1 ) + buildOrigin.y(),
                    m( 3, 2 ) + buildOrigin.z(), 1.0f );
                inst.BuildMatrix = m;

                // Grid 0 instances are the LOD-faded billboards: precompute the
                // sprite size/stretch + bind the simplified-mesh material so
                // the MngImpostor crossfade can render them (FUN_00700c80 gates
                // these on the grid index too).
#if defined( OTDU_SWITCH )
                const uint64_t traceMatT0 = traceNs();
#endif
                if ( gridIndex == 0 ) {
                    PreComputeImpostorDeltaXZ( inst );
                    InstallImpostorMaterial( inst );
                }
                if ( gridIndex == 1 ) {
                    SetupImpostorGrid1Materials(
                        grid, inst, uvDedup, gridOrigin.x(), gridOrigin.z() );
                }
#if defined( OTDU_SWITCH )
                traceMaterialNs += traceNs() - traceMatT0;
#endif
                inst.SpherePos = pInst->getModelMatrix().row( 3 ).transpose();
                PreComputeImpostorLODAndSphere( inst,
                                                pInst->getBoundingScale() );
                inst.SphereAbsPos = Eigen::Vector4f(
                    inst.SpherePos.x() + buildOrigin.x(),
                    inst.SpherePos.y() + buildOrigin.y(),
                    inst.SpherePos.z() + buildOrigin.z(), 1.0f );

                if ( kind == 4 ) {
                    inst.pText = const_cast<char *>(
                        reinterpret_cast<const char *>( pInstance ) + 0x20 );
                }

                grid.instances.push_back( inst );
                if ( tileIndex < ImpostorGrid::kNumCells ) {
                    grid.cells[tileIndex].push_back( &grid.instances.back() );
                }
            }

            pInstance = reinterpret_cast<const uint16_t *>(
                reinterpret_cast<const uint8_t *>( pInstance ) +
                instanceStride );
        }

        pType = pInstance;
    }

#if defined( OTDU_SWITCH )
    if ( gpPhysics != nullptr && !sceneryPlacements.empty() ) {
        SectorGeometry *pGeometry = &geometry;
        Sector *pSector = pOwner;
        gpPhysics->postToPhysicsTick(
            [pGeometry, pSector,
             placements = std::move( sceneryPlacements )]() {
                // The sector may have been reset between the worker and this
                // tick (state 0): then the placement no longer belongs to a
                // live sector and its bodies must not be created.
                if ( pSector == nullptr || pSector->state != 1 ) {
                    return;
                }
                gpPhysics->beginBodyAddBatch();
                for ( const ImpostorSceneryPlacement &p : placements ) {
                    gpPhysics->placeSceneryInstance(
                        pGeometry, p.Hashcode, p.WorldTransform,
                        p.ObjectOrigin, p.InstanceScale );
                }
                gpPhysics->endBodyAddBatch();
            } );
    }
#endif
    SortImpostorCells( grid );
    grid.bBuilt = true;

#if defined( OTDU_SWITCH )
    if ( traceInstantiateNs >= 2000000ull ) {
        HitchTrace( "imp.instantiate", uint32_t( traceInstantiateNs / 100000 ) );
    }
    if ( tracePhysicsNs >= 2000000ull ) {
        HitchTrace( "imp.physics", uint32_t( tracePhysicsNs / 100000 ) );
    }
    if ( traceMaterialNs >= 2000000ull ) {
        HitchTrace( "imp.materials", uint32_t( traceMaterialNs / 100000 ) );
    }
    if ( traceFindDefNs >= 1000000ull ) {
        HitchTrace( "imp.finddef", uint32_t( traceFindDefNs / 100000 ) );
    }
    if ( traceDecodeNs >= 1000000ull ) {
        HitchTrace( "imp.decode", uint32_t( traceDecodeNs / 100000 ) );
    }
    SwDbg( "impostor grid %u: %u types, %u instances, finddef %.1f, decode "
           "%.1f, instantiate %.1f, materials %.1f, physics %.1f ms\n",
           gridIndex, traceNumTypes, traceNumInstances,
           traceFindDefNs / 1e6, traceDecodeNs / 1e6, traceInstantiateNs / 1e6,
           traceMaterialNs / 1e6, tracePhysicsNs / 1e6 );
#endif
}

class SectorInstanciationTimer {
public:
    enum eStage {
        SIS_Render = 0,
        SIS_Impostors,
        SIS_Network,
        SIS_WorldCollision,
        SIS_RoadCollision,
        SIS_RoadGround,
        SIS_Heightfield,
        SIS_Count
    };

    SectorInstanciationTimer() : lastTime( Clock_t::now() ) {}

    void endStage( const eStage stage ) {
#ifdef OTDU_DEVBUILD
        const Clock_t::time_point now = Clock_t::now();
        stagesMs[stage] +=
            std::chrono::duration<float, std::milli>( now - lastTime ).count();
        lastTime = now;
#endif
    }

    void report( const Sector &sector ) const {
#ifdef OTDU_DEVBUILD
        static constexpr float kMinReportedMs = 10.0f;
        float totalMs = 0.0f;
        for ( const float stageMs : stagesMs ) {
            totalMs += stageMs;
        }
        if ( totalMs < kMinReportedMs ) {
            return;
        }
        OTDU_LOG_INFO( "Sector %d-%d-%d-%d instanciated in %.1f ms (render "
                       "%.1f, impostors %.1f, network %.1f, world collision "
                       "%.1f, road collision %.1f, road ground %.1f, "
                       "heightfield %.1f)\n",
                       sector.installedArea.posX, sector.installedArea.posY,
                       sector.installedSector.posX, sector.installedSector.posY,
                       totalMs, stagesMs[SIS_Render], stagesMs[SIS_Impostors],
                       stagesMs[SIS_Network], stagesMs[SIS_WorldCollision],
                       stagesMs[SIS_RoadCollision], stagesMs[SIS_RoadGround],
                       stagesMs[SIS_Heightfield] );
#endif
    }

private:
    using Clock_t = std::chrono::steady_clock;

    Clock_t::time_point lastTime;
    float stagesMs[SIS_Count] = {};
};

void SectorBank::loadContent() {
    gpTestDriveInstance->pushResourceToStream( this );
}

void SectorBank::instanciate() {
    // FUN_009a6d50
    if ( pOwner != nullptr ) {
        ScopedHitchTrace traceInstanciate( "bank.instanciate", 5.0 );
        SectorInstanciationTimer timer;

        SectorGeometry &geometry = pOwner->geometry;
        geometry.num2DB = 0;

        bool bHas3DD = false;
        bool bHas3DG = false;
        bool bHas2DM = false;

        const int32_t numEntries = bank.getNumElements();

        {
            ScopedHitchTrace traceEntries( "bank.entries", 5.0 );
            for ( int32_t i = 0; i < numEntries; i++ ) {
                ParsedBankEntry entry;
                if ( bank.getEntry( i, entry ) != 0 ) {
                    break;
                }

                if ( entry.Type == kSectorAmbianceZones ) {
                    if ( gpAmbiance != nullptr ) {
                        gpAmbiance->registerSectorEmitters( entry.pData,
                                                            pOwner );
                    }
                    continue;
                }

                if ( entry.Type != kSectorTerrainGroup ) {
                    continue;
                }

                switch ( entry.SubType ) {
                case AT_3DD: // terrain
                    bHas3DD = geometry.render3DD.initialize( entry.pData );
                    break;
                case AT_3DG:
                    bHas3DG = geometry.render3DG.initialize( entry.pData );
                    break;
                case AT_2DM: // materials
                    bHas2DM = geometry.render2DM.initialize( entry.pData );
                    break;
                case AT_2DB: // bitmaps
                    if ( geometry.num2DB < SectorGeometry::kMaxNum2DB ) {
                        auto &slot = geometry.set2DB[geometry.num2DB];
                        slot.pResourceMemory = entry.pData;
                        if ( slot.Resource.initialize( entry.pData ) ) {
                            geometry.num2DB++;
                        }
                    }
                    break;
                default:
                    break;
                }
            }
        }

        if ( bHas3DG ) {
            geometry.collection.register3DG( &geometry.render3DG );
        }
        if ( bHas3DD ) {
            pOwner->heightmap.buildRenderDescriptor();
            geometry.collection.register3DD( &geometry.render3DD );
            if ( bHas2DM ) {
                geometry.render3DD.bindMaterialsBank( &geometry.render2DM );
                for ( uint32_t b = 0; b < geometry.num2DB; b++ ) {
                    geometry.render2DM.bindBitmapReference(
                        &geometry.set2DB[b].Resource );
                }
                if ( geometry.pGroundBitmapCollection != nullptr ) {
                    geometry.pGroundBitmapCollection->bindBitmapReferences(
                        &geometry.render2DM );
                }

                SetupTerrainMaterial(
                    geometry.render2DM.getMaterialAtIndex( 0 ),
                    pOwner->heightmap, eTerrainTier::TT_Sector,
                    [&]( uint64_t hashcode ) -> Render2DB * {
                        for ( uint32_t b = 0; b < geometry.num2DB; b++ ) {
                            if ( geometry.set2DB[b]
                                     .Resource.getBitmapHashcode() ==
                                 hashcode ) {
                                return &geometry.set2DB[b].Resource;
                            }
                        }
                        return nullptr;
                    } );
            }

            const float offsetX = (float)pOwner->offsetX;
            const float offsetZ = (float)pOwner->offsetY;
            ScopedHitchTrace traceInstances( "bank.instances", 5.0 );
            for ( uint32_t i = 0;; i++ ) {
                RenderFile::Section *pInstSection =
                    geometry.render3DD.getInstanceEntry( i );
                if ( pInstSection == nullptr ) {
                    break;
                }

                uint64_t hashcode =
                    geometry.render3DD.findInstanceHashcode( pInstSection );
                Instance *pInstance = geometry.collection.instantiate(
                    (InstanceEntry *)( pInstSection + 1 ), hashcode );
                if ( pInstance != nullptr ) {
                    uint32_t objMagic = 0;
                    if ( pInstance->getNumLODs() > 0 &&
                         pInstance->getLOD( 0 ).pHashcode != nullptr ) {
                        uint32_t *pObj = (uint32_t *)pInstance->getLOD( 0 )
                                             .pHashcode->pEntry;
                        if ( pObj != nullptr ) {
                            objMagic = *pObj;
                        }
                    }
                    Matrix4x4f_t m;
                    const bool bIsHeightmap = ( objMagic == kHeightmapMagic );
                    if ( bIsHeightmap ) {
                        const SectorHeightmap &hm = pOwner->heightmap;
                        const float quadScale = hm.getQuadScale();
                        m = Matrix4x4f_t::Identity();
                        m.row( 0 ) *= quadScale;
                        m.row( 2 ) *= quadScale;
                        m( 3, 0 ) = hm.worldOriginX;
                        m( 3, 2 ) = hm.worldOriginZ;
                    } else {
                        // Props keep their disk InstanceEntry placement,
                        // shifted to the sector's absolute world origin.
                        m = pInstance->getModelMatrix();
                        m( 3, 0 ) += offsetX;
                        m( 3, 2 ) += offsetZ;
                    }
                    pInstance->setModelMatrix( m );

                    const Eigen::Vector4f absPos( m( 3, 0 ), m( 3, 1 ),
                                                  m( 3, 2 ), 1.0f );
                    if ( bIsHeightmap ) {
                        pInstance->calculateBiggestScale();
                        geometry.pHeightmapInstance = pInstance;
                        geometry.heightmapAbsPos = absPos;
                        pInstance->setHeightmapTileMask(
                            geometry.heightmapTileMask.data() );
                        pInstance->setHeightmapLODCache(
                            geometry.heightmapLODCache.data() );
                        pInstance->setHeightmapWorkGrid(
                            geometry.heightmapWorkGrid.data() );
                        pInstance->setHeightmapLODCoef( 6.0e-6f );
                        geometry.instanciateHeightmapEnvInstances(
                            (InstanceEntry *)( pInstSection + 1 ), hashcode,
                            eTerrainTier::TT_Sector );
                    } else {
                        geometry.renderInstances.push_back( pInstance );
                        geometry.renderInstanceAbsPos.push_back( absPos );
                    }
                }
            }

            const Eigen::Vector4f streamOrigin =
                gpWorldStreaming->isEnabled() ? gpWorldStreaming->getPosition()
                                              : Eigen::Vector4f::Zero();
            geometry.rebaseRenderInstances( streamOrigin );
            geometry.rebaseHeightmapInstance( streamOrigin );
        }

        timer.endStage( SectorInstanciationTimer::SIS_Render );

        // Instanciate the sector's prop instances from its PMI resources
        uint32_t pmiSize = 0;
        void *pPMI = getFirstEntry( static_cast<eAssetGroup>( 5 ),
                                    static_cast<eAssetType>( 0xe ), &pmiSize );
        if ( pPMI != nullptr ) {
            ScopedHitchTrace tracePmi( "bank.pmi", 2.0 );
            InstanciatePMI( geometry, pPMI, pmiSize,
                            static_cast<float>( pOwner->offsetX ),
                            static_cast<float>( pOwner->offsetY ) );
        }

        uint32_t objectsPMISize = 0;
        void *pObjectsPMI =
            getFirstEntry( static_cast<eAssetGroup>( 5 ),
                           static_cast<eAssetType>( 0xd ), &objectsPMISize );
        {
            ScopedHitchTrace traceCourt( "bank.courtlife", 2.0 );
            InstanciateCourtLifeSets( geometry, pObjectsPMI, objectsPMISize,
                                      static_cast<float>( pOwner->offsetX ),
                                      static_cast<float>( pOwner->offsetY ) );
        }

        // Build the impostor billboard render set.
        {
        ScopedHitchTrace traceImpostors( "bank.impostors", 5.0 );
        {
            ScopedHitchTrace traceRenderSet( "imp.renderset", 2.0 );
            BuildImpostorRenderSet( bank, geometry );
        }
        if ( geometry.impostorRenderSet.bValid ) {
            // Grid origin = sector world corner expressed in the streaming
            // floating-origin frame (worldCorner - streamPosition)
            const Eigen::Vector4f streamPos =
                gpWorldStreaming->isEnabled() ? gpWorldStreaming->getPosition()
                                              : Eigen::Vector4f::Zero();
            const Eigen::Vector4f worldCorner(
                static_cast<float>( pOwner->offsetX ), 0.0f,
                static_cast<float>( pOwner->offsetY ), 0.0f );
            const Eigen::Vector4f gridOrigin = worldCorner - streamPos;
            geometry.impostorUVAbsOrigin = worldCorner;

            uint32_t impSize = 0;
            void *pImpostorPMI =
                getFirstEntry( static_cast<eAssetGroup>( 5 ),
                               static_cast<eAssetType>( 10 ), &impSize );
            {
                ScopedHitchTrace traceGrids( "imp.grids", 2.0 );
                BuildImpostorGrid( geometry, pOwner, 0, pImpostorPMI, impSize,
                                   gridOrigin, streamPos );

                impSize = 0;
                void *pDynamicPMI =
                    getFirstEntry( static_cast<eAssetGroup>( 5 ),
                                   static_cast<eAssetType>( 0xd ), &impSize );
                BuildImpostorGrid( geometry, pOwner, 1, pDynamicPMI, impSize,
                                   gridOrigin, streamPos );
            }

            {
                ScopedHitchTrace traceObjects( "imp.objects", 2.0 );
                geometry.instanciateObjectNodes(
                    static_cast<float>( pOwner->offsetX ),
                    static_cast<float>( pOwner->offsetY ), streamPos );

                geometry.patchObjectsGroupMaterials( worldCorner, streamPos );
            }
        }
        }

        timer.endStage( SectorInstanciationTimer::SIS_Impostors );

        timer.endStage( SectorInstanciationTimer::SIS_Impostors );

        uint32_t roadSize = 0;
        void *pRoadType4 =
            getFirstEntry( static_cast<eAssetGroup>( 5 ),
                           static_cast<eAssetType>( 4 ), &roadSize );
        geometry.pRoadType4Stream = pRoadType4;
        if ( pRoadType4 != nullptr ) {
            geometry.registerRoadType4( pRoadType4, roadSize, nullptr,
                                        nullptr );
        }

        roadSize = 0;
        void *pRoadType1b =
            getFirstEntry( static_cast<eAssetGroup>( 5 ),
                           static_cast<eAssetType>( 0x1b ), &roadSize );
        geometry.pRoadType1bStream = pRoadType1b;
        if ( pRoadType1b != nullptr ) {
            geometry.registerRoadType1b( pRoadType1b, roadSize, nullptr,
                                         nullptr );
        }

        roadSize = 0;
        void *pRoadNetwork =
            getFirstEntry( static_cast<eAssetGroup>( 5 ),
                           static_cast<eAssetType>( 5 ), &roadSize );
        geometry.pRoadNetworkStream = pRoadNetwork;
        if ( pRoadNetwork != nullptr ) {
            geometry.registerRoadNetwork( pRoadNetwork, roadSize );
        }

        {
            ScopedHitchTrace traceRoadBlock( "bank.roadblock", 2.0 );
            geometry.registerRoadBlock( pOwner );
        }

        uint32_t electricalSize = 0;
        void *pElectricalStream =
            getFirstEntry( static_cast<eAssetGroup>( 5 ),
                           static_cast<eAssetType>( 0x15 ), &electricalSize );
        geometry.pElectricalStream = pElectricalStream;
        if ( pElectricalStream != nullptr && electricalSize != 0 &&
             gpMngElectricalNetwork != nullptr ) {
            geometry.electricalNetworkSlot =
                gpMngElectricalNetwork->registerNetwork( pOwner,
                                                         pElectricalStream );
        }

        if ( gpMngOcean != nullptr ) {
            ScopedHitchTrace traceOcean( "bank.ocean", 2.0 );
            gpMngOcean->setupSectorWaterMaterials( &geometry.render2DM, true );
            geometry.render3DD.bindMaterialsBank( &geometry.render2DM );

            if ( geometry.impostorRenderSet.bValid ) {
                gpMngOcean->setupSectorWaterMaterials(
                    &geometry.impostorRenderSet.render2DM, true );
                geometry.impostorRenderSet.render3DD.bindMaterialsBank(
                    &geometry.impostorRenderSet.render2DM );
            }
        }

        if ( gpRoadPatch != nullptr ) {
            ScopedHitchTrace traceRoadPatch( "bank.roadpatch", 2.0 );
            uint32_t rpSize = 0;
            void *pPatch =
                getFirstEntry( static_cast<eAssetGroup>( 5 ),
                               static_cast<eAssetType>( 0x19 ), &rpSize );
            if ( pPatch != nullptr ) {
                gpRoadPatch->installSectorPatch( pOwner, pPatch );
            }

            rpSize = 0;
            void *pPlacement =
                getFirstEntry( static_cast<eAssetGroup>( 5 ),
                               static_cast<eAssetType>( 0x18 ), &rpSize );
            if ( pPlacement != nullptr ) {
                gpRoadPatch->installSectorProps( pOwner, pPlacement );
            }
        }

        // The placed particle-emitter detail shares the same .PMI placement
        // resource; it activates GSParticles systems for its own entries.
        if ( gpParticlesDetail != nullptr ) {
            uint32_t placementSize = 0;
            void *pPlacement = getFirstEntry( static_cast<eAssetGroup>( 5 ),
                                              static_cast<eAssetType>( 0x18 ),
                                              &placementSize );

            if ( pPlacement != nullptr ) {
                gpParticlesDetail->installSector( pOwner, pPlacement );
            }
        }

        if ( gpScenaric != nullptr && gpWorld != nullptr &&
             gpWorld->getStreamingManager() != nullptr ) {
            ScopedHitchTrace traceSpots( "bank.spots", 2.0 );
            gpScenaric->getSpotList().installSectorSpots(
                pOwner, &gpWorld->getStreamingManager()->getLevel().spotsBank );
        }

        // Mark the sector as loaded (the original sets this from the async
        // geometry callback); computeGroundColor gates on state == 1.
        pOwner->state = 1;
        timer.endStage( SectorInstanciationTimer::SIS_Network );

        if ( gpPhysics != nullptr ) {
            ScopedHitchTrace tracePhysics( "bank.physics", 5.0 );
            uint32_t shkSize = 0;
            void *pSHK = getFirstEntry( static_cast<eAssetGroup>( 5 ),
                                        AT_PhysicsBinary, &shkSize );
            uint32_t roadSize = 0;
            void *pRoadSHK =
                getFirstEntry( static_cast<eAssetGroup>( 5 ),
                               static_cast<eAssetType>( 27 ), &roadSize );

            const float areaX = pOwner->heightmap.getAreaOriginX();
            const float areaZ = pOwner->heightmap.getAreaOriginZ();

            // .rd (5,5) = SR20 road-corridor physics ground.
            uint32_t rdSize = 0;
            void *pRD = getFirstEntry( static_cast<eAssetGroup>( 5 ),
                                       static_cast<eAssetType>( 5 ), &rdSize );

            const float *pHeights = nullptr;
            int32_t stride = 0;
            float quadSize = 0.0f;
            const float *pTileErrors = nullptr;
            int32_t numTileX = 0;
            int32_t numTileZ = 0;
            bool bHasHeightfield = false;
            if ( geometry.pHeightmapInstance != nullptr ) {
                bHasHeightfield = GetHeightmapSampleGrid(
                    geometry.pHeightmapInstance, &pHeights, &stride, &quadSize,
                    &pTileErrors, &numTileX, &numTileZ );
            }
            timer.endStage( SectorInstanciationTimer::SIS_RoadGround );

#if defined( OTDU_SWITCH )
            // OTDU_ADDITION: instanciate() runs on the background
            // InstanciationWorker thread. Its Jolt work (collision bodies,
            // road ground mesh, heightfield) used to take the physics mutex
            // from that thread and stall the main-thread physics step. Post
            // it to the physics service instead; it runs on the main thread
            // inside the next physicsStep where the mutex is already owned.
            Sector *pSector = pOwner;
            void *pCollisionShk = pSHK;
            uint32_t collisionShkSize = shkSize;
            void *pCollisionRoadShk = pRoadSHK;
            uint32_t collisionRoadShkSize = roadSize;
            void *pRoadGround = pRD;
            uint32_t roadGroundSize = rdSize;
            const void *pHeightKey = geometry.pHeightmapInstance;
            const float heightOriginX = pOwner->heightmap.worldOriginX;
            const float heightOriginZ = pOwner->heightmap.worldOriginZ;

            const uint64_t cellKey = GSPhysics::makeSectorCellKey(
                pOwner->installedArea.posX, pOwner->installedArea.posY,
                pOwner->installedSector.posX, pOwner->installedSector.posY );

            // Prebuild the Jolt HeightFieldShape off the main thread (a
            // ~43 ms pure-CPU cost); the main thread only creates the body.
            if ( bHasHeightfield ) {
                gpPhysics->buildHeightfieldShape(
                    cellKey, pHeights, stride, quadSize, heightOriginX,
                    heightOriginZ, pTileErrors, numTileX, numTileZ );
            }

            gpPhysics->postToPhysicsTick(
                [pSector, pCollisionShk, collisionShkSize, pCollisionRoadShk,
                 collisionRoadShkSize, pRoadGround, roadGroundSize, pHeightKey,
                 pHeights, stride, quadSize, heightOriginX, heightOriginZ,
                 pTileErrors, numTileX, numTileZ, areaX, areaZ,
                 bHasHeightfield, cellKey]() {
                    // The worker already returned (markAsInstanciated below)
                    // so the sector may have been reset meanwhile (state 0).
                    if ( pSector == nullptr || pSector->state != 1 ) {
                        return;
                    }
                    if ( pCollisionShk != nullptr &&
                         !gpPhysics->tryAddPrebuiltSectorCollision(
                             cellKey, pSector, areaX, areaZ,
                             /*bRoadBlob*/ false ) ) {
                        ScopedHitchTrace traceShk( "bank.physics.shk", 2.0 );
                        gpPhysics->addSectorCollision(
                            pSector, pCollisionShk, collisionShkSize, areaX,
                            areaZ, /*bRoadBlob*/ false );
                    }
                    if ( pCollisionRoadShk != nullptr &&
                         !gpPhysics->tryAddPrebuiltSectorCollision(
                             cellKey, pSector, areaX, areaZ,
                             /*bRoadBlob*/ true ) ) {
                        ScopedHitchTrace traceRoadShk( "bank.physics.roadshk",
                                                       2.0 );
                        gpPhysics->addSectorCollision(
                            pSector, pCollisionRoadShk, collisionRoadShkSize,
                            areaX, areaZ, /*bRoadBlob*/ true );
                    }
                    if ( pRoadGround != nullptr ) {
                        ScopedHitchTrace traceRd( "bank.physics.rd", 2.0 );
                        gpPhysics->addSectorRoadGround( pSector, pRoadGround,
                                                        roadGroundSize,
                                                        cellKey );
                    }
                    if ( bHasHeightfield ) {
                        ScopedHitchTrace traceHf( "bank.physics.hf", 2.0 );
                        if ( !gpPhysics->tryTakeHeightfieldShape(
                                 cellKey, pHeightKey, heightOriginX,
                                 heightOriginZ ) ) {
                            gpPhysics->addHeightfield(
                                pHeightKey, pHeights, stride, quadSize,
                                heightOriginX, heightOriginZ, pTileErrors,
                                numTileX, numTileZ );
                        }
                    }
                } );
#else
            if ( pSHK != nullptr ) {
                // .shk = world objects (buildings/walls/posts).
                gpPhysics->addSectorCollision( pOwner, pSHK, shkSize, areaX,
                                               areaZ, /*bRoadBlob*/ false );
            }
            timer.endStage( SectorInstanciationTimer::SIS_WorldCollision );

            // -R.shk = road collision
            if ( pRoadSHK != nullptr ) {
                gpPhysics->addSectorCollision( pOwner, pRoadSHK, roadSize,
                                               areaX, areaZ,
                                               /*bRoadBlob*/ true );
            }
            timer.endStage( SectorInstanciationTimer::SIS_RoadCollision );

            // .rd (5,5) = SR20 road-corridor physics ground.
            uint32_t rdSize = 0;
            void *pRD = getFirstEntry( static_cast<eAssetGroup>( 5 ),
                                       static_cast<eAssetType>( 5 ), &rdSize );
            if ( pRD != nullptr ) {
                gpPhysics->addSectorRoadGround( pOwner, pRD, rdSize );
            }
            timer.endStage( SectorInstanciationTimer::SIS_RoadGround );

            if ( geometry.pHeightmapInstance != nullptr ) {
                const float *pHeights = nullptr;
                int32_t stride = 0;
                float quadSize = 0.0f;
                const float *pTileErrors = nullptr;
                int32_t numTileX = 0;
                int32_t numTileZ = 0;
                if ( GetHeightmapSampleGrid(
                         geometry.pHeightmapInstance, &pHeights, &stride,
                         &quadSize, &pTileErrors, &numTileX, &numTileZ ) ) {
                    gpPhysics->addHeightfield(
                        geometry.pHeightmapInstance, pHeights, stride, quadSize,
                        pOwner->heightmap.worldOriginX,
                        pOwner->heightmap.worldOriginZ, pTileErrors, numTileX,
                        numTileZ );
                }
            }
            timer.endStage( SectorInstanciationTimer::SIS_Heightfield );
#endif
        }
        timer.report( *pOwner );
    }

    markAsInstanciated();
}

SectorHeightmap::SectorHeightmap()
    : name( "NoName" ),
      areaOffsetX( 0 ),
      areaOffsetY( 0 ),
      sectorOffsetX( 0 ),
      sectorOffsetY( 0 ),
      quadSize( 0.0f ),
      flags( 0 ) {}

void SectorHeightmap::configure( const char *pName,
                                 int32_t param2,
                                 int32_t param3,
                                 int32_t param4,
                                 int32_t param5,
                                 float param6,
                                 int32_t param7 ) {
    // FUN_00701340
    if ( strlen( pName ) < sizeof( name ) ) {
        strcpy( name, pName );
    } else {
        strcpy( name, "NoName" );
    }
    areaOffsetX = param2;
    areaOffsetY = param3;
    sectorOffsetX = param4;
    sectorOffsetY = param5;
    quadSize = param6;
    flags = param7;
}

void SectorHeightmap::buildRenderDescriptor() {
    // FUN_00703410
    worldOriginX = static_cast<float>( sectorOffsetX );
    worldOriginZ = static_cast<float>( sectorOffsetY );
    worldExtent = quadSize * 256.0f;
    tileSize = worldExtent * 0.0625f;
    halfTileSize = tileSize * 0.5f;
}

Area::Area() : pStreamingPool( nullptr ), state( 0 ), coords{ -1, -1 } {
    bank.pOwner = this;
    pStreamingPool = TestDrive::AllocAligned( kAreaPoolSize, 0x10 );
}

Area::~Area() {
    if ( pStreamingPool != nullptr ) {
        TestDrive::FreeAligned( pStreamingPool );
        pStreamingPool = nullptr;
    }
}

void Area::reset() {
    // FUN_00709200
    geometry.reset();
    {
        ScopedHitchTrace traceUnload( "sector.bankunload", 2.0 );
        bank.unload();
    }

    state = 0;
    coords = { -1, -1 };
}

bool AreaGrid::resolveAreaNeighbour( eCardinalDirection direction,
                                     const GridPos2D &areaCell,
                                     GridPos2D &outArea ) const {
    // FUN_00706c00
    const int32_t na = (int32_t)numAreas;
    const int32_t nsa = (int32_t)numSubAreas;
    const int32_t ax = areaCell.posX;
    const int32_t ay = areaCell.posY;

    switch ( direction ) {
    case CD_East:
        if ( ax + 1 < na ) {
            outArea = { ax + 1, ay };
            return true;
        }
        break;
    case CD_West:
        if ( ax - 1 >= 0 ) {
            outArea = { ax - 1, ay };
            return true;
        }
        break;
    case CD_North:
        if ( ay + 1 < nsa ) {
            outArea = { ax, ay + 1 };
            return true;
        }
        break;
    case CD_South:
        if ( ay - 1 >= 0 ) {
            outArea = { ax, ay - 1 };
            return true;
        }
        break;
    case CD_NorthEast:
        if ( ay - 1 >= 0 && ax + 1 < na ) {
            outArea = { ax + 1, ay - 1 };
            return true;
        }
        break;
    case CD_NorthWest:
        if ( ay - 1 >= 0 && ax - 1 >= 0 ) {
            outArea = { ax - 1, ay - 1 };
            return true;
        }
        break;
    case CD_SouthEast:
        if ( ay + 1 < nsa && ax + 1 < na ) {
            outArea = { ax + 1, ay + 1 };
            return true;
        }
        break;
    case CD_SouthWest:
        if ( ay + 1 < nsa && ax - 1 >= 0 ) {
            outArea = { ax - 1, ay + 1 };
            return true;
        }
        break;
    default: // CD_None — no neighbour case
        return false;
    }

    // Valid direction but off the area grid edge.
    outArea = { -1, -1 };
    return true;
}

bool AreaGrid::computeAreaCell( const Eigen::Vector4f &worldPos,
                                GridPos2D &outArea ) const {
    // FUN_00706e70
    outArea.posX = static_cast<int32_t>(
        worldPos.x() /
        static_cast<float>( (int32_t)pSectorManager->numSectors * kCellSize ) );
    outArea.posY = static_cast<int32_t>(
        worldPos.z() /
        static_cast<float>( (int32_t)pSectorManager->numSubSectors *
                            kCellSize ) );

    return outArea.posX >= 0 && outArea.posX < (int32_t)numAreas &&
           outArea.posY >= 0 && outArea.posY < (int32_t)numSubAreas;
}

// Resolves the neighbour cell of (areaCell, sectorCell) in a
// cardinal direction across the staggered grid (handling area-edge
// wrapping). Returns false (and {-1,-1} outputs) when the neighbour falls
// off the world.
bool SectorManager::resolveNeighbour( eCardinalDirection direction,
                                      const GridPos2D &areaCell,
                                      const GridPos2D &sectorCell,
                                      GridPos2D &outArea,
                                      GridPos2D &outSector ) const {
    // FUN_00704520
    const int32_t ns = (int32_t)numSectors;
    const int32_t nss = (int32_t)numSubSectors;
    const int32_t na = (int32_t)pAreaGrid->numAreas;
    const int32_t nsa = (int32_t)pAreaGrid->numSubAreas;
    const int32_t ax = areaCell.posX;
    const int32_t ay = areaCell.posY;
    const int32_t sx = sectorCell.posX;
    const int32_t sy = sectorCell.posY;

    // Odd sub-sector rows are staggered half a cell along +X. (sy >= 0
    // on-grid, so a plain parity test matches the original's signed-aware
    // bit check.)
    const bool evenRow = ( sy & 1 ) == 0;

    // The diagonals split into an east/west X component (column + area
    // wrap, staggered by row parity) and a north/south Y component (row +
    // area wrap).
    int32_t nx = 0;
    int32_t nax = 0;
    bool xOk = true;

    auto eastColumn = [&]() {
        if ( evenRow ) {
            nx = sx;
            nax = ax;
        } else if ( sx + 1 != ns ) {
            nx = sx + 1;
            nax = ax;
        } else if ( ax + 1 < na ) {
            nx = 0;
            nax = ax + 1;
        } else {
            xOk = false;
        }
    };
    auto westColumn = [&]() {
        if ( !evenRow ) {
            nx = sx;
            nax = ax;
        } else if ( sx - 1 >= 0 ) {
            nx = sx - 1;
            nax = ax;
        } else if ( ax - 1 >= 0 ) {
            nx = ns - 1;
            nax = ax - 1;
        } else {
            xOk = false;
        }
    };
    auto northRow = [&]() -> bool {
        if ( sy - 1 >= 0 ) {
            outArea = { nax, ay };
            outSector = { nx, sy - 1 };
            return true;
        }
        if ( ay - 1 >= 0 ) {
            outArea = { nax, ay - 1 };
            outSector = { nx, nss - 1 };
            return true;
        }
        return false;
    };
    auto southRow = [&]() -> bool {
        if ( sy + 1 < nss ) {
            outArea = { nax, ay };
            outSector = { nx, sy + 1 };
            return true;
        }
        if ( ay + 1 < nsa ) {
            outArea = { nax, ay + 1 };
            outSector = { nx, 0 };
            return true;
        }
        return false;
    };

    switch ( direction ) {
    case CD_East:
        if ( sx + 1 < ns ) {
            outArea = { ax, ay };
            outSector = { sx + 1, sy };
            return true;
        }
        if ( ax + 1 < na ) {
            outArea = { ax + 1, ay };
            outSector = { 0, sy };
            return true;
        }
        break;
    case CD_West:
        if ( sx - 1 >= 0 ) {
            outArea = { ax, ay };
            outSector = { sx - 1, sy };
            return true;
        }
        if ( ax - 1 >= 0 ) {
            outArea = { ax - 1, ay };
            outSector = { ns - 1, sy };
            return true;
        }
        break;
    case CD_NorthEast:
        eastColumn();
        if ( xOk && northRow() ) {
            return true;
        }
        break;
    case CD_NorthWest:
        westColumn();
        if ( xOk && northRow() ) {
            return true;
        }
        break;
    case CD_SouthEast:
        eastColumn();
        if ( xOk && southRow() ) {
            return true;
        }
        break;
    case CD_SouthWest:
        westColumn();
        if ( xOk && southRow() ) {
            return true;
        }
        break;
    default: // CD_North / CD_South / CD_None — no neighbour
        break;
    }

    outArea = { -1, -1 };
    outSector = { -1, -1 };
    return false;
}

bool SectorManager::computeCell( const Eigen::Vector4f &worldPos,
                                 GridPos2D &outSector,
                                 GridPos2D &outArea ) const {
    // FUN_00704ab0
    if ( !pAreaGrid->computeAreaCell( worldPos, outArea ) ) {
        return false;
    }

    // Sub-sector row inside the area (cell of kCellSize along Z).
    outSector.posY = static_cast<int32_t>(
        ( worldPos.z() - static_cast<float>( (int32_t)numSubSectors *
                                             outArea.posY * kCellSize ) ) *
        kInvCellSize );

    // Odd rows are staggered by half a cell along X. (outSector.posY is
    // always
    // >= 0 on the valid path, so a plain parity test matches the original's
    // signed-aware bit check.)
    if ( ( outSector.posY & 1 ) == 0 ) {
        outSector.posX = static_cast<int32_t>(
            ( worldPos.x() - static_cast<float>( (int32_t)numSectors *
                                                 outArea.posX * kCellSize ) ) *
            kInvCellSize );
    } else {
        float localX = ( ( worldPos.x() - kHalfCell ) -
                         static_cast<float>( (int32_t)numSectors *
                                             outArea.posX * kCellSize ) ) *
                       kInvCellSize;
        if ( localX < 0.0f ) {
            outArea.posX -= 1;
            if ( outArea.posX < 0 ) {
                return false;
            }
        }
        outSector.posX = static_cast<int32_t>(
            ( ( worldPos.x() - kHalfCell ) -
              static_cast<float>( (int32_t)numSectors * outArea.posX *
                                  kCellSize ) ) *
            kInvCellSize );
    }

    return outSector.posX >= 0 && outSector.posX < (int32_t)numSectors &&
           outSector.posY >= 0 && outSector.posY < (int32_t)numSubSectors;
}

static inline bool SectorContainsPosition( const SectorManager &sectorManager,
                                           const Sector &sector,
                                           const Eigen::Vector4f &worldPos ) {
    // FUN_00704890
    const float z = (float)( ( sector.installedArea.posY *
                                   (int32_t)sectorManager.numSubSectors +
                               sector.installedSector.posY ) *
                             kCellSize );

    int32_t worldX =
        ( (int32_t)sectorManager.numSectors * sector.installedArea.posX +
          sector.installedSector.posX ) *
        kCellSize;
    if ( sector.installedSector.posY & 1 ) {
        worldX += kCellSize / 2;
    }
    const float x = (float)worldX;

    const float kSectorSize = 768.0f; // DAT_00f416e4
    return x <= worldPos.x() && worldPos.x() <= x + kSectorSize &&
           z <= worldPos.z() && worldPos.z() <= z + kSectorSize;
}

Sector *SectorManager::getSectorAtPosition( const Eigen::Vector4f &worldPos ) {
    // FUN_00704a60
    for ( uint32_t i = 0; i < kNumSectors; i++ ) {
        if ( SectorContainsPosition( *this, sectors[i], worldPos ) ) {
            return &sectors[i];
        }
    }
    return nullptr;
}

bool SectorManager::sectorContainsPosition(
    const Sector &sector, const Eigen::Vector4f &worldPos ) const {
    // FUN_00704890
    return SectorContainsPosition( *this, sector, worldPos );
}

Sector::Sector() : StreamingCallback() {
    // FUN_007059d0
    bank.pOwner = this;

    usedMagic = 0x64657375; // 'used'
    freeMagic = 0x65657266; // 'free'

    pStreamingPool = TestDrive::AllocAligned( kSectorPoolSize, 0x10 );
}

Sector::~Sector() {
    if ( pStreamingPool != nullptr ) {
        TestDrive::FreeAligned( pStreamingPool );
        pStreamingPool = nullptr;
    }
}

SectorListener::~SectorListener() {
    // FUN_00414350
    if ( pListenedSector != nullptr ) {
        detachFromSector();
    }
}

void SectorListener::attachToSector( Sector *pSector ) {
    // FUN_00705780
    if ( pSector == nullptr || pListenedSector == pSector ) {
        return;
    }
    if ( pListenedSector != nullptr ) {
        detachFromSector();
    }

    pNextListener = pSector->pListenerHead;
    if ( pSector->pListenerHead != nullptr ) {
        pSector->pListenerHead->pPrevListener = this;
    }
    pSector->pListenerHead = this;
    pListenedSector = pSector;
}

void SectorListener::detachFromSector() {
    // FUN_00705730
    if ( pListenedSector == nullptr ) {
        return;
    }

    if ( pPrevListener == nullptr ) {
        pListenedSector->pListenerHead = pNextListener;
    } else {
        pPrevListener->pNextListener = pNextListener;
    }
    if ( pNextListener != nullptr ) {
        pNextListener->pPrevListener = pPrevListener;
    }

    pListenedSector = nullptr;
    pPrevListener = nullptr;
    pNextListener = nullptr;
}

void Sector::reset() {
    // FUN_00705cb0
    if ( gpMngTallGrass != nullptr ) {
        ScopedHitchTrace traceGrass( "sector.tallgrass", 2.0 );
        gpMngTallGrass->uninstallSector( this );
    }

    for ( SectorListener *pListener = pListenerHead; pListener != nullptr; ) {
        SectorListener *pNext = pListener->pNextListener;
        pListener->onSectorReset();
        pListener = pNext;
    }

    if ( gpAmbiance != nullptr ) {
        gpAmbiance->unregisterSectorEmitters( this );
    }

    if ( geometry.electricalNetworkSlot != -1 ) {
        if ( gpMngElectricalNetwork != nullptr ) {
            gpMngElectricalNetwork->releaseNetwork(
                geometry.electricalNetworkSlot );
        }
        geometry.electricalNetworkSlot = -1;
    }

    if ( geometry.pRenderNode != nullptr ) {
        geometry.collection.uninstantiate( geometry.pRenderNode );
        geometry.pRenderNode = nullptr;
    }
    {
        ScopedHitchTrace traceInstances( "sector.instances", 2.0 );
        for ( Instance *pInstance : geometry.renderInstances ) {
            geometry.collection.uninstantiate( pInstance );
        }
        geometry.renderInstances.clear();
        geometry.renderInstanceAbsPos.clear();
    }

    if ( gpPhysics != nullptr ) {
        ScopedHitchTrace tracePhys( "sector.physics", 2.0 );
        gpPhysics->removeSectorCollision( this );
        gpPhysics->removeSceneryInstances( &geometry );
    }

    geometry.releaseHeightmapEnvInstances();
    // Holds raw Instance pointers into the impostor grids, which are
    // uninstantiated below.
    geometry.envImpostorInstances.clear();

    if ( geometry.pHeightmapInstance != nullptr ) {
        if ( gpPhysics != nullptr ) {
            gpPhysics->removeHeightfield( geometry.pHeightmapInstance );
        }
        geometry.collection.uninstantiate( geometry.pHeightmapInstance );
        geometry.pHeightmapInstance = nullptr;
    }

    StreamingManager::RemoveAllWooshForSector( geometry );

    for ( ImpostorGrid &grid : geometry.impostorGrids ) {
        for ( MassInstanceImpostor &mi : grid.instances ) {
            if ( mi.pInstance != nullptr ) {
                geometry.impostorRenderSet.collection.uninstantiate(
                    mi.pInstance );
            }
        }
        grid.reset();
    }

    if ( gpWorld != nullptr && gpWorld->getStreamingManager() != nullptr ) {
        gpWorld->getStreamingManager()->spotStream.unloadSpotsForSector( this );
    }

    geometry.uninstanciateObjectNodes();
    geometry.mngActor.terminate();
    geometry.entityGrid.cells.clear();
    geometry.entityGrid.bValid = false;
    geometry.dynamicProps.reset();

    if ( pSpotBlob != nullptr ) {
        if ( gpScenaric != nullptr ) {
            gpScenaric->getSpotList().removeSectorSpots( pSpotBlob );
        }
        pSpotBlob = nullptr;
    }

    // Drop this sector's road-patch slot before its bank memory is freed (the
    // slot's ribbon items point directly into the bank resource).
    if ( gpRoadPatch != nullptr ) {
        gpRoadPatch->uninstallSector( this );
    }
    if ( gpParticlesDetail != nullptr ) {
        gpParticlesDetail->uninstallSector( this );
    }

    bank.unload();

    state = 0;
    installedArea = { -1, -1 };
    installedSector = { -1, -1 };
    pBoundArea = nullptr;
    bAreaBound = false;
    geometry.bHasRebasedOrigin = false;
}

bool Sector::onWorldStreamed( Eigen::Vector4f *param_1,
                              Eigen::Vector4f *param_2,
                              Eigen::Vector4f *param_3 ) {
    // FUN_00705bb0
    bool bGeometryShifted = true;
    geometry.rebaseRenderInstances( *param_3 );
    geometry.rebaseHeightmapInstance( *param_3 );
    geometry.rebaseObjectNodes( *param_3 );
    geometry.rebaseDetail2Materials( *param_3 );
    bool bImpostorShifted = true;
    geometry.shiftImpostors( *param_1, *param_3 );
    geometry.markRebased( *param_3 );

    return bGeometryShifted && bImpostorShifted;
}

bool Sector::intersectShadow( float radius,
                              const Eigen::Vector3f &target ) const {
    // FUN_0042ff80
    const Eigen::Vector4f shiftPos = gpWorldStreaming->isEnabled()
                                         ? gpWorldStreaming->getPosition()
                                         : Eigen::Vector4f::Zero();

    const float dx =
        ( ( (float)offsetX - shiftPos.x() ) + 384.0f ) - target.x();
    const float dz =
        ( ( (float)offsetY - shiftPos.z() ) + 384.0f ) - target.z();

    const float r = radius + 550.0f;
    return ( dz * dz + dx * dx ) <= ( r * r );
}

SectorManager::SectorManager( uint32_t numSectors, uint32_t numSubSectors )
    : numSubSectors( numSubSectors ),
      numSectors( numSectors ),
      pAreaGrid( nullptr ),
      bNeedStreamUpdate( true ),
      bDrawSector( false ),
      bStreamSector( true ),
      bField5( false ),
      field10( 0 ) {
    // FUN_0042f450
}

SectorManager::~SectorManager() {}