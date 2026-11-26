#pragma once

#include <string>
#include <utility>
#include <vector>

class edStore;

namespace edNetNews {
    // The mail heading on the client (MailMessage::Kind): 1, 2, 4 and 6 have
    // a heading text
    enum eKind : uint8_t {
        K_Default = 0,
        K_System = 1,
        K_Kind2 = 2,    // mailed if online op 7 is on
        K_OldClub = 3,  // ignored by the client
        K_Personal = 5, // mailed if online op 9 is on
        K_Club = 6,     // online op 6
    };

    // 0 = empty mailbox slot, 1 = plain, 3 = ranks, 4 = spot, 6 = club
    static constexpr uint8_t kLayoutPlain = 1u;

    static constexpr uint32_t kMaxTitleLength = 0x1f;
    static constexpr uint32_t kMaxTextLength = 0x1ff;
    static constexpr uint32_t kMaxLineLength = 0xfe;
    static constexpr uint32_t kMaxClubNameLength = 0xf;
    static constexpr uint32_t kMaxSenderNameLength = 0x1f;
    static constexpr uint32_t kMaxParamLength = 0x20;
    static constexpr uint32_t kMaxParamListSize = 0x200;
    static constexpr const char *kPositionalParamName = "1";

    struct LocalizedText {
        uint64_t Hashcode = 0ull;
        std::string Text;
        std::vector<std::pair<std::string, std::string>> Params;

        void write( edStore &out, const uint32_t maxLength ) const;
        bool parse( edStore &in, const uint32_t maxLength );
    };

    struct Entry {
        LocalizedText Title;
        LocalizedText Text;
        uint16_t Date = 0u; // PackSaveDate
        uint32_t SenderID = 0u;
        uint8_t Kind = K_Default;
        uint8_t SubKind = 0u;
        std::string Line0;
        std::string Line1;
        uint64_t SpotHashcode = 0ull;
        std::string ClubName;
        std::string SenderName; // club description for SubKind 6 (invites)
        uint32_t TeamID = 0u;
        uint32_t TargetID = 0u; // club level for SubKind 6
        uint32_t NewsID = 0u;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    inline uint16_t
    PackDate( const uint32_t year, const uint32_t month, const uint32_t day ) {
        return uint16_t( 31u * ( month + 12u * ( year % 100u ) ) + day );
    }

    // GetMailLanguageCode: "FR" -> 'F' << 8 | 'R'
    inline uint16_t GetLanguageCode( const char *pLanguage ) {
        if ( pLanguage == nullptr || pLanguage[0] == '\0' ) {
            return 0u;
        }
        return uint16_t( uint8_t( pLanguage[0] ) << 8 |
                         uint8_t( pLanguage[1] ) );
    }

    enum eNotifyType : uint8_t {
        NT_Text = 0,      // shown through the MSG sysvar (64 bytes)
        NT_Localized = 1, // i32 hashcode + sysvars
    };
    static constexpr uint32_t kMaxNotifyTextLength = 0x108;
    static constexpr uint32_t kMaxNotifyNameLength = 0x10;

    void WriteNotifyText( edStore &out, const std::string &text );
    void WriteNotifyLocalized(
        edStore &out,
        const int32_t hashcode,
        const std::vector<std::pair<std::string, std::string>> &sysVars );

    void WriteBuffer( edStore &out, const std::vector<Entry> &entries );
    bool ParseBuffer( edStore &in, std::vector<Entry> &entries );
} // namespace edNetNews
