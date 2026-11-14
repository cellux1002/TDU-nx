#pragma once

#include "flash/entities/flash_entity.h"

class CameraGame;
class FlashPlayer;
class MngFlash;
class SceneInterior;

// Hotspots for the interior walk mode
struct InteriorInteractor {
    static constexpr uint32_t kSpawnPoint = 0x6e777073u; // spwn

    FlashMessage Message;
    Eigen::Vector3f LocalPosition;
    float Radius;
    float Yaw; // degrees, interior space (spawn point only)
    std::string Label;

    inline bool isSpawnPoint() const { return Message == kSpawnPoint; }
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

#ifdef OTDU_USE_IMGUI
    bool drawEditor( const Eigen::Vector3f &eyePosition,
                     const Eigen::Vector3f &viewDirection,
                     const Eigen::Vector3f &feetPosition,
                     FlashMessage &outTestMessage );
#endif

private:
    std::vector<InteriorInteractor> *getEntries() const;
    Eigen::Vector3f toWorld( const Eigen::Vector3f &localPosition ) const;
    Eigen::Vector3f toLocal( const Eigen::Vector3f &worldPosition ) const;
    Eigen::Vector3f yawToWorldDirection( const float localYaw ) const;
    float worldDirectionToYaw( const Eigen::Vector3f &worldDirection ) const;

private:
    std::string bankName;
    Matrix4x4f_t interiorTransform;
    Matrix4x4f_t invInteriorTransform;
    int32_t hovered;
};

void DispatchInteriorMessage( MngFlash &mngFlash,
                              const FlashMessage message,
                              FlashPlayer *pPlayer );
