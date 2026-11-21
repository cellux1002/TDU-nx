#pragma once

#include <string>
#include <vector>

class edStore;

namespace edNetFriends {
    static constexpr uint32_t kMaxFriends = 100;

    enum eRequestError : uint8_t {
        RE_Sent = 0,
        RE_AlreadyFriends = 1,
        RE_UnknownUser = 2,
        RE_Self = 3,
        // The target had already asked: the friendship is created at once.
        RE_Accepted = 4,
        RE_Failed = 5,
    };

    // coreresquests::r_friends_getids
    struct FriendIDsRequest {
        std::vector<uint64_t> XUIDs;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // coreresquests::a_friends_getids
    struct FriendIDsReply {
        struct Entry {
            uint32_t UserID = 0u;
            uint64_t XUID = 0ull;
        };
        std::vector<Entry> Entries;

        void write( edStore &out ) const;
        // FUN_00873670 (reply side)
        bool parse( edStore &in );
    };

    struct Friend {
        uint32_t ProfileID = 0u;
        std::string Nick;
    };

    // OpenTDU::Friends::a_list
    struct ListReply {
        std::vector<Friend> Friends;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };
} // namespace edNetFriends
