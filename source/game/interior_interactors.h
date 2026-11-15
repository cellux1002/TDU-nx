#pragma once

#include "flash/entities/flash_entity.h"
#include "game/gm_base.h"

class CameraGame;
class FlashPlayer;
class MngFlash;
class SceneInterior;

struct HierarchyTriangleSoup;

// Hotspots for the interior walk mode
struct InteriorInteractor {
    static constexpr uint32_t kSpawnPoint = 0x6e777073u;     // spwn
    static constexpr uint32_t kBlockingVolume = 0x6b636c62u; // blck
    // OpenTDU only (handled by the game mode, never sent to the movie)
    static constexpr uint32_t kOpenCarList = 0x6c63746fu; // otcl
    static constexpr uint32_t kOpenInfos = 0x6e69746fu;   // otin
    static constexpr uint32_t kOpenETrade = 0x7465746fu;  // otet

    FlashMessage Message;
    Eigen::Vector3f LocalPosition;
    Eigen::Vector3f HalfExtents; // blocking volume only
    float Radius;
    float Yaw; // degrees, interior space (spawn point/blocking volume only)
    std::string Label;

    inline bool isSpawnPoint() const { return Message == kSpawnPoint; }
    inline bool isBlockingVolume() const { return Message == kBlockingVolume; }
    inline bool isHotspot() const {
        return !isSpawnPoint() && !isBlockingVolume();
    }
};

class InteriorInteractors {
public:
    inline bool isBound() const { return !bankName.empty(); }
    inline const std::string &getBankName() const { return bankName; }
    inline int32_t getHovered() const { return hovered; }
    inline void clearHovered() { hovered = -1; }

public:
    InteriorInteractors();

    void bind( SceneInterior *pScene );
    void unbind();

    void updateHovered( const Eigen::Vector3f &eyePosition,
                        const Eigen::Vector3f &viewDirection,
                        const float maxDistance );
    void drawLabels( CameraGame *pCamera );
    bool getHoveredMessage( FlashMessage &outMessage ) const;
    bool getSpawnPoint( Eigen::Vector4f &outPosition,
                        Eigen::Vector3f &outViewDirection ) const;
    // Hotspot leading to the given game mode (e.g. the garage door when
    // coming back from GMGarage)
    bool getHotspotLeadingTo( const eGameMode gameMode,
                              Eigen::Vector3f &outPosition ) const;
    // World space (same space as the walk mode collision)
    void appendBlockingVolumes( HierarchyTriangleSoup &soup ) const;

#ifdef OTDU_USE_IMGUI
    bool drawEditor( CameraGame *pCamera,
                     const Eigen::Vector3f &feetPosition,
                     FlashMessage &outTestMessage,
                     bool &bOutVolumesChanged );
#endif

private:
    std::vector<InteriorInteractor> *getEntries() const;
    Eigen::Vector3f toWorld( const Eigen::Vector3f &localPosition ) const;
    Eigen::Vector3f toLocal( const Eigen::Vector3f &worldPosition ) const;
    Eigen::Vector3f yawToWorldDirection( const float localYaw ) const;
    float worldDirectionToYaw( const Eigen::Vector3f &worldDirection ) const;
    void getBlockingVolumeCorners( const InteriorInteractor &entry,
                                   Eigen::Vector3f ( &outCorners )[8] ) const;
#ifdef OTDU_USE_IMGUI
    void drawBlockingVolumes( CameraGame *pCamera ) const;
#endif

private:
    std::string bankName;
    Matrix4x4f_t interiorTransform;
    Matrix4x4f_t invInteriorTransform;
    int32_t hovered;
};

void DispatchInteriorMessage( MngFlash &mngFlash,
                              const FlashMessage message,
                              FlashPlayer *pPlayer );
