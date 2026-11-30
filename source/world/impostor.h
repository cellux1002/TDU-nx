#pragma once

class Instance;
struct Material;

struct Impostor {
    Instance *pInstance;
    uint16_t TileIndex;
    uint16_t DrawFlags;
    float MaxLODDist;
    float Radius;
    Eigen::Vector4f SpherePos;
};

struct MassInstanceImpostor : public Impostor {
    float Scale;
    float Angle;
    float SpriteSizeDelta;
    char *pText;
    float StretchUV;
    uint32_t Flags;
    Material *pMaterial;
    uint8_t __PADDING__[4];
    Eigen::Vector4f AbsPos = Eigen::Vector4f::Zero();
    Eigen::Vector4f SphereAbsPos = Eigen::Vector4f::Zero();
    Matrix4x4f_t BuildMatrix = Matrix4x4f_t::Identity();
};

bool InstallImpostorMaterial( MassInstanceImpostor &mi );
void PreComputeImpostorLODAndSphere( MassInstanceImpostor &mi,
                                     float biggerScale );
void PreComputeImpostorDeltaXZ( MassInstanceImpostor &mi );

struct ImpostorGrid {
    static constexpr uint32_t kNumCells = 0x199; // 409 (the .PMI cell grid)

    // Contiguous instance pool; reserve() to the .PMI instance count at build
    // time so cells[] pointers remain valid.
    std::vector<MassInstanceImpostor> instances;

    // Per-cell buckets of instance pointers (into instances).
    std::array<std::vector<MassInstanceImpostor *>, kNumCells> cells;

    bool bBuilt = false;

    std::list<std::vector<uint8_t>> materialBankCopies;
    std::list<std::vector<uint8_t>> materialCopies;
    std::vector<Material *> uvOriginMaterials;

    // OTDU_ADDITION: lights of the light model instances (otdu_lights.h).
    std::vector<Eigen::Vector4f> lights;

    void reset() {
        instances.clear();
        for ( std::vector<MassInstanceImpostor *> &cell : cells ) {
            cell.clear();
        }
        materialBankCopies.clear();
        materialCopies.clear();
        uvOriginMaterials.clear();
        lights.clear();
        bBuilt = false;
    }
};
