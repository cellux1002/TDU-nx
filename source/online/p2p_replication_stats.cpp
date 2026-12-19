#include "shared.h"
#include "p2p_replication_stats.h"

#include "core/arg_parser.h"
#include "online/net/ed_net_config.h"
#include "online/p2p_game_service.h"

#include <algorithm>
#include <array>
#include <atomic>

namespace P2PReplicationStats {
    bool gbEnabled = false;

#ifdef OTDU_DEVBUILD
    static CmdLineArg CmdLineArgNetStats( "net_stats", []( const char * ) {
        gbEnabled = true;
    } );
#endif

    static constexpr uint32_t kLogIntervalMs = 1000u;
    static constexpr uint32_t kStallThresholdMs = 500u;

    struct PeerStats {
        // Main thread (socket polling)
        uint32_t LastPacketMs = 0u;
        bool bStalled = false;
        uint32_t LastCarStateMs = 0u;
        uint32_t NumRetimeArrivals = 0u;
        uint32_t NumMinimalArrivals = 0u;
        uint32_t NumArrivalGaps = 0u;
        uint64_t ArrivalGapSumMs = 0u;
        uint32_t ArrivalGapMaxMs = 0u;
        uint32_t NumArrivalGapsOverLaggy = 0u;
        uint32_t NumArrivalGapsOverGhost = 0u;
        uint32_t NumMailboxOverwrites = 0u;

        // Physics thread (remote car receiver)
        std::atomic<uint32_t> NumStale{ 0u };
        std::atomic<uint32_t> NumApplied{ 0u };
        std::atomic<uint32_t> ConsumeGapMaxMs{ 0u };
        std::atomic<uint32_t> NumConsumeOverLaggy{ 0u };
        std::atomic<uint32_t> NumConsumeOverGhost{ 0u };
        std::atomic<int64_t> ExtrapolationSumMs{ 0 };
        std::atomic<uint64_t> CorrectionSumMm{ 0u };
        std::atomic<uint32_t> CorrectionMaxMm{ 0u };
        std::atomic<uint32_t> NumSnaps{ 0u };
        std::atomic<uint32_t> NumHardSets{ 0u };

        // Physics thread (local car sender)
        std::atomic<uint32_t> NumRetimeSent{ 0u };
        std::atomic<uint32_t> NumRetimeGated{ 0u };
        std::atomic<uint32_t> NumMinimalSent{ 0u };
        std::atomic<uint32_t> NumMinimalGated{ 0u };
        std::atomic<uint32_t> LastSendMs{ 0u };
        std::atomic<uint32_t> SendGapMaxMs{ 0u };

        void resetWindow() {
            NumRetimeArrivals = 0u;
            NumMinimalArrivals = 0u;
            NumArrivalGaps = 0u;
            ArrivalGapSumMs = 0u;
            ArrivalGapMaxMs = 0u;
            NumArrivalGapsOverLaggy = 0u;
            NumArrivalGapsOverGhost = 0u;
            NumMailboxOverwrites = 0u;
            NumStale = 0u;
            NumApplied = 0u;
            ConsumeGapMaxMs = 0u;
            NumConsumeOverLaggy = 0u;
            NumConsumeOverGhost = 0u;
            ExtrapolationSumMs = 0;
            CorrectionSumMm = 0u;
            CorrectionMaxMm = 0u;
            NumSnaps = 0u;
            NumHardSets = 0u;
            NumRetimeSent = 0u;
            NumRetimeGated = 0u;
            NumMinimalSent = 0u;
            NumMinimalGated = 0u;
            SendGapMaxMs = 0u;
        }

        void resetPeer() {
            resetWindow();
            LastPacketMs = 0u;
            bStalled = false;
            LastCarStateMs = 0u;
            LastSendMs = 0u;
        }
    };

    static std::array<PeerStats, kP2PMaxPlayers> gPeerStats;
    static uint32_t gWindowStartMs = 0u;

    static inline bool IsValidPeer( const int32_t peer ) {
        return peer >= 0 && peer < kP2PMaxPlayers;
    }

    static inline void AtomicMax( std::atomic<uint32_t> &counter,
                                  const uint32_t value ) {
        uint32_t current = counter.load( std::memory_order_relaxed );
        while ( value > current &&
                !counter.compare_exchange_weak( current, value,
                                                std::memory_order_relaxed ) ) {
        }
    }

    static inline uint32_t GetLaggyMs() {
        return uint32_t( gNetConfig.getInt( "P2P_LAGGY_DT" ) );
    }

    static inline uint32_t GetGhostMs() {
        return uint32_t( gNetConfig.getInt( "P2P_LAGGY_DT_GHOST" ) );
    }

    void OnPacket( const int32_t peer, const uint32_t nowMs ) {
        if ( !IsValidPeer( peer ) ) {
            return;
        }

        PeerStats &stats = gPeerStats[peer];
        if ( stats.bStalled ) {
            OTDU_LOG_ALWAYS(
                "[Net stats] peer %d resumed after %u ms of silence\n", peer,
                nowMs - stats.LastPacketMs );
            stats.bStalled = false;
        }
        stats.LastPacketMs = nowMs;
    }

    void OnCarStateArrival( const int32_t peer,
                            const bool bRetime,
                            const bool bOverwroteMailbox,
                            const uint32_t nowMs ) {
        if ( !IsValidPeer( peer ) ) {
            return;
        }

        PeerStats &stats = gPeerStats[peer];
        if ( bRetime ) {
            stats.NumRetimeArrivals++;
        } else {
            stats.NumMinimalArrivals++;
        }
        stats.NumMailboxOverwrites += bOverwroteMailbox ? 1u : 0u;

        if ( stats.LastCarStateMs != 0u ) {
            const uint32_t gapMs = nowMs - stats.LastCarStateMs;
            stats.NumArrivalGaps++;
            stats.ArrivalGapSumMs += gapMs;
            stats.ArrivalGapMaxMs = std::max( stats.ArrivalGapMaxMs, gapMs );
            stats.NumArrivalGapsOverLaggy += ( gapMs > GetLaggyMs() ) ? 1u : 0u;
            stats.NumArrivalGapsOverGhost += ( gapMs > GetGhostMs() ) ? 1u : 0u;
        }
        stats.LastCarStateMs = nowMs;
    }

    void OnRetimeStale( const int32_t peer ) {
        if ( IsValidPeer( peer ) ) {
            gPeerStats[peer].NumStale++;
        }
    }

    void OnRetimeApplied( const int32_t peer,
                          const uint32_t consumeGapMs,
                          const int32_t extrapolationMs,
                          const float correctionError,
                          const bool bSnapped,
                          const bool bHardSet ) {
        if ( !IsValidPeer( peer ) ) {
            return;
        }

        PeerStats &stats = gPeerStats[peer];
        stats.NumApplied++;
        AtomicMax( stats.ConsumeGapMaxMs, consumeGapMs );
        stats.NumConsumeOverLaggy += ( consumeGapMs > GetLaggyMs() ) ? 1u : 0u;
        stats.NumConsumeOverGhost += ( consumeGapMs > GetGhostMs() ) ? 1u : 0u;
        stats.ExtrapolationSumMs += extrapolationMs;
        const uint32_t correctionMm = uint32_t( correctionError * 1000.0f );
        stats.CorrectionSumMm += correctionMm;
        AtomicMax( stats.CorrectionMaxMm, correctionMm );
        stats.NumSnaps += bSnapped ? 1u : 0u;
        stats.NumHardSets += bHardSet ? 1u : 0u;
    }

    void OnSendAttempt( const int32_t peer,
                        const bool bRetime,
                        const bool bSent,
                        const uint32_t nowMs ) {
        if ( !IsValidPeer( peer ) ) {
            return;
        }

        PeerStats &stats = gPeerStats[peer];
        if ( !bSent ) {
            ( bRetime ? stats.NumRetimeGated : stats.NumMinimalGated )++;
            return;
        }

        ( bRetime ? stats.NumRetimeSent : stats.NumMinimalSent )++;
        const uint32_t lastSendMs = stats.LastSendMs.exchange( nowMs );
        if ( lastSendMs != 0u ) {
            AtomicMax( stats.SendGapMaxMs, nowMs - lastSendMs );
        }
    }

    static void LogPeer( CP2PGameService &service,
                         const int32_t peer,
                         PeerStats &stats,
                         const float windowS ) {
        P2PPlayer *pPlayer = service.getPlayer( peer );
        const bool bRelayed = pPlayer->getReplication().bRelayed;

        const uint32_t numApplied = stats.NumApplied;
        const float appliedDivider = float( std::max( numApplied, 1u ) );
        const float gapAvgMs = float( stats.ArrivalGapSumMs ) /
                               float( std::max( stats.NumArrivalGaps, 1u ) );

        OTDU_LOG_ALWAYS(
            "[Net stats] peer %d '%s' %s rtt %.1f ms (dev %.1f) | rx retime "
            "%.1f/s minimal %.1f/s, gap avg %.0f max %u ms, >laggy %u >ghost "
            "%u, "
            "mailbox overwritten %u | applied %u, stale %u, consume gap max %u "
            "ms, >laggy %u >ghost %u, extrapolation avg %.0f ms, correction "
            "avg "
            "%.2f max %.2f m, snaps %u, hard sets %u | tx retime %.1f/s (gated "
            "%u) minimal %.1f/s (gated %u), send gap max %u ms\n",
            peer, pPlayer->getName(), bRelayed ? "relay" : "direct",
            service.getPeerRoundTripSeconds( peer ) * 1000.0f,
            service.getPeerRoundTripDeviation( peer ) * 1000.0f,
            float( stats.NumRetimeArrivals ) / windowS,
            float( stats.NumMinimalArrivals ) / windowS, gapAvgMs,
            stats.ArrivalGapMaxMs, stats.NumArrivalGapsOverLaggy,
            stats.NumArrivalGapsOverGhost, stats.NumMailboxOverwrites,
            numApplied, stats.NumStale.load(), stats.ConsumeGapMaxMs.load(),
            stats.NumConsumeOverLaggy.load(), stats.NumConsumeOverGhost.load(),
            float( stats.ExtrapolationSumMs.load() ) / appliedDivider,
            float( stats.CorrectionSumMm.load() ) / appliedDivider / 1000.0f,
            float( stats.CorrectionMaxMm.load() ) / 1000.0f,
            stats.NumSnaps.load(), stats.NumHardSets.load(),
            float( stats.NumRetimeSent ) / windowS, stats.NumRetimeGated.load(),
            float( stats.NumMinimalSent ) / windowS,
            stats.NumMinimalGated.load(), stats.SendGapMaxMs.load() );
    }

    void Tick( CP2PGameService &service, const uint32_t nowMs ) {
        if ( gWindowStartMs == 0u ) {
            gWindowStartMs = nowMs;
        }

        const bool bLogWindow = nowMs - gWindowStartMs >= kLogIntervalMs;
        const float windowS = float( nowMs - gWindowStartMs ) / 1000.0f;
        for ( int32_t i = 0; i < kP2PMaxPlayers; i++ ) {
            PeerStats &stats = gPeerStats[i];
            P2PPlayer *pPlayer = service.getPlayer( i );
            if ( pPlayer == nullptr || !pPlayer->isActive() ||
                 pPlayer->isLocal() ) {
                stats.resetPeer();
                continue;
            }

            if ( !stats.bStalled && stats.LastPacketMs != 0u &&
                 nowMs - stats.LastPacketMs > kStallThresholdMs ) {
                OTDU_LOG_ALWAYS(
                    "[Net stats] peer %d '%s' stalled: no packet for %u ms\n",
                    i, pPlayer->getName(), nowMs - stats.LastPacketMs );
                stats.bStalled = true;
            }

            if ( bLogWindow ) {
                LogPeer( service, i, stats, windowS );
                stats.resetWindow();
            }
        }

        if ( bLogWindow ) {
            gWindowStartMs = nowMs;
        }
    }
} // namespace P2PReplicationStats
