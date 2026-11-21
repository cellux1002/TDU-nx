#pragma once

#include <memory>

#include "flash/mng_flash.h"
#include "game/gm_world.h"

struct ResourceRequestStatus;
struct ViewerStreamStatus;

class GMOnlineReplay : public GameModeWorldBase {
public:
    GMOnlineReplay();
    ~GMOnlineReplay();

    void initialize() override;
    void reset() override;
    void tick( float deltaTime, float totalTime ) override;
    void pause() override;
    void destroy() override;

private:
    MngFlash mngFlash;                                      // +0x1045b0
    std::shared_ptr<ResourceRequestStatus> pResourceStatus; // +0x104630
    std::shared_ptr<ViewerStreamStatus> pViewerStatus;      // +0x1048bc
    uint32_t currentResourceID;                             // +0x104e74
    bool bResourcePending;                                  // +0x104e78
    uint32_t lastResourceRequestMs;                         // +0x104e7c
    Eigen::Vector4f cameraPosition;                         // +0x104e80
    Eigen::Vector4f cameraTarget;                           // +0x104e90

private:
    void resetState();
    void requestNextResource();
    void openViewerStream();
};
