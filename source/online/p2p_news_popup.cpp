#include "shared.h"
#include "p2p_news_popup.h"

#include <cstdarg>

#include "core/time.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/implementation/flash_sprite.h"
#include "flash/mng_flash_localize.h"
#include "game/scenaric/gs_scenaric.h"
#include "online/gs_online.h"
#include "online/net/ed_net_config.h"
#include "online/net/ed_net_dbgcom.h"
#include "tdu_instance.h"

static constexpr uint32_t kDefaultOpenDurationMs = 3000u;
static constexpr uint32_t kMailCheckPeriodMs = 60000u;
static constexpr uint32_t kMailPopupDurationMs = 3000u;
static constexpr uint32_t kChkMailDelayMs = 2000u;
static constexpr size_t kFormatLength = 0x400;
static constexpr size_t kMaxVariableNameLength = 0x20;

static const char *const kNewsClip = "pop_news";
static const char *const kNewsTextVar = "/:NewsTxt";

static uint32_t GetTickMs() {
    // FUN_00606ed0
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

P2PNewsPopup::P2PNewsPopup()
    : entries{},
      readIndex( 0 ),
      writeIndex( 0 ),
      bOpen( false ),
      numPending( 0 ),
      mutex(),
      openTimeMs( 0u ),
      openDurationMs( kDefaultOpenDurationMs ),
      lastMailCheckTimeMs( GetTickMs() ),
      openKind( PK_Normal ) {
    // FUN_00865aa0
}

P2PNewsPopup::~P2PNewsPopup() { mutex.terminate(); }

bool P2PNewsPopup::push( const ePopupKind kind,
                         const uint32_t durationMs,
                         const uint64_t messageHashcode,
                         ... ) {
    // FUN_00865c00
    char text[kFormatLength] = {};
    va_list args;
    va_start( args, messageHashcode );
    gpMngFlashLocalize->makeSentenceFromHashcodeV( text, sizeof( text ),
                                                   messageHashcode, args );
    va_end( args );

    enqueue( kind, durationMs, text );
    return true;
}

bool P2PNewsPopup::push( const ePopupKind kind,
                         const uint32_t durationMs,
                         const char *pMessage,
                         ... ) {
    // FUN_00865d10
    char text[kFormatLength] = {};
    va_list args;
    va_start( args, pMessage );
    gpMngFlashLocalize->makeSentenceV( text, sizeof( text ), pMessage, args );
    va_end( args );

    enqueue( kind, durationMs, text );
    return true;
}

void P2PNewsPopup::enqueue( const ePopupKind kind,
                            const uint32_t durationMs,
                            const char *pText ) {
    ScopedMutexLock lock( &mutex );
    if ( numPending >= kNumSlots ) {
        return;
    }

    Entry &entry = entries[writeIndex];
    strncpy( entry.Text, pText, kTextLength );
    entry.Text[kTextLength - 1] = '\0';
    entry.DurationMs = durationMs;
    entry.Kind = kind;

    writeIndex = ( writeIndex + 1 ) % kNumSlots;
    numPending++;
}

bool P2PNewsPopup::HandleCommand( const char *pText ) {
    // FUN_00865b00
    if ( StringNCmpI( pText, "@", 1 ) == 0 ) {
        const char *pSeparator = strchr( pText, '=' );
        if ( pSeparator != nullptr &&
             size_t( pSeparator - pText ) < kMaxVariableNameLength ) {
            // FUN_0086dc20
            char name[kMaxVariableNameLength + 1] = {};
            strncpy( name, pText + 1, size_t( pSeparator - pText ) - 1 );
            gNetConfig.setValue( name, atof( pSeparator + 1 ) );
        }
        return false;
    }

    if ( StringCmpI( pText, "dbgcom" ) == 0 ) {
        TestDrive::SetDbgComCallback( nullptr );
        // FUN_00624a50
        const uint32_t ip = gpOnline->getServices().Core.IP;
        char address[16];
        snprintf( address, sizeof( address ), "%u.%u.%u.%u", ip >> 24,
                  ( ip >> 16 ) & 0xff, ( ip >> 8 ) & 0xff, ip & 0xff );
        TestDrive::DebugOpenDbgComSocket( address );
        return false;
    }

    if ( StringCmpI( pText, "chkmail" ) == 0 ) {
        gpOnline->setNewsPollDeadline( GetTickMs() + kChkMailDelayMs );
        return false;
    }

    return true;
}

void P2PNewsPopup::backdateMailCheck( const uint32_t backdateMs ) {
    lastMailCheckTimeMs = GetTickMs() - backdateMs;
}

void P2PNewsPopup::tick() {
    // FUN_00865e30
    if ( bOpen && openTimeMs + openDurationMs < GetTickMs() ) {
        FlashPlayer *pPlayer = gpFlash->getFlashPlayer( "GENERAL" );
        if ( pPlayer != nullptr ) {
            if ( openKind == PK_Normal ) {
                pPlayer->showFrame( "close", kNewsClip, true );
            } else if ( openKind == PK_Little ) {
                pPlayer->showFrame( "close_little", kNewsClip, true );
            }
        }
        bOpen = false;
    }

    const eGameMode activeGameMode = gpTestDriveInstance->getActiveGameMode();
    if ( activeGameMode == GM_Intro || activeGameMode == GM_IntroDemo ||
         activeGameMode == GM_Login ) {
        return;
    }

    if ( !bOpen ) {
        ScopedMutexLock lock( &mutex );
        if ( numPending > 0 ) {
            const Entry &entry = entries[readIndex];
            openTimeMs = GetTickMs();
            openDurationMs = entry.DurationMs;
            openKind = entry.Kind;
            if ( HandleCommand( entry.Text ) ) {
                FlashPlayer *pPlayer = gpFlash->getFlashPlayer( "GENERAL" );
                FlashClip clip;
                const bool bClipFound =
                    pPlayer != nullptr &&
                    pPlayer->getClipPlayer( kNewsClip, &clip );
                if ( pPlayer != nullptr ) {
                    pPlayer->setVariableValue( kNewsTextVar, entry.Text );
                    if ( openKind == PK_Normal ) {
                        pPlayer->showFrame( "open", kNewsClip, true );
                    } else if ( openKind == PK_Little ) {
                        pPlayer->showFrame( "open_little", kNewsClip, true );
                    }
                }
                bOpen = true;
                OTDU_LOG_DEBUG( "News popup: kind %d, %u ms, '%s' (clip %s)\n",
                                int32_t( openKind ), openDurationMs, entry.Text,
                                bClipFound ? "found" : "MISSING" );
            }

            readIndex = ( readIndex + 1 ) % kNumSlots;
            numPending = std::max( numPending - 1, 0 );
        }
    }

    if ( lastMailCheckTimeMs + kMailCheckPeriodMs < GetTickMs() ) {
        if ( gpScenaric->isMailboxUpdated() ) {
            push( PK_Little, kMailPopupDurationMs, "" );
            gpScenaric->setMailboxUpdated( false );
        }
        lastMailCheckTimeMs = GetTickMs();
    }
}
