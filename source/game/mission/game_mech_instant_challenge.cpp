#include "shared.h"
#include "game_mech_instant_challenge.h"
#include "player_data/driver.h"
#include "online/net/ed_net_ranking.h"
#include "online/p2p_game_service.h"
#include "online/gs_online.h"
#include "core/arg_parser.h"

#ifdef OTDU_DEVBUILD
// -p2p_ic_rematch 0|1: on the instant challenge results, refuse (caic) or vote
// for (revg) a rematch once, 3 s in (test harness)
static int32_t gDebugICRematch = -1;
static float gDebugICRematchTimer = 0.0f;
static CmdLineArg CmdLineArgP2PICRematch( "p2p_ic_rematch",
                                          []( const char *pArg ) {
                                              gDebugICRematch = atoi( pArg );
                                          } );
#endif

#include "ai/ai_game_session.h"
#include "ai/ai_race.h"
#include "core/format.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "game/freeride/mng_fr_meeting_ic.h"
#include "game/gm_world.h"
#include "game/mission/game_mech_race_hud.h"
#include "game/mng_hud.h"
#include "game/mng_flash_gm.h"
#include "game/gm_base.h"
#include "tdu_instance.h"
#include "game/scenaric/entity/entity_check_point.h"
#include "online/net/ed_net_config.h"
#include "game/game_cheats.h"
#include "physics/gs_physics.h"
#include "player_data/achievements_data.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_extra_challenges.h"

static constexpr float kRankingCountDelay = 0.5f; // FLOAT_00f41674

static FlashPlayer *GetHudPlayer() {
    return ( gpMngHud != nullptr ) ? gpMngHud->getHudPlayer() : nullptr;
}

GameMechInstantChallenge::GameMechInstantChallenge( GameMechanism *pOwnerMech )
    : GameMechComponent( pOwnerMech ),
      localPlayer(),
      pRanked{},
      pChallengers( gpScenaric->getICEChallengers() ),
      field_0x74( -1 ),
      bLocalAccepted( false ),
      rankingTime( 0.0f ),
      bRankingCounted( false ),
      bLocalWon( false ),
      bStatsRequested( false ),
      field_0x83( false ),
      field_0x84( false ) {
    // FUN_00729260
}

bool GameMechInstantChallenge::initialize() {
    // FUN_007291c0
    GameMechComponent::initialize();
    bLocalAccepted = false;
    for ( int32_t i = 0; i < kMaxNumPlayers; i++ ) {
        pChallengers[i].bAcceptedICE = false;
        pChallengers[i].bRefusedICE = false;
    }
    bStatsRequested = false;
    field_0x83 = false;
    return true;
}

bool GameMechInstantChallenge::onMechStateProcess(
    const int32_t state, const float deltaTime, const eStateProcess process ) {
    // FUN_00729cd0
    if ( state == GameMechanism::MS_Running ) {
        if ( process == SP_Init ) {
            field_0x84 = false;
        }
        return false;
    }
    if ( state != GameMechanism::MS_Ranking ) {
        return false;
    }

    switch ( process ) {
    case SP_Init: {
        gpPhysics->setPlayerSlowDownForced( true );
        AiRaceMessage message;
        message.Type = 0;
        message.ID = 4;
        pMech->getGameSession()->sendRaceMessage( message );
        showResults();
        if ( pChallengers[0].bBot ) {
            pChallengers[0].bAcceptedICE = true;
        }
        rankingTime = 0.0f;
        bRankingCounted = false;
        bLocalWon = false;
        fillPlayerRows();
        return true;
    }
    case SP_Update:
        updateRanking( deltaTime );
        fillPlayerRows();
#ifdef OTDU_DEVBUILD
        tickDebugRematch( deltaTime );
#endif
        if ( gpFlash->getMouse()->field12_0x30 ) {
            gpFlash->getMouse()->field12_0x30 = false;
        }
        return true;
    case SP_Term:
        return true;
    default:
        return false;
    }
}

void GameMechInstantChallenge::rankPlayers() {
    // FUN_00729740
    uint32_t numPlayers = 0;
    const GameMechRaceHUD *pRaceHUD = static_cast<const GameMechRaceHUD *>(
        pMech->getComponent( GameMechanism::CS_RaceHUD ) );
    GameParticipant *pHead =
        ( pRaceHUD != nullptr ) ? pRaceHUD->getRankingHead() : nullptr;
    GameParticipant *pLocal = pMech->getGameSession()->getLocalParticipant();
    bool bChallengerUsed[kMaxNumPlayers] = {};
    for ( GameParticipant *pParticipant = pHead; pParticipant != nullptr;
          pParticipant = pParticipant->getSessionParams().pRankNextPlayer ) {
        const ICEChallenger *pSlot = nullptr;
        if ( pParticipant == pLocal ) {
            pSlot = &localPlayer;
            if ( pParticipant == pHead ) {
                bLocalWon = true;
            }
        } else {
            if ( pParticipant == pHead ) {
                bLocalWon = false;
            }
            CarState *pCar = pParticipant->getCarState();
            for ( int32_t i = 0; i < kMaxNumPlayers; i++ ) {
                if ( bChallengerUsed[i] ||
                     !IsICEPlayerValid( pChallengers[i] ) ) {
                    continue;
                }
                // Bots resolve through the active mechanism in retail
                // (FUN_00803940): take the first unused one.
                if ( pChallengers[i].bBot ||
                     GetICEPlayerCarState( pChallengers[i] ) == pCar ) {
                    bChallengerUsed[i] = true;
                    pSlot = &pChallengers[i];
                    break;
                }
            }
        }
        if ( numPlayers < kMaxNumPlayers ) {
            pRanked[numPlayers] = pSlot;
        }
        numPlayers++;
    }

    FlashPlayer *pPlayer = GetHudPlayer();
    if ( pPlayer != nullptr ) {
        pPlayer->setVariableValue( "/:nb_players", numPlayers );
    }
}

void GameMechInstantChallenge::showResults() {
    // FUN_00729200
    FlashPlayer *pPlayer = GetHudPlayer();
    for ( const ICEChallenger *&pSlot : pRanked ) {
        pSlot = nullptr;
    }
    localPlayer.bBot = false;
    localPlayer.ID = kLocalICEPlayer;
    localPlayer.bRefusedICE = false;
    localPlayer.bAcceptedICE = bLocalAccepted;
    if ( pPlayer != nullptr ) {
        pPlayer->showFrame( "instant_results", "/", true );
    }
}

void GameMechInstantChallenge::requestPlayerStats() {
    // FUN_007294e0
    if ( bStatsRequested || pChallengers[0].bBot ) {
        return;
    }

    edNetRanking::GlobalUsersRequest request;
    request.Type = edNetRanking::GT_InstantChallenge;
    for ( int32_t i = 0; i < kMaxNumPlayers; i++ ) {
        uint32_t userID = 0u;
        if ( i == 0 ) {
            userID = gpPlayerData->getLoadedSave()->getDriver()->ID;
        } else {
            const ICEChallenger &challenger = pChallengers[i - 1];
            P2PPlayer *pPlayer =
                IsICEPlayerValid( challenger )
                    ? gpCP2PGameService->getPlayer( int32_t( challenger.ID ) )
                    : nullptr;
            if ( pPlayer == nullptr ) {
                continue;
            }
            userID = pPlayer->getUserID();
        }
        if ( userID != 0u ) {
            request.UserIDs.push_back( userID );
        }
    }
    gpOnline->getServices().sendRankingReadGlobalByUsers(
        gpOnline->getICERatingResult(), request );
    bStatsRequested = true;
}

void GameMechInstantChallenge::getPlayerStats( const bool bRemote,
                                               const ICEChallenger *pChallenger,
                                               uint32_t *pOutRank,
                                               uint32_t *pOutPoints ) {
    // FUN_00729020
    *pOutRank = 0;
    *pOutPoints = 0;
    const RankingGlobalResult &result = gpOnline->getICERatingResult();
    if ( !bStatsRequested || !result.isSuccess() ) {
        return;
    }

    P2PPlayer *pPlayer = nullptr;
    if ( !bRemote ) {
        pPlayer = gpCP2PGameService->getLocalPlayer();
    } else {
        if ( pChallenger->ID >= uint32_t( CP2PGameService::kMaxPlayers ) ) {
            return;
        }
        pPlayer = gpCP2PGameService->getPlayer( int32_t( pChallenger->ID ) );
    }
    if ( pPlayer == nullptr ) {
        return;
    }

    const edNetRanking::Row *pFound = nullptr;
    for ( const edNetRanking::Row &row : result.getReply().Rows ) {
        if ( row.UserID == pPlayer->getUserID() ) {
            pFound = &row;
        }
    }
    if ( pFound == nullptr ) {
        return;
    }
    *pOutRank = uint32_t( pFound->Rank );
    *pOutPoints = uint32_t( pFound->Score );
    pPlayer->setICERank( *pOutRank );
    if ( !bRemote || int32_t( pChallenger->ID ) ==
                         gpCP2PGameService->getLocalPlayerIndex() ) {
        gpCP2PGameService->setLocalICERank( *pOutRank );
    }
}

void GameMechInstantChallenge::fillPlayerRows() {
    // FUN_00729880
    FlashPlayer *pPlayer = GetHudPlayer();
    requestPlayerStats();
    if ( pPlayer == nullptr ) {
        return;
    }

    const int32_t stake = gpScenaric->getICDatas().Stake;
    for ( int32_t i = 0; i < kMaxNumPlayers; i++ ) {
        const ICEChallenger *pSlot = pRanked[i];
        if ( pSlot == nullptr || !IsICEPlayerValid( *pSlot ) ) {
            continue;
        }

        const int32_t lobbyIndex = i + 1;
        uint32_t rank = 0;
        uint32_t points = 0;
        getPlayerStats( pSlot != &localPlayer, pSlot, &rank, &points );

        char variable[0x40];
        char name[0x40];
        GetICEPlayerNickname( *pSlot, name, 0x20 );
        if ( name[0] != '\0' ) {
            snprintf( variable, sizeof( variable ), "/:Player%dName",
                      lobbyIndex );
            pPlayer->setVariableValueNonLinked( variable, name );
            snprintf( variable, sizeof( variable ), "/cases/results/p%d/:name",
                      lobbyIndex );
            pPlayer->setVariableValueNonLinked( variable, name );

            char valueText[0x40];
            snprintf( valueText, sizeof( valueText ), "%u", points );
            const char *pPoints = ( rank != 0 ) ? valueText : "-";
            snprintf( variable, sizeof( variable ), "/:Player%dPoints",
                      lobbyIndex );
            pPlayer->setVariableValueNonLinked( variable, pPoints );
            snprintf( variable, sizeof( variable ),
                      "/cases/results/p%d/:points", lobbyIndex );
            pPlayer->setVariableValueNonLinked( variable, pPoints );

            snprintf( valueText, sizeof( valueText ), "%u", rank );
            const char *pRank = ( rank != 0 ) ? valueText : "-";
            snprintf( variable, sizeof( variable ), "/:Player%dRank",
                      lobbyIndex );
            pPlayer->setVariableValueNonLinked( variable, pRank );
            snprintf( variable, sizeof( variable ), "/cases/results/p%d/:rank",
                      lobbyIndex );
            pPlayer->setVariableValueNonLinked( variable, pRank );

            char moneyText[0x40];
            char moneyValue[0x40];
            if ( lobbyIndex == 1 ) {
                int32_t numParticipants = 0;
                const GameMechRaceHUD *pRaceHUD =
                    static_cast<const GameMechRaceHUD *>(
                        pMech->getComponent( GameMechanism::CS_RaceHUD ) );
                if ( pRaceHUD != nullptr ) {
                    for ( GameParticipant *pParticipant =
                              pRaceHUD->getRankingHead();
                          pParticipant != nullptr;
                          pParticipant = pParticipant->getSessionParams()
                                             .pRankNextPlayer ) {
                        numParticipants++;
                    }
                }
                if ( pRaceHUD != nullptr && numParticipants == 1 &&
                     !pChallengers[0].bBot && field_0x84 ) {
                    snprintf( moneyText, sizeof( moneyText ), "-%s",
                              FormatMoneyString( moneyValue, stake ) );
                } else {
                    snprintf(
                        moneyText, sizeof( moneyText ), "+%s",
                        FormatMoneyString( moneyValue,
                                           ( numParticipants - 1 ) * stake ) );
                }
            } else {
                snprintf( moneyText, sizeof( moneyText ), "-%s",
                          FormatMoneyString( moneyValue, stake ) );
            }
            snprintf( variable, sizeof( variable ), "/:Player%dMoney",
                      lobbyIndex );
            pPlayer->setVariableValueNonLinked( variable, moneyText );
            snprintf( variable, sizeof( variable ), "/cases/results/p%d/:money",
                      lobbyIndex );
            pPlayer->setVariableValueNonLinked( variable, moneyText );

            if ( pSlot == &localPlayer ) {
                pPlayer->setVariableValue( "/:my_rank", lobbyIndex );
                localPlayer.bAcceptedICE = bLocalAccepted;
            }
        }

        const char *pFrame = "default";
        if ( pSlot->bAcceptedICE ) {
            pFrame = "on";
        }
        if ( pSlot->bRefusedICE ) {
            pFrame = "off";
        }
        snprintf( variable, sizeof( variable ), "/cases/results/p%d",
                  lobbyIndex );
        pPlayer->showFrame( pFrame, variable, false );
    }
}

void GameMechInstantChallenge::updateRanking( const float deltaTime ) {
    // FUN_00729c10
    if ( bRankingCounted ) {
        return;
    }
    rankingTime += deltaTime;
    if ( rankingTime <= kRankingCountDelay ) {
        return;
    }
    bRankingCounted = true;

    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    if ( bLocalWon ) {
        AchievementsData *pAchievements = pSave->getAchievements();
        if ( pChallengers[0].bBot ) {
            pAchievements->addInstantChallengeWonOffline(
                int32_t( pChallengers[0].ID ) );
        } else {
            pAchievements->addInstantChallengeWonOnline();
        }
        pSave->getAchievements()->notify( 7u, false );
    }
    pSave->getExtraChallenges()->addCounter(
        CounterIndex( bLocalWon ? 0xf1a8 : 0xf1ac ), 1 );
}

static constexpr int32_t kRaceMessageVote = 1;
static constexpr int32_t kVoteRematchYes = 4;
static constexpr int32_t kVoteRematchNo = 5;
static constexpr int32_t kCheckpointFinish = 2;

static void SetICEChallengerVote( const uint32_t playerIndex,
                                  const bool bAccepted ) {
    // FUN_00728f90 / FUN_00728fc0
    ICEChallenger *pChallenger = gpScenaric->findICEChallenger( playerIndex );
    if ( pChallenger == nullptr ) {
        return;
    }
    if ( bAccepted ) {
        pChallenger->bAcceptedICE = true;
    } else {
        pChallenger->bRefusedICE = true;
    }
}

bool GameMechInstantChallenge::onSessionRaceMessage(
    const int32_t playerSlot, const RaceSessionMessage *pMessage ) {
    // FUN_007296f0
    if ( pMessage->Type != kRaceMessageVote ) {
        return false;
    }
    if ( pMessage->ID == kVoteRematchYes ) {
        SetICEChallengerVote( uint32_t( playerSlot ), true );
    } else if ( pMessage->ID == kVoteRematchNo ) {
        SetICEChallengerVote( uint32_t( playerSlot ), false );
    }
    checkRematchVotes();
    return true;
}

void GameMechInstantChallenge::voteRematch() {
    // FUN_007296a0
    if ( !gpScenaric->isInstantChallenge() ) {
        return;
    }
    bLocalAccepted = true;
    AiRaceMessage vote;
    vote.Type = kRaceMessageVote;
    vote.ID = kVoteRematchYes;
    pMech->getGameSession()->sendRaceMessage( vote );
    checkRematchVotes();
}

void GameMechInstantChallenge::refuseRematch() {
    // FUN_007292b0
    if ( !gpScenaric->isInstantChallenge() ) {
        return;
    }
    AiRaceMessage vote;
    vote.Type = kRaceMessageVote;
    vote.ID = kVoteRematchNo;
    pMech->getGameSession()->sendRaceMessage( vote );
}

void GameMechInstantChallenge::checkRematchVotes() {
    // FUN_007295d0
    bool bEveryoneAnswered = true;
    int32_t numAccepted = 0;
    for ( int32_t i = 0; i < kNumICEChallengers; i++ ) {
        const ICEChallenger &challenger = pChallengers[i];
        if ( challenger.ID == ICEChallenger::kNoChallenger ||
             challenger.bRefusedICE ) {
            continue;
        }
        if ( challenger.bAcceptedICE ) {
            numAccepted++;
        } else {
            bEveryoneAnswered = false;
        }
    }
    if ( !bEveryoneAnswered || !bLocalAccepted ) {
        return;
    }
    if ( numAccepted + 1 > 1 ) {
        goBackToInstantChallenge();
        return;
    }
    gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
    gpActiveGameMode->requestExit();
    gpTestDriveInstance->setNextGameMode( GM_FreeRide );
}

void GameMechInstantChallenge::goBackToInstantChallenge() {
    // FUN_007292f0
    GameParticipant *pLocal = pMech->getGameSession()->getLocalParticipant();
    OTDU_LOG_DEBUG( "%s is going back to IC\n",
                    pLocal != nullptr ? pLocal->getName() : "" );
    for ( int32_t i = 0; i < kNumICEChallengers; i++ ) {
        if ( pChallengers[i].bRefusedICE ) {
            pChallengers[i].ID = ICEChallenger::kNoChallenger;
        }
    }

    ICRoute &route = gpScenaric->getICDatas();
    route.NumRounds++;
    route.OwnerPlayerIndex = gpScenaric->pickICRouteOwner();

    MngActor &mngActor = pMech->getOwner()->getActorManager();
    for ( int32_t i = 0; i < mngActor.getActorCount(); i++ ) {
        Entity *pActor = mngActor.getActor( i );
        if ( pActor == nullptr || pActor->getType() != eEntityType::ET_CHPT ) {
            continue;
        }
        const EntityCheckPoint *pCheckpoint =
            static_cast<const EntityCheckPoint *>( pActor );
        if ( pCheckpoint->getLEDData()->Type == kCheckpointFinish ) {
            route.StartPosition =
                pCheckpoint->getModelMatrix().row( 3 ).transpose();
        }
    }
    if ( gbICESolo ) {
        route.OwnerPlayerIndex = gpCP2PGameService->getLocalPlayerIndex();
    }

    gpScenaric->setInstantChallenge( true );
    gpCP2PGameService->setKeepAliveTolerance(
        gNetConfig.getInt( "P2P_INITIALTIMEOUT" ) );
    gpActiveGameMode->requestExit();
    gpTestDriveInstance->setNextGameMode( GM_InstantChallenge );
}

#ifdef OTDU_DEVBUILD
void GameMechInstantChallenge::tickDebugRematch( const float deltaTime ) {
    if ( gDebugICRematch < 0 || !gpScenaric->isInstantChallenge() ) {
        return;
    }
    gDebugICRematchTimer += deltaTime;
    if ( gDebugICRematchTimer < 3.0f ) {
        return;
    }
    gDebugICRematchTimer = 0.0f;
    OTDU_LOG_ALWAYS( "INSTANTCHALLENGE : debug rematch %s\n",
                     gDebugICRematch != 0 ? "revg" : "caic + gofr" );
    // As the results buttons do (hud_cha.vmf: revg, or caic then gofr)
    MngFlashGM &mngFlash = pMech->getOwner()->getFlashManager();
    if ( gDebugICRematch != 0 ) {
        FlashMessage vote( "revg" );
        mngFlash.onMessage( &vote, GetHudPlayer() );
    } else {
        FlashMessage refuse( "caic" );
        mngFlash.onMessage( &refuse, GetHudPlayer() );
        FlashMessage leave( "gofr" );
        mngFlash.onMessage( &leave, GetHudPlayer() );
    }
    gDebugICRematch = -1;
}
#endif
