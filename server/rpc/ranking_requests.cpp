#include "shared.h"
#include "ranking_requests.h"

#include "database/database.h"
#include "rpc/check_requests.h"
#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include <map>
#include <string>

#include "core/ed_store.h"
#include "online/net/ed_net_ranking.h"
#include "online/net/ed_net_rpc.h"

using namespace edNetRanking;

namespace {
    bool IsLowerScoreBetter( const uint8_t theme ) { return theme != ST_Speed; }

    void FillRows( const std::vector<LeaderboardRow> &source,
                   std::vector<Row> &outRows ) {
        outRows.clear();
        for ( const LeaderboardRow &entry : source ) {
            Row row;
            row.Rank = entry.Rank;
            row.UserID = entry.UserID;
            strncpy( row.Nickname, entry.Nick.c_str(), kNicknameLength );
            row.Country = entry.Country;
            row.Level = entry.Level;
            row.CarID = entry.CarID;
            row.Score = entry.Score;
            outRows.push_back( row );
        }
    }

    bool OnUpdateStatsSolo( Server &server, RPCCall &call ) {
        // Client: CSysMessageMgr::RankingWriteSolo FUN_008773b0
        SoloWriteRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }

        WriteReply reply;
        const eCheckVerdict verdict =
            RequestPhysCheck( server, call, request.CarID );
        if ( verdict == eCheckVerdict::CV_Pending ) {
            return false;
        }
        if ( verdict == eCheckVerdict::CV_Failed ) {
            OTDU_LOG_WARN( "r_update_stats_solo rejected by the physics check "
                           "(session %08X)\n",
                           call.Session.SessionID );
            reply.write( call.Reply, edNetRPC::RankingAUpdateStatsSolo() );
            return true;
        }

        Account account;
        // The session's account is trusted over the payload's user id.
        if ( call.Session.AccountID != 0u &&
             server.getDatabase().findAccountByID( call.Session.AccountID,
                                                   account ) &&
             request.Score > 0 ) {
            SoloScore score;
            score.SpotHashcode = request.SpotHashcode;
            score.Theme = request.Theme;
            score.UserID = account.ID;
            score.Nick = account.Nick;
            score.Region = request.Region;
            score.Level = request.Level;
            score.Score = request.Score;
            score.CarID = request.CarID;
            const bool bLowerIsBetter = IsLowerScoreBetter( request.Theme );
            const bool bImproved =
                server.getDatabase().submitSoloScore( score, bLowerIsBetter );
            reply.Value = server.getDatabase().findSoloRank(
                request.SpotHashcode, bLowerIsBetter, account.ID );
            OTDU_LOG_INFO( "r_update_stats_solo: user %u spot %016llx theme %u "
                           "score %d car %d -> %s, rank %d\n",
                           account.ID, (unsigned long long)request.SpotHashcode,
                           request.Theme, request.Score, request.CarID,
                           bImproved ? "new best" : "kept", reply.Value );
        } else {
            OTDU_LOG_WARN( "r_update_stats_solo refused (session %08X, score "
                           "%d)\n",
                           call.Session.SessionID, request.Score );
        }
        reply.write( call.Reply, edNetRPC::RankingAUpdateStatsSolo() );
        return true;
    }

    // A multi race result reported by one participant (every client of the
    // race sends the whole table, retail FUN_008826d0).
    struct RaceReport {
        MultiWriteRequest Table;
        uint32_t ReporterID = 0u;
    };

    // OpenTDU: a race is applied once a majority of its participants sent
    // the same table (user decision L2), within kRaceReportWindowMs.
    struct PendingRace {
        uint64_t FirstReportMs = 0ull;
        std::vector<RaceReport> Reports;
        bool bApplied = false;
    };

    static constexpr uint64_t kRaceReportWindowMs = 60000ull;
    static constexpr uint64_t kRaceKeepMs = 300000ull;
    static constexpr int64_t kMinRatingDelta = 10;   // FUN_00881160
    static constexpr int64_t kMaxRatingDelta = 2100; // 0x834
    static constexpr int64_t kBaseRatingDelta = 111; // 0x6f

    std::map<std::string, PendingRace> gPendingRaces;

    std::string GetRaceKey( const MultiWriteRequest &table ) {
        // The game master's user id + the participants (sorted by user id on
        // the client, FUN_00881350).
        std::string key = std::to_string( table.Type ) + ":" +
                          std::to_string( table.LocalUserID );
        for ( int32_t i = 0; i < table.Count; i++ ) {
            key += ":" + std::to_string( table.UserIDs[i] );
        }
        return key;
    }

    bool IsSameTable( const MultiWriteRequest &a, const MultiWriteRequest &b ) {
        if ( a.Count != b.Count ) {
            return false;
        }
        for ( int32_t i = 0; i < a.Count; i++ ) {
            if ( a.UserIDs[i] != b.UserIDs[i] || a.Ranks[i] != b.Ranks[i] ) {
                return false;
            }
        }
        return true;
    }

    int64_t ComputeRatingDelta( const int64_t rating,
                                const int64_t opponentRating,
                                const bool bLost ) {
        // FUN_00881160 (club ratings)
        const int64_t diff = ( rating > opponentRating )
                                 ? rating - opponentRating
                                 : opponentRating - rating;
        const int64_t scaled = diff * 5 / 10000;
        const bool bStronger = rating >= opponentRating;
        const bool bUpset = bLost ? bStronger : !bStronger;
        const int64_t delta =
            bUpset ? kBaseRatingDelta + scaled : kBaseRatingDelta - scaled;
        return std::min( std::max( delta, kMinRatingDelta ), kMaxRatingDelta );
    }

    // NOTE: Retail compares one team against the other; the N players of a
    // race are rated pairwise (OpenTDU), from the ratings before the race.
    void ApplyRace( Server &server, const MultiWriteRequest &table ) {
        Database &database = server.getDatabase();
        std::vector<int64_t> before( size_t( table.Count ) );
        for ( int32_t i = 0; i < table.Count; i++ ) {
            before[size_t( i )] =
                database.getRating( table.Type, table.UserIDs[i] );
        }
        for ( int32_t i = 0; i < table.Count; i++ ) {
            int64_t rating = before[size_t( i )];
            for ( int32_t j = 0; j < table.Count; j++ ) {
                if ( i == j || table.Ranks[i] == table.Ranks[j] ) {
                    continue;
                }
                const bool bLost = table.Ranks[i] > table.Ranks[j];
                const int64_t delta = ComputeRatingDelta(
                    before[size_t( i )], before[size_t( j )], bLost );
                rating += bLost ? -delta : delta;
            }
            RatingEntry entry;
            entry.UserID = table.UserIDs[i];
            entry.Nick =
                std::string( table.Nicknames[i],
                             strnlen( table.Nicknames[i], kNicknameLength ) );
            entry.Country = int32_t( table.Countries[i] );
            entry.Level = int32_t( table.Levels[i] );
            database.setRating( table.Type, entry, rating );
            OTDU_LOG_INFO(
                "rating type %u: user %u (%s) rank %u %lld -> %lld\n",
                table.Type, entry.UserID, entry.Nick.c_str(), table.Ranks[i],
                (long long)before[size_t( i )], (long long)rating );
        }
    }

    void ExpireRaces( const uint64_t nowMs ) {
        for ( auto it = gPendingRaces.begin(); it != gPendingRaces.end(); ) {
            const uint64_t age = nowMs - it->second.FirstReportMs;
            const bool bExpired = it->second.bApplied
                                      ? age > kRaceKeepMs
                                      : age > kRaceReportWindowMs;
            if ( bExpired && !it->second.bApplied ) {
                OTDU_LOG_INFO( "race %s dropped: no majority (%zu report(s))\n",
                               it->first.c_str(), it->second.Reports.size() );
            }
            it = bExpired ? gPendingRaces.erase( it ) : std::next( it );
        }
    }

    bool OnUpdateStatsMulti( Server &server, RPCCall &call ) {
        // Client: CSysMessageMgr::RankingWriteMulti FUN_00877220
        MultiWriteRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }

        WriteReply reply;
        const uint64_t nowMs = server.getTimeMs();
        ExpireRaces( nowMs );

        // The reporter must be one of the participants.
        bool bParticipant = false;
        for ( int32_t i = 0; i < request.Count; i++ ) {
            bParticipant |= request.UserIDs[i] == call.Session.AccountID;
        }
        if ( call.Session.AccountID == 0u || !bParticipant ) {
            OTDU_LOG_WARN(
                "r_update_stats_multi refused (session %08X, account "
                "%u not in the race)\n",
                call.Session.SessionID, call.Session.AccountID );
            reply.write( call.Reply, edNetRPC::RankingAUpdateStatsMulti() );
            return true;
        }

        const eCheckVerdict verdict = RequestPhysCheck( server, call, -1 );
        if ( verdict == eCheckVerdict::CV_Pending ) {
            return false;
        }
        if ( verdict == eCheckVerdict::CV_Failed ) {
            OTDU_LOG_WARN( "r_update_stats_multi rejected by the physics check "
                           "(session %08X)\n",
                           call.Session.SessionID );
            reply.write( call.Reply, edNetRPC::RankingAUpdateStatsMulti() );
            return true;
        }

        const std::string key = GetRaceKey( request );
        PendingRace &race = gPendingRaces[key];
        if ( race.FirstReportMs == 0ull ) {
            race.FirstReportMs = nowMs;
        }
        reply.Value = 1;
        if ( race.bApplied ) {
            reply.write( call.Reply, edNetRPC::RankingAUpdateStatsMulti() );
            return true;
        }

        bool bAlreadyReported = false;
        for ( const RaceReport &report : race.Reports ) {
            bAlreadyReported |= report.ReporterID == call.Session.AccountID;
        }
        if ( !bAlreadyReported ) {
            RaceReport report;
            report.Table = request;
            report.ReporterID = call.Session.AccountID;
            race.Reports.push_back( report );
        }

        int32_t numAgreeing = 0;
        for ( const RaceReport &report : race.Reports ) {
            numAgreeing += IsSameTable( report.Table, request ) ? 1 : 0;
        }
        OTDU_LOG_INFO(
            "r_update_stats_multi: type %u race %s, report from user "
            "%u, %d/%d agree\n",
            request.Type, key.c_str(), call.Session.AccountID, numAgreeing,
            request.Count );
        if ( numAgreeing * 2 > request.Count ) {
            ApplyRace( server, request );
            race.bApplied = true;
        }
        reply.write( call.Reply, edNetRPC::RankingAUpdateStatsMulti() );
        return true;
    }

    void ReplySolo( Server &server,
                    RPCCall &call,
                    const uint64_t spotHashcode,
                    const int32_t startRank,
                    const int32_t numRows ) {
        SoloReply reply;
        reply.Header = spotHashcode;
        uint8_t theme = 0u;
        if ( server.getDatabase().findSoloTheme( spotHashcode, theme ) ) {
            FillRows( server.getDatabase().readSoloByRank(
                          spotHashcode, IsLowerScoreBetter( theme ), startRank,
                          Min( numRows, kMaxRows ) ),
                      reply.Rows );
        }
        reply.write( call.Reply );
    }

    bool OnReadSoloChallRank( Server &server, RPCCall &call ) {
        // Client: CSysMessageMgr::RankingReadChallByRank FUN_00877a10
        SoloRankRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }
        // NOTE: The read type byte is ignored: a spot implies its theme.
        ReplySolo( server, call, request.SpotHashcode, request.StartRank,
                   request.NumRows );
        return true;
    }

    bool OnReadSoloChallAround( Server &server, RPCCall &call ) {
        // Client: CSysMessageMgr::RankingReadChallByAroundUser FUN_00877910
        SoloAroundRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }
        int32_t startRank = 1;
        uint8_t theme = 0u;
        if ( server.getDatabase().findSoloTheme( request.SpotHashcode,
                                                 theme ) ) {
            const int32_t rank = server.getDatabase().findSoloRank(
                request.SpotHashcode, IsLowerScoreBetter( theme ),
                request.UserID );
            if ( rank > 0 ) {
                startRank = Max( 1, rank - request.NumRows / 2 );
            }
        }
        ReplySolo( server, call, request.SpotHashcode, startRank,
                   request.NumRows );
        return true;
    }

    RatingFilter MakeRatingFilter( const Filters &filters ) {
        // FUN_008717a0: mode = bLevel ? 2 + bCountry : bCountry
        RatingFilter filter;
        filter.bCountry = ( filters.Mode & 1u ) != 0u;
        filter.bLevel = ( filters.Mode & 2u ) != 0u;
        filter.Country = filters.Country;
        filter.Level = filters.Level;
        return filter;
    }

    void ReplyGlobal( RPCCall &call,
                      const uint8_t type,
                      const std::vector<LeaderboardRow> &rows ) {
        GlobalReply reply;
        reply.Header = type;
        FillRows( rows, reply.Rows );
        reply.write( call.Reply );
    }

    // Living-room m_elo board types (MngRankings, FlashRankingTableElo)
    // -> the solo theme they total: 1 time, 0 race, 2 speed.
    bool GetSoloTotalsTheme( const uint8_t type, uint8_t &outTheme ) {
        switch ( type ) {
        case 0:
            outTheme = ST_Race;
            return true;
        case 1:
            outTheme = ST_Time;
            return true;
        case 2:
            outTheme = ST_Speed;
            return true;
        default:
            return false;
        }
    }

    std::vector<LeaderboardRow> ReadGlobalByRank( Database &database,
                                                  const uint8_t type,
                                                  const RatingFilter &filter,
                                                  const int32_t startRank,
                                                  const int32_t numRows ) {
        uint8_t theme = 0u;
        if ( GetSoloTotalsTheme( type, theme ) ) {
            return database.readSoloTotalsByRank( theme,
                                                  IsLowerScoreBetter( theme ),
                                                  filter, startRank, numRows );
        }
        return database.readRatingsByRank( type, filter, startRank, numRows );
    }

    int32_t FindGlobalRank( Database &database,
                            const uint8_t type,
                            const RatingFilter &filter,
                            const uint32_t userID ) {
        uint8_t theme = 0u;
        if ( GetSoloTotalsTheme( type, theme ) ) {
            return database.findSoloTotalsRank(
                theme, IsLowerScoreBetter( theme ), filter, userID );
        }
        return database.findRatingRank( type, filter, userID );
    }

    bool OnReadGlobalRank( Server &server, RPCCall &call ) {
        // Client: CSysMessageMgr::RankingReadGlobalByRank FUN_008776f0
        GlobalRankRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }
        ReplyGlobal( call, request.Type,
                     ReadGlobalByRank( server.getDatabase(), request.Type,
                                       MakeRatingFilter( request.Filter ),
                                       request.StartRank,
                                       Min( request.NumRows, kMaxRows ) ) );
        return true;
    }

    bool OnReadGlobalAround( Server &server, RPCCall &call ) {
        // Client: CSysMessageMgr::RankingReadGlobalAroundUser FUN_008775e0
        GlobalAroundRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }
        const RatingFilter filter = MakeRatingFilter( request.Filter );
        const int32_t rank = FindGlobalRank( server.getDatabase(), request.Type,
                                             filter, request.UserID );
        const int32_t startRank =
            ( rank > 0 ) ? Max( 1, rank - request.NumRows / 2 ) : 1;
        ReplyGlobal( call, request.Type,
                     ReadGlobalByRank( server.getDatabase(), request.Type,
                                       filter, startRank,
                                       Min( request.NumRows, kMaxRows ) ) );
        return true;
    }

    bool OnReadGlobalUsers( Server &server, RPCCall &call ) {
        // Client: CSysMessageMgr::RankingReadGlobalByUsers FUN_008774f0
        GlobalUsersRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }
        uint8_t theme = 0u;
        ReplyGlobal(
            call, request.Type,
            GetSoloTotalsTheme( request.Type, theme )
                ? server.getDatabase().readSoloTotalsByUsers(
                      theme, IsLowerScoreBetter( theme ), request.UserIDs )
                : server.getDatabase().readRatingsByUsers( request.Type,
                                                           request.UserIDs ) );
        return true;
    }
} // namespace

void RegisterRankingRequests( Server &server, ActionService &actions ) {
    actions.registerRPC( edNetRPC::RankingRUpdateStatsSolo(),
                         "Ranking::r_update_stats_solo",
                         [&server]( RPCCall &call ) {
                             return OnUpdateStatsSolo( server, call );
                         } );
    actions.registerRPC( edNetRPC::RankingRUpdateStatsMulti(),
                         "Ranking::r_update_stats_multi",
                         [&server]( RPCCall &call ) {
                             return OnUpdateStatsMulti( server, call );
                         } );
    actions.registerRPC( edNetRPC::RankingRReadSoloChallRank(),
                         "Ranking::r_read_stats_solo_chall_rank",
                         [&server]( RPCCall &call ) {
                             return OnReadSoloChallRank( server, call );
                         } );
    actions.registerRPC( edNetRPC::RankingRReadSoloChallAround(),
                         "Ranking::r_read_stats_solo_chall_around",
                         [&server]( RPCCall &call ) {
                             return OnReadSoloChallAround( server, call );
                         } );
    actions.registerRPC( edNetRPC::RankingRReadGlobalRank(),
                         "Ranking::r_read_stats_global_rank",
                         [&server]( RPCCall &call ) {
                             return OnReadGlobalRank( server, call );
                         } );
    actions.registerRPC( edNetRPC::RankingRReadGlobalAround(),
                         "Ranking::r_read_stats_global_around",
                         [&server]( RPCCall &call ) {
                             return OnReadGlobalAround( server, call );
                         } );
    actions.registerRPC( edNetRPC::RankingRReadGlobalUsers(),
                         "Ranking::r_read_stats_global_users",
                         [&server]( RPCCall &call ) {
                             return OnReadGlobalUsers( server, call );
                         } );
}
