#pragma once

#include <vector>

#include "ed_net_socket.h"

class edStore;

// SessionMaster freeride matchmaking
struct edNetSessionClientDesc {
    static constexpr uint32_t kExtendedInfoCapacity = 0x2c;
    static constexpr int32_t kNicknameLength = 16;

    edNetAddress Address;                             // +0xb8 / +0xbc
    uint8_t ExtendedInfo[kExtendedInfoCapacity] = {}; // +0xc4
    uint32_t ExtendedInfoSize = 0u;                   // +0xf0
    uint16_t Unknown0 = 0u;                           // +0xf4
    char Nickname[kNicknameLength + 1] = {};          // +0xf8
    uint8_t Unknown1 = 0u;                            // +0x108
    uint32_t Unknown2[4] = {};                        // +0x10c

    void write( edStore &out ) const;
    bool parse( edStore &in );
};

struct edNetGamespyKeys {
    uint64_t GamespyInfos = 0ull;
    edNetAddress PublicAddress;
    edNetAddress PrivateAddress;

    void write( edStore &out ) const;
    bool parse( edStore &in );
};

struct edNetSessionMasterBlackList {
    static constexpr uint32_t kMaxEntries = 16;

    struct Entry {
        uint32_t GameID = 0u;
        float TimeoutRelative = 0.0f;
    };

    Entry Entries[kMaxEntries];
    uint32_t NumEntries = 0u;

    bool contains( const uint32_t gameID ) const;

    void write( edStore &out ) const;
    bool parse( edStore &in );
};

struct edNetSessionFreeRide {
    static constexpr uint32_t kStringLength = 0x20;
    static constexpr uint32_t kKeysSize = 0x80;
    static constexpr uint32_t kMaxExtraSize = 0x578;

    uint64_t ID = 0ull;                    // +0x08
    uint32_t GameID = 0u;                  // +0x78
    edNetAddress HostAddress;              // +0x10 / +0x14 (u32 port)
    char Protocol[kStringLength + 1] = {}; // +0x1c
    char Version[kStringLength + 1] = {};  // +0x3c
    uint8_t NumPlayers = 0u;               // +0x5c
    uint8_t MaxPlayers = 0u;               // +0x60
    uint8_t Level = 0u;                    // +0x260
    float BBox[4] = {};                    // +0x264 minX, minZ, maxX, maxZ
    uint8_t Keys[kKeysSize] = {};          // +0x274
    std::vector<uint8_t> Extra;

    bool setKeys( const edNetGamespyKeys &keys );
    bool getKeys( edNetGamespyKeys &outKeys ) const;
    bool overlaps( const float otherBBox[4] ) const;

    void write( edStore &out ) const;
    bool parse( edStore &in );
};

// coreresquests::createorjoin_extrainfos_ex (FUN_00861760)
struct edNetCreateOrJoinExtraInfos {
    static constexpr uint32_t kNumGroupUserIDs = 8;
    static constexpr uint32_t kNumFriendIDs = 100;

    uint32_t LocalUserID = 0u;
    uint8_t NatType = 0u;
    uint16_t ClientType = 0u;
    uint8_t Language = 0u;
    uint32_t DBCarID = 0u;
    uint8_t Level = 0u;
    uint8_t Reputation = 0u;
    uint32_t GroupUserIDs[kNumGroupUserIDs] = {};
    uint32_t TeamID = 0u;
    uint32_t FilterSubcat = 0u;
    uint32_t FriendIDs[kNumFriendIDs] = {};

    void write( edStore &out ) const;
    bool parse( edStore &in );
};

// coreresquests::gamesession_extra_infos
struct edNetGameSessionExtraInfos {
    struct Member {
        uint8_t NatType = 0u;
        uint32_t UserID = 0u;
        uint16_t ClientType = 0u;
        uint8_t Language = 0u;
        uint32_t DBCarID = 0u;
        uint8_t Level = 0u;
    };

    std::vector<Member> Members;

    void write( edStore &out ) const;
    bool parse( edStore &in );
};

namespace edNetSessionMaster {
    enum eCreateOrJoinError : uint8_t {
        COJ_Failed = 0,
        COJ_Created = 1,
        COJ_Joined = 2,
    };

    enum eNotifyCode : uint8_t {
        NC_GameMasterAccepted = 0x00,
        NC_GameMasterIs = 0xff,
        NC_SessionNotFound = 0xfe,
    };

    // r_createorjoin_freeride_ex
    struct CreateOrJoinFreeRideRequest {
        edNetSessionClientDesc Client;
        edNetSessionMasterBlackList BlackList;
        edNetSessionFreeRide Session;
        bool bHasExtraInfos = false;
        edNetCreateOrJoinExtraInfos ExtraInfos;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_createorjoin_freeride
    struct CreateOrJoinFreeRideReply {
        uint8_t ErrorCode = COJ_Failed;
        bool bHasSession = false;
        edNetSessionFreeRide Session;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_update_freeride
    struct UpdateFreeRideRequest {
        edNetSessionFreeRide Session;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // e_notify
    struct NotifyEvent {
        uint32_t GameID = 0u;
        uint8_t Code = NC_SessionNotFound;
        edNetAddress Address;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_GetSessionInfos
    struct GetSessionInfosRequest {
        uint32_t GameID = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_GetSessionInfos
    struct GetSessionInfosReply {
        uint32_t GameID = 0u;
        bool bHasSession = false;
        edNetSessionFreeRide Session;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_sessiondensity
    struct SessionDensityReply {
        static constexpr uint32_t kMaxBufferSize = 0x578;

        int32_t NumSpots = 0; // +0x2ce3c
        int32_t MaxGames = 0; // +0x2ce38
        std::vector<uint8_t> Buffer;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // e_update_spotdensity_by_id
    struct UpdateSpotDensityEvent {
        uint64_t SpotHashcode = 0ull;
        uint8_t NumPlayers = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // coreresquests::e_request_nat_forward
    struct RequestNatForwardEvent {
        uint32_t GameID = 0u;
        uint32_t UserID = 0u;
        edNetAddress Address;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };
} // namespace edNetSessionMaster
