#pragma once

#include <string>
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

// Client-side game IDs to avoid
class edNetSessionBlackListTable {
public:
    void clear();
    bool add( const uint32_t gameID, const float durationSeconds );
    void refresh( const float nowSeconds );
    void build( edNetSessionMasterBlackList &out,
                const float nowSeconds ) const;

private:
    uint32_t gameIDs[edNetSessionMasterBlackList::kMaxEntries] = {};
    float expirySeconds[edNetSessionMasterBlackList::kMaxEntries] = {};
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

struct edNetSessionTDU {
    static constexpr uint32_t kStringLength = 0x20;
    static constexpr uint32_t kPasswordLength = 16;

    enum eGameState : uint8_t {
        GS_InProgress = 0, // "IN PROGRESS"
        GS_Waiting = 1,    // "Waiting" (set on create, FUN_00752390)
    };

    enum eRaceMode : uint8_t {
        RM_Challenge = 0,
        RM_FreeRide = 1,
        RM_InterClub = 2,
        RM_IntraClub = 3,
    };

    uint32_t GameID = 0u;                    // +0x78 (client generated)
    edNetAddress HostAddress;                // +0x10 / +0x14
    edNetAddress PrivateAddress;             // CExtendedInfoGamespy private
    char Protocol[kStringLength + 1] = {};   // +0x1c
    char Version[kStringLength + 1] = {};    // +0x3c
    char HostName[kStringLength + 1] = {};   // QR2 hostname
    uint8_t NumPlayers = 0u;                 // +0x5c
    uint8_t MaxPlayers = 0u;                 // +0x60
    uint8_t RaceMode = RM_Challenge;         // QR2 RaceMode
    bool bPrivate = false;                   // QR2 Private
    bool bRanked = false;                    // QR2 Ranked
    bool bHardcore = false;                  // QR2 Hardcore
    uint8_t GameState = 0u;                  // +0x64 (1 waiting, 0 in progress)
    int32_t ClubReservation = 0;             // +0x70 (1 = club members only)
    char Password[kPasswordLength + 1] = {}; // QR2 Id (never listed)
    uint32_t ClubID = 0u;                    // QR2 Club
    uint64_t SpotHashcode = 0ull;            // QR2 SpotH/L (+0x270)
    int32_t Theme = 0;                       // QR2 Theme
    int32_t TypeMin = 0;                     // QR2 TypeMin..LvlMax
    int32_t TypeMax = 0;
    int32_t CategoryMin = 0;
    int32_t CategoryMax = 0;
    uint64_t BrandMin = 0ull;
    uint64_t BrandMax = 0ull;
    int32_t ModelMin = 0;
    int32_t ModelMax = 0;
    int32_t LevelMin = 0;
    int32_t LevelMax = 0;
    int32_t DrivingRules = 0;   // QR2 DrvRules
    int32_t Collisions = 0;     // +0x2b8 "Lcol" (QR2 Coll)
    int32_t EntryFee = 0;       // +0x2bc (games list "fee" column)
    int32_t DrivingAids = 0;    // +0x2c0 "LDrA"
    bool bOffroad = false;      // +0x2c4 "Lofr"
    bool bSetting0x2c5 = false; // +0x2c5

    void write( edStore &out ) const;
    bool parse( edStore &in );
};

struct edNetChallengeSearchFilter {
    enum eSearchKind : uint8_t {
        SK_Challenge = 0,
        SK_IntraClub = 1,
        SK_InterClub = 2,
        SK_ByID = 3,
    };

    uint8_t Kind = SK_Challenge;
    uint8_t RaceMode = edNetSessionTDU::RM_Challenge;
    bool bPrivate = false;
    char Password[edNetSessionTDU::kPasswordLength + 1] = {};
    bool bRanked = false;
    bool bHardcore = false;
    bool bByTheme = false; // enumerate desc byte 4
    int32_t Theme = 0;
    uint64_t SpotHashcode = 0ull;
    bool bAnyCollisions = true; // enumerate desc byte 5
    int32_t Collisions = 0;
    uint32_t ClubID = 0u;
    char Protocol[edNetSessionTDU::kStringLength + 1] = {};
    char Version[edNetSessionTDU::kStringLength + 1] = {};
    uint32_t GameID = 0u; // SK_ByID

    bool matches( const edNetSessionTDU &session ) const;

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

    enum eChallengeError : uint8_t {
        CE_Failed = 0,
        CE_OK = 1,
        CE_Full = 2,
        CE_NotFound = 3,
        CE_BadPassword = 4,
        CE_Duplicate = 5,
    };

    // r_Create(object)
    struct CreateRequest {
        edNetSessionTDU Session;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_Create(byte,uint,object=NULL)
    struct CreateReply {
        uint8_t ErrorCode = CE_Failed;
        uint32_t GameID = 0u;
        bool bHasSession = false;
        edNetSessionTDU Session;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // OpenTDU::SessionMaster::r_search_ex(object filter,uint max)
    struct SearchRequest {
        edNetChallengeSearchFilter Filter;
        uint32_t MaxResults = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_Search(uint,object)
    struct SearchReply {
        static constexpr uint32_t kMaxResults = 64;
        static constexpr uint32_t kMaxMembers = 16;

        struct Row {
            edNetSessionTDU Session;
            std::vector<std::string> Members;
        };

        std::vector<Row> Rows;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_JoinFree(object client,object sessiondesc,object blacklist)
    struct JoinFreeRequest {
        edNetSessionClientDesc Client;
        edNetSessionTDU Session; // GameID + Password
        edNetSessionMasterBlackList BlackList;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // a_JoinFree(byte,uint,object=NULL)
    struct JoinFreeReply {
        uint8_t ErrorCode = CE_Failed;
        uint32_t GameID = 0u;
        bool bHasSession = false;
        edNetSessionTDU Session; // host public / private addresses

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_update(uint,ushort,uint)
    struct UpdateRequest {
        uint32_t GameID = 0u;
        uint16_t NumPlayers = 0u;
        uint32_t GameState = 0u;
        bool bHasRules = false;
        int32_t Collisions = 0;
        int32_t DrivingAids = 0;
        int32_t DrivingRules = 0;
        bool bOffroad = false;
        bool bSetting0x2c5 = false;
        // QR2 SpotH/L + Theme (FUN_00866140)
        bool bHasSpot = false;
        uint64_t SpotHashcode = 0ull;
        int32_t Theme = 0;
        // QR2 Clubstatus (FUN_00631250, edNetSessionTDU::ClubReservation)
        bool bHasClubStatus = false;
        int32_t ClubStatus = 0;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // r_Delete(uint)
    struct DeleteRequest {
        uint32_t GameID = 0u;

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
