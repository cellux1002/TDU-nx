#pragma once

#include <array>

#include "p2p_limits.h"

struct P2PQoSBucket {
    static constexpr int32_t kNumSlots = 10;
    static constexpr uint32_t kDefaultSlotLengthMs = 100;
    static constexpr uint32_t kDefaultBytesPerSecond = 1000;

    uint32_t SlotLengthMs = kDefaultSlotLengthMs;         // +0x00
    std::array<uint32_t, kNumSlots> Slots = {};           // +0x04
    uint32_t LastSlotMs = 0u;                             // +0x2c
    uint32_t SlotsTotal = 0u;                             // +0x30
    int32_t SlotIndex = 0;                                // +0x34
    uint32_t BytesPerSecond = kDefaultBytesPerSecond;     // +0x38
    uint32_t BytesPerSlot = kDefaultBytesPerSecond / 10u; // +0x3c

    inline void setBandwidth( const uint32_t bytesPerSecond ) {
        BytesPerSecond = bytesPerSecond;
        BytesPerSlot = bytesPerSecond / 10u;
    }

    void reset( const uint32_t nowMs );
    void advance( const uint32_t nowMs );
    bool tryConsume( const uint32_t size, const uint32_t nowMs );
};

class P2PNetStats {
public:
    static constexpr int32_t kNumPeers = kP2PMaxPlayers;
    static constexpr int32_t kNumClockSamples = 16;
    static constexpr int32_t kNumArrivalSamples = 3;

    // +0x50 + 0x138 * peer
    struct PeerClock {
        float RoundTripMean = 0.0f;                                 // +0x00
        float OffsetMean = 0.0f;                                    // +0x04
        float RequestTime = 0.0f;                                   // +0x0c
        float RemoteReceiveTime = 0.0f;                             // +0x10
        float RemoteSendTime = 0.0f;                                // +0x14
        float ReplyTime = 0.0f;                                     // +0x18
        float LastRequestTime = 0.0f;                               // +0x1c
        uint8_t RequestID = 0u;                                     // +0x20
        int32_t SampleIndex = 0;                                    // +0x24
        std::array<double, kNumClockSamples> OffsetSamples = {};    // +0x28
        float OffsetDeviation = 0.0f;                               // +0xa8
        float OffsetVariance = 0.0f;                                // +0xac
        std::array<double, kNumClockSamples> RoundTripSamples = {}; // +0xb0
        float RoundTripDeviation = 0.0f;                            // +0x130
        float RoundTripVariance = 0.0f;                             // +0x134
    };

public:
    P2PNetStats();
    virtual ~P2PNetStats() = default;

    virtual bool sendRoundTripRequest( const int32_t index,
                                       const uint8_t requestID );

    void reset();
    void tick( const float time );
    void onIncomingMessage( const uint32_t size );
    void onRoundTripAnswer( const int32_t index,
                            const uint8_t requestID,
                            const float remoteReceiveTime,
                            const float remoteSendTime );
    void resetQoS( const float retimeBandwidth,
                   const float gameObjectsBandwidth,
                   const uint32_t nowMs );

    inline void addSentBytes( const uint32_t size ) {
        SentBytes += float( int32_t( size ) );
        SlowSentBytes += float( int32_t( size ) );
    }
    inline const PeerClock &getPeerClock( const int32_t index ) const {
        return PeerClocks[index];
    }

public:
    float Unknown08 = 0.0f;                                      // +0x08
    float LastReceiveTime = 0.0f;                                // +0x0c
    float RateWindowStart = 0.0f;                                // +0x10
    float SentBytes = 0.0f;                                      // +0x14
    float ReceivedBytes = 0.0f;                                  // +0x18
    float SlowRateWindowStart = 0.0f;                            // +0x1c
    float SlowSentBytes = 0.0f;                                  // +0x20
    float SlowReceivedBytes = 0.0f;                              // +0x24
    float SentBytesPerSecond = 0.0f;                             // +0x28
    float ReceivedBytesPerSecond = 0.0f;                         // +0x2c
    float SlowSentBytesPerSecond = 0.0f;                         // +0x30
    float SlowReceivedBytesPerSecond = 0.0f;                     // +0x34
    std::array<float, kNumArrivalSamples> ArrivalIntervals = {}; // +0x38
    int32_t ArrivalIndex = 0;                                    // +0x44
    int32_t OwnerIndex = -1;                                     // +0x48
    int32_t RequestCursor = 0;                                   // +0x4c
    std::array<PeerClock, kNumPeers> PeerClocks;                 // +0x50
    float ReceivedStepRate = 0.0f;                               // +0x13d0
    float SentRetimeRate = 0.0f;                                 // +0x13d4
    int32_t ReceivedStepCount = 0;                               // +0x13d8
    int32_t SentRetimeCount = 0;                                 // +0x13dc
    std::array<P2PQoSBucket, kNumPeers> RetimeBuckets;           // +0x13e0
    std::array<P2PQoSBucket, kNumPeers> GameObjectBuckets;       // +0x17e0
};

class P2PPlayerNetStats : public P2PNetStats {
public:
    bool sendRoundTripRequest( const int32_t index,
                               const uint8_t requestID ) override;
};
