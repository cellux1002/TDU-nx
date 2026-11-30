#include "shared.h"
#include "mng_impostor.h"

#include "core/maths_helper.h"

#include "render/3dd.h"
#include "render/gs_render.h"
#include "render/instance.h"
#include "render/material.h"
#include "render/render_buckets.h"
#include "render/render_context.h"
#include "render/render_device.h"
#include "render/ed_render.h"
#include "render/render_scene.h"

#include "render/camera/camera_base.h"
#include "render/camera/gs_camera.h"

#include "world/weather/gs_weather.h"
#include "world/weather/weather_config.h"

#include <Eigen/EulerAngles>

MngImpostor *gpMngImpostor = nullptr;             // DAT_010e7f58
float gHideDistanceForUnitBSphere = 100.0f;       // DAT_00f998d4
MngImpostorSimple *gpMngImpostorSimple = nullptr; // DAT_010e7f5c

static constexpr float kSpriteAtlasFrameWidth = 0.0625f; // DAT_00f41acc (1/16)

// Resolves the render object (bounding sphere) bound to the instance's first
// LOD; the original dereferences the chain unguarded.
const RenderObject *GetImpostorRenderObject( Instance *pInstance ) {
    Render3DDHashEntry *pHashEntry = pInstance->getLOD( 0 ).pHashcode;
    if ( pHashEntry == nullptr ) {
        return nullptr;
    }
    RenderFile::Section *pObjectSection = pHashEntry->pEntry;
    if ( pObjectSection == nullptr ) {
        return nullptr;
    }
    return (const RenderObject *)( pObjectSection + 1 );
}

MngImpostor::MaterialBatches::MaterialBatches() {
    // FUN_0042ee80
    for ( LastIndex = 0; LastIndex < kMaxMaterials; LastIndex++ ) {
        pMaterialBatch[LastIndex].Used = 0;
        pMaterialBatch[LastIndex].UsedAlpha = 0;
        pMaterialBatch[LastIndex].pMaterialFar = nullptr;
    }
    LastIndex = 0;
}

void MngImpostor::MaterialBatches::reset() {
    // FUN_0042ec90
    for ( int32_t i = 0; i < LastIndex; i++ ) {
        pMaterialBatch[i].pMaterialFar = nullptr;
        pMaterialBatch[i].Used = 0;
        pMaterialBatch[i].UsedAlpha = 0;
    }
    LastIndex = 0;
}

void MngImpostor::addInstance( Instance *pInstance,
                               Material *pMaterial,
                               bool bFade ) {
    // FUN_0042ed10
    // Reuse an existing batch for this material if it still has room.
    for ( int32_t i = 0; i < MaterialBatches.LastIndex; i++ ) {
        MaterialBatch &batch = MaterialBatches.pMaterialBatch[i];
        if ( batch.pMaterial == pMaterial &&
             ( batch.Used != 0 || batch.UsedAlpha != 0 ) &&
             ( batch.Used + batch.UsedAlpha < kMaxInstancesPerMaterial ) ) {
            batch.pInstances[batch.Used + batch.UsedAlpha] = pInstance;
            if ( bFade ) {
                batch.UsedAlpha++;
            } else {
                batch.Used++;
            }
            return;
        }
    }

    if ( MaterialBatches.LastIndex >= kMaxMaterials ) {
        return;
    }

    MaterialBatch &batch =
        MaterialBatches.pMaterialBatch[MaterialBatches.LastIndex];
    batch.pInstances[batch.Used + batch.UsedAlpha] = pInstance;
    if ( bFade ) {
        batch.UsedAlpha++;
    } else {
        batch.Used++;
    }
    batch.pMaterial = pMaterial;
    if ( pMaterial != nullptr ) {
        // Build the alpha-blended copy used for the fade-out pass and stamp the
        // impostor render buckets on both materials.
        Material *pFar = pMaterial->copyTo( batch.pBufferMaterialFar, 0 );
        batch.pMaterialFar = pFar;
        if ( pFar != nullptr ) {
            pFar->SrcBlend = eBlendMode::BM_SrcAlpha;
            pFar->DstBlend = eBlendMode::BM_InvSrcAlpha;
            pFar->BlendOP = eBlendOP::BO_Add;
            pFar->AlphaSource = 0;
            pFar->DepthWrite = 2;
            pFar->OT = RB_ImpostorFar;
            pFar->AlphaRef = 0;
        }
        pMaterial->OT = RB_Impostor;
    } else {
        batch.pMaterialFar = nullptr;
    }
    MaterialBatches.LastIndex++;
}

MngImpostor::MngImpostor()
    : Manager(),
      drawList(),
      billboardCamera(),
      pUsedMaterials( nullptr ),
      MaterialBatches(),
      pPosition( nullptr ),
      pTexCoords( nullptr ),
      pColor( nullptr ),
      pIndices( nullptr ),
      currentVertexIdx( 0 ),
      bForceTopIndex( false ),
      bForceTopImpostor( false ),
      bManagePreComputed( false ),
      viewMatrix( Matrix4x4f_t::Identity() ),
      hideDistanceUnit( 0.0f ),
      enable( 1 ),
      frustumTestForSprite( 1 ) {
    // FUN_0070e230
    gpMngImpostor = this;
}

MngImpostor::~MngImpostor() {
    // FUN_0042b587 (inlined)
    gpMngImpostor = nullptr;
}

bool MngImpostor::initialize( TestDriveGameInstance * ) {
    // FUN_0070df10
    allocateDrawList();
    return true;
}

void MngImpostor::allocateDrawList() {
    // FUN_0070de70
    if ( !drawList.isInitialized() ) {
        DrawStreams streams;
        streams.Diffuse = 1;
        streams.UVMap = 1;
        streams.bIndex16 = 1;
        drawList.initialize( kMaxNumPrimitives, kMaxNumVertex, kMaxNumIndex,
                             true, &streams, "MngImpostor", true );
    }
}

void MngImpostor::terminate() {
    // FUN_0070dde0
    if ( drawList.isInitialized() ) {
        drawList.destroy();
    }
}

void MngImpostor::draw() {
    // FUN_0070e2a0
    gpRender->getRenderPass<eRenderPass::RP_Near>()
        .pScene->enqueueDynamicDrawList( &drawList );
}

bool MngImpostor::beginSpriteBatch( int32_t numSprites ) {
    // Helper to batch draw calls (based on FUN_00508040)
    if ( !drawList.beginPrimitive( PT_TriangleStrip, numSprites * 4 ) ) {
        return false;
    }

    ActivePrimitive &primitive = drawList.getActivePrimitive();
    primitive.pPrimitive->NumVertex = numSprites * 4;
    primitive.pPrimitive->NumIndex = numSprites * 6;
    drawList.commitPrimitive();

    pPosition = primitive.pVertexPosition;
    pTexCoords = primitive.pVertexUV[0];
    pColor = primitive.pVertexDiffuse[0];
    pIndices = primitive.pVertexIndices16;
    currentVertexIdx = 0;
    return true;
}

static_assert( MngImpostor::kNumCrossfadeLevels == kLODCrossfadeLevels,
               "MngImpostor cross-fade batches must match the mesh levels" );

void MngImpostor::CrossfadeDraw::draw( Primitive *pPrimitive ) {
    // OTDU_ADDITION
    gEdRender.pRenderDevice->setLODDither( Threshold, kLODDitherIncoming );
    gpRenderContext->drawIndexedPrimitive( pPrimitive );
    gEdRender.pRenderDevice->setLODDither( 0.0f, 0u );
}

void MngImpostor::emitVertex( const Eigen::Vector3f &position,
                              float u,
                              float v,
                              uint32_t color ) {
    *pColor++ = color;
    *pTexCoords++ = Eigen::Vector2f( u, v );
    *pPosition++ = position;
    *pIndices++ = currentVertexIdx++;
}

struct SpriteParams {
    float Angle;
    float SizeDelta;
    float StretchRatio;
    float Scale;
    float Alpha;
};

static bool IsCrossfadeSprite( const Instance *pInstance ) {
    return pInstance->getBillboardCrossfade() > 0.0f;
}

static SpriteParams GetSpriteParams( const Instance *pInstance ) {
    const float crossfade = pInstance->getBillboardCrossfade();
    if ( crossfade > 0.0f ) {
        const Eigen::Vector4f &params = pInstance->getCrossfadeSpriteParams();
        return { params.x(), params.y(), params.z(), params.w(), crossfade };
    }
    const Matrix4x4f_t &instMatrix = pInstance->getModelMatrix();
    return { instMatrix( 0, 0 ), instMatrix( 0, 1 ), instMatrix( 0, 2 ),
             instMatrix( 0, 3 ), instMatrix( 1, 1 ) };
}

void MngImpostor::tick( float, float ) {
    // FUN_0070eb40
    bManagePreComputed = false;
    drawList.reset();
    drawList.setIdentityTransform();

    // Yaw aligning the billboards with the active camera
    const Matrix4x4f_t &camToWorld =
        gpCamera->getRenderCamera()->getCamToWorld();
    const float cameraYaw = atan2f( camToWorld( 0, 2 ), camToWorld( 2, 2 ) );
    Eigen::EulerAnglesYXZf eulerAngles( cameraYaw, 0.0f, 0.0f );
    Matrix4x4f_t billboardMatrix = Matrix4x4f_t::Identity();
    billboardMatrix.block<3, 3>( 0, 0 ) = eulerAngles.toRotationMatrix();

    int32_t spriteBudget = kMaxSpritesPerFrame;
    bool bBudgetExhausted = false;
    for ( int32_t entryIdx = 0;
          entryIdx < MaterialBatches.LastIndex && !bBudgetExhausted;
          entryIdx++ ) {
        MaterialBatch &entry = MaterialBatches.pMaterialBatch[entryIdx];
        const int32_t totalUsed = entry.Used + entry.UsedAlpha;

        // Opaque pass (sprite alpha >= 1).
        if ( entry.Used > 0 ) {
            spriteBudget -= entry.Used;
            if ( spriteBudget < 1 ) {
                entry.Used += spriteBudget;
                spriteBudget = 0;
                bBudgetExhausted = true;
            }
            if ( entry.Used > 0 ) {
                drawList.setActiveMaterial( entry.pMaterial );
                if ( beginSpriteBatch( entry.Used ) ) {
                    int32_t numRemaining = entry.Used;
                    for ( int32_t i = 0; i < totalUsed; i++ ) {
                        Instance *pInstance = entry.pInstances[i];
                        if ( numRemaining > 0 &&
                             !IsCrossfadeSprite( pInstance ) &&
                             GetSpriteParams( pInstance ).Alpha >= 1.0f ) {
                            pushSprite( pInstance, billboardMatrix, 1.0f );
                            numRemaining--;
                        }
                    }
                }
            }
        }

        // OTDU_ADDITION
        int32_t numCrossfade[kNumCrossfadeLevels] = {};
        int32_t numCrossfadeTotal = 0;
        for ( int32_t i = 0; i < totalUsed; i++ ) {
            const Instance *pInstance = entry.pInstances[i];
            if ( IsCrossfadeSprite( pInstance ) ) {
                numCrossfade[GetLODCrossfadeLevel(
                                 pInstance->getBillboardCrossfade() ) -
                             1]++;
                numCrossfadeTotal++;
            }
        }

        // Fade-out pass (sprite alpha < 1).
        if ( entry.UsedAlpha > 0 ) {
            spriteBudget -= entry.UsedAlpha;
            if ( spriteBudget < 1 ) {
                entry.UsedAlpha += spriteBudget;
                spriteBudget = 0;
                bBudgetExhausted = true;
            }
            const int32_t numFade = entry.UsedAlpha - numCrossfadeTotal;
            if ( numFade > 0 ) {
                drawList.setActiveMaterial( entry.pMaterialFar );
                if ( beginSpriteBatch( numFade ) ) {
                    int32_t numRemaining = numFade;
                    for ( int32_t i = 0; i < totalUsed; i++ ) {
                        Instance *pInstance = entry.pInstances[i];
                        const float alpha = GetSpriteParams( pInstance ).Alpha;
                        if ( numRemaining > 0 &&
                             !IsCrossfadeSprite( pInstance ) && alpha < 1.0f ) {
                            pushSprite( pInstance, billboardMatrix, alpha );
                            numRemaining--;
                        }
                    }
                }
            }
        }

        if ( bBudgetExhausted || numCrossfadeTotal == 0 ) {
            continue;
        }
        for ( int32_t level = 1; level <= kNumCrossfadeLevels; level++ ) {
            const int32_t numSprites = numCrossfade[level - 1];
            if ( numSprites == 0 ) {
                continue;
            }
            drawList.setActiveMaterial( entry.pMaterial );
            if ( !beginSpriteBatch( numSprites ) ) {
                continue;
            }
            CrossfadeDraw &crossfadeDraw = crossfadeDraws[level - 1];
            crossfadeDraw.Threshold = GetLODCrossfadeLevelThreshold( level );
            drawList.setLastPrimitiveCustomDraw( &crossfadeDraw );
            for ( int32_t i = 0; i < totalUsed; i++ ) {
                Instance *pInstance = entry.pInstances[i];
                if ( IsCrossfadeSprite( pInstance ) &&
                     GetLODCrossfadeLevel(
                         pInstance->getBillboardCrossfade() ) == level ) {
                    pushSprite( pInstance, billboardMatrix, 1.0f );
                }
            }
        }
    }

    MaterialBatches.reset();
}

static int32_t CalcSpriteIndex( const Eigen::Vector3f &position,
                                Camera *pCamera,
                                float angle ) {
    // FUN_0070e130
    const Matrix4x4f_t &camToWorld = pCamera->getCamToWorld();
    const float dx = position.x() - camToWorld( 3, 0 );
    const float dy = position.y() - camToWorld( 3, 1 );
    const float dz = position.z() - camToWorld( 3, 2 );

    // Mostly vertical viewing direction: use the top-down sprite.
    if ( dy * dy > dz * dz + dx * dx ) {
        return MngImpostor::kTopSpriteIndex;
    }

    float orientation = atan2f( dz, dx ) + angle;
    if ( orientation <= (float)EIGEN_TWO_PI ) {
        while ( orientation < 0.0f ) {
            orientation += (float)EIGEN_TWO_PI;
        }
    } else {
        do {
            orientation -= (float)EIGEN_TWO_PI;
        } while ( orientation > (float)EIGEN_TWO_PI );
    }

    int32_t spriteIndex =
        (int32_t)( orientation * ( 1.0f / (float)EIGEN_TWO_PI ) * 15.0f +
                   0.5f );
    if ( spriteIndex > 14 ) {
        spriteIndex = 0;
    }
    return spriteIndex;
}

void MngImpostor::pushSprite( Instance *pInstance,
                              const Matrix4x4f_t &billboardMatrix,
                              float alpha ) {
    // FUN_0070e2e0
    const RenderObject *pObject = GetImpostorRenderObject( pInstance );
    OTDU_ASSERT( pObject != nullptr );
    if ( pObject == nullptr ) {
        return;
    }

    const int32_t alphaByte = (int32_t)( alpha * 255.0f ); // DAT_00f41688

    const Matrix4x4f_t &instMatrix = pInstance->getModelMatrix();
    const SpriteParams params = GetSpriteParams( pInstance );
    const float spriteAngle = params.Angle;
    const float sizeDelta = params.SizeDelta;
    const float stretchRatio = params.StretchRatio;
    const float scale = params.Scale;

    int32_t spriteIndex = kTopSpriteIndex;
    if ( !bForceTopIndex ) {
        spriteIndex =
            CalcSpriteIndex( instMatrix.row( 3 ).head<3>(),
                             gpCamera->getRenderCamera(), spriteAngle );
    }

    const float uMin = (float)spriteIndex * kSpriteAtlasFrameWidth;
    const float uMax = uMin + kSpriteAtlasFrameWidth;
    const float halfSize = ( pObject->BoundingSphere.w() + sizeDelta ) * scale;

    Matrix4x4f_t spriteMatrix;
    Eigen::Vector4f right;
    Eigen::Vector4f up;
    float vTop;
    float vBottom;
    if ( spriteIndex == kTopSpriteIndex ) {
        // Horizontal sprite laid flat, rotated around the world up axis and
        // raised by half its size.
        spriteMatrix = Matrix4x4f_t::Identity();
        MatrixRotateY( spriteMatrix, spriteAngle );
        spriteMatrix( 3, 0 ) = instMatrix( 3, 0 );
        spriteMatrix( 3, 1 ) = instMatrix( 3, 1 ) +
                               pObject->BoundingSphere.y() * scale +
                               halfSize * 0.5f; // FLOAT_00f41674
        spriteMatrix( 3, 2 ) = instMatrix( 3, 2 );
        spriteMatrix( 3, 3 ) = 1.0f;
        right = TDUMat4x4MulVec(
            spriteMatrix, Eigen::Vector4f( halfSize, 0.0f, 0.0f, 0.0f ) );
        up = TDUMat4x4MulVec( spriteMatrix,
                              Eigen::Vector4f( 0.0f, 0.0f, halfSize, 0.0f ) );
        vTop = 1.0f;
        vBottom = 0.0f;
    } else {
        // Camera-facing sprite; an aspect ratio above 1 squeezes the sprite
        // horizontally, below -1 vertically.
        float invStretchX = 1.0f;
        float invStretchY = 1.0f;
        if ( stretchRatio > 1.0f ) {
            invStretchX = 1.0f / stretchRatio;
        } else if ( stretchRatio < -1.0f ) {
            invStretchY = 1.0f / ( 0.0f - stretchRatio );
        }
        spriteMatrix = billboardMatrix;
        spriteMatrix( 3, 0 ) = instMatrix( 3, 0 );
        spriteMatrix( 3, 1 ) =
            instMatrix( 3, 1 ) + pObject->BoundingSphere.y() * scale;
        spriteMatrix( 3, 2 ) = instMatrix( 3, 2 );
        spriteMatrix( 3, 3 ) = 1.0f;
        right = TDUMat4x4MulVec(
            spriteMatrix,
            Eigen::Vector4f( halfSize * invStretchX, 0.0f, 0.0f, 0.0f ) );
        up = TDUMat4x4MulVec(
            spriteMatrix,
            Eigen::Vector4f( 0.0f, halfSize * invStretchY, 0.0f, 0.0f ) );
        vTop = 0.0f;
        vBottom = 1.0f;
    }

    // RGBA (R in the low byte) relayered to ARGB with the computed alpha.
    const uint32_t instanceColor = pInstance->getColor().Color;
    const uint32_t packedColor =
        ( ( ( (uint32_t)alphaByte << 8 | ( instanceColor & 0xff ) ) << 8 |
            ( instanceColor >> 8 & 0xff ) )
          << 8 ) |
        ( instanceColor >> 16 & 0xff );

    const Eigen::Vector3f center = spriteMatrix.row( 3 ).head<3>();
    const Eigen::Vector3f rightVec = right.head<3>();
    const Eigen::Vector3f upVec = up.head<3>();

    emitVertex( center - rightVec + upVec, uMin, vTop, packedColor );
    emitVertex( center - rightVec - upVec, uMin, vBottom, packedColor );
    emitVertex( center + rightVec + upVec, uMax, vTop, packedColor );
    emitVertex( center + rightVec - upVec, uMax, vBottom, packedColor );

    // Two degenerate indices stitching this quad to the next in the strip.
    *pIndices++ = currentVertexIdx - 1;
    *pIndices++ = currentVertexIdx;
}

MngImpostorSimple::MaterialBatches::MaterialBatches() {
    // FUN_0042f000
    for ( Last = 0; Last < kMaxMaterials; Last++ ) {
        pMaterialBatch[Last].Used = 0;
    }
    Last = 0;
}

MngImpostorSimple::MngImpostorSimple()
    : Manager(),
      drawList(),
      pMaterialsUsed( nullptr ),
      MaterialBatches(),
      pCamera( nullptr ),
      pScene( nullptr ),
      xAxis( Eigen::Vector4f::Zero() ),
      zAxis( Eigen::Vector4f::Zero() ),
      pPosition( nullptr ),
      pTexCoords( nullptr ),
      pColor( nullptr ),
      pIndices( nullptr ),
      currentVertexIdx( 0 ) {
    // FUN_009d8e77 (inlined)
    gpMngImpostorSimple = this;
}

MngImpostorSimple::~MngImpostorSimple() {
    // FUN_0042b565 (inlined)
    gpMngImpostorSimple = nullptr;
}

bool MngImpostorSimple::initialize( TestDriveGameInstance * ) {
    // FUN_0070d360
    if ( !drawList.isInitialized() ) {
        DrawStreams streams;
        streams.Diffuse = 1;
        streams.UVMap = 1;
        streams.bIndex16 = 1;
        drawList.initialize( kMaxNumPrimitives, kMaxNumVertex, kMaxNumIndex,
                             true, &streams, "ImpostorSimple", true );
    }
    return true;
}

void MngImpostorSimple::terminate() {
    // FUN_0070d300
    if ( drawList.isInitialized() ) {
        drawList.destroy();
    }
}

void MngImpostorSimple::draw() {
    // FUN_0070d580
    if ( pScene != nullptr ) {
        pScene->enqueueDynamicDrawList( &drawList );
        pScene = nullptr;
    }
}

bool MngImpostorSimple::beginSpriteBatch( int32_t numSprites ) {
    // Helper to batch draw calls (based on FUN_00508040)
    if ( !drawList.beginPrimitive( PT_TriangleStrip, numSprites * 4 ) ) {
        return false;
    }

    ActivePrimitive &primitive = drawList.getActivePrimitive();
    primitive.pPrimitive->NumVertex = numSprites * 4;
    primitive.pPrimitive->NumIndex = numSprites * 6;
    drawList.commitPrimitive();

    pPosition = primitive.pVertexPosition;
    pTexCoords = primitive.pVertexUV[0];
    pColor = primitive.pVertexDiffuse[0];
    pIndices = primitive.pVertexIndices16;
    currentVertexIdx = 0;
    return true;
}

void MngImpostorSimple::emitVertex( const Eigen::Vector3f &position,
                                    float u,
                                    float v,
                                    uint32_t color ) {
    *pColor++ = color;
    *pTexCoords++ = Eigen::Vector2f( u, v );
    *pPosition++ = position;
    *pIndices++ = currentVertexIdx++;
}

void MngImpostorSimple::tick( float, float ) {
    // FUN_0070db40
    if ( pScene == nullptr ) {
        return;
    }

    // Project the camera frame on the horizontal plane.
    const Matrix4x4f_t &camToWorld = pCamera->getCamToWorld();
    xAxis = camToWorld.row( 0 ).transpose();
    xAxis.y() = 0.0f;
    xAxis.w() = 0.0f;
    xAxis.normalize();
    zAxis = camToWorld.row( 2 ).transpose();
    zAxis.y() = 0.0f;
    zAxis.w() = 0.0f;
    zAxis.normalize();

    drawList.reset();
    drawList.setIdentityTransform();

    int32_t spriteBudget = kMaxSpritesPerFrame;
    for ( int32_t entryIdx = 0; entryIdx < MaterialBatches.Last; entryIdx++ ) {
        MaterialBatch &entry = MaterialBatches.pMaterialBatch[entryIdx];
        if ( entry.Used != 0 ) {
            drawList.setActiveMaterial( entry.pMaterial );
            spriteBudget -= entry.Used;
            if ( spriteBudget < 0 ) {
                // Out of budget: the original clamps the batch and returns
                // without drawing it nor clearing the list.
                entry.Used += spriteBudget;
                return;
            }
            if ( beginSpriteBatch( entry.Used ) ) {
                for ( int32_t i = 0; i < entry.Used; i++ ) {
                    pushInstance( entry.pInstances[i] );
                }
            }
        }
        if ( spriteBudget < 0 ) {
            break;
        }
    }

    for ( int32_t entryIdx = 0; entryIdx < MaterialBatches.Last; entryIdx++ ) {
        MaterialBatches.pMaterialBatch[entryIdx].Used = 0;
    }
    MaterialBatches.Last = 0;
}

bool MngImpostorSimple::addInstance( Instance *pInstance,
                                     Material *pMaterial,
                                     const float scale,
                                     const float deltaXZ,
                                     const float stretchRatio ) {
    // FUN_0070d430
    if ( pInstance == nullptr || pInstance->getNumLODs() <= 1 ||
         pMaterial == nullptr ) {
        return false;
    }
    if ( pScene == nullptr || pCamera == nullptr ) {
        return false;
    }

    const float farPlane = pScene->getFrustumWrite().getZLimits().y();
    const Eigen::Vector4f cameraPosition =
        pCamera->getCamToWorld().row( 3 ).transpose();
    const Eigen::Vector4f delta =
        pInstance->getModelMatrix().row( 3 ).transpose() - cameraPosition;
    if ( delta.squaredNorm() >= farPlane * farPlane ) {
        return false;
    }

    for ( int32_t i = 0; i < MaterialBatches.Last; i++ ) {
        MaterialBatch &batch = MaterialBatches.pMaterialBatch[i];
        if ( batch.Used != 0 && batch.pMaterial == pMaterial ) {
            if ( batch.Used >= kMaxInstancesPerMaterial ) {
                return false;
            }
            batch.pInstances[batch.Used] = { pInstance, scale, deltaXZ,
                                             stretchRatio };
            batch.Used++;
            return true;
        }
    }

    if ( MaterialBatches.Last >= kMaxMaterials ) {
        return false;
    }
    MaterialBatch &batch = MaterialBatches.pMaterialBatch[MaterialBatches.Last];
    if ( batch.Used < kMaxInstancesPerMaterial ) {
        batch.pInstances[batch.Used] = { pInstance, scale, deltaXZ,
                                         stretchRatio };
        batch.Used++;
    }
    batch.pMaterial = pMaterial;
    MaterialBatches.Last++;
    return true;
}

void MngImpostorSimple::pushInstance( const ImpostorInstance &instance ) {
    // FUN_0070d5d0
    Instance *pInstance = instance.pInstance;
    if ( pInstance == nullptr || pInstance->getNumLODs() <= 1 ) {
        return;
    }

    const RenderObject *pObject = GetImpostorRenderObject( pInstance );
    OTDU_ASSERT( pObject != nullptr );
    if ( pObject == nullptr ) {
        return;
    }

    // An aspect ratio above 1 squeezes the sprite horizontally, below -1
    // vertically.
    float invStretchX = 1.0f;
    float invStretchY = 1.0f;
    if ( instance.StretchRatio > 1.0f ) {
        invStretchX = 1.0f / instance.StretchRatio;
    } else if ( instance.StretchRatio < -1.0f ) {
        invStretchY = 1.0f / ( 0.0f - instance.StretchRatio );
    }

    const Matrix4x4f_t &instMatrix = pInstance->getModelMatrix();
    Matrix4x4f_t spriteMatrix;
    spriteMatrix.row( 0 ) = xAxis.transpose();
    spriteMatrix.row( 1 ) =
        Eigen::Vector4f( 0.0f, 1.0f, 0.0f, 0.0f ).transpose(); // kVectorUp
    spriteMatrix.row( 2 ) = zAxis.transpose();
    spriteMatrix( 3, 0 ) = instMatrix( 3, 0 );
    spriteMatrix( 3, 1 ) =
        pObject->BoundingSphere.y() * instance.Scale + instMatrix( 3, 1 );
    spriteMatrix( 3, 2 ) = instMatrix( 3, 2 );
    spriteMatrix( 3, 3 ) = 1.0f;

    const float halfSize =
        ( pObject->BoundingSphere.w() + instance.DeltaXZ * 0.5f ) *
        instance.Scale; // FLOAT_00f41674
    const Eigen::Vector4f right =
        TDUMat4x4MulVec( spriteMatrix, Eigen::Vector4f( halfSize * invStretchX,
                                                        0.0f, 0.0f, 0.0f ) );
    const Eigen::Vector4f up = TDUMat4x4MulVec(
        spriteMatrix,
        Eigen::Vector4f( 0.0f, halfSize * invStretchY, 0.0f, 0.0f ) );

    if ( gpWeather->isConfigDirty() ) {
        gpWeather->updateActiveConfig();
    }

    // Relight the instance colour with the material ambient and the weather
    // sun ambient, alpha forced opaque.
    Material *pMaterial = pInstance->getMaterial( 0 );
    OTDU_ASSERT( pMaterial != nullptr );
    if ( pMaterial == nullptr ) {
        return;
    }
    const Eigen::Vector4f sunAmbient =
        gpWeather->getActiveWeatherConfig().getSunAmbientColor();
    const ColorRGBA instanceColor = pInstance->getColor();
    const uint32_t r =
        (uint32_t)( (float)instanceColor.R * pMaterial->AmbientColor.x() *
                    sunAmbient.x() );
    const uint32_t g =
        (uint32_t)( (float)instanceColor.G * pMaterial->AmbientColor.y() *
                    sunAmbient.y() );
    const uint32_t b =
        (uint32_t)( (float)instanceColor.B * pMaterial->AmbientColor.z() *
                    sunAmbient.z() );
    const uint32_t packedColor = ( ( ( r | 0xffffff00u ) << 8 | g ) << 8 ) | b;

    const Eigen::Vector3f center = spriteMatrix.row( 3 ).head<3>();
    const Eigen::Vector3f rightVec = right.head<3>();
    const Eigen::Vector3f upVec = up.head<3>();

    // The simple impostor always samples the second frame of the atlas.
    const float uMin = kSpriteAtlasFrameWidth;
    const float uMax = 0.125f; // DAT_00f41f90

    emitVertex( center - rightVec + upVec, uMin, 0.0f, packedColor );
    emitVertex( center - rightVec - upVec, uMin, 1.0f, packedColor );
    emitVertex( center + rightVec + upVec, uMax, 0.0f, packedColor );
    emitVertex( center + rightVec - upVec, uMax, 1.0f, packedColor );

    // Two degenerate indices stitching this quad to the next in the strip.
    *pIndices++ = currentVertexIdx - 1;
    *pIndices++ = currentVertexIdx;
}
