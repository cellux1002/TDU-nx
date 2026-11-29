#include "shared.h"
#include "gs_config.h"

#include "core/logger.h"

#include "input/ed_dev.h"
#include "input/gs_device.h"
#include "input/input_device.h"

#include "player_data/gs_playerdata.h"
#include "render/camera/gs_camera.h"

static constexpr float kMphToMs = 0.44694445f; // DAT_00f41860

void GSConfig::registerDeviceCommands() {
    registerCommand( "USEAUTOMATIC", [&]( const char *pArg ) {
        // FUN_009878b0
        if ( pPlayerConfig == nullptr || NbMaxPlayers < 1 ) {
            return;
        }
        pPlayerConfig[0].bUseAutomatic = atoi( pArg ) != 0;
    } );

    registerCommand( "ADDACTION", [&]( const char *pArg ) {
        // FUN_00988c30
        // 0            1                       2    3. 4.       5           6
        // 7     8   9
        // AddAction	"CAR_ACCEL"				"ALL"	 1
        // "A"		"Keyboard"	"0"		"UP"  ??? ???
        std::string argStr( pArg );
        size_t it = 0;

        std::string actionName = ParseString( argStr, it );
        std::string playerName = ParseString( argStr, it );
        int32_t iVar11 = ParseInteger( argStr, it );
        std::string actionChannelName = ParseString( argStr, it );
        std::string deviceName = ParseString( argStr, it );
        std::string deviceIndexName = ParseString( argStr, it );
        std::string unk2 = ParseString( argStr, it );

        int32_t playerIndex = 0;
        int32_t numPlayers = gpConfig->NbMaxPlayers - 1;
        if ( playerName != "ALL" ) {
            numPlayers = std::stoi( playerName );
            playerIndex = numPlayers;
        }

        bool bAllDevice = true;
        uint32_t deviceIndex = 0;
        if ( deviceIndexName != "ALL" ) {
            bAllDevice = false;
            deviceIndex = std::stoi( deviceIndexName );
        }

        uint8_t uVar6 = 0x0;
        bool bVar15 = false;
        if ( HasRemainingArg( argStr, it ) ) {
            uVar6 = ( ParseInteger( argStr, it ) != 0 ) ? 1 : 0;
        }
        if ( HasRemainingArg( argStr, it ) ) {
            bVar15 = ParseInteger( argStr, it ) != 0;
        }

        if ( playerIndex <= numPlayers ) {
            int32_t local_134 = -1;
            int32_t iVar13 = local_134;
            do {
                if ( bAllDevice ) {
                    deviceIndex = playerIndex;
                }
                PlayerConfiguration &pPVar4 = pPlayerConfig[playerIndex];
                int32_t iVar10 = pPVar4.NumActions;

                for ( int32_t iVar12 = 0; iVar12 < iVar10; iVar12++ ) {
                    DeviceAction &piVar14 = pPVar4.pActions[iVar12];
                    if ( ( local_134 == -1 ) &&
                         strncmp( piVar14.pName, "Unamed", 32 ) == 0 ) {
                        local_134 = iVar12;
                    }

                    iVar13 = iVar12;
                    if ( actionName == piVar14.pName ) {
                        break;
                    }

                    iVar13 = local_134;
                }

                if ( iVar13 >= 0 && actionName.length() < 0x20 ) {
                    strncpy( pPVar4.pActions[iVar13].pName, actionName.c_str(),
                             actionName.length() + 1 );
                }

                iVar10 = gEdDev.getDeviceID( deviceName, deviceIndex );
                Device *peVar5 = nullptr;
                if ( ( iVar10 < 0 ) || ( peVar5 = gEdDev.ppDevices[iVar10],
                                         peVar5 == nullptr ) ) {
                    if ( local_134 >= 0 && actionName.length() < 0x20 ) {
                        strncpy( pPVar4.pActions[local_134].pName,
                                 actionName.c_str(), actionName.length() + 1 );
                    }
                } else {
                    // (**(code **)(peVar5->lpVtbl + 0x14))(local_100); //
                    // DInput8 GetDeviceInfo
                    iVar10 = peVar5->getChannelIndex( unk2 );

                    InputChannel *peVar9 = nullptr;
                    if ( ( -1 < iVar13 ) && ( -1 < iVar10 ) &&
                         iVar10 < (int32_t)peVar5->getNumChannels() ) {
                        peVar9 = &peVar5->getChannels()[iVar10];
                        // (**(code **)(peVar5->lpVtbl +
                        // 0x18))(local_100,peVar9); // DInput8 Retrieves
                        // something for the active channel??
                        pPVar4.pActions[iVar13].addChannel( uVar6, bVar15,
                                                            peVar9 );
                    }
                }
                playerIndex++;
            } while ( playerIndex <= numPlayers );
        }

        uint8_t cVar3 = actionChannelName[0];
        FUN_008963e0( unk2.c_str(), deviceName.c_str(),
                      uint8_t( ( bAllDevice - 1U ) & deviceIndex ), uVar6 != 0,
                      bVar15, int8_t( iVar11 ), uint8_t( cVar3 - 0x41 ),
                      actionName.c_str() );
    } );

    registerCommand( "ADDACTIONAND", [&]( const char *pArg ) {
        // FUN_009889d0
        // AddActionAnd "ACTION" "PLAYER" "DEVICE" "DEVICE_INDEX" "CHANNEL"
        // [INVERTED] [COMBINATION]
        std::string argStr( pArg );
        size_t it = 0;

        std::string actionName = ParseString( argStr, it );
        std::string playerName = ParseString( argStr, it );
        std::string deviceName = ParseString( argStr, it );
        std::string deviceIndexName = ParseString( argStr, it );
        std::string channelName = ParseString( argStr, it );

        bool bInverted = false;
        bool bCombination = false;
        if ( HasRemainingArg( argStr, it ) ) {
            bInverted = ParseInteger( argStr, it ) != 0;
        }
        if ( HasRemainingArg( argStr, it ) ) {
            bCombination = ParseInteger( argStr, it ) != 0;
        }

        int32_t playerIndex = 0;
        int32_t lastPlayerIndex = NbMaxPlayers - 1;
        if ( playerName != "ALL" ) {
            playerIndex = atoi( playerName.c_str() );
            lastPlayerIndex = playerIndex;
        }

        const bool bAllDevice = ( deviceIndexName == "ALL" );
        int32_t deviceIndex =
            bAllDevice ? 0 : atoi( deviceIndexName.c_str() );

        for ( ; playerIndex <= lastPlayerIndex; playerIndex++ ) {
            if ( bAllDevice ) {
                deviceIndex = playerIndex;
            }

            PlayerConfiguration &playerConfig = pPlayerConfig[playerIndex];

            int32_t actionIndex = -1;
            int32_t freeActionIndex = -1;
            for ( uint32_t i = 0; i < playerConfig.NumActions; i++ ) {
                const DeviceAction &action = playerConfig.pActions[i];
                if ( freeActionIndex == -1 && action.NumAddedChannels == 0 ) {
                    freeActionIndex = int32_t( i );
                }
                if ( actionName == action.pName ) {
                    actionIndex = int32_t( i );
                    break;
                }
            }

            const int32_t deviceID =
                gEdDev.getDeviceID( deviceName, deviceIndex );
            if ( deviceID < 0 ) {
                continue;
            }
            Device *pDevice = gEdDev.ppDevices[deviceID];
            if ( pDevice == nullptr ) {
                continue;
            }
            const int32_t channelIndex =
                pDevice->getChannelIndex( channelName );
            if ( channelIndex < 0 ||
                 channelIndex >= int32_t( pDevice->getNumChannels() ) ) {
                continue;
            }

            if ( actionIndex == -1 ) {
                actionIndex = freeActionIndex;
            }
            if ( actionIndex < 0 ) {
                continue;
            }

            DeviceAction &action = playerConfig.pActions[actionIndex];
            if ( actionName.length() < sizeof( action.pName ) ) {
                strncpy( action.pName, actionName.c_str(),
                         sizeof( action.pName ) );
            }
            action.addChannel( bInverted, bCombination,
                               &pDevice->getChannels()[channelIndex] );
            action.bIndividualAction = 1;
            action.InputInterpolationMode = 3;
        }
    } );

    registerCommand( "SETINVERTMOUSE", [&]( const char *pArg ) {
        // FUN_00985800
        bInvertMouse = ( strncmp( pArg, "TRUE", strlen( "TRUE" ) ) == 0 );
    } );

    registerCommand( "ACTIONSEXCLUSIONS", [&]( const char *pArg ) {
        // FUN_00985840
        OTDU_ASSERT( pArg );

        const char *pcVar2 = pArg;
        while ( *pcVar2 != '\0' ) {
            int32_t iVar4 = *pcVar2 + -0x41;
            int32_t iVar5 = pcVar2[1] + -0x41;
            pcVar2 += 2;

            while ( *pcVar2 == ' ' ) {
                pcVar2++;
            }
            if ( ( ( ( -1 < iVar4 ) && ( iVar4 < 0x20 ) ) && ( -1 < iVar5 ) ) &&
                 ( iVar5 < 0x20 ) ) {
                gActionExclusions[iVar4] =
                    gActionExclusions[iVar4] | 1 << ( (int8_t)iVar5 & 0x1f );
                gActionExclusions[iVar5] =
                    gActionExclusions[iVar5] | 1 << ( (int8_t)iVar4 & 0x1f );
            }
        }
    } );

    registerCommandFloat( "FFB_FACTOR", &gFFBFactor ); // FUN_009859b0

    registerCommand( "FFB_SLIPANGLE", [&]( const char *pArg ) {
        // FUN_00985980
        std::string argStr( pArg );
        size_t it = 0;

        int32_t index = ParseInteger( argStr, it );
        float slipAngle = ParseFloat( argStr, it );
        float factor = ParseFloat( argStr, it );

        if ( index >= 0 && index < 3 ) {
            gFFBSlipAngle[index][0] = slipAngle;
            gFFBSlipAngle[index][1] = factor;
        }
    } );

    registerCommand( "FFB_SPEEDFACTOR", [&]( const char *pArg ) {
        // FUN_00985940
        std::string argStr( pArg );
        size_t it = 0;

        int32_t index = ParseInteger( argStr, it );
        float speedMph = ParseFloat( argStr, it );
        float factor = ParseFloat( argStr, it );

        if ( index >= 0 && index < 4 ) {
            gFFBSpeedFactor[index][0] = speedMph * kMphToMs;
            gFFBSpeedFactor[index][1] = factor;
        }
    } );

    registerCommand( "FFB_LOADFROMACCEL", [&]( const char *pArg ) {
        // FUN_00985900
        std::string argStr( pArg );
        size_t it = 0;

        gFFBLoadFromAccel[0] = ParseFloat( argStr, it );
        gFFBLoadFromAccel[1] = ParseFloat( argStr, it );
        gFFBLoadFromAccel[2] = ParseFloat( argStr, it );
    } );

    registerCommand( "FFB_LOADFACTOR", [&]( const char *pArg ) {
        // FUN_009858c0
        std::string argStr( pArg );
        size_t it = 0;

        gFFBLoadFactor[0] = ParseFloat( argStr, it );
        gFFBLoadFactor[1] = ParseFloat( argStr, it );
        gFFBLoadFactor[2] = ParseFloat( argStr, it );
    } );

    registerCommandFloat( "STEERINGDEADZONE",
                          &gSteeringDeadZone );               // FUN_009857e0
    registerCommandFloat( "BRAKEDEADZONE", &gBrakeDeadZone ); // FUN_009857a0
    registerCommandFloat( "STEERINGTURN", &gSteeringTurn );   // FUN_00985700
    registerCommandFloat( "STEERINGLINEARITY",
                          &gSteeringLinearity ); // FUN_00985720
    registerCommand( "CAMERADEADZONE", [&]( const char *pArg ) {
        // FUN_00985760
        gpCamera->setDeadZone( static_cast<float>( atof( pArg ) ) );
    } );

    registerCommand( "INVERTACCEL", [&]( const char *pArg ) {
        // FUN_00985790
        // NOP
    } );

    registerCommand( "INVERTBRAKE", [&]( const char *pArg ) {
        // FUN_00985780
        // NOP
    } );

    registerCommand( "PEDALSSEPARATED", [&]( const char *pArg ) {
        // FUN_00985740
        gPedalsSeparated = atoi( pArg ) != 0;
    } );

    registerCommand( "DEFAULTSENSITIVITY", [&]( const char *pArg ) {
        // FUN_00984720
        gDefaultSensitivity = atoi( pArg );
    } );

    registerCommand( "DEFAULTSEATPOSITION", [&]( const char *pArg ) {
        // FUN_009846f0
        std::string argStr( pArg );
        size_t it = 0;

        gSeatPosition[0] = ParseFloat( argStr, it );
        gSeatPosition[1] = ParseFloat( argStr, it );
    } );

    registerCommand( "HEADTRACKINGUDP", [&]( const char *pArg ) {
        // OTDU_ADDITION: HeadTrackingUDP "127.0.0.1" 4242
        std::string argStr( pArg );
        size_t it = 0;

        std::string address = ParseString( argStr, it );
        int32_t port = ParseInteger( argStr, it );
        if ( port <= 0 || port > 0xffff ) {
            OTDU_LOG_WARN( "HeadTrackingUDP: invalid port %d\n", port );
            return;
        }
        gpDevice->setHeadTrackingEndpoint( address.c_str(), (uint16_t)port );
    } );

    registerCommand( "ACCELDEADZONE", [&]( const char *pArg ) {
        // FUN_009857c0
        gAccelDeadZone = static_cast<float>( atof( pArg ) );
    } );
}
