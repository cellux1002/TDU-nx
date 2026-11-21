#pragma once

#include <cstdint>
#include <vector>

class edStore;

// Ranking leaderboard RPCs
namespace edNetRanking {
    static constexpr int32_t kNicknameLength = 16;
    static constexpr int32_t kMaxRows = 30;
    static constexpr int32_t kMaxMultiPlayers = 8;
    static constexpr uint8_t kDidNotFinishRank = 0x11;

    // Global leaderboard types (r_read_stats_global_* / r_update_stats_multi)
    enum eGlobalType : uint8_t {
        GT_MultiRace = 3,
        GT_MultiSpeed = 4,
        GT_Year = 5,
        GT_Month = 6,
        GT_InstantChallenge = 7,
    };

    // Solo theme written by r_update_stats_solo
    enum eSoloTheme : uint8_t {
        ST_Time = 0,
        ST_Speed = 1,
        ST_Race = 3,
    };

    // FUN_008717a0
    struct Filters {
        uint8_t Mode = 0u; // 0 none, 1 country, 2 level, 3 both
        int32_t Country = 0;
        int32_t Level = 0;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    struct Row {
        int32_t Rank = 0; // 0 = unranked
        uint32_t UserID = 0u;
        char Nickname[kNicknameLength] = {};
        int32_t Country = 0;
        int32_t Level = 0; // index into the level name table DAT_00f946c0
        int32_t Score = 0;
        int32_t CarID = 0; // CarConfig hash (FUN_009a92b0)

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_update_stats_solo(int,byte,longlong,int,int,int,int,string)
    struct SoloWriteRequest {
        uint32_t UserID = 0u;
        uint8_t Theme = ST_Time;
        uint64_t SpotHashcode = 0ull;
        int32_t Region = 0;
        int32_t Level = 0;
        int32_t Score = 0;
        int32_t CarID = 0;
        char Nickname[kNicknameLength + 1] = {};

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_update_stats_multi(byte,int,int,int,array,array,array,array,array)
    struct MultiWriteRequest {
        uint8_t Type = GT_MultiRace;
        uint32_t LocalUserID = 0u;
        uint32_t UserID = 0u;
        int32_t Count = 0;
        uint32_t UserIDs[kMaxMultiPlayers] = {};
        uint8_t Ranks[kMaxMultiPlayers] = {};
        uint32_t Levels[kMaxMultiPlayers] = {};
        uint32_t Countries[kMaxMultiPlayers] = {};
        char Nicknames[kMaxMultiPlayers][kNicknameLength] = {};

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_update_stats_solo(int) / a_update_stats_multi(int)
    struct WriteReply {
        int32_t Value = 0;

        void write( edStore &out, const uint16_t replyID ) const;
        bool parse( edStore &in );
    };

    // r_read_stats_solo_chall_rank(byte,longlong,int,int)
    struct SoloRankRequest {
        uint8_t Type = 0u;
        uint64_t SpotHashcode = 0ull;
        int32_t StartRank = 0;
        int32_t NumRows = kMaxRows;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_read_stats_solo_chall_around(byte,longlong,int,int,int)
    struct SoloAroundRequest {
        uint8_t Type = 0u;
        uint64_t SpotHashcode = 0ull;
        uint32_t UserID = 0u;
        int32_t NumRows = kMaxRows;
        int32_t NumLines = 0;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_read_stats_global_rank(byte,int,int,filters)
    struct GlobalRankRequest {
        uint8_t Type = GT_MultiRace;
        int32_t StartRank = 0;
        int32_t NumRows = kMaxRows;
        Filters Filter;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_read_stats_global_around(byte,int,int,int,filters)
    struct GlobalAroundRequest {
        uint8_t Type = GT_MultiRace;
        uint32_t UserID = 0u;
        int32_t NumRows = kMaxRows;
        int32_t NumLines = 0;
        Filters Filter;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_read_stats_global_users(byte,int,array)
    struct GlobalUsersRequest {
        // Local user + up to 99 friends (FUN_0077b210)
        static constexpr int32_t kMaxUserIDs = 100;

        uint8_t Type = GT_MultiRace;
        std::vector<uint32_t> UserIDs;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_read_stats_solo_chall(SoloChallResultHeader,SoloChallResultRow[])
    // (parser FUN_00871f40)
    struct SoloReply {
        uint64_t Header = 0ull;
        std::vector<Row> Rows;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_read_stats_global(GlobalResultHeader,GlobalResultRow[])
    // (parser FUN_00871ea0)
    struct GlobalReply {
        uint8_t Header = 0u;
        std::vector<Row> Rows;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };
} // namespace edNetRanking
