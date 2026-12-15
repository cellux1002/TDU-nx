#pragma once

#include <cstdint>

class CP2PGameService;

// OTDU_ADDITION: per-peer car replication diagnostics (-net_stats, dev builds)
namespace P2PReplicationStats {
    extern bool gbEnabled;

    inline bool IsEnabled() { return gbEnabled; }

    void OnPacket( const int32_t peer, const uint32_t nowMs );
    void OnCarStateArrival( const int32_t peer,
                            const bool bRetime,
                            const bool bOverwroteMailbox,
                            const uint32_t nowMs );
    void OnRetimeStale( const int32_t peer );
    void OnRetimeApplied( const int32_t peer,
                          const uint32_t consumeGapMs,
                          const int32_t extrapolationMs,
                          const float correctionError,
                          const bool bSnapped,
                          const bool bHardSet );
    void OnSendAttempt( const int32_t peer,
                        const bool bRetime,
                        const bool bSent,
                        const uint32_t nowMs );
    void Tick( CP2PGameService &service, const uint32_t nowMs );
} // namespace P2PReplicationStats
