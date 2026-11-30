#pragma once

#include "tdu_detail.h"

#include "core/maths_helper.h"
#include "render/draw_list.h"
#include "render/material_ot.h"

struct Material;

struct BirdType {
    const char *pMaterialName;
    float Width;
    float Length;
    float Height;
    float MinHeightOffset;
    float MaxHeightOffset;
    float WingRotationTime;
    int32_t NumWingRotation;
    int32_t MaxInGroup;
    Material *pMaterial;
};

struct Bird : public MaterialUser {
    Eigen::Vector4f Position;
    Eigen::Vector4f Direction;
    float VisibilityTime;
    float Speed;
    float WingRotation;
    float WingRotationSpeed;
    float WingRotationTime;
    int32_t NumWingRotation;
    float NextHeightTest;
    BirdType *pType;
};

// Bird-flock world detail (EURO/BNK/Details/Birds.bnk)
class Birds : public TDUDetail {
public:
    struct VertexCursor {
        uint32_t Color;
        Eigen::Vector3f *pPosition;
        uint32_t *pDiffuse;
        Eigen::Vector2f *pUV;
        uint16_t *pIndex;
        uint16_t NextIndex;
        uint16_t NumVertex;
    };

public:
    Birds();
    ~Birds() override;

    bool initialize() override;
    void tick( float deltaTime ) override;
    void draw() override;
    void terminate() override;

private:
    void updateBirds( float deltaTime );
    void spawnGroupMember( Bird &bird, const Bird &leader );
    bool isAmbianceRegionActive( int32_t regionId );
    void computeSpawnPosition( float minDistance,
                               float maxDistance,
                               float mediumDistance,
                               Bird &bird );
    void appendBirdGeometry( const Bird &bird, VertexCursor &cursor );

private:
    static constexpr int32_t kMaxBirds = 12;
    static constexpr int32_t kNumMaterials = 5;

private:
    Render2DB render2DBs[kNumMaterials];
    Render2DM render2DM;
    DrawList drawList;
    MaterialOT<kNumMaterials> materialOT;

    Bird birds[kMaxBirds];
    int32_t numBirds;
    int32_t numBirdsToSpawn;
    int32_t minVisibleBirds;
    float minSpawnTime;
    float maxSpawnTime;
    float nextSpawnTime;
    float minDistance;
    float mediumDistance;
    float maxDistance;
};
