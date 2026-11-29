#pragma once

#include <cstdint>

class PhysicsVehicle;

// OTDU_ADDITION: player light controls
enum class eHeadlightMode : uint8_t {
    HM_Position = 0,
    HM_Low = 1,
    HM_High = 2,
    HM_Count
};

enum eLightSignal : uint8_t {
    LS_HeadlightModeMask = 0x03, // eHeadlightMode
    LS_IndicatorLeft = 0x04,
    LS_IndicatorRight = 0x08,
    LS_Hazards = 0x10,
    LS_BlinkMask = LS_IndicatorLeft | LS_IndicatorRight | LS_Hazards,
};

struct ReplayDriving {
    uint8_t DrivingMode = 0;
    float Accelerate = 0.0f;
    float Brake = 0.0f;
    float Handbrake = 0.0f;
    float Steer = 0.0f;
    float Lean = 0.0f;
    float Clutch = 0.0f;
    uint8_t bIgnition = 0;
    uint8_t bIgnitionOnce = 0;
    uint8_t bGearUp = 0;
    uint8_t bGearDown = 0;
    uint8_t bReset = 0;
    uint8_t BackOnTrack = 0;
    uint8_t bFlashLights = 0;
    uint8_t bFlashLightsOnce = 0;
    int8_t OpenWindows = 0;
    uint8_t bBackView = 0;
    uint8_t bChangeView = 0;
    uint8_t bHonk = 0;
    uint8_t GearSelect = 1;
};

class PhysicsDrivingControl {
public:
    inline void setPhase( const uint8_t value ) { phase = value; }
    inline uint8_t getPhase() const { return phase; }

public:
    virtual ~PhysicsDrivingControl() = default;
    virtual void forwardInput( PhysicsVehicle &vehicle,
                               float deltaTime,
                               int32_t argument ) = 0;

protected:
    uint8_t phase = 0; // +0x4
};
