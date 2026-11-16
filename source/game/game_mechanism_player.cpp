#include "shared.h"
#include "game_mechanism_player.h"
#include "game/freeride/mng_fr_meeting_ic.h"
#include "player_data/driver.h"
#include "online/net/ed_net_ranking.h"

#include "game/scenaric/entity/entity_extra_challenge.h"

#include "game/freeride/gm_freeride.h"
#include "game/scenaric/entity/base_entity.h"
#include "game/scenaric/entity/entity_factory.h"
#include "game/scenaric/entity/entity_spot_mesh.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/local_player.h"
#include "game/scenaric/spots.h"
#include "game/vehicle/car_state.h"
#include "game/vehicle/vehicle_base.h"
#include "ai/gs_ai.h"
#include "core/time.h"
#include "gs_timer.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "render/camera/gs_camera.h"
#include "world/gs_world.h"
#include "world/mng_world.h"
#include "game/scenaric/entity/entity_driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_garage.h"
#include "config/gs_config.h"
#include "flash/implementation/flash_player.h"
#include "flash/implementation/flash_sprite.h"
#include "game/mng_gps.h"
#include "game/mng_hud.h"
#include "game/mng_ingame_menu.h"
#include "online/gs_online.h"
#include "online/p2p_game_service.h"
#include "online/net/ed_net_rpc.h"
#include "tdu_instance.h"

// DAT_00f97070
static const char *gpSpotDisplayTypeNames[PlayerGameMech::SDT_Count] = {
    "solo",
    "multi",
    "club",
    "GMT_Error",
};

// DAT_00f97080
static const char *gpSpotDisplayNames[PlayerGameMech::SDN_Count] = {
    "timeAttack", "speed",     "driving", "race",        "bikeDealer",
    "carDealer",  "carRental", "carWash", "estates",     "goodies",
    "tuning",     "home",      "forsale", "club",        "driveIn",
    "carPaint",   "sgirl",     "hiker",   "transporter", "convoy",
    "carPaint_d",
};

const char *GetSpotDisplayTypeName( const int32_t index ) {
    return gpSpotDisplayTypeNames[index];
}

const char *GetSpotDisplayName( const int32_t index ) {
    return gpSpotDisplayNames[index];
}

int32_t GetSpotChallengeKind( const SpotMap *pSpot ) {
    // FUN_007d69b0
    if ( pSpot == nullptr || pSpot->Type != ST_Challenge ) {
        return -1;
    }

    const int32_t kind = pSpot->SubType >> 4;
    return kind == 0xf ? -1 : kind;
}

int32_t GetSpotGameModeID( const SpotMap *pSpot ) {
    // FUN_007d6980
    if ( pSpot == nullptr ) {
        return 0xc0c3;
    }

    if ( pSpot->Type == 6 ) {
        return 0xc0c0;
    }
    if ( pSpot->Type == ST_Challenge ) {
        return 0xc0c0 + ( pSpot->SubType & 0xf );
    }
    return 0xc0c3;
}

void GetSpotDisplayIndices( const SpotMap *pSpot,
                            int32_t *pOutTypeIndex,
                            int32_t *pOutNameIndex ) {
    // FUN_007d7760
    *pOutTypeIndex = PlayerGameMech::SDT_Solo;
    *pOutNameIndex = -1;

    if ( pSpot == nullptr ) {
        return;
    }

    switch ( pSpot->Type ) {
    case ST_House: {
        bool bOwned = false;
        if ( gpPlayerData != nullptr &&
             gpPlayerData->getLoadedSave() != nullptr ) {
            Garage *pGarage = gpPlayerData->getLoadedSave()->getGarage();
            bOwned =
                pGarage != nullptr && pGarage->isHouseOwned( pSpot->Hashcode );
        }
        *pOutNameIndex =
            bOwned ? PlayerGameMech::SDN_Home : PlayerGameMech::SDN_ForSale;
    } break;
    case 1:
        *pOutNameIndex = PlayerGameMech::SDN_CarDealer;
        break;
    case 3:
        *pOutNameIndex = PlayerGameMech::SDN_Goodies;
        break;
    case 4:
        *pOutNameIndex = PlayerGameMech::SDN_Tuning;
        break;
    case 5:
        *pOutNameIndex = PlayerGameMech::SDN_Club;
        break;
    case 6:
        *pOutNameIndex = PlayerGameMech::SDN_DriveIn;
        break;
    case ST_Challenge: {
        const int32_t kind = GetSpotChallengeKind( pSpot );
        if ( kind == 1 ) {
            *pOutNameIndex = PlayerGameMech::SDN_Speed;
        } else if ( kind == 3 ) {
            *pOutNameIndex = PlayerGameMech::SDN_Race;
        } else {
            *pOutNameIndex = PlayerGameMech::SDN_TimeAttack;
        }

        const int32_t gameModeID = GetSpotGameModeID( pSpot );
        if ( gameModeID == 0xc0c1 ) {
            *pOutTypeIndex = PlayerGameMech::SDT_Multi;
        } else if ( gameModeID == 0xc0c2 ) {
            *pOutTypeIndex = PlayerGameMech::SDT_Club;
        } else {
            *pOutTypeIndex = PlayerGameMech::SDT_Solo;
        }
    } break;
    case ST_Unknown8:
        switch ( pSpot->SubType ) {
        case 0:
            *pOutNameIndex = PlayerGameMech::SDN_CarWash;
            break;
        case 1:
            *pOutNameIndex = PlayerGameMech::SDN_CarPaint;
            break;
        case 2:
        case 3:
            *pOutNameIndex = PlayerGameMech::SDN_CarRental;
            break;
        case 4:
            *pOutNameIndex = PlayerGameMech::SDN_Estates;
            break;
        case 9:
            *pOutNameIndex = PlayerGameMech::SDN_CarPaintDeluxe;
            break;
        }
        break;
    default:
        *pOutNameIndex = PlayerGameMech::SDN_BikeDealer;
        break;
    }
}

void GetExtraChallengeDisplayIndices( const Entity *pEntity,
                                      int32_t *pOutTypeIndex,
                                      int32_t *pOutNameIndex ) {
    // FUN_007dc930
    *pOutTypeIndex = PlayerGameMech::SDT_Solo;
    *pOutNameIndex = -1;

    if ( pEntity == nullptr ) {
        return;
    }

    switch ( pEntity->getType() ) {
    case eEntityType::ET_SHOG:
        *pOutNameIndex = PlayerGameMech::SDN_ShoppingGirl;
        break;
    case eEntityType::ET_CVOY:
        *pOutNameIndex = PlayerGameMech::SDN_Convoy;
        break;
    case eEntityType::ET_HIHI:
        *pOutNameIndex = PlayerGameMech::SDN_Hiker;
        break;
    case eEntityType::ET_TRAN:
        *pOutNameIndex = PlayerGameMech::SDN_Transporter;
        break;
    default:
        break;
    }
}

static constexpr float kLogginInRetryDelay = 5.0f; // DAT_00f41750

PlayerGameMech::PlayerGameMech()
    : GameMechanism( 4, 0xc0c3 ),
      currentActivityHashcode( 0ull ),
      pCurrentSpot( nullptr ),
      pCurrentSpotEntity( nullptr ),
      spotDisplayTypeIndex( -1 ),
      spotDisplayNameIndex( -1 ),
      pCurrentExtraChallenge( nullptr ),
      spawnFrame( Matrix4x4f_t::Identity() ),
      loadingMapStartTime( 0.0f ),
      botsReenableCountdown( -1 ),
      bReconnectRequested( false ),
      bOnlineSession( false ),
      retryTime( 0.0f ),
      bICERankRequested( false ) {
    // FUN_00737730
    OTDU_UNIMPLEMENTED; // TODO: GameLogic
    gpCP2PGameService->setSessionListener( this );
}

PlayerGameMech::~PlayerGameMech() {
    // OpenTDU: never leave a dangling listener when terminate() was skipped
    if ( gpCP2PGameService != nullptr &&
         gpCP2PGameService->getSessionListener() == this ) {
        gpCP2PGameService->setSessionListener( nullptr );
    }
}

void PlayerGameMech::onPlayerJoined( const int32_t playerIndex ) {
    // FUN_00737850
    if ( gpMngGPS != nullptr ) {
        const int32_t numPlayers = gpCP2PGameService->getSessionPlayerCount();
        FlashPlayer *pHudPlayer = gpMngHud->getHudPlayer();
        if ( pHudPlayer != nullptr ) {
            gpMngGPS->setCachedSessionPlayerCount( numPlayers );
            pHudPlayer->setVariableValue( "/:nb_FRplayers", numPlayers );
            FlashClip clip;
            if ( pHudPlayer->getClipPlayer(
                     "/HUD/minimap/gps_track/nb_players/in_out", &clip ) ) {
                clip.goToLabelAndPlay( "in", false );
            }
        }
    }
    if ( gpCP2PGameService->getLocalPlayerIndex() == playerIndex ) {
        return;
    }

    gpAI->onRemotePlayerJoined();
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( playerIndex );
    CarState *pCar = ( pPlayer != nullptr ) ? pPlayer->getCarState() : nullptr;
    PhysicsVehicle *pPhysics =
        ( pCar != nullptr ) ? pCar->getPhysicsVehicle() : nullptr;
    if ( pPhysics != nullptr ) {
        PhysicsLock lock;
        pPhysics->setPostponedPause( 1 );
    }
    if ( gpMngInGameMenu != nullptr &&
         gpMngInGameMenu->getOpenedMenu() == IGM_Players ) {
        gpMngInGameMenu->close();
    }
}

void PlayerGameMech::onPlayerRemoving( const int32_t ) {
    // FUN_00737800
    if ( gpMngInGameMenu != nullptr &&
         gpMngInGameMenu->getOpenedMenu() == IGM_Players ) {
        gpMngInGameMenu->close();
    }
    if ( gpMngGPS != nullptr &&
         gpCP2PGameService->getGameState() != CP2PGameService::GS_None ) {
        gpMngGPS->onPlayerLeft( gpCP2PGameService->getSessionPlayerCount() - 1,
                                -1 );
    }
}

void PlayerGameMech::onPlayerRemoved( const int32_t ) {
    // FUN_00737530
}

void PlayerGameMech::onSessionCreateOrJoin( const int32_t kind ) {
    // FUN_00737670
    switch ( kind ) {
    case 0:
        stateChange( MS_FR_LogginIn_Retrying );
        return;
    case 1:
    case 2: {
        FlashPlayer *pHudPlayer = gpMngHud->getHudPlayer();
        if ( pHudPlayer == nullptr ) {
            return;
        }
        pHudPlayer->showFrame( "connected", "/HUD/minimap/gps", true );
        pHudPlayer = gpMngHud->getHudPlayer();
        if ( pHudPlayer != nullptr ) {
            pHudPlayer->spriteExists( "/HUD/minimap/gps" );
        }
        if ( kind == 2 ) {
            retryTime = gpTimer->GameTotalTime + kLogginInRetryDelay;
        }
        return;
    }
    default:
        return;
    }
}

static bool IsICEMeetingMessage( const uint16_t crc ) {
    return crc == edNetRPC::ChallengeRefused() ||
           crc == edNetRPC::IChallengeYou();
}

static const char *GetP2PPlayerName( const int32_t index ) {
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( index );
    return ( pPlayer != nullptr ) ? pPlayer->getName() : "";
}

bool PlayerGameMech::onGameModeAction( const int32_t senderIndex,
                                       edStore &message,
                                       edStore & /*reply*/ ) {
    // FUN_00737bf0
    if ( gpMngFRMeetingIC == nullptr ) {
        return false;
    }
    const uint16_t crc = message.getStreamCRC();
    if ( !IsICEMeetingMessage( crc ) ) {
        return false;
    }
    const bool bResult =
        gpMngFRMeetingIC->onScenaricMessage( senderIndex, crc, message );
    OTDU_LOG_DEBUG(
        "INSTANTCHALLENGE : %s answer: 0x%04X (%d)\n",
        GetP2PPlayerName( gpCP2PGameService->getLocalPlayerIndex() ), crc,
        int32_t( bResult ) );
    return true;
}

void PlayerGameMech::onActionAnswer( const int32_t senderIndex,
                                     const uint16_t requestCRC,
                                     const bool bAcked,
                                     edStore *pReply ) {
    // FUN_00737af0
    if ( senderIndex != -1 ) {
        OTDU_LOG_DEBUG(
            "INSTANTCHALLENGE : %s RECEIVED ANSWER 0x%04X from %s\n",
            GetP2PPlayerName( gpCP2PGameService->getLocalPlayerIndex() ),
            requestCRC, GetP2PPlayerName( senderIndex ) );
    }
    if ( bAcked && senderIndex != -1 ) {
        // Nobody writes an IC reply (FUN_00737bf0 leaves it empty), so this
        // branch never finds a message in retail either.
        if ( pReply != nullptr && gpMngFRMeetingIC != nullptr &&
             IsICEMeetingMessage( pReply->getStreamCRC() ) ) {
            gpMngFRMeetingIC->onScenaricMessage(
                senderIndex, pReply->getStreamCRC(), *pReply );
        }
        return;
    }
    if ( IsICEMeetingMessage( requestCRC ) && gpMngFRMeetingIC != nullptr ) {
        gpMngFRMeetingIC->setState( ICState_None );
    }
}

void PlayerGameMech::onSessionLost( const uint32_t, const int32_t ) {
    // FUN_00737550
    stateChange( MS_FR_LogginIn_Retrying );
}

void PlayerGameMech::onPlayerState( const int32_t ) {
    // FUN_00737540
}

void PlayerGameMech::onBecameGameMaster() {
    // FUN_0063f2b0
}

void PlayerGameMech::clearCurrentActivity() {
    // FUN_00738220 (inlined)
    spotDisplayTypeIndex = -1;
    spotDisplayNameIndex = -1;
    pCurrentExtraChallenge = nullptr;
    pCurrentSpot = nullptr;
}

bool PlayerGameMech::onMessage( Entity *pSender,
                                const int32_t eventCode,
                                void *pParam ) {
    // FUN_00738220
    switch ( eventCode ) {
    case ME_CheckpointPassed:
        return true;

    case ME_SpotEntered: {
        if ( pSender == nullptr ) {
            return true;
        }

        SpotMap *pSpot =
            static_cast<EntitySpotMesh *>( pSender )->getSpotWorld();
        if ( pSpot == nullptr ) {
            return true;
        }

        if ( currentActivityHashcode != pSpot->Hashcode ||
             spotDisplayNameIndex == -1 ) {
            currentActivityHashcode = pSpot->Hashcode;
            pCurrentSpotEntity = pSender;

            GetSpotDisplayIndices( pSpot, &spotDisplayTypeIndex,
                                   &spotDisplayNameIndex );

            pCurrentSpot = pSpot;
            pCurrentExtraChallenge = nullptr;
        }
        return true;
    }

    case ME_ExtraChallengeEntered: {
        CarState *pLocalCar = ( gpScenaric != nullptr )
                                  ? gpScenaric->getLocalPlayer().getCarState()
                                  : nullptr;
        if ( pLocalCar == nullptr || pLocalCar->getPoliceState().isChased() ||
             pLocalCar->getPoliceState().isArrested() ) {
            return true;
        }

        const uint64_t challengeKey =
            static_cast<uint64_t>( reinterpret_cast<uintptr_t>( pSender ) );
        if ( currentActivityHashcode != challengeKey ||
             spotDisplayNameIndex == -1 ) {
            currentActivityHashcode = challengeKey;

            GetExtraChallengeDisplayIndices( pSender, &spotDisplayTypeIndex,
                                             &spotDisplayNameIndex );

            pCurrentExtraChallenge = pSender;
            pCurrentSpot = nullptr;
        }
        return true;
    }

    case ME_SpotLeft:
    case ME_SpotUnloaded:
        clearCurrentActivity();
        return true;

    default:
        return GameMechanism::onMessage( pSender, eventCode, pParam );
    }
}

static constexpr int32_t kBotsReenableDelay = 210;

void ActivateFreeRideOnline() {
    // FUN_00737ca0
    if ( !gpPlayerData->getOnlineOp( 0 ) ) {
        return;
    }
    gpCP2PGameService->setCorrectionMode(
        gNetworkTimings[gActiveNetworkTimings].CorrectionActive );
    gpCP2PGameService->FreeRideMgr.activate();

    FlashPlayer *pHudPlayer =
        ( gpMngHud != nullptr ) ? gpMngHud->getHudPlayer() : nullptr;
    if ( gpMngGPS == nullptr || pHudPlayer == nullptr ) {
        return;
    }
    gpMngGPS->setCachedSessionPlayerCount( 1 );
    pHudPlayer->setVariableValue( "/:nb_FRplayers", 1 );
    FlashClip clip;
    if ( pHudPlayer->getClipPlayer( "/HUD/minimap/gps_track/nb_players/in_out",
                                    &clip ) ) {
        clip.goToLabelAndPlay( "in", false );
    }
}

static void ShowFreeRideConnectHud() {
    // FUN_00737630
    FlashPlayer *pHudPlayer = gpMngHud->getHudPlayer();
    if ( gpCP2PGameService->FreeRideMgr.getFreeRideState() ==
             CP2PFreeRideMgr::FRS_InitialQuery &&
         pHudPlayer != nullptr ) {
        pHudPlayer->showFrame( "connect", "/HUD/minimap/gps", true );
    }
}

bool PlayerGameMech::stateProcess( const int32_t state,
                                   const float deltaTime,
                                   const eStateProcess process ) {
    // FUN_00737d50
    if ( pComponents[CS_Player] != nullptr ) {
        pComponents[CS_Player]->onMechStateProcess( state, deltaTime, process );
    }

    if ( !gpPlayerData->isOnline() || !gpPlayerData->getOnlineOp( 0 ) ) {
        if ( botsReenableCountdown >= 0 ) {
            if ( botsReenableCountdown == 0 ) {
                gpAI->setDisableBots( false );
            } else {
                botsReenableCountdown--;
            }
        }
    }

    switch ( state ) {
    case MS_FR_LoadingMap:
        return processLoadingMap( process );
    case MS_FR_Playing:
        return processPlaying( process );
    case MS_FR_LogginIn:
        if ( process == SP_Init ) {
            ActivateFreeRideOnline();
            return true;
        }
        if ( process == SP_Update ) {
            ShowFreeRideConnectHud();
            return true;
        }
        return false;
    case MS_FR_LogginIn_Retrying:
        if ( process == SP_Init ) {
            retryTime = gpTimer->GameTotalTime + kLogginInRetryDelay;
            return true;
        }
        if ( process == SP_Update ) {
            ShowFreeRideConnectHud();
            if ( retryTime < gpTimer->GameTotalTime ) {
                OTDU_LOG_DEBUG( "MS_FR_LogginIn_Retrying ...retrying\n" );
                gpCP2PGameService->setGameState( CP2PGameService::GS_Ready );
                stateChange( MS_FR_LogginIn );
                bOnlineSession = true;
            }
            return true;
        }
        return false;
    default:
        return false;
    }
}

bool PlayerGameMech::processLoadingMap( const eStateProcess process ) {
    // FUN_00737d50 (inlined)
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    PhysicsVehicle *pPhysicsVehicle =
        ( pLocalCar != nullptr ) ? pLocalCar->getPhysicsVehicle() : nullptr;

    switch ( process ) {
    case SP_Init: {
        loadingMapStartTime = GetTimeSeconds();
        if ( pPhysicsVehicle != nullptr ) {
            PhysicsLock physLock;
            pPhysicsVehicle->setPostponedPause( 1 );
        }

        Eigen::Vector4f streamingPosition = spawnFrame.row( 3 ).transpose();
        gpWorld->setStreamingPosition( &streamingPosition );
        gpMngWorld->setDisableStreamingOnCar( true );
        return false;
    }
    case SP_Update: {
        const Eigen::Vector4f spawnPosition = spawnFrame.row( 3 ).transpose();
        if ( !gpWorld->isStreamedAround( &spawnPosition, true, true ) ||
             pLocalCar == nullptr ) {
            return true;
        }

        pLocalCar->resetBackOnTrack();
        if ( pPhysicsVehicle == nullptr || !pPhysicsVehicle->isSimulated() ) {
            return true;
        }

        pPhysicsVehicle->resetToTransform( spawnFrame, true );
        if ( pPhysicsVehicle->isPaused() ) {
            PhysicsLock physLock;
            pPhysicsVehicle->setPostponedPause( 2 );
        }

        if ( pPhysicsVehicle->isKeyframed() ) {
            // FUN_0082e370
            PhysicsLock physLock;
            pPhysicsVehicle->setKeyframed( false, false );
        }

        gpMngWorld->setDisableStreamingOnCar( false );
        stateChange( MS_FR_Playing );
        return true;
    }
    case SP_Term:
        if ( pLocalCar != nullptr &&
             pLocalCar->getVehicleInstance() != nullptr ) {
            pLocalCar->getVehicleInstance()->setShouldDraw( true );
            EntityDriver *pDriver = pLocalCar->getDriver();
            if ( pDriver != nullptr ) {
                pDriver->addInstanceReference();
            }
        }
        return true;
    }
    return false;
}

bool PlayerGameMech::processPlaying( const eStateProcess process ) {
    // FUN_00737d50 (inlined)
    switch ( process ) {
    case SP_Init:
        botsReenableCountdown = kBotsReenableDelay;
        bICERankRequested = false;
        gpCP2PGameService->setLocalICERank( 0ull );
        {
            edNetRanking::GlobalUsersRequest request;
            request.Type = edNetRanking::GT_InstantChallenge;
            request.UserIDs.push_back(
                gpPlayerData->getLoadedSave()->getDriver()->ID );
            if ( gpOnline->getServices().sendRankingReadGlobalByUsers(
                     gpOnline->getICERatingResult(), request ) ) {
                bICERankRequested = true;
            }
        }
        return true;
    case SP_Update: {
        if ( bICERankRequested ) {
            const RankingGlobalResult &result = gpOnline->getICERatingResult();
            if ( result.isFailed() ) {
                bICERankRequested = false;
                gpCP2PGameService->setLocalICERank( 0ull );
            }
            if ( result.isSuccess() ) {
                bICERankRequested = false;
                if ( !result.getReply().Rows.empty() ) {
                    gpCP2PGameService->setLocalICERank( uint64_t(
                        uint32_t( result.getReply().Rows[0].Rank ) ) );
                }
            }
        }
        bool bWantSession = bReconnectRequested;
        bReconnectRequested = false;
        if ( gpPlayerData->isOnline() && gpConfig->bAutoConnectFreeride &&
             !gpScenaric->isDemoModeActive() &&
             gpTestDriveInstance->getActiveGameMode() == GM_FreeRide &&
             gpActiveGM != nullptr &&
             static_cast<GMFreeride *>( gpActiveGM )->isIntroCineDone() ) {
            bWantSession = true;
        }
        if ( !bICERankRequested && bWantSession &&
             !gpScenaric->getIntroTutorial().isActive() ) {
            if ( gpCP2PGameService->getSessionMode() ==
                 CP2PGameService::SM_None ) {
                bOnlineSession = true;
                gpCP2PGameService->setSpectatedPlayerIndex( -1 );
                stateChange( MS_FR_LogginIn );
            } else {
                bOnlineSession = false;
                gpCP2PGameService->changeSessionMode(
                    CP2PGameService::SM_None );
            }
        }
        gpAI->setDisableCops( false );
        gpAI->setOnlineSession( bOnlineSession );
        return true;
    }
    default:
        return false;
    }
}

bool PlayerGameMech::terminate() {
    // FUN_00737970
    gpCamera->resetVehicleCameraSelection();
    EntityAvatar *pDriverAvatar =
        gpScenaric->getAvatarManager().getDriverAvatar();
    if ( pDriverAvatar != nullptr ) {
        pDriverAvatar->removeInstanceReference();
    }
    if ( gOnline.getSpectatorController().isActive() ) {
        gOnline.getSpectatorController().exit();
    }
    if ( bOnlineSession ) {
        gpCP2PGameService->FreeRideMgr.disable();
        if ( gpCP2PGameService->countPlayersInState( 8 ) > 0 ) {
            gpCP2PGameService->changeSessionMode(
                CP2PGameService::SM_FromIsolateListKeepCarstate );
        } else if ( gpCP2PGameService->getSessionMode() !=
                    CP2PGameService::SM_FromLobbyList ) {
            bOnlineSession = false;
            gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
        }
    }
    gpCP2PGameService->setSessionListener( nullptr );
    gpCamera->setMouseCam( true );
    return GameMechanism::terminate();
}

const char *PlayerGameMech::getDisplayTypeName() const {
    // FUN_0042c4e0
    if ( spotDisplayTypeIndex != -1 ) {
        return gpSpotDisplayTypeNames[spotDisplayTypeIndex];
    }
    return gpSpotDisplayTypeNames[0];
}

const char *PlayerGameMech::getDisplayName() const {
    // FUN_0042c4c0
    if ( spotDisplayNameIndex != -1 ) {
        return gpSpotDisplayNames[spotDisplayNameIndex];
    }
    return gpSpotDisplayNames[0];
}

bool PlayerGameMech::enterCurrentActivity() {
    // FUN_007381c0
    if ( pCurrentSpot != nullptr ) {
        if ( pOwner != nullptr && pOwner->getGameMechType() == 4 ) {
            static_cast<GMFreeride *>( pOwner )->enterSpot( pCurrentSpot );
        }
        return true;
    }

    if ( pCurrentExtraChallenge != nullptr ) {
        if ( pOwner != nullptr && pOwner->getGameMechType() == 4 ) {
            static_cast<GMFreeride *>( pOwner )->enterExtraChallenge(
                static_cast<EntityExtraChallenge *>( pCurrentExtraChallenge ) );
        }
        return true;
    }

    return false;
}
