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
#include "player_data/achievement_checks.h"
#include "player_data/saved_extra_challenges.h"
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
      unknown0x2ab4( 0 ),
      localTeamAround(),
      remoteTeamAround(),
      bRemoteTeamRequested( false ),
      clubStatsFilter() {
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

bool LeaderboardsManager::areStatsRead() {
    // FUN_008817c0
    const int32_t clubKind = gpScenaric->getClubChallengeKind();
    if ( clubKind == 2 ) {
        localTeamAround.reset();
        remoteTeamAround.reset();
        bRemoteTeamRequested = false;
        const uint32_t teamID =
            gpPlayerData->getLoadedSave()->getDriver()->TeamID;
        const bool bSent = gpOnline->getServices().sendStatsTeamAround(
            localTeamAround, teamID, 1u, clubStatsFilter );
        if ( !bSent ) {
            OTDU_LOG_DEBUG( "CLeaderboardsManager::AreStatsRead(INTERCLUB) ==> "
                            "could not read stats for local team: %u\n",
                            teamID );
        }
        return bSent;
    }
    if ( clubKind == 1 ) {
        return gpOnline->getServices().sendStatsMemberList(
            gpOnline->getClubMemberListResult(),
            gpPlayerData->getLoadedSave()->getDriver()->TeamID );
    }
    return true;
}

bool LeaderboardsManager::areStatsReadInterclub() {
    // FUN_008818f0
    if ( bReadFailed ) {
        return true;
    }
    const int32_t clubKind = gpScenaric->getClubChallengeKind();
    if ( clubKind == 1 ) {
        const ClubMemberListResult &members =
            gpOnline->getClubMemberListResult();
        if ( members.isSuccess() ) {
            return true;
        }
        if ( !members.isFailed() ) {
            return false;
        }
        bReadFailed = true;
        return true;
    }
    if ( clubKind != 2 ) {
        return true;
    }

    bool bDone = false;
    if ( !localTeamAround.isSuccess() || bRemoteTeamRequested ) {
        if ( localTeamAround.isFailed() ) {
            OTDU_LOG_DEBUG( "CLeaderboardsManager::AreStatsRead(INTERCLUB) ==> "
                            "Stat read for Local Team failed!\n" );
            bReadFailed = true;
            bDone = true;
        }
    } else {
        const uint32_t opponentID =
            gpOnline->getClubChallengeContext().OpponentClubID;
        if ( opponentID != 0u &&
             gpOnline->getServices().sendStatsTeamAround(
                 remoteTeamAround, opponentID, 1u, clubStatsFilter ) ) {
            bRemoteTeamRequested = true;
        } else {
            OTDU_LOG_DEBUG( "CLeaderboardsManager::AreStatsRead(INTERCLUB) ==> "
                            "could not read stats for remote team: %u\n",
                            opponentID );
            bReadFailed = true;
            bDone = true;
        }
    }
    if ( remoteTeamAround.isSuccess() ) {
        return true;
    }
    if ( remoteTeamAround.isFailed() ) {
        OTDU_LOG_DEBUG( "CLeaderboardsManager::AreStatsRead(INTERCLUB) ==> "
                        "Stat read for Remote Team failed!\n" );
        bReadFailed = true;
        bDone = true;
    }
    return bDone;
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
    gpOnline->getClubTeamWriteStatus().reset();
    gpOnline->getClubMemberWriteStatus().reset();

    if ( !IsInstantChallengeVsHuman() ) {
        const int32_t clubKind = gpScenaric->getClubChallengeKind();
        if ( clubKind == 2 ) {
            OTDU_LOG_DEBUG(
                "CLeaderboardsManager::_PrepareWriteStats() => InterClub\n" );
            queueWriter( &LeaderboardsManager::writeStatsClubInter );
            return true;
        }
        if ( clubKind == 1 ) {
            OTDU_LOG_DEBUG(
                "CLeaderboardsManager::_PrepareWriteStats() => IntraClub\n" );
            queueWriter( &LeaderboardsManager::writeStatsClubIntra );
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

static uint64_t GetClubMemberRating( const P2PPlayer *pPlayer ) {
    // FUN_008815b0
    static constexpr uint64_t kDefaultRating = edNetTeam::kDefaultClubScore;
    if ( gpScenaric->getClubChallengeKind() != 1 ) {
        return kDefaultRating;
    }
    const ClubMemberListResult &members = gpOnline->getClubMemberListResult();
    if ( !members.isSuccess() ) {
        return kDefaultRating;
    }
    for ( const edNetTeam::StatsMemberRow &row : members.getReply().Rows ) {
        if ( row.UserID == pPlayer->getUserID() ) {
            return uint64_t( uint32_t( row.Score ) );
        }
    }
    return kDefaultRating;
}

uint64_t LeaderboardsManager::computeClubRating( const int32_t localSlot ) {
    // FUN_00881e70
    static constexpr float kDisqualifiedPenalty = 100.0f; // DAT_00f41708

    P2PPlayer *pLocal = gpCP2PGameService->getPlayer( localSlot );
    const bool bLocalOut =
        pLocal->getSessionParams().Penalty == kDisqualifiedPenalty;
    CarState *pLocalCar = pLocal->getCarState();

    bool bEliminator = pOwner != nullptr && pOwner->isEndlessLoopRace();
    const bool bInstantChallenge = pOwner != nullptr &&
                                   gpScenaric->isInstantChallenge() &&
                                   !gpScenaric->getICEChallengers()[0].bBot;
    const GameMechEliminator *pEliminator = nullptr;
    int32_t localPosition = -1;
    if ( bEliminator ) {
        pEliminator = static_cast<GameMechEliminator *>(
            pOwner->getComponent( GameMechanism::CS_Eliminator ) );
        if ( pEliminator == nullptr ) {
            bEliminator = false;
        } else {
            localPosition = pEliminator->getParticipantRank( localSlot );
        }
    }

    bool bWinnerKnown = false;
    CarState *pWinnerCar = nullptr;
    if ( bInstantChallenge ) {
        const GameMechRaceHUD *pRaceHud = static_cast<GameMechRaceHUD *>(
            pOwner->getComponent( GameMechanism::CS_RaceHUD ) );
        GameParticipant *pWinner =
            ( pRaceHud != nullptr ) ? pRaceHud->getRankingHead() : nullptr;
        if ( pWinner != nullptr ) {
            pWinnerCar = pWinner->getCarState();
            if ( pLocalCar != nullptr && pWinnerCar != nullptr ) {
                bWinnerKnown = true;
                pLocal->getSessionParams().FinalScore =
                    ( pLocalCar != pWinnerCar ) ? 2u : 1u;
            }
        }
    }

    const uint64_t startRating = GetClubMemberRating( pLocal );
    uint64_t rating = startRating;
    for ( int32_t slot = 0; slot < CP2PGameService::kMaxPlayers; slot++ ) {
        P2PPlayer *pOther = gpCP2PGameService->getPlayer( slot );
        if ( slot == localSlot || pOther == nullptr || !pOther->isActive() ) {
            continue;
        }
        GameParticipantOffline::SessionParams &other =
            pOther->getSessionParams();
        const bool bOtherIn = other.Penalty != kDisqualifiedPenalty;
        bool bTheyWereBetter = false;
        if ( bEliminator ) {
            bTheyWereBetter =
                pEliminator->getParticipantRank( slot ) < localPosition;
        } else if ( bWinnerKnown ) {
            const bool bOtherWon = pOther->getCarState() == pWinnerCar;
            other.FinalScore = bOtherWon ? 1u : 2u;
            bTheyWereBetter = bOtherWon;
        } else if ( bOtherIn && bLocalOut ) {
            bTheyWereBetter = true;
        } else {
            const uint32_t mine = pLocal->getSessionParams().FinalScore;
            const bool bOtherScoredBetter = ( theme == GameMechanism::MT_Speed )
                                                ? mine < other.FinalScore
                                                : other.FinalScore < mine;
            bTheyWereBetter = bOtherScoredBetter && bOtherIn;
        }

        if ( !bOtherIn && bLocalOut ) {
            OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeRatings() ==> both "
                            "%s and me %s eliminated\n",
                            pOther->getName(), pLocal->getName() );
            continue;
        }
        if ( !bEliminator &&
             other.FinalScore == pLocal->getSessionParams().FinalScore ) {
            continue;
        }
        const uint64_t delta = edNetTeam::ComputeClubRatingDelta(
            bTheyWereBetter, startRating, GetClubMemberRating( pOther ) );
        if ( bTheyWereBetter ) {
            rating -= delta;
            OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeRatings() ==> %s "
                            "better than me %s, SUB %llu\n",
                            pOther->getName(), pLocal->getName(),
                            static_cast<unsigned long long>( delta ) );
        } else {
            rating += delta;
            OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeRatings() ==> %s "
                            "worse than me %s, ADD %llu\n",
                            pOther->getName(), pLocal->getName(),
                            static_cast<unsigned long long>( delta ) );
        }
    }
    return rating;
}

bool LeaderboardsManager::writeStatsClubIntra() {
    // FUN_00882220
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    const int32_t level = pSave->getAchievements()->getPlayerLevel();
    const Driver *pDriver = pSave->getDriver();
    char nickname[16];
    strncpy( nickname, pDriver->Nickname, sizeof( nickname ) - 1 );
    nickname[sizeof( nickname ) - 1] = '\0';

    gpOnline->getClubMemberWriteStatus().reset();
    edNetTeam::StatsMemberScoreUpdate update;
    update.Rating = uint32_t(
        computeClubRating( gpCP2PGameService->getLocalPlayerIndex() ) );
    update.UserID = pDriver->ID;
    update.TeamID = pDriver->TeamID;
    update.Level = uint32_t( level );
    const bool bSent = gpOnline->getServices().sendStatsMemberSetScore(
        gpOnline->getClubMemberWriteStatus(), update );
    OTDU_LOG_DEBUG( "CLeaderboardsManager::_WriteStatsClubIntra(%s rating=%u "
                    "team=%u level=%u)\n",
                    nickname, update.Rating, update.TeamID, update.Level );
    return bSent;
}

static const uint32_t *GetClubRoster( const bool bHostSide ) {
    const ClubChallengeContext &context = gpOnline->getClubChallengeContext();
    return bHostSide ? context.HostSideUserIDs : context.JoinSideUserIDs;
}

static bool IsInClubRoster( const uint32_t *pRoster, const uint32_t userID ) {
    for ( int32_t i = 0; i < ClubChallengeContext::kMaxGroupUsers; i++ ) {
        if ( pRoster[i] == userID ) {
            return true;
        }
    }
    return false;
}

uint32_t LeaderboardsManager::getClubFinalScore( const int32_t mechTheme,
                                                 const bool bEliminator,
                                                 const bool bHostSide ) {
    // FUN_00881610
    static constexpr float kDisqualifiedPenalty = 100.0f; // DAT_00f41708
    static constexpr uint32_t kNoTime = 720000u;
    static constexpr uint32_t kNoPosition = 16u;

    const char *pSide = bHostSide ? "host" : "join";
    const uint32_t *pRoster = GetClubRoster( bHostSide );
    const GameMechEliminator *pEliminator =
        bEliminator ? static_cast<GameMechEliminator *>(
                          pOwner->getComponent( GameMechanism::CS_Eliminator ) )
                    : nullptr;
    uint32_t total = 0u;
    uint32_t numScores = 0u;
    for ( int32_t slot = 0; slot < CP2PGameService::kMaxPlayers; slot++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( slot );
        if ( pPlayer == nullptr || !pPlayer->isActive() ||
             !IsInClubRoster( pRoster, pPlayer->getUserID() ) ) {
            continue;
        }
        if ( !bEliminator ) {
            const GameParticipantOffline::SessionParams &params =
                pPlayer->getSessionParams();
            const uint32_t score = params.FinalScore;
            if ( score != 0xffffffffu &&
                 params.Penalty != kDisqualifiedPenalty ) {
                total += score;
                numScores++;
            }
            OTDU_LOG_DEBUG( "CLeaderboardsManager::_GetClubFinalScore(SR, %s) "
                            "==> player %u(%s) score %u\n",
                            pSide, slot, pPlayer->getName(), score );
        } else {
            const int32_t position = pEliminator->getParticipantRank( slot );
            if ( position != -1 ) {
                total += uint32_t( position );
                numScores++;
            }
            OTDU_LOG_DEBUG( "CLeaderboardsManager::_GetClubFinalScore(ELIM, "
                            "%s) ==> player %u(%s) pos %d\n",
                            pSide, slot, pPlayer->getName(), position );
        }
    }
    OTDU_LOG_DEBUG(
        "CLeaderboardsManager::_GetClubFinalScore(%s) ==> nb_scores = %u\n",
        pSide, numScores );
    if ( numScores == 0u ) {
        if ( bEliminator ) {
            return kNoPosition;
        }
        return ( mechTheme != GameMechanism::MT_Speed ) ? kNoTime : 0u;
    }
    return total / numScores;
}

bool LeaderboardsManager::haveToWriteInterClubStats() const {
    // FUN_008814e0
    OTDU_LOG_DEBUG( "CLeaderboardsManager::_HaveToWriteInterClubStats()\n" );
    const uint32_t *pRoster =
        GetClubRoster( gpOnline->getClubChallengeContext().bHostSide );
    for ( int32_t slot = 0; slot < gpCP2PGameService->getLocalPlayerIndex();
          slot++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( slot );
        if ( pPlayer != nullptr && pPlayer->isActive() &&
             IsInClubRoster( pRoster, pPlayer->getUserID() ) ) {
            OTDU_LOG_DEBUG( "CLeaderboardsManager::_HaveToWriteInterClubStats()"
                            " ==> Someone else will write\n" );
            return false;
        }
    }
    OTDU_LOG_DEBUG( "CLeaderboardsManager::_HaveToWriteInterClubStats() ==> "
                    "We have to write stats\n" );
    return true;
}

static uint32_t GetAroundTeamScore( const ClubTeamListResult &result,
                                    const uint32_t teamID ) {
    const auto &rows = result.getReply().Rows;
    if ( rows.size() == 1u && rows[0].TeamID == teamID ) {
        return uint32_t( rows[0].Score );
    }
    return uint32_t( edNetTeam::kDefaultClubScore );
}

uint32_t
LeaderboardsManager::computeClubRatingInter( const int32_t mechTheme ) {
    // FUN_00883200
    if ( !localTeamAround.isSuccess() || !remoteTeamAround.isSuccess() ) {
        OTDU_LOG_DEBUG(
            "\nCLeaderboardsManager::_ComputeRatingsInterClub() ==> "
            "Stats have not been read so we do not write\n" );
        return 0u;
    }

    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    const Driver *pDriver = pSave->getDriver();
    const ClubChallengeContext &context = gpOnline->getClubChallengeContext();
    uint32_t rating = GetAroundTeamScore( localTeamAround, pDriver->TeamID );
    const uint32_t otherRating =
        GetAroundTeamScore( remoteTeamAround, context.OpponentClubID );
    OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeRatingsInterClub() ==> "
                    "my_team_last = %u other_team_last = %u\n",
                    rating, otherRating );

    const bool bEliminator =
        pOwner != nullptr && pOwner->isEndlessLoopRace() &&
        pOwner->getComponent( GameMechanism::CS_Eliminator ) != nullptr;
    const uint32_t mine =
        getClubFinalScore( mechTheme, bEliminator, context.bHostSide );
    const uint32_t theirs =
        getClubFinalScore( mechTheme, bEliminator, !context.bHostSide );
    bool bTheyWereBetter = false;
    if ( bEliminator ) {
        bTheyWereBetter = theirs < mine;
        OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeRatingsInterClub() ==> "
                        "my_pos = %u  other_pos = %u\n",
                        mine, theirs );
    } else if ( mechTheme == GameMechanism::MT_Speed ) {
        bTheyWereBetter = mine < theirs;
        OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeRatingsInterClub() ==> "
                        "my_speed = %u  other_speed = %u\n",
                        mine, theirs );
    } else {
        bTheyWereBetter = theirs < mine;
        OTDU_LOG_DEBUG( "CLeaderboardsManager::_ComputeRatingsInterClub() ==> "
                        "my_time = %u  other_time = %u\n",
                        mine, theirs );
    }

    SavedExtraChallenges *pCounters = pSave->getExtraChallenges();
    if ( mine == theirs ) {
        pCounters->addCounter( CounterIndex( 0xf1d4 ), 1 );
        OTDU_LOG_DEBUG(
            "\nCLeaderboardsManager::_ComputeRatingsInterClub() ==> "
            "%s and us %s have same score\n",
            context.OpponentClubName, pDriver->ClubName );
    } else {
        const uint32_t delta = uint32_t( edNetTeam::ComputeClubRatingDelta(
            bTheyWereBetter, rating, otherRating ) );
        if ( bTheyWereBetter ) {
            pCounters->addCounter( CounterIndex( 0xf1d4 ), 1 );
            rating -= delta;
            OTDU_LOG_DEBUG( "\nCLeaderboardsManager::_ComputeRatingsInterClub()"
                            " ==> %s better than us %s, SUB %u\n",
                            context.OpponentClubName, pDriver->ClubName,
                            delta );
        } else {
            pCounters->addCounter( CounterIndex( 0xf1d0 ), 1 );
            rating += delta;
            OTDU_LOG_DEBUG( "\nCLeaderboardsManager::_ComputeRatingsInterClub()"
                            " ==> %s worse than us %s, ADD %u\n",
                            context.OpponentClubName, pDriver->ClubName,
                            delta );
        }
    }
    pSave->getAchievements()->notify( ACF_Challenge | ACF_Road | ACF_Collection,
                                      false );
    return rating;
}

bool LeaderboardsManager::writeStatsClubInter() {
    // FUN_00883480
    const uint32_t rating = computeClubRatingInter( theme );
    if ( !haveToWriteInterClubStats() || rating == 0u ) {
        return false;
    }
    const Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    const ClubChallengeContext &context = gpOnline->getClubChallengeContext();
    gpOnline->getClubTeamWriteStatus().reset();
    edNetTeam::StatsTeamScoreUpdate update;
    update.Name = pDriver->ClubName;
    update.TeamID = pDriver->TeamID;
    update.Level = context.TeamLevel;
    update.Region = context.TeamField60;
    update.Rating = rating;
    const bool bSent = gpOnline->getServices().sendStatsTeamSetScore(
        gpOnline->getClubTeamWriteStatus(), update );
    OTDU_LOG_DEBUG( "CLeaderboardsManager::_WriteStatsClubInter(%s rating=%u "
                    "region=%u level=%u)\n",
                    update.Name.c_str(), rating, update.Region, update.Level );
    return bSent;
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
    RankingRequest *pStatus = nullptr;
    if ( clubKind == 2 ) {
        pStatus = &gpOnline->getClubTeamWriteStatus();
    } else if ( clubKind == 1 ) {
        pStatus = &gpOnline->getClubMemberWriteStatus();
    } else if ( isMultiChallenge() ) {
        pStatus = &gpOnline->getRankingMultiWriteStatus();
    } else {
        pStatus = &gpOnline->getRankingSoloWriteStatus();
    }
    RankingRequest &status = *pStatus;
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
