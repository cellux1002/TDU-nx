#pragma once

#include <array>
#include <deque>
#include <mutex>
#include <vector>

#include "online/p2p_net_stats.h"

class edStore;

class IReplayStreamListener {
public:
    virtual ~IReplayStreamListener() {}

    virtual void onReplayStreamOpened( const int32_t error ) = 0;
    virtual void onReplayStreamCreated( const int32_t error ) = 0;
    virtual void onReplayStreamClosed( const int32_t error ) = 0;
};

class ReplayServerManager {
public:
    enum eState : int32_t {
        RSS_Inactive = 0,
        RSS_CreatingStream = 1,
        RSS_OpeningStream = 2,
        RSS_ReliableAppend = 3,
        RSS_ClosingStream = 4,
        RSS_Streaming = 5,
    };

    enum eError : int32_t {
        RSE_None = 0,
        RSE_CreateUnavailable = 1,
        RSE_RequestFailed = 2,
        RSE_AppendFailed = 3,
        RSE_CloseFailed = 4,
    };

    static constexpr int32_t kNumSlots = 16;
    static constexpr uint32_t kSlotCapacity = 0x578;
    static constexpr uint32_t kAppendIntervalMs = 500u;
    static constexpr uint32_t kAppendRetries = 2u;

public:
    ReplayServerManager();

    inline eState getState() const { return state; }
    inline eError getError() const { return error; }
    inline uint32_t getStreamID() const { return streamID; }
    inline void setListener( IReplayStreamListener *pNewListener ) {
        pListener = pNewListener;
    }
    inline bool isStreaming() const {
        return error == RSE_None && state == RSS_Streaming;
    }

    void reset();
    bool createStream( const uint32_t userID,
                       const char *pStreamName,
                       edStore *pPlayerData );
    bool openStream( const uint32_t userID,
                     edStore &playerData,
                     const uint32_t newStreamID );
    bool closeStream();
    void refresh();

    bool copyReliable( const edStore &message );
    bool copyUnreliable( const edStore &message );

private:
    struct RequestStatus {
        bool bDone = false;
        bool bSuccess = false;
        uint32_t StreamID = 0u;
    };

    struct Slot {
        std::vector<uint8_t> Data;
        bool bFree = true;
    };

private:
    eState state;                      // +0x08
    eError error;                      // +0x0c
    RequestStatus createStatus;        // +0x10
    RequestStatus openStatus;          // +0x20
    RequestStatus closeStatus;         // +0x30
    RequestStatus appendStatus;        // +0x3c
    uint32_t streamID;                 // +0x48
    uint32_t createUserID;             // +0x4c
    P2PQoSBucket bucket;               // +0x50
    uint64_t totalBytesSent;           // +0x90
    std::deque<int32_t> queue;         // +0x98
    std::array<Slot, kNumSlots> slots; // +0xac
    int32_t inFlightSlot;              // +0x5bec
    IReplayStreamListener *pListener;  // +0x5bf0
    std::vector<std::vector<uint8_t>> pendingUnreliable;
    std::recursive_mutex mutex;

private:
    void pump();
    void flushUnreliable();
    bool sendRequest( const edStore &request,
                      RequestStatus &status,
                      const bool bReadStreamID,
                      const uint32_t intervalMs,
                      const uint32_t retries );
};
