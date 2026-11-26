#pragma once

#include <string>
#include <vector>

class edStore;

// coreresquests::team_* / club_*
namespace edNetTeam {
    static constexpr int32_t kResultOK = 0;
    static constexpr int32_t kResultFailed = 1;
    static constexpr int32_t kResultNotMember = 6; // DAT_7ad4d7

    static constexpr uint32_t kRightsMember = 1u;
    static constexpr uint32_t kRightsVicePresident = 3u;
    static constexpr uint32_t kRightsPresident = 0xffffffu;

    static constexpr uint32_t kMaxDescriptionLength = 0x1f;
    static constexpr uint32_t kMaxNameLength = 0xf;
    static constexpr uint32_t kMaxListObjectSize = 0x578;   // DAT_8744a4
    static constexpr uint32_t kMaxDetailsObjectSize = 0x80; // DAT_873994

    // "STeamDetails 09/06/2006"
    struct TeamDetails {
        std::string Description; // +0x00 string(0x1f)
        std::string Name;        // +0x20 string(0xf)
        std::string Text2;       // +0x30 string(0xf) [?]
        std::string Text3;       // +0x40 string(0xf) [?]
        uint32_t TeamID = 0u;    // +0x50
        uint32_t Reputation = 0u;
        uint32_t Level = 0u;
        uint32_t Field5C = 0u;        // [?]
        uint32_t Field60 = 0u;        // [?]
        uint64_t SpotHashcode = 0ull; // +0x68 club house spot

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // "STeamMemberDetails 06/07/2006"
    struct TeamMemberDetails {
        uint32_t UserID = 0u;    // +0x00
        uint32_t TeamID = 0u;    // +0x04
        uint64_t Field08 = 0ull; // [? xuid]
        std::string Nickname;    // +0x10 string(0xf)
        std::string Text2;       // +0x20 string(0xf) [?]
        int32_t Field30 = 0;     // GMLiving accept writes 1
        int32_t Field34 = 0;
        uint32_t Rights = kRightsMember; // +0x38
        uint32_t Field3C = 0u;
        uint32_t Field40 = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    struct FriendTeam {
        TeamDetails Team;
        uint32_t UserID = 0u;
        int32_t NumMembers = 0;
    };

    void WriteMemberList( edStore &out,
                          const std::vector<TeamMemberDetails> &members );
    bool ParseMemberList( edStore &in,
                          const int32_t count,
                          std::vector<TeamMemberDetails> &outMembers );
    void WriteFriendTeams( edStore &out, const std::vector<FriendTeam> &teams );
    bool ParseFriendTeams( edStore &in,
                           const int32_t count,
                           std::vector<FriendTeam> &outTeams );

    static constexpr int32_t kDefaultClubScore = 20000000;
    static constexpr int64_t kMinClubRatingDelta = 10;
    static constexpr int64_t kMaxClubRatingDelta = 2100;

    uint64_t ComputeClubRatingDelta( const bool bTheyWereBetter,
                                     const uint64_t mine,
                                     const uint64_t theirs );
    static constexpr uint32_t kMaxStatsMemberRows = 16u;
    static constexpr uint32_t kMaxStatsTeamRows = 20u;

    struct StatsTeamFilter {
        static constexpr uint8_t kByCountry = 1u << 0;
        static constexpr uint8_t kByLevel = 1u << 1;

        uint8_t Mode = 0u;
        uint32_t Country = 0u;
        uint32_t LevelMin = 0u;
        uint32_t LevelMax = 0u;

        void write( edStore &out ) const;
        void parse( edStore &in );
    };

    // r_stats_team_list: u32 start rank, u32 count, filter
    // r_stats_team_around: u32 team id, u32 count, filter
    struct StatsTeamRequest {
        uint32_t StartOrTeam = 0u;
        uint32_t Count = 0u;
        StatsTeamFilter Filter;

        void write( edStore &out ) const;
        void parse( edStore &in );
    };

    struct StatsTeamRow {
        std::string Name; // string(16)
        uint32_t TeamID = 0u;
        uint32_t Level = 0u;
        uint32_t Country = 0u;
        int32_t Score = kDefaultClubScore;
        uint32_t SortKey = 0u;
        uint32_t Rank = 0u;
    };

    struct StatsTeamReply {
        uint8_t Header = 0u;
        std::vector<StatsTeamRow> Rows;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    struct StatsMemberRow {
        uint32_t UserID = 0u;
        uint32_t Level = 0u;
        int32_t Score = kDefaultClubScore;
        std::string Name; // string(16)
        uint32_t Unknown1C = 0u;
        uint64_t Xuid = 0ull;
    };

    // r_stats_member_set_score (FUN_00872c10)
    struct StatsMemberScoreUpdate {
        uint32_t TeamID = 0u;
        uint32_t UserID = 0u;
        uint32_t Level = 0u;
        uint32_t Rating = 0u;

        void write( edStore &out ) const;
        void parse( edStore &in );
    };

    // r_stats_team_set_score (FUN_00873180)
    struct StatsTeamScoreUpdate {
        std::string Name;
        uint32_t TeamID = 0u;
        uint32_t Level = 0u;
        uint32_t Region = 0u;
        uint32_t Rating = 0u;

        void write( edStore &out ) const;
        void parse( edStore &in );
    };

    // a_stats_member_list(xuid)
    struct StatsMemberReply {
        uint32_t Header = 0u;
        std::vector<StatsMemberRow> Rows;

        void write( edStore &out ) const;
        bool parse( edStore &in, const bool bWithXuid = true );
    };
} // namespace edNetTeam
