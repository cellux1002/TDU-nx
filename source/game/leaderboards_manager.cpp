#include "shared.h"
#include "leaderboards_manager.h"

#include "flash/implementation/flash_player.h"
#include "flash/mng_flash.h"
#include "flash/modal_message_box.h"
#include "game/game_mechanism.h"
#include "game/game_mechanism_player.h"
#include "game/gm_world.h"
#include "game/mission/game_mech_eliminator.h"
#include "game/mission/game_mech_race_hud.h"
#include "game/mission/game_mech_speed_gauge.h"
#include "game/mission/game_mech_speed_radar.h"
#include "game/mission/game_mech_time.h"
#include "game/scenaric/event_parameters.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/local_player.h"
#include "game/scenaric/spots.h"
#include "online/gs_online.h"
#include "online/net/ed_net_ranking.h"
#include "online/p2p_game_service.h"
#include "player_data/achievements_data.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_garage.h"

static constexpr int32_t kExtraChallengeTheme = 6;
static constexpr uint32_t kNoTimeCentiseconds = 720000u; // 2 h
static constexpr float kCentisecondsPerSecond = 100.0f;  // DAT_00f41708
static constexpr float kRadarScoreToKmh = 0.001f;        // FLOAT_00f4167c
static constexpr float kRadarScoreScale = 0.1f;          // FLOAT_00f41668
static constexpr uint64_t kWaitMessageHashcode = 0x3b863c2;
static constexpr float kWaitMessageDelay = 4.0f;
static constexpr int32_t kNoCategory = -1;
static constexpr const char *kSoloResultsPath = "/cases/rankings/s_chall";
static constexpr const char *kMultiResultsPath = "/cases/rankings/elo";

static bool IsInstantChallengeVsHuman() {
    return gpScenaric->isInstantChallenge() &&
           !gpScenaric->getICEChallengers()[0].bBot;
}

LeaderboardsManager::LeaderboardsManager( GameMechanism *pOwnerMech,
                                          const int32_t mechTheme,
                                          const uint64_t spot )
    : filter(),
      pMngFlash( nullptr ),
      soloTimeTable( GSOnline::CL_Time ),
      soloRaceTable( GSOnline::CL_Race ),
      soloSpeedTable( GSOnline::CL_Speed ),
      multiRaceTable(),
      multiSpeedTable(),
      activeTable( T_None ),
      theme( mechTheme ),
      spotHashcode( spot ),
      leaderboardID( kUnresolvedLeaderboardID ),
      pOwner( pOwnerMech ),
      writerQueue{},
      numWriters( 0u ),
      currentWriter( -1 ),
      writeStartIndex( 0 ),
      bAllWritten( false ),
      bQueueDone( false ),
      bWriteFailed( false ),
      localUserID( 0u ),
      bReadFailed( false ),
      bWaitPopupShown( false ),
      unknown0x2ab4( 0 ) {
    // FUN_00882c40
}

LeaderboardsManager::~LeaderboardsManager() {
    // FUN_0042e090
}

void LeaderboardsManager::setLeaderboardIdFromSpotId() {
    // FUN_00882370
    OTDU_LOG_DEBUG( "CLeaderboardsManager::_SetLeaderboardIdFromSpotId()\n" );
    if ( leaderboardID >= 0 ) {
        return;
    }

    leaderboardID = 0;
    const SpotMap *pSpot = gpScenaric->getSpotList().getSpotMap( spotHashcode );
    if ( pSpot == nullptr || pSpot->Type != ST_Challenge ||
         GetSpotGameModeID( pSpot ) != 0xc0c0 ) {
        return;
    }

    if ( !isMultiChallenge() ) {
        switch ( GetSpotChallengeKind( pSpot ) ) {
        case 0:
            leaderboardID = gpOnline->findChallengeLeaderboardID(
                GSOnline::CL_Time, spotHashcode );
            activeTable = T_SoloTime;
            soloTimeTable.setID( "stic" );
            break;
        case 1:
            leaderboardID = gpOnline->findChallengeLeaderboardID(
                GSOnline::CL_Speed, spotHashcode );
            activeTable = T_SoloSpeed;
            soloSpeedTable.setID( "sspc" );
            break;
        case 3:
            leaderboardID = gpOnline->findChallengeLeaderboardID(
                GSOnline::CL_Race, spotHashcode );
            activeTable = T_SoloRace;
            soloRaceTable.setID( "srac" );
            break;
        default:
            break;
        }

        FlashRankingTable *pActiveTable = getActiveTable();
        if ( pActiveTable != nullptr ) {
            pActiveTable->setSpotHashcode( spotHashcode );
            pActiveTable->setCategory( theme );
        }
        OTDU_LOG_DEBUG( "CLeaderboardsManager::_SetLeaderboardIdFromSpotId() "
                        "=> id = %u\n",
                        leaderboardID );
    } else {
        switch ( GetSpotChallengeKind( pSpot ) ) {
        case 1:
            activeTable = T_MultiSpeed;
            multiSpeedTable.setCategory( kNoCategory );
            multiSpeedTable.setID( "mspe" );
            break;
        case 3:
            activeTable = T_MultiRace;
            multiRaceTable.setCategory( kNoCategory );
            multiRaceTable.setID( "mrac" );
            break;
        default:
            break;
        }
    }

    FlashRankingTable *pActiveTable = getActiveTable();
    if ( pActiveTable != nullptr ) {
        pActiveTable->setOwner( nullptr );
    }
}

FlashRankingTable *LeaderboardsManager::getActiveTable() {
    switch ( activeTable ) {
    case T_SoloTime:
        return &soloTimeTable;
    case T_SoloRace:
        return &soloRaceTable;
    case T_SoloSpeed:
        return &soloSpeedTable;
    case T_MultiRace:
        return &multiRaceTable;
    case T_MultiSpeed:
        return &multiSpeedTable;
    default:
        return nullptr;
    }
}

bool LeaderboardsManager::isMultiChallenge() const {
    // FUN_008822f0
    if ( IsInstantChallengeVsHuman() ) {
        return true;
    }
    const SpotMap *pSpot = gpScenaric->getSpotList().getSpotMap( spotHashcode );
    if ( pSpot == nullptr || pSpot->Type != ST_Challenge ) {
        return false;
    }
    const int32_t gameModeID = GetSpotGameModeID( pSpot );
    return gameModeID == 0xc0c1 || gameModeID == 0xc0c2;
}

bool LeaderboardsManager::isActive() const {
    // FUN_00882640
    if ( gpScenaric->isTrainingLevel() || theme == kExtraChallengeTheme ) {
        return false;
    }
    GameMechanism *pActiveMech =
        ( gpActiveGM != nullptr ) ? gpActiveGM->getGameMech() : nullptr;
    if ( pActiveMech != nullptr && pActiveMech->getUnknown75C() ) {
        return false;
    }

    const bool bInstantChallenge = gpScenaric->isInstantChallenge();
    const bool bVsBot = gpScenaric->getICEChallengers()[0].bBot;
    if ( ( !bInstantChallenge || bVsBot ) && isMultiChallenge() &&
         gpScenaric->getClubChallengeKind() == 0 &&
         !gpOnline->isRankedSession() ) {
        return false;
    }
    return ( !bInstantChallenge || !bVsBot ) && gpPlayerData->isOnline() &&
           gpOnline->getServices().isRankingServerAvailable();
}

bool LeaderboardsManager::areStatsRead() const {
    // FUN_008817c0
    if ( gpScenaric->getClubChallengeKind() != 0 ) {
        OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (club Stats reads)
        return false;
    }
    return true;
}

bool LeaderboardsManager::areStatsReadInterclub() {
    // FUN_008818f0
    if ( bReadFailed ) {
        return true;
    }
    const int32_t clubKind = gpScenaric->getClubChallengeKind();
    if ( clubKind != 1 && clubKind != 2 ) {
        return true;
    }
    OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (club Stats reads)
    return true;
}

void LeaderboardsManager::onWaitingHUD() {
    // FUN_00883760
    numWriters = 0u;
    currentWriter = -1;
    writeStartIndex = 0;
    bAllWritten = false;
    bQueueDone = false;
    bWriteFailed = false;
    localUserID = 0u;
    bWaitPopupShown = false;
    unknown0x2ab4 = 0;
    if ( !isActive() ) {
        return;
    }

    if ( filter.pResultsPlayer != nullptr ) {
        filter.pResultsPlayer->setVariableValueNonLinked(
            "/:IsRankings", ( leaderboardID > 0 ) ? "1" : "0" );
    }
    bReadFailed = false;
    if ( isMultiChallenge() || IsInstantChallengeVsHuman() ) {
        bReadFailed = !areStatsRead();
    }
    prepareWriteStats();
}

void LeaderboardsManager::queueWriter( const Writer_t writer ) {
    if ( numWriters < writerQueue.size() ) {
        writerQueue[numWriters++] = writer;
    }
}

bool LeaderboardsManager::prepareWriteStats() {
    // FUN_00883540
    gpOnline->getRankingMultiWriteStatus().reset();
    gpOnline->getRankingSoloWriteStatus().reset();

    if ( !IsInstantChallengeVsHuman() ) {
        const int32_t clubKind = gpScenaric->getClubChallengeKind();
        if ( clubKind == 2 || clubKind == 1 ) {
            OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (club writers
                                     // _WriteStatsClubInter /
                                     // _WriteStatsClubIntra)
            return true;
        }
        if ( !isMultiChallenge() ) {
            OTDU_LOG_DEBUG(
                "CLeaderboardsManager::_PrepareWriteStats() => SOLO\n" );
            if ( leaderboardID <= 0 ) {
                return true;
            }
            switch ( theme ) {
            case GameMechanism::MT_TimeAttack:
                OTDU_LOG_DEBUG( "CLeaderboardsManager::_PrepareWriteStats() "
                                "=> SOLO TIME\n" );
                queueWriter(
                    &LeaderboardsManager::writeStatsChallengeSoloTime );
                break;
            case GameMechanism::MT_Speed:
                OTDU_LOG_DEBUG( "CLeaderboardsManager::_PrepareWriteStats() "
                                "=> SOLO SPEED\n" );
                queueWriter(
                    &LeaderboardsManager::writeStatsChallengeSoloSpeed );
                break;
            case GameMechanism::MT_Race:
                OTDU_LOG_DEBUG( "CLeaderboardsManager::_PrepareWriteStats() "
                                "=> SOLO RACE\n" );
                queueWriter(
                    &LeaderboardsManager::writeStatsChallengeSoloRace );
                break;
            default:
                break;
            }
            return true;
        }
    }
    queueWriter( &LeaderboardsManager::writeStatsChallengeMulti );
    return true;
}

bool LeaderboardsManager::writeStatsChallengeSolo( const int32_t score ) {
    // FUN_008827a0
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    Driver *pDriver = pSave->getDriver();

    edNetRanking::SoloWriteRequest request;
    request.UserID = pDriver->ID;
    request.Theme = uint8_t( theme );
    request.SpotHashcode = spotHashcode;
    request.Region = int32_t( pDriver->getLocale() );
    request.Level = pSave->getAchievements()->getPlayerLevel();
    request.Score = score;
    request.CarID = int32_t(
        pSave->getGarage()->pCars[pDriver->CurrentCar].getCarConfigID() );
    strncpy( request.Nickname, pDriver->Nickname,
             edNetRanking::kNicknameLength );

    RankingWriteStatus &status = gpOnline->getRankingSoloWriteStatus();
    status.reset();
    const bool bSent =
        gpOnline->getServices().sendRankingWriteSolo( status, request );
    OTDU_LOG_DEBUG( "CLeaderboardsManager::_WriteStatsChallengeSolo(time_speed="
                    "%u region=%u level=%u car_id=%u _theme=%u _spot_id=%llu "
                    "name=%s)\n",
                    score, request.Region, request.Level, request.CarID, theme,
                    (unsigned long long)spotHashcode, pDriver->Nickname );
    return bSent;
}

bool LeaderboardsManager::writeStatsChallengeSoloTime() {
    // FUN_00882a50
    const GameMechTime *pTime = pOwner->getTimeComponent();
    if ( pTime == nullptr || !( pTime->getFinalTime() > 0.0f ) ) {
        return false;
    }
    const uint32_t centiseconds =
        uint32_t( pTime->getFinalTime() * kCentisecondsPerSecond );
    if ( centiseconds == kNoTimeCentiseconds ) {
        return false;
    }
    return writeStatsChallengeSolo( int32_t( centiseconds ) );
}

bool LeaderboardsManager::writeStatsChallengeSoloSpeed() {
    // FUN_00882990
    EventParameters *pEventParameters =
        pOwner->getOwner()->getMissionDescription();
    if ( pEventParameters->getStartChallenge().getValue() == 0 ) {
        const GameMechSpeedGauge *pGauge = static_cast<GameMechSpeedGauge *>(
            pOwner->getComponent( GameMechanism::CS_SpeedGauge ) );
        if ( pGauge == nullptr ) {
            return false;
        }
        if ( pGauge->getTopSpeed() > 0.0f ) {
            return writeStatsChallengeSolo( int32_t(
                uint32_t( pGauge->getTopSpeed() * kCentisecondsPerSecond ) ) );
        }
    } else {
        const GameMechSpeedRadar *pRadar = static_cast<GameMechSpeedRadar *>(
            pOwner->getComponent( GameMechanism::CS_SpeedRadar ) );
        if ( pRadar == nullptr ) {
            return false;
        }
        const float score = float( pRadar->getFinalScoreRaw() );
        if ( kRadarScoreToKmh * score > 0.0f ) {
            return writeStatsChallengeSolo(
                int32_t( uint32_t( score * kRadarScoreScale ) ) );
        }
    }
    return writeStatsChallengeSolo( 0 );
}

bool LeaderboardsManager::writeStatsChallengeSoloRace() {
    // FUN_008828c0
    const GameMechTime *pTime = pOwner->getTimeComponent();
    if ( pTime == nullptr || !( pTime->getFinalTime() > 0.0f ) ) {
        OTDU_LOG_DEBUG( "CLeaderboardsManager::_WriteStatsChallengeSoloRace() "
                        "==> Did not finish, do not write stats\n" );
        return false;
    }
    const uint32_t centiseconds =
        uint32_t( pTime->getFinalTime() * kCentisecondsPerSecond );
    if ( centiseconds == kNoTimeCentiseconds ) {
        OTDU_LOG_DEBUG( "CLeaderboardsManager::_WriteStatsChallengeSoloRace() "
                        "==> Did not finish, do not write stats\n" );
        return false;
    }

    if ( pOwner->isEndlessLoopRace() &&
         pOwner->getComponent( GameMechanism::CS_Eliminator ) != nullptr ) {
        const GameMechRaceHUD *pRaceHud = static_cast<GameMechRaceHUD *>(
            pOwner->getComponent( GameMechanism::CS_RaceHUD ) );
        if ( pRaceHud != nullptr ) {
            GameParticipant *pWinner = pRaceHud->getRankingHead();
            if ( pWinner == nullptr ) {
                OTDU_LOG_DEBUG( "CLeaderboardsManager::_"
                                "WriteStatsChallengeSoloRace() ==> No winner, "
                                "do not write stats\n" );
                return false;
            }
            if ( pWinner->getCarState() !=
                 gpScenaric->getLocalPlayer().getCarState() ) {
                OTDU_LOG_DEBUG( "CLeaderboardsManager::_"
                                "WriteStatsChallengeSoloRace() ==> Eliminated "
                                "before the end, do not write stats\n" );
                return false;
            }
        }
    }
    return writeStatsChallengeSolo( int32_t( centiseconds ) );
}

void LeaderboardsManager::clearParticipants() {
    // FUN_00881040
    participants = Participants();
}

void LeaderboardsManager::snapshotParticipants() {
    // FUN_00881410
    clearParticipants();
    uint32_t count = 0u;
    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer == nullptr || !pPlayer->isActive() ||
             pPlayer->isInLobby() || count >= Participants::kMax ) {
            continue;
        }
        participants.UserIDs[count] = pPlayer->getUserID();
        participants.Slots[count] = i;
        count++;
    }
    participants.Count = count;
    sortParticipantsByUserID();

    P2PPlayer *pGameMaster =
        gpCP2PGameService->getPlayer( gpCP2PGameService->getGameMasterIndex() );
    if ( pGameMaster != nullptr ) {
        localUserID = pGameMaster->getUserID();
    }
}

void LeaderboardsManager::sortParticipantsByUserID() {
    // FUN_00881350
    for ( uint32_t remaining = participants.Count; remaining > 1u;
          remaining-- ) {
        uint32_t maxIndex = 0u;
        uint32_t maxUserID = participants.UserIDs[0];
        for ( uint32_t i = 0u; i < remaining; i++ ) {
            if ( maxUserID < participants.UserIDs[i] ) {
                maxIndex = i;
                maxUserID = participants.UserIDs[i];
            }
        }
        const uint32_t last = remaining - 1u;
        if ( last != maxIndex ) {
            std::swap( participants.UserIDs[last],
                       participants.UserIDs[maxIndex] );
            std::swap( participants.Slots[last], participants.Slots[maxIndex] );
        }
    }
    copyParticipantInfos();
}

void LeaderboardsManager::copyParticipantInfos() {
    // FUN_008812d0
    for ( uint32_t i = 0u; i < participants.Count; i++ ) {
        P2PPlayer *pPlayer =
            gpCP2PGameService->getPlayer( participants.Slots[i] );
        if ( pPlayer == nullptr ) {
            continue;
        }
        participants.Countries[i] = uint32_t( pPlayer->getCountry() );
        participants.Levels[i] = uint32_t( pPlayer->getLevel() );
        strncpy( participants.Nicknames[i], pPlayer->getName(), 16 );
        participants.Nicknames[i][15] = '\0';
    }
}

static bool IsSlotActive( const int32_t slot ) {
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( slot );
    return pPlayer != nullptr && pPlayer->isActive();
}

bool LeaderboardsManager::computeMultiRanks() {
    // FUN_00881a30
    static constexpr float kDisqualifiedPenalty = 100.0f; // DAT_00f41708

    const bool bEndlessLoop = pOwner != nullptr && pOwner->isEndlessLoopRace();
    const bool bInstantChallenge =
        pOwner != nullptr && IsInstantChallengeVsHuman();
    if ( bEndlessLoop ) {
        const GameMechEliminator *pEliminator =
            static_cast<GameMechEliminator *>(
                pOwner->getComponent( GameMechanism::CS_Eliminator ) );
        if ( pEliminator == nullptr ) {
            return false;
        }
        for ( uint32_t i = 0u; i < participants.Count; i++ ) {
            const int32_t slot = participants.Slots[i];
            if ( !IsSlotActive( slot ) ) {
                participants.Ranks[i] = edNetRanking::kDidNotFinishRank;
                OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeMultiRanks()=> "
                                "ELIMINATOR %s is ranked %u (no more "
                                "active)\n",
                                participants.Nicknames[i],
                                participants.Ranks[i] );
                continue;
            }
            participants.Ranks[i] =
                uint8_t( pEliminator->getParticipantRank( slot ) );
            OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeMultiRanks()=> "
                            "ELIMINATOR %s is ranked %u\n",
                            participants.Nicknames[i], participants.Ranks[i] );
        }
        return true;
    }

    if ( !bInstantChallenge ) {
        for ( uint32_t i = 0u; i < participants.Count; i++ ) {
            P2PPlayer *pPlayer =
                gpCP2PGameService->getPlayer( participants.Slots[i] );
            if ( pPlayer == nullptr || !pPlayer->isActive() ) {
                participants.Ranks[i] = edNetRanking::kDidNotFinishRank;
                OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeMultiRanks()=> "
                                "R/S %s is ranked %u (no more active)\n",
                                participants.Nicknames[i],
                                participants.Ranks[i] );
                continue;
            }
            if ( pPlayer->getSessionParams().Penalty == kDisqualifiedPenalty ) {
                participants.Ranks[i] = edNetRanking::kDidNotFinishRank;
                OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeMultiRanks()=> "
                                "R/S %s is ranked %u (penalty)\n",
                                participants.Nicknames[i],
                                participants.Ranks[i] );
                continue;
            }
            participants.Ranks[i] = 0u;
            participants.Scores[i] = pPlayer->getSessionParams().FinalScore;
            OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeMultiRanks()=> R/S "
                            "%s's score is %u\n",
                            participants.Nicknames[i], participants.Scores[i] );
        }

        const bool bHigherIsBetter = theme == GameMechanism::MT_Speed;
        for ( uint32_t i = 0u; i < participants.Count; i++ ) {
            if ( !IsSlotActive( participants.Slots[i] ) ||
                 participants.Ranks[i] == edNetRanking::kDidNotFinishRank ) {
                continue;
            }
            uint8_t rank = 1u;
            for ( uint32_t j = 0u; j < participants.Count; j++ ) {
                if ( i == j || !IsSlotActive( participants.Slots[j] ) ||
                     participants.Ranks[j] ==
                         edNetRanking::kDidNotFinishRank ) {
                    continue;
                }
                const bool bBetter =
                    bHigherIsBetter
                        ? participants.Scores[i] < participants.Scores[j]
                        : participants.Scores[j] < participants.Scores[i];
                if ( bBetter ) {
                    rank++;
                }
            }
            participants.Ranks[i] = rank;
            OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeMultiRanks()=> R/S "
                            "%s is ranked %u\n",
                            participants.Nicknames[i], rank );
        }
        return true;
    }

    const GameMechRaceHUD *pRaceHud = static_cast<GameMechRaceHUD *>(
        pOwner->getComponent( GameMechanism::CS_RaceHUD ) );
    GameParticipant *pWinner =
        ( pRaceHud != nullptr ) ? pRaceHud->getRankingHead() : nullptr;
    if ( pWinner == nullptr || pWinner->getCarState() == nullptr ) {
        return true;
    }
    CarState *pWinnerCar = pWinner->getCarState();
    for ( uint32_t i = 0u; i < participants.Count; i++ ) {
        P2PPlayer *pPlayer =
            gpCP2PGameService->getPlayer( participants.Slots[i] );
        participants.Ranks[i] = edNetRanking::kDidNotFinishRank;
        if ( pPlayer != nullptr && pPlayer->isActive() &&
             pPlayer->getCarState() == pWinnerCar ) {
            participants.Ranks[i] = 1u;
            OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeMultiRanks()=> ICE "
                            "%s is ranked %u\n",
                            participants.Nicknames[i], 1u );
        }
    }
    return true;
}

bool LeaderboardsManager::writeStatsChallengeMulti() {
    // FUN_008826d0
    if ( !computeMultiRanks() ) {
        return false;
    }
    gpOnline->getRankingMultiWriteStatus().reset();

    uint8_t type = edNetRanking::GT_InstantChallenge;
    if ( !IsInstantChallengeVsHuman() ) {
        if ( isMultiChallenge() && theme == GameMechanism::MT_Speed ) {
            type = edNetRanking::GT_MultiSpeed;
        } else if ( isMultiChallenge() ) {
            type = edNetRanking::GT_MultiRace;
        } else {
            return false;
        }
    }

    edNetRanking::MultiWriteRequest request;
    request.Type = type;
    request.LocalUserID = localUserID;
    request.UserID = gpPlayerData->getLoadedSave()->getDriver()->ID;
    request.Count = int32_t( participants.Count );
    for ( uint32_t i = 0u; i < participants.Count; i++ ) {
        request.UserIDs[i] = participants.UserIDs[i];
        request.Ranks[i] = participants.Ranks[i];
        request.Levels[i] = participants.Levels[i];
        request.Countries[i] = participants.Countries[i];
        memcpy( request.Nicknames[i], participants.Nicknames[i],
                edNetRanking::kNicknameLength );
    }
    return gpOnline->getServices().sendRankingWriteMulti(
        gpOnline->getRankingMultiWriteStatus(), request );
}

void LeaderboardsManager::onRaceStarted() {
    // FUN_00882bf0
    if ( !isActive() ) {
        return;
    }
    if ( !IsInstantChallengeVsHuman() &&
         ( !isMultiChallenge() || gpScenaric->getClubChallengeKind() != 0 ||
           !gpOnline->isRankedSession() ) ) {
        return;
    }
    snapshotParticipants();
}

bool LeaderboardsManager::areOthersDone( GameSession *pSession ) const {
    // FUN_008825e0
    if ( !isMultiChallenge() ) {
        return true;
    }
    for ( int32_t i = 0; i < pSession->getNumParticipants(); i++ ) {
        GameParticipant *pParticipant = pSession->getParticipant( i );
        if ( pParticipant != nullptr && pParticipant->isActive() &&
             pParticipant->getState() == GameParticipant::PS_Racing ) {
            return false;
        }
    }
    return true;
}

bool LeaderboardsManager::writeLocalUserStats() {
    // FUN_00882ab0
    if ( bReadFailed ) {
        OTDU_LOG_DEBUG( "CLeaderboardsManager::_WriteLocalUserStats() ==> "
                        "Cannot write stats because read failed!\n" );
        return false;
    }

    const int32_t clubKind = gpScenaric->getClubChallengeKind();
    if ( clubKind == 1 || clubKind == 2 ) {
        OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (club Stats write status)
        return false;
    }
    RankingWriteStatus &status = isMultiChallenge()
                                     ? gpOnline->getRankingMultiWriteStatus()
                                     : gpOnline->getRankingSoloWriteStatus();
    if ( !status.isSuccess() ) {
        if ( status.isFailed() ) {
            bWriteFailed = true;
        }
        if ( currentWriter >= 0 ) {
            return true;
        }
    }

    currentWriter++;
    writeStartIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( uint32_t( currentWriter ) < numWriters ) {
        if ( !( this->*writerQueue[size_t( currentWriter )] )() ) {
            bWriteFailed = true;
        }
    } else {
        bQueueDone = true;
        currentWriter = -1;
    }
    return true;
}

void LeaderboardsManager::showWaitPopup() {
    // FUN_00882dc0
    if ( bWaitPopupShown ) {
        return;
    }
    gpFlashMessageBox->display( kWaitMessageHashcode, kWaitMessageDelay, 0,
                                nullptr, nullptr, true );
    bWaitPopupShown = true;
}

void LeaderboardsManager::writeFinalPlayersStats() {
    // FUN_00882e00
    if ( !isActive() ) {
        return;
    }
    if ( !bAllWritten && !bWriteFailed ) {
        if ( bQueueDone ) {
            OTDU_LOG_DEBUG(
                "CLeaderboardsManager::WriteFinalPlayersStats() ==> "
                "All stats successfully written\n" );
            bAllWritten = true;
            return;
        }
        showWaitPopup();
        if ( !writeLocalUserStats() ) {
            OTDU_LOG_DEBUG(
                "CLeaderboardsManager::WriteFinalPlayersStats() ==> "
                "_WriteLocalUserStats failed\n" );
            bWriteFailed = true;
        }
        return;
    }

    if ( bWaitPopupShown ) {
        gpFlashMessageBox->FUN_0099fbe0();
        bWaitPopupShown = false;
    }

    OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (country flag widget)
}

void LeaderboardsManager::bindResultsTables( MngFlash *pFlashManager,
                                             FlashPlayer *pHud ) {
    // FUN_00882f70
    if ( !isActive() ) {
        return;
    }

    close();
    pMngFlash = pFlashManager;
    filter.pResultsPlayer = pHud;
    if ( pMngFlash == nullptr || pHud == nullptr ) {
        return;
    }

    soloTimeTable.bindResults( &filter, pHud, kSoloResultsPath );
    soloTimeTable.setupChallenge( &filter, 1u );
    pMngFlash->addWidget( soloTimeTable.getID(), &soloTimeTable );

    soloSpeedTable.bindResults( &filter, pHud, kSoloResultsPath );
    soloSpeedTable.setupChallenge( &filter, 2u );
    pMngFlash->addWidget( soloSpeedTable.getID(), &soloSpeedTable );

    soloRaceTable.bindResults( &filter, pHud, kSoloResultsPath );
    soloRaceTable.setupChallenge( &filter, 0u );
    pMngFlash->addWidget( soloRaceTable.getID(), &soloRaceTable );

    multiRaceTable.bindResults( &filter, pHud, kMultiResultsPath );
    multiRaceTable.setupGlobal( &filter, edNetRanking::GT_MultiRace );
    pMngFlash->addWidget( multiRaceTable.getID(), &multiRaceTable );

    multiSpeedTable.bindResults( &filter, pHud, kMultiResultsPath );
    multiSpeedTable.setupGlobal( &filter, edNetRanking::GT_MultiSpeed );
    pMngFlash->addWidget( multiSpeedTable.getID(), &multiSpeedTable );

    FlashRankingTable *pActiveTable = getActiveTable();
    if ( pActiveTable != nullptr ) {
        pActiveTable->setSpotHashcode( spotHashcode );
    }

    pHud->setVariableValueNonLinked(
        "/:IsRankings", ( !bReadFailed && leaderboardID > 0 ) ? "1" : "0" );
}

void LeaderboardsManager::close() {
    // FUN_00882eb0
    if ( bWaitPopupShown ) {
        gpFlashMessageBox->FUN_0099fbe0();
        bWaitPopupShown = false;
    }

    if ( pMngFlash == nullptr || filter.pResultsPlayer == nullptr ) {
        return;
    }

    OTDU_UNIMPLEMENTED_ONCE; // TODO: ONLINE (country flag widget: remove its
                             // draw callbacks FUN_00781630 / FUN_00781610)

    pMngFlash->removeWidget( &soloTimeTable );
    pMngFlash->removeWidget( &soloSpeedTable );
    pMngFlash->removeWidget( &soloRaceTable );
    pMngFlash->removeWidget( &multiRaceTable );
    pMngFlash->removeWidget( &multiSpeedTable );
    pMngFlash = nullptr;
    filter.pResultsPlayer = nullptr;
}
