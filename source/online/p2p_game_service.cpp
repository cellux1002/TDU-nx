#include "shared.h"
#include "p2p_game_service.h"
#include "p2p_replication_stats.h"

#include "core/units.h"
#include "online/lobby_network_service.h"
#include "game/mission/gm_mission.h"
#include "game/lobby/gm_lobby.h"
#include "game/lobby/mng_lobby.h"

#include "core/ed_store.h"

#include <atomic>
#include <cmath>
#include <limits>
#include "core/locale.h"
#include "core/time.h"
#include "ed_net_gamespy_manager.h"
#include "game/vehicle/car_state.h"
#include "online/net/ed_net_config.h"
#include "online/net/ed_net_dbgcom.h"
#include "online/net/ed_net_news.h"
#include "flash/mng_flash_localize.h"
#include "physics/vehicle/physics_vehicle.h"
#include "gs_timer.h"
#include "core/maths_helper.h"
#include "database/gs_database.h"
#include "game/avatar/avatar_configuration.h"
#include "game/avatar/gs_avatar.h"
#include "game/scenaric/entity/entity_driver.h"
#include "game/vehicle/car_desc.h"
#include "game/vehicle/vehicle_car.h"
#include "online/gs_online.h"
#include "online/mng_chat.h"
#include "online/net/ed_net_rpc.h"
#include "physics/gs_physics.h"
#include "player_data/achievements_data.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_garage.h"
#include "config/gs_config.h"
#include "core/arg_parser.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/local_player.h"
#include "game/scenaric/mng_spots.h"
#include "game/scenaric/spots.h"
#include "game/map/gm_map.h"
#include "game/game_object.h"
#include "game/gm_world.h"
#include "ai/ai_pool.h"
#include "ai/ai_road_query.h"
#include "ai/ai_vehicle.h"
#include "ai/gs_ai.h"
#include "player_data/saved_road_discovery.h"
#include "world/gs_world.h"
#include "world/weather/gs_weather.h"
#include "world/weather/time_of_day.h"
#include "game/vehicle/gs_car_state.h"
#include "tdu_instance.h"
#include "game/mng_ingame_menu.h"
#include "gs_cd_key.h"
#include "flash/modal_message_box.h"
#include "game/login/gm_login.h"
#include "system/gs_pc_options.h"
#include "game/cinematic/gs_cinematics.h"
#include "physics/replay.h"
#include "world/streaming_manager.h"

NetworkTimings gNetworkTimings[kNumNetworkTimings] = {
    {"LAN",    0.0f,  0.01f, 0, 0.0f,  false, 1, 30.0f},
    {"NET512", 0.05f, 0.1f,  1, 0.05f, true,  3, 30.0f}
};
int32_t gActiveNetworkTimings = 1;

static CP2PGameService gP2PGameService;
CP2PGameService *gpCP2PGameService = &gP2PGameService; // DAT_010e75f8

static uint64_t GetTickCountMs64() {
    return uint64_t( MonotonicToMs( GetTimeMonotonic() ) );
}

int32_t gMaxVisiblePlayers = kP2PMaxPlayers;
bool gbMaxVisiblePlayersFromCmdLine = false;
static CmdLineArg
    CmdLineArgMaxVisiblePlayers( "max_visible_players", []( const char *pArg ) {
        gMaxVisiblePlayers = std::clamp( atoi( pArg ), 0, kP2PMaxPlayers );
        gbMaxVisiblePlayersFromCmdLine = true;
    } );

#ifdef OTDU_DEVBUILD
// P2P debug switches/args (bypass master server)

// -p2p_host <gameId> or -p2p_join
// <ip:port/gameId> once free ride is running. -p2p_userid gives offline
// profiles (Driver ID -1) distinct user ids.
static uint32_t gDebugP2PHostGameID = 0u;
static std::string gDebugP2PJoin;
static uint32_t gDebugP2PUserID = 0u;

static std::string gP2PBlockedNick;
static CmdLineArg CmdLineArgP2PBlockNick( "p2p_block_nick",
                                          []( const char *pArg ) {
                                              gP2PBlockedNick = pArg;
                                          } );
static uint32_t gP2PBlockedDatagrams = 0u;

static CmdLineArg CmdLineArgP2PHost( "p2p_host", []( const char *pArg ) {
    gDebugP2PHostGameID = uint32_t( strtoul( pArg, nullptr, 10 ) );
} );
static CmdLineArg CmdLineArgP2PJoin( "p2p_join", []( const char *pArg ) {
    gDebugP2PJoin = pArg;
} );

// -p2p_leave_after <s>: leave the session (mode -1) that many seconds after
// joining or creating it
static uint32_t gDebugP2PLeaveAfterMs = 0u;
static uint64_t gDebugP2PLeaveDeadlineMs = 0ull;

static CmdLineArg
    CmdLineArgP2PLeaveAfter( "p2p_leave_after", []( const char *pArg ) {
        gDebugP2PLeaveAfterMs = uint32_t( atof( pArg ) * 1000.0 );
    } );
static CmdLineArg CmdLineArgP2PUserID( "p2p_userid", []( const char *pArg ) {
    gDebugP2PUserID = uint32_t( strtoul( pArg, nullptr, 10 ) );
} );

// -p2p_map_after <s>: open the GPS map from free ride that many seconds after
// joining or creating a session with another player
static uint32_t gDebugP2PMapAfterMs = 0u;
static uint64_t gDebugP2PMapDeadlineMs = 0ull;
static CmdLineArg
    CmdLineArgP2PMapAfter( "p2p_map_after", []( const char *pArg ) {
        gDebugP2PMapAfterMs = uint32_t( atof( pArg ) * 1000.0 );
    } );

// -p2p_dump_avatar <file>: write the local driver's packed avatar desc
// (AvatarConfiguration::serializePacked) once, for netprobe -bots_avatar
static std::string gDebugAvatarDumpPath;
static CmdLineArg CmdLineArgP2PDumpAvatar( "p2p_dump_avatar",
                                           []( const char *pArg ) {
                                               gDebugAvatarDumpPath = pArg;
                                           } );

static void DumpDebugAvatarDesc( edStore &avatarDesc ) {
    if ( gDebugAvatarDumpPath.empty() ) {
        return;
    }
    FILE *pFile = fopen( gDebugAvatarDumpPath.c_str(), "wb" );
    if ( pFile != nullptr ) {
        fwrite( avatarDesc.getBuffer(), 1, avatarDesc.getWrittenSize(), pFile );
        fclose( pFile );
        OTDU_LOG_ALWAYS( "[P2P debug] avatar desc (%u bytes) written to %s\n",
                         avatarDesc.getWrittenSize(),
                         gDebugAvatarDumpPath.c_str() );
    }
    gDebugAvatarDumpPath.clear();
}

// -p2p_friend_after <s>: send a friend request (FUN_008683b0) to the first
// remote player that many seconds after the session holds two players
static uint32_t gDebugP2PFriendAfterMs = 0u;
static uint64_t gDebugP2PFriendDeadlineMs = 0ull;
static CmdLineArg
    CmdLineArgP2PFriendAfter( "p2p_friend_after", []( const char *pArg ) {
        gDebugP2PFriendAfterMs = uint32_t( atof( pArg ) * 1000.0 );
    } );

// -p2p_race <IGE name> [-p2p_race_after <s>]: once the free ride session holds
// two players, launch that challenge as an online race (lobby StartGame)
static char gDebugP2PRaceName[CP2PGameService::kChallengeNameLength + 1] = {};
static uint32_t gDebugP2PRaceAfterMs = 10000u;
static uint64_t gDebugP2PRaceDeadlineMs = 0ull;
static CmdLineArg CmdLineArgP2PRace( "p2p_race", []( const char *pArg ) {
    strncpy( gDebugP2PRaceName, pArg, CP2PGameService::kChallengeNameLength );
} );
static CmdLineArg
    CmdLineArgP2PRaceAfter( "p2p_race_after", []( const char *pArg ) {
        gDebugP2PRaceAfterMs = uint32_t( atof( pArg ) * 1000.0 );
    } );

// -lobby_spot <spot ID>: once free ride runs, enter the lobby of that challenge
// spot (with -lobby_host / -lobby_join, see gm_lobby.cpp)
static char gDebugLobbySpot[sizeof( uint64_t ) + 1] = {};
static uint64_t gDebugLobbySpotDeadlineMs = 0ull;
static CmdLineArg CmdLineArgLobbySpot( "lobby_spot", []( const char *pArg ) {
    strncpy( gDebugLobbySpot, pArg, sizeof( uint64_t ) );
} );

// -p2p_fr_radius <r>: once the session holds two players, override
// P2PFR_STRENGHT_RADIUS so that players spawned side by side fall into
// separate proximity groups (forces an M4 election/split)
static float gDebugP2PFreeRideRadius = 0.0f;
static CmdLineArg CmdLineArgP2PFreeRideRadius( "p2p_fr_radius",
                                               []( const char *pArg ) {
                                                   gDebugP2PFreeRideRadius =
                                                       float( atof( pArg ) );
                                               } );

// -p2p_start_pos x,y,z: teleport the player car there once free ride runs
static bool gbDebugP2PStartPos = false;
static Eigen::Vector3f gDebugP2PStartPos = Eigen::Vector3f::Zero();
static CmdLineArg
    CmdLineArgP2PStartPos( "p2p_start_pos", []( const char *pArg ) {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        if ( sscanf( pArg, "%f,%f,%f", &x, &y, &z ) == 3 ) {
            gDebugP2PStartPos = Eigen::Vector3f( x, y, z );
            gbDebugP2PStartPos = true;
        }
    } );

static bool gbDebugP2PFreeRide = false;
static CmdLineArg CmdLineArgP2PFreeRide( "p2p_freeride", []( const char * ) {
    gbDebugP2PFreeRide = true;
} );

static bool gbDebugP2PTrace = false;
static std::atomic<uint32_t> gDebugP2PCarStateReceived = 0u;
static std::atomic<uint32_t> gDebugP2PCarStateSent = 0u;
std::atomic<uint32_t> gDebugP2PNameTagsDrawn = 0u;
static uint64_t gDebugP2PTraceLastMs = 0ull;

static CmdLineArg CmdLineArgP2PTrace( "p2p_trace", []( const char *pArg ) {
    gbDebugP2PTrace = true;
} );
#endif

P2PPlayer::P2PPlayer()
    : GameParticipant(),
      address(),
      netClientVersion( 1 ),
      desc(),
      pDescBuffer{},
      netStats(),
      replication(),
      car(),
      aiGroup( 0 ),
      bAIGroupLeader( false ),
      aiGroupMemberCount( 0 ),
      strength{},
      bLocked{},
      groupIndex( -1 ),
      freeRidePosition( Eigen::Vector4f::Zero() ),
      electConfirmTick( 0u ),
      nextStrengthTick( 0u ),
      bPausedGhost( false ),
      lastKnownPosition( 0.0f, 0.0f, 0.0f, 1.0f ),
      viewpointSendTick( 0u ),
      country( 0 ),
      slotIndex( -1 ),
      remoteSlotIndex( -1 ),
      iceRank( 0ull ),
      gamespyProfileID( 0u ),
      extInfo(),
      bActive( false ),
      bLocal( false ),
      bNatNegotiated( false ),
      level( 0 ),
      probeAnswerCount( 0u ),
      lastProbeTick( 0u ),
      flags( 0 ),
      natType( 1 ),
      pNickname{},
      userID( 0u ),
      pService( nullptr ),
      lastReceiveTick( 0u ),
      bReachable( false ),
      bIgnored( false ),
      lastCheckTick( 0u ),
      lobbyScore( 0u ),
      relayFallbackTick( 0u ) {
    // FUN_008559b0
    desc.bindExternalBuffer( pDescBuffer, kDescBufferSize );
    car.bindOwner( this );
}

void P2PPlayer::notifyRemoveCarState() {
    // FUN_008592e0
    OTDU_LOG_DEBUG( "CP2PPlayer(%d,%s)::NotifyRemoveCarState()\n", slotIndex,
                    pNickname );
    car.detachCarState();
    car.unloadCar();
}

Matrix4x4f_t P2PPlayer::getCarTransform() const {
    // FUN_008558c0
    CarState *pCarState = car.getCarState();
    if ( pCarState != nullptr && pCarState->getPhysicsVehicle() != nullptr &&
         pCarState->getPhysicsVehicle()->isSimulated() ) {
        return pCarState->getPhysicsVehicle()->getChassisWorldMatrix();
    }
    return Matrix4x4f_t::Identity();
}

void P2PPlayer::removeFromWorld() {
    // FUN_008585a0
    if ( this != gpCP2PGameService->getLocalPlayer() ) {
        return;
    }

    setPaused( true );
    gpCP2PGameService->sendPlayerState();
}

void P2PPlayer::reset() {
    // FUN_00853820
    bActive = false;
    bReachable = false;
    lastCheckTick = 0u;
    setMaster( false );
    setPlaying( false );
    setInLobby( false );
    setPaused( false );
    bLocal = false;
    address = edNetAddress();
    userID = 0u;
    bNatNegotiated = false;
    bIgnored = false;
    setState( S_Inactive );
    lobbyScore = 0u;
    finishPosition = -1;
}

static inline bool IsCarInWorld( const CarState *pCarState ) {
    if ( pCarState == nullptr ) {
        return false;
    }
    const PhysicsVehicle *pVehicle = pCarState->getPhysicsVehicle();
    return pVehicle != nullptr && pVehicle->isSimulated();
}

static inline void WriteColorRGB( edStore &store, const ColorRGBA &color ) {
    store.writeByte( color.R );
    store.writeByte( color.G );
    store.writeByte( color.B );
}

static inline void ReadColorRGB( edStore &store, ColorRGBA &color ) {
    color.R = store.readByte();
    color.G = store.readByte();
    color.B = store.readByte();
}

static inline int32_t ReadByteOrUnset( edStore &store ) {
    const int32_t value = store.readByte();
    return ( value == 0xff ) ? -1 : value;
}

ExtendedInfoGamespy::ExtendedInfoGamespy() {
    // FUN_008559b0 (inlined)
    Store.bindExternalBuffer( pBuffer, kBufferSize );
}

void ExtendedInfoGamespy::serialize() {
    // FUN_008528e0
    Store.clear();
    Store.updateCRC( edNetRPC::ExtendedInfoGamespy() );
    Store.writeULongLong( GamespyInfos );
    Store.writeInteger( int32_t( PublicIP ) );
    Store.writeUShort( PublicPort );
    Store.writeInteger( int32_t( PrivateIP ) );
    Store.writeUShort( PrivatePort );
}

bool ExtendedInfoGamespy::unserialize() {
    // FUN_00852890
    if ( Store.compareStreamCRC(
             uint32_t( edNetRPC::ExtendedInfoGamespy() ) ) != 0 ) {
        return false;
    }

    GamespyInfos = Store.readULongLong();
    PublicIP = Store.readUInteger();
    PublicPort = Store.readUShort();
    PrivateIP = Store.readUInteger();
    PrivatePort = Store.readUShort();
    return true;
}

static void BuildLocalExtendedInfo( ExtendedInfoGamespy &info ) {
    // FUN_00854aa0
    const uint32_t profileID = ( gpEdNetGamespyManager != nullptr )
                                   ? gpEdNetGamespyManager->getProfileID()
                                   : 0u;
    info.GamespyInfos =
        ( info.GamespyInfos & 0xffffffff00000000ull ) | uint64_t( profileID );
    const edNetAddress &publicAddress =
        gpCP2PGameService->getProxy().getPublicAddress();
    info.PublicIP = publicAddress.IP;
    info.PublicPort = publicAddress.Port;
    edNetAddress localAddress;
    const edNetAddress &serverAddress =
        gpCP2PGameService->getProxy().getCoreAddress();
    info.PrivateIP = 0u;
    if ( serverAddress.isValid() && edNetAddress::GetLocalInterfaceAddress(
                                        serverAddress, localAddress ) ) {
        info.PrivateIP = localAddress.IP;
    }
    info.PrivatePort = gpCP2PGameService->getSocket().getLocalPort();

    info.serialize();
}

void BuildLocalGamespyKeys( edNetGamespyKeys &outKeys ) {
    // FUN_00854aa0
    ExtendedInfoGamespy info;
    BuildLocalExtendedInfo( info );
    outKeys.GamespyInfos = info.GamespyInfos;
    outKeys.PublicAddress = info.getPublicAddress();
    outKeys.PrivateAddress = info.getPrivateAddress();
}

void P2PPlayer::serialize() {
    // FUN_00857960
    const bool bIsLocal = slotIndex == gpCP2PGameService->getLocalPlayerIndex();
    IPlayerData *pSave = gpPlayerData->getLoadedSave();

    desc.updateCRC( edNetRPC::PlayerDesc() );
    desc.writeByte( uint8_t( slotIndex ) );

    uint8_t stateFlags = 0u;
    if ( bIsLocal ) {
        stateFlags = uint8_t( gpOnline->getNatType() << 5 ) | flags;
        level = pSave->getAchievements()->getPlayerLevel();
        country = int32_t( pSave->getDriver()->getLocale() );
    } else {
        stateFlags = uint8_t( getNatType() << 5 ) | flags;
    }
    desc.writeByte( stateFlags );
    desc.writeInteger( int32_t( userID ) );
    desc.writeString( pNickname );
    desc.writeInteger( int32_t( address.IP ) );
    desc.writeUShort( address.Port );
    desc.writeByte( uint8_t( netClientVersion ) );
    desc.writeByte( car.carStateFlags );
    desc.writeInteger( int32_t( lobbyScore ) );
    desc.writeInteger( int32_t( gamespyProfileID ) );

    if ( bIsLocal ) {
        BuildLocalExtendedInfo( extInfo );
    } else {
        extInfo.serialize();
    }
    desc.writeObject( extInfo.Store );

    CarState *pCarState = car.pCar;
    Matrix4x4f_t transform = Matrix4x4f_t::Identity();
    const bool bCarInWorld = IsCarInWorld( pCarState );
    if ( bCarInWorld ) {
        desc.writeUShort( uint16_t( pCarState->getCarID() ) );

        if ( bIsLocal ) {
            const GarageSlot &car =
                pSave->getGarage()->pCars[pSave->getDriver()->CurrentCar];
            desc.writeByte( uint8_t( car.paintIndex ) );
            desc.writeByte( uint8_t( car.rimID ) );
            desc.writeByte( uint8_t( car.interiorID ) );
            desc.writeByte( uint8_t( car.paintType ) );
            WriteColorRGB( desc, car.deluxeMainColor );
            WriteColorRGB( desc, car.deluxeLogoColor );
            WriteColorRGB( desc, car.deluxeSecondColor );
            WriteColorRGB( desc, car.deluxeSecondColor2 );
            desc.writeULongLong( car.packHashcode );
        } else {
            desc.writeByte( uint8_t( car.paintIndex ) );
            desc.writeByte( uint8_t( car.rimID ) );
            desc.writeByte( uint8_t( car.interiorID ) );
            desc.writeByte( car.deluxePaintType );
            WriteColorRGB( desc, car.deluxeColors[0] );
            WriteColorRGB( desc, car.deluxeColors[2] );
            WriteColorRGB( desc, car.deluxeColors[1] );
            WriteColorRGB( desc, car.deluxeColors[3] );
            desc.writeULongLong( car.packHashcode );
        }

        VehicleBase *pDisplay = pCarState->getVehicleInstance();
        if ( pDisplay != nullptr &&
             pDisplay->getType() == VehicleBase::eType::VBT_Car ) {
            car.windowsState =
                ( static_cast<VehicleCar *>( pDisplay )->getWindowOpenLeft() >=
                  0.5f )
                    ? 1
                    : 0;
        }

        transform = pCarState->getPhysicsVehicle()->getChassisWorldMatrix();

        EntityDriver *pDriver = pCarState->getDriver();
        if ( pDriver == nullptr ) {
            OTDU_LOG_WARN(
                "Serialize()->**WARNING** no valide Driver to Serialize\n" );
            desc.writeByte( 0 );
        } else {
            OTDU_LOG_DEBUG( "Serialize()->Serializing Driver\n" );
            desc.writeByte( 1 );
            AvatarConfiguration avatarConfig;
            gpAvatar->readAvatarConfig( pDriver, avatarConfig );
            avatarConfig.serializePacked( car.avatarDesc );
            desc.writeObject( car.avatarDesc );
#ifdef OTDU_DEVBUILD
            DumpDebugAvatarDesc( car.avatarDesc );
#endif
        }
    } else {
        desc.writeUShort( uint16_t( car.dbCarID ) );
        desc.writeByte( uint8_t( car.paintIndex ) );
        desc.writeByte( uint8_t( car.rimID ) );
        desc.writeByte( uint8_t( car.interiorID ) );
        desc.writeByte( car.deluxePaintType );
        WriteColorRGB( desc, car.deluxeColors[0] );
        WriteColorRGB( desc, car.deluxeColors[2] );
        WriteColorRGB( desc, car.deluxeColors[1] );
        WriteColorRGB( desc, car.deluxeColors[3] );
        desc.writeULongLong( car.packHashcode );

        if ( car.state == CP2PCar::S_Loading ) {
            transform = car.transformMatrix;
        } else {
            OTDU_LOG_DEBUG( "CP2PPlayer::Serialize no carstate and no resource "
                            "loading ?? DBCarId %d\n",
                            car.dbCarID );
        }

        desc.writeByte( car.bHasAvatar );
        if ( car.bHasAvatar ) {
            desc.writeObject( car.avatarDesc );
        }
    }

    desc.writeByte( uint8_t( car.windowsState ) );

    float eulerX = 0.0f;
    float eulerY = 0.0f;
    float eulerZ = 0.0f;
    ExtractEulerAnglesXYZ( transform, eulerX, eulerY, eulerZ );
    desc.writeFloat( eulerX );
    desc.writeFloat( eulerY );
    desc.writeFloat( eulerZ );
    desc.writeFloat( transform( 3, 0 ) );
    desc.writeFloat( transform( 3, 1 ) );
    desc.writeFloat( transform( 3, 2 ) );

    static_assert( kNumPeers <= 32 );
    uint32_t lockMask = 0u;
    for ( int32_t i = 0; i < kNumPeers; i++ ) {
        if ( bLocked[i] ) {
            lockMask |= 1u << i;
        }
    }
    desc.writeInteger( int32_t( lockMask ) );
    desc.writeByte( uint8_t( level ) );
    desc.writeInteger( country );

    int32_t carID = -1;
    if ( bCarInWorld ) {
        carID = pCarState->getCarID();
    } else if ( car.dbCarID != -1 ) {
        carID = car.dbCarID;
    }

    const CarConfig *pConfig = FindCarConfig( carID );
    desc.writeString( ( pConfig != nullptr ) ? pConfig->FullName.c_str() : "" );

    if ( bIsLocal ) {
        DBEntryCarPhysicsData *pCarEntry = gpDatabase->getCarDBEntry( carID );
        if ( pCarEntry == nullptr ) {
            desc.writeString( "" );
            desc.writeByte( 0xff );
        } else {
            desc.writeString( pCarEntry->CarGroup.pAsString );
            int32_t maxPackLevel = 0;
            desc.writeByte( uint8_t( gpDatabase->getPackLevel(
                pCarEntry, car.packHashcode, &maxPackLevel ) ) );
        }
    } else {
        desc.writeString( car.pCarGroup );
        desc.writeByte( uint8_t( car.packLevel ) );
    }

    desc.writeULongLong( iceRank );
}

void P2PPlayer::setupForP2PLogin( const edNetSessionClientDesc &session ) {
    // FUN_00856800
    setMaster( false );
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    Driver *pDriver = pSave->getDriver();
    userID = pDriver->ID;
    level = pSave->getAchievements()->getPlayerLevel();
    country = int32_t( pDriver->getLocale() );
    setSimuMode( gbSimuModeEnabled );
    setNickname( session.Nickname );
    address = session.Address;

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    car.pCar = pLocalCar;
    const GarageSlot &slot = pSave->getGarage()->pCars[pDriver->CurrentCar];
    car.paintIndex = slot.paintIndex;
    car.rimID = slot.rimID;
    car.interiorID = slot.interiorID;
    lobbyScore = 0u;
    gamespyProfileID = ( gpEdNetGamespyManager != nullptr )
                           ? gpEdNetGamespyManager->getProfileID()
                           : 0u;
    iceRank = gpCP2PGameService->getLocalICERank();

    car.windowsState = 0;
    VehicleBase *pDisplay =
        ( pLocalCar != nullptr ) ? pLocalCar->getVehicleInstance() : nullptr;
    if ( pDisplay != nullptr &&
         pDisplay->getType() == VehicleBase::eType::VBT_Car &&
         static_cast<VehicleCar *>( pDisplay )->getWindowOpenLeft() >= 0.5f ) {
        car.windowsState = 1;
    }

    car.dbCarID = int32_t( slot.getCarConfigID() );
    car.deluxePaintType = uint8_t( slot.paintType );
    car.deluxeColors[0] = slot.deluxeMainColor;
    car.deluxeColors[1] = slot.deluxeSecondColor;
    car.deluxeColors[2] = slot.deluxeLogoColor;
    car.deluxeColors[3] = slot.deluxeSecondColor2;
    car.packHashcode = slot.packHashcode;
    natType = gpOnline->getNatType();

    for ( int32_t i = 0; i < kNumPeers; i++ ) {
        clearPeer( i );
    }
    groupIndex = -1;
    electConfirmTick = 0u;
    nextStrengthTick = uint32_t( GetTickCountMs64() );

    const CarConfig *pConfig = FindCarConfig( car.dbCarID );
    car.setCarName( ( pConfig != nullptr ) ? pConfig->FullName.c_str() : "" );
    DBEntryCarPhysicsData *pCarEntry = gpDatabase->getCarDBEntry( car.dbCarID );
    if ( pCarEntry != nullptr ) {
        car.setCarGroup( pCarEntry->CarGroup.pAsString );
        int32_t maxPackLevel = 0;
        car.packLevel = uint8_t( gpDatabase->getPackLevel(
            pCarEntry, car.packHashcode, &maxPackLevel ) );
    } else {
        car.setCarGroup( "" );
        car.packLevel = -1;
    }
    BuildLocalExtendedInfo( extInfo );
}

bool P2PPlayer::unserialize( Matrix4x4f_t *pOutMatrix ) {
    // FUN_008589c0
    if ( desc.compareStreamCRC( uint32_t( edNetRPC::PlayerDesc() ) ) == -1 ) {
        return false;
    }

    remoteSlotIndex = desc.readByte();

    const uint8_t stateFlags = desc.readByte();
    flags = stateFlags & 0x9f;
    natType = ( stateFlags >> 5 ) & 3;

    userID = desc.readUInteger();
    desc.readStringNoAlloc( pNickname, kNicknameLength );
    address.IP = desc.readULong();
    address.Port = desc.readUShort();
    netClientVersion = desc.readByte();
    car.carStateFlags = desc.readByte();
    lobbyScore = desc.readUInteger();
    gamespyProfileID = desc.readUInteger();

    desc.popObjectNoAlloc( extInfo.Store );
    extInfo.unserialize();

    car.dbCarID = desc.readShort();
    if ( car.dbCarID != -1 ) {
        car.paintIndex = ReadByteOrUnset( desc );
        car.rimID = ReadByteOrUnset( desc );
        car.interiorID = ReadByteOrUnset( desc );
        car.deluxePaintType = desc.readByte();
        ReadColorRGB( desc, car.deluxeColors[0] );
        ReadColorRGB( desc, car.deluxeColors[2] );
        ReadColorRGB( desc, car.deluxeColors[1] );
        ReadColorRGB( desc, car.deluxeColors[3] );
        car.packHashcode = desc.readULongLong();

        car.bHasAvatar = desc.readByte() != 0;
        if ( car.bHasAvatar ) {
            OTDU_LOG_DEBUG( "Unserialize()->Serialized Driver\n" );
            desc.popObjectNoAlloc( car.avatarDesc );
        } else {
            OTDU_LOG_WARN(
                "Unserialize()->**WARNING** No Serialized Driver\n" );
        }
    }

    car.windowsState = desc.readByte();

    if ( pOutMatrix != nullptr ) {
        const float eulerX = desc.readFloat();
        const float eulerY = desc.readFloat();
        const float eulerZ = desc.readFloat();

        Matrix4x4f_t &matrix = *pOutMatrix;
        matrix = Matrix4x4f_t::Identity();
        MatrixRotateX( matrix, eulerX );
        MatrixRotateY( matrix, eulerY );
        MatrixRotateZ( matrix, eulerZ );

        const float posX = desc.readFloat();
        const float posY = desc.readFloat();
        const float posZ = desc.readFloat();
        matrix.row( 3 ) = Eigen::Vector4f( posX, posY, posZ, 1.0f );

        if ( IsCarInWorld( car.pCar ) ) {
            // FUN_0083d900
            PhysicsLock lock;
            car.pCar->getPhysicsVehicle()->resetToTransform( matrix, true );
        }
    }

    const uint32_t lockMask = desc.readUInteger();
    for ( int32_t i = 0; i < kNumPeers; i++ ) {
        if ( ( lockMask & ( 1u << i ) ) != 0 ) {
            bLocked[i] = true;
        }
    }

    level = desc.readByte();
    country = desc.readInteger();

    desc.readStringNoAlloc( car.pCarName, CP2PCar::kCarNameLength );
    memset( car.pCarName, 0, CP2PCar::kCarNameLength );

    desc.readStringNoAlloc( car.pCarGroup, CP2PCar::kCarGroupLength );
    car.packLevel = desc.readByte();

    if ( desc.isWithinBounds() ) {
        iceRank = desc.readULongLong();
    }

    return true;
}

bool ExtendedInfoGamespy::unserialize( const uint8_t *pData,
                                       const uint32_t size ) {
    const uint32_t length = std::min( size, kBufferSize );
    memcpy( pBuffer, pData, length );
    Store.bindExternalBuffer( pBuffer, length );
    return unserialize();
}

void ExtendedInfoGamespy::copyFrom( const ExtendedInfoGamespy &other ) {
    GamespyInfos = other.GamespyInfos;
    PublicIP = other.PublicIP;
    PublicPort = other.PublicPort;
    PrivateIP = other.PrivateIP;
    PrivatePort = other.PrivatePort;
}

void P2PPlayer::activate( const edNetAddress &peerAddress,
                          const bool bMaster ) {
    // FUN_008547b0
    std::lock_guard<std::recursive_mutex> lock(
        gpCP2PGameService->getReplicationMutex() );
    bActive = true;
    bReachable = false;
    lastCheckTick = uint32_t( GetTickCountMs64() );
    relayFallbackTick =
        uint32_t( GetTickCountMs64() ) +
        uint32_t( gNetConfig.getInt( "P2P_RELAY_FALLBACK_DT" ) );
    setMaster( bMaster );
    setState( S_Joining );
    bLocal = false;
    car.setPhysicsEnabled( true );
    address = peerAddress;
    lastReceiveTick = uint32_t( GetTickCountMs64() ) + 3000u;
    bIgnored = false;
    probeAnswerCount = 0u;
    lastProbeTick = 0u;
    netStats.OwnerIndex = slotIndex;
    netStats.reset();
    for ( int32_t i = 0; i < kNumPeers; i++ ) {
        clearPeer( i );
    }
    groupIndex = -1;
    electConfirmTick = 0u;
    nextStrengthTick = uint32_t( GetTickCountMs64() );
    lastKnownPosition = Eigen::Vector4f::Zero();
    bPausedGhost = false;
    car.setTimeline( CP2PGameService::GetTimeMs() );
    replication.RetimeMailbox.ArrivalMs = 0u;
    replication.RetimeMailbox.Size = 0u;
    replication.MinimalMailbox.ArrivalMs = 0u;
    replication.MinimalMailbox.Size = 0u;
    replication.LastReceivedStamp = 0u;
    replication.Transit.reset();
}

uint32_t GetLocalUserID() {
#ifdef OTDU_DEVBUILD
    if ( gDebugP2PUserID != 0u ) {
        return gDebugP2PUserID;
    }
#endif
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    return ( pSave != nullptr ) ? pSave->getDriver()->ID : 0xffffffffu;
}

static edNetAddress GetRouteToPeer( const ExtendedInfoGamespy &info ) {
    // FUN_00866ff0
    if ( gpEdNetGamespyManager == nullptr ) {
        return info.getPublicAddress();
    }
    const edNetProxy &proxy = gpCP2PGameService->getProxy();
    if ( proxy.getRelayMode() == edNetProxy::RM_Always ) {
        return info.getPublicAddress();
    }
    const uint32_t localPublicIP = proxy.getPublicAddress().IP;
    return ( localPublicIP == info.PublicIP ) ? info.getPrivateAddress()
                                              : info.getPublicAddress();
}

bool CP2PGameService::onIncomingAction( edNetActionClient::Request &request ) {
    // FUN_00859d30
    edStore &message = request.Message;
    const int32_t senderIndex = findIndexByAddress( request.Sender );
    if ( senderIndex != -1 ) {
        P2PPlayer *pSender = getPlayer( senderIndex );
        pSender->getNetStats().onIncomingMessage( message.getWrittenSize() );
        pSender->setLastReceiveTick( uint32_t( GetTickCountMs64() ) );
        if ( !pSender->isReachable() ) {
            OTDU_LOG_DEBUG( "-OK I Can Peer2Peer with player (%d=%s)\n",
                            senderIndex, pSender->getName() );
            pSender->setReachable( true );
        }
    }

    if ( FreeRideMgr.onIncomingAction( request.Sender, message ) ) {
        return true;
    }

    if ( FreeRideMgr.onSessionMasterAction( request.Sender, message ) ) {
        return true;
    }

    if ( gpEdNetGamespyManager != nullptr &&
         gpEdNetGamespyManager->onSessionMasterAction( message ) ) {
        return true;
    }

    const uint16_t messageID = message.getStreamCRC();
    if ( messageID == edNetRPC::EVoicePacket() ) {
        return gpEdNetGamespyManager == nullptr ||
               gpEdNetGamespyManager->onVoicePacket( message );
    }
    if ( messageID == edNetRPC::ATrackUsers() ) {
        return onTrackUsers( message );
    }
    if ( messageID == edNetRPC::AGetDensityMapByLevelEx2Plus() ) {
        return onDensityMap( message );
    }
    if ( messageID == edNetRPC::ASessionDensity() ) {
        return onSessionDensity( message );
    }
    if ( messageID == edNetRPC::ERequestNatForward() ) {
        return onRequestNatForward( message );
    }
    if ( messageID == edNetRPC::RP2PLogin() ) {
        return onP2PLogin( request, senderIndex );
    }
    if ( messageID == edNetRPC::EIncomingPlayer() ) {
        return onIncomingPlayer( request );
    }
    if ( messageID == edNetRPC::EKeepAlive() ) {
        return onKeepAlive( message, senderIndex );
    }
    if ( messageID == edNetRPC::ELeavingPlayer() ) {
        return onLeavingPlayer( message, senderIndex );
    }
    if ( messageID == edNetRPC::EP2PPlayerState() ) {
        return onPlayerState( message, senderIndex );
    }
    if ( messageID == edNetRPC::EWeatherSync() ) {
        return onWeatherSync( message );
    }
    if ( messageID == edNetRPC::ENewConfig() ) {
        return onNewConfig( message, senderIndex );
    }
    if ( messageID == edNetRPC::EPlayerPos() ) {
        return onPlayerPos( message, senderIndex, false );
    }
    if ( messageID == edNetRPC::EPlayerPosLobby() ) {
        return onPlayerPos( message, senderIndex, true );
    }
    if ( messageID == edNetRPC::ECarHasChanged() ) {
        return onCarHasChanged( message, senderIndex );
    }
    if ( messageID == edNetRPC::RRetimePhysicVariable() ||
         messageID == edNetRPC::RMinimalUpdate() ) {
        return onCarStateMessage( message, messageID, senderIndex );
    }
    if ( messageID == edNetRPC::EPlayerHonking() ) {
        return onPlayerHonking( message );
    }
    if ( messageID == edNetRPC::EViewpointUpdate() ) {
        return onViewpointUpdate( message, senderIndex );
    }
    if ( messageID == edNetRPC::EPlayerWindows() ) {
        return onPlayerWindows( message );
    }
    if ( messageID == edNetRPC::EPlayerLights() ) {
        return onPlayerLights( message );
    }
    if ( messageID == edNetRPC::ENotifyNews() ) {
        return onNotifyNews( message );
    }
    if ( messageID == edNetRPC::EOpenReplayStreamCmd() ) {
        return onOpenReplayStreamCmd( request );
    }
    if ( messageID == edNetRPC::ECloseReplayStreamCmd() ) {
        return onCloseReplayStreamCmd( request );
    }
    if ( messageID == edNetRPC::RMessage() ) {
        return onChatMessage( message );
    }
    if ( messageID == edNetRPC::EIamTheNewGameMaster() ) {
        return onIamTheNewGameMaster( message, senderIndex );
    }
    if ( messageID == edNetRPC::ENotify() ) {
        return onNotify( message );
    }
    if ( messageID == edNetRPC::RRoundTripUpdate() ) {
        return onRoundTripRequest( message, senderIndex );
    }
    if ( messageID == edNetRPC::ARoundTripUpdate() ) {
        return onRoundTripAnswer( message, senderIndex );
    }
    if ( messageID == edNetRPC::RP2PProbe() ) {
        return onP2PProbeRequest( message, senderIndex );
    }
    if ( messageID == edNetRPC::AP2PProbe() ) {
        return onP2PProbeAnswer( message, senderIndex );
    }
    if ( messageID == edNetRPC::EGameObjectDico() ) {
        return onGameObjectDico( message, senderIndex );
    }
    if ( messageID == edNetRPC::RCheckThisPlayer() ) {
        return onCheckThisPlayerRequest( message, senderIndex );
    }
    if ( messageID == edNetRPC::ACheckThisPlayer() ) {
        return onCheckThisPlayerAnswer( message, senderIndex );
    }
    if ( messageID == edNetRPC::EDeclarePlayerState() ) {
        return onDeclarePlayerState( message, senderIndex );
    }
    if ( messageID == edNetRPC::EStartSignal() ) {
        return onStartSignal( message, senderIndex );
    }
    if ( messageID == edNetRPC::RDeclareEvent() ) {
        return onDeclareEvent( message );
    }
    if ( onCheckMessage( message, messageID ) ) {
        return true;
    }

    if ( pSessionListener != nullptr && senderIndex != -1 &&
         pSessionListener->onGameModeAction( senderIndex, message,
                                             request.Reply ) ) {
        return true;
    }
    OTDU_LOG_DEBUG(
        "CActionListP2PGame::OnIncomingAction(%s, 0x%04X) unhandled\n",
        request.Sender.toString().c_str(), messageID );
    return false;
}

// -replay_stream_create <name>: once the local P2P player exists, starts a
// replay stream like the retail TestDrive::DebugRecordTrace (no callers);
// -replay_stream_create_after <s> waits that long after the first P2P refresh
// -replay_stream_close_after <s> closes it again after that many seconds
static std::string gDebugReplayStreamName;
static uint32_t gDebugReplayStreamCreateAfterMs = 0u;
static uint32_t gDebugReplayStreamFirstRefreshMs = 0u;
static uint32_t gDebugReplayStreamCloseAfterMs = 0u;
static uint32_t gDebugReplayStreamStartMs = 0u;
static bool gbDebugReplayStreamStarted = false;
static bool gbDebugReplayStreamClosed = false;
static CmdLineArg CmdLineArgReplayStreamCreate( "replay_stream_create",
                                                []( const char *pArg ) {
                                                    gDebugReplayStreamName =
                                                        pArg;
                                                } );
static CmdLineArg CmdLineArgReplayStreamCreateAfter(
    "replay_stream_create_after", []( const char *pArg ) {
        gDebugReplayStreamCreateAfterMs = uint32_t( atof( pArg ) * 1000.0 );
    } );
static CmdLineArg CmdLineArgReplayStreamCloseAfter(
    "replay_stream_close_after", []( const char *pArg ) {
        gDebugReplayStreamCloseAfterMs = uint32_t( atof( pArg ) * 1000.0 );
    } );

void CP2PGameService::tickDebugReplayStream() {
    if ( gDebugReplayStreamName.empty() || gbDebugReplayStreamClosed ) {
        return;
    }

    const uint32_t nowMs = GetTimeMs();
    if ( gDebugReplayStreamFirstRefreshMs == 0u ) {
        gDebugReplayStreamFirstRefreshMs = nowMs;
    }
    if ( !gbDebugReplayStreamStarted &&
         nowMs < gDebugReplayStreamFirstRefreshMs +
                     gDebugReplayStreamCreateAfterMs ) {
        return;
    }
    if ( !gbDebugReplayStreamStarted ) {
        P2PPlayer *pLocal = getLocalPlayer();
        if ( pLocal == nullptr || gpOnline->getServices().Replay.IP == 0u ||
             replayServer.getState() != ReplayServerManager::RSS_Inactive ) {
            return;
        }
        pLocal->serialize();
        bReplayStreamCreator = true;
        replayServer.createStream(
            gpPlayerData->getLoadedSave()->getDriver()->ID,
            gDebugReplayStreamName.c_str(), &pLocal->getDesc() );
        gbDebugReplayStreamStarted = true;
        gDebugReplayStreamStartMs = nowMs;
        OTDU_LOG_INFO( "Replay stream '%s': create requested\n",
                       gDebugReplayStreamName.c_str() );
        return;
    }

    if ( gDebugReplayStreamCloseAfterMs != 0u &&
         nowMs > gDebugReplayStreamStartMs + gDebugReplayStreamCloseAfterMs &&
         replayServer.isStreaming() ) {
        replayServer.closeStream();
        bReplayStreamCreator = true;
        gbDebugReplayStreamClosed = true;
        OTDU_LOG_INFO( "Replay stream '%s': close requested\n",
                       gDebugReplayStreamName.c_str() );
    }
}

void CP2PGameService::sendReplayStreamCmd( const uint16_t messageID ) {
    // FUN_00856750 / FUN_008566f0
    OTDU_LOG_DEBUG( "CP2PGameService replay stream command 0x%04X (stream "
                    "%08X)\n",
                    messageID, replayServer.getStreamID() );
    uint8_t buffer[0x10];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( messageID );
    message.writeInteger( int32_t( replayServer.getStreamID() ) );
    sendActionToOthers( message );
}

void CP2PGameService::onReplayStreamOpened( const int32_t ) {
    // FUN_00852480
}

void CP2PGameService::onReplayStreamCreated( const int32_t error ) {
    // FUN_008567e0
    if ( error == ReplayServerManager::RSE_None ) {
        sendReplayStreamCmd( edNetRPC::EOpenReplayStreamCmd() );
    }
}

void CP2PGameService::onReplayStreamClosed( const int32_t error ) {
    // FUN_008567b0
    if ( error == ReplayServerManager::RSE_None && bReplayStreamCreator ) {
        sendReplayStreamCmd( edNetRPC::ECloseReplayStreamCmd() );
    }
}

bool CP2PGameService::onOpenReplayStreamCmd(
    edNetActionClient::Request &request ) {
    // FUN_00859d30 (CRC_E_OPENREPLAYSTREAM_CMD)
    const uint32_t streamID = request.Message.readUInteger();
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal != nullptr ) {
        pLocal->serialize();
        replayServer.openStream( gpPlayerData->getLoadedSave()->getDriver()->ID,
                                 pLocal->getDesc(), streamID );
    }
    return true;
}

bool CP2PGameService::onCloseReplayStreamCmd(
    edNetActionClient::Request &request ) {
    // FUN_00859d30 (CRC_E_CLOSEREPLAYSTREAM_CMD)
    request.Message.readUInteger();
    replayServer.closeStream();
    return true;
}

static constexpr uint32_t kNotifyNewsDurationMs = 3000u;

bool CP2PGameService::onNotifyNews( edStore &message ) {
    // FUN_00859d30 (CRC_E_NOTIFYNEWS)
    if ( !gpPlayerData->getOnlineOp( 4 ) ) {
        return true;
    }

    const uint8_t type = message.readByte();
    if ( type == edNetNews::NT_Text ) {
        char value[edNetNews::kMaxNotifyTextLength + 1] = {};
        message.readStringNoAlloc( value, edNetNews::kMaxNotifyTextLength );
        gpMngFlashLocalize->setSysVar( "MSG", value );

        char text[edNetNews::kMaxNotifyTextLength] = {};
        ToUTF8( -1, text, "\xa7MSG\xa7", sizeof( text ) );
        newsPopup.push( P2PNewsPopup::PK_Normal, kNotifyNewsDurationMs, text,
                        value );
        gpMngFlashLocalize->clearAllSysVar();
        return true;
    }

    if ( type == edNetNews::NT_Localized ) {
        const uint64_t hashcode = uint64_t( int64_t( message.readInteger() ) );
        const uint8_t numSysVars = message.readByte();
        for ( uint8_t i = 0; i < numSysVars; i++ ) {
            char name[edNetNews::kMaxNotifyNameLength + 1] = {};
            char value[edNetNews::kMaxNotifyTextLength + 1] = {};
            message.readStringNoAlloc( name, edNetNews::kMaxNotifyNameLength );
            message.readStringNoAlloc( value, edNetNews::kMaxNotifyTextLength );
            gpMngFlashLocalize->setSysVar( name, value );
        }
        newsPopup.push( P2PNewsPopup::PK_Normal, kNotifyNewsDurationMs,
                        hashcode );
        gpMngFlashLocalize->clearAllSysVar();
    }
    return true;
}

bool CP2PGameService::onCheckMessage( edStore &message,
                                      const uint16_t messageID ) {
    // FUN_00859d30 (Check::*)
    if ( messageID == edNetRPC::CheckRCheckPhys() ) {
        const int32_t userID = message.readInteger();
        const int32_t mode = message.readInteger();
        const int32_t withAddonKey = message.readInteger();
        onCheckPhysAndPack( userID, mode, withAddonKey );
        return true;
    }

    const bool bBadPhys = messageID == edNetRPC::CheckEBadPhys();
    const bool bInvalidPack = messageID == edNetRPC::CheckEInvalidPack();
    if ( bBadPhys || bInvalidPack ) {
        if ( gpPlayerData->isOnline() ) {
            message.readInteger();
            const int32_t delay = rand() % 2000;
            checkKickTick = uint32_t( GetTickCountMs64() ) + 1000u + delay;
            if ( bInvalidPack ) {
                bCheckInvalidPack = true;
            }
        }
        return true;
    }

    return messageID == edNetRPC::CheckENoAnswer();
}

void CP2PGameService::resetSpeedSamples() {
    // FUN_00853340
    speedSamplePrevPosition = Eigen::Vector4f( 0.0f, 0.0f, 0.0f, 1.0f );
    speedSamplePosition = Eigen::Vector4f( 0.0f, 0.0f, 0.0f, 1.0f );
    speedSampleCarID = 0;
    speedSampleLastTick = 0u;
    speedSampleStartTick = 0u;
    for ( uint32_t i = 0; i < kNumSpeedSamples; i++ ) {
        speedSampleSpeeds[i] = 0.0f;
        speedSampleHeights[i] = 0.0f;
        speedSampleTicks[i] = 0u;
    }
    for ( float &peak : speedSamplePeaks ) {
        peak = 0.0f;
    }
    bSpeedSamplesReady = false;
    speedSampleIndex = 0u;
}

static float GetAverageWheelGroundGap( const PhysicsVehicle &vehicle ) {
    const int32_t numWheels = int32_t( vehicle.getNumWheels() );
    float gap = 0.0f;
    for ( int32_t i = 0; i < numWheels; i++ ) {
        gap += vehicle.getWheelGroundGap( i );
    }
    return gap / float( numWheels );
}

void CP2PGameService::refreshSpeedSamples() {
    // FUN_008550a0
    static constexpr uint32_t kStartDelayMs = 3000u;     // 0xbb8
    static constexpr uint32_t kSampleIntervalMs = 500u;  // 0x1f4
    static constexpr float kMaxWheelGroundGap = 5.0f;    // DAT_00f41750
    static constexpr float kMinAirborneHeight = 3.0f;    // DAT_00f416b4
    static constexpr float kInvNumSamples = 1.0f / 6.0f; // DAT_00f418c4

    if ( gpOnline->getSpectatorController().isActive() ||
         gpActiveGameMode == nullptr ||
         ( gpActiveGameMode->getCurrentGameMode() != GM_FreeRide &&
           gpActiveGameMode->getCurrentGameMode() != GM_Mission ) ||
         gpCinematics->isCinematicPlaying( CT_All, false, false ) ||
         gReplay.isPlayingBack() ) {
        resetSpeedSamples();
        return;
    }

    const uint32_t now = uint32_t( GetTickCountMs64() );
    if ( speedSampleStartTick == 0u ) {
        speedSampleStartTick = now;
        return;
    }

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( now < speedSampleStartTick + kStartDelayMs || pLocalCar == nullptr ) {
        return;
    }

    const int32_t carID = pLocalCar->getCarID();
    PhysicsVehicle *pVehicle = pLocalCar->getPhysicsVehicle();
    if ( speedSampleCarID != carID || pVehicle == nullptr ||
         !pVehicle->isActive() || pVehicle->isPaused() ||
         ( gpActiveGM != nullptr && gpActiveGM->isPauseMenuActive() ) ||
         gpTimer->GameSpeed == 0.0f ) {
        resetSpeedSamples();
        speedSampleCarID = carID;
        return;
    }

    const Matrix4x4f_t chassis = pVehicle->getChassisWorldMatrix();
    if ( speedSampleIndex == 0u ) {
        speedSampleLastTick = now;
        speedSamplePrevPosition = chassis.row( 3 ).transpose();
        speedSampleIndex = 1u;
        return;
    }
    if ( now <= speedSampleLastTick + kSampleIntervalMs ) {
        return;
    }

    speedSamplePosition = chassis.row( 3 ).transpose();
    Eigen::Vector4f moved = speedSamplePosition - speedSamplePrevPosition;
    moved.y() = 0.0f;
    const uint32_t sample = speedSampleIndex - 1u;
    speedSampleSpeeds[sample] =
        moved.norm() /
        ( float( now - speedSampleLastTick ) * kMillisecondsToSeconds );

    const float wheelGap = GetAverageWheelGroundGap( *pVehicle );
    if ( wheelGap <= kMaxWheelGroundGap ) {
        speedSampleHeights[sample] = wheelGap;
    } else {
        speedSampleHeights[sample] =
            speedSamplePosition.y() -
            SampleHeightmapSurface( speedSamplePosition, nullptr );
    }
    speedSampleTicks[sample] = now;
    speedSampleLastTick = now;
    speedSamplePrevPosition = speedSamplePosition;
    speedSampleIndex++;
    if ( speedSampleIndex <= kNumSpeedSamples ) {
        return;
    }

    float speedSum = 0.0f;
    float airborneHeightSum = 0.0f;
    int32_t numAirborne = 0;
    bool bClimbing = false;
    for ( uint32_t i = 0; i < kNumSpeedSamples; i++ ) {
        speedSum += speedSampleSpeeds[i];
        if ( i == 0u ) {
            continue;
        }

        const float acceleration =
            ( speedSampleSpeeds[i] - speedSampleSpeeds[i - 1] ) /
            ( float( speedSampleTicks[i] - speedSampleTicks[i - 1] ) *
              kMillisecondsToSeconds );
        speedSamplePeaks[1] = std::max( speedSamplePeaks[1], acceleration );

        const float height = speedSampleHeights[i];
        const float prevHeight = speedSampleHeights[i - 1];
        if ( bClimbing ) {
            if ( kMinAirborneHeight < height ) {
                if ( height < prevHeight ) {
                    continue;
                }
                airborneHeightSum += height;
                numAirborne++;
            }
            bClimbing = false;
        } else if ( kMinAirborneHeight < height && height <= prevHeight ) {
            bClimbing = true;
        }
    }

    const float averageSpeed = speedSum * kInvNumSamples;
    const float averageAirborneHeight =
        ( numAirborne == 0 ) ? 0.0f : airborneHeightSum / float( numAirborne );
    speedSamplePeaks[0] = std::max( speedSamplePeaks[0], averageSpeed );
    speedSamplePeaks[2] =
        std::max( speedSamplePeaks[2], averageAirborneHeight );
    for ( int32_t i = 0; i < 3; i++ ) {
        speedSampleSessionPeaks[i] =
            std::max( speedSampleSessionPeaks[i], speedSamplePeaks[i] );
    }
    bSpeedSamplesReady = true;
    speedSampleIndex = 0u;
}

void CP2PGameService::onCheckPhysAndPack( const int32_t userID,
                                          const int32_t mode,
                                          const int32_t withAddonKey ) {
    // FUN_008540e0
    if ( uint32_t( userID ) != gpPlayerData->getLoadedSave()->getDriver()->ID ||
         gpOnline->getServices().Check.IP == 0u ) {
        return;
    }

    int32_t carID = 0;
    uint64_t packHashcode = 0ull;
    uint32_t value = 0u;
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    PhysicsVehicle *pVehicle =
        ( pLocalCar != nullptr ) ? pLocalCar->getPhysicsVehicle() : nullptr;
    if ( pVehicle != nullptr && pVehicle->isActive() ) {
        carID = pLocalCar->getCarID();
        value = pVehicle->measureCheckValue( mode, &packHashcode );
        if ( packHashcode == 0xffffffffffffffffull ) {
            packHashcode = 0ull;
        }
    }

    const char *pAddonKey = gpCDKey->getAddonKey();
    const bool bSendAddonKey = withAddonKey != 0 && pAddonKey[0] != '\0';

    edStore message;
    message.updateCRC( edNetRPC::CheckACheckPhysV4() );
    message.writeInteger( userID );
    message.writeInteger( carID );
    message.writeInteger( mode );
    message.writeInteger( withAddonKey );
    message.writeULongLong( packHashcode );
    float valueBits = 0.0f;
    memcpy( &valueBits, &value, sizeof( float ) );
    message.writeFloat( valueBits );
    if ( bSpeedSamplesReady ) {
        message.writeInteger( speedSampleCarID );
        for ( const float peak : speedSamplePeaks ) {
            message.writeFloat( peak );
        }
    } else {
        message.writeInteger( 0 );
        for ( int32_t i = 0; i < 3; i++ ) {
            message.writeFloat( 0.0f );
        }
    }
    if ( bSendAddonKey ) {
        char addonKey[20];
        strncpy( addonKey, pAddonKey, sizeof( addonKey ) );
        addonKey[sizeof( addonKey ) - 1] = '\0';
        message.writeString( addonKey );
    }

    if ( !actionClient.callAction( gpOnline->getServices().Check, message, {},
                                   GetTickCountMs64() ) ) {
        OTDU_LOG_DEBUG( "CP2PGameService::OnCheckPhysAndPack =>FAILED no "
                        "more Action Available\n" );
        return;
    }

    for ( float &peak : speedSamplePeaks ) {
        peak = 0.0f;
    }
    bSpeedSamplesReady = false;
}

static void OnCheckKickPopupAnswer( ePopupAnswer /*answer*/,
                                    void * /*pUserData*/,
                                    int32_t userData ) {
    // FUN_008582d0
    if ( userData != CP2PGameService::kCheckKickPopupUserData ) {
        return;
    }
    gpPhysics->setPlayerSlowDownForced( false );
    GMLogin::ChangeProfile( gpPCOptions->getActiveProfileHashcode() );
}

void CP2PGameService::dropOffline() {
    // FUN_008595f0
    gpOnline->resetForProfileChange();
    if ( getSessionPlayerCount() > 0 && gpActiveGameMode != nullptr ) {
        const eGameMode currentGameMode =
            gpActiveGameMode->getCurrentGameMode();
        const bool bInstantChallengeVsHuman =
            gpScenaric->isInstantChallenge() &&
            !gpScenaric->getICEChallengers()[0].bBot;
        if ( bInstantChallengeVsHuman || currentGameMode == GM_Mission ||
             currentGameMode == GM_Lobby || currentGameMode == GM_Club ) {
            gpScenaric->setClubChallengeKind( 0 );
            gpActiveGameMode->requestExit();
            gpTestDriveInstance->setNextGameMode( GM_FreeRide );
        }
    }
    changeSessionMode( -1 );
    if ( gpActiveGameMode != nullptr &&
         gpActiveGameMode->getCurrentGameMode() == GM_FreeRide ) {
        gpAI->setDisableBots( false );
        gpAI->setDisableCops( false );
        gpAI->setOnlineSession( false );
    }
}

void CP2PGameService::refreshCheckKick() {
    // FUN_0085cb70 (anti-cheat kick)
    if ( checkKickTick != 0u &&
         uint32_t( GetTickCountMs64() ) > checkKickTick ) {
        checkKickTick = 1u;
        dropOffline();
    }
    if ( checkKickTick != 1u || !TestDrive::IsModalPromptAvailable() ) {
        return;
    }

    checkKickTick = 0u;
    gpPhysics->setPlayerSlowDownForced( true );
    const uint64_t messageHashcode =
        bCheckInvalidPack ? kCheckInvalidPackMessage : kCheckBadPhysMessage;
    const char *pDefaultMessage = bCheckInvalidPack
                                      ? kCheckInvalidPackDefaultMessage
                                      : kCheckBadPhysDefaultMessage;
    bCheckInvalidPack = false;
    TestDrive::DisplayModalPrompt(
        false, messageHashcode, kCheckPopupDatabaseIndex,
        OnCheckKickPopupAnswer, nullptr, nullptr, kCheckKickPopupUserData,
        pDefaultMessage, true, false, MPT_Warning, gpFlashMessageBox );
}

bool CP2PGameService::callGameMaster( const edStore &message,
                                      const uint32_t intervalMs,
                                      const uint32_t retries ) {
    return actionClient.callAction( gpOnline->getServices().GameMaster, message,
                                    {}, GetTickCountMs64(), intervalMs,
                                    retries );
}

bool CP2PGameService::hasGameMaster() {
    // FUN_00853420
    if ( sessionPlayerCount <= 0 || !bRefreshEnabled ) {
        return true;
    }
    if ( FreeRideMgr.isActive() ) {
        return false;
    }
    for ( int32_t i = 0; i < maxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer->isActive() && pPlayer->isMaster() ) {
            return true;
        }
    }
    return false;
}

bool CP2PGameService::onDeclareEvent( edStore &message ) {
    // FUN_00859d30 (CRC_R_DECLARE_EVENT)
    const uint16_t senderID = message.readUShort();
    const uint16_t eventID = message.readUShort();
    LobbyEventParams params;
    for ( uint32_t &value : params.Values ) {
        value = message.readUInteger();
    }
    params.Value64[0] = message.readULongLong();
    if ( message.getReadCursor() < message.getWrittenSize() ) {
        params.Value64[1] = message.readULongLong();
        if ( message.getReadCursor() < message.getWrittenSize() ) {
            params.Value = message.readInteger();
        }
    }
    OTDU_LOG_DEBUG( "CP2PGameService::OnIncomingAction(CRC_R_DECLARE_EVENT) : "
                    "event %u from id_sender=%d param1=%d param2=%d param3=%d "
                    "param4=%d param5=%d param6=%lld param7=%lld param8=%d\n",
                    eventID, senderID, params.Values[0], params.Values[1],
                    params.Values[2], params.Values[3], params.Values[4],
                    static_cast<long long>( params.Value64[0] ),
                    static_cast<long long>( params.Value64[1] ), params.Value );
    gLobbyNetworkService.onNetworkEvent( eventID, senderID, params );
    return true;
}

void CP2PGameService::installDeclaredCar( const int32_t index,
                                          const LobbyEventParams &params ) {
    // FUN_00806820 (event 2, CAR_HAS_CHANGED)
    static constexpr uint32_t kUnsetByte = 0xff;

    P2PPlayer *pPlayer = getPlayer( index );
    if ( pPlayer == nullptr ) {
        return;
    }

    // FUN_00404610
    Matrix4x4f_t transform = Matrix4x4f_t::Identity();
    const Eigen::Vector4f shiftOrigin = GSPhysics::GetShiftOrigin();
    transform.row( 3 ) = Eigen::Vector4f( shiftOrigin.x(), shiftOrigin.y(),
                                          shiftOrigin.z(), 1.0f )
                             .transpose();
    CarState *pCarState = pPlayer->getCarState();
    if ( pCarState != nullptr && pCarState->getPhysicsVehicle() != nullptr ) {
        transform = pCarState->getPhysicsVehicle()->getChassisWorldMatrix();
    }
    uninstallRemoteCar( pPlayer->getSlotIndex() );

    const auto readIndex = []( const uint32_t value ) {
        return ( value == kUnsetByte ) ? -1 : int32_t( value );
    };
    CP2PCar &car = pPlayer->getCar();
    const uint32_t indices = params.Values[1];
    car.dbCarID = int32_t( params.Values[0] );
    car.paintIndex = readIndex( indices & 0xff );
    car.rimID = readIndex( ( indices >> 8 ) & 0xff );
    car.interiorID = readIndex( ( indices >> 16 ) & 0xff );
    const uint32_t mainColor = params.Values[2];
    car.deluxeColors[0] =
        ColorRGBA( uint8_t( mainColor ), uint8_t( mainColor >> 8 ),
                   uint8_t( mainColor >> 16 ), 0u );
    car.deluxePaintType = uint8_t( mainColor >> 24 );
    const uint32_t logoColor = params.Values[3];
    car.deluxeColors[2] =
        ColorRGBA( uint8_t( logoColor ), uint8_t( logoColor >> 8 ),
                   uint8_t( logoColor >> 16 ), 0u );
    const uint32_t secondColor = params.Values[4];
    car.deluxeColors[1] =
        ColorRGBA( uint8_t( secondColor ), uint8_t( secondColor >> 8 ),
                   uint8_t( secondColor >> 16 ), 0u );
    car.packHashcode = params.Value64[0];
    car.asyncInstallCar(
        car.dbCarID, 0, car.paintIndex, car.rimID, car.interiorID,
        car.deluxePaintType, car.deluxeColors[0], car.deluxeColors[2],
        car.deluxeColors[1], car.deluxeColors[1], transform, car.packHashcode );
    if ( params.Value64[1] != 0ull ) {
        char group[sizeof( uint64_t ) + 1] = {};
        memcpy( group, &params.Value64[1], sizeof( uint64_t ) );
        car.setCarGroup( group );
    }
    car.packLevel = params.Value;
}

bool CP2PGameService::declareEvent( const uint16_t eventID,
                                    const LobbyEventParams &params ) {
    // FUN_0087fbe0
    static constexpr uint32_t kDeclareEventBufferSize = 0x80;

    uint8_t buffer[kDeclareEventBufferSize];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::RDeclareEvent() );
    message.writeUShort( uint16_t( localPlayerIndex ) );
    message.writeUShort( eventID );
    for ( const uint32_t value : params.Values ) {
        message.writeInteger( int32_t( value ) );
    }
    message.writeULongLong( params.Value64[0] );
    message.writeULongLong( params.Value64[1] );
    message.writeInteger( params.Value );
    return sendActionToOthers( message ) >= 0;
}

bool CP2PGameService::onDeclarePlayerState( edStore &message,
                                            const int32_t senderIndex ) {
    // FUN_00859d30 (CRC_E_DECLARE_PLAYER_STATE)
    const int32_t index = message.readInteger();
    if ( index != senderIndex ) {
        OTDU_LOG_DEBUG( "[client %d] req:CRC_E_DECLARE_PLAYER_STATE  "
                        "Inconsistency between packet infos & "
                        "edNetClient(packet says %d)\n",
                        senderIndex, index );
        return true;
    }
    const int32_t state = int32_t( message.readUInteger() );
    P2PPlayer *pPlayer = getPlayer( index );
    const int32_t previousState = pPlayer->getState();
    pPlayer->setState( state );
    OTDU_LOG_DEBUG( "CRC_E_DECLARE_PLAYER_STATE(player %d: %s) state changed "
                    "from %d to %d\n",
                    index, pPlayer->getName(), previousState, state );
    return true;
}

bool CP2PGameService::onStartSignal( edStore &message,
                                     const int32_t senderIndex ) {
    // FUN_00859d30 (CRC_E_START_SIGNAL)
    const int32_t gameMasterIndex = message.readByte();
    if ( gameMasterIndex != senderIndex ) {
        OTDU_LOG_DEBUG( "[client %d] req:CRC_E_START_SIGNAL  Inconsistency "
                        "between packet infos & edNetClient(packet says %d)\n",
                        senderIndex, gameMasterIndex );
        return true;
    }
    if ( pSessionListener != nullptr ) {
        pSessionListener->onStartSignal( gameMasterIndex );
    }
    return true;
}

bool CP2PGameService::sendMessageToPlayer( const int32_t index,
                                           const edStore &message ) {
    // FUN_00855fa0
    return sendActionToPlayer( index, message, kGameMessageIntervalMs,
                               kGameMessageRetries );
}

bool CP2PGameService::sendMessageToOthers( const edStore &message ) {
    // FUN_00856010
    return sendActionToOthers( message, -1, kGameMessageIntervalMs,
                               kGameMessageRetries ) >= 0;
}

int32_t CP2PGameService::onGameSessionEvent( const int32_t eventID ) {
    // FUN_00858dc0
    switch ( eventID ) {
    case GameSession::E_Unknown99:
        setKeepAliveTolerance( gNetConfig.getInt( "P2P_TIMEOUT" ) );
        return 1;
    case GameSession::E_Unknown9A:
    case GameSession::E_Release:
        return 0;
    case GameSession::E_Install:
        return installSessionResources();
    case GameSession::E_PollInstall:
        return int32_t( areSessionResourcesInstalled() );
    case GameSession::E_Unknown9D:
        validateInstalledResources();
        return 0;
    default:
        return -1;
    }
}

static VehicleBaseResources *GetLocalCarResource() {
    CarState *pCarState = gpScenaric->getLocalPlayer().getCarState();
    return ( pCarState != nullptr ) ? pCarState->getResource() : nullptr;
}

int32_t CP2PGameService::installSessionResources() {
    // FUN_00858dc0 (InitInstallResources)
    int32_t numInstalled = 0;
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() ) {
            continue;
        }
        CP2PCar &car = pPlayer->getCar();
        VehicleBaseResources *pLocalResource = GetLocalCarResource();
        if ( i == localPlayerIndex && pLocalResource != nullptr &&
             pLocalResource->isLoaded() ) {
            car.pResource = pLocalResource;
            OTDU_LOG_DEBUG( "InitInstallResources: local player resources "
                            "installed\n" );
            sendPosToOthers( true );
        } else if ( car.pResource == nullptr ) {
            GMMission *pMission = static_cast<GMMission *>( gpActiveGM );
            const Matrix4x4f_t gridMatrix =
                pMission->computeGridMatrix( numInstalled, sessionPlayerCount );
            pPlayer->setLastKnownPosition( gridMatrix.row( 3 ).transpose() );
            OTDU_LOG_DEBUG( "InitInstallResources: player %d (%s) placed on "
                            "the grid\n",
                            i, pPlayer->getName() );
        } else {
            OTDU_LOG_DEBUG( "InitInstallResources: player %d (%s) already "
                            "installed\n",
                            i, pPlayer->getName() );
        }
        numInstalled++;
    }
    return numInstalled;
}

bool CP2PGameService::areSessionResourcesInstalled() {
    // FUN_00858dc0 (IsResourcesInstalled)
    int32_t numActive = 0;
    int32_t numLoaded = 0;
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() ) {
            continue;
        }
        numActive++;
        VehicleBaseResources *pLocalResource = GetLocalCarResource();
        if ( i == localPlayerIndex && pLocalResource != nullptr &&
             pLocalResource->isLoaded() ) {
            numLoaded++;
            continue;
        }
        VehicleBaseResources *pResource = pPlayer->getCar().pResource;
        if ( pResource != nullptr && pResource->isLoaded() ) {
            OTDU_LOG_DEBUG( "IsResourcesInstalled: player %d loaded\n", i );
            numLoaded++;
        }
    }
    return numLoaded >= numActive;
}

void CP2PGameService::validateInstalledResources() {
    // FUN_00858dc0 (ValidInstalledResources)
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() ) {
            continue;
        }
        OTDU_LOG_DEBUG( "ValidInstalledResources: player %d (%s) %s %s\n", i,
                        pPlayer->getName(),
                        ( i == localPlayerIndex ) ? "LOCAL" : "REMOTE",
                        pPlayer->isMaster() ? "MASTER" : "SLAVE" );
        if ( i != localPlayerIndex ) {
            continue;
        }
        CP2PCar &car = pPlayer->getCar();
        if ( car.paintIndex == -1 &&
             gpDatabase->getNumColors( car.dbCarID ) > 0 ) {
            car.paintIndex = 0;
        }
        sendPosToOthers( true );
    }
}

bool CP2PGameService::onGameObjectDico( edStore &message,
                                        const int32_t senderIndex ) {
    // FUN_00859d30 (CRC_E_GAMEOBJECT_DICO)
    netStats.onIncomingMessage( message.getWrittenSize() );
    const uint32_t messageGameID = message.readUInteger();
    if ( messageGameID != gameID ) {
        OTDU_LOG_DEBUG(
            "at %.3f bad gameID in CRC_E_GAMEOBJECT_DICO %d != %d\n",
            double( getNetTimeMs() ) * 0.001, int32_t( messageGameID ),
            int32_t( gameID ) );
        return true;
    }
    if ( senderIndex == -1 ) {
        return true;
    }
    gGameObjectDico.onUnreliableAction( message, senderIndex );
    return true;
}

bool CP2PGameService::onP2PLogin( edNetActionClient::Request &request,
                                  const int32_t senderIndex ) {
    // FUN_00859d30 (r_p2plogin)
    edStore &message = request.Message;
    edStore &reply = request.Reply;

    if ( gameState != GS_Ready ) {
        OTDU_LOG_DEBUG( "CRC_R_P2PLOGIN=> GetGameState() != P2PGame_Ready , "
                        "not accepting P2PLogin\n" );
        reply.updateCRC( edNetRPC::AP2PLogin() );
        reply.writeInteger( 0xff );
        return true;
    }

    if ( !isLocalGameMaster() || gameID == 0u || !bGameMasterConfirmed ) {
        return true;
    }

    const uint32_t netTime = getNetTimeMs();

    uint8_t sessionBuffer[0x80];
    edStore sessionStore;
    sessionStore.bindExternalBuffer( sessionBuffer, sizeof( sessionBuffer ) );
    edNetSessionClientDesc session;
    if ( !message.popObjectNoAlloc( sessionStore ) ||
         !session.parse( sessionStore ) ) {
        return true;
    }

    ExtendedInfoGamespy extendedInfo;
    if ( !extendedInfo.unserialize( session.ExtendedInfo,
                                    session.ExtendedInfoSize ) ) {
        return true;
    }
    OTDU_LOG_DEBUG( "CRC_R_P2PLOGIN=>  CExtendedInfoGamespy (Pub=%s   "
                    "Priv=%s)\n",
                    extendedInfo.getPublicAddress().toString().c_str(),
                    extendedInfo.getPrivateAddress().toString().c_str() );

    const uint32_t sessionGameID = message.readUInteger();
    const uint32_t userID = message.readUInteger();
    if ( sessionGameID != gameID ) {
        OTDU_LOG_DEBUG( "bad gameID in joining %u != %u\n", sessionGameID,
                        gameID );
        reply.updateCRC( edNetRPC::AP2PLogin() );
        reply.writeInteger( -1 );
        return true;
    }

    const int32_t previousIndex = findIndexByUserID( userID );
    if ( previousIndex != -1 ) {
        const bool bNotifyListener =
            pSessionListener != nullptr &&
            gpTestDriveInstance->getActiveGameMode() == GM_Club;
        if ( bNotifyListener ) {
            pSessionListener->onPlayerRemoving( previousIndex );
        }
        uninstallPlayer( previousIndex );
        if ( bNotifyListener ) {
            pSessionListener->onPlayerRemoved( previousIndex );
        }
    }

    int32_t index = -1;
    if ( netBufferBank.isFull() ) {
        OTDU_LOG_DEBUG(
            "CRC_R_P2PLOGIN-> No more edNetBufferItem available\n" );
    } else {
        index = findFreeSlot();
    }

    if ( index == -1 ) {
        reply.updateCRC( edNetRPC::AP2PLogin() );
        reply.writeInteger( -2 );
        OTDU_LOG_DEBUG( "CActionListP2PGame::CRC_R_P2PLOGIN FAILED for %s ... "
                        "Session FULL\n",
                        request.Sender.toString().c_str() );
        sendNewConfig();
        return true;
    }

    P2PPlayer *pPlayer = getPlayer( index );
    message.popObjectNoAlloc( pPlayer->getDesc() );
    Matrix4x4f_t startMatrix = Matrix4x4f_t::Identity();
    pPlayer->unserialize( &startMatrix );
    pPlayer->getExtendedInfo().copyFrom( extendedInfo );

    if ( message.isWithinBounds() && message.readByte() == 1 ) {
        OTDU_LOG_DEBUG( "CRC_R_P2PLOGIN=> Player comes from GAME INVITE\n" );
        setKeepAliveTolerance( gNetConfig.getInt( "P2P_INITIALTIMEOUT" ) );
    }

    CP2PCar &car = pPlayer->getCar();
    pPlayer->setLastKnownPosition( startMatrix.row( 3 ).transpose() );
    if ( car.dbCarID != -1 ) {
        car.asyncInstallCar( car.dbCarID, car.dbTireID, car.paintIndex,
                             car.rimID, car.interiorID, car.deluxePaintType,
                             car.deluxeColors[0], car.deluxeColors[2],
                             car.deluxeColors[1], car.deluxeColors[3],
                             startMatrix, car.packHashcode );
    }

    activatePlayer( index, request.Sender, false );

    uint8_t keepAliveBuffer[0x20];
    edStore keepAlive;
    keepAlive.bindExternalBuffer( keepAliveBuffer, sizeof( keepAliveBuffer ) );
    keepAlive.updateCRC( edNetRPC::EKeepAlive() );
    keepAlive.writeInteger( int32_t( gameID ) );
    keepAlive.writeByte( 0 );
    sendUnreliableToPlayer( index, keepAlive );

    pPlayer->setNickname( session.Nickname );
    pPlayer->setUserID( userID );

    reply.updateCRC( edNetRPC::AP2PLogin() );
    reply.writeInteger( index );

    uint8_t sessionInfos[kSessionInfosCapacity];
    const uint32_t sessionInfosSize =
        buildSessionInfos( index, sessionInfos, netTime );
    request.BufferID =
        netBufferBank.addBuffer( sessionInfos, sessionInfosSize,
                                 kSessionInfosLifetimeMs, GetTickCountMs64() );
    request.BufferSize = sessionInfosSize;

    sendIncomingPlayer( index );
    if ( pSessionListener != nullptr ) {
        pSessionListener->onPlayerJoined( index );
    }
    OTDU_LOG_DEBUG( "CActionListP2PGame::CRC_R_P2PLOGIN Accepted for %s ...\n",
                    request.Sender.toString().c_str() );
    sendNewConfig();
    return true;
}

uint32_t CP2PGameService::buildSessionInfos( const int32_t joinerIndex,
                                             uint8_t *pBuffer,
                                             const uint32_t netTime ) {
    // FUN_00859d30 (r_p2plogin session infos)
    edStore infos;
    infos.bindExternalBuffer( pBuffer, kSessionInfosCapacity );
    infos.updateCRC( edNetRPC::CurrentSessionInfos() );
    infos.writeInteger( joinerIndex );
    infos.writeByte( bIsLobbying ? 1 : 0 );
    infos.writeInteger( int32_t( netTime ) );
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() || i == joinerIndex ) {
            continue;
        }
        infos.writeByte( uint8_t( i ) );
        pPlayer->serialize();
        infos.writeObject( pPlayer->getDesc() );
    }
    if ( infos.getStatus() != 0 ) {
        OTDU_LOG_ERROR( "Session infos overflow (%u bytes)\n",
                        kSessionInfosCapacity );
    }
    return infos.getWrittenSize();
}

bool CP2PGameService::onIncomingPlayer( edNetActionClient::Request &request ) {
    // FUN_00859d30 (e_incoming_player)
    edStore &message = request.Message;
    if ( bP2PLoginInProgress ) {
        OTDU_LOG_DEBUG( "[%s] CRC_E_INCOMING_PLAYER  refused => "
                        "_b_p2plogin_in_progress = true\n",
                        request.Sender.toString().c_str() );
        return false;
    }

    const uint32_t sessionGameID = message.readUInteger();
    if ( sessionGameID != gameID ) {
        OTDU_LOG_DEBUG( "bad gameID in CRC_E_INCOMING_PLAYER %u != %u\n",
                        sessionGameID, gameID );
        return true;
    }

    const int32_t index = message.readInteger();
    P2PPlayer *pPlayer = getPlayer( index );
    if ( isLocalGameMaster() &&
         ( pPlayer == nullptr || !pPlayer->isActive() ) ) {
        OTDU_LOG_DEBUG( "[%s] Inconsistency Master shall not receive incomings "
                        "players or this player is not active\n",
                        request.Sender.toString().c_str() );
        return true;
    }
    if ( pPlayer == nullptr ) {
        return true;
    }

    if ( pPlayer->isActive() ) {
        if ( pSessionListener != nullptr ) {
            pSessionListener->onPlayerRemoving( index );
        }
        uninstallPlayer( index );
        if ( pSessionListener != nullptr ) {
            pSessionListener->onPlayerRemoved( index );
        }
    }

    message.popObjectNoAlloc( pPlayer->getDesc() );
    Matrix4x4f_t startMatrix = Matrix4x4f_t::Identity();
    if ( !pPlayer->unserialize( &startMatrix ) ) {
        OTDU_LOG_DEBUG( "in CRC_E_INCOMING_PLAYER Unserialize() FAILED\n" );
        return true;
    }

    pPlayer->setAddress( GetRouteToPeer( pPlayer->getExtendedInfo() ) );
    activatePlayer( index, pPlayer->getAddress(), false );

    CP2PCar &car = pPlayer->getCar();
    pPlayer->setLastKnownPosition( startMatrix.row( 3 ).transpose() );
    car.setCarName( "" );
    if ( car.dbCarID != -1 ) {
        car.asyncInstallCar( car.dbCarID, car.dbTireID, car.paintIndex,
                             car.rimID, car.interiorID, car.deluxePaintType,
                             car.deluxeColors[0], car.deluxeColors[2],
                             car.deluxeColors[1], car.deluxeColors[3],
                             startMatrix, car.packHashcode );
    }

    incomingPlayerCount++;
    pPlayer->setLastReceiveTick( uint32_t( GetTickCountMs64() ) );
    if ( pSessionListener != nullptr ) {
        pSessionListener->onPlayerJoined( index );
    }
    return true;
}

bool CP2PGameService::onKeepAlive( edStore &message,
                                   const int32_t senderIndex ) {
    // FUN_00859d30 (e_keepalive)
    const uint32_t sessionGameID = message.readUInteger();
    if ( sessionGameID != gameID ) {
        OTDU_LOG_DEBUG( "[client %d] Inconsistency between packet infos & "
                        "edNetClient (packet says gameID %u but %u)\n",
                        senderIndex, sessionGameID, gameID );
        return true;
    }

    const int32_t index = message.readByte();
    if ( index != senderIndex ) {
        return false;
    }

    P2PPlayer *pPlayer = getPlayer( index );
    if ( pPlayer != nullptr && pPlayer->isActive() ) {
        pPlayer->setLastReceiveTick( uint32_t( GetTickCountMs64() ) );
    }
    return true;
}

bool CP2PGameService::onLeavingPlayer( edStore &message,
                                       const int32_t senderIndex ) {
    // FUN_00859d30 (e_leaving_player)
    const int32_t index = message.readInteger();
    if ( index != senderIndex ) {
        return false;
    }

    if ( getPlayer( index ) != nullptr ) {
        if ( pSessionListener != nullptr ) {
            pSessionListener->onPlayerRemoving( index );
        }
        uninstallPlayer( index );
        if ( pSessionListener != nullptr ) {
            pSessionListener->onPlayerRemoved( index );
        }
    }
    return true;
}

bool CP2PGameService::onPlayerState( edStore &message,
                                     const int32_t senderIndex ) {
    // FUN_00859d30 (e_p2p_player_state)
    const int32_t index = message.readInteger();
    if ( index != senderIndex ) {
        return false;
    }

    P2PPlayer *pPlayer = getPlayer( index );
    pPlayer->setFlags( message.readByte() );
    if ( pSessionListener != nullptr ) {
        pSessionListener->onPlayerState( index );
    }
    return true;
}

bool CP2PGameService::onNewConfig( edStore &message,
                                   const int32_t senderIndex ) {
    // FUN_00859d30 (e_new_config)
    if ( message.readByte() != senderIndex ) {
        return false;
    }

    // FUN_00852b60
    qosConfig.RetimeBandwidth = message.readFloat();
    qosConfig.GameObjectsBandwidth = message.readFloat();
    qosConfig.Unknown0 = message.readFloat();
    qosConfig.CorrectionDT = message.readFloat();
    qosConfig.RetimeDT = message.readFloat();
    qosConfig.Unknown1 = message.readFloat();
    message.readInteger();
    qosConfig.DebugMode = message.readInteger();
    qosConfig.CorrectionRange = message.readFloat();
    return true;
}

bool CP2PGameService::queryP2PLogin( const edNetAddress &host,
                                     const edNetSessionClientDesc &session,
                                     const uint32_t sessionGameID,
                                     P2PPlayer &loginPlayer ) {
    // FUN_0085e5b0
    bP2PLoginInProgress = false;
    hostAddress = host;
    gameID = sessionGameID;
    gameState = GS_P2PLoginInFlight;

    uint8_t sessionBuffer[0x80];
    edStore sessionStore;
    sessionStore.bindExternalBuffer( sessionBuffer, sizeof( sessionBuffer ) );
    session.write( sessionStore );

    loginPlayer.serialize();

    uint8_t loginBuffer[edNetSocket::kMaxDatagramSize];
    edStore login;
    login.bindExternalBuffer( loginBuffer, sizeof( loginBuffer ) );
    login.updateCRC( edNetRPC::RP2PLogin() );
    login.writeObject( sessionStore );
    login.writeInteger( int32_t( sessionGameID ) );
    login.writeInteger( int32_t( GetLocalUserID() ) );
    login.writeObject( loginPlayer.getDesc() );
    login.writeByte( gpScenaric->isP2PLoginFromInvite() ? 1 : 0 );

    loginStartTick = uint32_t( GetTickCountMs64() );
    const edNetAddress loginHost = host;
    if ( !sendToPeer(
             host, login, true, kLoginIntervalMs, kLoginRetries,
             [this, loginHost]( const edNetActionClient::Reply &reply ) {
                 onP2PLoginAnswer( reply, loginHost );
             } ) ) {
        return false;
    }

    OTDU_LOG_DEBUG(
        "========CP2PGameService::QueryP2PLogin(%s) DONE =========\n",
        host.toString().c_str() );
    bP2PLoginInProgress = true;
    return true;
}

void CP2PGameService::onP2PLoginAnswer( const edNetActionClient::Reply &reply,
                                        const edNetAddress &host ) {
    // FUN_0085e3d0
    hostAddress.IP = 0u;
    if ( !bP2PLoginInProgress ) {
        return;
    }

    if ( reply.Result != edNetActionClient::CR_Success ) {
        OTDU_LOG_DEBUG( "CRC_A_P2PLOGIN => P2PLogin Failed timeout\n" );
        onJoinSessionFailed( 5 );
        return;
    }
    if ( reply.pReply == nullptr ||
         reply.pReply->getStreamCRC() != edNetRPC::AP2PLogin() ) {
        OTDU_LOG_DEBUG( "_cb_queryp2plogin ??? no answer , no time out\n" );
        onJoinSessionFailed( 4 );
        return;
    }

    OTDU_LOG_DEBUG( "[P2PSession] P2PLogin to host took %u ms\n",
                    uint32_t( GetTickCountMs64() ) - loginStartTick );
    const int32_t index = reply.pReply->readInteger();
    if ( reply.BufferID == 0u || index == -1 ) {
        OTDU_LOG_DEBUG( "_cb_queryp2plogin CRC_A_P2PLOGIN => P2PLogin Failed "
                        "(index %d, netBufferID %u)\n",
                        index, reply.BufferID );
        onJoinSessionFailed( 3 );
        return;
    }
    if ( index == -2 ) {
        OTDU_LOG_DEBUG( "_cb_queryp2plogin CRC_A_P2PLOGIN => P2PLogin Failed "
                        "Session Full\n" );
        onJoinSessionFailed( 6 );
        return;
    }
    if ( reply.BufferSize > sessionInfosDownload.size() ) {
        onJoinSessionFailed( 4 );
        return;
    }

    const uint32_t size = reply.BufferSize;
    netBufferClient.getNetBuffer(
        host, reply.BufferID, sessionInfosDownload.data(), size,
        [this, host, size]( const bool bSuccess ) {
            // FUN_0085e2f0
            if ( !bSuccess ) {
                OTDU_LOG_DEBUG( "edNetServiceNetBufferPlayerList::"
                                "OnTransferComplete()->FAILED\n" );
                onJoinSessionFailed( 4 );
                return;
            }
            edStore infos;
            infos.bindExternalBuffer( sessionInfosDownload.data(), size );
            if ( infos.getStreamCRC() != edNetRPC::CurrentSessionInfos() ) {
                OTDU_LOG_DEBUG( "edNetServiceNetBufferPlayerList::"
                                "OnTransferComplete()->FAILED BAD CRC\n" );
                onJoinSessionFailed( 4 );
                return;
            }
            onSessionInfos( host, infos );
        },
        GetTickCountMs64() );
}

void CP2PGameService::onSessionInfos( const edNetAddress &host,
                                      edStore &infos ) {
    // FUN_0085dd00
    const int32_t yourIndex = infos.readInteger();
    if ( yourIndex < 0 ) {
        OTDU_LOG_DEBUG(
            "edNetServiceNetBufferPlayerList::OnP2PLoginAnswerOK()->"
            "ERROR BAD Index in NetBuffer\n" );
        onJoinSessionFailed( 4 );
        return;
    }

    bIsLobbying = ( infos.readByte() == 1 );
    sessionBlackList.clear();
    netClockLocalMs = uint32_t( GetTickCountMs64() );
    netClockServerMs = infos.readUInteger();
    gameState = GS_Ready;
    sessionUpdateTick = uint32_t( GetTickCountMs64() );

    while ( infos.isWithinBounds() ) {
        const uint32_t index = infos.readByte();
        if ( index >= uint32_t( kMaxPlayers ) ) {
            OTDU_LOG_DEBUG( "edNetServiceNetBufferPlayerList::"
                            "OnP2PLoginAnswerOK()->ERROR BAD player Index in "
                            "NetBuffer\n" );
            onJoinSessionFailed( 4 );
            return;
        }

        P2PPlayer *pPlayer = getPlayer( int32_t( index ) );
        uninstallRemoteCar( int32_t( index ) );
        infos.popObjectNoAlloc( pPlayer->getDesc() );
        Matrix4x4f_t startMatrix = Matrix4x4f_t::Identity();
        if ( !pPlayer->unserialize( &startMatrix ) ) {
            continue;
        }

        const ExtendedInfoGamespy &extendedInfo = pPlayer->getExtendedInfo();
        const int32_t descIndex = pPlayer->getRemoteSlotIndex();
        OTDU_LOG_DEBUG( "Unserializing player %s (%d). EXT Infos Public = %s, "
                        "Private = %s\n",
                        pPlayer->getName(), descIndex,
                        extendedInfo.getPublicAddress().toString().c_str(),
                        extendedInfo.getPrivateAddress().toString().c_str() );
        if ( descIndex == yourIndex ) {
            continue;
        }

        pPlayer->setNatNegotiated( false );
        if ( pPlayer->isMaster() ) {
            pPlayer->setAddress( host );
        } else if ( extendedInfo.PrivateIP == 0u ||
                    getProxy().getRelayMode() == edNetProxy::RM_Always ) {
            pPlayer->setAddress( extendedInfo.getPublicAddress() );
        } else if ( getProxy().getPublicAddress().IP ==
                    extendedInfo.PublicIP ) {
            pPlayer->setAddress( extendedInfo.getPrivateAddress() );
        } else {
            OTDU_LOG_DEBUG( "  using NAT negotioation\n" );
            pPlayer->setNatNegotiated( true );
            pPlayer->setAddress( extendedInfo.getPublicAddress() );
        }

        const bool bMaster = pPlayer->isMaster();
        activatePlayer( descIndex, pPlayer->getAddress(), bMaster );
        if ( bMaster ) {
            gameMasterIndex = descIndex;
        }
        pPlayer->setLocal( false );
        OTDU_LOG_DEBUG( "Activating NETWORK Player %d (%s) (master=%d)\n",
                        descIndex, pPlayer->getName(), bMaster );
        CP2PCar &car = pPlayer->getCar();
        pPlayer->setLastKnownPosition( startMatrix.row( 3 ).transpose() );
        if ( car.dbCarID != -1 ) {
            // Retail passes deluxeSec for deluxeSec2 here
            car.asyncInstallCar( car.dbCarID, car.dbTireID, car.paintIndex,
                                 car.rimID, car.interiorID, car.deluxePaintType,
                                 car.deluxeColors[0], car.deluxeColors[2],
                                 car.deluxeColors[1], car.deluxeColors[1],
                                 startMatrix, car.packHashcode );
        } else {
            OTDU_LOG_DEBUG( "**INFO** This player has no _DBCarId (%s)\n",
                            pPlayer->getAddress().toString().c_str() );
        }
        pPlayer->setLastReceiveTick(
            uint32_t( GetTickCountMs64() ) +
            uint32_t( gNetConfig.getInt( "P2P_TIMEOUT" ) ) );
        if ( pSessionListener != nullptr ) {
            pSessionListener->onPlayerJoined( descIndex );
        }
    }

    edNetSessionClientDesc localDesc;
    makeLocalSessionDesc( localDesc );
    installPlayer( yourIndex, localDesc, false );
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal != nullptr ) {
        pLocal->setReady( false );
        pLocal->setNatNegotiated( false );
    }

    bP2PLoginInProgress = false;
    if ( pSessionListener != nullptr ) {
        pSessionListener->onPlayerJoined( yourIndex );
    }
    if ( !FreeRideMgr.isActive() ) {
        probeStartTick = uint32_t( GetTickCountMs64() );
        bProbeInProgress = true;
    }
    OTDU_LOG_INFO( "Joined P2P session %u as player %d (%d players)\n", gameID,
                   yourIndex, sessionPlayerCount );
    LobbySessionClient &lobbyClient = gOnline.getLobbySessionClient();
    if ( lobbyClient.bJoined ) {
        gLobbyNetworkService.setSpectatorOrPlayerOnJoin();
        lobbyClient.bJoined = false;
        if ( lobbyClient.pLobby != nullptr ) {
            lobbyClient.pLobby->onJoinSessionResult( true, true );
        }
        if ( lobbyClient.pList != nullptr ) {
            lobbyClient.pList->getGamesList().onQuickMatchJoinResult( true );
        }
    }

    if ( !bIsLobbying && FreeRideMgr.isActive() ) {
        FreeRideMgr.onJoinedSession();
    }
}

void CP2PGameService::onJoinSessionFailed( const int32_t code ) {
    // FUN_0085dc20
    OTDU_LOG_WARN( "P2P join failed (code %d)\n", code );
    bP2PLoginInProgress = false;

    LobbySessionClient &lobbyClient = gOnline.getLobbySessionClient();
    if ( lobbyClient.bJoined ) {
        lobbyClient.bJoined = false;
        if ( lobbyClient.pLobby != nullptr ) {
            lobbyClient.pLobby->onJoinSessionResult( false, true );
        }
        if ( lobbyClient.pList != nullptr ) {
            lobbyClient.pList->getGamesList().onQuickMatchJoinResult( false );
        }
    }

    OTDU_LOG_DEBUG(
        "CRC_A_P2PLOGIN => P2PLogin Failed not accepted(netBufferID "
        "transfer FAILED)\n" );
    sessionBlackList.add( gameID, 300.0f );
    if ( FreeRideMgr.isActive() &&
         FreeRideMgr.getFreeRideState() == CP2PFreeRideMgr::FRS_InitialQuery ) {
        FreeRideMgr.reset();
        FreeRideMgr.setFreeRideState( CP2PFreeRideMgr::FRS_Scanning );
    }
    gameState = GS_JoinFailed;
    if ( pSessionListener != nullptr ) {
        pSessionListener->onSessionLost( gameID, code );
    }
}

void CP2PGameService::makeLocalSessionDesc( edNetSessionClientDesc &outDesc ) {
    // FUN_00416c10
    outDesc = edNetSessionClientDesc();
    edNetAddress::Resolve( "127.0.0.1", kDefaultPort, outDesc.Address );
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    if ( pSave != nullptr ) {
        strncpy( outDesc.Nickname, pSave->getDriver()->Nickname,
                 edNetSessionClientDesc::kNicknameLength );
    }

    ExtendedInfoGamespy extendedInfo;
    BuildLocalExtendedInfo( extendedInfo );
    outDesc.ExtendedInfoSize =
        std::min( extendedInfo.Store.getWrittenSize(),
                  edNetSessionClientDesc::kExtendedInfoCapacity );
    memcpy( outDesc.ExtendedInfo, extendedInfo.Store.getBuffer(),
            outDesc.ExtendedInfoSize );
}

void CP2PGameService::installPlayer( const int32_t index,
                                     const edNetSessionClientDesc &desc,
                                     const bool bMaster ) {
    // FUN_00856ef0
    OTDU_LOG_DEBUG(
        "===== CP2PGameService::InstallPlayer(index=%d, master=%d) ======\n",
        index, bMaster );
    localPlayerIndex = index;
    activatePlayer( index, desc.Address, bMaster );

    P2PPlayer *pPlayer = getPlayer( index );
    pPlayer->setLocal( true );
    pPlayer->setReachable( true );
    if ( bMaster ) {
        gameMasterIndex = index;
        pPlayer->setMaster( true );
    }
    pPlayer->setNatType( gpOnline->getNatType() );

    CP2PCar &car = pPlayer->getCar();
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    car.attachCarState( pLocalCar );
    EntityDriver *pDriver = nullptr;
    if ( pLocalCar != nullptr ) {
        pLocalCar->setP2POwner( pPlayer );
        pDriver = pLocalCar->getDriver();
    }
    car.setHasAvatar( pDriver != nullptr );
    if ( pDriver != nullptr ) {
        AvatarConfiguration avatarConfig;
        gpAvatar->readAvatarConfig( pDriver, avatarConfig ); // FUN_007f76d0
        avatarConfig.serializePacked( car.getAvatarDesc() ); // FUN_008ff820
    }

    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    if ( pSave != nullptr ) {
        pPlayer->setCountry( int32_t( pSave->getDriver()->getLocale() ) );
        pPlayer->setLevel( pSave->getAchievements()->getPlayerLevel() );
    }
    pPlayer->setUserID( GetLocalUserID() );
    pPlayer->setNickname( desc.Nickname );
    pPlayer->setICERank( localICERank );
    pPlayer->setSimuMode( gbSimuModeEnabled );

    if ( pLocalCar == nullptr || pSave == nullptr ) {
        car.dbCarID = -1;
        car.dbTireID = -1;
        car.paintIndex = -1;
        car.rimID = -1;
        car.interiorID = -1;
    } else {
        const GarageSlot &slot =
            pSave->getGarage()->pCars[pSave->getDriver()->CurrentCar];
        car.dbCarID = pLocalCar->getCarID();
        car.dbTireID = pLocalCar->getTireID();
        car.paintIndex = slot.paintIndex;
        car.rimID = slot.rimID;
        car.interiorID = slot.interiorID;
        car.deluxePaintType = uint8_t( slot.paintType );
        car.deluxeColors[0] = slot.deluxeMainColor;
        car.deluxeColors[2] = slot.deluxeLogoColor;
        car.deluxeColors[1] = slot.deluxeSecondColor;
        car.deluxeColors[3] = slot.deluxeSecondColor2;
        car.registerSender( index );
        car.packHashcode = slot.packHashcode;

        const CarConfig *pConfig = FindCarConfig( car.dbCarID );
        car.setCarName( ( pConfig != nullptr ) ? pConfig->FullName.c_str()
                                               : "" );
        DBEntryCarPhysicsData *pCarEntry =
            gpDatabase->getCarDBEntry( car.dbCarID );
        if ( pCarEntry != nullptr ) {
            car.setCarGroup( pCarEntry->CarGroup.pAsString );
            int32_t maxPackLevel = 0;
            car.packLevel = uint8_t( gpDatabase->getPackLevel(
                pCarEntry, car.packHashcode, &maxPackLevel ) );
        } else {
            car.setCarGroup( "" );
            car.packLevel = -1;
        }
    }
    OTDU_LOG_DEBUG( "========CP2PGameService::InstallPlayer() DONE ======\n" );
}

void CP2PGameService::activatePlayer( const int32_t index,
                                      const edNetAddress &peerAddress,
                                      const bool bMaster ) {
    // FUN_00855630
    P2PPlayer *pPlayer = getPlayer( index );
    if ( !pPlayer->isActive() ) {
        sessionPlayerCount++;
    }
    pPlayer->activate( peerAddress, bMaster );
    if ( index != localPlayerIndex ) {
        resetCorrection( index );
    }
    splitQoSBandwidth();

    if ( index == localPlayerIndex && gpEdNetGamespyManager != nullptr ) {
        edNetVoice &voice = gpEdNetGamespyManager->getVoice();
        voice.setLocalSource( index );
        voice.start();
        gpEdNetGamespyManager->applyVoiceSettings();
    }
}

bool CP2PGameService::uninstallPlayer( const int32_t index ) {
    // FUN_008596b0
    P2PPlayer *pPlayer = getPlayer( index );
    if ( pPlayer == nullptr || !pPlayer->isActive() ) {
        return false;
    }

    OTDU_LOG_INFO( "P2P player %d (%s) uninstalled\n", index,
                   pPlayer->getName() );
    uninstallRemoteCar( index );
    if ( index == gameMasterIndex && !bIsolated ) {
        newGameMasterRequired();
    }
    resetSlot( index );
    return true;
}

void CP2PGameService::newGameMasterRequired() {
    // FUN_00852c10
    const bool bInstantChallenge = gpScenaric->isInstantChallenge();
    const bool bClub = gpTestDriveInstance->getActiveGameMode() == GM_Club;
    if ( !bInstantChallenge && !FreeRideMgr.isActive() && !bClub ) {
        OTDU_LOG_DEBUG( "CP2PGameService::NewGameMasterRequired() "
                        "=>GetInterface()->OnSessionLost(%u)\n",
                        gameID );
        if ( pSessionListener != nullptr ) {
            pSessionListener->onSessionLost( gameID, 1 );
        }
        return;
    }

    bGameMasterConfirmed = false;
    const int32_t oldMaster = gameMasterIndex;
    bool bOnlyNATStrict = false;
    if ( bInstantChallenge || bClub ) {
        bOnlyNATStrict = true;
        for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
            P2PPlayer *pPlayer = getPlayer( i );
            if ( pPlayer->isActive() && pPlayer->getNatType() != 3 &&
                 i != oldMaster ) {
                bOnlyNATStrict = false;
                break;
            }
        }
    }

    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() || i == oldMaster ) {
            continue;
        }
        if ( pPlayer->getNatType() == 3 && !bOnlyNATStrict ) {
            continue;
        }

        P2PPlayer *pOldMaster = getPlayer( oldMaster );
        if ( pOldMaster != nullptr ) {
            pOldMaster->setMaster( false );
        }
        gameMasterIndex = i;
        OTDU_LOG_DEBUG( "CP2PGameService::NewGameMasterRequired() => new "
                        "GameMaster is %d => \"%s\" %s\n",
                        i, pPlayer->getName(),
                        bOnlyNATStrict ? "OnlyNATStrict" : "" );
        pPlayer->setMaster( true );
        if ( localPlayerIndex == gameMasterIndex ) {
            bGameMasterConfirmed = false;
            sessionUpdateTick =
                uint32_t( GetTickCountMs64() ) + kSessionUpdateIntervalMs;
            if ( pSessionListener != nullptr ) {
                pSessionListener->onBecameGameMaster();
            }
            P2PPlayer *pLocal = getLocalPlayer();
            OTDU_LOG_DEBUG( "CP2PGameService::NewGameMasterRequired()=> KEYS "
                            "owner is now \"%s\"\n",
                            ( pLocal != nullptr ) ? pLocal->getName()
                                                  : "?????" );
        }
        return;
    }
}

void CP2PGameService::resetSlot( const int32_t index ) {
    // FUN_008555b0
    if ( index == spectatedPlayerIndex ) {
        spectatedPlayerIndex = -1;
    }
    FreeRideMgr.onPlayerRemoved( index );
    P2PPlayer *pPlayer = getPlayer( index );
    pPlayer->getCar().clearBudgetDeferred();
    if ( pPlayer->isActive() ) {
        sessionPlayerCount--;
        if ( !pPlayer->isLocal() ) {
            proxy.unregisterRoute( pPlayer->getAddress() );
        }
    }
    pPlayer->reset();
    splitQoSBandwidth();
}

int32_t CP2PGameService::findIndexByAddress( const edNetAddress &peerAddress ) {
    // FUN_008536d0
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer->isActive() && !pPlayer->isLocal() &&
             pPlayer->getAddress() == peerAddress ) {
            return i;
        }
    }
    return -1;
}

int32_t CP2PGameService::findIndexByUserID( const uint32_t userID ) {
    // FUN_00853650
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer->isActive() && pPlayer->getUserID() == userID ) {
            return i;
        }
    }
    return -1;
}

int32_t CP2PGameService::findFreeSlot() {
    // FUN_00853600
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        if ( !getPlayer( i )->isActive() ) {
            return i;
        }
    }
    return -1;
}

bool CP2PGameService::isLocalGameMaster() {
    // FUN_004183b0
    P2PPlayer *pLocal = getLocalPlayer();
    return pLocal != nullptr && pLocal->isMaster();
}

uint32_t CP2PGameService::getNetTimeMs() const {
    // FUN_00417080
    return netClockServerMs - netClockLocalMs + uint32_t( GetTickCountMs64() );
}

bool CP2PGameService::sendToPeer( const edNetAddress &destination,
                                  const edStore &message,
                                  const bool bReliable,
                                  const uint32_t intervalMs,
                                  const uint32_t retries,
                                  edNetActionClient::Callback_t callback ) {
    // FUN_00625aa0 / FUN_00626310
    if ( !destination.isValid() ) {
        return false;
    }
    if ( !bReliable ) {
        return pTransport->sendUnreliable( destination, message );
    }
    const uint16_t requestCRC = message.getStreamCRC();
    return pTransport->sendReliable(
        destination, message, GetTickCountMs64(), intervalMs, retries,
        [this, destination, requestCRC, callback = std::move( callback )](
            const edNetActionClient::Reply &reply ) {
            if ( callback ) {
                callback( reply );
            }
            onActionComplete( destination, requestCRC, reply );
        } );
}

void CP2PGameService::onActionComplete(
    const edNetAddress &destination,
    const uint16_t requestCRC,
    const edNetActionClient::Reply &reply ) {
    // FUN_00859490
    const bool bAcked = reply.Result == edNetActionClient::CR_Success;
    const int32_t senderIndex = findIndexByAddress( destination );
    if ( gpTestDriveInstance->getActiveGameMode() == GM_FreeRide &&
         requestCRC == edNetRPC::RAskLockStateWith() && !bAcked &&
         gpMngInGameMenu != nullptr && senderIndex != -1 ) {
        gpMngInGameMenu->clearAskingToLockWith( senderIndex );
    }

    if ( pSessionListener != nullptr ) {
        pSessionListener->onActionAnswer( senderIndex, requestCRC, bAcked,
                                          reply.pReply );
    }

    const uint16_t answerCRC =
        reply.pReply != nullptr ? reply.pReply->getStreamCRC() : 0u;
    OTDU_LOG_DEBUG(
        "CActionListP2PGame::OnActionComplete()=>[0x%04X,%s] "
        "Answer=>[0x%04X,%s]\n",
        requestCRC, gEdStoreBank.getWellknownCRCName( requestCRC, "???" ),
        answerCRC, gEdStoreBank.getWellknownCRCName( answerCRC, "???" ) );
}

void CP2PGameService::setPlayersPhotoMode( const bool bPhotoMode ) {
    // FUN_00853320
    for ( P2PPlayer &player : players ) {
        player.getCar().getGhost().bPhotoMode = bPhotoMode;
    }
}

bool CP2PGameService::sendToGameMaster( const edStore &message ) {
    // FUN_00625aa0
    const edNetAddress &gameMaster = gpOnline->getServices().GameMaster;
    if ( gameMaster.IP == 0u ) {
        return false;
    }
    actionClient.callActionUnreliable( gameMaster, message );
    return true;
}

bool CP2PGameService::sendToGPSTracker( const edStore &message ) {
    // FUN_00625aa0
    const edNetAddress &gpsTracker = gpOnline->getServices().GPSTracker;
    if ( gpsTracker.IP == 0u ) {
        return false;
    }
    actionClient.callActionUnreliable( gpsTracker, message );
    return true;
}

bool CP2PGameService::sendToUserMap( const edStore &message ) {
    // FUN_00625aa0
    const edNetAddress &userMap = gpOnline->getServices().UserMap;
    if ( userMap.IP == 0u ) {
        return false;
    }
    actionClient.callActionUnreliable( userMap, message );
    return true;
}

void CP2PGameService::clearTrackUsers() {
    // FUN_006ca160
    for ( edNetGPSTracker::TrackUser &user : trackUsers ) {
        user.clear();
    }
}

void CP2PGameService::resetTrackerTables() {
    // FUN_0087bc70
    playerDensityMap.fill( 0u );
    spotDensity.fill( 0u );
    densityMapNumPlayers = 0u;
    spotDensityNumSpots = 0;
    numTrackUsers = 0;
}

void CP2PGameService::refreshTrackerPolls() {
    // FUN_0085cb70
    if ( gpTestDriveInstance == nullptr ) {
        return;
    }

    const eGameMode activeGameMode = gpTestDriveInstance->getActiveGameMode();
    const float densityMapPeriod = gNetConfig.getFloat( "DENSITY_MAP_DT" );
    if ( activeGameMode == GM_Map || activeGameMode == GM_Lobby ||
         activeGameMode == GM_FreeRide || activeGameMode == GM_Club ) {
        if ( lastSessionDensitySeconds + densityMapPeriod < GetTimeSeconds() ) {
            sendSessionDensityRequest();
            lastSessionDensitySeconds = GetTimeSeconds();
        }
    }
    if ( activeGameMode != GM_Map ) {
        return;
    }

    if ( lastDensityMapSeconds + densityMapPeriod < GetTimeSeconds() ) {
        sendDensityMapRequest();
        lastDensityMapSeconds = GetTimeSeconds();
    }

    const float trackUsersPeriod = gNetConfig.getFloat( "DENSITY_PLAYERS_DT" );
    if ( lastTrackUsersSeconds + trackUsersPeriod >= GetTimeSeconds() ) {
        return;
    }

    Eigen::Vector4f position = *gpWorld->getStreamingPositionPtr();
    if ( gpMngSpots != nullptr ) {
        const MapSpotRecord *pSelected = gpMngSpots->getSelectedRecord();
        GMMap *pMap = gpMngSpots->getOwner();
        if ( pSelected != nullptr ) {
            position = pSelected->Position;
        } else if ( gMapActiveFilterMode == kMapFilterFreeMode &&
                    pMap != nullptr ) {
            ScreenToWorldGround( Eigen::Vector2f( pMap->getCursorX(),
                                                  1.0f - pMap->getCursorY() ),
                                 position );
        }
    }
    sendTrackUsersRequest( position );
    lastTrackUsersSeconds = GetTimeSeconds();
}

void CP2PGameService::refreshSpotDensity() {
    // FUN_0085cb70
    P2PPlayer *pLocal = getLocalPlayer();
    if ( gameID == 0u || pLocal == nullptr || !pLocal->isMaster() ||
         FreeRideMgr.isActive() || sessionSpotHashcode == 0ull ) {
        return;
    }
    const uint32_t now = uint32_t( GetTickCountMs64() );
    if ( now <= densityUpdateTick +
                    uint32_t( gNetConfig.getInt( "DENSITY_SPOTS_DT" ) ) ) {
        return;
    }
    densityUpdateTick = now;
    if ( gpScenaric->getClubChallengeKind() != 0 ) {
        return;
    }

    // FUN_00629480
    edNetSessionMaster::UpdateSpotDensityEvent event;
    event.SpotHashcode = sessionSpotHashcode;
    event.NumPlayers = uint8_t( getSessionPlayerCount() );
    edStore message;
    event.write( message );
    sendToGameMaster( message );
}

bool CP2PGameService::sendSessionDensityRequest() {
    // FUN_0086f330
    edStore message;
    message.updateCRC( edNetRPC::RSessionDensity() );
    return sendToGameMaster( message );
}

bool CP2PGameService::sendDensityMapRequest() {
    // FUN_0086f240
    edNetGPSTracker::DensityMapRequest request;
    request.ClientType = uint16_t( TestDrive::CRC::Protocol );
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    request.Level = ( pSave != nullptr && pSave->isReady() )
                        ? uint8_t( pSave->getAchievements()->getPlayerLevel() )
                        : 0u;
    request.FilterSubcat = gMapPlayerFilterMask;
    edStore message;
    request.write( message );
    return sendToGPSTracker( message );
}

bool CP2PGameService::sendTrackUsersRequest( const Eigen::Vector4f &position ) {
    // FUN_0086f070
    edNetGPSTracker::TrackUsersRequest request;
    request.ClientType = uint16_t( TestDrive::CRC::Protocol );
    const Driver *pDriver = gpScenaric->getLocalPlayer().getDriver();
    if ( pDriver != nullptr ) {
        request.UserID = pDriver->ID;
        request.TeamID = pDriver->TeamID;
    }
    request.GameID = gameID;
    request.NumUsers = edNetGPSTracker::kMaxTrackUsers;
    request.X = position.x();
    request.Y = position.y();
    request.Z = position.z();
    request.FilterSubcat = gMapPlayerFilterMask;
    const FriendIDsStatus &friends = gpOnline->getServices().getFriendIDs();
    for ( uint32_t i = 0; i < friends.Count; i++ ) {
        if ( friends.Entries[i].UserID != 0u ) {
            request.FriendIDs.push_back( friends.Entries[i].UserID );
        }
    }
    edStore message;
    request.write( message );
    return sendToGPSTracker( message );
}

static bool IsPositionUnreachable( const Eigen::Vector4f &position ) {
    // FUN_008588e0
    const SavedRoadDiscovery *pRoads =
        gpPlayerData->getLoadedSave()->getRoadDiscovery();
    AiRoadLocation location;
    if ( !ProjectOnRoad( position, nullptr, nullptr, false, &location ) ||
         location.It.pRoad == nullptr ) {
        return true;
    }
    const int32_t roadID = int32_t( location.It.pRoad->ID );
    return pRoads->isRoadLocked( roadID, location.It.IndEntity ) ||
           !IsRoadAvailable( uint32_t( roadID ) );
}

bool CP2PGameService::onTrackUsers( edStore &message ) {
    // FUN_00859d30
    edNetGPSTracker::TrackUsersReply reply;
    reply.parse( message );
    numTrackUsers = int32_t( reply.Users.size() );
    for ( int32_t i = 0; i < numTrackUsers; i++ ) {
        edNetGPSTracker::TrackUser &user = trackUsers[i];
        user = reply.Users[i];
        user.bUnreachable = IsPositionUnreachable(
            Eigen::Vector4f( user.X, user.Y, user.Z, 0.0f ) );
        OTDU_LOG_DEBUG( "CRC_GPSTRACKER_A_TRACK_USERS->%s at (%.0f,%.0f,%.0f) "
                        "GameID=%u carId=%u lvl=%u id=%d\n",
                        user.Name, user.X, user.Y, user.Z, user.GameID,
                        user.CarID, user.Level, user.UserID );
    }
    OTDU_LOG_DEBUG( "players near : nb player %d\n", numTrackUsers );
    bTrackUsersDirty = true;
    return true;
}

bool CP2PGameService::onDensityMap( edStore &message ) {
    // FUN_00859d30
    edNetGPSTracker::DensityMapReply reply;
    reply.parse( message );
    memcpy( playerDensityMap.data(), reply.Map, playerDensityMap.size() );
    densityMapUnknown = reply.Unknown;
    densityMapNumPlayers = reply.NumPlayers;
    return true;
}

bool CP2PGameService::onSessionDensity( edStore &message ) {
    // FUN_00859d30
    edNetSessionMaster::SessionDensityReply reply;
    reply.parse( message );
    spotDensityNumSpots = reply.NumSpots;
    spotDensityMaxGames = reply.MaxGames;
    if ( spotDensityMaxGames > 0 && spotDensityNumSpots > 0 ) {
        memcpy( spotDensity.data(), reply.Buffer.data(),
                std::min( reply.Buffer.size(), spotDensity.size() ) );
    }
    return true;
}

bool CP2PGameService::sendGetSessionInfos( const uint32_t sessionGameID ) {
    // FUN_00628e70
    edNetSessionMaster::GetSessionInfosRequest request;
    request.GameID = sessionGameID;
    edStore message;
    request.write( message );
    actionClient.callAction( gpOnline->getServices().GameMaster, message, {},
                             GetTickCountMs64(), kGetSessionInfosIntervalMs,
                             kGetSessionInfosRetries );
    return true;
}

void CP2PGameService::sendPlayerInfosUpdate(
    const edNetCreateOrJoinExtraInfos &infos ) {
    // FUN_00861a30
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal == nullptr ) {
        return;
    }
    edStore infosStore;
    infos.write( infosStore );

    edStore message;
    message.updateCRC( edNetRPC::EUpdateGameSessionPlayerInfosEx() );
    message.writeInteger( int32_t( gameID ) );
    message.writeByte( uint8_t( pLocal->getSlotIndex() ) );
    message.writeObject( infosStore );
    sendToGameMaster( message );
}

void CP2PGameService::sendUpdateFreeRide() {
    // FUN_0085cb70
    P2PPlayer *pLocal = getLocalPlayer();
    edNetSessionMaster::UpdateFreeRideRequest request;
    edNetSessionFreeRide &session = request.Session;
    strncpy( session.Protocol, kFreeRideProtocolName,
             edNetSessionFreeRide::kStringLength );
    strncpy( session.Version, gpOnline->getFreeRideVersion(),
             edNetSessionFreeRide::kStringLength );
    session.ID = uint64_t( GetLocalUserID() );
    session.GameID = gameID;
    session.NumPlayers = uint8_t( getSessionPlayerCount() );
    session.MaxPlayers = uint8_t( getFreeRideMaxPlayers() );
    session.Level = 0u;
    const FRGroup *pGroup = FreeRideMgr.getGroup( pLocal->getGroupIndex() );
    if ( pGroup != nullptr ) {
        std::copy( pGroup->BBox, pGroup->BBox + 4, session.BBox );
    }

    fillSessionExtraInfos( session, getFreeRideMaxPlayers() );

    OTDU_LOG_DEBUG( "at %.3f Sending UpdateGameMasterFreeRideSession() gameID "
                    "%u (%s) players %d...\n",
                    GetTimeMs() / 1000.0, gameID, session.Version,
                    getSessionPlayerCount() );
    edStore message;
    request.write( message );
    sendToGameMaster( message );
}

void CP2PGameService::sendUpdateClubSession() {
    // FUN_0085d4ec (inlined in refresh)
    const Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    edNetSessionMaster::UpdateFreeRideRequest request;
    edNetSessionFreeRide &session = request.Session;
    strncpy( session.Protocol, kFreeRideProtocolName,
             edNetSessionFreeRide::kStringLength );
    snprintf( session.Version, sizeof( session.Version ), "CLUB_%u %s",
              pDriver->TeamID, gpOnline->getFreeRideVersion() );
    session.ID = uint64_t( GetLocalUserID() );
    session.GameID = gameID;
    session.NumPlayers = uint8_t( getSessionPlayerCount() );
    session.MaxPlayers = uint8_t( kClubSessionMaxPlayers );
    session.Level = 0u;
    session.BBox[0] = kClubSessionBBoxMin;
    session.BBox[1] = kClubSessionBBoxMin;
    session.BBox[2] = kClubSessionBBoxMax;
    session.BBox[3] = kClubSessionBBoxMax;
    fillSessionExtraInfos( session, kClubSessionMaxPlayers );

    OTDU_LOG_DEBUG( "at %.3f Sending UpdateGameMasterClubSession() gameID %u "
                    "(%s) players %d...\n",
                    GetTimeMs() / 1000.0, gameID, session.Version,
                    getSessionPlayerCount() );
    edStore message;
    request.write( message );
    sendToGameMaster( message );
}

void CP2PGameService::fillSessionExtraInfos( edNetSessionFreeRide &session,
                                             const int32_t maxPlayers ) {
    // FUN_0085cb70 / FUN_0085d4ec (inlined)
    edNetGameSessionExtraInfos extra;
    for ( int32_t i = 0; i < maxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() ) {
            continue;
        }
        edNetGameSessionExtraInfos::Member member;
        member.NatType = uint8_t( pPlayer->getNatType() );
        member.UserID = pPlayer->getUserID();
        member.ClientType = uint16_t( TestDrive::CRC::Protocol );
        member.Language =
            uint8_t( TestDrive::StringToLocale( gpPlayerData->getLanguage() ) );
        member.DBCarID = uint32_t( pPlayer->getCar().dbCarID );
        member.Level = uint8_t( pPlayer->getLevel() );
        extra.Members.push_back( member );
    }
    edStore extraStore;
    extra.write( extraStore );
    session.Extra.assign( extraStore.getBuffer(),
                          extraStore.getBuffer() +
                              extraStore.getWrittenSize() );

    edNetGamespyKeys keys;
    BuildLocalGamespyKeys( keys );
    session.setKeys( keys );
}

int32_t CP2PGameService::sendUnreliableToOthers( const edStore &message ) {
    // FUN_00852fb0
    int32_t numSent = 0;
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() || pPlayer->isLocal() ) {
            continue;
        }
        pPlayer->getNetStats().addSentBytes( message.getWrittenSize() );
        sendToPeer( pPlayer->getAddress(), message, false );
        numSent++;
    }
    return numSent;
}

int32_t CP2PGameService::sendUnreliableToCarPeers( const edStore &message ) {
    // FUN_00853050
    int32_t numSent = 0;
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() || pPlayer->isLocal() ||
             !pPlayer->getCar().isPhysicsEnabled() ) {
            continue;
        }
        pPlayer->getNetStats().addSentBytes( message.getWrittenSize() );
        sendToPeer( pPlayer->getAddress(), message, false );
        numSent++;
    }
    return numSent;
}

void CP2PGameService::queueUnreliableSend( const int32_t index,
                                           const edStore &message ) {
    std::lock_guard<std::mutex> lock( queuedSendsMutex );
    QueuedSend &queued = queuedSends.emplace_back();
    queued.Destination = index;
    queued.Size = std::min( message.getWrittenSize(), QueuedSend::kCapacity );
    memcpy( queued.Data.data(), message.getBuffer(), queued.Size );
}

void CP2PGameService::flushQueuedSends() {
    std::vector<QueuedSend> sends;
    {
        std::lock_guard<std::mutex> lock( queuedSendsMutex );
        sends.swap( queuedSends );
    }
#ifdef OTDU_DEVBUILD
    gDebugP2PCarStateSent += uint32_t( sends.size() );
#endif
    for ( QueuedSend &queued : sends ) {
        edStore message;
        message.bindExternalBuffer( queued.Data.data(), queued.Size );
        if ( queued.Destination == QueuedSend::kToCarPeers ) {
            sendUnreliableToCarPeers( message );
        } else {
            sendUnreliableToPlayer( queued.Destination, message );
        }
    }
}

bool CP2PGameService::sendUnreliableToPlayer( const int32_t index,
                                              const edStore &message ) {
    // FUN_008530f0
    P2PPlayer *pPlayer = getPlayer( index );
    if ( pPlayer == nullptr || !pPlayer->isActive() || pPlayer->isLocal() ) {
        return false;
    }
    pPlayer->getNetStats().addSentBytes( message.getWrittenSize() );
    return sendToPeer( pPlayer->getAddress(), message, false );
}

bool CP2PGameService::sendActionToPlayer( const int32_t index,
                                          const edStore &message,
                                          const uint32_t intervalMs,
                                          const uint32_t retries ) {
    // FUN_00854d70
    P2PPlayer *pPlayer = getPlayer( index );
    if ( pPlayer == nullptr || !pPlayer->isActive() ) {
        OTDU_LOG_DEBUG( "CP2PGameService::SendActionToPlayer(%d, %04X) "
                        "...FAILED=>Not active\n",
                        index, message.getStreamCRC() );
        return false;
    }
    pPlayer->getNetStats().addSentBytes( message.getWrittenSize() );
    replayServer.copyReliable( message );
    return sendToPeer( pPlayer->getAddress(), message, true, intervalMs,
                       retries );
}

bool CP2PGameService::sendSimpleActionToPlayer( const int32_t index,
                                                const uint16_t crc ) {
    // FUN_00855c70
    P2PPlayer *pPlayer = getPlayer( index );
    if ( pPlayer == nullptr || !pPlayer->isActive() ) {
        return false;
    }
    uint8_t buffer[0x10];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( crc );
    return sendActionToPlayer( pPlayer->getSlotIndex(), message );
}

int32_t CP2PGameService::sendActionToOthers( const edStore &message,
                                             const int32_t exceptIndex,
                                             const uint32_t intervalMs,
                                             const uint32_t retries ) {
    // FUN_00855d40
    int32_t numSent = 0;
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() || pPlayer->isLocal() || i == exceptIndex ) {
            continue;
        }
        if ( sendActionToPlayer( i, message, intervalMs, retries ) ) {
            numSent++;
        }
    }
    return numSent;
}

int32_t CP2PGameService::sendActionToLockedPlayers( const edStore &message ) {
    // FUN_00855e60
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal == nullptr ) {
        return 0;
    }
    int32_t numSent = 0;
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() || !pLocal->isLockedWith( i ) ||
             pPlayer->isLocal() ) {
            continue;
        }
        if ( sendActionToPlayer( i, message,
                                 edNetActionClient::DefaultIntervalMs,
                                 edNetActionClient::DefaultRetries ) ) {
            numSent++;
        }
    }
    return numSent;
}

bool CP2PGameService::sendIncomingPlayer( const int32_t index ) {
    // FUN_008583f0
    P2PPlayer *pPlayer = getPlayer( index );
    if ( pPlayer == nullptr ) {
        return false;
    }
    pPlayer->serialize();

    uint8_t buffer[edNetSocket::kMaxDatagramSize];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::EIncomingPlayer() );
    message.writeInteger( int32_t( gameID ) );
    message.writeInteger( index );
    message.writeObject( pPlayer->getDesc() );
    return sendActionToOthers( message, index, kSessionEventIntervalMs,
                               kSessionEventRetries ) >= 0;
}

bool CP2PGameService::sendPlayerState() {
    // FUN_00858300
    P2PPlayer *pLocal = getLocalPlayer();
    if ( !bRefreshEnabled || pLocal == nullptr ) {
        return false;
    }
    pLocal->serialize();

    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::EP2PPlayerState() );
    message.writeInteger( localPlayerIndex );
    message.writeByte( pLocal->getFlags() );
    return sendActionToOthers( message, localPlayerIndex,
                               kSessionEventIntervalMs,
                               kSessionEventRetries ) >= 0;
}

void CP2PGameService::sendKeepAlive() {
    // FUN_0085cb70 (e_keepalive)
    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::EKeepAlive() );
    message.writeInteger( int32_t( gameID ) );
    message.writeByte( uint8_t( localPlayerIndex ) );
    sendUnreliableToOthers( message );

    if ( proxy.getRelayMode() == edNetProxy::RM_Fallback ) {
        sendDirectProbes( message );
    }
}

int32_t CP2PGameService::getMaxRemoteCars() const {
    if ( gMaxVisiblePlayers > 0 ) {
        return std::max( gMaxVisiblePlayers - 1, 1 );
    }
    return std::clamp( gNetConfig.getInt( "P2P_MAX_REMOTE_CARS" ), 1,
                       int32_t( kP2PRetailMaxPlayers ) - 1 );
}

static bool IsRemoteCarInUse( CP2PCar &car ) {
    return car.getCarState() != nullptr ||
           car.getState() == CP2PCar::S_Loading ||
           car.getState() == CP2PCar::S_WaitingForUnload;
}

bool CP2PGameService::hasRemoteCarBudget() {
    int32_t numInUse = 0;
    int32_t numLoading = 0;
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( i == localPlayerIndex || !pPlayer->isActive() ||
             pPlayer->isLocal() ) {
            continue;
        }
        CP2PCar &car = pPlayer->getCar();
        if ( IsRemoteCarInUse( car ) ) {
            numInUse++;
            numLoading += ( car.getCarState() == nullptr ) ? 1 : 0;
        }
    }
    int32_t numFreeSlots = 0;
    for ( int32_t i = 0; i < int32_t( AiPool::kFirstCarStateSlot ); i++ ) {
        numFreeSlots += gpCarState->isCarStateUsed( i ) ? 0 : 1;
    }
    if ( gMaxVisiblePlayers > 0 ) {
        for ( int32_t i = int32_t( kFirstExtraPlayerCarSlot );
              i < int32_t( kMaxNumVehicles ); i++ ) {
            numFreeSlots += gpCarState->isCarStateUsed( i ) ? 0 : 1;
        }
    }
    return numInUse < getMaxRemoteCars() && numLoading < numFreeSlots;
}

void CP2PGameService::refreshRemoteCarBudget() {
    const uint32_t now = uint32_t( GetTickCountMs64() );
    if ( now < nextRemoteCarBudgetTick ) {
        return;
    }
    nextRemoteCarBudgetTick = now + kRemoteCarBudgetIntervalMs;

    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal == nullptr || !pLocal->isActive() ||
         !isRemoteCarInstallAllowed() ) {
        return;
    }
    const Eigen::Vector4f origin = pLocal->getLastKnownPosition();

    int32_t nearestDeferred = -1;
    float nearestDeferredSq = std::numeric_limits<float>::max();
    int32_t farthestInstalled = -1;
    float farthestInstalledSq = -1.0f;
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( i == localPlayerIndex || !pPlayer->isActive() ) {
            continue;
        }
        CP2PCar &car = pPlayer->getCar();
        if ( car.isBudgetDeferred() ) {
            car.trackUninstalledPose( pPlayer->getReplication() );
            const float distanceSq =
                ( pPlayer->getLastKnownPosition() - origin ).squaredNorm();
            if ( distanceSq < nearestDeferredSq ) {
                nearestDeferredSq = distanceSq;
                nearestDeferred = i;
            }
            continue;
        }
        if ( !IsRemoteCarInUse( car ) ) {
            continue;
        }
        if ( car.getState() == CP2PCar::S_Loaded &&
             car.getCarState() != nullptr ) {
            const float distanceSq =
                ( car.getPoseSnapshot().row( 3 ).transpose() - origin )
                    .squaredNorm();
            if ( distanceSq > farthestInstalledSq ) {
                farthestInstalledSq = distanceSq;
                farthestInstalled = i;
            }
        }
    }

    if ( nearestDeferred == -1 ) {
        return;
    }
    if ( hasRemoteCarBudget() ) {
        OTDU_LOG_INFO( "P2P remote car budget: installing player %d (%s, %.0f "
                       "m)\n",
                       nearestDeferred, getPlayer( nearestDeferred )->getName(),
                       std::sqrt( nearestDeferredSq ) );
        getPlayer( nearestDeferred )->getCar().installDeferred();
        return;
    }
    if ( farthestInstalled != -1 &&
         farthestInstalledSq >
             nearestDeferredSq * kRemoteCarSwapHysteresisSq ) {
        OTDU_LOG_INFO( "P2P remote car budget: unloading player %d (%s, %.0f "
                       "m) for player %d (%.0f m)\n",
                       farthestInstalled,
                       getPlayer( farthestInstalled )->getName(),
                       std::sqrt( farthestInstalledSq ), nearestDeferred,
                       std::sqrt( nearestDeferredSq ) );
        getPlayer( farthestInstalled )->getCar().evictToBudget();
    }
}

void CP2PGameService::refreshRelayedPeers() {
    // OTDU_ADDITION
    const bool bRelayAlways = proxy.getRelayMode() == edNetProxy::RM_Always;
    for ( P2PPlayer &player : players ) {
        player.getReplication().bRelayed =
            player.isActive() && !player.isLocal() &&
            ( bRelayAlways || proxy.isRouted( player.getAddress() ) );
    }
}

int32_t CP2PGameService::getFreeRideMaxPlayers() const {
    return ( proxy.getRelayMode() != edNetProxy::RM_Off )
               ? kRelayedFreeRideMaxPlayers
               : kFreeRideMaxPlayers;
}

void CP2PGameService::sendDirectProbes( const edStore &keepAlive ) {
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer->isActive() && !pPlayer->isLocal() &&
             proxy.isRouted( pPlayer->getAddress() ) ) {
            socket.sendTo( pPlayer->getAddress(), keepAlive.getBuffer(),
                           keepAlive.getWrittenSize() );
        }
    }
}

void CP2PGameService::sendNewConfig() {
    // FUN_00853fb0
    uint8_t buffer[0x40];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::ENewConfig() );
    message.writeByte( uint8_t( localPlayerIndex ) );
    message.writeFloat( qosConfig.RetimeBandwidth );
    message.writeFloat( qosConfig.GameObjectsBandwidth );
    message.writeFloat( qosConfig.Unknown0 );
    message.writeFloat( qosConfig.CorrectionDT );
    message.writeFloat( qosConfig.RetimeDT );
    message.writeFloat( qosConfig.Unknown1 );
    message.writeInteger( qosConfig.CorrectionActive );
    message.writeInteger( qosConfig.DebugMode );
    message.writeFloat( qosConfig.CorrectionRange );
    sendUnreliableToOthers( message );
}

void CP2PGameService::tickDebugSession() {
#ifdef OTDU_DEVBUILD
    if ( gDebugP2PLeaveAfterMs != 0u && sessionPlayerCount > 1 ) {
        const uint64_t now = GetTickCountMs64();
        if ( gDebugP2PLeaveDeadlineMs == 0ull ) {
            gDebugP2PLeaveDeadlineMs = now + gDebugP2PLeaveAfterMs;
        } else if ( now >= gDebugP2PLeaveDeadlineMs ) {
            OTDU_LOG_ALWAYS( "[P2P debug] leaving session %u\n", gameID );
            gDebugP2PLeaveAfterMs = 0u;
            changeSessionMode( SM_None );
            return;
        }
    }

    if ( gbDebugP2PStartPos && gpTestDriveInstance != nullptr &&
         gpTestDriveInstance->getActiveGameMode() == GM_FreeRide &&
         gpScenaric->getLocalPlayer().getCarState() != nullptr ) {
        gbDebugP2PStartPos = false;
        gRequestedPlayerTeleportPos = gDebugP2PStartPos;
        gRequestedPlayerTeleport = true;
        OTDU_LOG_ALWAYS( "[P2P debug] teleporting to %.1f %.1f %.1f\n",
                         gDebugP2PStartPos.x(), gDebugP2PStartPos.y(),
                         gDebugP2PStartPos.z() );
    }

    if ( gDebugP2PFreeRideRadius > 0.0f && sessionPlayerCount > 1 ) {
        char xml[128];
        snprintf( xml, sizeof( xml ),
                  "<NETCONFIG><P2PFR_STRENGHT_RADIUS>%.3f</"
                  "P2PFR_STRENGHT_RADIUS></NETCONFIG>",
                  gDebugP2PFreeRideRadius );
        gNetConfig.parse( xml );
        OTDU_LOG_ALWAYS( "[P2P debug] free ride group radius set to %.3f\n",
                         gDebugP2PFreeRideRadius );
        gDebugP2PFreeRideRadius = 0.0f;
    }

    if ( gDebugP2PRaceName[0] != '\0' && sessionPlayerCount > 1 &&
         gpActiveGM != nullptr && gpTestDriveInstance != nullptr &&
         gpTestDriveInstance->getActiveGameMode() == GM_FreeRide ) {
        const uint64_t now = GetTickCountMs64();
        if ( gDebugP2PRaceDeadlineMs == 0ull ) {
            gDebugP2PRaceDeadlineMs = now + gDebugP2PRaceAfterMs;
        } else if ( now >= gDebugP2PRaceDeadlineMs &&
                    gpActiveGameMode->isMessageBoxVisible() ) {
            static uint64_t sLastDeferLogMs = 0ull;
            if ( now >= sLastDeferLogMs + 5000ull ) {
                sLastDeferLogMs = now;
                OTDU_LOG_ALWAYS( "[P2P debug] online race launch deferred: a "
                                 "message box is visible\n" );
            }
        } else if ( now >= gDebugP2PRaceDeadlineMs ) {
            OTDU_LOG_ALWAYS( "[P2P debug] launching online race %s with %d "
                             "players\n",
                             gDebugP2PRaceName, sessionPlayerCount );
            if ( FreeRideMgr.isActive() ) {
                FreeRideMgr.disable();
            }
            setSessionChallengeName( gDebugP2PRaceName );
            gDebugP2PRaceName[0] = '\0';
            gpActiveGM->requestExit();
            gpActiveGM->setTransitionFlags( 0 );
            gLobbyNetworkService.startGame();
            return;
        }
    }

    if ( gDebugP2PMapAfterMs != 0u && sessionPlayerCount > 1 &&
         gpActiveGM != nullptr && gpTestDriveInstance != nullptr &&
         gpTestDriveInstance->getActiveGameMode() == GM_FreeRide ) {
        const uint64_t now = GetTickCountMs64();
        if ( gDebugP2PMapDeadlineMs == 0ull ) {
            gDebugP2PMapDeadlineMs = now + gDebugP2PMapAfterMs;
        } else if ( now >= gDebugP2PMapDeadlineMs ) {
            OTDU_LOG_ALWAYS( "[P2P debug] opening the GPS map\n" );
            gDebugP2PMapAfterMs = 0u;
            gpActiveGM->requestExit();
            gpActiveGM->setTransitionFlags( 0 );
            gpTestDriveInstance->setNextGameMode( GM_Map );
        }
    }

    if ( gDebugP2PFriendAfterMs != 0u && sessionPlayerCount > 1 ) {
        const uint64_t now = GetTickCountMs64();
        if ( gDebugP2PFriendDeadlineMs == 0ull ) {
            gDebugP2PFriendDeadlineMs = now + gDebugP2PFriendAfterMs;
        } else if ( now >= gDebugP2PFriendDeadlineMs ) {
            gDebugP2PFriendAfterMs = 0u;
            for ( P2PPlayer &player : players ) {
                if ( player.isActive() && !player.isLocal() ) {
                    OTDU_LOG_ALWAYS( "[P2P debug] friend request to %s "
                                     "(profile %u, already buddy %d)\n",
                                     player.getName(),
                                     player.getGamespyProfileID(),
                                     gpEdNetGamespyManager->isBuddy(
                                         player.getGamespyProfileID() ) );
                    gpEdNetGamespyManager->addFriend( &player );
                    break;
                }
            }
        }
    }

    if ( gDebugLobbySpot[0] != '\0' && gpActiveGM != nullptr &&
         gpTestDriveInstance != nullptr &&
         gpTestDriveInstance->getActiveGameMode() == GM_FreeRide &&
         gpPlayerData->getLoadedSave() != nullptr &&
         gpScenaric->getLocalPlayer().getCarState() != nullptr &&
         !gpActiveGameMode->isMessageBoxVisible() ) {
        const uint64_t now = GetTickCountMs64();
        if ( gDebugLobbySpotDeadlineMs == 0ull ) {
            gDebugLobbySpotDeadlineMs = now + 5000ull;
        } else if ( now >= gDebugLobbySpotDeadlineMs ) {
            uint64_t hashcode = 0ull;
            memcpy( &hashcode, gDebugLobbySpot, sizeof( hashcode ) );
            Spots &spots = gpScenaric->getSpotList();
            SpotMap *pSpot = spots.getSpotMap( hashcode );
            if ( pSpot == nullptr ) {
                OTDU_LOG_ERROR( "[P2P debug] unknown spot '%s'\n",
                                gDebugLobbySpot );
            } else {
                OTDU_LOG_ALWAYS( "[P2P debug] entering the lobby of %s\n",
                                 gDebugLobbySpot );
                LaunchSpotLevel( pSpot, false );
                gpScenaric->setCurrentSpotIndex(
                    spots.getSpotMapIndex( hashcode ) );
            }
            gDebugLobbySpot[0] = '\0';
            return;
        }
    }

    if ( gbDebugP2PFreeRide && gpTestDriveInstance != nullptr &&
         gpTestDriveInstance->getActiveGameMode() == GM_FreeRide &&
         gpPlayerData->getLoadedSave() != nullptr &&
         gpScenaric->getLocalPlayer().getCarState() != nullptr &&
         GSOnline::IsDebugConnected() ) {
        gbDebugP2PFreeRide = false;
        if ( FreeRideMgr.isActive() ) {
            return;
        }
        OTDU_LOG_ALWAYS( "[P2P debug] activating free ride matchmaking\n" );
        FreeRideMgr.activate();
        return;
    }

    if ( ( gDebugP2PHostGameID == 0u && gDebugP2PJoin.empty() ) ||
         gpTestDriveInstance == nullptr ||
         gpTestDriveInstance->getActiveGameMode() != GM_FreeRide ||
         gpPlayerData->getLoadedSave() == nullptr ) {
        return;
    }

    gpPlayerData->setOnline( true );
    maxPlayers = getFreeRideMaxPlayers();
    if ( gDebugP2PHostGameID != 0u ) {
        OTDU_LOG_ALWAYS( "[P2P debug] hosting session %u\n",
                         gDebugP2PHostGameID );
        gameID = gDebugP2PHostGameID;
        gDebugP2PHostGameID = 0u;
        changeSessionMode( SM_CreateP2P );
        return;
    }

    const size_t separator = gDebugP2PJoin.find( '/' );
    const size_t colon = gDebugP2PJoin.find( ':' );
    if ( separator == std::string::npos || colon == std::string::npos ||
         colon > separator ) {
        OTDU_LOG_ERROR( "[P2P debug] -p2p_join expects ip:port/gameId\n" );
        gDebugP2PJoin.clear();
        return;
    }
    const std::string host = gDebugP2PJoin.substr( 0, colon );
    const uint16_t port = uint16_t( atoi(
        gDebugP2PJoin.substr( colon + 1, separator - colon - 1 ).c_str() ) );
    const uint32_t joinGameID = uint32_t(
        strtoul( gDebugP2PJoin.substr( separator + 1 ).c_str(), nullptr, 10 ) );
    gDebugP2PJoin.clear();

    edNetAddress address;
    if ( !edNetAddress::Resolve( host.c_str(), port, address ) ) {
        OTDU_LOG_ERROR( "[P2P debug] cannot resolve %s\n", host.c_str() );
        return;
    }
    OTDU_LOG_ALWAYS( "[P2P debug] joining session %u at %s\n", joinGameID,
                     address.toString().c_str() );
    gameID = joinGameID;
    hostAddress = address;
    changeSessionMode( SM_JoinP2P );
#endif
}

CP2PGameService::CP2PGameService()
    : FreeRideMgr(),
      bNameTagGateScreenshot( true ),
      bNameTagGateCinematic( true ),
      bNameTagGateMission( true ),
      BotNameLabels{},
      PlayerNameLabels{},
      socket(),
      proxy(),
      pProxyHostInterface( nullptr ),
      actionClient( proxy ),
      netBufferClient( proxy ),
      netBufferBank( proxy ),
      directTransport( actionClient ),
      pTransport( &directTransport ),
      bRefreshEnabled( false ),
      bClubSessionActive( false ),
      bGhostingDisabled( true ),
      sessionMode( SM_None ),
      bIsLobbying( false ),
      gameDataNotifiable(),
      bRaceLaunched( false ),
      gameState( GS_None ),
      players(),
      localPlayerIndex( -1 ),
      spectatedPlayerIndex( 0 ),
      incomingPlayerCount( 0 ),
      sessionPlayerCount( 0 ),
      gameMasterIndex( -1 ),
      keepAliveTolerance( 0 ),
      gameID( 0u ),
      hostAddress(),
      sessionUpdateTick( 0u ),
      bIsolated( false ),
      pSessionListener( nullptr ),
      pSecondaryListener( nullptr ),
      netClockLocalMs( 0u ),
      netClockServerMs( 0u ),
      densityUpdateTick( 0u ),
      bGameMasterConfirmed( false ),
      probeStartTick( 0u ),
      bP2PLoginInProgress( false ),
      bProbeInProgress( false ),
      localICERank( 0ull ),
      icLaunchPlayerCount( 0 ),
      maxPlayers( 0 ),
      carReceiver(),
      carSender(),
      correctionRecords(),
      poseRings(),
      bRemoteCarInstallAllowed( true ),
      replicationMutex(),
      playerDensityMap{},
      spotDensity{},
      densityMapUnknown( 0 ),
      densityMapNumPlayers( 0u ),
      spotDensityMaxGames( 0 ),
      spotDensityNumSpots( 0 ),
      newsPopup(),
      replayServer(),
      bReplayStreamCreator( false ),
      numTrackUsers( 0 ),
      trackUsers(),
      pSessionChallengeName{},
      sessionSpotHashcode( 0ull ),
      installStartTick( 0u ),
      bCheckInvalidPack( false ),
      checkKickTick( 0u ),
      speedSamplePrevPosition( 0.0f, 0.0f, 0.0f, 1.0f ),
      speedSamplePosition( 0.0f, 0.0f, 0.0f, 1.0f ),
      speedSampleCarID( 0 ),
      speedSampleLastTick( 0u ),
      speedSampleStartTick( 0u ),
      speedSampleSpeeds{},
      speedSampleHeights{},
      speedSampleTicks{},
      speedSamplePeaks{},
      speedSampleSessionPeaks{},
      speedSampleIndex( 0u ),
      bSpeedSamplesReady( false ),
      bTrackUsersDirty( false ),
      lastTrackUsersSeconds( 0.0 ),
      lastSessionDensitySeconds( 0.0 ),
      lastDensityMapSeconds( 0.0 ),
      sessionInfosDownload{},
      qosConfig(),
      lastQoSUpdateMs( 0u ),
      loginStartTick( 0u ),
      queuedSendsMutex(),
      queuedSends() {
    // FUN_008563c0
    actionClient.setRequestHandler(
        [this]( edNetActionClient::Request &request ) {
            return onIncomingAction( request );
        } );
}

bool CP2PGameService::init() {
    // FUN_008576e0
    if ( !socket.isOpen() && !socket.open( kDefaultPort ) ) {
        OTDU_LOG_WARN( "Failed to bind UDP %u, using an ephemeral port\n",
                       kDefaultPort );
        if ( !socket.open( 0 ) ) {
            return false;
        }
    }

    proxy.attachSocket( socket );
    bIsLobbying = false;
    resetSession();
    bNameTagGateScreenshot = true;
    bNameTagGateCinematic = true;
    bNameTagGateMission = true;
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        players[i].bindService( this, i );
    }

    replayServer.reset();
    replayServer.setListener( this );

    bRefreshEnabled = true;
    keepAliveTolerance = gNetConfig.getInt( "P2P_TIMEOUT" );
    gameState = GS_Ready;
    maxPlayers = kDefaultMaxPlayers;
    sessionBlackList.clear();
    return true;
}

void CP2PGameService::term() {
    // FUN_00857660
    actionClient.cancelAll();
    netBufferClient.cancelAll();
    netBufferBank.releaseAll();
    proxy.stop();
    socket.close();
}

void CP2PGameService::setNetClock( const uint32_t serverTimeSeconds ) {
    netClockLocalMs = GetTimeMs();
    netClockServerMs = serverTimeSeconds * 1000u;
}

void CP2PGameService::getSessionTimeOfDay( TimeOfDay &outTime ) const {
    // FUN_007bd670 (inlined)
    const uint32_t serverNowMs =
        netClockServerMs - netClockLocalMs + GetTimeMs();
    const uint32_t scaledMs = uint32_t(
        uint64_t( double( serverNowMs ) * gpWeather->getTimeScale() ) );
    const uint32_t dayMs = scaledMs % 86400000u;
    TimeOfDay::ToStdUnit( float( int32_t( dayMs ) ) * 0.001f, outTime );

    if ( outTime.Hours < 0.0f || outTime.Hours >= 24.0f ) {
        outTime.Hours = 0.0f;
    }
    if ( outTime.Minutes < 0.0f || outTime.Minutes >= 60.0f ) {
        outTime.Minutes = 0.0f;
    }
    if ( outTime.Seconds < 0.0f || outTime.Seconds >= 60.0f ) {
        outTime.Seconds = 0.0f;
    }
}

void CP2PGameService::startProxy( const edNetAddress &orbAddress ) {
    // FUN_0062cfc0
    proxy.start( socket, orbAddress, pProxyHostInterface, GetTickCountMs64() );
}

void CP2PGameService::stopProxy() {
    // FUN_0062cfe0
    proxy.stop();
}

void CP2PGameService::pollSocket() {
    // FUN_0062d020
    if ( !socket.isOpen() ) {
        return;
    }

    uint8_t datagram[edNetSocket::kMaxDatagramSize];
    uint8_t payload[edNetSocket::kMaxDatagramSize];
    edNetAddress sender;
    int32_t size = 0;
    while ( ( size = socket.receiveFrom( sender, datagram,
                                         sizeof( datagram ) ) ) > 0 ) {
        edNetAddress source;
        uint32_t payloadLength = 0u;
        if ( proxy.onDatagram( sender, datagram, uint32_t( size ), source,
                               payload, payloadLength ) ) {
            if ( payloadLength == 0u ) {
                continue;
            }

            edStore message;
            message.bindExternalBuffer( payload, payloadLength );
            onServiceMessage( source, message );
            continue;
        }

#ifdef OTDU_DEVBUILD
        if ( !gP2PBlockedNick.empty() ) {
            const int32_t index = findIndexByAddress( sender );
            if ( index != -1 &&
                 gP2PBlockedNick == getPlayer( index )->getName() ) {
                if ( ( gP2PBlockedDatagrams++ % 500u ) == 0u ) {
                    OTDU_LOG_INFO( "[P2P debug] blocked %u direct datagrams "
                                   "from %s\n",
                                   gP2PBlockedDatagrams,
                                   gP2PBlockedNick.c_str() );
                }
                continue;
            }
        }
#endif
        if ( proxy.getRelayMode() == edNetProxy::RM_Fallback &&
             proxy.isRouted( sender ) ) {
            const int32_t index = findIndexByAddress( sender );
            if ( index != -1 ) {
                OTDU_LOG_INFO( "P2P player %d (%s / %s) reachable directly, "
                               "leaving the relay\n",
                               index, getPlayer( index )->getName(),
                               sender.toString().c_str() );
                proxy.unregisterRoute( sender );
            }
        }
        edStore message;
        message.bindExternalBuffer( datagram, uint32_t( size ) );
        onServiceMessage( sender, message );
    }
}

void CP2PGameService::refresh() {
    // FUN_0085cb70
    newsPopup.tick();
#ifdef OTDU_DEVBUILD
    if ( !gDebugAvatarDumpPath.empty() && gpPlayerData != nullptr &&
         gpPlayerData->getLoadedSave() != nullptr ) {
        // The saved avatar, without waiting for a seated driver
        edStore avatarDesc;
        TestDrive::GetSavedAvatarConfiguration()->serializePacked( avatarDesc );
        DumpDebugAvatarDesc( avatarDesc );
    }
#endif
    if ( !socket.isOpen() ) {
        return;
    }

    replayServer.refresh();
    tickDebugReplayStream();
    refreshTrackerPolls();
    refreshCheckKick();
    refreshSpeedSamples();
    pollSocket();

    const uint64_t now = GetTickCountMs64();
    proxy.tick( now );
    actionClient.tick( now );
    netBufferClient.tick( now );
    netBufferBank.tick( now );

    flushQueuedSends();
    tickDebugSession();
    refreshRelayedPeers();
    if ( P2PReplicationStats::IsEnabled() ) {
        P2PReplicationStats::Tick( *this, GetTimeMs() );
    }
#ifdef OTDU_DEVBUILD
    if ( gbDebugP2PTrace && now >= gDebugP2PTraceLastMs + 1000ull ) {
        gDebugP2PTraceLastMs = now;
        const uint32_t numTagsDrawn = gDebugP2PNameTagsDrawn.exchange( 0u );
        OTDU_LOG_ALWAYS(
            "[P2P trace] session %u, %d players, car states "
            "sent %u / received %u, name tags drawn %u, track users %d, "
            "density map players %u, spot density %d/%d\n",
            gameID, sessionPlayerCount, gDebugP2PCarStateSent.exchange( 0u ),
            gDebugP2PCarStateReceived.exchange( 0u ), numTagsDrawn,
            numTrackUsers, densityMapNumPlayers, spotDensityNumSpots,
            spotDensityMaxGames );
        int32_t numRemoteCars = 0;
        int32_t numRemoteDrivers = 0;
        for ( P2PPlayer &player : players ) {
            CarState *pCar = player.getCarState();
            if ( !player.isActive() || player.isLocal() || pCar == nullptr ) {
                continue;
            }
            numRemoteCars++;
            numRemoteDrivers += ( pCar->getDriver() != nullptr ) ? 1 : 0;
        }
        static uint32_t sSlotDumpCounter = 0u;
        if ( ( sSlotDumpCounter++ % 10u ) == 0u ) {
            // CarState::owner = retail DrivingType; remote players are "player"
            // + simulation "net"
            static constexpr const char *kOwnerNames[] = { "player", "opponent",
                                                           "traffic", "bot" };
            static constexpr const char *kSimulationNames[] = { "net", "local",
                                                                "none" };
            std::string slots;
            CarState *pCarStates = gpCarState->getCarStates();
            for ( int32_t i = 0; i < int32_t( AiPool::kFirstCarStateSlot );
                  i++ ) {
                if ( !gpCarState->isCarStateUsed( i ) ) {
                    continue;
                }
                char entry[48];
                snprintf(
                    entry, sizeof( entry ), " %d:%s/%s/%d", i,
                    kOwnerNames[int32_t( pCarStates[i].getOwner() ) & 3],
                    kSimulationNames[std::min(
                        int32_t( pCarStates[i].getSimulationType() ), 2 )],
                    pCarStates[i].getCarID() );
                slots += entry;
            }
            OTDU_LOG_ALWAYS( "[P2P trace] CarState slots 0..%u in use:%s\n",
                             AiPool::kFirstCarStateSlot - 1u, slots.c_str() );
        }
        const AvatarManager &avatars = gpScenaric->getAvatarManager();
        OTDU_LOG_ALWAYS( "[P2P trace] remote cars %d, with driver %d, avatars "
                         "%d/%d slots\n",
                         numRemoteCars, numRemoteDrivers,
                         avatars.countAllocatedAvatars(),
                         avatars.getNumAvatarSlots() );
        P2PPlayer *pTraceLocal = getLocalPlayer();
        if ( pTraceLocal != nullptr && gpAI != nullptr &&
             gpAI->getAIPool() != nullptr ) {
            P2PPlayer *pLeader = getPlayer( pTraceLocal->getAIGroup() );
            const AiVehicleList &localTraffic =
                gpAI->getAIPool()->getList( AiPool::AVL_LocalTraffic );
            int32_t numOwned = 0;
            for ( int32_t i = 0; i < localTraffic.Count; i++ ) {
                const CarState *pCarState =
                    localTraffic.Items[i]->getCarState();
                if ( pCarState != nullptr &&
                     pCarState->getNetOwner() == pTraceLocal &&
                     pCarState->hasNetSerial() ) {
                    numOwned++;
                }
            }
            GameObjectDico::NetCounters &counters =
                gGameObjectDico.getNetCounters();
            OTDU_LOG_ALWAYS(
                "[P2P trace]   AI group leader %d members %d, local traffic "
                "%d (netids %d, claims %u), credits %d, gobj tx %u B/s rx "
                "%u B/s\n",
                pTraceLocal->getAIGroup(),
                ( pLeader != nullptr ) ? pLeader->getAIGroupMemberCount() : 0,
                localTraffic.Count, numOwned, counters.ClaimedNetIDs,
                gpAI->getSimBubble().getOnlineSpawnCredits(),
                counters.SentBytes, counters.ReceivedBytes );
            counters.SentBytes = 0u;
            counters.ReceivedBytes = 0u;
            OTDU_LOG_ALWAYS(
                "[P2P trace]   AI replicas %d, gobj state tx %u/s rx %u/s, "
                "spawns sent %u received %u, correction error mean %.3f m, "
                "blends %d\n",
                gpAI->getAIPool()->getList( AiPool::AVL_DistantTraffic ).Count,
                counters.StatesSent, counters.StatesReceived,
                counters.SpawnsSent, counters.SpawnsReceived,
                GetNetCorrectionErrorMean(),
                gpAI->getNetInterpolationPool().getNumActive() );
            counters.StatesSent = 0u;
            counters.StatesReceived = 0u;
        }
        for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
            P2PPlayer *pPlayer = getPlayer( i );
            if ( !pPlayer->isActive() ) {
                continue;
            }
            const Matrix4x4f_t &pose = pPlayer->getCar().getPoseSnapshot();
            const P2PNetStats &stats = pPlayer->getNetStats();
            OTDU_LOG_ALWAYS(
                "[P2P trace]   slot %d %s %s car %s pos "
                "%.2f %.2f %.2f rtt %.1f ms (dev %.1f) out %.0f B/s in "
                "%.0f B/s\n",
                i, pPlayer->isLocal() ? "local " : "remote", pPlayer->getName(),
                pPlayer->getCar().getCarState() != nullptr ? "installed"
                                                           : "none",
                pose( 3, 0 ), pose( 3, 1 ), pose( 3, 2 ),
                getPeerRoundTripSeconds( i ) * 1000.0f,
                getPeerRoundTripDeviation( i ) * 1000.0f,
                stats.SentBytesPerSecond, stats.ReceivedBytesPerSecond );
        }
    }
#endif
    if ( !bRefreshEnabled ) {
        return;
    }

    sessionBlackList.refresh( ::GetTimeSeconds() );

    if ( lastQoSUpdateMs + kQoSUpdateIntervalMs < GetTimeMs() ) {
        splitQoSBandwidth();
    }
    int32_t numMasters = 0;
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        if ( players[i].isActive() && players[i].isMaster() ) {
            numMasters++;
        }
    }
    if ( numMasters > 1 ) {
        for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
            if ( players[i].isActive() && players[i].isMaster() ) {
                OTDU_LOG_DEBUG(
                    "in CP2PGameService::Refresh %d is gamemaster\n", i );
            }
        }
        OTDU_LOG_DEBUG( "in CP2PGameService::Refresh nb gamemaster %d\n",
                        numMasters );
    }

    P2PPlayer *pLocal = getLocalPlayer();
    CarState *pLocalCar =
        ( pLocal != nullptr ) ? pLocal->getCarState() : nullptr;
    if ( pLocalCar != nullptr && pLocalCar->getPhysicsVehicle() != nullptr &&
         pLocalCar->getPhysicsVehicle()->consumeResetForNetwork() ) {
        sendPosToOthers( false );
    }

    refreshSpotDensity();
    if ( gameID != 0u && uint32_t( GetTickCountMs64() ) >
                             sessionUpdateTick + kSessionUpdateIntervalMs ) {
        sessionUpdateTick = uint32_t( GetTickCountMs64() );
        if ( pLocal != nullptr && pLocal->isMaster() &&
             gameState == GS_Ready ) {
            if ( FreeRideMgr.isActive() ) {
                sendUpdateFreeRide();
            } else if ( bClubSessionActive ) {
                sendUpdateClubSession();
            }
        }
    }

    {
        std::lock_guard<std::recursive_mutex> lock( replicationMutex );
        netStats.tick( float( GetTimeSeconds() ) );
    }
    const uint32_t nowTick = uint32_t( now );
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer->isActive() ||
             pPlayer->getCar().getState() == CP2PCar::S_WaitingForUnload ) {
            {
                std::lock_guard<std::recursive_mutex> lock( replicationMutex );
                pPlayer->getNetStats().tick( float( GetTimeSeconds() ) );
            }
            pPlayer->getCar().refresh( i );
        }
        if ( pPlayer->isLocal() && pPlayer->isActive() &&
             nowTick > pPlayer->getLastReceiveTick() + kKeepAliveIntervalMs ) {
            sendKeepAlive();
            pPlayer->setLastReceiveTick( nowTick );
        }
    }

    refreshRemoteCarBudget();

    if ( gpConfig->bKeepAlive ) {
        for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
            P2PPlayer *pPlayer = getPlayer( i );
            if ( !pPlayer->isActive() || pPlayer->isLocal() ) {
                continue;
            }
            if ( uint32_t( GetTickCountMs64() ) >
                 pPlayer->getLastReceiveTick() +
                     uint32_t( keepAliveTolerance ) ) {
                OTDU_LOG_INFO( "P2P player %d (%s / %s) timed out\n", i,
                               pPlayer->getName(),
                               pPlayer->getAddress().toString().c_str() );
                if ( pSessionListener != nullptr ) {
                    pSessionListener->onPlayerRemoving( i );
                }
                uninstallPlayer( i );
                if ( pSessionListener != nullptr ) {
                    pSessionListener->onPlayerRemoved( i );
                }
            }
            if ( proxy.getRelayMode() == edNetProxy::RM_Fallback &&
                 !pPlayer->isReachable() &&
                 uint32_t( GetTickCountMs64() ) >
                     pPlayer->getRelayFallbackTick() &&
                 !proxy.isRouted( pPlayer->getAddress() ) ) {
                OTDU_LOG_INFO( "P2P player %d (%s / %s) unreachable, relaying "
                               "through the server\n",
                               i, pPlayer->getName(),
                               pPlayer->getAddress().toString().c_str() );
                proxy.registerRoute( pPlayer->getAddress() );
            }
            if ( FreeRideMgr.isActive() && !pPlayer->isReachable() &&
                 uint32_t( GetTickCountMs64() ) >
                     pPlayer->getLastCheckTick() +
                         uint32_t( gNetConfig.getInt(
                             "P2P_CHECK_THIS_PLAYER_DT" ) ) ) {
                pPlayer->setLastCheckTick( uint32_t( GetTickCountMs64() ) );
                sendCheckThisPlayer( i );
            }
        }
    }
    refreshViewpoint();
    if ( bProbeInProgress ) {
        tickProbe();
    }
    if ( FreeRideMgr.isActive() ) {
        FreeRideMgr.refresh();
    }
}

bool CP2PGameService::onServiceMessage( const edNetAddress &source,
                                        edStore &message ) {
    // FUN_0062d020
    if ( P2PReplicationStats::IsEnabled() ) {
        P2PReplicationStats::OnPacket( findIndexByAddress( source ),
                                       GetTimeMs() );
    }
    if ( actionClient.onMessage( source, message ) ||
         netBufferClient.onMessage( source, message ) ||
         netBufferBank.onMessage( source, message ) ) {
        return true;
    }

    OTDU_LOG_DEBUG( "Unhandled service message %04X from %s\n",
                    message.getStreamCRC(), source.toString().c_str() );
    return false;
}

bool CP2PGameService::changeSessionMode( const int32_t mode ) {
    // FUN_0085e710
    OTDU_LOG_DEBUG( "in CP2PGameService::ChangeSessionMode(%d)\n", mode );
    sessionMode = mode;

    switch ( mode ) {
    case SM_None:
        if ( sessionPlayerCount > 1 ) {
            sendLeavingPlayer();
        }
        clearCurrentSession();
        if ( gpEdNetGamespyManager != nullptr ) {
            gpEdNetGamespyManager->deleteSessionMultiChallenge();
        }
        if ( gpEdNetGamespyManager != nullptr ) {
            gpEdNetGamespyManager->getVoice().stop();
        }
        bRefreshEnabled = false;
        return true;
    case SM_ClearSession:
        clearCurrentSession();
        return true;
    case SM_CreateP2P: {
        const uint32_t sessionGameID = gameID;
        if ( sessionGameID == 0u ) {
            OTDU_LOG_WARN( "**WARNING** Inconsistency in "
                           "ChangeSessionMode(SessionModeStartP2PLogin)=>"
                           "gameID_in=0\n" );
            clearCurrentSession();
            bRefreshEnabled = false;
            return false;
        }

        clearCurrentSession();
        edNetSessionClientDesc localDesc;
        makeLocalSessionDesc( localDesc );
        gameID = sessionGameID;
        gameState = GS_Ready;
        installPlayer( 0, localDesc, true );
        bGameMasterConfirmed = true;
        bRefreshEnabled = true;
        densityUpdateTick = uint32_t( GetTickCountMs64() ) +
                            uint32_t( gNetConfig.getInt( "DENSITY_SPOTS_DT" ) );

        P2PPlayer *pLocal = getLocalPlayer();
        if ( pLocal != nullptr ) {
            pLocal->setReady( false );
            pLocal->setICERank( localICERank );
            pLocal->setGamespyProfileID(
                ( gpEdNetGamespyManager != nullptr )
                    ? gpEdNetGamespyManager->getProfileID()
                    : 0u );
            BuildLocalExtendedInfo( pLocal->getExtendedInfo() );
        }
        if ( pSessionListener != nullptr ) {
            pSessionListener->onPlayerJoined( 0 );
        }
        setKeepAliveTolerance( gNetConfig.getInt( "P2P_TIMEOUT" ) );
        return true;
    }
    case SM_JoinP2P: {
        const uint32_t sessionGameID = gameID;
        if ( sessionGameID == 0u ) {
            OTDU_LOG_WARN( "**WARNING** Inconsistency in "
                           "ChangeSessionMode(SessionModeJoinP2P)=>"
                           "gameID_in=0\n" );
            clearCurrentSession();
            bRefreshEnabled = false;
            return false;
        }

        densityUpdateTick = uint32_t( GetTickCountMs64() ) +
                            uint32_t( gNetConfig.getInt( "DENSITY_SPOTS_DT" ) );
        const edNetAddress host = hostAddress;
        clearCurrentSession();
        edNetSessionClientDesc localDesc;
        makeLocalSessionDesc( localDesc );
        bRefreshEnabled = true;

        P2PPlayer loginPlayer;
        loginPlayer.setupForP2PLogin( localDesc );
        loginPlayer.setReady( false );
        queryP2PLogin( host, localDesc, sessionGameID, loginPlayer );
        setKeepAliveTolerance( gNetConfig.getInt( "P2P_INITIALTIMEOUT" ) );
        return true;
    }
    case SM_GameMasterQuery:
        clearCurrentSession();
        if ( gpEdNetGamespyManager != nullptr ) {
            gpEdNetGamespyManager->deleteSessionMultiChallenge();
        }
        bRefreshEnabled = true;
        return true;
    case SM_FromIsolateList:
    case SM_FromIsolateListKeepCarstate:
        if ( getSessionPlayerCount() < 1 ) {
            OTDU_LOG_WARN(
                "**WARNING** Inconsistency in ChangeSessionMode()\n" );
            clearCurrentSession();
            bRefreshEnabled = false;
            return true;
        }
        gameID = 0u;
        bGameMasterConfirmed = false;
        desactivateIsolatedPlayers( mode == SM_FromIsolateListKeepCarstate );
        setKeepAliveTolerance( gNetConfig.getInt( "P2P_INITIALTIMEOUT" ) );
        bRefreshEnabled = true;
        return true;
    case SM_FromCurrentList:
    case SM_FromCurrentListKeepCarstate:
        if ( getSessionPlayerCount() <= 0 ) {
            OTDU_LOG_WARN(
                "**WARNING** Inconsistency in ChangeSessionMode()\n" );
            clearCurrentSession();
            bRefreshEnabled = false;
            return false;
        }
        for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
            P2PPlayer *pPlayer = getPlayer( i );
            if ( !pPlayer->isActive() ) {
                continue;
            }
            pPlayer->setLastReceiveTick( uint32_t( GetTickCountMs64() ) +
                                         kSessionModeKeepAliveGraceMs );
            if ( i != localPlayerIndex &&
                 mode != SM_FromCurrentListKeepCarstate ) {
                uninstallRemoteCar( i );
            }
        }
        setKeepAliveTolerance( gNetConfig.getInt( "P2P_INITIALTIMEOUT" ) );
        bRefreshEnabled = true;
        return true;
    default:
        OTDU_LOG_WARN( "**WARNING** in ChangeSessionMode() Unknown Mode %d\n",
                       mode );
        return false;
    }
}

void CP2PGameService::setKeepAliveTolerance( const int32_t tolerance ) {
    // FUN_00416fe0
    keepAliveTolerance = tolerance;
    OTDU_LOG_DEBUG( "SetKeepAliveTolerance(%d)\n", tolerance );
}

int32_t CP2PGameService::countPlayersInState( const int32_t state ) {
    // FUN_00852ed0
    int32_t count = 0;
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer->isActive() && pPlayer->getState() == state ) {
            count++;
        }
    }
    return count;
}

int32_t CP2PGameService::countPlayersWithCar() {
    // FUN_00853230
    int32_t count = 0;
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer != nullptr && pPlayer->getCarState() != nullptr ) {
            count++;
        }
    }
    return count;
}

P2PPlayer *CP2PGameService::findPlayerByUserID( const uint32_t userID ) {
    // FUN_00418710
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer->isActive() && pPlayer->getUserID() == userID ) {
            return pPlayer;
        }
    }
    return nullptr;
}

void CP2PGameService::clearCurrentSession() {
    // FUN_00859320
    OTDU_LOG_DEBUG( "in CP2PGameService::ClearCurrentSession()\n" );
    gameState = GS_None;
    bGameMasterConfirmed = false;
    bP2PLoginInProgress = false;

    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer->isActive() ) {
            if ( pSessionListener != nullptr ) {
                pSessionListener->onPlayerRemoving( i );
            }

            if ( i == localPlayerIndex ) {
                CarState *pCarState = pPlayer->getCarState();
                if ( pCarState != nullptr &&
                     pCarState->getPhysicsVehicle() != nullptr ) {
                    PhysicsVehicle *pVehicle = pCarState->getPhysicsVehicle();
                    PhysicsLock lock;
                    pVehicle->setSecondaryDrivingControl( nullptr );
                    pVehicle->setSecondaryDrivingControlArgument( 0 );
                }
                pPlayer->getCar().detachCarState();
            } else {
                uninstallRemoteCar( i );
            }
        }

        if ( pSessionListener != nullptr ) {
            pSessionListener->onPlayerRemoved( i );
        }
    }

    resetSession();
    if ( bReplayStreamCreator && replayServer.isStreaming() &&
         replayServer.getStreamID() != 0u ) {
        replayServer.closeStream();
    }
}

void CP2PGameService::resetSession() {
    // FUN_00856200
    localPlayerIndex = -1;
    spectatedPlayerIndex = -1;
    gameMasterIndex = -1;
    bGameMasterConfirmed = false;
    bP2PLoginInProgress = false;
    hostAddress.IP = 0u;
    sessionUpdateTick = 0u;
    bIsLobbying = false;
    const NetworkTimings &timings = gNetworkTimings[gActiveNetworkTimings];
    qosConfig.RetimeBandwidth = timings.QOSRetime;
    qosConfig.GameObjectsBandwidth = timings.QOSGameObjects;
    {
        // FUN_00864390
        std::lock_guard<std::recursive_mutex> lock( replicationMutex );
        const uint32_t nowMs = GetTimeMs();
        for ( P2PPlayer &player : players ) {
            player.getNetStats().resetQoS( qosConfig.RetimeBandwidth,
                                           qosConfig.GameObjectsBandwidth,
                                           nowMs );
        }
    }
    qosConfig.CorrectionDT = timings.CorrectionDT;
    qosConfig.CorrectionRange = 0.7f;
    qosConfig.Unknown0 = 0.25f;
    qosConfig.Unknown1 = 1.0f / 3.0f;
    qosConfig.RetimeDT = timings.RetimeDT;
    qosConfig.DebugMode = 0;
    qosConfig.CorrectionActive = timings.CorrectionActive;
    gameState = GS_None;
    incomingPlayerCount = 0;
    sessionPlayerCount = 0;
    gameID = 0u;

    for ( P2PPlayer &player : players ) {
        if ( player.isActive() ) {
            player.reset();
        }
    }

    bIsolated = false;
    bProbeInProgress = false;
    probeStartTick = 0u;
    densityUpdateTick = 0u;
}

void CP2PGameService::desactivateIsolatedPlayers( const bool bKeepCarState ) {
    // FUN_00859720
    OTDU_LOG_DEBUG( "in DesactivateIsolatedPlayers()\n" );
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( !pPlayer->isActive() ) {
            continue;
        }
        if ( pPlayer->getState() == P2PPlayer::S_KeptBySplit ) {
            pPlayer->setState( P2PPlayer::S_InGame );
            pPlayer->setLastReceiveTick( uint32_t( GetTickCountMs64() ) +
                                         kSessionModeKeepAliveGraceMs );
            if ( i != localPlayerIndex && !bKeepCarState ) {
                uninstallRemoteCar( i );
            }
            continue;
        }
        sendLeavingPlayerTo( i );
        if ( pSessionListener != nullptr ) {
            pSessionListener->onPlayerRemoving( i );
        }
        uninstallPlayer( i );
        if ( pSessionListener != nullptr ) {
            pSessionListener->onPlayerRemoved( i );
        }
    }
}

bool CP2PGameService::uninstallRemoteCar( const int32_t index ) {
    // FUN_00859170
    P2PPlayer *pPlayer = getPlayer( index );
    CP2PCar &car = pPlayer->getCar();
    car.getGhost().setGhost( false );
    OTDU_LOG_DEBUG( "at %.3f in CP2PGameService::UninstallPlayerVehicule "
                    "(index=%d)\n",
                    float( getNetTimeMs() ) * 0.001f, index );

    if ( car.getState() == CP2PCar::S_Loading ) {
        OTDU_LOG_DEBUG( "at %.3f CP2PGameService::UninstallPlayerVehicule "
                        "uninstalling a loading carstate for player %d\n",
                        float( getNetTimeMs() ) * 0.001f, index );
        car.state = CP2PCar::S_WaitingForUnload;
        return true;
    }

    if ( car.getCarState() != nullptr ) {
        OTDU_LOG_DEBUG( "at %.3f UninstallPlayerVehicule(%d)\n",
                        float( getNetTimeMs() ) * 0.001f, index );
        car.unloadCar();
        incomingPlayerCount--;
        return true;
    }

    OTDU_LOG_DEBUG( "at %.3f CP2PGameService::UninstallPlayerVehicule "
                    "**WARNING** CARSTATE inconsistency(index=%d)\n",
                    float( getNetTimeMs() ) * 0.001f, index );
    return false;
}

uint32_t CP2PGameService::GetTimeMs() {
    // FUN_00852aa0 (P2PGetTime * 1000)
    return uint32_t( GetTickCountMs64() );
}

double CP2PGameService::GetTimeSeconds() {
    // FUN_00852aa0
    static const uint64_t kOriginMs = GetTickCountMs64();
    return double( GetTickCountMs64() - kOriginMs ) * 0.001;
}

float CP2PGameService::getPeerRoundTripSeconds( const int32_t index ) const {
    if ( localPlayerIndex < 0 || localPlayerIndex >= kMaxPlayers || index < 0 ||
         index >= kMaxPlayers ) {
        return 0.0f;
    }
    return players[localPlayerIndex]
        .getNetStats()
        .getPeerClock( index )
        .RoundTripMean;
}

float CP2PGameService::getPeerRoundTripDeviation( const int32_t index ) const {
    if ( localPlayerIndex < 0 || localPlayerIndex >= kMaxPlayers || index < 0 ||
         index >= kMaxPlayers ) {
        return 0.0f;
    }
    return players[localPlayerIndex]
        .getNetStats()
        .getPeerClock( index )
        .RoundTripDeviation;
}

float CP2PGameService::getPeerRoundTripMean( const int32_t index ) const {
    if ( localPlayerIndex < 0 || localPlayerIndex >= kMaxPlayers || index < 0 ||
         index >= kMaxPlayers ) {
        return 0.0f;
    }
    return players[localPlayerIndex]
        .getNetStats()
        .getPeerClock( index )
        .RoundTripMean;
}

float CP2PGameService::getPeerRoundTripVariance( const int32_t index ) const {
    if ( localPlayerIndex < 0 || localPlayerIndex >= kMaxPlayers || index < 0 ||
         index >= kMaxPlayers ) {
        return 0.0f;
    }
    return players[localPlayerIndex]
        .getNetStats()
        .getPeerClock( index )
        .RoundTripVariance;
}

void CP2PGameService::splitQoSBandwidth() {
    // FUN_00854ba0
    float numPeers = float( getSessionPlayerCount() ) - 1.0f;
    if ( 0.0f >= numPeers ) {
        numPeers = 1.0f;
    }
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal == nullptr || pLocal->getCar().getCarState() == nullptr ) {
        return;
    }
    const float share = 1.0f / numPeers;
    std::lock_guard<std::recursive_mutex> lock( replicationMutex );
    P2PNetStats &stats = pLocal->getNetStats();
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        stats.RetimeBuckets[i].setBandwidth(
            uint32_t( int32_t( qosConfig.RetimeBandwidth ) ) );
        stats.GameObjectBuckets[i].setBandwidth(
            uint32_t( int32_t( share * qosConfig.GameObjectsBandwidth ) ) );
    }
}

bool P2PPlayerNetStats::sendRoundTripRequest( const int32_t index,
                                              const uint8_t requestID ) {
    // FUN_00853750
    CP2PGameService &service = *gpCP2PGameService;
    P2PPlayer *pPlayer = service.getPlayer( index );
    if ( pPlayer == nullptr || !pPlayer->isActive() || pPlayer->isLocal() ||
         service.getLocalPlayer() == nullptr ) {
        return false;
    }
    uint8_t buffer[0x10];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::RRoundTripUpdate() );
    message.writeByte( uint8_t( service.getLocalPlayerIndex() ) );
    message.writeByte( requestID );
    service.sendUnreliableToPlayer( index, message );
    return true;
}

bool CP2PGameService::onRoundTripRequest( edStore &message,
                                          const int32_t senderIndex ) {
    // FUN_00859d30 (r_roundtrip_update)
    const float receiveTime = float( GetTimeSeconds() );
    const int32_t index = message.readByte();
    const uint8_t requestID = message.readByte();
    if ( index != senderIndex ) {
        OTDU_LOG_DEBUG( "at %.3f [client %d] req:CRC_R_ROUNDTRIP_UPDATE  "
                        "Inconsistency between packet infos & edNetClient"
                        "(packet says %d)\n",
                        getNetTimeMs() / 1000.0, senderIndex, index );
        return true;
    }
    if ( localPlayerIndex == -1 ) {
        return true;
    }

    uint8_t buffer[0x20];
    edStore reply;
    reply.bindExternalBuffer( buffer, sizeof( buffer ) );
    reply.updateCRC( edNetRPC::ARoundTripUpdate() );
    reply.writeByte( uint8_t( localPlayerIndex ) );
    reply.writeByte( requestID );
    reply.writeFloat( receiveTime );
    reply.writeFloat( float( GetTimeSeconds() ) );
    sendUnreliableToPlayer( index, reply );
    return true;
}

bool CP2PGameService::onRoundTripAnswer( edStore &message,
                                         const int32_t senderIndex ) {
    // FUN_00859d30 (a_roundtrip_update)
    const int32_t index = message.readByte();
    if ( index != senderIndex ) {
        OTDU_LOG_DEBUG( "at %.3f [client %d] req:CRC_A_ROUNDTRIP_UPDATE  "
                        "Inconsistency between packet infos & edNetClient"
                        "(packet says %d)\n",
                        getNetTimeMs() / 1000.0, senderIndex, index );
        return true;
    }
    const uint8_t requestID = message.readByte();
    const float remoteReceiveTime = message.readFloat();
    const float remoteSendTime = message.readFloat();
    if ( bProbeInProgress ) {
        P2PPlayer *pPlayer = getPlayer( index );
        if ( pPlayer != nullptr ) {
            pPlayer->addProbeAnswer();
        }
    }
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal == nullptr ) {
        return true;
    }
    std::lock_guard<std::recursive_mutex> lock( replicationMutex );
    pLocal->getNetStats().onRoundTripAnswer(
        index, requestID, remoteReceiveTime, remoteSendTime );
    return true;
}

bool CP2PGameService::onP2PProbeRequest( edStore &message,
                                         const int32_t senderIndex ) {
    // FUN_00859d30 (r_p2pprobe)
    const int32_t index = message.readByte();
    if ( index != senderIndex ) {
        OTDU_LOG_DEBUG( "[client %d] CRC_R_P2P_PROBE inconsistency (packet "
                        "says %d)\n",
                        senderIndex, index );
        return true;
    }
    uint8_t buffer[0x20];
    edStore answer;
    answer.bindExternalBuffer( buffer, sizeof( buffer ) );
    answer.updateCRC( edNetRPC::AP2PProbe() );
    answer.writeByte( uint8_t( localPlayerIndex ) );
    answer.writeByte( uint8_t( getSessionPlayerCount() ) );
    sendUnreliableToPlayer( senderIndex, answer );
    return true;
}

bool CP2PGameService::onP2PProbeAnswer( edStore &message,
                                        const int32_t senderIndex ) {
    // FUN_00859d30 (a_p2pprobe)
    const int32_t index = message.readByte();
    message.readByte();
    if ( index != senderIndex ) {
        OTDU_LOG_DEBUG( "[client %d] CRC_A_P2P_PROBE inconsistency (packet "
                        "says %d)\n",
                        senderIndex, index );
        return true;
    }
    if ( senderIndex == localPlayerIndex ) {
        return true;
    }
    P2PPlayer *pPlayer = getPlayer( senderIndex );
    OTDU_LOG_DEBUG(
        "CRC_A_P2P_PROBE at %.3f [%s,client %d]\n", getNetTimeMs() / 1000.0,
        ( pPlayer != nullptr ) ? pPlayer->getName() : "", senderIndex );
    if ( pPlayer == nullptr || !bProbeInProgress ) {
        return true;
    }
    pPlayer->addProbeAnswer();
    if ( countProbedPlayers() + 1 >= getSessionPlayerCount() ) {
        OTDU_LOG_DEBUG( "** [PROBE IS OK]**\n" );
        bProbeInProgress = false;
    }
    return true;
}

int32_t CP2PGameService::countProbedPlayers() {
    // FUN_00852b00
    int32_t count = 0;
    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( i != localPlayerIndex && pPlayer != nullptr &&
             pPlayer->isActive() && pPlayer->getProbeAnswerCount() > 0u ) {
            count++;
        }
    }
    return count;
}

void CP2PGameService::tickProbe() {
    // FUN_00853c70
    static constexpr uint32_t kProbeIntervalMs = 500u;
    const uint32_t now = uint32_t( GetTickCountMs64() );
    if ( now >= probeStartTick +
                    uint32_t( gNetConfig.getInt( "P2P_PROBETIMEOUT" ) ) ) {
        bProbeInProgress = false;
        if ( countProbedPlayers() + 1 < getSessionPlayerCount() ) {
            OTDU_LOG_DEBUG( "** [PROBE FAILED]**\n" );
            changeSessionMode( SM_None );
            if ( pSessionListener != nullptr ) {
                pSessionListener->onSessionLost( gameID, 2 );
            }
            return;
        }
        OTDU_LOG_DEBUG( "** [PROBE OK]**\n" );
        return;
    }

    for ( int32_t i = 0; i < getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer == nullptr || !pPlayer->isActive() ||
             i == localPlayerIndex ||
             now <= pPlayer->getLastProbeTick() + kProbeIntervalMs ) {
            continue;
        }
        uint8_t buffer[0x20];
        edStore request;
        request.bindExternalBuffer( buffer, sizeof( buffer ) );
        request.updateCRC( edNetRPC::RP2PProbe() );
        request.writeByte( uint8_t( localPlayerIndex ) );
        sendUnreliableToPlayer( i, request );
        pPlayer->setLastProbeTick( now );
    }
}

void CP2PGameService::resetRanks() {
    // FUN_00852650
    for ( P2PPlayer &player : players ) {
        player.setFinishPosition( -1 );
    }
}

void CP2PGameService::addRankPoints() {
    // FUN_00853290
    static constexpr uint32_t kRankPoints[] = { 10, 8, 6, 5, 4, 3, 2, 1 };
    for ( P2PPlayer &player : players ) {
        const int32_t rank = player.getFinishPosition();
        if ( rank >= 0 && rank < int32_t( std::size( kRankPoints ) ) ) {
            player.setLobbyScore( player.getLobbyScore() + kRankPoints[rank] );
        }
    }
}

void CP2PGameService::dropGameMasters() {
    // FUN_00735e10 (inlined in the Ranking init)
    gameMasterIndex = -1;
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        getPlayer( i )->setMaster( false );
    }
}

void CP2PGameService::resetAllCorrections() {
    // FUN_00854760
    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        resetCorrection( i );
    }
}

void CP2PGameService::resetCorrection( const int32_t index ) {
    // FUN_00854720
    std::lock_guard<std::recursive_mutex> lock( replicationMutex );
    P2PCorrectionRecord &record = correctionRecords[index];
    record.History.Index = -1;
    record.History.Count = 0;
    for ( P2PPoseRing::Entry &entry : poseRings[index].Entries ) {
        entry.bInvalid = true;
    }
}

void CP2PGameService::sendCheckThisPlayer( const int32_t index ) {
    // FUN_00853dd0
    if ( getLocalPlayer() == nullptr ) {
        return;
    }
    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::RCheckThisPlayer() );
    message.writeByte( uint8_t( localPlayerIndex ) );
    message.writeInteger( int32_t( gameID ) );
    message.writeByte( uint8_t( index ) );
    sendUnreliableToOthers( message );
}

static bool CheckThisPlayerHeader( edStore &message,
                                   const int32_t senderIndex,
                                   const uint32_t sessionGameID,
                                   const char *pRequestName ) {
    // FUN_00859d30
    const int32_t index = message.readByte();
    const uint32_t messageGameID = message.readUInteger();
    if ( index != senderIndex ) {
        OTDU_LOG_DEBUG( "at %.3f [client %d] req:%s  Inconsistency between "
                        "packet infos & edNetClient(packet says %d)\n",
                        CP2PGameService::GetTimeMs() / 1000.0, senderIndex,
                        pRequestName, index );
        return false;
    }
    if ( messageGameID != sessionGameID ) {
        OTDU_LOG_DEBUG( "at %.3f bad gameID in %s %d != %d\n",
                        CP2PGameService::GetTimeMs() / 1000.0, pRequestName,
                        messageGameID, sessionGameID );
        return false;
    }
    return true;
}

bool CP2PGameService::onCheckThisPlayerRequest( edStore &message,
                                                const int32_t senderIndex ) {
    // FUN_00859d30 (r_check_this_player)
    if ( !CheckThisPlayerHeader( message, senderIndex, gameID,
                                 "CRC_R_CHECK_THIS_PLAYER" ) ) {
        return true;
    }
    const int32_t checkIndex = message.readByte();
    P2PPlayer *pChecked = getPlayer( checkIndex );
    if ( getLocalPlayer() == nullptr || pChecked == nullptr ||
         !pChecked->isActive() || !pChecked->isReachable() ) {
        return true;
    }
    const Matrix4x4f_t transform = pChecked->getCarTransform();

    uint8_t buffer[0x80];
    edStore answer;
    answer.bindExternalBuffer( buffer, sizeof( buffer ) );
    answer.updateCRC( edNetRPC::ACheckThisPlayer() );
    answer.writeByte( uint8_t( localPlayerIndex ) );
    answer.writeInteger( int32_t( gameID ) );
    answer.writeByte( uint8_t( checkIndex ) );
    answer.writeInteger( int32_t( pChecked->getUserID() ) );
    answer.writeInteger( int32_t( uint32_t( GetTickCountMs64() ) -
                                  pChecked->getLastReceiveTick() ) );
    WriteMatrix( answer, transform );
    sendUnreliableToPlayer( senderIndex, answer );
    return true;
}

bool CP2PGameService::onCheckThisPlayerAnswer( edStore &message,
                                               const int32_t senderIndex ) {
    // FUN_00859d30 (a_check_this_player)
    if ( !CheckThisPlayerHeader( message, senderIndex, gameID,
                                 "CRC_A_CHECK_THIS_PLAYER" ) ||
         senderIndex == localPlayerIndex ) {
        return true;
    }
    const int32_t checkIndex = message.readByte();
    message.readUInteger();
    message.readUInteger();
    Matrix4x4f_t transform = Matrix4x4f_t::Identity();
    ReadMatrix( message, transform );
    snapUnreachablePlayer( checkIndex, transform );
    return true;
}

void CP2PGameService::snapUnreachablePlayer( const int32_t index,
                                             const Matrix4x4f_t &transform ) {
    // FUN_00858790
    P2PPlayer *pPlayer = getPlayer( index );
    if ( getLocalPlayer() == nullptr || pPlayer == nullptr ||
         !pPlayer->isActive() || pPlayer->isReachable() ) {
        return;
    }
    const uint32_t now = uint32_t( GetTickCountMs64() );
    if ( now <=
         pPlayer->getLastReceiveTick() +
             uint32_t( gNetConfig.getInt( "P2P_CHECK_THIS_PLAYER_DT" ) ) ) {
        return;
    }
    CP2PCar &car = pPlayer->getCar();
    car.lastCarStateFlags() = kCheckedPlayerCarStateFlags;
    pPlayer->setLastReceiveTick( now );

    PhysicsLock physicsLock;
    resetCorrection( index );
    CarState *pCarState = pPlayer->getCarState();
    PhysicsVehicle *pVehicle =
        ( pCarState != nullptr ) ? pCarState->getPhysicsVehicle() : nullptr;
    if ( pVehicle != nullptr ) {
        pVehicle->setPostponedPause( 1 );
        pVehicle->resetToTransform( transform, true );
        pPlayer->setLastKnownPosition( transform.row( 3 ).transpose() );
    }
}

bool CP2PGameService::onPlayerPos( edStore &message,
                                   const int32_t senderIndex,
                                   const bool bLobby ) {
    // FUN_00859d30 (e_player_pos / e_player_pos_lobby)
    if ( senderIndex == -1 ) {
        return true;
    }

    const int32_t index = message.readByte();
    Matrix4x4f_t transform = Matrix4x4f_t::Identity();
    ReadMatrix( message, transform );
    const uint32_t score = bLobby ? message.readUInteger() : 0u;

    if ( localPlayerIndex == -1 ) {
        return true;
    }
    P2PPlayer *pPlayer = getPlayer( index );
    if ( pPlayer == nullptr ) {
        return true;
    }

    CP2PCar &car = pPlayer->getCar();
    OTDU_LOG_DEBUG( "at %.3f OnIncomingAction %s (%.1f,%.1f,%.1f) "
                    "GhostMode::SetGhost %s %d\n",
                    float( getNetTimeMs() ) * 0.001f,
                    bLobby ? "CRC_E_PLAYER_POS_LOBBY" : "CRC_E_PLAYER_POS",
                    transform( 3, 0 ), transform( 3, 1 ), transform( 3, 2 ),
                    car.getGhost().bGhost ? "true" : "false", index );

    if ( bLobby && score != pPlayer->getLobbyScore() ) {
        pPlayer->setLobbyScore( score );
        GMLobby *pLobby = GetActiveLobby();
        if ( pLobby != nullptr ) {
            pLobby->getMngLobby().getListPlayer().sortByLobbyScore();
        }
    }

    {
        PhysicsLock lock;
        resetCorrection( index );

        CarState *pCarState = pPlayer->getCarState();
        PhysicsVehicle *pVehicle =
            ( pCarState != nullptr ) ? pCarState->getPhysicsVehicle() : nullptr;
        if ( pVehicle == nullptr ) {
            car.setTransform( transform );
            pPlayer->setLastKnownPosition( transform.row( 3 ).transpose() );
            OTDU_LOG_WARN(
                "**WARNING** E_PLAYER_POS => Ignored not PhysVehicule\n" );
        } else if ( !bLobby ) {
            const Eigen::Vector4f delta =
                transform.row( 3 ).transpose() - GSPhysics::GetShiftOrigin();
            if ( delta.head<3>().norm() > CP2PCar::kPhysicsActiveRadius ) {
                pVehicle->setPostponedPause( 1 );
            } else {
                pVehicle->requestPhantomMode( 2, 2.0f );
            }
            pVehicle->setPostponedMatrix( transform ); // FUN_0083a1a0
        } else {
            pVehicle->setPostponedPause( 1 );
            pVehicle->resetToTransform( transform, true ); // FUN_0083d880
            ClearReplicatedLeanWheeling( *pVehicle,
                                         pPlayer->getReplication().StateBlock );
            pCarState->resetBackOnTrack(); // FUN_008ae5c0
            if ( GetActiveLobby() != nullptr ) {
                ShowLobbyPlayerCar( index, true );
            }
        }
    }

    if ( !bLobby ) {
        car.getGhost().fadeInFromHalfGhost();
    }
    return true;
}

bool CP2PGameService::onCarHasChanged( edStore &message,
                                       const int32_t senderIndex ) {
    // FUN_00859d30 (e_car_has_changed)
    const int32_t index = message.readByte();
    if ( index != senderIndex ) {
        return false;
    }

    const int32_t carID = message.readInteger();
    const int32_t paint = message.readInteger();
    const int32_t rim = message.readInteger();
    const int32_t interior = message.readInteger();

    P2PPlayer *pPlayer = getPlayer( index );
    if ( pPlayer == nullptr ) {
        return true;
    }

    CP2PCar &car = pPlayer->getCar();
    CarState *pCarState = car.getCarState();
    Matrix4x4f_t transform = car.getTransform();
    const bool bInstalled =
        pCarState != nullptr && pCarState->getPhysicsVehicle() != nullptr;
    if ( bInstalled ) {
        transform = pCarState->getPhysicsVehicle()->getChassisWorldMatrix();
        uninstallRemoteCar( index );
    } else if ( car.getState() != CP2PCar::S_Loading &&
                car.getState() != CP2PCar::S_WaitingForUnload ) {
        transform.row( 3 ) = pPlayer->getLastKnownPosition().transpose();
    }

    OTDU_LOG_DEBUG( "CRC_E_CAR_HAS_CHANGED player %d carId %d carColor %d "
                    "rimIndice %d interiorIndice %d\n",
                    index, carID, paint, rim, interior );
    car.setCarIDs( carID, paint, rim, interior );
    if ( bInstalled ) {
        pPlayer->setLastKnownPosition( transform.row( 3 ).transpose() );
    }
    car.asyncInstallCar(
        car.dbCarID, car.dbTireID, car.paintIndex, car.rimID, car.interiorID,
        car.deluxePaintType, car.deluxeColors[0], car.deluxeColors[2],
        car.deluxeColors[1], car.deluxeColors[3], transform, car.packHashcode );
    if ( bInstalled ) {
        OTDU_LOG_DEBUG( "AsyncInstallcar() (1) car_id %d\n", car.dbCarID );
    }
    return true;
}

bool CP2PGameService::onCarStateMessage( edStore &message,
                                         const uint16_t messageID,
                                         const int32_t senderIndex ) {
    // FUN_00859d30 (r_retime_physic_variable / r_minimal_update)
#ifdef OTDU_DEVBUILD
    gDebugP2PCarStateReceived++;
#endif
    if ( senderIndex != -1 ) {
        P2PReplicationState &replication =
            getPlayer( senderIndex )->getReplication();
        std::lock_guard<std::mutex> lock( replication.Mutex );
        P2PMailbox &mailbox = ( messageID == edNetRPC::RRetimePhysicVariable() )
                                  ? replication.RetimeMailbox
                                  : replication.MinimalMailbox;
        if ( P2PReplicationStats::IsEnabled() ) {
            P2PReplicationStats::OnCarStateArrival(
                senderIndex, messageID == edNetRPC::RRetimePhysicVariable(),
                mailbox.ArrivalMs != 0u, GetTimeMs() );
        }
        mailbox.store( message, GetTimeMs() );
    }
    return true;
}

bool CP2PGameService::onPlayerHonking( edStore &message ) {
    // FUN_00859d30 (e_player_honking)
    P2PPlayer *pPlayer = getPlayer( message.readInteger() );
    if ( pPlayer != nullptr ) {
        pPlayer->getCar().startHonking( GetTimeMs() );
    }
    return true;
}

bool CP2PGameService::onChatMessage( edStore &message ) {
    // FUN_00859d30 (r_message)
    const int32_t playerIndex = message.readInteger();
    char pText[0x514 + 1] = {};
    message.readStringNoAlloc( pText, 0x514 );
    OTDU_LOG_DEBUG( "r_message from player %d: %s\n", playerIndex, pText );
    if ( gpMngChat != nullptr ) {
        gpMngChat->onRemoteMessage( playerIndex, pText );
    }
    return true;
}

bool CP2PGameService::onPlayerWindows( edStore &message ) {
    // FUN_00859d30 (e_player_windows)
    P2PPlayer *pPlayer = getPlayer( message.readByte() );
    CarState *pCarState =
        ( pPlayer != nullptr ) ? pPlayer->getCarState() : nullptr;
    if ( pCarState != nullptr && pCarState->getPhysicsVehicle() != nullptr ) {
        const uint8_t direction = message.readByte();
        PhysicsLock lock;
        pCarState->getPhysicsVehicle()->setWindowsDirection(
            ( direction == 0xff ) ? int8_t( -1 ) : int8_t( direction ) );
    }
    return true;
}

bool CP2PGameService::onWeatherSync( edStore &message ) {
    // FUN_00859d30 (e_weather_sync)
    const float time = message.readFloat();
    const float speedCoef = message.readFloat();

    TimeOfDay tod;
    TimeOfDay::ToStdUnit( time, tod );
    if ( gpWeather == nullptr ||
         gpWeather->getCurrentWeatherDesc() == nullptr ) {
        OTDU_LOG_WARN( "e_weather_sync: cannot get WeatherDesc\n" );
        return true;
    }

    OTDU_LOG_DEBUG( "e_weather_sync: weather hour is %dh%dmn%ds\n",
                    int32_t( tod.Hours ), int32_t( tod.Minutes ),
                    int32_t( tod.Seconds ) );
    gpWeather->setTimeScale( speedCoef );
    gpWeather->setTime( true, &tod );
    return true;
}

bool CP2PGameService::onViewpointUpdate( edStore &message,
                                         const int32_t senderIndex ) {
    // FUN_00859d30 (e_viewpoint_update)
    if ( senderIndex == -1 ) {
        return true;
    }
    const int32_t index = message.readByte();
    if ( index != senderIndex ) {
        OTDU_LOG_DEBUG( "e_viewpoint_update: index %d from client %d\n", index,
                        senderIndex );
        return true;
    }
    // FUN_00854b30
    P2PPlayer *pPlayer = getPlayer( index );
    if ( pPlayer != nullptr ) {
        Eigen::Vector4f position = Eigen::Vector4f::Zero();
        position.x() = message.readFloat();
        position.y() = message.readFloat();
        position.z() = message.readFloat();
        pPlayer->setLastKnownPosition( position );
    }
    return true;
}

void CP2PGameService::sendViewpointUpdate( P2PPlayer &local ) {
    // FUN_00854650
    local.setViewpointSendTick( uint32_t( GetTickCountMs64() ) );
    const Eigen::Vector4f &position = local.getLastKnownPosition();
    edStore message;
    message.updateCRC( edNetRPC::EViewpointUpdate() );
    message.writeByte( uint8_t( localPlayerIndex ) );
    message.writeFloat( position.x() );
    message.writeFloat( position.y() );
    message.writeFloat( position.z() );
    sendUnreliableToOthers( message );
}

void CP2PGameService::refreshViewpoint() {
    // FUN_00854fc0
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal == nullptr || spectatedPlayerIndex == -1 ) {
        return;
    }
    P2PPlayer *pSpectated = getPlayer( spectatedPlayerIndex );
    if ( pSpectated == nullptr ) {
        spectatedPlayerIndex = -1;
        return;
    }
    CarState *pCar = pSpectated->getCarState();
    if ( pCar == nullptr ) {
        return;
    }
    PhysicsVehicle *pVehicle = pCar->getPhysicsVehicle();
    if ( pVehicle != nullptr && pVehicle->isSimulated() ) {
        Matrix4x4f_t pose;
        {
            PhysicsLock lock;
            pose = pVehicle->getChassisWorldMatrix();
        }
        pLocal->setLastKnownPosition( pose.row( 3 ).transpose() );
    }
    if ( pLocal->getViewpointSendTick() + 300u <
         uint32_t( GetTickCountMs64() ) ) {
        sendViewpointUpdate( *pLocal );
    }
}

bool CP2PGameService::onPlayerLights( edStore &message ) {
    P2PPlayer *pPlayer = getPlayer( message.readByte() );
    CarState *pCarState = ( pPlayer != nullptr && !pPlayer->isLocal() )
                              ? pPlayer->getCarState()
                              : nullptr;
    const uint8_t signals = message.readByte();
    if ( pCarState != nullptr && pCarState->getPhysicsVehicle() != nullptr ) {
        PhysicsLock lock;
        pCarState->getPhysicsVehicle()->setLightSignals(
            signals, gpTimer->GameTotalTime );
    }
    return true;
}

bool CP2PGameService::onRequestNatForward( edStore &message ) {
    // FUN_00859d30 (e_request_nat_forward)
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal == nullptr ) {
        return true;
    }
    edNetSessionMaster::RequestNatForwardEvent event;
    if ( !event.parse( message ) ) {
        return true;
    }

    uint8_t buffer[0x20];
    edStore punch;
    punch.bindExternalBuffer( buffer, sizeof( buffer ) );
    punch.updateCRC( edNetRPC::ERequestNatForward() );
    punch.writeInteger( int32_t( event.GameID ) );
    punch.writeInteger( int32_t( pLocal->getUserID() ) );
    sendToPeer( event.Address, punch, false );
    return true;
}

bool CP2PGameService::onIamTheNewGameMaster( edStore &message,
                                             const int32_t senderIndex ) {
    // FUN_00859d30 (e_iam_the_newgamemaster)
    const int32_t index = message.readByte();
    const uint32_t messageGameID = message.readUInteger();
    if ( index != senderIndex ) {
        OTDU_LOG_DEBUG( "at %.3f [client %d] req:CRC_E_IAM_THE_NEWGAMEMASTER  "
                        "Inconsistency between packet infos & edNetClient"
                        "(packet says %d)\n",
                        GetTimeMs() / 1000.0, senderIndex, index );
        return true;
    }
    if ( messageGameID != gameID ) {
        OTDU_LOG_DEBUG( "at %.3f bad gameID in CRC_E_IAM_THE_NEWGAMEMASTER %u "
                        "!= %u\n",
                        GetTimeMs() / 1000.0, messageGameID, gameID );
        return true;
    }
    if ( index == localPlayerIndex ) {
        return true;
    }

    for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = getPlayer( i );
        if ( pPlayer->isActive() ) {
            pPlayer->setMaster( false );
        }
    }
    gameMasterIndex = -1;
    bGameMasterConfirmed = false;
    P2PPlayer *pMaster = getPlayer( index );
    if ( pMaster != nullptr && pMaster->isActive() ) {
        gameMasterIndex = index;
        pMaster->setMaster( true );
        OTDU_LOG_DEBUG( "at %.3f => CRC_E_IAM_THE_NEWGAMEMASTER  received by "
                        "index=%d , %s\n",
                        GetTimeMs() / 1000.0, index, pMaster->getName() );
    }
    return true;
}

bool CP2PGameService::onNotify( edStore &message ) {
    // FUN_00859d30 (CRC_E_NOTIFY_GAMEMASTERSESSION)
    edNetSessionMaster::NotifyEvent event;
    event.parse( message );

    if ( getLocalPlayer() == nullptr ) {
        OTDU_LOG_WARN( "**WARNING** CRC_E_NOTIFY_GAMEMASTERSESSION => Not "
                       "Local Player(GameID=%u)\n",
                       event.GameID );
        changeSessionMode( SM_None );
        if ( pSessionListener != nullptr ) {
            pSessionListener->onSessionLost( event.GameID, 0 );
        }
        return true;
    }

    switch ( event.Code ) {
    case edNetSessionMaster::NC_GameMasterAccepted: {
        OTDU_LOG_DEBUG( "CRC_E_NOTIFY_GAMEMASTERSESSION all ok new "
                        "GameMasteraccepted\n" );
        bGameMasterConfirmed = true;
        sendIamTheNewGameMaster();
        return true;
    }
    case edNetSessionMaster::NC_GameMasterIs: {
        getLocalPlayer()->setMaster( false );
        gameMasterIndex = -1;
        bGameMasterConfirmed = false;
        for ( int32_t i = 0; i < kMaxPlayers; i++ ) {
            P2PPlayer *pPlayer = getPlayer( i );
            // Relayed peers can share an IP: match the port as well.
            const bool bMatch =
                getProxy().getRelayMode() == edNetProxy::RM_Off
                    ? pPlayer->getAddress().IP == event.Address.IP
                    : pPlayer->getAddress() == event.Address;
            if ( bMatch ) {
                pPlayer->setMaster( true );
                gameMasterIndex = i;
                OTDU_LOG_DEBUG( "CRC_E_NOTIFY_GAMEMASTERSESSION GameMaster "
                                "player %d ip %s set as required by server\n",
                                i, pPlayer->getAddress().toString().c_str() );
            } else {
                pPlayer->setMaster( false );
            }
        }
        if ( gameMasterIndex != -1 ) {
            return true;
        }
        OTDU_LOG_WARN( "**WARNING** CRC_E_NOTIFY_GAMEMASTERSESSION GameMaster "
                       "with ip %s not in list\n",
                       event.Address.toString().c_str() );
        changeSessionMode( SM_None );
        if ( pSessionListener != nullptr ) {
            pSessionListener->onSessionLost( event.GameID, 0 );
        }
        return true;
    }
    case edNetSessionMaster::NC_SessionNotFound:
        OTDU_LOG_WARN( "**WARNING** CRC_E_NOTIFY_GAMEMASTERSESSION GameID %u "
                       "does not exists\n",
                       event.GameID );
        changeSessionMode( SM_None );
        if ( pSessionListener != nullptr ) {
            pSessionListener->onSessionLost( event.GameID, 0 );
        }
        return true;
    default:
        return true;
    }
}

void CP2PGameService::sendPosToOthers( const bool bLobby ) {
    // FUN_00856070
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal == nullptr ) {
        return;
    }

    const Matrix4x4f_t transform = pLocal->getCarTransform();
    OTDU_LOG_DEBUG( "at %.3f CP2PGameService::SendPosToOthers local player "
                    "HasBeenReseted x %.3f y %.3f z %.3f\n",
                    float( getNetTimeMs() ) * 0.001f, transform( 3, 0 ),
                    transform( 3, 1 ), transform( 3, 2 ) );

    uint8_t buffer[0x60];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( bLobby ? edNetRPC::EPlayerPosLobby()
                              : edNetRPC::EPlayerPos() );
    message.writeByte( uint8_t( localPlayerIndex ) );
    WriteMatrix( message, transform );
    if ( bLobby ) {
        message.writeInteger( int32_t( pLocal->getLobbyScore() ) );
    }
    sendUnreliableToOthers( message );
}

void CP2PGameService::attachLocalCar( CarState *pCarState ) {
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal == nullptr ) {
        return;
    }

    CP2PCar &car = pLocal->getCar();
    car.attachCarState( pCarState );
    EntityDriver *pDriver = nullptr;
    if ( pCarState != nullptr ) {
        pCarState->setP2POwner( pLocal );
        pDriver = pCarState->getDriver();
    }
    car.setHasAvatar( pDriver != nullptr );
    if ( pDriver != nullptr ) {
        AvatarConfiguration avatarConfig;
        gpAvatar->readAvatarConfig( pDriver, avatarConfig );
        avatarConfig.serializePacked( car.getAvatarDesc() );
    }
    if ( pCarState == nullptr ) {
        return;
    }

    car.dbCarID = pCarState->getCarID();
    car.dbTireID = pCarState->getTireID();
    car.registerSender( localPlayerIndex );
    const CarConfig *pConfig = FindCarConfig( car.dbCarID );
    car.setCarName( ( pConfig != nullptr ) ? pConfig->FullName.c_str() : "" );
    DBEntryCarPhysicsData *pCarEntry = gpDatabase->getCarDBEntry( car.dbCarID );
    if ( pCarEntry != nullptr ) {
        car.setCarGroup( pCarEntry->CarGroup.pAsString );
        int32_t maxPackLevel = 0;
        car.packLevel = uint8_t( gpDatabase->getPackLevel(
            pCarEntry, car.packHashcode, &maxPackLevel ) );
    } else {
        car.setCarGroup( "" );
        car.packLevel = -1;
    }
}

void CP2PGameService::sendCarHasChanged( const int32_t carID,
                                         const int32_t paint,
                                         const int32_t rim,
                                         const int32_t interior ) {
    // FUN_008544c0
    P2PPlayer *pLocal = getLocalPlayer();
    if ( pLocal == nullptr ) {
        return;
    }
    pLocal->getCar().setCarIDs( carID, paint, rim, interior );

    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::ECarHasChanged() );
    message.writeByte( uint8_t( localPlayerIndex ) );
    message.writeInteger( carID );
    message.writeInteger( paint );
    message.writeInteger( rim );
    message.writeInteger( interior );
    OTDU_LOG_DEBUG(
        "send CRC_E_CAR_HAS_CHANGED player %d car_id %d car_color %d\n",
        localPlayerIndex, carID, paint );
    sendUnreliableToOthers( message );
}

void CP2PGameService::sendHonk() {
    // FUN_00854440
    if ( getLocalPlayer() == nullptr ) {
        return;
    }
    uint8_t buffer[0x10];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::EPlayerHonking() );
    message.writeInteger( localPlayerIndex );
    queueUnreliableSend( QueuedSend::kToCarPeers, message );
}

void CP2PGameService::sendLightSignals( const uint8_t signals ) {
    if ( getLocalPlayer() == nullptr ) {
        return;
    }
    uint8_t buffer[0x10];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::EPlayerLights() );
    message.writeByte( uint8_t( localPlayerIndex ) );
    message.writeByte( signals );
    queueUnreliableSend( QueuedSend::kToCarPeers, message );
}

void CP2PGameService::sendIamTheNewGameMaster() {
    // FUN_00859d30
    OTDU_LOG_DEBUG( "_gamemaster_confirmed -> I Sent "
                    "CRC_E_IAM_THE_NEWGAMEMASTER to Others\n" );
    uint8_t buffer[0x20];
    edStore announce;
    announce.bindExternalBuffer( buffer, sizeof( buffer ) );
    announce.updateCRC( edNetRPC::EIamTheNewGameMaster() );
    announce.writeByte( uint8_t( localPlayerIndex ) );
    announce.writeInteger( int32_t( gameID ) );
    sendActionToOthers( announce, -1, edNetActionClient::DefaultIntervalMs,
                        edNetActionClient::DefaultRetries );
}

bool CP2PGameService::sendLeavingPlayerTo( const int32_t index ) {
    // FUN_00854350
    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::ELeavingPlayer() );
    message.writeInteger( localPlayerIndex );
    return sendUnreliableToPlayer( index, message );
}

void CP2PGameService::sendLeavingPlayer() {
    // FUN_00854300
    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::ELeavingPlayer() );
    message.writeInteger( localPlayerIndex );
    sendUnreliableToOthers( message );
    sendUnreliableToOthers( message );
}
