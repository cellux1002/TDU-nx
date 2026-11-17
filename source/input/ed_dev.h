#pragma once

#include "core/ed_base.h"

struct DeviceAction;
struct edGUID;

class Device;
class DeviceMouse;
class DeviceKeyboard;
class DeviceJoystick;
enum class eDeviceType : uint32_t;
enum class eDeviceSpecialization : uint32_t;

struct InputActionBinding {
    const char *pName;
    uint64_t Index; // Absolute offset in PlayerConfiguration action list (note:
                    // 32bits offsets!)
    uint64_t Hashcode; // Action hashcode for input mapping
};

struct PCOptionMapping {
    char pActionName[32];
    char pCurrentChannel[32];
    char pCurrentDevice[32];
    uint8_t DeviceIndex;
    bool Unknown1;
    bool Unknown2;
    int8_t Category;
    uint8_t Unknown4;
    uint64_t ActionID;
};
OTDU_SIZE_MUST_MATCH( PCOptionMapping, 0x70 );

// OTDU_ADDITION: categories of DevicesPC_OpenTDU.ini (OPENTDU CONTROLS page)
static constexpr int8_t kFirstOpenTDUInputCategory = 7;

int32_t GetNumPCOptionMapping();
PCOptionMapping *GetPCOptionMapping( const int32_t index );
PCOptionMapping *FindPCOptionMapping( const char *pActionName );
bool IsRemappableAction( const char *pActionName );

static constexpr int32_t kNumInputActionBindings = 90;
static constexpr InputActionBinding
    kInputActionBindings[kNumInputActionBindings] = {
        // DAT_00f76588
        {"CAR_ACCEL",           0x04ull,  0x3ACCEEAull },
        {"CAR_BRAKE",           0x08ull,  0x3714C8Aull },
        {"CAR_LEFT",            0x0cull,  0x334438Aull },
        {"CAR_RIGHT",           0x10ull,  0x34385CAull },
        {"CAR_CLUTCH",          0x14ull,  0x38FD10Aull },
        {"BIKE_ACCEL",          0x18ull,  0x3BC112Aull },
        {"BIKE_BRAKE",          0x1cull,  0x3808ECAull },
        {"BIKE_LEFT",           0x20ull,  0x352C80Aull },
        {"BIKE_RIGHT",          0x24ull,  0x3620A4Aull },
        {"BIKE_CLUTCH",         0x28ull,  0x332E3FAull },
        {"BIKE_LEAN_FORWARD",   0x2cull,  0x39F134Aull },
        {"BIKE_LEAN_BACKWARD",  0x30ull,  0x3AE558Aull },
        {"CAR_GUP",             0x34ull,  0x3BD97CAull },
        {"CAR_GDOWN",           0x38ull,  0x335CA2Aull },
        {"BIKE_GUP",            0x3cull,  0x3450C6Aull },
        {"BIKE_GDOWN",          0x40ull,  0x3544EAAull },
        {"CAR_GREV",            0x44ull,  0x39464EAull },
        {"CAR_G1ST",            0x48ull,  0x36390EAull },
        {"CAR_G2ND",            0x4cull,  0x372D32Aull },
        {"CAR_G3RD",            0x50ull,  0x382156Aull },
        {"CAR_G4TH",            0x54ull,  0x39157AAull },
        {"CAR_G5TH",            0x58ull,  0x3A099EAull },
        {"CAR_G6TH",            0x5cull,  0x3AFDC2Aull },
        {"CAR_G7TH",            0x60ull,  0x3BF1E6Aull },
        {"CAR_HBRAKE",          0x64ull,  0x3A6FEA2ull },
        {"CAR_CAMERA",          0x68ull,  0x366E862ull },
        {"CAR_BACKVIEW",        0x6cull,  0x3561F82ull },
        {"CAR_LIGHT",           0x74ull,  0x3B640E2ull },
        {"CAR_HORN",            0x70ull,  0x3A3A72Aull },
        {"CAR_IGNITION",        0x0ull,   0x365D6F2ull },
        {"BOT_PAD",             0x78ull,  0x346DD42ull },
        {"CAR_HEAD_LEFT",       0x7cull,  0x3B2E96Aull },
        {"CAR_HEAD_RIGHT",      0x80ull,  0x3C22BAAull },
        {"CAR_HEAD_UP",         0x84ull,  0x33A5E0Aull },
        {"CAR_HEAD_DOWN",       0x88ull,  0x349A04Aull },
        {"CAR_HEAD_CENTER",     0x8cull,  0x358E28Aull },
        {"IN_GAME_MENU_LEFT",   0x90ull,  0x36824CAull },
        {"IN_GAME_MENU_RIGHT",  0x94ull,  0x377670Aull },
        {"IN_GAME_MENU_UP",     0x98ull,  0x386A94Aull },
        {"IN_GAME_MENU_DOWN",   0x9cull,  0x395EB8Aull },
        {"WINDOWS",             0xa0ull,  0x35694B2ull },
        {"MAP",                 0xa4ull,  0x38E94A2ull },
        {"MAP_ZOOM",            0xa8ull,  0x3996A12ull },
        {"CHRONOPACK",          0xacull,  0x3B2BE72ull },
        {"DRIVING_HELP",        0xb0ull,  0x34333C2ull },
        {"FREERIDE_PLAYERS",    0xb4ull,  0x334B4D2ull },
        {"MENU_LEFT",           0xb8ull,  0x33750CAull },
        {"MENU_RIGHT",          0xbcull,  0x346930Aull },
        {"MENU_UP",             0xc0ull,  0x355D54Aull },
        {"MENU_DOWN",           0xc4ull,  0x365178Aull },
        {"MENU_VALIDATE",       0xc8ull,  0x36A91E2ull },
        {"MENU_BACK",           0xccull,  0x38A00C2ull },
        {"MENU_QUIT",           0xd0ull,  0x39C477Full },
        {"MENU_PAUSE",          0xd4ull,  0x3430CB2ull },
        {"MENU_SORT_INSERT",    0xd8ull,  0x3B815A2ull },
        {"MENU_OPTION_1",       0xdcull,  0x37459CAull },
        {"MENU_OPTION_2",       0xe0ull,  0x3839C0Aull },
        {"MENU_OPTION_3",       0xe4ull,  0x392DE4Aull },
        {"MENU_OPTION_4",       0xe8ull,  0x3A2208Aull },
        {"MENU_SORT_LEFT",      0xecull,  0x3C0A50Aull },
        {"MENU_SORT_RIGHT",     0xf0ull,  0x3B162CAull },
        {"MAP_LEFT",            0xf4ull,  0x338D76Aull },
        {"MAP_RIGHT",           0xf8ull,  0x34819AAull },
        {"MAP_UP",              0xfcull,  0x3575BEAull },
        {"MAP_DOWN",            0x100ull, 0x3669E2Aull },
        {"MAP_CURSOR_LEFT",     0x104ull, 0x33750CAull },
        {"MAP_CURSOR_RIGHT",    0x108ull, 0x346930Aull },
        {"MAP_CURSOR_DOWN",     0x10cull, 0x365178Aull },
        {"MAP_CURSOR_UP",       0x110ull, 0x355D54Aull },
        {"RADIO_OPEN_CLOSE",    0x114ull, 0x3BC8272ull },
        {"RADIO_VOL_MORE",      0x118ull, 0x3A52DCAull },
        {"RADIO_VOL_LESS",      0x11cull, 0x3B4700Aull },
        {"RADIO_CHAN_R",        0x120ull, 0x3C3B24Aull },
        {"FRIEND_REQUEST",      0x124ull, 0x34B26EAull },
        {"CHAT",                0x128ull, 0x35A692Aull },
        // OTDU_ADDITION: labels are port strings (see port_strings.cpp)
        {"CAR_HEADLIGHTS",      0x12cull, 2026000501ull},
        {"CAR_INDICATOR_LEFT",  0x130ull, 2026000502ull},
        {"CAR_INDICATOR_RIGHT", 0x134ull, 2026000503ull},
        {"CAR_HAZARDS",         0x138ull, 2026000504ull},
        {"WALK_FORWARD",        0x13cull, 2026000505ull},
        {"WALK_BACKWARD",       0x140ull, 2026000506ull},
        {"WALK_LEFT",           0x144ull, 2026000507ull},
        {"WALK_RIGHT",          0x148ull, 2026000508ull},
        {"WALK_RUN",            0x14cull, 2026000509ull},
        {"WALK_CROUCH",         0x150ull, 2026000510ull},
        {"WALK_INTERACT",       0x154ull, 2026000511ull},
        {"WALK_LOOK_LEFT",      0x158ull, 2026000512ull},
        {"WALK_LOOK_RIGHT",     0x15cull, 2026000513ull},
        {"WALK_LOOK_UP",        0x160ull, 2026000514ull},
        {"WALK_LOOK_DOWN",      0x164ull, 2026000515ull},
};

class edDev : public edBase {
public:
    edDev();
    ~edDev();

    int32_t initialize() override;
    void destroy() override;

    int32_t createDevices();

    void writeToReplayBuffer( uint8_t *param_3, uint32_t param_2 );
    void readFromReplayBuffer( uint8_t *ppOut, uint32_t size );

    void disableAllDevices();

    int32_t getDeviceID( const std::string &param_1, const int32_t param_2 );
    Device *getDevice( eDeviceType param_1, int32_t param_2 );
    Device *getDeviceByGUID( const edGUID &guid );
    Device *getDevice( eDeviceType param_1,
                       eDeviceSpecialization param_2,
                       int32_t param_3 );

    void tick( float param_1 );

    // OTDU_ADDITION: joystick hotplug (DirectInput devices were only
    // enumerated at boot)
    void queueJoystickEvent( const uint32_t joystickID, const bool bConnected );
    bool popJoystickEvent( uint32_t &outJoystickID, bool &bOutConnected );
    DeviceJoystick *connectJoystick( const uint32_t joystickID );
    DeviceJoystick *findJoystick( const uint32_t joystickID );
    DeviceJoystick *getConnectedJoystick( const uint32_t index );
    void disconnectJoystick( DeviceJoystick *pJoystick );

public:
    uint32_t NumMouse;
    uint32_t NumKeyboard;
    uint32_t NumJoystick;

    uint32_t MaxNumKeyboard;
    uint32_t MaxNumMouse;
    uint32_t MaxNumJoystick;
    uint32_t MaxNumActions;

    uint32_t NumDevices;

    Device **ppDevices;
    DeviceAction *pActions;

    uint32_t ReplayBufferSize;
    uint8_t *pReplayBuffer;
    uint8_t *pReplayBufferPtr;

    DeviceMouse *pDevicesMouse;
    DeviceKeyboard *pDevicesKeyboard;
    DeviceJoystick *pDevicesJoystick;

private:
    struct JoystickEvent {
        uint32_t JoystickID;
        bool bConnected;
    };

    std::vector<JoystickEvent> pendingJoystickEvents;

private:
    int32_t getJoystickSlot( const DeviceJoystick *pJoystick ) const;

    DeviceMouse *allocateMouse( int32_t param_1 );
    DeviceKeyboard *allocateKeyboard( int32_t param_1 );
    DeviceJoystick *allocateJoystick( int32_t param_1 );

    bool releaseDevices();
};

extern int32_t gActionExclusions[32];

extern edDev gEdDev;
extern edDev *gpEdDev;

void FUN_008963e0( const char *pChannelName,
                   const char *pDeviceName,
                   uint8_t deviceIndex,
                   bool bInverted,
                   bool bCombination,
                   int8_t category,
                   uint8_t exclusionGroup,
                   const char *pActionName );

void InitializeDeviceMapping();
