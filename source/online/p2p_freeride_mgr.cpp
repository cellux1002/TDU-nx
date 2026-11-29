#include "shared.h"
#include "p2p_freeride_mgr.h"

#include "core/ed_store.h"
#include "core/locale.h"
#include "system/ed_sys.h"
#include "core/time.h"
#include "game/mng_ingame_menu.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/local_player.h"
#include "game/scenaric/spots.h"
#include "game/vehicle/car_state.h"
#include "online/gs_online.h"
#include "online/net/ed_net_config.h"
#include "online/net/ed_net_replay_stream.h"
#include "online/net/ed_net_rpc.h"
#include "p2p_game_service.h"
#include "physics/vehicle/physics_vehicle.h"
#include "player_data/achievements_data.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_garage.h"

static const char *kFreeRideStateStrings[CP2PFreeRideMgr::FRS_Count] = {
    // DAT_00f85ca8
    "Scanning",
    "TimeCount",
    "TimeElect",
    "GroupMaster_Querying",
    "GroupMaster_Creating",
    "GroupMaster_Creating_XBL",
    "Waiting_GroupMaster",
    "GroupMaster_ReserveSlots",
    "Initial_Query",
    "Initial_Query_Creating_XBL",
    "Initial_Query_Joining_XBL",
    "Initial_Query_GetSessionsInfos",
    "Initial_Query_GetSessionsInfos_Joining_XBL",
};

static uint32_t GetTickCountMs() {
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

void FRGroup::clear() {
    // FUN_00860570
    CreationTime = 0.0f;
    BBox[0] = BBox[1] = BBox[2] = BBox[3] = 0.0f;
    Members.fill( -1 );
    NumMembers = 0;
}

bool FRGroup::contains( const float x,
                        const float z,
                        const float radius ) const {
    // FUN_00860870
    return NumMembers >= 1 && x >= BBox[0] - radius && x < BBox[2] + radius &&
           z >= BBox[1] - radius && z < BBox[3] + radius;
}

void FRGroup::addMember( const int32_t slot,
                         const Eigen::Vector4f &position,
                         const float radius ) {
    // FUN_00860290
    if ( NumMembers >= kMaxMembers ) {
        return;
    }
    Members[NumMembers++] = int8_t( slot );
    BBox[0] = std::min( BBox[0], position.x() - radius );
    BBox[1] = std::min( BBox[1], position.z() - radius );
    BBox[2] = std::max( BBox[2], position.x() + radius );
    BBox[3] = std::max( BBox[3], position.z() + radius );
}

bool FRGroup::removeMember( const int32_t slot ) {
    // FUN_00418310
    for ( int32_t i = 0; i < NumMembers; i++ ) {
        if ( Members[i] != slot ) {
            continue;
        }
        for ( int32_t j = i + 1; j < NumMembers; j++ ) {
            Members[j - 1] = Members[j];
        }
        Members[--NumMembers] = -1;
        return true;
    }
    return false;
}

static inline bool
IsInRange( const float value, const float minimum, const float maximum ) {
    return value >= minimum && maximum > value;
}

bool FRGroup::isOverlapping( const FRGroup &other ) const {
    // FUN_008604b0
    const float minX = other.BBox[0];
    const float minZ = other.BBox[1];
    const float maxX = other.BBox[2];
    const float maxZ = other.BBox[3];
    if ( IsInRange( BBox[0], minX, maxX ) &&
         IsInRange( BBox[1], minZ, maxZ ) ) {
        return true;
    }
    if ( IsInRange( BBox[2], minX, maxX ) &&
         IsInRange( BBox[3], minZ, maxZ ) ) {
        return true;
    }
    if ( IsInRange( BBox[0], minX, maxX ) && minZ >= BBox[1] &&
         BBox[3] > maxZ ) {
        return true;
    }
    return IsInRange( BBox[1], minZ, maxZ ) && minX >= BBox[0] &&
           BBox[2] > maxX;
}

int32_t FRGroup::getLowestMemberSlot() const {
    // FUN_0085fe00
    int32_t lowest = -1;
    for ( int32_t i = 0; i < NumMembers; i++ ) {
        if ( lowest == -1 || Members[i] < lowest ) {
            lowest = Members[i];
        }
    }
    return lowest;
}

CP2PFreeRideMgr::CP2PFreeRideMgr()
    : groups(),
      bEnabled( false ),
      scanSlot( 0 ),
      timeCountDeadline( 0u ),
      electDeadline( 0u ),
      queryDeadline( 0u ),
      lastElectConfirmTick( 0u ),
      scanStartTick( 0u ),
      getInfosDeadline( 0u ),
      numGroups( 0 ),
      freeRideState( FRS_Scanning ),
      currentSession(),
      currentGameID( 0u ),
      extraInfos() {
    // FUN_00860a40
    for ( int32_t i = 0; i < kNumGroups; i++ ) {
        groups[i].clear();
        groups[i].Index = i;
    }
}

const FRGroup *CP2PFreeRideMgr::getGroup( const int32_t index ) const {
    return ( index < 0 || index >= kNumGroups ) ? nullptr : &groups[index];
}

void CP2PFreeRideMgr::reset() {
    // FUN_008609a0
    for ( int32_t i = 0; i < kNumGroups; i++ ) {
        groups[i].clear();
        groups[i].Index = i;
    }
    timeCountDeadline = 0u;
    electDeadline = 0u;
    scanStartTick = GetTickCountMs() +
                    uint32_t( gNetConfig.getInt( "P2PFR_TIMEOUT_ALONE" ) );
    setFreeRideState( FRS_Scanning );
    currentGameID = 0u;
}

void CP2PFreeRideMgr::setFreeRideState( const eFreeRideState state ) {
    // FUN_00860630
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal != nullptr ) {
        OTDU_LOG_DEBUG( "at %.3f  [%s:%s] SetFreeRideState(%s => %s)\n",
                        CP2PGameService::GetTimeMs() / 1000.0,
                        pLocal->getAddress().toString().c_str(),
                        pLocal->getName(), kFreeRideStateStrings[freeRideState],
                        kFreeRideStateStrings[state] );
    }
    freeRideState = state;
    if ( state == FRS_Scanning ) {
        scanStartTick = GetTickCountMs() +
                        uint32_t( gNetConfig.getInt( "P2PFR_TIMEOUT_ALONE" ) );
    }
}

void CP2PFreeRideMgr::activate() {
    // FUN_00861fc0
    if ( gNetConfig.getInt( "P2PFR_ACTIVE" ) == 0 ) {
        OTDU_LOG_WARN( "WARNING: CP2PFreeRideMgr::Activate()=> "
                       "P2PFR_ACTIVE=FALSE !!\n" );
        return;
    }
    if ( gNetConfig.getInt( "P2PFR_ALLOW_STRICT" ) == 0 &&
         gpOnline->getNatType() == 3 ) {
        OTDU_LOG_WARN( "WARNING: CP2PFreeRideMgr::Activate()=> "
                       "P2PFR_ALLOW_STRICT=FALSE !!\n" );
        return;
    }

    bEnabled = true;
    scanSlot = kNumGroups;
    timeCountDeadline = 0u;
    electDeadline = 0u;
    numGroups = 0;
    if ( currentGameID == 0u ) {
        reset();
        scanStartTick = GetTickCountMs() +
                        uint32_t( gNetConfig.getInt( "P2PFR_INIT_IDLE_TIME" ) );
        gpCP2PGameService->changeSessionMode(
            CP2PGameService::SM_GameMasterQuery );
        return;
    }

    const uint32_t gameID = currentGameID;
    currentGameID = 0u;
    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_GameMasterQuery );
    setupInitialGetSessionsInfos( gameID );
}

void CP2PFreeRideMgr::preActivateJoinGameID( const uint32_t gameID ) {
    // FUN_0085fde0
    currentGameID = gameID;
    OTDU_LOG_DEBUG( "...CP2PFreeRideMgr::PreActivate_JoinGameID(%u)...\n",
                    gameID );
}

void CP2PFreeRideMgr::deactivate() {
    // FUN_006c7fb0 (inlined)
    bEnabled = false;
    currentGameID = 0u;
    setFreeRideState( FRS_Scanning );
    scanStartTick = 0u;
    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
}

void CP2PFreeRideMgr::disable() {
    // FUN_00737970 (inlined)
    bEnabled = false;
    currentGameID = 0u;
    setFreeRideState( FRS_Scanning );
    scanStartTick = 0u;
}

void CP2PFreeRideMgr::refresh() {
    // FUN_00862cf0
    const uint32_t now = GetTickCountMs();
    IP2PSessionListener *pListener = gpCP2PGameService->getSessionListener();
    switch ( freeRideState ) {
    case FRS_InitialQuery:
        if ( now > queryDeadline ) {
            reset();
            setFreeRideState( FRS_Scanning );
        }
        return;
    case FRS_InitialQueryGetSessionsInfos:
        if ( now > getInfosDeadline ) {
            reset();
            setFreeRideState( FRS_Scanning );
        }
        return;
    case FRS_InitialQueryJoiningXBL:
    case FRS_InitialQueryGetSessionsInfosJoiningXBL:
        gpCP2PGameService->changeSessionMode( CP2PGameService::SM_JoinP2P );
        setFreeRideState( FRS_Scanning );
        if ( pListener != nullptr ) {
            pListener->onSessionCreateOrJoin( 2 );
        }
        return;
    case FRS_GroupMasterCreatingXBL:
        setFreeRideState( FRS_GroupMasterCreating );
        return;
    case FRS_InitialQueryCreatingXBL:
        gpCP2PGameService->setMaxPlayers(
            gpCP2PGameService->getFreeRideMaxPlayers() );
        gpCP2PGameService->changeSessionMode( CP2PGameService::SM_CreateP2P );
        setFreeRideState( FRS_Scanning );
        if ( pListener != nullptr ) {
            pListener->onSessionCreateOrJoin( 1 );
        }
        return;
    case FRS_Scanning:
    case FRS_TimeCount:
        if ( scanSlot >= kNumGroups ) {
            rebuildGroups();
            return;
        }
        if ( groups[scanSlot].NumMembers > 0 ) {
            for ( int32_t i = 0; i < kNumGroups; i++ ) {
                if ( i != scanSlot && groups[i].NumMembers > 0 &&
                     groups[i].isOverlapping( groups[scanSlot] ) ) {
                    mergeGroups( groups[scanSlot], groups[i] );
                }
            }
        }
        updateStrengths( scanSlot );
        break;
    default:
        break;
    }

    if ( freeRideState != FRS_Scanning ) {
        refreshElect();
    }
    scanSlot++;
}

void CP2PFreeRideMgr::mergeGroups( FRGroup &destination, FRGroup &source ) {
    // FUN_00860340
    const float radius = gNetConfig.getFloat( "P2PFR_STRENGHT_RADIUS" );
    destination.BBox[0] = std::min( source.BBox[0], destination.BBox[0] );
    destination.BBox[1] = std::min( source.BBox[1], destination.BBox[1] );
    destination.BBox[2] = std::max( destination.BBox[2], source.BBox[2] );
    destination.BBox[3] = std::max( destination.BBox[3], source.BBox[3] );
    for ( int32_t i = 0; i < source.NumMembers; i++ ) {
        const int32_t slot = source.Members[i];
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( slot );
        destination.addMember( slot, pPlayer->getFreeRidePosition(), radius );
        pPlayer->setGroupIndex( destination.Index );
    }
    source.Members.fill( -1 );
    source.NumMembers = 0;
    source.CreationTime = 0.0f;
}

void CP2PFreeRideMgr::updateStrengths( const int32_t index ) {
    // FUN_008600b0
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( index );
    if ( pPlayer == nullptr || !pPlayer->isActive() ||
         pPlayer->getNextStrengthTick() >= GetTickCountMs() ) {
        return;
    }
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        if ( i == index ) {
            continue;
        }
        P2PPlayer *pPeer = gpCP2PGameService->getPlayer( i );
        if ( !pPeer->isActive() ) {
            pPlayer->clearPeer( i );
        } else if ( pPlayer->isLockedWith( i ) ) {
            pPlayer->addStrength( i, P2PPlayer::kMaxStrength );
        } else if ( pPlayer->getGroupIndex() == pPeer->getGroupIndex() ) {
            pPlayer->addStrength( i, kStrengthStep );
        } else {
            pPlayer->addStrength( i, -kStrengthStep );
        }
    }
    pPlayer->setNextStrengthTick( pPlayer->getNextStrengthTick() +
                                  kStrengthIntervalMs );
}

void CP2PFreeRideMgr::refreshElect() {
    // FUN_008627e0
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        setFreeRideState( FRS_Scanning );
        return;
    }

    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pLocal->getGroupIndex() == pPlayer->getGroupIndex() ) {
            if ( pPlayer->isMaster() ) {
                setFreeRideState( FRS_Scanning );
                return;
            }
        } else if ( pLocal->getStrength( i ) > 0 ||
                    pLocal->isLockedWith( i ) ) {
            timeCountDeadline =
                GetTickCountMs() +
                uint32_t( gNetConfig.getInt( "P2PFR_TIMEOUT_START_SCAN" ) );
            return;
        }
    }

    const int32_t localGroupIndex = pLocal->getGroupIndex();
    if ( localGroupIndex < 0 || localGroupIndex >= kNumGroups ) {
        setFreeRideState( FRS_Scanning );
        return;
    }
    FRGroup &group = groups[localGroupIndex];
    const uint32_t electTimeout =
        uint32_t( gNetConfig.getInt( "P2PFR_TIMEOUT_ELECT" ) );

    if ( numGroups > 1 && GetTickCountMs() > timeCountDeadline &&
         freeRideState == FRS_TimeCount ) {
        electDeadline = GetTickCountMs() + electTimeout;
        lastElectConfirmTick = 0u;
        setFreeRideState( FRS_TimeElect );
        for ( int32_t i = 0; i < group.NumMembers; i++ ) {
            gpCP2PGameService->getPlayer( group.Members[i] )
                ->setElectConfirmTick( 0u );
        }
        pLocal->setElectConfirmTick( electDeadline );
        return;
    }

    if ( freeRideState == FRS_TimeElect ) {
        if ( lastElectConfirmTick + kElectConfirmIntervalMs <
             GetTickCountMs() ) {
            lastElectConfirmTick = GetTickCountMs();
            sendElectConfirm();
        }
        if ( electDeadline < GetTickCountMs() ) {
            uint8_t numConfirmed = 0u;
            OTDU_LOG_DEBUG( "====ELECT RESULT=============\n" );
            for ( int32_t i = 0; i < group.NumMembers; ) {
                const int32_t slot = group.Members[i];
                P2PPlayer *pMember = gpCP2PGameService->getPlayer( slot );
                if ( pMember->getElectConfirmTick() <
                     electDeadline - electTimeout ) {
                    group.removeMember( slot );
                    OTDU_LOG_DEBUG( "  [%s,idx=%d] EXPIRED\n",
                                    pMember->getName(), slot );
                    continue;
                }
                numConfirmed++;
                OTDU_LOG_DEBUG( "  [%s,idx=%d] CONFIRMED\n", pMember->getName(),
                                slot );
                i++;
            }

            const int32_t masterIndex = group.getLowestMemberSlot();
            P2PPlayer *pMaster = gpCP2PGameService->getPlayer( masterIndex );
            OTDU_LOG_DEBUG( "GroupMaster==>[%s,%d]<==\n",
                            ( pMaster != nullptr ) ? pMaster->getName() : "?",
                            masterIndex );
            OTDU_LOG_DEBUG( "=============================\n" );
            if ( masterIndex == pLocal->getSlotIndex() ) {
                setFreeRideState( FRS_GroupMasterQuerying );
                queryDeadline = GetTickCountMs() + kGroupMasterTimeoutMs;

                edNetSessionFreeRide desc;
                fillSessionDesc( desc, gpCP2PGameService->getGameID(),
                                 numConfirmed );
                std::copy( group.BBox, group.BBox + 4, desc.BBox );
                buildExtraInfos();
                edNetGamespyKeys keys;
                BuildLocalGamespyKeys( keys );
                desc.setKeys( keys );
                createOrJoinFreeRide( desc );
            } else {
                setFreeRideState( FRS_WaitingGroupMaster );
                queryDeadline = GetTickCountMs() + kGroupMasterTimeoutMs;
            }
        }
    }

    if ( freeRideState != FRS_GroupMasterCreating ) {
        if ( freeRideState == FRS_GroupMasterQuerying &&
             queryDeadline < GetTickCountMs() ) {
            reset();
        }
        if ( freeRideState == FRS_WaitingGroupMaster &&
             queryDeadline < GetTickCountMs() ) {
            reset();
        }
        return;
    }
    setFreeRideState( FRS_GroupMasterQuerying );
    setupElectResultCreateFromThisSession();
}

void CP2PFreeRideMgr::sendElectConfirm() {
    // FUN_0085ffc0
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        return;
    }
    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::EFreeRideElectConfirm() );
    message.writeByte( uint8_t( pLocal->getSlotIndex() ) );
    message.writeByte( uint8_t( pLocal->getGroupIndex() ) );
    gpCP2PGameService->sendUnreliableToOthers( message );
}

void CP2PFreeRideMgr::onElectConfirm( const int32_t index,
                                      const int32_t groupIndex ) {
    // FUN_0085ff40
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr || freeRideState != FRS_TimeElect ||
         pLocal->getGroupIndex() != groupIndex ) {
        return;
    }
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( index );
    if ( pPlayer != nullptr ) {
        pPlayer->setElectConfirmTick( GetTickCountMs() );
    }
}

int32_t CP2PFreeRideMgr::setupElectResultCreateFromThisSession() {
    // FUN_00862370
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr || freeRideState != FRS_GroupMasterQuerying ) {
        return -1;
    }
    OTDU_LOG_DEBUG( "in SetupElectResultCreateFromThisSession()...\n" );

    std::array<int32_t, CP2PGameService::kMaxPlayers> savedStates;
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer->isActive() ) {
            pPlayer->setMaster( false );
        }
        savedStates[i] = pPlayer->getState();
    }
    pLocal->setState( P2PPlayer::S_KeptBySplit );
    pLocal->setMaster( true );
    gpCP2PGameService->setGameID( currentSession.GameID );

    const int32_t localGroupIndex = pLocal->getGroupIndex();
    const FRGroup *pGroup = getGroup( localGroupIndex );
    if ( pGroup != nullptr ) {
        for ( int32_t i = 0; i < pGroup->NumMembers; i++ ) {
            P2PPlayer *pMember =
                gpCP2PGameService->getPlayer( pGroup->Members[i] );
            if ( pMember == pLocal ||
                 uint8_t( pMember->getGroupIndex() ) != localGroupIndex ) {
                continue;
            }
            if ( pMember->getUserID() == 0u ) {
                OTDU_LOG_DEBUG( "at %.3f in "
                                "CP2PFreeRideMgr::"
                                "SetupElectResultCreateFromThisSession userID "
                                "NULL for player %d active %s\n",
                                CP2PGameService::GetTimeMs() / 1000.0,
                                pMember->getSlotIndex(),
                                pMember->isActive() ? "true" : "false" );
            }

            uint8_t buffer[12 + edNetSessionFreeRide::kKeysSize +
                           4 * CP2PGameService::kMaxPlayers + 0x10];
            edStore message;
            message.bindExternalBuffer( buffer, sizeof( buffer ) );
            message.updateCRC(
                edNetRPC::EFreeRideElectCreateFromThisSession() );
            message.writeInteger( int32_t( pMember->getUserID() ) );
            message.writeInteger( int32_t( currentSession.GameID ) );
            message.writeBuffer( currentSession.Keys,
                                 edNetSessionFreeRide::kKeysSize );
            for ( int32_t j = 0; j < pGroup->NumMembers; j++ ) {
                P2PPlayer *pKept =
                    gpCP2PGameService->getPlayer( pGroup->Members[j] );
                if ( uint8_t( pKept->getGroupIndex() ) == localGroupIndex ) {
                    message.writeInteger( int32_t( pKept->getUserID() ) );
                }
            }
            gpCP2PGameService->sendActionToPlayer(
                pMember->getSlotIndex(), message,
                edNetActionClient::DefaultIntervalMs,
                edNetActionClient::DefaultRetries );
            pMember->setState( P2PPlayer::S_KeptBySplit );
        }
    }

    IP2PSessionListener *pListener = gpCP2PGameService->getSessionListener();
    for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
        if ( i == pLocal->getSlotIndex() ) {
            continue;
        }
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        pPlayer->setMaster( false );
        if ( pPlayer->getState() == P2PPlayer::S_KeptBySplit ) {
            pPlayer->setState( savedStates[i] );
            continue;
        }
        gpCP2PGameService->sendLeavingPlayerTo( i );
        if ( pListener != nullptr ) {
            pListener->onPlayerRemoving( i );
        }
        gpCP2PGameService->uninstallPlayer( i );
        if ( pListener != nullptr ) {
            pListener->onPlayerRemoved( i );
        }
    }

    gpCP2PGameService->bGameMasterConfirmed = true;
    gpCP2PGameService->sendIamTheNewGameMaster();
    setFreeRideState( FRS_Scanning );
    OTDU_LOG_DEBUG( "out SetupElectResultCreateFromThisSession()...\n" );
    return 0;
}

int32_t CP2PFreeRideMgr::onSetupElectResultCreateFromThisSession(
    const int32_t senderIndex,
    const uint32_t gameID,
    const uint32_t *pUserIDs,
    const int32_t numUserIDs ) {
    // FUN_00862090
    OTDU_LOG_DEBUG( "in OnSetupElectResultCreateFromThisSession()...\n" );
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr || ( freeRideState != FRS_WaitingGroupMaster &&
                                freeRideState != FRS_TimeElect ) ) {
        return -1;
    }
    P2PPlayer *pSender = gpCP2PGameService->getPlayer( senderIndex );
    if ( pSender == nullptr ) {
        return -1;
    }

    const int32_t maxPlayers = gpCP2PGameService->getMaxPlayers();
    for ( int32_t i = 0; i < maxPlayers; i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer->isActive() ) {
            pPlayer->setMaster( false );
        }
    }
    gpCP2PGameService->setGameID( gameID );
    gpCP2PGameService->gameMasterIndex = senderIndex;
    pSender->setMaster( true );

    IP2PSessionListener *pListener = gpCP2PGameService->getSessionListener();
    for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( !pPlayer->isActive() ) {
            continue;
        }
        bool bKept = false;
        for ( int32_t j = 0; j < numUserIDs; j++ ) {
            if ( pPlayer->getUserID() == pUserIDs[j] || pPlayer == pLocal ) {
                bKept = true;
                break;
            }
        }
        if ( bKept ) {
            pPlayer->setState( P2PPlayer::S_KeptBySplit );
            continue;
        }
        gpCP2PGameService->sendLeavingPlayerTo( i );
        if ( pListener != nullptr ) {
            pListener->onPlayerRemoving( i );
        }
        gpCP2PGameService->uninstallPlayer( i );
        if ( pListener != nullptr ) {
            pListener->onPlayerRemoved( i );
        }
    }

    pSender->setMaster( true );
    gpCP2PGameService->bGameMasterConfirmed = false;
    setFreeRideState( FRS_Scanning );
    OTDU_LOG_DEBUG( "out OnSetupElectResultCreateFromThisSession()...\n" );
    return 0;
}

void CP2PFreeRideMgr::onPlayerRemoved( const int32_t index ) {
    // FUN_008601e0
    // NOP
    (void)index;
}

int32_t CP2PFreeRideMgr::findGroup( const Eigen::Vector4f &position ) const {
    // FUN_00860870
    const float radius = gNetConfig.getFloat( "P2PFR_STRENGHT_RADIUS" );
    for ( int32_t i = 0; i < kNumGroups; i++ ) {
        if ( groups[i].contains( position.x(), position.z(), radius ) ) {
            return i;
        }
    }
    return -1;
}

int32_t CP2PFreeRideMgr::createGroup( const int32_t slot,
                                      const Eigen::Vector4f &position ) {
    // FUN_008607c0
    const float radius = gNetConfig.getFloat( "P2PFR_STRENGHT_RADIUS" );
    for ( int32_t i = 0; i < kNumGroups; i++ ) {
        FRGroup &group = groups[i];
        if ( group.NumMembers >= 1 ) {
            continue;
        }
        group.BBox[0] = position.x() - radius;
        group.BBox[1] = position.z() - radius;
        group.BBox[2] = position.x() + radius;
        group.BBox[3] = position.z() + radius;
        group.CreationTime = GetTimeSeconds();
        group.addMember( slot, position, radius );
        return i;
    }
    OTDU_LOG_WARN( "**WARNING** CreateGroup() => index == -1,No free "
                   "Group?\n" );
    return -1;
}

void CP2PFreeRideMgr::rebuildGroups() {
    // FUN_00862cf0
    scanSlot = 0;
    numGroups = 0;
    for ( FRGroup &group : groups ) {
        group.clear();
    }

    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( !pPlayer->isActive() ) {
            continue;
        }
        CarState *pCarState = pPlayer->getCarState();
        PhysicsVehicle *pVehicle =
            ( pCarState != nullptr ) ? pCarState->getPhysicsVehicle() : nullptr;
        if ( pVehicle == nullptr ) {
            pPlayer->setGroupIndex( -1 );
            continue;
        }
        const Eigen::Vector4f position =
            pVehicle->getChassisWorldMatrix().row( 3 ).transpose();
        pPlayer->setFreeRidePosition( position );
        const int32_t groupIndex = findGroup( position );
        if ( groupIndex == -1 ) {
            pPlayer->setGroupIndex( createGroup( i, position ) );
            numGroups++;
        } else {
            groups[groupIndex].addMember(
                i, position, gNetConfig.getFloat( "P2PFR_STRENGHT_RADIUS" ) );
            pPlayer->setGroupIndex( groupIndex );
        }
    }

    const uint32_t now = GetTickCountMs();
    const int32_t numSessionPlayers =
        gpCP2PGameService->getSessionPlayerCount();
    if ( numSessionPlayers > 1 ) {
        scanStartTick =
            now + uint32_t( gNetConfig.getInt( "P2PFR_TIMEOUT_ALONE" ) );
    }

    if ( gpScenaric->getLocalPlayer().getCarState() != nullptr &&
         numSessionPlayers < 2 && now > scanStartTick ) {
        edNetSessionFreeRide desc;
        buildSessionDesc( desc, gpCP2PGameService->getGameID(),
                          uint8_t( numSessionPlayers ) );
        setupInitialCreateOrJoinFreeRide( desc );
        return;
    }

    if ( numGroups < 2 ) {
        electDeadline = 0u;
        timeCountDeadline = 0u;
        if ( freeRideState != FRS_Scanning ) {
            setFreeRideState( FRS_Scanning );
        }
        return;
    }

    setFreeRideState( FRS_TimeCount );
    if ( now > timeCountDeadline ) {
        timeCountDeadline =
            now + uint32_t( gNetConfig.getInt( "P2PFR_TIMEOUT_START_SCAN" ) );
    }
}

void CP2PFreeRideMgr::fillSessionDesc( edNetSessionFreeRide &outDesc,
                                       const uint32_t sessionGameID,
                                       const uint8_t numPlayers ) {
    // FUN_00861be0 / FUN_008627e0 (inlined)
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    outDesc = edNetSessionFreeRide();
    outDesc.GameID = sessionGameID;
    outDesc.Level = uint8_t( pSave->getAchievements()->getPlayerLevel() );
    outDesc.ID = uint64_t( GetLocalUserID() );
    outDesc.NumPlayers = numPlayers;
    outDesc.MaxPlayers = uint8_t( gpCP2PGameService->getFreeRideMaxPlayers() );
    strncpy( outDesc.Protocol, kFreeRideProtocolName,
             edNetSessionFreeRide::kStringLength );
    strncpy( outDesc.Version, gpOnline->getFreeRideVersion(),
             edNetSessionFreeRide::kStringLength );
}

void CP2PFreeRideMgr::buildSessionDesc( edNetSessionFreeRide &outDesc,
                                        const uint32_t sessionGameID,
                                        const uint8_t numPlayers ) {
    // FUN_00861be0
    const Matrix4x4f_t &world =
        gpScenaric->getLocalPlayer().getCarState()->getBody()->WorldMatrix;
    const float radius = gNetConfig.getFloat( "P2PFR_STRENGHT_RADIUS" );

    fillSessionDesc( outDesc, sessionGameID, numPlayers );
    outDesc.BBox[0] = world( 3, 0 ) - radius;
    outDesc.BBox[1] = world( 3, 2 ) - radius;
    outDesc.BBox[2] = world( 3, 0 ) + radius;
    outDesc.BBox[3] = world( 3, 2 ) + radius;
}

bool CP2PFreeRideMgr::setupInitialCreateOrJoinFreeRide(
    edNetSessionFreeRide &desc ) {
    // FUN_00861b00
    setFreeRideState( FRS_InitialQuery );
    currentSession = desc;
    queryDeadline =
        GetTickCountMs() +
        uint32_t( gNetConfig.getInt( "P2PFR_TIMEOUT_INITIAL_CORJ" ) );
    buildExtraInfos();

    edNetGamespyKeys keys;
    BuildLocalGamespyKeys( keys );
    desc.setKeys( keys );
    if ( createOrJoinFreeRide( desc ) ) {
        return true;
    }
    OTDU_LOG_DEBUG( "in SetupInitialCreateOrJoinFreeRide() ... FAILED "
                    "CreateOrJoinFreeRide()\n" );
    setFreeRideState( FRS_Scanning );
    return false;
}

bool CP2PFreeRideMgr::setupFreshCreateOrJoinFreeRide() {
    // FUN_00861be0
    if ( gpScenaric->getLocalPlayer().getCarState() == nullptr ) {
        setFreeRideState( FRS_Scanning );
        return false;
    }
    edNetSessionFreeRide desc;
    buildSessionDesc( desc, 0u, 1u );
    return setupInitialCreateOrJoinFreeRide( desc );
}

bool CP2PFreeRideMgr::createOrJoinFreeRide( edNetSessionFreeRide &desc ) {
    // FUN_00868950
    OTDU_LOG_DEBUG( "in CreateOrJoinFreeRide()...\n" );
    OnlineServices &services = gpOnline->getServices();
    if ( !gpOnline->hasLobbyAddress() && services.GameMaster.IP == 0u ) {
        OTDU_LOG_DEBUG( "out CreateOrJoinFreeRide()...FAILED\n" );
        return false;
    }
    OTDU_LOG_DEBUG( "in CreateOrJoinFreeRide() master at [%s] in %s\n",
                    services.GameMaster.toString().c_str(), desc.Protocol );

    edNetSessionMaster::CreateOrJoinFreeRideRequest request;
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    strncpy( request.Client.Nickname, pSave->getDriver()->Nickname,
             edNetSessionClientDesc::kNicknameLength );
    gpCP2PGameService->getSessionBlackList().build( request.BlackList,
                                                    GetTimeSeconds() );
    request.Session = desc;

    edStore extra;
    extra.updateCRC( 0x4321 );
    request.Session.Extra.assign( extra.getBuffer(),
                                  extra.getBuffer() + extra.getWrittenSize() );
    request.bHasExtraInfos = true;
    request.ExtraInfos = extraInfos;

    // FUN_006296b0
    createOrJoinCallback = nullptr;
    edStore message;
    request.write( message );
    gpCP2PGameService->sendToGameMaster( message );
    OTDU_LOG_DEBUG( "out CreateOrJoinFreeRide()...OK\n" );
    return true;
}

bool CP2PFreeRideMgr::createOrJoinClub(
    edNetSessionFreeRide &desc,
    const edNetCreateOrJoinExtraInfos &clubExtraInfos,
    CreateOrJoinCallback_t onReply ) {
    // FUN_00868ba0
    OnlineServices &services = gpOnline->getServices();
    if ( !gpOnline->hasLobbyAddress() && services.GameMaster.IP == 0u ) {
        return false;
    }

    edNetSessionMaster::CreateOrJoinFreeRideRequest request;
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    strncpy( request.Client.Nickname, pSave->getDriver()->Nickname,
             edNetSessionClientDesc::kNicknameLength );
    edNetSessionBlackListTable &blackList =
        gpCP2PGameService->getSessionBlackList();
    blackList.clear();
    blackList.build( request.BlackList, GetTimeSeconds() );
    request.Session = desc;

    edStore extra;
    extra.updateCRC( 0x4321 );
    request.Session.Extra.assign( extra.getBuffer(),
                                  extra.getBuffer() + extra.getWrittenSize() );
    request.bHasExtraInfos = true;
    request.ExtraInfos = clubExtraInfos;

    // FUN_006296b0
    createOrJoinCallback = std::move( onReply );
    edStore message;
    request.write( message );
    gpCP2PGameService->sendToGameMaster( message );
    return true;
}

void CP2PFreeRideMgr::deleteGMSession( const uint32_t gameID ) {
    // FUN_00868810
    edNetSessionMaster::DeleteRequest request;
    request.GameID = gameID;
    edStore message;
    request.write( message );
    gpCP2PGameService->sendToGameMaster( message );
}

void CP2PFreeRideMgr::buildExtraInfos() {
    // FUN_00861760
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    Driver *pDriver = pSave->getDriver();

    extraInfos = edNetCreateOrJoinExtraInfos();
    extraInfos.LocalUserID = GetLocalUserID();
    extraInfos.NatType = uint8_t( gpOnline->getNatType() );
    extraInfos.ClientType = uint16_t( TestDrive::CRC::Protocol );
    extraInfos.Language =
        uint8_t( TestDrive::StringToLocale( gpPlayerData->getLanguage() ) );
    extraInfos.DBCarID =
        pSave->getGarage()->pCars[pDriver->CurrentCar].getCarConfigID();
    extraInfos.Level = uint8_t( pSave->getAchievements()->getPlayerLevel() );
    extraInfos.Reputation = uint8_t( uint32_t( pDriver->getReputation() ) );
    extraInfos.TeamID = pDriver->TeamID;
    extraInfos.FilterSubcat = gMapPlayerFilterMask;

    const FriendIDsStatus &friends = gpOnline->getServices().getFriendIDs();
    for ( uint32_t i = 0; i < edNetCreateOrJoinExtraInfos::kNumFriendIDs;
          i++ ) {
        extraInfos.FriendIDs[i] =
            ( i < friends.Count ) ? friends.Entries[i].UserID : 0u;
    }
}

bool CP2PFreeRideMgr::onSessionMasterAction( const edNetAddress &sender,
                                             edStore &message ) {
    // FUN_00628aa0
    const uint16_t messageID = message.getStreamCRC();
    if ( messageID == edNetRPC::ACreateOrJoinFreeRide() ) {
        edNetSessionMaster::CreateOrJoinFreeRideReply reply;
        if ( !reply.parse( message ) ) {
            return true;
        }
        // LAB_00868860
        if ( reply.ErrorCode > edNetSessionMaster::COJ_Joined ) {
            return true;
        }
        if ( createOrJoinCallback ) {
            const CreateOrJoinCallback_t callback = createOrJoinCallback;
            callback( reply.ErrorCode, reply.Session );
            return true;
        }
        onCreateOrJoinFreeRide( reply.ErrorCode, reply.Session );
        return true;
    }
    if ( messageID == edNetRPC::AGetSessionInfos() ) {
        edNetSessionMaster::GetSessionInfosReply reply;
        const bool bValid =
            reply.parse( message ) && reply.GameID != 0u && reply.bHasSession;
        onGetSessionInfos( bValid ? reply.GameID : 0u,
                           bValid ? &reply.Session : nullptr );
        return true;
    }
    // a_Search (search callback +0x17e0) is handled by edNetGamespyManager
    return false;
}

void CP2PFreeRideMgr::onCreateOrJoinFreeRide(
    const uint8_t errorCode, const edNetSessionFreeRide &session ) {
    // FUN_00860b70
    if ( !bEnabled ) {
        OTDU_LOG_DEBUG(
            "in CP2PFreeRideMgr::CP2PFreeRideMgr() => NOT Active\n" );
        return;
    }
    if ( freeRideState != FRS_GroupMasterQuerying &&
         freeRideState != FRS_InitialQuery ) {
        OTDU_LOG_DEBUG( "in CP2PFreeRideMgr::OnCreateOrJoinFreeRide() => "
                        "Wrong FreeRideState(current=%s)\n",
                        kFreeRideStateStrings[freeRideState] );
        return;
    }
    if ( errorCode == edNetSessionMaster::COJ_Failed ) {
        OTDU_LOG_DEBUG( "in CP2PFreeRideMgr::CP2PFreeRideMgr() => "
                        "RESULT_CREATEORJOIN_FAILED\n" );
        reset();
        setFreeRideState( FRS_Scanning );
        return;
    }

    if ( freeRideState == FRS_GroupMasterQuerying ) {
        if ( errorCode == edNetSessionMaster::COJ_Created ) {
            currentSession = session;
            setFreeRideState( FRS_GroupMasterCreating );
        } else if ( errorCode == edNetSessionMaster::COJ_Joined ) {
            currentGameID = 0u;
            gpCP2PGameService->changeSessionMode(
                CP2PGameService::SM_GameMasterQuery );
            setupFreshCreateOrJoinFreeRide();
        }
        return;
    }

    if ( errorCode == edNetSessionMaster::COJ_Created ) {
        OTDU_LOG_DEBUG( "[JoinOrCreate] Complete, Creating GameID=%u in %s\n",
                        session.GameID, session.Protocol );
        gpCP2PGameService->setGameID( session.GameID );
        currentSession = session;
        setFreeRideState( FRS_InitialQueryCreatingXBL );
        return;
    }

    OTDU_LOG_DEBUG(
        "[JoinOrCreate] Complete, Joining session in %s gameID %u\n",
        session.Protocol, session.GameID );
    gpCP2PGameService->setHostAddress( session.HostAddress );
    gpCP2PGameService->setGameID( session.GameID );
    gpCP2PGameService->setMaxPlayers( session.MaxPlayers );
    currentSession = session;
    if ( !setHostFromKeys( session ) ) {
        OTDU_LOG_DEBUG( "in CP2PFreeRideMgr::CP2PFreeRideMgr() => Invalid "
                        "CExtendedInfoGamespy ...\n" );
        reset();
        setFreeRideState( FRS_Scanning );
        return;
    }
    setFreeRideState( FRS_InitialQueryJoiningXBL );
}

bool CP2PFreeRideMgr::setHostFromKeys( const edNetSessionFreeRide &session ) {
    // FUN_00860b70 / FUN_00861dd0 (inlined)
    edNetGamespyKeys keys;
    if ( !session.getKeys( keys ) ) {
        return false;
    }
    const edNetProxy &proxy = gpCP2PGameService->getProxy();
    const uint32_t localPublicIP = proxy.getPublicAddress().IP;
    if ( keys.PrivateAddress.IP == 0u ||
         keys.PublicAddress.IP != localPublicIP ||
         proxy.getRelayMode() == edNetProxy::RM_Always ) {
        OTDU_LOG_DEBUG( "=>Overriding  P2Ppublic IP ...\n" );
        gpCP2PGameService->setHostAddress( keys.PublicAddress );
    } else {
        OTDU_LOG_DEBUG( "=>Overriding  P2Pprivate IP ...\n" );
        gpCP2PGameService->setHostAddress( keys.PrivateAddress );
    }
    return true;
}

bool CP2PFreeRideMgr::setupInitialGetSessionsInfos( const uint32_t gameID ) {
    // FUN_00861f60
    setFreeRideState( FRS_InitialQueryGetSessionsInfos );
    getInfosDeadline = GetTickCountMs() + kGetInfosTimeoutMs;
    if ( gpOnline->getServices().GameMaster.IP != 0u ) {
        gpCP2PGameService->sendGetSessionInfos( gameID );
        return true;
    }
    OTDU_LOG_DEBUG(
        "in SetupInitialGetSessionsInfos(%u) ...FAILED - ID Not found\n",
        gameID );
    setFreeRideState( FRS_Scanning );
    return false;
}

void CP2PFreeRideMgr::onGetSessionInfos(
    const uint32_t gameID, const edNetSessionFreeRide *pSession ) {
    // FUN_00861dd0
    if ( !bEnabled || ( freeRideState != FRS_InitialQueryGetSessionsInfos &&
                        freeRideState != FRS_Scanning ) ) {
        return;
    }
    gEdSys.showCursor( true );
    if ( gameID == 0u ) {
        OTDU_LOG_DEBUG( "in OnGetSessionInfos() ...FAILED - ID Not found\n" );
        setFreeRideState( FRS_Scanning );
        setFreeRideState( FRS_Scanning );
        gpCP2PGameService->changeSessionMode(
            CP2PGameService::SM_GameMasterQuery );
        setupFreshCreateOrJoinFreeRide();
        return;
    }
    if ( !setHostFromKeys( *pSession ) ) {
        OTDU_LOG_DEBUG( "in CP2PFreeRideMgr::OnGetSessionInfos() => Invalid "
                        "CExtendedInfoGamespy ...\n" );
        reset();
        setFreeRideState( FRS_Scanning );
        return;
    }
    gpCP2PGameService->setGameID( pSession->GameID );
    OTDU_LOG_DEBUG( "[OnGetSessionInfos] Complete, Joining session \"%s\" "
                    "gameID %u\n",
                    pSession->Protocol, pSession->GameID );
    setFreeRideState( FRS_InitialQueryGetSessionsInfosJoiningXBL );
}

void CP2PFreeRideMgr::onJoinedSession() {
    // FUN_00861a30
    if ( gpCP2PGameService->getLocalPlayer() != nullptr ) {
        buildExtraInfos();
        gpCP2PGameService->sendPlayerInfosUpdate( extraInfos );
    }
    if ( bEnabled && freeRideState == FRS_InitialQuery ) {
        reset();
        setFreeRideState( FRS_Scanning );
    }
}

bool CP2PFreeRideMgr::onIncomingAction( const edNetAddress &sender,
                                        edStore &message ) {
    // FUN_008631d0
    const int32_t senderIndex = gpCP2PGameService->findIndexByAddress( sender );
    const uint16_t messageID = message.getStreamCRC();
    if ( messageID == edNetRPC::RLockStateWith() ) {
        return onLockStateWith( sender, senderIndex, message );
    }
    if ( messageID == edNetRPC::RAskLockStateWith() ) {
        return readSessionGameID( sender, senderIndex,
                                  "CRC_R_ASK_LOCK_STATE_WITH", message ) &&
               onAskLockStateWith( senderIndex, message );
    }
    if ( messageID == edNetRPC::AAskLockStateWith() ) {
        return readSessionGameID( sender, senderIndex,
                                  "CRC_A_ASK_LOCK_STATE_WITH", message ) &&
               onAnswerLockStateWith( senderIndex, message );
    }
    if ( messageID == edNetRPC::RAskIsolate() ) {
        return readSessionGameID( sender, senderIndex, "CRC_R_ASK_ISOLATE",
                                  message ) &&
               onAskIsolate( senderIndex, message );
    }
    if ( messageID == edNetRPC::AAskIsolate() ) {
        return readSessionGameID( sender, senderIndex, "CRC_A_ASK_ISOLATE",
                                  message ) &&
               onAnswerIsolate( senderIndex, message );
    }
    if ( messageID == edNetRPC::RIsolateOrder() ) {
        return readSessionGameID( sender, senderIndex, "CRC_R_ISOLATE_ORDER",
                                  message ) &&
               onIsolateOrder( senderIndex, message );
    }
    if ( messageID == edNetRPC::EFreeRideElectConfirm() ) {
        return onElectConfirmMessage( senderIndex, message );
    }
    if ( messageID == edNetRPC::EFreeRideElectCreateFromThisSession() ) {
        return onCreateFromThisSessionMessage( sender, senderIndex, message );
    }
    if ( messageID == edNetRPC::EP2PInvite() ) {
        const uint32_t inviteGameID = message.readUInteger();
        OTDU_LOG_DEBUG( "CRC_COREREQUESTS_E_P2PINVITE()=>from %s for "
                        "GameID=%u\n",
                        edNetReplayStream::FormatNetClient( sender ).c_str(),
                        inviteGameID );
        return true;
    }
    if ( messageID == edNetRPC::EQueryP2P() ) {
        return onQueryP2P( message );
    }
    return false;
}

bool CP2PFreeRideMgr::onQueryP2P( edStore &message ) {
    // FUN_008631d0 (e_queryp2p)
    if ( gpCP2PGameService->getGameState() != 0 ) {
        OTDU_LOG_DEBUG( "CRC_COREREQUESTS_E_QUERYP2P=> GetGameState() != "
                        "P2PGame_Ready , not accepting QUERYP2P\n" );
        return true;
    }
    const uint32_t gameID = gpCP2PGameService->getGameID();
    if ( !gpCP2PGameService->isLocalGameMaster() || gameID == 0u ) {
        OTDU_LOG_DEBUG( "CRC_COREREQUESTS_E_QUERYP2P=> not IsMaster() or "
                        "GetGameID() = 0, not accepting QUERYP2P\n" );
        return true;
    }
    const uint32_t sessionID = message.readUInteger();
    if ( sessionID != gameID ) {
        OTDU_LOG_DEBUG( "CRC_COREREQUESTS_E_QUERYP2P=> not the right "
                        "gameID(asked=%u) here I own %u , not accepting "
                        "QUERYP2P\n",
                        sessionID, gameID );
        return true;
    }
    if ( gpCP2PGameService->getLocalPlayer() == nullptr ) {
        OTDU_LOG_DEBUG( "CRC_COREREQUESTS_E_QUERYP2P=> no localplayer ???? , "
                        "not accepting QUERYP2P\n" );
        return true;
    }

    OTDU_LOG_DEBUG( "CRC_COREREQUESTS_E_QUERYP2P=> Got a valid QUERYP2P\n" );

    uint8_t clientBuffer[0x100] = {};
    edStore clientDesc;
    clientDesc.bindExternalBuffer( clientBuffer, sizeof( clientBuffer ) );
    if ( !message.popObjectNoAlloc( clientDesc ) ) {
        return true;
    }
    edNetAddress client;
    if ( !edNetReplayStream::ParseNetClient( clientDesc, client ) ) {
        return true;
    }

    uint8_t sessionBuffer[edNetSessionFreeRide::kMaxExtraSize];
    edStore session;
    session.bindExternalBuffer( sessionBuffer, sizeof( sessionBuffer ) );
    currentSession.write( session );

    edStore invite;
    invite.updateCRC( edNetRPC::EP2PInvite() );
    invite.writeInteger( int32_t( gameID ) );
    invite.writeByte( gpCP2PGameService->findFreeSlot() != -1 ? 1u : 0u );
    invite.writeObject( session );
    gpCP2PGameService->getActionClient().callActionUnreliable( client, invite );
    return true;
}

bool CP2PFreeRideMgr::readSessionGameID( const edNetAddress &sender,
                                         const int32_t senderIndex,
                                         const char *pRequestName,
                                         edStore &message ) {
    // FUN_008631d0
    if ( senderIndex == -1 ) {
        return false;
    }
    const uint32_t messageGameID = message.readUInteger();
    if ( messageGameID != gpCP2PGameService->getGameID() ) {
        OTDU_LOG_DEBUG( "at %.3f [%s,client %d] req:%s  "
                        "Inconsistency between packet infos & "
                        "edNetClient(packet says gameID %u but %u)\n",
                        CP2PGameService::GetTimeMs() / 1000.0,
                        sender.toString().c_str(), senderIndex, pRequestName,
                        messageGameID, gpCP2PGameService->getGameID() );
        return false;
    }
    return true;
}

bool CP2PFreeRideMgr::onLockStateWith( const edNetAddress &sender,
                                       const int32_t senderIndex,
                                       edStore &message ) {
    // FUN_008631d0
    if ( !readSessionGameID( sender, senderIndex, "CRC_R_LOCK_STATE_WITH",
                             message ) ) {
        return false;
    }
    const int32_t index = message.readByte();
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( index );
    if ( pPlayer == nullptr || !pPlayer->isActive() ) {
        return false;
    }
    const bool bLocked = message.readByte() != 0;
    gpCP2PGameService->getPlayer( senderIndex )
        ->setLockedWith( index, bLocked );
    pPlayer->setLockedWith( senderIndex, bLocked );
    return true;
}

bool CP2PFreeRideMgr::onElectConfirmMessage( const int32_t senderIndex,
                                             edStore &message ) {
    // FUN_008631d0
    if ( senderIndex == -1 ) {
        return false;
    }
    const int32_t index = message.readByte();
    if ( index != senderIndex ) {
        OTDU_LOG_DEBUG( "[client %d] req:CRC_E_FREERIDE_ELECT_CONFIRM  "
                        "Inconsistency between packet infos & "
                        "edNetClient(packet says %d)\n",
                        senderIndex, index );
        return false;
    }
    onElectConfirm( index, message.readByte() );
    return true;
}

bool CP2PFreeRideMgr::onCreateFromThisSessionMessage(
    const edNetAddress &sender, const int32_t senderIndex, edStore &message ) {
    // FUN_008631d0
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        return false;
    }
    const uint32_t userID = message.readUInteger();
    const uint32_t messageGameID = message.readUInteger();
    message.readBufferNoAlloc( currentSession.Keys,
                               edNetSessionFreeRide::kKeysSize );
    gpCP2PGameService->setHostAddress( sender );
    if ( userID != pLocal->getUserID() ) {
        OTDU_LOG_DEBUG( "[%s,client %d] "
                        "req:CRC_E_FREERIDE_ELECT_CREATEFROMTHISSESSION  "
                        "Inconsistency between userIDs (packet says %u , local "
                        "is %u)\n",
                        sender.toString().c_str(), senderIndex, userID,
                        pLocal->getUserID() );
        return false;
    }

    std::array<uint32_t, kMaxElectUserIDs> userIDs = {};
    int32_t numUserIDs = 0;
    while ( message.isWithinBounds() && numUserIDs < kMaxElectUserIDs ) {
        userIDs[numUserIDs++] = message.readUInteger();
    }
    onSetupElectResultCreateFromThisSession( senderIndex, messageGameID,
                                             userIDs.data(), numUserIDs );
    return true;
}

bool CP2PFreeRideMgr::onAskLockStateWith( const int32_t senderIndex,
                                          edStore &message ) {
    // FUN_008631d0
    message.readByte();
    if ( gpMngInGameMenu == nullptr ) {
        return false;
    }
    return gpMngInGameMenu->onAskLockStateWith( senderIndex );
}

bool CP2PFreeRideMgr::onAnswerLockStateWith( const int32_t senderIndex,
                                             edStore &message ) {
    // FUN_008631d0
    const bool bAccepted = message.readByte() != 0;
    if ( bAccepted ) {
        P2PPlayer *pSender = gpCP2PGameService->getPlayer( senderIndex );
        if ( pSender != nullptr ) {
            pushGroupUserID( pSender->getUserID() );
        }
    }

    if ( gpMngInGameMenu != nullptr ) {
        gpMngInGameMenu->onAnswerLockStateWith( senderIndex,
                                                bAccepted ? 1 : 0 );
    }
    return true;
}

bool CP2PFreeRideMgr::onAskIsolate( const int32_t senderIndex,
                                    edStore &message ) {
    // FUN_008631d0
    if ( gpMngInGameMenu == nullptr ) {
        return false;
    }
    gpMngInGameMenu->onAskIsolate( senderIndex );
    return true;
}

bool CP2PFreeRideMgr::onAnswerIsolate( const int32_t senderIndex,
                                       edStore &message ) {
    // FUN_008631d0
    const bool bAccepted = message.readByte() != 0;
    if ( gpMngInGameMenu == nullptr ) {
        return false;
    }
    gpMngInGameMenu->onAnswerIsolate( senderIndex, bAccepted );
    return true;
}

bool CP2PFreeRideMgr::onIsolateOrder( const int32_t senderIndex,
                                      edStore &message ) {
    // FUN_008631d0
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        return false;
    }
    pLocal->setState( P2PPlayer::S_KeptBySplit );
    while ( message.isWithinBounds() ) {
        const uint32_t userID = message.readUInteger();
        for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
            P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
            if ( pPlayer->isActive() && pPlayer->getUserID() == userID ) {
                pPlayer->setState( P2PPlayer::S_KeptBySplit );
            }
        }
    }
    if ( gpMngInGameMenu == nullptr ) {
        return false;
    }
    enterIsolatedSession();
    return true;
}

void CP2PFreeRideMgr::pushGroupUserID( const uint32_t userID ) {
    // FUN_004183e0
    uint32_t *pUserIDs = extraInfos.GroupUserIDs;
    for ( uint32_t i = edNetCreateOrJoinExtraInfos::kNumGroupUserIDs - 1u;
          i > 0u; i-- ) {
        pUserIDs[i] = pUserIDs[i - 1];
    }
    pUserIDs[0] = userID;
}

static bool IsSessionPlayer( const int32_t index ) {
    return index >= 0 && index < CP2PGameService::kMaxPlayers;
}

bool CP2PFreeRideMgr::sendAskLockStateWith( const int32_t index ) {
    // FUN_008612d0
    if ( gpCP2PGameService->getLocalPlayer() == nullptr ||
         !IsSessionPlayer( index ) ) {
        return false;
    }
    OTDU_LOG_DEBUG( "at %.3f in CP2PFreeRideMgr::SendAskLockStateWith player "
                    "%d %s\n",
                    CP2PGameService::GetTimeMs() / 1000.0, index,
                    gpCP2PGameService->getPlayer( index )->getName() );
    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::RAskLockStateWith() );
    message.writeInteger( int32_t( gpCP2PGameService->getGameID() ) );
    message.writeByte( uint8_t( index ) );
    return gpCP2PGameService->sendActionToPlayer(
        index, message, CP2PGameService::kSessionEventIntervalMs,
        CP2PGameService::kSessionEventRetries );
}

bool CP2PFreeRideMgr::sendAnswerLockStateWith( const int32_t index,
                                               const bool bAnswer ) {
    // FUN_00861140
    if ( !IsSessionPlayer( index ) ) {
        return false;
    }
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( index );
    OTDU_LOG_DEBUG( "at %.3f in CP2PFreeRideMgr::SendAnswerLockStateWith "
                    "player %d %s answer %s\n",
                    CP2PGameService::GetTimeMs() / 1000.0, index,
                    pPlayer->getName(), bAnswer ? "true" : "false" );
    if ( gpCP2PGameService->getLocalPlayer() == nullptr ) {
        return false;
    }
    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::AAskLockStateWith() );
    message.writeInteger( int32_t( gpCP2PGameService->getGameID() ) );
    message.writeByte( uint8_t( bAnswer ) );
    if ( bAnswer ) {
        pushGroupUserID( pPlayer->getUserID() );
    }
    return gpCP2PGameService->sendActionToPlayer(
        index, message, edNetActionClient::DefaultIntervalMs,
        edNetActionClient::DefaultRetries );
}

bool CP2PFreeRideMgr::sendLockStateWith( const int32_t index ) {
    // FUN_008614f0
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        return false;
    }
    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::RLockStateWith() );
    message.writeInteger( int32_t( gpCP2PGameService->getGameID() ) );
    message.writeByte( uint8_t( index ) );
    message.writeByte( uint8_t( pLocal->isLockedWith( index ) ) );
    return gpCP2PGameService->sendActionToOthers(
               message, -1, edNetActionClient::DefaultIntervalMs,
               edNetActionClient::DefaultRetries ) >= 0;
}

int32_t CP2PFreeRideMgr::sendAskIsolate() {
    // FUN_008613d0
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        return -1;
    }
    OTDU_LOG_DEBUG( "at %.3f in CP2PFreeRideMgr::SendAskIsolate player %d "
                    "%s\n",
                    CP2PGameService::GetTimeMs() / 1000.0,
                    gpCP2PGameService->getLocalPlayerIndex(),
                    pLocal->getName() );
    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::RAskIsolate() );
    message.writeInteger( int32_t( gpCP2PGameService->getGameID() ) );
    return gpCP2PGameService->sendActionToLockedPlayers( message );
}

bool CP2PFreeRideMgr::sendAnswerIsolate( const int32_t index,
                                         const bool bAnswer ) {
    // FUN_00860fe0
    if ( !IsSessionPlayer( index ) ) {
        return false;
    }
    OTDU_LOG_DEBUG( "at %.3f in CP2PFreeRideMgr::SendAnswerIsolate player %d "
                    "%s answer %s\n",
                    CP2PGameService::GetTimeMs() / 1000.0, index,
                    gpCP2PGameService->getPlayer( index )->getName(),
                    bAnswer ? "true" : "false" );
    if ( gpCP2PGameService->getLocalPlayer() == nullptr ) {
        return false;
    }
    uint8_t buffer[0x20];
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.updateCRC( edNetRPC::AAskIsolate() );
    message.writeInteger( int32_t( gpCP2PGameService->getGameID() ) );
    message.writeByte( uint8_t( bAnswer ) );
    return gpCP2PGameService->sendActionToPlayer(
        index, message, edNetActionClient::DefaultIntervalMs,
        edNetActionClient::DefaultRetries );
}

bool CP2PFreeRideMgr::sendIsolateOrder( const bool *pbAccepted ) {
    // FUN_00860e60
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        if ( !pbAccepted[i] ||
             !gpCP2PGameService->getPlayer( i )->isActive() ) {
            continue;
        }

        uint8_t buffer[12 + 4 * CP2PGameService::kMaxPlayers + 0x10];
        edStore message;
        message.bindExternalBuffer( buffer, sizeof( buffer ) );
        message.updateCRC( edNetRPC::RIsolateOrder() );
        message.writeInteger( int32_t( gpCP2PGameService->getGameID() ) );
        message.writeInteger(
            int32_t( pLocal != nullptr ? pLocal->getUserID() : 0u ) );
        for ( int32_t j = 0; j < CP2PGameService::kMaxPlayers; j++ ) {
            if ( pbAccepted[j] ) {
                message.writeInteger(
                    int32_t( gpCP2PGameService->getPlayer( j )->getUserID() ) );
            }
        }
        if ( !gpCP2PGameService->sendActionToPlayer(
                 i, message, edNetActionClient::DefaultIntervalMs,
                 edNetActionClient::DefaultRetries ) ) {
            return false;
        }
    }
    return true;
}

void CP2PFreeRideMgr::enterIsolatedSession() {
    // FUN_006b6900
    gpCP2PGameService->bIsolated = true;
    gpCP2PGameService->changeSessionMode(
        CP2PGameService::SM_FromIsolateListKeepCarstate );
    bEnabled = false;
    currentGameID = 0u;
    setFreeRideState( FRS_Scanning );
    scanStartTick = 0u;
}

void CP2PFreeRideMgr::leaveIsolatedSession() {
    // FUN_006b8750 (inlined)
    if ( gpCP2PGameService->getLocalPlayer() == nullptr ||
         !gpCP2PGameService->isSessionIsolated() ) {
        return;
    }
    if ( gpCP2PGameService->getSessionPlayerCount() > 1 ) {
        gpCP2PGameService->sendLeavingPlayer();
    }
    gpCP2PGameService->bIsolated = false;
    if ( gpPlayerData->getOnlineOp( 0 ) ) {
        activate();
    }
}
