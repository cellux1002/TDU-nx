#pragma once

class edStore;

// UserMap / GPSTracker
namespace edNetGPSTracker {
    static constexpr uint32_t kMaxTrackUsers = 16;
    static constexpr uint32_t kTrackUserNameLength = 16;
    static constexpr int32_t kDensityMapCellsX = 41;
    static constexpr int32_t kDensityMapCellsY = 33;
    static constexpr uint32_t kDensityMapSize =
        kDensityMapCellsX * kDensityMapCellsY;

    // coreresquests::e_update_user
    struct UpdateUserEvent {
        static constexpr uint32_t kGamertagLength = 32;

        uint32_t UserID = 0u;
        uint32_t TeamID = 0u;
        char Gamertag[kGamertagLength + 1] = {};
        uint8_t NatType = 0u;
        uint64_t XUID = 0ull;
        uint16_t ClientType = 0u;
        float X = 0.0f;
        float Z = 0.0f;
        uint32_t Level = 0u;
        uint32_t CarType = 0xffffffffu;
        uint32_t GameID = 0u;
        uint64_t CarCategory = ~0ull;
        uint32_t Locale = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // gpstracker::r_track_users
    struct TrackUsersRequest {
        static constexpr uint32_t kMaxFriendIDs = 100;

        uint16_t ClientType = 0u;
        uint32_t UserID = 0u;
        uint32_t TeamID = 0u;
        uint32_t GameID = 0u;
        uint32_t NumUsers = kMaxTrackUsers;
        float X = 0.0f;
        float Y = 0.0f;
        float Z = 0.0f;
        uint64_t FilterSubcat = 0ull;
        std::vector<uint32_t> FriendIDs;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // gpstracker::a_track_users entry
    struct TrackUser {
        char Name[kTrackUserNameLength] = {}; // +0x00
        float X = 0.0f;                       // +0x10
        float Y = 0.0f;                       // +0x14
        float Z = 0.0f;                       // +0x18
        float W = 0.0f;                       // +0x1c
        uint32_t GameID = 0u;                 // +0x20
        uint8_t NatType = 0u;                 // +0x24
        uint32_t CarID = 0u;                  // +0x28 (u16 on the wire)
        uint32_t Level = 0u;                  // +0x2c (u8 on the wire)
        int32_t UserID = 0;                   // +0x30
        uint64_t XUID = 0ull;                 // +0x38
        uint8_t bFriend = 0u;                 // +0x40
        uint8_t bSameClub = 0u;               // +0x41
        uint8_t bUnreachable = 0u;

        void clear();
    };

    // gpstracker::a_track_users
    struct TrackUsersReply {
        std::vector<TrackUser> Users;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // gpstracker::r_get_density_map_by_level_ex2_plus
    struct DensityMapRequest {
        uint16_t ClientType = 0u;
        uint8_t Level = 0u;
        uint32_t FilterSubcat = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // gpstracker::a_get_density_map_by_level_ex2_plus
    struct DensityMapReply {
        uint8_t Map[kDensityMapSize] = {};
        int32_t Unknown = 0;
        uint32_t NumPlayers = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };
} // namespace edNetGPSTracker
