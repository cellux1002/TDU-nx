#include "shared.h"
#include "mng_fr_meeting_ic.h"

#include "ai/ai_bot_manager.h"
#include "ai/ai_pool.h"
#include "ai/ai_vehicle.h"
#include "ai/gs_ai.h"
#include "database/gs_database.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/vehicle/car_desc.h"
#include "config/gs_config.h"
#include "flash/entities/flash_entity.h"
#include "flash/implementation/flash_player.h"
#include "flash/mng_flash.h"
#include "flash/modal_message_box.h"
#include "game/gm_scene.h"
#include "game/mng_hud.h"
#include "game/mng_ingame_menu.h"
#include "game/scenaric/local_player.h"
#include "game/vehicle/car_state.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "system/gs_pc_options.h"
#include "game/gm_base.h"
#include "core/ed_store.h"
#include "online/net/ed_net_rpc.h"
#include "online/p2p_game_service.h"
#include "online/gs_online.h"
#include "core/time.h"
#include "core/arg_parser.h"
#include "online/net/ed_net_config.h"

MngFRMeetingIC *gpMngFRMeetingIC = nullptr;

static constexpr float kICZoneHalfWidth = 10.0f;        // FLOAT_00f4166c
static constexpr float kICZoneLength = 70.0f;           // DAT_00f41a14
static constexpr float kICZoneNoCandidate = 1000000.0f; // DAT_00f03e70
static constexpr float kChallengeBoxTimeout = 20.0f;    // DAT_00f03ee0
static constexpr float kBlacklistTimeout = 30.0f;       // DAT_00f416e0
static constexpr float kBotAnswerDelay = 3.0f;          // DAT_00f416b4
static constexpr int32_t kMaxICEOpponents = 7;

static constexpr const char *kHudInstantPath = "/HUD/instant";
static constexpr const char *kHudInstantRelativePath = "HUD/instant";

static uint32_t GetTickCountMs() {
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

#ifdef OTDU_DEVBUILD
static float gDebugICChallengeDelay = -1.0f;
static float gDebugICChallengeTimer = 0.0f;
static bool gbDebugICAccept = false;

static bool ConsumeDebugICChallenge( const float deltaTime ) {
    if ( gDebugICChallengeDelay < 0.0f ||
         gpCP2PGameService->getSessionPlayerCount() < 2 ) {
        return false;
    }
    gDebugICChallengeTimer += deltaTime;
    if ( gDebugICChallengeTimer < gDebugICChallengeDelay ) {
        return false;
    }
    // Flash again every 2 s until a challenge goes out
    gDebugICChallengeTimer = gDebugICChallengeDelay - 2.0f;
    OTDU_LOG_ALWAYS( "INSTANTCHALLENGE : debug headlight flash\n" );
    return true;
}
#endif

static const char *StateToString( const eInstantChallengeState state ) {
    switch ( state ) {
    case ICState_None:
        return "none";
    case ICState_ChallengeBoxShown:
        return "ChallengeBoxShown";
    case ICState_GoingInIC:
        return "GoingInIC";
    default:
        return "??";
    }
}

static const char *GetLocalPlayerLogName() {
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex == -1 ) {
        return "[UNCONNECTED]";
    }
    P2PPlayer *pLocal = gpCP2PGameService->getPlayer( localIndex );
    return ( pLocal != nullptr ) ? pLocal->getName() : "not connected";
}

static bool IsOverWLAN() {
    // FUN_00897750
    return gpPlayerData->isOnline() && gpConfig->bAutoConnectFreeride &&
           !gpScenaric->isDemoModeActive() &&
           gpOnline->getServices().GameMaster.IP != 0u &&
           gpPlayerData->getOnlineOp( 0 );
}

static float
GetSquaredDistanceInICZone( const Matrix4x4f_t &localWorld,
                            const Eigen::Vector4f &opponentPosition ) {
    // FUN_00791a10
    const Eigen::Vector4f delta =
        opponentPosition - localWorld.row( 3 ).transpose();

    const float lateral = delta.dot( localWorld.row( 0 ).transpose() );
    const float forward = delta.dot( localWorld.row( 2 ).transpose() );

    if ( fabsf( lateral ) < kICZoneHalfWidth &&
         fabsf( forward ) < kICZoneLength && forward > 0.0f ) {
        return forward * forward + lateral * lateral;
    }

    return kICZoneNoCandidate;
}

MngFRMeetingIC::MngFRMeetingIC()
    : Manager(),
      bOpponentInICZone( false ),
      State( ICState_None ),
      pICEPlayers( gpScenaric->getICEChallengers() ),
      LocalPlayer(),
      bInitializing( false ),
      Stake( 0 ),
      bOverWLAN( true ),
      pFlashVariable( nullptr ),
      TimeoutBox( 0.0f ),
      BotWaitingTime( 0.0f ),
      pBlacklisted( nullptr ),
      TimeoutBlacklist( 0.0f ),
      bFlashCalled( false ) {
    // FUN_00792be0
    OTDU_ASSERT( gpScenaric != nullptr );
    LocalPlayer.reset();

    OTDU_ASSERT( gpMngFRMeetingIC == nullptr );
    gpMngFRMeetingIC = this;

    setState( ICState_None );
}

MngFRMeetingIC::~MngFRMeetingIC() {
    // FUN_00793750 (inlined)
    gpMngFRMeetingIC = nullptr;
}

bool MngFRMeetingIC::initialize( TestDriveGameInstance * ) {
    // FUN_00791840
    pFlashVariable = nullptr;
    return true;
}

void MngFRMeetingIC::tick( float deltaTime, float ) {
    // FUN_007926d0
    if ( TimeoutBlacklist > 0.0f ) {
        TimeoutBlacklist -= deltaTime;
        if ( TimeoutBlacklist <= 0.0f ) {
            TimeoutBlacklist = 0.0f;
            pBlacklisted = nullptr;
        }
    }

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar == nullptr ) {
        return;
    }

    if ( gpMngInGameMenu != nullptr &&
         gpMngInGameMenu->getState() == IGMS_Open ) {
        return;
    }

    if ( gpFlashMessageBox != nullptr &&
         ( gpFlashMessageBox->getNumOpenMsgBox() != 0 ||
           gpFlashMessageBox->getUnknownFlag() ) ) {
        return;
    }

    if ( gpActiveGMScene != nullptr && gpActiveGMScene->isPaused() ) {
        return;
    }

    if ( gpScenaric->getIntroTutorial().isActive() ) {
        return;
    }

    if ( !gpPlayerData->getOnlineOp( 1 ) ) {
        if ( State == ICState_ChallengeBoxShown ) {
            closeChallengeBox();
            State = ICState_None;
        }
        return;
    }

    if ( State != ICState_None ) {
        if ( State != ICState_ChallengeBoxShown ) {
            return;
        }

        if ( TimeoutBox <= 0.0f ) {
            return;
        }

#ifdef OTDU_DEVBUILD
        if ( gbDebugICAccept && bOverWLAN && !LocalPlayer.bAcceptedICE &&
             !LocalPlayer.bRefusedICE ) {
            OTDU_LOG_ALWAYS( "INSTANTCHALLENGE : debug accept\n" );
            FlashMessage accept( "inic" );
            onMessage( &accept );
        }
#endif

        TimeoutBox -= deltaTime;
        if ( TimeoutBox <= 0.0f && !bFlashCalled ) {
            TimeoutBox = 0.0f;
            bFlashCalled = true;
            closeChallengeBox();
            return;
        }

        if ( bOverWLAN ) {
            if ( IsOverWLAN() ) {
                return;
            }

            TimeoutBox = 0.0f;
            bFlashCalled = true;
            closeChallengeBox();
            State = ICState_None;
            return;
        }

        if ( IsOverWLAN() ) {
            TimeoutBox = 0.0f;
            bFlashCalled = true;
            closeChallengeBox();
            State = ICState_None;
            return;
        }

        // Let the bot "think" for a while before it accepts
        BotWaitingTime += deltaTime;
        if ( BotWaitingTime < kBotAnswerDelay ) {
            return;
        }

        ICEChallenger &bot = pICEPlayers[0];
        if ( bot.bAcceptedICE || bot.bRefusedICE ) {
            return;
        }

        bot.bAcceptedICE = true;
        bot.bRefusedICE = false;
        refreshChallengerFrames();
        return;
    }

    bool bFlashingLights = pLocalCar->getBody()->bFlashingLights;
#ifdef OTDU_DEVBUILD
    bFlashingLights |= ConsumeDebugICChallenge( deltaTime );
#endif
    if ( !bFlashingLights ) {
        return;
    }

    const Matrix4x4f_t localWorld = pLocalCar->getBody()->WorldMatrix;

    float bestDistance = kICZoneNoCandidate;
    P2PPlayer *pBestOpponent = nullptr;
    int32_t bestBotID = 0;

    bOverWLAN = IsOverWLAN();
    if ( bOverWLAN ) {
        P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
        if ( pLocal == nullptr || pLocal->getCarState() == nullptr ) {
            return;
        }
        const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
        for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
            if ( i == localIndex ) {
                continue;
            }
            P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
            if ( pPlayer == nullptr || pPlayer->getCarState() == nullptr ||
                 pPlayer == pBlacklisted ||
                 !pPlayer->getCar().isPhysicsEnabled() ||
                 pPlayer->isPaused() ) {
                continue;
            }
            const Eigen::Vector4f opponentPosition = pPlayer->getCarState()
                                                         ->getBody()
                                                         ->WorldMatrix.row( 3 )
                                                         .transpose();
            const float distance =
                GetSquaredDistanceInICZone( localWorld, opponentPosition );
            if ( distance < bestDistance ) {
                bestDistance = distance;
                pBestOpponent = pPlayer;
            }
        }
    } else {
        AiVehicleList &bots = gpAI->getAIPool()->getList(
            AiPool::AVL_FirstCategory +
            static_cast<int32_t>( eAiVehicleCategory::AVC_Bot ) );
        for ( AiVehicle *pBot : bots ) {
            if ( pBot == nullptr || pBot->getCarState() == nullptr ) {
                continue;
            }

            const float distance = GetSquaredDistanceInICZone(
                localWorld, pBot->getCarState()
                                ->getBody()
                                ->WorldMatrix.row( 3 )
                                .transpose() );
            if ( distance < bestDistance ) {
                BotWaitingTime = 0.0f;
                bestBotID = pBot->getDPC().BotID;
                bestDistance = distance;
            }
        }
    }

    if ( bestDistance == kICZoneNoCandidate ) {
        return;
    }

    bInitializing = true;

    const LocalPlayerData &localData = gpPlayerData->getLocalPlayerData();
    Stake = localData.bStakeEnabled ? int32_t( localData.StakeValue ) : 0;
    const uint32_t money =
        gpPlayerData->getLoadedSave()->getDriver()->getMoney();
    if ( money < uint32_t( Stake ) ) {
        Stake = int32_t( money );
    }

    if ( !bOverWLAN ) {
        Stake = std::min( GetBotMaxStake( bestBotID ), Stake );
        setBotChallenger( bestBotID );
    } else {
        fillChallengersFromLobby( pBestOpponent );
        gpScenaric->sendToICEChallengers( edNetRPC::IChallengeYou(), Stake );
#ifdef OTDU_DEVBUILD
        gDebugICChallengeDelay = -1.0f;
#endif
    }

    OTDU_LOG_DEBUG( "INSTANTCHALLENGE : %s: new State: %s\n",
                    GetLocalPlayerLogName(),
                    StateToString( ICState_ChallengeBoxShown ) );

    TimeoutBox = 0.0f;
    bFlashCalled = false;
    showChallengeBox();
    State = ICState_ChallengeBoxShown;

    LocalPlayer.bAcceptedICE = true;
    LocalPlayer.bRefusedICE = false;
    refreshChallengerFrames();
}

bool MngFRMeetingIC::onMessage( FlashMessage *pMessage ) {
    // FUN_00792040
    OTDU_ASSERT( pMessage );

    switch ( *pMessage ) {
    case FlashMessage( "inic" ): { // the local player accepted the challenge
        if ( bOverWLAN ) {
            OTDU_LOG_DEBUG( "INSTANTCHALLENGE : %s: Flash Received: inic\n",
                            GetLocalPlayerLogName() );
            gpScenaric->sendToICEChallengers( edNetRPC::IChallengeYou(), -1 );
        }

        LocalPlayer.bAcceptedICE = true;
        LocalPlayer.bRefusedICE = false;
        refreshChallengerFrames();
        return true;
    }

    case FlashMessage( "goic" ): { // everyone agreed, start the challenge
        gpScenaric->removeRefusedICEChallengers();
        const int32_t routeOwner = gpScenaric->pickICRouteOwner();

        if ( bOverWLAN ) {
            const uint32_t keepAliveDeadline =
                GetTickCountMs() +
                uint32_t( gNetConfig.getInt( "P2P_TIMEOUT" ) );
            if ( P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer() ) {
                pLocal->setState( P2PPlayer::S_KeptBySplit );
                pLocal->setLastReceiveTick( keepAliveDeadline );
            }
            for ( int32_t i = 0; i < kNumICEChallengers; i++ ) {
                P2PPlayer *pPlayer = gpCP2PGameService->getPlayer(
                    int32_t( pICEPlayers[i].ID ) );
                if ( pPlayer != nullptr ) {
                    pPlayer->setLastReceiveTick( keepAliveDeadline );
                    pPlayer->setState( P2PPlayer::S_KeptBySplit );
                }
            }
        }

        ICRoute &route = gpScenaric->getICDatas();
        CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
        if ( pLocalCar != nullptr ) {
            route.StartPosition =
                pLocalCar->getBody()->WorldMatrix.row( 3 ).transpose();
        }
        route.NumRounds = 0;
        route.OwnerPlayerIndex = routeOwner;
        route.Stake = Stake;

        gpScenaric->setInstantChallenge( true );
        gpCP2PGameService->setKeepAliveTolerance(
            gNetConfig.getInt( "P2P_INITIALTIMEOUT" ) );
        TransitionFromFreerideToMap( GM_InstantChallenge );
        return true;
    }

    case FlashMessage( "icbo" ): { // the box finished opening
        refreshChallengerFrames();
        return true;
    }

    case FlashMessage( "noic" ): { // the local player refused the challenge
        OTDU_LOG_DEBUG( "INSTANTCHALLENGE : %s: Flash Received: noic\n",
                        GetLocalPlayerLogName() );

        if ( State == ICState_ChallengeBoxShown && bOverWLAN ) {
            gpScenaric->sendToICEChallengers( edNetRPC::ChallengeRefused(),
                                              -1 );
        }

        TimeoutBlacklist = kBlacklistTimeout;
        setState( ICState_None );
        return true;
    }

    default:
        break;
    }

    return true;
}

void MngFRMeetingIC::setState( const eInstantChallengeState newState ) {
    // FUN_00791e50
    OTDU_LOG_DEBUG( "INSTANTCHALLENGE : %s: new State: %s\n",
                    GetLocalPlayerLogName(), StateToString( newState ) );

    TimeoutBox = 0.0f;
    bFlashCalled = false;

    if ( newState == ICState_None ) {
        bInitializing = false;
        for ( int32_t i = 0; i < kNumICEChallengers; i++ ) {
            pICEPlayers[i].reset();
        }
        LocalPlayer.reset();
    } else if ( newState == ICState_ChallengeBoxShown ) {
        showChallengeBox();
        State = ICState_ChallengeBoxShown;
        return;
    }

    State = newState;
}

bool MngFRMeetingIC::onScenaricMessage( const int32_t senderIndex,
                                        const uint16_t crc,
                                        edStore &message ) {
    // FUN_007922f0
    P2PPlayer *pSender = gpCP2PGameService->getPlayer( senderIndex );
    OTDU_LOG_DEBUG(
        "INSTANTCHALLENGE : %s received 0x%04X FROM %s (cur MS: %d)\n",
        GetLocalPlayerLogName(), crc,
        pSender != nullptr ? pSender->getName() : "", int32_t( State ) );

    if ( crc == edNetRPC::IChallengeYou() ) {
        const int32_t stake = message.readInteger();
        if ( State == ICState_None ) {
            Stake = stake;
            const uint32_t localIndex =
                uint32_t( gpCP2PGameService->getLocalPlayerIndex() );
            int32_t senderSlot = -1;
            for ( int32_t i = 0; i < kNumICEChallengers; i++ ) {
                ICEChallenger &challenger = pICEPlayers[i];
                challenger.ID = message.readUInteger();
                challenger.bAcceptedICE = message.readByte() != 0;
                challenger.bRefusedICE = message.readByte() != 0;
                if ( challenger.ID == localIndex ) {
                    challenger.ID = uint32_t( senderIndex );
                    challenger.bAcceptedICE = true;
                    challenger.bRefusedICE = false;
                    senderSlot = i;
                }
            }
            if ( senderSlot != -1 ) {
                std::swap( pICEPlayers[0], pICEPlayers[senderSlot] );
            }

            const bool bCanAfford =
                gpPlayerData->getLoadedSave()->getDriver()->getMoney() >=
                uint32_t( Stake );
            if ( gpPlayerData->getOnlineOp( 1 ) && bCanAfford ) {
                OTDU_LOG_DEBUG( "INSTANTCHALLENGE : %s: new State: %s\n",
                                GetLocalPlayerLogName(),
                                StateToString( ICState_ChallengeBoxShown ) );
                TimeoutBox = 0.0f;
                bFlashCalled = false;
                showChallengeBox();
                State = ICState_ChallengeBoxShown;
                return false;
            }

            if ( bOverWLAN ) {
                gpScenaric->sendToICEChallengers( edNetRPC::ChallengeRefused(),
                                                  -1 );
            }
            TimeoutBlacklist = kBlacklistTimeout;
            setState( ICState_None );
            return false;
        }

        if ( State == ICState_ChallengeBoxShown ) {
            ICEChallenger *pChallenger =
                gpScenaric->findICEChallenger( uint32_t( senderIndex ) );
            if ( pChallenger != nullptr ) {
                if ( gpActiveGameMode->isMessageBoxVisible() ) {
                    pChallenger->bRefusedICE = true;
                    pChallenger->bAcceptedICE = false;
                    gpScenaric->sendToICEChallenger(
                        senderIndex, edNetRPC::ChallengeRefused(), -1 );
                    refreshChallengerFrames();
                    return false;
                }

                // Crossing challenges: the lower player index sets the stake
                if ( stake != -1 &&
                     senderIndex < gpCP2PGameService->getLocalPlayerIndex() ) {
                    Stake = stake;
                }
                pChallenger->bAcceptedICE = true;
                pChallenger->bRefusedICE = false;
                refreshChallengerFrames();
                return false;
            }

            if ( bOverWLAN ) {
                gpScenaric->sendToICEChallenger(
                    senderIndex, edNetRPC::ChallengeRefused(), -1 );
            }
        }
        return false;
    }

    if ( crc == edNetRPC::ChallengeRefused() &&
         State == ICState_ChallengeBoxShown ) {
        ICEChallenger *pChallenger =
            gpScenaric->findICEChallenger( uint32_t( senderIndex ) );
        if ( pChallenger != nullptr ) {
            pChallenger->bRefusedICE = true;
            pChallenger->bAcceptedICE = false;
            refreshChallengerFrames();
        }
    }
    return false;
}

void MngFRMeetingIC::refreshChallengerFrames() {
    // FUN_00791b60
    if ( pFlashVariable == nullptr ) {
        return;
    }

    bool bEveryoneAnswered = true;
    int32_t numAccepted = 0;

    for ( int32_t i = 0; i < kNumICEChallengers; i++ ) {
        const ICEChallenger &challenger = pICEPlayers[i];

        const char *pFrame = "default";
        if ( challenger.ID != ICEChallenger::kNoChallenger ) {
            if ( challenger.bAcceptedICE ) {
                numAccepted++;
                pFrame = "on";
            } else if ( challenger.bRefusedICE ) {
                pFrame = "off";
            } else {
                bEveryoneAnswered = false;
            }
        }

        char pSlotPath[64];
        sprintf( pSlotPath, "/HUD/instant/opponents/p%d", i + 1 );
        pFlashVariable->showFrame( pFrame, pSlotPath, false );
    }

    pFlashVariable->setVariableValue( "/:Stake", Stake );

    if ( LocalPlayer.bAcceptedICE ) {
        numAccepted++;
    } else if ( !LocalPlayer.bRefusedICE ) {
        if ( !bEveryoneAnswered || numAccepted != 0 ) {
            return;
        }
        pFlashVariable->showFrame( "cancel", kHudInstantRelativePath, true );
        return;
    }

    if ( !bEveryoneAnswered ) {
        return;
    }

    if ( numAccepted > 1 ) {
        launchChallenge();
        return;
    }

    pFlashVariable->showFrame( "cancel", kHudInstantRelativePath, true );
}

void GetICEPlayerNickname( const ICEChallenger &player,
                           char *pOutName,
                           const size_t nameLength ) {
    // FUN_008039f0
    pOutName[0] = '\0';
    if ( player.bBot ) {
        // FUN_0090c1d0
        const DBEntryBot *pBot = GetBotDBEntry( int32_t( player.ID ) );
        if ( pBot != nullptr && nameLength >= 0x20 ) {
            strncpy( pOutName, pBot->FirstName.pAsString, 0x20 );
        }
        return;
    }
    if ( player.ID == kLocalICEPlayer ) {
        strncpy( pOutName, gpOnline->getUsername(), nameLength );
        pOutName[nameLength - 1] = '\0';
        return;
    }
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( int32_t( player.ID ) );
    if ( pPlayer != nullptr ) {
        strncpy( pOutName, pPlayer->getName(), nameLength );
        pOutName[nameLength - 1] = '\0';
    }
}

bool IsICEPlayerValid( const ICEChallenger &player ) {
    // FUN_00803260
    if ( player.bBot ) {
        return player.ID != ICEChallenger::kNoChallenger;
    }
    if ( player.ID == kLocalICEPlayer ) {
        return true;
    }
    return player.ID < uint32_t( CP2PGameService::kMaxPlayers );
}

CarState *GetICEPlayerCarState( const ICEChallenger &player ) {
    // FUN_00803940 (non-bot branch)
    if ( player.ID == kLocalICEPlayer ) {
        return gpScenaric->getLocalPlayer().getCarState();
    }
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( int32_t( player.ID ) );
    return ( pPlayer != nullptr ) ? pPlayer->getCarState() : nullptr;
}

void FillICEPlayerInfo( const ICEChallenger &player,
                        const uint32_t lobbyIndex,
                        FlashPlayer *pPlayer ) {
    // FUN_00805260
    char variable[0x40];
    char name[100];
    snprintf( variable, sizeof( variable ), "/:Player%dName", lobbyIndex );
    GetICEPlayerNickname( player, name, 0x20 );
    pPlayer->setVariableValueNonLinked( variable, name );

    int32_t rank = 0;
    if ( player.bBot ) {
        rank = GetBotTier( int32_t( player.ID ) );
    } else if ( int32_t( player.ID ) ==
                gpCP2PGameService->getLocalPlayerIndex() ) {
        rank = int32_t( gpCP2PGameService->getLocalICERank() );
    } else if ( P2PPlayer *pPlayer =
                    gpCP2PGameService->getPlayer( int32_t( player.ID ) ) ) {
        rank = int32_t( pPlayer->getICERank() );
    }

    const char *pCarName = "";
    const char *pGroupName = "";
    int32_t upgradeLevel = 0;
    if ( player.bBot || player.ID == kLocalICEPlayer ) {
        int32_t carID = -1;
        uint64_t packHashcode = 0ull;
        if ( player.bBot ) {
            carID = GetBotCarID( int32_t( player.ID ) );
        } else {
            const CarDesc *pCar = gpPlayerData->getCurrentCar();
            if ( pCar != nullptr ) {
                carID = int32_t( pCar->getCarConfigID() );
                packHashcode = pCar->packHashcode;
            }
        }
        for ( const CarConfig &car : gpDatabase->getCarList() ) {
            if ( car.Hash == carID ) {
                pCarName = car.FullName.c_str();
                break;
            }
        }
        DBEntryCarPhysicsData *pEntry = gpDatabase->getCarDBEntry( carID );
        if ( pEntry != nullptr ) {
            pGroupName = pEntry->CarGroup.pAsString;
            upgradeLevel = gpDatabase->getPackLevel( pEntry, packHashcode );
        }
    } else if ( P2PPlayer *pPlayer =
                    gpCP2PGameService->getPlayer( int32_t( player.ID ) ) ) {
        const CP2PCar &car = pPlayer->getCar();
        pCarName = car.getCarName();
        pGroupName = car.getCarGroup();
        upgradeLevel = car.getPackLevel() != -1 ? car.getPackLevel() : 0;
    }

    snprintf( variable, sizeof( variable ), "/:Player%dCar", lobbyIndex );
    if ( strlen( pCarName ) < 2 ) {
        pPlayer->setVariableValueNonLinked( variable, pCarName );
    } else {
        pPlayer->setVariableValue( variable, pCarName );
    }
    snprintf( variable, sizeof( variable ), "/:Player%dGroup", lobbyIndex );
    if ( strlen( pCarName ) < 2 ) {
        pPlayer->setVariableValueNonLinked( variable, pGroupName );
    } else {
        pPlayer->setVariableValue( variable, pGroupName );
    }
    snprintf( variable, sizeof( variable ), "/:Player%dUpgrade", lobbyIndex );
    pPlayer->setVariableValue( variable, upgradeLevel );
    snprintf( variable, sizeof( variable ), "/:Player%dRank", lobbyIndex );
    if ( rank == 0 ) {
        pPlayer->setVariableValueNonLinked( variable, "--" );
    } else {
        pPlayer->setVariableValue( variable, rank );
    }
}

void MngFRMeetingIC::showChallengeBox() {
    // FUN_00791d20
    if ( pFlashVariable == nullptr ) {
        return;
    }

    uint32_t numPlayers = 0u;
    for ( int32_t i = 0; i < kNumICEChallengers; i++ ) {
        if ( pICEPlayers[i].ID == ICEChallenger::kNoChallenger ) {
            continue;
        }

        numPlayers++;
        FillICEPlayerInfo( pICEPlayers[i], numPlayers, pFlashVariable );
    }

    pFlashVariable->setVariableValue( "/:nb_players", numPlayers );
    pFlashVariable->setVariableValue( "/:Stake", Stake );
    pFlashVariable->setVariableValue( "/:IsICEHost",
                                      static_cast<uint32_t>( bInitializing ) );

    pFlashVariable->showFrame( "on", kHudInstantRelativePath, true );

    TimeoutBox = kChallengeBoxTimeout;
}

void MngFRMeetingIC::fillChallengersFromLobby( P2PPlayer *pOpponent ) {
    // FUN_00791850
    const int32_t targetIndex = pOpponent->getSlotIndex();
    ICEChallenger *pChallenger = pICEPlayers;
    pChallenger->ID = uint32_t( targetIndex );
    pChallenger->bBot = false;
    pChallenger->bRefusedICE = false;
    pChallenger->bAcceptedICE = false;
    int32_t numOpponents = 1;

    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
        if ( i == targetIndex || i == localIndex ) {
            continue;
        }
        if ( !pOpponent->isLockedWith( i ) &&
             ( pLocal == nullptr || !pLocal->isLockedWith( i ) ) ) {
            continue;
        }
        // OTDU_ADDITION: retail sessions never held more than 8 players
        // (the free ride descriptor advertised 8), the race grid is 8 wide.
        if ( numOpponents >= kMaxICEOpponents ) {
            break;
        }
        pChallenger = &pICEPlayers[numOpponents++];
        pChallenger->ID = uint32_t( i );
        pChallenger->bBot = false;
        pChallenger->bRefusedICE = false;
        pChallenger->bAcceptedICE = false;
    }
}

void MngFRMeetingIC::setBotChallenger( const int32_t botID ) {
    // FUN_00791920
    ICEChallenger &bot = pICEPlayers[0];
    bot.ID = static_cast<uint32_t>( botID );
    bot.bBot = false;
    bot.bRefusedICE = false;
    bot.bAcceptedICE = false;

    // 999 is the "no bot" id used by the free-ride player list
    if ( botID != 999 ) {
        bot.bBot = true;
    }
}

void MngFRMeetingIC::launchChallenge() {
    // FUN_00791980
    OTDU_LOG_DEBUG( "%s launch the challenge!!\n", GetLocalPlayerLogName() );

    if ( pFlashVariable != nullptr ) {
        pFlashVariable->showFrame( "accept", kHudInstantRelativePath, true );

        // The main menu stays locked out until the challenge is over
        if ( gpPCOptions != nullptr ) {
            gpPCOptions->setMainMenuAllowed( false );
        }
    }
}

void MngFRMeetingIC::closeChallengeBox() {
    // FUN_007926d0 (inlined)
    if ( gpMngHud != nullptr && gpMngHud->getHudPlayer() != nullptr ) {
        gpMngHud->getHudPlayer()->showFrame( "cancel", kHudInstantPath, true );
    }
}
