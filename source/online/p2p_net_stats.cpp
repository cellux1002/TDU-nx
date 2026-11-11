#include "shared.h"
#include "p2p_net_stats.h"

#include "online/p2p_game_service.h"

static constexpr float kRateWindowSeconds = 1.0f;        // DAT_f4165c
static constexpr float kSlowRateWindowSeconds = 5.0f;    // DAT_f41750
static constexpr float kRoundTripIntervalSeconds = 1.0f; // DAT_f4165c
static constexpr double kInvNumClockSamples = 0.0625;    // DAT_f41788

void P2PQoSBucket::reset( const uint32_t nowMs ) {
    // FUN_00863fe0
    BytesPerSecond = kDefaultBytesPerSecond;
    SlotLengthMs = kDefaultSlotLengthMs;
    BytesPerSlot = kDefaultBytesPerSecond / 10u;
    SlotsTotal = 0u;
    LastSlotMs = nowMs;
    for ( uint32_t &slot : Slots ) {
        slot = BytesPerSecond / 10u / 2u;
        SlotsTotal += slot;
    }
}

void P2PQoSBucket::advance( const uint32_t nowMs ) {
    // FUN_00863f80
    if ( LastSlotMs + SlotLengthMs * kNumSlots < nowMs ) {
        const uint32_t numSlots = ( nowMs - LastSlotMs - 1u ) / SlotLengthMs;
        SlotIndex = int32_t( ( uint32_t( SlotIndex ) + numSlots ) % kNumSlots );
        Slots.fill( 0u );
        SlotsTotal = 0u;
        LastSlotMs += numSlots * SlotLengthMs;
        return;
    }
    while ( LastSlotMs + SlotLengthMs < nowMs ) {
        SlotIndex++;
        if ( SlotIndex == kNumSlots ) {
            SlotIndex = 0;
        }
        SlotsTotal -= Slots[SlotIndex];
        Slots[SlotIndex] = 0u;
        LastSlotMs += SlotLengthMs;
    }
}

bool P2PQoSBucket::tryConsume( const uint32_t size, const uint32_t nowMs ) {
    // FUN_00864350
    if ( size == 0u ) {
        return false;
    }

    const uint32_t intervalMs = size * 1000u / std::max( BytesPerSecond, 1u );
    if ( LastSlotMs + intervalMs >= nowMs ) {
        return false;
    }
    LastSlotMs += intervalMs;
    return true;
}

static inline void ComputeClockMoments(
    const std::array<double, P2PNetStats::kNumClockSamples> &samples,
    const double current,
    double &outMean,
    double &outVariance ) {
    double sum = 0.0;
    double sumSquared = 0.0;
    for ( const double sample : samples ) {
        const double value = ( sample > 0.0 ) ? sample : current;
        sum += value;
        sumSquared += value * value;
    }
    outMean = sum * kInvNumClockSamples;
    outVariance = ( sumSquared - outMean * outMean ) * kInvNumClockSamples;
}

P2PNetStats::P2PNetStats() {
    // FUN_008642a0
    for ( P2PQoSBucket &bucket : RetimeBuckets ) {
        bucket.reset( 0u );
    }
    for ( P2PQoSBucket &bucket : GameObjectBuckets ) {
        bucket.reset( 0u );
    }
    reset();
}

bool P2PNetStats::sendRoundTripRequest( const int32_t index,
                                        const uint8_t requestID ) {
    // FUN_004182d0
    (void)index;
    (void)requestID;
    return false;
}

void P2PNetStats::reset() {
    // FUN_00863e90
    Unknown08 = 0.0f;
    LastReceiveTime = 0.0f;
    RateWindowStart = 0.0f;
    SentBytes = 0.0f;
    ReceivedBytes = 0.0f;
    ReceivedStepRate = 0.0f;
    SentRetimeRate = 0.0f;
    ReceivedStepCount = 0;
    SentRetimeCount = 0;
    SlowRateWindowStart = 0.0f;
    SlowSentBytes = 0.0f;
    SlowReceivedBytes = 0.0f;
    SentBytesPerSecond = 0.0f;
    ReceivedBytesPerSecond = 0.0f;
    SlowSentBytesPerSecond = 0.0f;
    SlowReceivedBytesPerSecond = 0.0f;
    ArrivalIntervals.fill( 0.0f );
    ArrivalIndex = 0;
    for ( PeerClock &clock : PeerClocks ) {
        clock.OffsetMean = 0.0f;
        clock.RoundTripMean = 0.0f;
        clock.LastRequestTime = 0.0f;
        clock.RequestID = 0u;
        clock.OffsetDeviation = 0.0f;
        clock.OffsetSamples.fill( 0.0 );
        clock.RoundTripSamples.fill( 0.0 );
        clock.SampleIndex = 0;
    }
    RequestCursor = 0;
}

void P2PNetStats::tick( const float time ) {
    // FUN_008640f0
    if ( RateWindowStart + kRateWindowSeconds <= time ) {
        if ( RateWindowStart != 0.0f ) {
            const float scale = 1.0f / ( time - RateWindowStart );
            SentBytesPerSecond = SentBytes * scale;
            ReceivedBytesPerSecond = ReceivedBytes * scale;
            ReceivedStepRate = float( ReceivedStepCount ) * scale;
            SentRetimeRate = float( SentRetimeCount ) * scale;
            SentBytes = 0.0f;
            ReceivedBytes = 0.0f;
            ReceivedStepCount = 0;
            SentRetimeCount = 0;
        }
        RateWindowStart = time;
    }
    if ( SlowRateWindowStart + kSlowRateWindowSeconds <= time ) {
        if ( SlowRateWindowStart != 0.0f ) {
            const float scale = 1.0f / ( time - SlowRateWindowStart );
            SlowSentBytesPerSecond = scale * SlowSentBytes;
            SlowReceivedBytesPerSecond = scale * SlowReceivedBytes;
            SlowSentBytes = 0.0f;
            SlowReceivedBytes = 0.0f;
        }
        SlowRateWindowStart = time;
    }

    RequestCursor++;
    if ( RequestCursor == kNumPeers ) {
        RequestCursor = 0;
    }
    if ( RequestCursor != OwnerIndex ) {
        PeerClock &clock = PeerClocks[RequestCursor];
        clock.RequestID++;
        clock.RequestTime = float( CP2PGameService::GetTimeSeconds() );
        if ( time > clock.LastRequestTime + kRoundTripIntervalSeconds ) {
            sendRoundTripRequest( RequestCursor, clock.RequestID );
            clock.LastRequestTime = float( CP2PGameService::GetTimeSeconds() );
        }
    }

    const uint32_t nowMs = CP2PGameService::GetTimeMs();
    for ( int32_t i = 0; i < kNumPeers; i++ ) {
        RetimeBuckets[i].advance( nowMs );
        GameObjectBuckets[i].advance( nowMs );
    }
}

void P2PNetStats::onIncomingMessage( const uint32_t size ) {
    // FUN_00859d30
    ArrivalIntervals[ArrivalIndex] =
        float( CP2PGameService::GetTimeSeconds() ) - LastReceiveTime;
    ArrivalIndex++;
    if ( ArrivalIndex >= kNumArrivalSamples ) {
        ArrivalIndex = 0;
    }
    ReceivedBytes += float( int32_t( size ) );
    SlowReceivedBytes += float( int32_t( size ) );
    LastReceiveTime = float( CP2PGameService::GetTimeSeconds() );
}

void P2PNetStats::onRoundTripAnswer( const int32_t index,
                                     const uint8_t requestID,
                                     const float remoteReceiveTime,
                                     const float remoteSendTime ) {
    // FUN_008639a0
    PeerClock &clock = PeerClocks[index];
    if ( requestID != clock.RequestID ) {
        return;
    }

    const double now = CP2PGameService::GetTimeSeconds();
    clock.ReplyTime = float( now );
    clock.RemoteReceiveTime = remoteReceiveTime;
    clock.RemoteSendTime = remoteSendTime;
    clock.SampleIndex++;
    if ( clock.SampleIndex >= kNumClockSamples ) {
        clock.SampleIndex = 0;
    }

    const double offset =
        ( ( double( remoteSendTime ) - now ) +
          ( double( remoteReceiveTime ) - double( clock.RequestTime ) ) ) *
        0.5;
    clock.OffsetSamples[clock.SampleIndex] = offset;
    double mean = 0.0;
    double variance = 0.0;
    ComputeClockMoments( clock.OffsetSamples, offset, mean, variance );
    clock.OffsetMean = float( mean );
    clock.OffsetDeviation = float( sqrt( variance ) );
    clock.OffsetVariance = float( variance );

    const double roundTrip =
        ( double( clock.ReplyTime ) - double( clock.RequestTime ) ) -
        ( double( clock.RemoteReceiveTime ) - double( clock.RemoteSendTime ) );
    clock.RoundTripSamples[clock.SampleIndex] = roundTrip;
    ComputeClockMoments( clock.RoundTripSamples, roundTrip, mean, variance );
    clock.RoundTripMean = float( mean );
    clock.RoundTripDeviation = float( sqrt( variance ) );
    clock.RoundTripVariance = float( variance );

    clock.LastRequestTime = float( CP2PGameService::GetTimeSeconds() );
}

void P2PNetStats::resetQoS( const float retimeBandwidth,
                            const float gameObjectsBandwidth,
                            const uint32_t nowMs ) {
    // FUN_00864390
    const uint32_t retime = uint32_t( int32_t( retimeBandwidth ) );
    const uint32_t gameObjects = uint32_t( int32_t( gameObjectsBandwidth ) );
    for ( int32_t i = 0; i < kNumPeers; i++ ) {
        RetimeBuckets[i].setBandwidth( retime );
        RetimeBuckets[i].reset( nowMs );
        GameObjectBuckets[i].setBandwidth( gameObjects );
        GameObjectBuckets[i].reset( nowMs );
    }
}
