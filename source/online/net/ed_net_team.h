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
} // namespace edNetTeam
