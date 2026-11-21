#pragma once

#include <string>

#include "online/net/ed_net_socket.h"

class edStore;

// coreresquests::*_replay_stream + TDU TV resources
namespace edNetReplayStream {
    // Every reply byte is "non-zero = success" on the client (setne).
    static constexpr uint8_t kErrorFailed = 0u;
    static constexpr uint8_t kErrorOK = 1u;

    static constexpr const char *kTDUTVPrefix = "TDUTV_";
    static constexpr uint16_t kTDUTVResourceType = 6u;
    static constexpr uint32_t kMaxNameLength = 0x80;
    static constexpr uint32_t kMaxNetClientExtraSize = 0x2c;

    // edNetClient object (FUN_00624b40 writer / FUN_00624bb0 reader)
    void WriteNetClient( edStore &out, const edNetAddress &address );
    bool ParseNetClient( edStore &in, edNetAddress &outAddress );
    // "%u.%u.%u.%u:%u" (FUN_00624a10)
    std::string FormatNetClient( const edNetAddress &address );

    // coreresquests::resource (FUN_00417d60)
    struct Resource {
        std::string Name;
        edNetAddress Owner;
        uint16_t Type = 0u;
        uint32_t Revision = 0u;
        std::string DisplayName;

        void write( edStore &out ) const;
        bool parse( edStore &in );
        uint32_t getStreamID() const;
    };

    void WriteCreate( edStore &out,
                      const uint32_t userID,
                      const char *pUserName,
                      const char *pStreamName,
                      edStore *pPlayerData );
    void WriteOpen( edStore &out,
                    const uint32_t userID,
                    const char *pUserName,
                    const uint32_t streamID,
                    edStore &playerData );
    void WriteReliableAppend( edStore &out,
                              const uint32_t streamID,
                              edStore &message );
    void WriteUnreliableAppend( edStore &out,
                                const uint32_t streamID,
                                edStore &message );
    void WriteClose( edStore &out, const uint32_t streamID );
    void WriteOpenViewer( edStore &out,
                          const uint32_t userID,
                          const char *pUserName,
                          const uint32_t streamID );
    void WriteGetNextResource( edStore &out,
                               const uint32_t currentResourceID,
                               const char *pPrefix,
                               const uint16_t resourceType );
} // namespace edNetReplayStream
