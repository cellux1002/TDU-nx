#pragma once

#include <string>
#include <vector>

class edStore;

// Database::*custom_challenge* (drive-in, docs/drivein_scope.md). Every request
// starts with the sender's user id.
namespace edNetCustomChallenge {
    static constexpr uint32_t kMaxListRecords = 250u; // GMDriveIn list cap
    static constexpr uint32_t kListPageSize = 10u;
    static constexpr uint32_t kMaxCheckpoints = 100u;
    static constexpr uint32_t kMaxListNameLength = 0x3f;
    static constexpr uint32_t kMaxValidNameLength = 0x40;
    static constexpr uint32_t kMaxSetNameLength = 0x1f;
    static constexpr uint32_t kMaxCheckTextLength = 0x31;
    static constexpr uint32_t kMaxFileSize = 0x1fa0; // GMDriveIn IGE slot
    static constexpr uint32_t kSecondsPerDay = 86400u;
    // The uploaded IGE of a user's challenge (one per user)
    static constexpr const char *kFileName = "CUSTCHA";

    enum eGameType : uint32_t {
        GT_TimeAttack = 0,
        GT_Speed = 1,
        GT_Driving = 2,
        GT_Race = 3,
    };

    // Speed / driving scores grow, times shrink
    bool IsLowerScoreBetter( const uint32_t gameType );
    bool IsBetterScore( const uint32_t gameType,
                        const uint32_t score,
                        const uint32_t best );
    // Size cap + MDSC / MDWV header (ParseIGEFile FUN_00801cb0)
    bool IsValidIGEFile( const uint8_t *pData, const size_t size );

    // e_custom_challenge_set FUN_00883e10
    struct SetRequest {
        uint32_t UserID = 0u;
        uint32_t Duration = 0u; // seconds (days * 86400)
        uint32_t Fee = 0u;
        uint32_t Reward = 0u;
        uint32_t Field4 = 0u; // upload list entry +0x90 [?]
        std::string Name;
        uint32_t GameType = 0u;
        uint32_t Field7 = 0u; // MngNetResource +0x1b80 [?]

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_custom_challenge_settime FUN_00883d50
    struct TimeRequest {
        uint32_t UserID = 0u;
        uint32_t ChallengeID = 0u;
        uint32_t Score = 0u;  // ms, or speed * 1000
        uint32_t CarID = 0u;  // current car config id
        uint32_t IGECRC = 0u; // CRC32 of the raced IGE (FUN_00803120)

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_custom_challenge_setcp FUN_00883c70
    struct CheckpointsRequest {
        uint32_t UserID = 0u;
        uint32_t ChallengeID = 0u;
        uint32_t Score = 0u;
        uint32_t CarID = 0u;
        uint32_t Checkpoints[kMaxCheckpoints] = {};
        uint32_t IGECRC = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_custom_challenge_settime / a_custom_challenge_setcp (FUN_008854a0)
    struct TimeReply {
        uint8_t Status = 0u;
        uint32_t BestScore = 0u;
        uint32_t BestDriverID = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_custom_challenge_is_valid (FUN_008854a0): the user's own challenge,
    // read into DriveInData
    struct ValidReply {
        bool bValid = false;
        uint32_t Popularity = 0u;
        std::string Name;
        uint32_t TimeLeft = 0u; // seconds
        uint32_t Fee = 0u;
        uint32_t Reward = 0u;
        uint32_t GameType = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_custom_challenge_list record (GMDriveIn FUN_0079cea0, 0x90 bytes)
    struct ListRecord {
        uint32_t CreatorID = 0u;    // +0x64, owner of the CUSTCHA file
        uint32_t TimeLeft = 0u;     // +0x50, seconds
        uint32_t Fee = 0u;          // +0x48
        uint32_t Reward = 0u;       // +0x4c, the client shows 90 %
        uint32_t BestScore = 0u;    // +0x54
        uint32_t BestDriverID = 0u; // +0x58
        std::string Name;           // +0x00
        uint32_t BestCarID = 0u;    // +0x5c
        uint32_t GameType = 0u;     // +0x60
        uint32_t ChallengeID = 0u;  // +0x44
        bool bFileByID = false;     // +0x68: download "CC%05d" instead
        uint32_t Popularity = 0u;   // +0x6c
        uint64_t CreatorXUID = 0ull;
        uint64_t BestDriverXUID = 0ull;
        uint8_t Hardcore =
            0u; // +0x88: 1 = no Hardcore players, 2 = Hardcore only

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    struct ListReply {
        uint8_t Status = 0u;
        uint32_t Total = 0u;
        std::vector<ListRecord> Records;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_custom_challenge_check record (FUN_008854a0): creator results, kinds
    // 1 and 3 become mails
    struct CheckRecord {
        uint8_t Kind = 0u;
        uint32_t Field1 = 0u;
        uint32_t Field2 = 0u;
        uint32_t Field3 = 0u;
        uint32_t Field4 = 0u; // money, the client shows 90 %
        uint32_t Field5 = 0u;
        std::string Text;
        uint32_t Field7 = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_getdriverinfos (FUN_008854a0 @0x885790): the answer the client keeps in
    // the save (PlayerSave +0x4da58). Only GMDriveIn reads it (driver cards).
    struct DriverInfos {
        static constexpr uint32_t kNameSize = 0x20u;

        uint32_t DriverID = 0u;       // +0x00
        char pName[kNameSize] = {};   // +0x04
        uint32_t Field24 = 0u;        // +0x24 [?]
        uint64_t TeamSpotHash = 0ull; // +0x28 [?] (r_getdriverinfos suffix)
    };

    struct DriverInfosReply {
        uint8_t Status = 0u;
        DriverInfos Infos;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };
} // namespace edNetCustomChallenge
