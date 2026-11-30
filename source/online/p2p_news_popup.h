#pragma once

#include "core/mutex.h"

// GENERAL movie '/pop_news'
class P2PNewsPopup {
public:
    static constexpr int32_t kNumSlots = 16;
    static constexpr size_t kTextLength = 0x108;

    enum ePopupKind : int32_t {
        PK_Normal = 0,
        PK_Little = 1,
    };

public:
    P2PNewsPopup();
    ~P2PNewsPopup();

    bool push( const ePopupKind kind,
               const uint32_t durationMs,
               const uint64_t messageHashcode,
               ... );
    bool push( const ePopupKind kind,
               const uint32_t durationMs,
               const char *pMessage,
               ... );
    void tick();
    void backdateMailCheck( const uint32_t backdateMs );

private:
    struct Entry {
        ePopupKind Kind;
        char Text[kTextLength];
        uint32_t DurationMs;
    };

private:
    Entry entries[kNumSlots];     // +0x4
    int32_t readIndex;            // +0x1104
    int32_t writeIndex;           // +0x1108
    bool bOpen;                   // +0x110c
    int32_t numPending;           // +0x1110
    TestDriveMutex mutex;         // +0x1114
    uint32_t openTimeMs;          // +0x1170
    uint32_t openDurationMs;      // +0x1174
    uint32_t lastMailCheckTimeMs; // +0x1178
    ePopupKind openKind;          // +0x117c

private:
    void enqueue( const ePopupKind kind,
                  const uint32_t durationMs,
                  const char *pText );
    static bool HandleCommand( const char *pText );
};
