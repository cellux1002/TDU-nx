#pragma once

#include "input/input_device.h"

#include <string>

class DeviceJoystick : public Device {
public:
    DeviceJoystick();
    ~DeviceJoystick();

    bool initialize( SDL_JoystickID param_1 );

    inline SDL_Joystick *getSDLJoystick() const { return pJoystick; }
    inline SDL_Haptic *getSDLHaptic() const { return pHaptic; }
    inline SDL_JoystickID getJoystickID() const { return joystickID; }
    inline uint16_t getVendorID() const { return vendorID; }
    inline uint16_t getProductID() const { return productID; }
    inline const char *getProductName() const { return productName; }
    inline bool isGamepad() const { return pGamepad != nullptr; }
    inline int32_t getCollectionIndex() const { return collectionIndex; }
    inline const std::string &getCollectionParentPath() const {
        return collectionParentPath;
    }

    // OTDU_ADDITION: raw SDL gamepad button state, independent of the device's
    // enabled flag (used by the debug overlay toggle while input is suppressed)
    bool isGamepadButtonDown( const SDL_GamepadButton button ) const;

    // OTDU_ADDITION: raw SDL gamepad axis value (-1..1), independent of the
    // device's enabled flag
    float getGamepadAxis( const SDL_GamepadAxis axis ) const;

    // OTDU_ADDITION: hot unplug
    void shutdown();

    void setEnabled() override;
    void setDisabled() override;
    bool FUN_0042df00() override;
    bool tick() override;
    edGUID getInstanceGUID() const override;
    void getChannelDisplayName( const InputChannel &channel,
                                char *pOutName,
                                const size_t outNameLength ) const override;

private:
    bool createChannels();

    bool readButton( const int32_t buttonIndex ) const;
    int16_t readAxis( const int32_t axisIndex ) const;
    int32_t readPOVAngle( const int32_t hatIndex ) const;

    // Per-tick cache of the SDL gamepad state (each SDL_GetGamepad* call locks
    // the joystick list and scans bindings; the channel loop otherwise reads
    // the same button/axis several times per frame, e.g. 4 POV directions x 4
    // D-pad buttons).
    static constexpr int32_t kButtonCacheSize = int32_t( SDL_GAMEPAD_BUTTON_COUNT );
    static constexpr int32_t kAxisCacheSize = int32_t( SDL_GAMEPAD_AXIS_COUNT );
    mutable int8_t buttonCache[kButtonCacheSize]; // -1 unknown, 0 up, 1 down
    mutable int16_t axisCache[kAxisCacheSize];
    mutable bool axisCacheValid[kAxisCacheSize];
    void resetInputCache();

private:
    int32_t field_0x70;
    int32_t field_0x74;
    bool field_0x78;
    int32_t field_0x7c;
    int32_t field_0x80;

    SDL_JoystickID joystickID;
    SDL_Joystick *pJoystick;
    SDL_Gamepad *pGamepad;
    SDL_Haptic *pHaptic;

    uint16_t vendorID;
    uint16_t productID;
    char productName[64];

    int32_t collectionIndex;
    std::string collectionParentPath;
};

int32_t GetJoystickCollectionIndex( SDL_JoystickID joystickID,
                                    std::string *pOutParentPath = nullptr );
bool AreSiblingJoystickCollections( SDL_JoystickID joystickA,
                                    SDL_JoystickID joystickB );
int32_t GetJoystickCollectionRank( SDL_JoystickID joystickID );
void SortSiblingJoystickCollections( SDL_JoystickID *pJoystickIDs,
                                     const int32_t numJoysticks );
