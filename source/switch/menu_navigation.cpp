#include "shared.h"
#include "menu_navigation.h"
#include "showroom_input.h"

#include "flash/gs_flash.h"
#include "flash/implementation/ed_flash.h"
#include "flash/implementation/flash_display_list.h"
#include "flash/implementation/flash_player.h"
#include "flash/implementation/flash_resource.h"
#include "flash/implementation/flash_sprite.h"
#include "flash/implementation/flash_tags.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace SwitchMenu {
    namespace {
        constexpr uint32_t ResultsCRC = 0x8e180466, ShopCRC = 0x1b149915,
                           ChallengeCRC = 0x5eb6181e, FreeRideCRC = 0xab18557a,
                           GeneralCRC = 0xa12f43b6;
        bool padOwns = false;
        bool HasButton( FlashSprite &sprite, uint32_t id ) {
            for ( auto *entry = sprite.getDisplayList()->getFirstEntry(); entry;
                  entry = entry->pNext ) {
                if ( entry->Index == id && entry->pRenderResource != nullptr &&
                     entry->pRenderResource->getType() == 1 )
                    return true;
            }
            return false;
        }

        FlashSprite *VisibleChild( FlashSprite &sprite, const char *name ) {
            for ( auto *entry = sprite.getDisplayList()->getFirstEntry(); entry;
                  entry = entry->pNext ) {
                if ( entry->pSprite && entry->isSprite() &&
                     std::strcmp( entry->pName, name ) == 0 &&
                     ( entry->pSprite->getDisplayList()->getFlagsRW() & 1 ) !=
                         0 )
                    return entry->pSprite;
            }
            return nullptr;
        }

        uint16_t *FirstButtonAction( const FlashDisplayListEntry &entry ) {
            // Same DefineButton2 action offsets as FUN_0044b430.
            auto *tag = entry.pUnknown->pTagsArray;
            if ( !tag )
                return nullptr;
            return reinterpret_cast<uint16_t *>(
                tag + *reinterpret_cast<const int32_t *>( tag + 0x10 ) + 4 );
        }

        uint16_t *NextButtonAction( uint16_t *action ) {
            return *action
                       ? reinterpret_cast<uint16_t *>(
                             reinterpret_cast<uint8_t *>( action ) + *action )
                       : nullptr;
        }
        FlashSprite *DealerPanel( FlashSprite &root ) {
            for ( auto *entry = root.getDisplayList()->getFirstEntry(); entry;
                  entry = entry->pNext ) {
                if ( ( entry->Index == 533 || entry->Index == 772 ) &&
                     std::strcmp( entry->pName, "buy" ) == 0 &&
                     entry->pSprite && entry->isSprite() &&
                     ( entry->pSprite->getDisplayList()->getFlagsRW() & 1 ) !=
                         0 )
                    return entry->pSprite;
            }
            return nullptr;
        }

        void RunNativeAction( FlashSprite &root,
                              FlashResource &flash,
                              FlashSprite &owner,
                              uint16_t *action,
                              float time ) {
            if ( action == nullptr )
                return;
            auto &active = flash.getActiveClip();
            active.pSprite = &owner;
            owner.getDisplayList()->getAction().executeAction( action, time );
            active.pSprite = &root;
        }

        uint16_t *
        FindNativeAction( FlashSprite &sprite, uint32_t id, uint32_t key = 0 ) {
            for ( auto *entry = sprite.getDisplayList()->getFirstEntry(); entry;
                  entry = entry->pNext ) {
                if ( entry->Index != id || !entry->pRenderResource ||
                     entry->pRenderResource->getType() != 1 )
                    continue;
                for ( auto *action = FirstButtonAction( *entry ); action;
                      action = NextButtonAction( action ) ) {
                    if ( key == 0 ? ( action[1] & 8 ) != 0
                                  : ( action[1] >> 9 ) == key )
                        return action + 2;
                }
            }
            return nullptr;
        }

        int VehicleRow( uint32_t id ) {
            if ( id >= 819 && id <= 828 )
                return int( id ) - 818;
            if ( id == 831 || id == 832 )
                return int( id ) - 820;
            return 0;
        }

        constexpr uint32_t kHomeMovieCRC = 0xec962954;
        constexpr uint32_t kClubMovieCRC = 0x94d6f4e6;
        constexpr uint32_t kDriveInMovieCRC = 0x29da5383;
        bool IsTabButton( uint32_t crc, uint32_t id ) {
            switch ( crc ) {
            case kHomeMovieCRC:
                return id == 609 || id == 891 || id == 1628 || id == 1631 ||
                       id == 2048;
            case kClubMovieCRC:
                return id == 1121 || id == 1562 || id == 1606;
            case kDriveInMovieCRC:
                return id == 300;
            case ChallengeCRC:
                return id == 575 || id == 942;
            case ShopCRC:
                return id == 1066;
            default:
                return false;
            }
        }

        struct NativeMenuButton {
            FlashSprite *owner = nullptr;
            uint32_t id = 0;
        };

        template <typename Predicate>
        NativeMenuButton FindVisibleMenuButton( FlashSprite &sprite,
                                                const Predicate &matches,
                                                int depth = 0 ) {
            auto *entry = sprite.getDisplayList()->getFirstEntry();
            if ( depth == 32 || entry == nullptr )
                return {};
            while ( entry->pNext )
                entry = entry->pNext;
            for ( ; entry; entry = entry->pPrevious ) {
                if ( !entry->pRenderResource )
                    continue;
                if ( entry->pRenderResource->getType() == 1 &&
                     matches( entry->Index ) )
                    return { &sprite, entry->Index };
                if ( entry->isSprite() &&
                     ( entry->pSprite->getDisplayList()->getFlagsRW() & 1 ) !=
                         0 ) {
                    auto result = FindVisibleMenuButton( *entry->pSprite,
                                                         matches, depth + 1 );
                    if ( result.owner )
                        return result;
                }
            }
            return {};
        }

        uint32_t ParkedDialogMarker( uint32_t crc, uint32_t id ) {
            switch ( crc ) {
            case kHomeMovieCRC:
                return id == 265 ? 130 : 0;
            case kClubMovieCRC:
                return id == 335 ? 188 : 0;
            case kDriveInMovieCRC:
                return id == 287 || id == 840 ? 244 : 0;
            case ChallengeCRC:
                return id == 339 ? 219 : 0;
            case ShopCRC:
                return id == 397 ? 264 : 0;
            default:
                return 0;
            }
        }

        constexpr bool arrow( unsigned key ) {
            return key >= Left && key <= Down;
        }
        constexpr bool nextButton( unsigned i ) {
            return i == 795 || i == 798 || i == 1145 || i == 1148 ||
                   i == 1149 || i == 1321 || i == 1324;
        }
        constexpr bool replayButton( unsigned i ) {
            return i == 796 || i == 1146 || i == 1322;
        }
        constexpr bool retryButton( unsigned i ) {
            return i == 799 || i == 1150 || i == 1151 || i == 1325 || i == 1326;
        }
        constexpr bool resultAction( unsigned id,
                                     bool reward,
                                     bool allowRetry,
                                     bool allowReplay ) {
            if ( reward )
                return id == 1564 || ( id == 1566 && allowRetry );
            return nextButton( id ) || ( replayButton( id ) && allowReplay ) ||
                   ( retryButton( id ) && allowRetry );
        }
        static struct Focus {
            FlashResource *movie = nullptr;
            FlashSprite *scope = nullptr;
            Screen screen = Screen::General;
            unsigned id = 0, variant = 0;
            FlashUnknown *button =
                nullptr; // compare only; never dereference across frames
            uint64_t seen = 0;
            int row = 0;
        } focus;
        static FlashUnknown *highlight = nullptr;
        static FlashSprite *
        popup( FlashSprite &root, uint32_t crc, int depth = 0 ) {
            if ( depth >= 30 )
                return nullptr;
            auto *e = root.getDisplayList()->getFirstEntry();
            if ( !e )
                return nullptr;
            while ( e->pNext )
                e = e->pNext;
            for ( ; e; e = e->pPrevious ) {
                if ( !e->pSprite || !e->isSprite() )
                    continue;
                auto &child = *e->pSprite;
                auto *l = child.getDisplayList();
                if ( !( l->getFlagsRW() & 1 ) )
                    continue;
                const unsigned parked = ParkedDialogMarker( crc, e->Index );
                if ( parked ) {
                    bool hidden = false;
                    for ( auto *p = l->getFirstEntry(); p; p = p->pNext )
                        hidden |= p->Index == parked;
                    if ( !l->getFirstEntry() || hidden ||
                         l->getCurrentFrameIndex() <= 1 )
                        continue;
                    return &child;
                }
                const char *nm = e->pName;
                if ( l->getCurrentFrameIndex() > 1 &&
                     ( !strcmp( nm, "avert" ) || !strcmp( nm, "message" ) ||
                       !strcmp( nm, "popup" ) || !strcmp( nm, "msg" ) ) &&
                     FindVisibleMenuButton( child, []( unsigned ) {
                         return true;
                     } ).owner )
                    return &child;
                if ( auto *p = popup( child, crc, depth + 1 ) )
                    return p;
            }
            return nullptr;
        }
        struct Node {
            FlashSprite *owner;
            FlashUnknown *button;
            uint16_t *release;
            unsigned id;
            FlashRECT box;
            float x() const { return ( box.X + box.Width ) * .5f; }
            float y() const { return ( box.Y + box.Height ) * .5f; }
            bool contains( float x, float y ) const {
                return x >= box.X && x <= box.Width && y >= box.Y &&
                       y <= box.Height;
            }
        };
        struct Buttons {
            // Bound the walk, including nested and partially animated widgets.
            // These records expire at the end of one Flash update.
            Node nodes[176];
            int count = 0;
            bool keys[128]{};
            FlashSprite *keyOwner[128]{};
            uint16_t *keyAction[128]{};
            bool overflow = false;
            Node *find( unsigned id ) {
                for ( int i = 0; i < count; ++i )
                    if ( nodes[i].id == id )
                        return &nodes[i];
                return nullptr;
            }
            Node *hit( float x, float y ) {
                for ( int i = 0; i < count; ++i )
                    if ( nodes[i].contains( x, y ) )
                        return &nodes[i];
                return nullptr;
            }
            void add( Node n ) {
                if ( count < 176 )
                    nodes[count++] = n;
                else
                    overflow = true;
            }
            void collect( FlashSprite &s, int depth = 0 ) {
                if ( depth >= 30 ) {
                    overflow = true;
                    return;
                }
                auto *e = s.getDisplayList()->getFirstEntry();
                if ( !e )
                    return;
                while ( e->pNext )
                    e = e->pNext;
                for ( ; e; e = e->pPrevious ) {
                    if ( !e->pRenderResource )
                        continue;
                    if ( e->isSprite() ) {
                        if ( e->pSprite &&
                             ( e->pSprite->getDisplayList()->getFlagsRW() &
                               1 ) )
                            collect( *e->pSprite, depth + 1 );
                        continue;
                    }
                    if ( e->pRenderResource->getType() != 1 ||
                         !e->pUnknown->pTagsArray )
                        continue;
                    uint16_t *release = nullptr;
                    bool mouse = false;
                    for ( auto *a = FirstButtonAction( *e ); a;
                          a = NextButtonAction( a ) ) {
                        const unsigned code = a[1] >> 9;
                        if ( code && code < 128 && !keys[code] ) {
                            keys[code] = true;
                            keyOwner[code] = &s;
                            keyAction[code] = a + 2;
                        }
                        mouse |= ( a[1] & 511 ) != 0;
                        if ( !release && ( a[1] & 8 ) )
                            release = a + 2;
                    }
                    if ( !mouse )
                        continue;
                    FlashRECT b;
                    e->pUnknown->FUN_0044fc90( &b );
                    if ( !( b.X < b.Width && b.Y < b.Height ) )
                        continue;
                    add( { &s, e->pUnknown, release, e->Index, b } );
                }
            }
        };
        static bool validRow( FlashPlayer &p, int r ) {
            if ( r < 1 || r > 12 )
                return false;
            char path[64];
            std::snprintf( path, sizeof( path ),
                           "/vehicles/array_list/line%d/:IsValid", r );
            return p.getVariableAsInt( path ) != 0;
        }
        static unsigned rowId( int row ) {
            return row + ( row <= 10 ? 818 : 820 );
        }
        static void aim( Node *n ) {
            highlight = n ? n->button : nullptr;
            focus.button = highlight;
            focus.id = n ? n->id : 0;
        }
        // HUD_CHA /msg has its own confirmation, separate from GENERAL. It has
        // no buttons for the first 13 frames of the opening animation.
        static FlashSprite *pauseConfirmation( FlashSprite &root ) {
            auto *msg = VisibleChild( root, "msg" );
            if ( !msg )
                return nullptr;
            for ( auto *e = msg->getDisplayList()->getFirstEntry(); e;
                  e = e->pNext )
                if ( e->Index == 489 || e->Index == 502 )
                    return msg;
            return nullptr;
        }

        // The extra-challenge root always contains the spare mouse hitboxes.
        // Their IDs alone do not tell us which commands are actually available.
        // Look up the current controls each frame. Keep only the selected ID.
        static void extraActions( FlashSprite &root,
                                  FlashResource &flash,
                                  Buttons &buttons,
                                  Node *under,
                                  unsigned dispatcher,
                                  Key k,
                                  float time ) {
            auto &p = *flash.getPlayer();
            const bool success = dispatcher == 1501;
            const bool retry =
                p.getVariableAsInt( "/:IsRetry" ) == 1 &&
                ( !success || p.getVariableAsInt( "/:IsReward" ) == 0 );
            const bool replay =
                success && p.getVariableAsInt( "/:IsReplay" ) == 1;
            struct Item {
                unsigned id, code;
            };
            // Right to left: Next, Retry (if present), Replay (if present).
            Item items[3] = {
                { success ? 1503u : 1490u, FK_Validate }
            };
            unsigned count = 1;
            if ( retry )
                items[count++] = { success ? 1502u : 1489u, FK_Option2 };
            if ( replay )
                items[count++] = { retry ? 1504u : 1502u, FK_Option1 };
            auto dispatch = [&]( unsigned code ) {
                auto *action = FindNativeAction( root, dispatcher, code );
                if ( action )
                    RunNativeAction( root, flash, root, action, time );
            };
            if ( count == 1 ) {
                // Even a stationary pointer over a disabled button means Next.
                if ( k == Accept )
                    dispatch( FK_Validate );
                return;
            }
            int selected = -1, hovered = -1;
            for ( unsigned i = 0; i < count; ++i ) {
                if ( focus.id == items[i].id )
                    selected = int( i );
                if ( under && under->owner == &root &&
                     under->id == items[i].id )
                    hovered = int( i );
            }
            if ( arrow( k ) ) {
                const int from = selected >= 0  ? selected
                                 : hovered >= 0 ? hovered
                                                : 0;
                const int step = ( k == Left || k == Up ) ? 1 : -1;
                selected = ( from + step + int( count ) ) % int( count );
            }
            if ( padOwns ) {
                if ( selected < 0 )
                    selected = 0;
                auto id = items[selected].id;
                // On the reward path 1502's rollover checks only IsRetry, while
                // its release also checks IsReward. Use the actual replay
                // rollover.
                if ( id == 1502 && items[selected].code == FK_Option1 &&
                     p.getVariableAsInt( "/:IsRetry" ) == 1 )
                    id = 1504;
                auto *node = buttons.find( id );
                aim( node );
                focus.id = items[selected].id;
                if ( !node || !node->release || node->owner != &root )
                    return;
            } else
                selected = hovered;
            if ( k == Accept && selected >= 0 )
                dispatch( items[selected].code );
            else if ( k == Y && retry )
                dispatch( FK_Option2 );
            else if ( k == X && replay )
                dispatch( FK_Option1 );
        }

        // HUD (free ride) has a separate pause timeline from HUD_CHA. Do not
        // send Back to root button 1135: it would exit even through a nested
        // menu.
        static FlashSprite *freeRideDialog( FlashSprite &menus ) {
            auto *sub = VisibleChild( menus, "ss_menus" );
            auto *array = sub ? VisibleChild( *sub, "array" ) : nullptr;
            auto *spots = array ? VisibleChild( *array, "spots" ) : nullptr;
            auto *msg = spots ? VisibleChild( *spots, "msg" ) : nullptr;
            // The background appears before the clickable choices. During that
            // animation swallow Back here rather than closing the list
            // underneath.
            for ( auto *dlg : { VisibleChild( menus, "avert" ), msg } ) {
                if ( !dlg )
                    continue;
                for ( auto *e = dlg->getDisplayList()->getFirstEntry(); e;
                      e = e->pNext )
                    if ( e->Index == 582 || e->Index == 597 )
                        return dlg;
            }
            return nullptr;
        }
        static void freeRideBack( FlashSprite &root,
                                  FlashResource &flash,
                                  FlashSprite &menus,
                                  FlashSprite *dialog,
                                  float time,
                                  bool freeRideResume ) {
            auto send = [&]( FlashSprite &owner, unsigned id, unsigned key ) {
                auto *action = FindNativeAction( owner, id, key );
                if ( !action )
                    return false;
                RunNativeAction( root, flash, owner, action, time );
                return true;
            };
            if ( dialog ) {
                // Locked: OK. Confirmation / delete bookmark: No, even over
                // Yes.
                for ( unsigned id : { 589, 613, 706 } )
                    if ( send( *dialog, id, 0 ) )
                        return;
                return;
            }
            if ( flash.getPlayer()->getVariableAsInt( "/:IsAvert" ) )
                return;
            if ( freeRideResume ) {
                send( menus, 889,
                      0 ); // m_Resume click sets WhereTo=hud, close -> paou
                return;
            }
            // Photo mode can sit above the bookmark list. Its own Back can
            // cancel naming, leave photo settings, or return to its caller.
            auto *photo = VisibleChild( menus, "frame" );
            auto *bookmark = VisibleChild( menus, "frame_bm" );
            if ( photo || bookmark ) {
                if ( photo )
                    for ( unsigned id : { 996, 999, 1002, 1007 } )
                        if ( send( *photo, id, FK_Back ) )
                            return;
                if ( bookmark )
                    for ( unsigned id : { 1014, 1015, 1018, 1023 } )
                        if ( send( *bookmark, id, FK_Back ) )
                            return;
                return; // transitions and saving
            }
            if ( auto *sub = VisibleChild( menus, "ss_menus" ) ) {
                if ( auto *kbd = VisibleChild( *sub, "keyboard" ) ) {
                    const auto frameNo =
                        kbd->getDisplayList()->getCurrentFrameIndex();
                    if ( frameNo >= 2 && frameNo <= 15 &&
                         VisibleChild( *kbd, "keyboard" ) )
                        flash.getPlayer()->showFrame(
                            "close", "/menus/ss_menus/keyboard", true );
                    return;
                }
                // List -> bookmarks, options -> pause, bookmarks -> pause.
                for ( unsigned id : { 661, 762, 764 } )
                    if ( send( *sub, id, FK_Back ) )
                        return;
            }
        }

        bool inspection( FlashSprite &root,
                         FlashResource &flash,
                         FlashSprite *dealer,
                         FlashSprite *garage,
                         bool modal,
                         Key k,
                         float time ) {
            auto *inspect = modal                                     ? nullptr
                            : dealer                                  ? dealer
                            : garage                                  ? garage
                            : flash.getHeader()->HeaderCRC == ShopCRC ? &root
                                                                      : nullptr;
            static FlashSprite *seat = nullptr;
            static unsigned cabinMask = 0;
            if ( !inspect )
                seat = nullptr;
            if ( inspect ) {
                const unsigned exterior = garage                       ? 1864
                                          : !dealer                    ? 841
                                          : HasButton( *inspect, 526 ) ? 526
                                                                       : 765;
                const unsigned cabin = garage                       ? 1867
                                       : !dealer                    ? 844
                                       : HasButton( *inspect, 532 ) ? 532
                                                                    : 771;
                const bool inside = HasButton( *inspect, cabin );
                if ( inside || HasButton( *inspect, exterior ) ) {
                    SwitchShowroom::pending =
                        inside ? SwitchShowroom::View::Interior
                               : SwitchShowroom::View::Exterior;
                    focus = {};
                    if ( !inside )
                        seat = nullptr;
                    if ( inside ) {
                        // The interior buttons have distinct mouse-down and
                        // release actions. Never keep a VM action pointer
                        // between polls.
                        if ( seat != inspect ) {
                            seat = inspect;
                            cabinMask = 0;
                        }
                        const unsigned mask =
                            k == Back ? 0 : input.inspectionHeld;
                        const unsigned first = garage    ? 1869
                                               : !dealer ? 846
                                                         : cabin - 4;
                        for ( unsigned i = 0; i < 3; i++ ) {
                            const unsigned bit = 1u << i;
                            if ( !( ( cabinMask ^ mask ) & bit ) )
                                continue;
                            const unsigned tag = first + ( i == 0   ? 2
                                                           : i == 1 ? 0
                                                                    : 1 );
                            for ( auto *e = inspect->getDisplayList()
                                                ->getFirstEntry();
                                  e; e = e->pNext ) {
                                if ( e->Index != tag || !e->pRenderResource ||
                                     e->pRenderResource->getType() != 1 )
                                    continue;
                                for ( auto *a = FirstButtonAction( *e ); a;
                                      a = NextButtonAction( a ) ) {
                                    if ( a[1] & ( mask & bit ? 4 : 8 ) ) {
                                        RunNativeAction( root, flash, *inspect,
                                                         a + 2, time );
                                        break;
                                    }
                                }
                                break;
                            }
                        }
                        cabinMask = mask;
                        if ( k == Back )
                            seat = nullptr;
                    }
                    const unsigned code = k == Back ? FK_Back
                                          : ( !inside && k == Accept )
                                              ? FK_Validate
                                              : 0;
                    if ( code )
                        RunNativeAction(
                            root, flash, *inspect,
                            FindNativeAction( *inspect,
                                              inside ? cabin : exterior, code ),
                            time );
                    return true;
                }
            }
            seat = nullptr;
            return false;
        }

        bool confirmation( FlashSprite *scope,
                           FlashSprite *cinema,
                           uint32_t crc,
                           bool question,
                           bool missionPause,
                           bool ride,
                           bool opened,
                           Buttons &b,
                           Node *under,
                           Key k,
                           FlashSprite &root,
                           FlashResource &flash,
                           float time ) {
            // Use the two native releases, including on screens where Back is
            // consumed by a catch-all keyboard handler. Never assume a caption.
            unsigned yes = 0, no = 0;
            {
                auto pair = [&]( unsigned a, unsigned b ) {
                    if ( HasButton( *scope, a ) && HasButton( *scope, b ) ) {
                        yes = a;
                        no = b;
                    }
                };
                if ( crc == GeneralCRC ) {
                    if ( scope == cinema && question )
                        pair( 150, 151 );
                    else
                        pair( 441, 442 );
                } else if ( crc == ShopCRC ) {
                    for ( unsigned id :
                          { 294, 307, 327, 335, 340, 344, 355, 368, 376, 385 } )
                        pair( id, id + 1 );
                    pair( 344, 351 );
                } else if ( crc == kHomeMovieCRC ) {
                    for ( unsigned id : { 159, 163, 174, 206, 211, 235, 239 } )
                        pair( id, id + 1 );
                    pair( 243, 240 );
                } else if ( crc == ChallengeCRC ) {
                    for ( unsigned id : { 271, 285, 327, 332, 337 } )
                        pair( id, id + 1 );
                } else if ( crc == 0x60d7c77b ) {
                    for ( unsigned id : { 129, 144, 151 } )
                        pair( id, id + 1 );
                } else if ( missionPause )
                    pair( 503, 504 );
                else if ( ride ) {
                    pair( 612, 613 );
                    pair( 705, 706 );
                }
            }
            if ( yes ) {
                if ( opened && !input.touch ) {
                    input.cursor = false;
                    padOwns = true;
                }
                if ( padOwns ) {
                    // Move the pair focus only on explicit input; default (and
                    // keep) Yes rather than flipping to No whenever the focus
                    // id isn't yes yet (e.g. the frame the dialog appears, when
                    // the Yes button may not be collected yet).
                    if ( k == Left || k == Up )
                        aim( b.find( yes ) );
                    else if ( k == Right || k == Down )
                        aim( b.find( no ) );
                    else if ( focus.id == no && b.find( no ) )
                        aim( b.find( no ) );
                    else
                        aim( b.find( yes ) );
                }
                auto choose = [&]( unsigned id ) {
                    RunNativeAction( root, flash, *scope,
                                     FindNativeAction( *scope, id ), time );
                };
                if ( k == Back )
                    choose( no );
                else if ( k == Accept && !opened ) {
                    if ( padOwns )
                        choose( focus.id == yes ? yes : no );
                    else if ( under && under->owner == scope &&
                              ( under->id == yes || under->id == no ) )
                        choose( under->id );
                }
                return true;
            }
            // Key 323/Enter and the release of 324 are byte-identical.
            return false;
        }

        struct Router {
            FlashSprite &root;
            FlashResource &flash;
            FlashPlayer &p;
            Buttons &b;
            FlashSprite *list;
            Node *under;
            float time;
            Key k;
            bool rewardStage, cars;
            void key( unsigned code ) {
                if ( code < 128 && b.keys[code] )
                    RunNativeAction( root, flash, *b.keyOwner[code],
                                     b.keyAction[code], time );
            }
            void run( Node *n ) {
                if ( !n )
                    return;
                if ( !n->release )
                    return;
                if ( rewardStage && n->id == 1564 ) {
                    RunNativeAction(
                        root, flash, root,
                        FindNativeAction( root, 1563, FK_Validate ), time );
                    return;
                }
                if ( cars && n->owner == list && VehicleRow( n->id ) ) {
                    const int row = VehicleRow( n->id );
                    if ( !validRow( p, row ) )
                        return;
                    if ( p.getVariableAsInt(
                             "/vehicles/array_list:cur_line" ) != row ) {
                        for ( auto *e = list->getDisplayList()->getFirstEntry();
                              e; e = e->pNext ) {
                            if ( e->pRenderResource != n->button )
                                continue;
                            for ( auto *a = FirstButtonAction( *e ); a;
                                  a = NextButtonAction( a ) ) {
                                if ( a[1] & 1 ) {
                                    RunNativeAction( root, flash, *list, a + 2,
                                                     time );
                                    break;
                                }
                            }
                            break;
                        }
                    }
                    if ( p.getVariableAsInt(
                             "/vehicles/array_list:cur_line" ) != row )
                        return;
                }
                RunNativeAction( root, flash, *n->owner, n->release, time );
            }
            void native( FlashSprite *s, unsigned id, unsigned code ) {
                if ( s )
                    RunNativeAction( root, flash, *s,
                                     FindNativeAction( *s, id, code ), time );
            }
            bool clothingOrRental() {
                {
                    auto *rent = VisibleChild( root, "rent" );
                    if ( rent && HasButton( *rent, 798 ) ) {
                        auto *param = VisibleChild( *rent, "param" );
                        if ( k == Back )
                            native( rent, 795, 0 );
                        else if ( k == Y )
                            native( rent, 798, FK_Option2 );
                        else if ( k == X )
                            native( rent, 797, 0 );
                        else if ( k == Accept && under )
                            run( under );
                        else if ( k == Left || k == Right || k == Accept )
                            native( param, 775,
                                    k == Accept ? FK_Validate
                                    : k == Left ? FK_Left
                                                : FK_Right );
                        return true;
                    }
                }
                {
                    auto *items = VisibleChild( root, "ss_menu" );
                    if ( items && HasButton( *items, 1333 ) &&
                         HasButton( *items, 1334 ) ) {
                        // cl_ok, never the category selector or a purchase
                        // animation.
                        aim( nullptr );
                        if ( k == X && p.getVariableAsInt( "/:IsChangeColor" ) )
                            native( items, 1335, 0 );
                        else if ( k == Left || k == Right ) {
                            native( items, 1333,
                                    k == Left ? FK_Left : FK_Right );
                        } else if ( k == Back ) {
                            native( items, 1333, FK_Back );
                        } else if ( k == Accept ) {
                            // Keep the clickable arrows, Back and optional
                            // color action. With a parked cursor after pad
                            // navigation Validate buys this item.
                            auto *strip = VisibleChild( *items, "frames" );
                            if ( !padOwns && under &&
                                 ( ( under->owner == items &&
                                     ( under->id == 1334 ||
                                       under->id == 1335 ) ) ||
                                   ( under->owner == strip &&
                                     ( under->id == 1322 ||
                                       under->id == 1323 ) ) ) ) {
                                run( under );
                            } else if ( strip && HasButton( *strip, 1321 ) ) {
                                // Delegate ownership, affordability and coupons
                                // to SHOPS.
                                native( items, 1333, FK_Validate );
                            }
                        }
                        return true;
                    }
                }

                return false;
            }
            bool stepLine( FlashSprite &table ) {
                auto *step = VisibleChild( table, "change_line" );
                if ( !step )
                    return false;
                FlashClip line{ step, &flash };
                line.goToLabelAndPlay( k == Up ? "up" : "down", true );
                return true;
            }

            bool garageMenu( FlashSprite *garage ) {
                if ( HasButton( *garage, 1822 ) &&
                     HasButton( *garage, 1823 ) ) {
                    auto *param = VisibleChild( *garage, "param" );
                    aim( nullptr );
                    if ( k == Left || k == Right )
                        native( param, 1817, k == Left ? FK_Left : FK_Right );
                    else if ( k == X )
                        native( garage, 1826, 0 );
                    else if ( k == Y )
                        native( garage, 1825, 0 );
                    else if ( k == L )
                        native( garage, 1822, FK_SortLeft );
                    else if ( k == Back )
                        native( garage, 1823, 0 );
                    else if ( k == Accept ) {
                        if ( under )
                            run( under );
                        else
                            native( param, 1817, FK_Validate );
                    }
                    return true;
                }
                // Only the active HOME /ss_menu/array_list owns the car list,
                // including page boundaries and destination selection.
                {
                    auto *table = VisibleChild( *garage, "array_list" );
                    if ( table ) {
                        aim( nullptr );
                        // During transitions and on empty lists there may be
                        // no hit areas at all. Never fall through to the garage.
                        const bool rows = HasButton( *table, 1844 );
                        const bool alternate = HasButton( *table, 1859 );
                        if ( k == Back ) {
                            if ( HasButton( *table, 1840 ) )
                                native( table, 1840, FK_Back );
                            else if ( alternate )
                                p.showFrame( "list_ok", "/ss_menu/array_list",
                                             true );
                            return true;
                        }
                        if ( !alternate && ( !rows || !HasButton( *table, 1841 ) ) )
                            return true;
                        const int mode = p.getVariableAsInt( "/:Sort" );
                        const int row = p.getVariableAsInt(
                            "/ss_menu/array_list:cur_line" );
                        const int total = p.getVariableAsInt(
                            "/ss_menu/array_list:total_lines" );
                        const int first = p.getVariableAsInt(
                            "/ss_menu/array_list:cur_list_line" );
                        auto filled = [&]( int i ) {
                            return i >= 1 && i <= 12 && first >= 0 &&
                                   total >= i && first <= total - i;
                        };
                        // HOME places the buttons for rows 5/6 in reverse tag
                        // order.
                        auto rowButton = []( int i ) -> unsigned {
                            return i == 5 ? 1849 : i == 6 ? 1848 : 1843 + i;
                        };
                        if ( mode == 0 && total > 1 && filled( row ) ) {
                            char path[80];
                            std::snprintf(
                                path, sizeof( path ),
                                "/ss_menu/array_list/line%d/:IsChangeValid",
                                row );
                            canMoveCar = p.getVariableAsInt( path ) == 1;
                        }
                        if ( k == Up || k == Down ) {
                            // Let the timeline skip the source slot and update
                            // the data card and house together across pages.
                            if ( total > 1 && !stepLine( *table ) && alternate )
                                native( table, 1860, k == Up ? FK_Up : FK_Down );
                            return true;
                        }
                        if ( k == Y || k == Reverse ) {
                            if ( mode == 0 && total > 1 ) {
                                // The alternate change frame uses '1' for
                                // inversion and '7' for column selection.
                                if ( alternate )
                                    native( table, 1859, '1' );
                                else
                                    native( table, 1841, FK_SortInsert );
                            }
                            return true;
                        }
                        if ( k == X ) {
                            if ( !canMoveCar )
                                return true;
                            if ( alternate ) {
                                native( table, 1859, FK_Option1 );
                                return true;
                            }
                            // The native row release tests IsChangeValid again,
                            // selects a destination and sets /:Sort. Never
                            // perform a swap here.
                            const int old =
                                p.getVariableAsInt( "/:WhatMouseButton" );
                            p.setVariableValue( "/:WhatMouseButton", 1 );
                            native( table, rowButton( row ), 0 );
                            p.setVariableValue( "/:WhatMouseButton", old );
                            return true;
                        }
                        if ( k != Accept )
                            return true;
                        if ( !padOwns && under && under->owner == table ) {
                            if ( under->id < 1844 || under->id > 1855 ) {
                                run( under );
                                return true;
                            }
                            int target = 1;
                            while ( target <= 12 &&
                                    rowButton( target ) != under->id )
                                ++target;
                            if ( !filled( target ) )
                                return true;
                            // Motion and confirmation may arrive in the same
                            // poll, before rollover.
                            if ( target != row ) {
                                for ( auto *e = table->getDisplayList()
                                                    ->getFirstEntry();
                                      e; e = e->pNext ) {
                                    if ( e->pRenderResource != under->button )
                                        continue;
                                    for ( auto *a = FirstButtonAction( *e ); a;
                                          a = NextButtonAction( a ) ) {
                                        if ( a[1] & 1 ) {
                                            RunNativeAction( root, flash,
                                                             *table, a + 2,
                                                             time );
                                            break;
                                        }
                                    }
                                    break;
                                }
                                if ( p.getVariableAsInt(
                                         "/ss_menu/array_list:cur_line" ) !=
                                     target )
                                    return true;
                            }
                        } else if ( !filled( row ) )
                            return true;
                        // Move destinations are occupied slots identified by
                        // vehicle and house. Do not select the source again.
                        // sel_list_line is the one-based absolute source row.
                        if ( mode == 1 ) {
                            const int selected = p.getVariableAsInt(
                                "/ss_menu/array_list:sel_list_line" );
                            const int current = p.getVariableAsInt(
                                "/ss_menu/array_list:cur_line" );
                            if ( !filled( current ) ||
                                 selected == first + current )
                                return true;
                        }
                        native( table, alternate ? 1859 : 1841, FK_Validate );
                        return true;
                    }
                }

                return false;
            }
            bool
            showroom( FlashSprite *dealer, bool option, float mx, float my ) {
                // SHOPS text/no_text: rim and paint selectors share dispatcher
                // 447. Stay out of the spatial button chooser even with a
                // single item.
                if ( option ) {
                    aim( nullptr );
                    if ( k == Left || k == Right ) {
                        if ( p.getVariableAsInt( "/:nb_items" ) > 1 )
                            native( dealer, 447,
                                    k == Left ? FK_Left : FK_Right );
                        return true;
                    }
                    if ( k == Back ) {
                        native( dealer, 447, FK_Back );
                        return true;
                    }
                    if ( k == Accept ) {
                        if ( under )
                            run( under );
                        else if ( !b.overflow && b.find( 446 ) )
                            native( dealer, 447, FK_Validate );
                    }
                    return true;
                }

                // The main showroom is a carousel, not a row of focusable
                // shortcuts. 403/757 only exist at rent_stop. Do not steal
                // directions from the options widget (447), trade-in, data,
                // showroom camera or a dialog.
                const bool classicFloor = HasButton( *dealer, 757 );
                if ( classicFloor || HasButton( *dealer, 403 ) ) {
                    aim( nullptr );

                    const unsigned exitId = classicFloor ? 753 : 399;
                    auto *param = VisibleChild( *dealer, "param" );
                    if ( k == Left || k == Right ) {
                        // param_stop: original scripts own lockChca, wrap,
                        // animation, change_car, and the chca notification
                        // consumed by GMShop.
                        native( param, 94, k == Left ? FK_Left : FK_Right );
                        return true;
                    }
                    if ( k == Back ) {
                        native( dealer, exitId + 4, FK_Back );
                        return true;
                    }

                    if ( k == X ) {
                        native( param, 94, FK_Option1 );
                        return true;
                    }
                    if ( k == Y ) {
                        native( dealer, exitId + 4, FK_Option2 );
                        return true;
                    }
                    if ( k == L ) {
                        native( dealer, exitId + 4, FK_SortLeft );
                        return true;
                    }
                    if ( k != Accept )
                        return true;
                    // A live pointer takes priority over the default purchase.
                    // Look up the clickable panel before the wider underlying
                    // buy region.
                    for ( int i = 0; !padOwns && i < b.count; ++i ) {
                        auto &n = b.nodes[i];
                        if ( n.owner == dealer && n.id >= exitId &&
                             n.id < exitId + 4 && n.contains( mx, my ) ) {
                            run( &n );
                            return true;
                        }
                    }
                    if ( under ) {
                        run( under );
                        return true;
                    }
                    if ( !b.overflow && param && HasButton( *param, 95 ) &&
                         p.getVariableAsInt( "/:reward_type" ) == 0 &&
                         p.getVariableAsInt( "/:lockChca" ) == 0 &&
                         p.getVariableAsInt( "/:lockInnerView" ) == 0 )
                        native( param, 94, FK_Validate );
                    return true;
                }

                return false;
            }
            void vehicleList() {
                if ( k == Back ) {
                    native( &root, 839, FK_Back );
                    return;
                }
                if ( !list )
                    return;
                const unsigned table = HasButton( *list, 817 ) ? 817 : 836;
                if ( k == L || k == R || k == Y ) {
                    aim( nullptr );
                    focus.row = 0;
                    native( list, table,
                            k == L   ? FK_SortLeft
                            : k == R ? FK_SortRight
                                     : FK_SortInsert );
                    return;
                }
                if ( k == Up || k == Down ) {
                    if ( table == 836 ) {
                        native( list, table, k == Up ? FK_Up : FK_Down );
                        return;
                    }
                    int cur =
                        p.getVariableAsInt( "/vehicles/array_list:cur_line" );
                    int step = k == Up ? -1 : 1;
                    if ( cur < 1 || cur > 12 )
                        cur = step > 0 ? 0 : 13;
                    for ( int i = cur + step; i >= 1 && i <= 12; i += step ) {
                        if ( auto *n = b.find( rowId( i ) );
                             n && validRow( p, i ) ) {
                            aim( n );
                            focus.row = i;
                            return;
                        }
                    }
                    // Let the actual widget scroll at a page edge.
                    if ( cur >= 1 && cur <= 12 && validRow( p, cur ) )
                        run( b.find( step > 0 ? 830 : 829 ) );
                    return;
                }
                if ( k == Left || k == Right )
                    return;
                if ( padOwns && focus.row && validRow( p, focus.row ) )
                    aim( b.find( rowId( focus.row ) ) );
                if ( k == Accept ) {
                    if ( !padOwns && under )
                        run( under );
                    else if ( validRow(
                                  p, p.getVariableAsInt(
                                         "/vehicles/array_list:cur_line" ) ) )
                        native( list, table, FK_Validate );
                }
                return;
            }
        };

    } // namespace

    bool mapDialog( FlashSprite &root, FlashPlayer &player, uint32_t &key,
                    bool x, bool y ) {
        auto *msg = VisibleChild( root, "msg" );
        if ( !msg || !HasButton( *msg, 347 ) ) {
            auto *panel = VisibleChild( root, "popup_in_out" );
            auto *popup = panel ? VisibleChild( *panel, "popup" ) : nullptr;
            if ( !popup || ( !HasButton( *popup, 307 ) &&
                             !HasButton( *popup, 308 ) &&
                             !HasButton( *popup, 313 ) ) )
                return false;
            // Keep the popup's own target and travel actions. Do not
            // also run the map-wide GPS toggle or category switch.
            if ( !key && x != y )
                key = x ? FK_Option1 : FK_Option2;
            if ( key == FK_SortLeft || key == FK_SortRight )
                key = 0;
            return true;
        }
        // MAP/delete_bm has an empty Back action. Submit the native No
        // branch instead, without allowing the map to receive Back too.
        if ( key == FK_Back ) {
            player.setVariableValue( "/:Choice", "no" );
            key = FK_Validate;
        } else if ( key == FK_InGameLeft )
            key = FK_Left;
        else if ( key == FK_InGameRight )
            key = FK_Right;
        else if ( key != FK_Left && key != FK_Right && key != FK_Validate )
            key = 0;
        return true;
    }

    // Resolve against the updated display list. Only identity persists between
    // frames. Reacquire the live owner and action before dispatching a key.
    void process( FlashSprite &root, FlashResource &flash, float time ) {
        auto &active = flash.getActiveClip();
        active.pParent = nullptr;
        if ( input.player != flash.getPlayer() || !flash.getState() )
            return;
        Key k = input.command;
        const auto screen = input.page;
        padOwns = !input.cursor && !input.touch;
        highlight = nullptr;
        auto &p = *flash.getPlayer();
        const auto crc = flash.getHeader()->HeaderCRC;
        auto *scope = &root;
        // Extra challenge questions use a sibling of the normal popup.
        auto *cinema =
            crc == GeneralCRC ? VisibleChild( root, "msgCinematik" ) : nullptr;
        const bool question = cinema && HasButton( *cinema, 147 );
        const bool cineInfo = cinema && HasButton( *cinema, 113 );
        FlashSprite *list = nullptr, *dealer = nullptr;
        if ( screen == Screen::Help ) {
            scope = VisibleChild( root, "tutorial" );
        } else if ( screen == Screen::Pause ) {
            scope = VisibleChild( root, crc == ResultsCRC ? "menu" : "menus" );
        } else if ( screen == Screen::Vehicles ) {
            scope = VisibleChild( root, "vehicles" );
            if ( scope )
                list = VisibleChild( *scope, "array_list" );
        } else if ( screen == Screen::Dealer ) {
            dealer = DealerPanel( root );
            if ( dealer )
                scope = dealer;
        }
        dialog = screen == Screen::Help ? scope : popup( root, crc );
        const bool ride =
            screen == Screen::Pause && crc == FreeRideCRC && scope;
        auto *rideDialog = ride ? freeRideDialog( *scope ) : nullptr;
        if ( rideDialog && !dialog )
            dialog = rideDialog;
        const bool missionPause = screen == Screen::Pause && crc == ResultsCRC;
        auto *confirm = missionPause ? pauseConfirmation( root ) : nullptr;
        if ( confirm && !dialog )
            dialog = confirm;
        if ( dialog )
            scope = dialog;
        if ( screen == Screen::Popup && crc == GeneralCRC && !dialog ) {
            auto *help = VisibleChild( root, "tutorial" );
            if ( question || cineInfo )
                scope = cinema;
            else if ( help && HasButton( *help, 244 ) )
                scope = help;
            else
                scope = VisibleChild( root, "avert" );
        }
        if ( screen == Screen::Popup && scope )
            dialog = scope;

        if ( !scope ) {
            focus = {};
            return;
        }
        const bool modal =
            dialog || screen == Screen::Help || screen == Screen::Popup;
        if ( ride ) {
            // 889 and 890 coexist only on pause_stop, never in the submenus.
            const bool freeRideResume = !modal && HasButton( *scope, 889 ) &&
                                        HasButton( *scope, 890 ) &&
                                        !p.getVariableAsInt( "/:IsAvert" );
            if ( k == Back && ( !modal || scope == rideDialog ) ) {
                freeRideBack( root, flash, *scope, rideDialog, time,
                              freeRideResume );
                return;
            }
        }
        if ( missionPause ) {
            const bool pauseResume = !modal && HasButton( *scope, 709 ) &&
                                     HasButton( *scope, 710 ) &&
                                     !p.getVariableAsInt( "/:IsAvert" );
            // The tab dispatcher 710 only implements Enter / Left / Right.
            // On Back run the independent Resume click, never the active tab.
            if ( k == Back &&
                 ( pauseResume || ( confirm && scope == confirm ) ) ) {
                const unsigned id = pauseResume ? 709 : 504;
                if ( auto *action = FindNativeAction( *scope, id, 0 ) )
                    RunNativeAction( root, flash, *scope, action, time );
                return; // during opening, eat Back until the No handler exists
            }
        }
        // Only the route fly-through owns LS and the shoulders. Keep the
        // D-pad for the action row and leave nested vehicle lists untouched.
        input.routePreview = !modal && screen == Screen::Entry &&
                             crc == ChallengeCRC && !input.touch &&
                             HasButton( root, 627 ) &&
                             VisibleChild( root, "trackp" ) &&
                             p.getVariableAsInt( "/:IsTrackPreview" ) == 1;
        if ( input.routePreview &&
             ( k == L || k == R || ( input.fromStick && arrow( k ) ) ) )
            k = Idle;
        const bool cars = !modal && screen == Screen::Vehicles;
        const bool entry =
            !modal && screen == Screen::Entry && HasButton( root, 627 );
        const bool shop = !modal && dealer;

        auto *garage = !modal && crc == kHomeMovieCRC
                           ? VisibleChild( root, "ss_menu" )
                           : nullptr;
        if ( inspection( root, flash, dealer, garage, modal, k, time ) )
            return;
        const bool option = shop && HasButton( *dealer, 447 );
        const bool ranking = !modal && screen == Screen::Ranking;
        const bool rewardStage = ranking && HasButton( root, 1563 );
        unsigned extra = 0;
        if ( ranking && !rewardStage && crc == ResultsCRC ) {
            if ( HasButton( root, 1501 ) && HasButton( root, 1503 ) )
                extra = 1501;
            else if ( HasButton( root, 1488 ) && HasButton( root, 1490 ) )
                extra = 1488;
        }

        const bool buyQuestion =
            modal && crc == ShopCRC && HasButton( *scope, 293 ) &&
            HasButton( *scope, 294 ) && HasButton( *scope, 295 );

        unsigned variant = extra         ? extra
                           : buyQuestion ? 1
                           : option      ? 2
                           : rewardStage ? 3
                           : entry       ? 4
                           : modal       ? 5
                                         : 0;
        bool opened =
            focus.movie != &flash || focus.scope != scope ||
            focus.screen != screen || focus.variant != variant ||
            ( focus.seen + 1 != input.serial && focus.seen != input.serial );
        if ( opened ) {
            focus = {};
            focus.movie = &flash;
            focus.scope = scope;
            focus.screen = screen;
            focus.variant = variant;
        }
        focus.seen = input.serial;
        Buttons b;
        auto &view = flash.getState()->Viewport;
        auto *ratio = flash.getScreenRatioArray();
        if ( !ratio || !ratio[0] || !ratio[1] )
            return;
        b.collect( *scope );
        const float mx =
            ( gEdFlash.Input.MouseCoordinates[0] - view.X ) / ratio[0];
        const float my =
            ( gEdFlash.Input.MouseCoordinates[1] - view.Y ) / ratio[1];

        auto *under = padOwns ? nullptr : b.hit( mx, my );
        if ( b.overflow && k == Accept )
            return;
        if ( !padOwns ) {
            aim( nullptr );
            focus.row = 0;
        }
        if ( extra ) {
            extraActions( root, flash, b, under, extra, k, time );
            return;
        }

        Router router{ root,  flash, p, b,           list,
                       under, time,  k, rewardStage, cars };
        auto native = [&]( FlashSprite *s, unsigned id, unsigned code ) {
            router.native( s, id, code );
        };
        auto run = [&]( Node *n ) { router.run( n ); };
        auto key = [&]( unsigned code ) { router.key( code ); };
        if ( screen == Screen::Help ||
             ( modal && crc == GeneralCRC && HasButton( *scope, 244 ) ) ) {
            if ( padOwns )
                aim( b.find( 245 ) );
            if ( ( k == Accept || k == Back ) && HasButton( *scope, 244 ) &&
                 HasButton( *scope, 245 ) )
                native( scope, 244, FK_Validate );
            return;
        }

        if ( modal &&
             confirmation( scope, cinema, crc, question, missionPause, ride,
                           opened, b, under, k, root, flash, time ) )
            return;
        if ( modal && crc == ShopCRC ) {
            // Some OK panels also contain a full-screen test-drive key sink.
            for ( unsigned id :
                  { 312, 316, 323, 331, 358, 363, 371, 381, 388, 392, 395 } ) {
                if ( !HasButton( *scope, id ) )
                    continue;
                if ( k == Accept || k == Back )
                    native( scope, id, FK_Validate );
                return;
            }
        }
        if ( !modal && crc == ShopCRC && router.clothingOrRental() )
            return;
        if ( garage && router.garageMenu( garage ) )
            return;
        if ( shop && router.showroom( dealer, option, mx, my ) )
            return;
        // The list widgets own their row highlight and scroll position.
        // Leave selection and sorting with the active table, not a footer.
        if ( k != Idle && !modal &&
             ( crc == kHomeMovieCRC || crc == ShopCRC ) ) {
            auto table = FindVisibleMenuButton( *scope, [&]( unsigned id ) {
                return crc == kHomeMovieCRC
                           ? ( id == 1002 || id == 1031 || id == 1068 ||
                               id == 1101 )
                           : id == 1010 || id == 502;
            } );
            if ( table.owner ) {
                aim( nullptr );
                if ( k == Up || k == Down ) {
                    if ( !router.stepLine( *table.owner ) )
                        native( table.owner, table.id, k == Up ? FK_Up : FK_Down );
                } else if ( k == L || k == R )
                    native( table.owner, table.id,
                            k == L ? FK_SortLeft : FK_SortRight );
                else if ( k == Y || k == Reverse )
                    native( table.owner, table.id, FK_SortInsert );
                else if ( k == X && table.id == 1101 )
                    native( table.owner, table.id, FK_Option2 );
                else if ( k == X && table.id == 502 )
                    native( table.owner, table.id, FK_Option1 );
                else if ( k == X )
                    key( FK_Option1 );
                else if ( k == Accept && under )
                    run( under );
                else if ( k == Accept )
                    native( table.owner, table.id, FK_Validate );
                else if ( k == Back ) {
                    auto *menu = VisibleChild( root, "ss_menu" );
                    if ( table.id == 1010 && menu && HasButton( *menu, 1029 ) )
                        native( menu, 1029, FK_Back );
                    else
                        key( FK_Back );
                }
                return;
            }
        }
        const bool canReplay =
            ranking && !rewardStage && p.getVariableAsInt( "/:IsReplay" ) != 0;
        const bool canRetry = ranking && p.getVariableAsInt( "/:IsRetry" ) != 0;
        const bool activeRank =
            ranking && ( rewardStage || b.find( 1145 ) || b.find( 1148 ) ||
                         b.find( 1149 ) || b.find( 1321 ) || b.find( 1324 ) ||
                         b.find( 795 ) || b.find( 798 ) );
        if ( cars ) {
            router.vehicleList();
            return;
        }
        if ( k == Idle && !input.touch && input.nativeKey ) {
            switch ( input.nativeKey ) {
            case FK_Pause:
            case FK_Option3:
            case FK_Option4:
            case FK_WheelUp:
            case FK_WheelDown:
                key( input.nativeKey );
                return;
            }
        }
        if ( k == Back ) {
            if ( entry )
                native( &root, 628, FK_Back );
            else if ( modal && b.find( 442 ) && crc == GeneralCRC )
                run( b.find( 442 ) );
            else if ( b.keys[FK_Back] )
                key( FK_Back );
            else if ( modal && b.count == 1 && b.keys[FK_Validate] )
                key( FK_Validate );
            return;
        }
        if ( k == X || k == Y ) {
            if ( modal ) {
                key( k == X ? FK_Option1 : FK_Option2 );
                return;
            }
            if ( entry ) {
                if ( k == X || ( p.getVariableAsInt( "/:IsTraining" ) &&
                                 !p.getVariableAsInt( "/:IsChaLocked" ) ) )
                    native( &root, 627, k == X ? FK_Option1 : FK_Option2 );
            } else if ( activeRank ) {

                if ( k == Y && !canRetry )
                    return;
                if ( k == X && !canReplay )
                    return;
                for ( int i = 0; i < b.count; i++ ) {
                    auto &n = b.nodes[i];
                    if ( k == X        ? replayButton( n.id )
                         : rewardStage ? n.id == 1566
                                       : retryButton( n.id ) ) {
                        run( &n );
                        break;
                    }
                }
            } else if ( k == Y && b.keys[FK_SortInsert] && !b.keys[FK_Option2] )
                key( FK_SortInsert );
            else
                key( k == X ? FK_Option1 : FK_Option2 );
            return;
        }
        if ( k == Reverse ) {
            key( FK_SortInsert );
            return;
        }
        if ( k == L || k == R ) {
            if ( modal )
                return;
            auto tab = FindVisibleMenuButton( *scope, [&]( unsigned id ) {
                return IsTabButton( crc, id ) ||
                       ( missionPause && id == 710 ) || ( ride && id == 890 );
            } );
            if ( tab.owner )
                native( tab.owner, tab.id, k == L ? FK_Left : FK_Right );
            else
                key( k == L ? FK_SortLeft : FK_SortRight );
            return;
        }
        const unsigned direction = k == Left    ? FK_Left
                                   : k == Right ? FK_Right
                                   : k == Up    ? FK_Up
                                                : FK_Down;
        auto allowed = [&]( const Node &n ) {
            if ( !n.release )
                return false;
            if ( entry )
                return n.id >= 623 && n.id <= 626 &&
                       ( n.id < 625 ||
                         !p.getVariableAsInt( "/:IsChaLocked" ) ) &&
                       ( n.id != 626 || p.getVariableAsInt( "/:IsTraining" ) );
            if ( activeRank )
                return resultAction( n.id, rewardStage, canRetry, canReplay );
            if ( crc == ShopCRC && n.id == 33 )
                return false;
            return true;
        };
        Node *selected = nullptr;
        Node *primary = nullptr;
        int choices = 0;
        for ( int i = 0; i < b.count; i++ ) {
            auto &n = b.nodes[i];
            if ( !allowed( n ) )
                continue;
            ++choices;
            if ( focus.id == n.id &&
                 ( !focus.button || focus.button == n.button ) )
                selected = &n;
            if ( ( entry && n.id == 625 ) ||
                 ( activeRank &&
                   ( rewardStage ? n.id == 1564 : nextButton( n.id ) ) ) )
                primary = &n;
        }

        const bool spatial =
            entry || activeRank ||
            ( modal && choices > 1 && !b.keys[FK_Left] && !b.keys[FK_Up] ) ||
            ( !b.keys[FK_Validate] && !b.keys[FK_Left] && !b.keys[FK_Up] &&
              choices > 0 );
        if ( padOwns && !selected && spatial && !modal && !b.overflow ) {
            selected = primary;
            if ( !selected && !entry && !activeRank ) {
                for ( int i = 0; i < b.count; ++i )
                    if ( allowed( b.nodes[i] ) ) {
                        selected = &b.nodes[i];
                        break;
                    }
            }
        }
        if ( arrow( k ) ) {
            if ( !spatial && b.keys[direction] ) {
                aim( nullptr );
                key( direction );
                return;
            }
            if ( !spatial && ( b.keys[FK_Left] || b.keys[FK_Right] ||
                               b.keys[FK_Up] || b.keys[FK_Down] ) )
                return;
            auto *start = selected ? selected : primary;
            Node *best = nullptr, *wrap = nullptr;
            float score = 1e30f, edge = 1e30f;
            const bool horizontal = k == Left || k == Right;
            const float sign = k == Left || k == Up ? -1.f : 1.f;
            for ( int i = 0; i < b.count; i++ ) {
                auto &n = b.nodes[i];
                if ( !allowed( n ) )
                    continue;
                float x = n.x(), y = n.y();
                float diff = sign * ( horizontal ? x : y );
                const float cross =
                    start ? std::fabs( horizontal ? y - start->y()
                                                  : x - start->x() )
                          : 0.f;
                // First press starts at the edge it points to. Wrap goes to the
                // opposite edge.
                const float wrapScore = start ? diff + cross * 3.f : -diff;
                if ( wrapScore < edge ) {
                    edge = wrapScore;
                    wrap = &n;
                }
                if ( !start || &n == start )
                    continue;
                diff -= sign * ( horizontal ? start->x() : start->y() );
                if ( diff > 1.f && diff + cross * 3.f < score ) {
                    score = diff + cross * 3.f;
                    best = &n;
                }
            }
            if ( !best && !wrap && b.keys[direction] )
                key( direction );
            else
                aim( best ? best : wrap );
            return;
        }
        if ( padOwns && selected )
            aim( selected );
        if ( k != Accept )
            return;
        if ( padOwns ) {
            if ( selected )
                run( selected );

            else if ( !entry && !activeRank && b.keys[FK_Validate] &&
                      ( !modal || choices <= 1 || !spatial ) )
                key( FK_Validate );
            else if ( choices == 1 && modal )
                for ( int i = 0; i < b.count; ++i )
                    if ( allowed( b.nodes[i] ) ) {
                        run( &b.nodes[i] );
                        break;
                    }
            return;
        }
        if ( under ) {
            if ( entry && !allowed( *under ) )
                return;
            if ( activeRank && !allowed( *under ) &&
                 ( retryButton( under->id ) || replayButton( under->id ) ) )
                return;
            if ( !rewardStage || under->id != 1566 || canRetry )
                run( under );
            return;
        }
        if ( b.overflow )
            return;
        if ( modal ) {

            if ( choices == 1 && b.keys[FK_Validate] )
                key( FK_Validate );
            return;
        }
        if ( entry && b.find( 625 ) &&
             p.getVariableAsInt( "/:IsChaLocked" ) == 0 )
            native( &root, 627, FK_Validate );
        else if ( activeRank && primary ) {
            if ( rewardStage )
                native( &root, 1563, FK_Validate );
            else
                run( primary );
        }

        else if ( !ranking && !shop && !entry && !spatial &&
                  b.keys[FK_Validate] )
            key( FK_Validate );
    }
    // Only the selected button gets rollover while the cursor is stationary.
    // Restore the real pointer after testing the focused element.
    void hover( FlashResource &flash,
                FlashDisplayListEntry &e,
                edFlashInput *input,
                bool inScope ) {
        bool receiver = flash.getPlayer() == SwitchMenu::input.player;
        if ( receiver && !padOwns && !dialog ) {
            e.pUnknown->FUN_0044fdf0( input );
            return;
        }
        const float x = input->MouseCoordinates[0],
                    y = input->MouseCoordinates[1];
        const bool allow = receiver && !padOwns && inScope;
        if ( !allow ) {
            input->MouseCoordinates[0] = input->MouseCoordinates[1] = -10000.f;
            if ( receiver && padOwns && ( !dialog || inScope ) &&
                 highlight == e.pUnknown && !SwitchMenu::input.touch ) {
                FlashRECT box;
                e.pUnknown->FUN_0044fc90( &box );
                auto &v = flash.getState()->Viewport;
                auto *ratio = flash.getScreenRatioArray();
                input->MouseCoordinates[0] =
                    v.X + ( box.X + box.Width ) * .5f * ratio[0];
                input->MouseCoordinates[1] =
                    v.Y + ( box.Y + box.Height ) * .5f * ratio[1];
            }
        }
        e.pUnknown->FUN_0044fdf0( input );
        input->MouseCoordinates[0] = x;
        input->MouseCoordinates[1] = y;
    }
} // namespace SwitchMenu
