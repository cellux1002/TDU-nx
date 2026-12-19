#include "shared.h"
#include "switch_dbg.h"
#include "ed_dev.h"

#include "input/devices/joystick.h"
#include "input/devices/keyboard.h"
#include "input/devices/mouse.h"

#include <SDL3/SDL.h>

static constexpr const char *kEdDevName = "edDev"; // DAT_00f3e9f0

static constexpr const char *kEdDevBuildDate = "Apr  6 2007"; // DAT_00f3e9f8
static constexpr const char *kEdDevBuildTime = "09:48:05";    // DAT_00f3ea04

edDev gEdDev = {};        // DAT_00fa9d30
edDev *gpEdDev = nullptr; // DAT_010e8064

static int32_t gNumPCOptionMapping = 0;         // DAT_010e7544
static PCOptionMapping gPCOptionMapping[0x100]; // DAT_014c0308

int32_t GetNumPCOptionMapping() { return gNumPCOptionMapping; }

PCOptionMapping *GetPCOptionMapping( const int32_t index ) {
    if ( index < 0 || index >= gNumPCOptionMapping ) {
        return nullptr;
    }
    return &gPCOptionMapping[index];
}

PCOptionMapping *FindPCOptionMapping( const char *pActionName ) {
    // FUN_00895f90
    for ( int32_t i = 0; i < gNumPCOptionMapping; i++ ) {
        if ( StringNCmpI( pActionName, gPCOptionMapping[i].pActionName,
                          0x20 ) == 0 ) {
            return &gPCOptionMapping[i];
        }
    }

    return gPCOptionMapping;
}

bool IsRemappableAction( const char *pActionName ) {
    // FUN_00895f40
    for ( int32_t i = 0; i < gNumPCOptionMapping; i++ ) {
        if ( StringNCmpI( pActionName, gPCOptionMapping[i].pActionName,
                          0x20 ) == 0 ) {
            return true;
        }
    }

    return false;
}

static uint64_t GetActionID( const char *param_1 ) {
    // FUN_009855a0
    for ( int32_t i = 0; i < kNumInputActionBindings; i++ ) {
        if ( strcmp( kInputActionBindings[i].pName, param_1 ) == 0 ) {
            return kInputActionBindings[i].Hashcode;
        }
    }
    return 0ull;
}

int32_t gActionExclusions[32] = {
    // DAT_010e7548
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
};

edDev::edDev()
    : edBase( kEdDevName, 1, 1, 5 ),
      NumMouse( 0 ),
      NumKeyboard( 0 ),
      NumJoystick( 0 ),
      MaxNumKeyboard( 1 ),
      MaxNumMouse( 1 ),
      MaxNumJoystick( 1 ),
      MaxNumActions( 0 ),
      NumDevices( 0 ),
      ppDevices( nullptr ),
      pActions( nullptr ),
      ReplayBufferSize( 0 ),
      pReplayBuffer( nullptr ),
      pReplayBufferPtr( nullptr ),
      pDevicesMouse( nullptr ),
      pDevicesKeyboard( nullptr ),
      pDevicesJoystick( nullptr ),
      pendingJoystickEvents() {
    // FUN_009e4310
    buildDate = kEdDevBuildDate;
    buildTime = kEdDevBuildTime;

    gpEdDev = this;
}

edDev::~edDev() {
    // FUN_00433b90
    gpEdDev = nullptr;
}

int32_t edDev::initialize() {
    // FUN_00433bc0
    NumDevices = MaxNumJoystick + MaxNumKeyboard + MaxNumMouse;
    ppDevices = new ( TestDrive::Alloc( sizeof( Device * ) * NumDevices ) )
        Device *[NumDevices];
    pActions =
        new ( TestDrive::Alloc( sizeof( DeviceAction ) * MaxNumActions ) )
            DeviceAction[MaxNumActions];

    memset( ppDevices, 0, sizeof( Device * ) * NumDevices );

    int32_t iVar4 = createDevices();
    if ( iVar4 != 0 ) {
        for ( uint32_t i = 0; i < NumDevices; i++ ) {
            if ( ppDevices[i] != nullptr ) {
                ppDevices[i]->postDeviceCreation();
            }
        }

        if ( ReplayBufferSize != 0 ) {
            pReplayBuffer = (uint8_t *)TestDrive::Alloc( ReplayBufferSize );
            pReplayBufferPtr = pReplayBuffer;
        }

        bEnabled = true;

        return 0;
    }

    return 1;
}

void edDev::destroy() {
    // FUN_00433ca0
    releaseDevices();
    ppDevices = nullptr;
    pActions = nullptr;
    NumDevices = 0;
    pReplayBuffer = nullptr;
}

int32_t edDev::createDevices() {
    // FUN_00435210
    NumMouse = MaxNumMouse;
    NumKeyboard = MaxNumKeyboard;
    NumJoystick = MaxNumJoystick;

    // Replaces DInput8 instance creation check (AFAIK SDL does not expose a way
    // to check if the input subsystem is available so that's the best thing we
    // can do).
    SwDbg( "edDev::createDevices: SDL_Has* checks...\n" );
    if ( !SDL_HasMouse() && !SDL_HasKeyboard() && !SDL_HasJoystick() &&
         !SDL_HasGamepad() ) {
        SwDbg( "edDev::createDevices: no sdl input -> 0\n" );
        return 0;
    }
    SwDbg( "edDev::createDevices: sdl input ok\n" );

    NumDevices = 0;
    Device **pDevicesIt = ppDevices;

    if ( MaxNumMouse != 0 ) {
        pDevicesMouse = allocateMouse( MaxNumMouse );
        for ( uint32_t i = 0; i < MaxNumMouse; i++ ) {
            bool bVar4 = pDevicesMouse[i].initialize();
            if ( !bVar4 ) {
                *pDevicesIt = nullptr;
            } else {
                *pDevicesIt = &pDevicesMouse[i];
            }
            pDevicesIt++;
        }
    }

    if ( MaxNumKeyboard != 0 ) {
        pDevicesKeyboard = allocateKeyboard( MaxNumKeyboard );
        for ( uint32_t i = 0; i < MaxNumKeyboard; i++ ) {
            bool bVar4 = pDevicesKeyboard[i].initialize();
            if ( !bVar4 ) {
                *pDevicesIt = nullptr;
            } else {
                *pDevicesIt = &pDevicesKeyboard[i];
            }
            pDevicesIt++;
        }
    }

    if ( MaxNumJoystick != 0 ) {
        pDevicesJoystick = allocateJoystick( MaxNumJoystick );

        // FUN_00435160 (inlined)
        int32_t numJoysticksConnected = 0;
        SwDbg( "edDev::createDevices: SDL_GetJoysticks...\n" );
        SDL_JoystickID *pConnectedJoysticks =
            SDL_GetJoysticks( &numJoysticksConnected );
        SwDbg( "edDev::createDevices: SDL_GetJoysticks -> %d\n",
               numJoysticksConnected );
        if ( numJoysticksConnected != 0 ) {
            OTDU_ASSERT( pConnectedJoysticks );

            // OTDU_ADDITION
            SortSiblingJoystickCollections( pConnectedJoysticks,
                                            numJoysticksConnected );

            if ( numJoysticksConnected > int32_t( MaxNumJoystick ) ) {
                numJoysticksConnected = int32_t( MaxNumJoystick );
            }

            for ( int32_t i = 0; i < numJoysticksConnected; i++ ) {
                bool bVar4 =
                    pDevicesJoystick[i].initialize( pConnectedJoysticks[i] );
                if ( !bVar4 ) {
                    *pDevicesIt = nullptr;
                } else {
                    *pDevicesIt = &pDevicesJoystick[i];
                }
                pDevicesIt++;
            }

            SDL_free( pConnectedJoysticks );
        }
    }

    NumDevices = NumMouse + NumKeyboard + NumJoystick;

    return 1;
}

void edDev::writeToReplayBuffer( uint8_t *param_3, uint32_t param_2 ) {
    // FUN_00433d10
    if ( ( pReplayBufferPtr - pReplayBuffer ) + param_2 < ReplayBufferSize ) {
        memcpy( pReplayBufferPtr, param_3, param_2 );
        pReplayBufferPtr += param_2;
    }
}

void edDev::readFromReplayBuffer( uint8_t *ppOut, uint32_t size ) {
    // FUN_00433cd0
    if ( ( pReplayBufferPtr - pReplayBuffer ) + size < ReplayBufferSize ) {
        memcpy( ppOut, pReplayBufferPtr, size );
        pReplayBufferPtr += size;
    }
}

void edDev::disableAllDevices() {
    // FUN_00433dc0
    for ( uint32_t i = 0; i < NumDevices; i++ ) {
        if ( ppDevices[i] != nullptr ) {
            ppDevices[i]->setDisabled();
        }
    }
}

int32_t edDev::getDeviceID( const std::string &param_1,
                            const int32_t param_2 ) {
    // FUN_00433e50
    int32_t local_8 = 0;
    for ( uint32_t i = 0; i < NumDevices; i++ ) {
        if ( ppDevices[i] != nullptr ) {
            if ( param_1 == ppDevices[i]->getName() ) {
                if ( local_8 == param_2 ) {
                    return i;
                }

                local_8++;
            }
        }
    }

    return -1;
}

Device *edDev::getDeviceByGUID( const edGUID &guid ) {
    // FUN_0097fca0
    for ( uint32_t i = 0; i < NumDevices; i++ ) {
        Device *pDevice = ppDevices[i];
        const edGUID deviceGUID = ( pDevice != nullptr )
                                      ? pDevice->getInstanceGUID()
                                      : kGUIDJoystick;
        if ( deviceGUID == guid ) {
            return pDevice;
        }
    }

    return nullptr;
}

Device *edDev::getDevice( eDeviceType param_1, int32_t param_2 ) {
    // FUN_00433df0
    int32_t typeIndex = 0;
    for ( uint32_t i = 0; i < NumDevices; i++ ) {
        if ( ppDevices[i] != nullptr ) {
            if ( param_1 == ppDevices[i]->getType() ) {
                if ( typeIndex == param_2 ) {
                    return ppDevices[i];
                } else {
                    typeIndex++;
                }
            }
        }
    }

    return nullptr;
}

Device *edDev::getDevice( eDeviceType param_1,
                          eDeviceSpecialization param_2,
                          int32_t param_3 ) {
    // FUN_00433f40
    int32_t matchIndex = 0;
    for ( uint32_t i = 0; i < NumDevices; i++ ) {
        if ( ppDevices[i] == nullptr ) {
            continue;
        }

        if ( param_1 != ppDevices[i]->getType() ) {
            continue;
        }

        if ( param_2 != ppDevices[i]->getSpecialization() ) {
            continue;
        }

        if ( matchIndex == param_3 ) {
            return ppDevices[i];
        }

        matchIndex++;
    }

    return nullptr;
}

void edDev::tick( float param_1 ) {
    // FUN_00433d50
    for ( uint32_t i = 0; i < NumDevices; i++ ) {
        if ( ppDevices[i] != nullptr ) {
            ppDevices[i]->sampleData( param_1 );
        }
    }

    for ( uint32_t i = 0; i < MaxNumActions; i++ ) {
        if ( pActions[i].NumChannels != 0 ) {
            pActions[i].tick( param_1 );
        }
    }
}

void edDev::queueJoystickEvent( const uint32_t joystickID,
                                const bool bConnected ) {
    pendingJoystickEvents.push_back( { joystickID, bConnected } );
}

bool edDev::popJoystickEvent( uint32_t &outJoystickID, bool &bOutConnected ) {
    if ( pendingJoystickEvents.empty() ) {
        return false;
    }

    outJoystickID = pendingJoystickEvents.front().JoystickID;
    bOutConnected = pendingJoystickEvents.front().bConnected;
    pendingJoystickEvents.erase( pendingJoystickEvents.begin() );
    return true;
}

int32_t edDev::getJoystickSlot( const DeviceJoystick *pJoystick ) const {
    if ( pDevicesJoystick == nullptr || pJoystick < pDevicesJoystick ||
         pJoystick >= pDevicesJoystick + MaxNumJoystick ) {
        return -1;
    }

    // Joysticks come after the mice and keyboards (see createDevices)
    return int32_t( MaxNumMouse + MaxNumKeyboard ) +
           int32_t( pJoystick - pDevicesJoystick );
}

DeviceJoystick *edDev::connectJoystick( const uint32_t joystickID ) {
    // SDL also reports the joysticks enumerated by createDevices
    if ( ppDevices == nullptr || findJoystick( joystickID ) != nullptr ) {
        return nullptr;
    }

    for ( uint32_t i = 0; i < MaxNumJoystick; i++ ) {
        DeviceJoystick &joystick = pDevicesJoystick[i];
        const int32_t slot = getJoystickSlot( &joystick );
        if ( ppDevices[slot] != nullptr ) {
            continue;
        }

        if ( !joystick.initialize( SDL_JoystickID( joystickID ) ) ) {
            joystick.shutdown();
            return nullptr;
        }

        joystick.postDeviceCreation();
        ppDevices[slot] = &joystick;
        return &joystick;
    }

    OTDU_LOG_WARN( "No free joystick slot for '%s' (NbMaxJoysticks = %u)\n",
                   SDL_GetJoystickNameForID( SDL_JoystickID( joystickID ) ),
                   MaxNumJoystick );
    return nullptr;
}

DeviceJoystick *edDev::findJoystick( const uint32_t joystickID ) {
    if ( ppDevices == nullptr ) {
        return nullptr;
    }

    for ( uint32_t i = 0; i < MaxNumJoystick; i++ ) {
        DeviceJoystick *pJoystick = getConnectedJoystick( i );
        if ( pJoystick != nullptr &&
             pJoystick->getJoystickID() == SDL_JoystickID( joystickID ) ) {
            return pJoystick;
        }
    }

    return nullptr;
}

DeviceJoystick *edDev::getConnectedJoystick( const uint32_t index ) {
    if ( ppDevices == nullptr || index >= MaxNumJoystick ) {
        return nullptr;
    }

    DeviceJoystick &joystick = pDevicesJoystick[index];
    return ( ppDevices[getJoystickSlot( &joystick )] == &joystick ) ? &joystick
                                                                    : nullptr;
}

void edDev::disconnectJoystick( DeviceJoystick *pJoystick ) {
    const int32_t slot = getJoystickSlot( pJoystick );
    if ( slot < 0 ) {
        return;
    }

    ppDevices[slot] = nullptr;
    pJoystick->shutdown();
}

DeviceMouse *edDev::allocateMouse( int32_t param_1 ) {
    // FUN_00435ac0
    return new ( TestDrive::Alloc( sizeof( DeviceMouse ) * param_1 ) )
        DeviceMouse[param_1]();
}

DeviceKeyboard *edDev::allocateKeyboard( int32_t param_1 ) {
    // FUN_00435b60
    return new ( TestDrive::Alloc( sizeof( DeviceKeyboard ) * param_1 ) )
        DeviceKeyboard[param_1]();
}

DeviceJoystick *edDev::allocateJoystick( int32_t param_1 ) {
    // FUN_00435be0
    return new ( TestDrive::Alloc( sizeof( DeviceJoystick ) * param_1 ) )
        DeviceJoystick[param_1]();
}

bool edDev::releaseDevices() {
    // FUN_00435350
    // NOTE: Does not include DirectInput release logic
    if ( ppDevices != nullptr ) {
        for ( uint32_t i = 0; i < NumDevices; i++ ) {
            if ( ppDevices[i] != nullptr ) {
                ppDevices[i]->setDisabled();
                ppDevices[i]->freeChannels();
            }
        }
        TestDrive::Free( ppDevices );
    }

    if ( pDevicesMouse != nullptr ) {
        TestDrive::Free( pDevicesMouse );
        pDevicesMouse = nullptr;
    }

    if ( pDevicesKeyboard != nullptr ) {
        TestDrive::Free( pDevicesKeyboard );
        pDevicesKeyboard = nullptr;
    }

    if ( pDevicesJoystick != nullptr ) {
        TestDrive::Free( pDevicesJoystick );
        pDevicesJoystick = nullptr;
    }

    if ( pActions != nullptr ) {
        TestDrive::Free( pActions );
    }

    if ( pReplayBuffer != nullptr ) {
        TestDrive::Free( pReplayBuffer );
        pReplayBufferPtr = nullptr;
    }

    return true;
}

void FUN_008963e0( const char *pChannelName,
                   const char *pDeviceName,
                   uint8_t deviceIndex,
                   bool bInverted,
                   bool bCombination,
                   int8_t category,
                   uint8_t exclusionGroup,
                   const char *pActionName ) {
    // FUN_008963e0
    if ( gNumPCOptionMapping >= 0x100 ) {
        return;
    }

    PCOptionMapping &entry = gPCOptionMapping[gNumPCOptionMapping];
    gNumPCOptionMapping++;
    strncpy( entry.pActionName, pActionName, 0x20 );
    strncpy( entry.pCurrentChannel, pChannelName, 0x20 );
    strncpy( entry.pCurrentDevice, pDeviceName, 0x20 );

    entry.DeviceIndex = deviceIndex;
    entry.Unknown1 = bInverted;
    entry.Unknown2 = bCombination;
    entry.Category = category;

    entry.Unknown4 = exclusionGroup;

    entry.ActionID = GetActionID( pActionName );
}

void InitializeDeviceMapping() {
    // FUN_00896160
    gNumPCOptionMapping = 0;
    for ( int32_t i = 0; i < 0x100; i++ ) {
        PCOptionMapping &entry = gPCOptionMapping[i];
        memset( entry.pActionName, 0, 0x20 * sizeof( char ) );
        memset( entry.pCurrentChannel, 0, 0x20 * sizeof( char ) );
        memset( entry.pCurrentDevice, 0, 0x20 * sizeof( char ) );

        entry.DeviceIndex = 0u;
        entry.Unknown1 = false;
        entry.Unknown2 = false;
        entry.Category = 0;
        entry.Unknown4 = 0u;

        entry.ActionID = 0;
    }
}
