#include "shared.h"
#include "switch_dbg.h"
#include "gs_flash.h"
#if defined( OTDU_USE_SDL )
#include <SDL3/SDL.h>
#endif

#include "system/mng_opentdu_options.h"
#include "game/lobby/gm_lobby.h"
#include "game/lobby/mng_custom_race.h"

#include "movie_player.h"

#include "config/gs_config.h"
#include "core/locale.h"
#include "database/gs_database.h"
#include "player_data/gs_playerdata.h"
#include "render/gs_render.h"
#include "render/material.h"
#include "tdu_instance.h"
#include "world/gs_world.h"

#include "online/ed_net_gamespy_manager.h"
#include "system/gs_keyboard_pc.h"
#include "game/gs_tutorial.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/gm_world.h"
#include "gs_timer.h"
#include "input/ed_dev.h"
#include "input/input_device.h"
#include "input/gs_device.h"

#include "flash/implementation/flash_resource.h"

#ifdef OTDU_SWITCH
#include "game/mng_hud.h"
#include "game/game_mechanism.h"
#include "switch/menu_navigation.h"
#include "game/map/gm_map.h"
#include "input/devices/joystick.h"
#include "switch/button_prompts.h"
#include "switch/showroom_input.h"
#include <algorithm>
#include <cmath>
#include "system/gs_pc_options.h"
#endif

#ifdef OTDU_USE_IMGUI
#include "imgui.h"
#endif

static constexpr const char *kCommonFlashBankName = "common.bnk";

static constexpr int32_t kNumFontBanks = 4;
static constexpr const char *kFontBanks[kNumFontBanks] = {
    "font_jap.bnk", "font_cor.bnk", "font_chn.bnk", "font_ru.bnk" };

GSFlash gFlash = {};
GSFlash *gpFlash = nullptr;         // DAT_010e7284
bool gbFlashServiceCreated = false; // DAT_010e7280

#if defined( OTDU_SWITCH )
namespace {
    using namespace SwitchMenu;

    struct MenuPad {
        bool connected = false, heldX = false, heldY = false, pressX = false,
             pressY = false;
        float lookX = 0, lookY = 0, zoom = 0;
        unsigned dpad = 0, edge = 0, cabin = 0;
        float stickX = 0, stickY = 0, speed = 0;
        unsigned shoulders = 0, shoulderEdge = 0;
        Key held = Idle, direction = Idle;
        uint64_t repeatAt = 0;

        void sample() {
            bool x = false, y = false;
            const unsigned previous = dpad;
            const unsigned lastShoulders = shoulders;
            dpad = cabin = shoulders = 0;
            Key current = Idle;
            lookX = lookY = zoom = stickX = stickY = speed = 0;
            connected = false;
            for ( unsigned i = 0; i < gEdDev.MaxNumJoystick; ++i ) {
                auto *pad = gEdDev.getConnectedJoystick( i );
                if ( !pad || !pad->isGamepad() || !pad->isEnabled() )
                    continue;
                connected = true;
                const auto button = [&]( SDL_GamepadButton b ) {
                    return pad->isGamepadButtonDown( b );
                };
                x = button( SDL_GAMEPAD_BUTTON_NORTH );
                y = button( SDL_GAMEPAD_BUTTON_WEST );
                cabin =
                    ( x ? 1u : 0u ) | ( y ? 2u : 0u ) |
                    ( button( SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER ) ? 4u : 0u );
                if ( button( SDL_GAMEPAD_BUTTON_DPAD_LEFT ) )
                    dpad |= 1u << Left;
                if ( button( SDL_GAMEPAD_BUTTON_DPAD_RIGHT ) )
                    dpad |= 1u << Right;
                if ( button( SDL_GAMEPAD_BUTTON_DPAD_UP ) )
                    dpad |= 1u << Up;
                if ( button( SDL_GAMEPAD_BUTTON_DPAD_DOWN ) )
                    dpad |= 1u << Down;
                const float dx = pad->getGamepadAxis( SDL_GAMEPAD_AXIS_LEFTX );
                const float dy = pad->getGamepadAxis( SDL_GAMEPAD_AXIS_LEFTY );
                const float ax = std::fabs( dx ), ay = std::fabs( dy );
                const float radius = std::sqrt( dx * dx + dy * dy );
                if ( radius > .2f ) {
                    const float scale =
                        ( std::min( radius, 1.f ) - .2f ) / ( .8f * radius );
                    stickX = dx * scale;
                    stickY = dy * scale;
                }
                const bool l = button( SDL_GAMEPAD_BUTTON_LEFT_SHOULDER );
                const bool r = button( SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER );
                shoulders = unsigned( l ) | ( unsigned( r ) << 1 );
                speed = int( r ) - int( l );
                const float threshold = held == Idle ? .52f : .36f;
                if ( dpad ) {
                    for ( Key k : { Left, Right, Up, Down } )
                        if ( dpad == ( 1u << k ) )
                            current = k;
                } else if ( std::max( ax, ay ) >= threshold ) {
                    const bool horizontal =
                        held != Idle && std::fabs( ax - ay ) < .14f
                            ? held == Left || held == Right
                            : ax > ay;
                    current = horizontal ? ( dx < 0 ? Left : Right )
                                         : ( dy < 0 ? Up : Down );
                }
                const float rx = pad->getGamepadAxis( SDL_GAMEPAD_AXIS_RIGHTX );
                const float ry = pad->getGamepadAxis( SDL_GAMEPAD_AXIS_RIGHTY );
                const float len = std::sqrt( rx * rx + ry * ry );
                if ( len > .2f ) {
                    const float f =
                        ( std::min( len, 1.f ) - .2f ) / ( .8f * len );
                    lookX = rx * f;
                    lookY = ry * f;
                }
                zoom = pad->getGamepadAxis( SDL_GAMEPAD_AXIS_RIGHT_TRIGGER ) -
                       pad->getGamepadAxis( SDL_GAMEPAD_AXIS_LEFT_TRIGGER );
                if ( std::fabs( zoom ) < .1f )
                    zoom = 0;
                break;
            }
            pressX = x && !heldX;
            pressY = y && !heldY;
            heldX = x;
            heldY = y;
            edge = dpad & ~previous;
            shoulderEdge = shoulders == 3 ? 0 : shoulders & ~lastShoulders;
            const auto now = SDL_GetTicks();
            direction = Idle;
            if ( current != Idle && ( held != current || now >= repeatAt ) ) {
                direction = current;
                repeatAt = now + ( held == current ? 132 : 355 );
            }
            held = current;
        }
    };
    MenuPad menuPad;

    bool SwitchMenuBlocked() {
        return ( gpPCOptions && gpPCOptions->isMainMenuOpened() ) ||
               ( gpTutorial && gpTutorial->bPopupDisplayed ) ||
               ( gpActiveGameMode &&
                 gpActiveGameMode->isMessageBoxVisible() ) ||
               ( gpFlashMessageBox && ( gpFlashMessageBox->getDisplayState() !=
                                            ModalMessageBox::MMBDS_Closed ||
                                        gpFlashMessageBox->getNumOpenMsgBox() ||
                                        gpFlashMessageBox->getUnknownFlag() ) );
    }

    // Select the top-level movie once. Paused and non-interactive movies never
    // receive a second copy of the key when the first handler changes game
    // mode.
    void beginMenu( GSFlash &flash, float dt ) {
        auto &nav = SwitchMenu::input;
        const auto previous = nav.player;
        const auto previousPage = nav.page;
        nav.player = nullptr;
        nav.page = Screen::General;
        nav.routePreview = false;
        ++nav.serial;
        dialog = nullptr;
        canMoveCar = false;
        const auto mode = gpActiveGameMode
                              ? gpActiveGameMode->getCurrentGameMode()
                              : GM_Invalid;
        const char *movie = nullptr;
        if ( gpFlashMessageBox && ( gpFlashMessageBox->getDisplayState() !=
                                        ModalMessageBox::MMBDS_Closed ||
                                    gpFlashMessageBox->getNumOpenMsgBox() ||
                                    gpFlashMessageBox->getUnknownFlag() ) ) {
            nav.page = Screen::Popup;
            nav.player = gpFlashMessageBox->getFlashPlayer();
            movie = "GENERAL";
        } else if ( gpTutorial && gpTutorial->bPopupDisplayed ) {
            movie = "GENERAL";
            nav.page = Screen::Help;
        } else if ( gpOpenTDUOptions && gpOpenTDUOptions->isOpen() ) {
            movie = "OPENTDU";
        } else if ( gpPCOptions && gpPCOptions->isMainMenuOpened() ) {
            movie = "CONFIGPC";
        } else if ( gpActiveGM && gpActiveGM->isPauseMenuActive() ) {
            nav.page = Screen::Pause;
            nav.player = GetHudFlashPlayer();
        } else if ( gpActiveGameMode &&
                    !gpActiveGameMode->hasRequestedExit() ) {
            switch ( mode ) {
            case GM_Dressing:
            case GM_Home:
            case GM_Living:
                movie = "HOME";
                break;
            case GM_Garage:
                movie = "HOME";
                nav.page = Screen::Garage;
                break;
            case GM_Estates:
            case GM_AfterMarket:
            case GM_Goodies:
                movie = "SHOPS";
                break;
            case GM_Shop:
                movie = "SHOPS";
                nav.page = Screen::Dealer;
                break;
            case GM_Lobby:
                if ( auto *lobby = GetActiveLobby();
                     lobby && gpScenaric && !gpScenaric->isLobbyMapOpened() ) {
                    if ( lobby->isSwitchCustomMenuOpen() )
                        movie = "CUSTRACE";
                    else {
                        movie = "CHALLENG";
                        nav.page = lobby->getMngLobby().isVehicleListOpen()
                                       ? Screen::Vehicles
                                       : Screen::Entry;
                    }
                }
                break;
            case GM_Mission:
                if ( gpActiveGM && gpActiveGM->getGameMech() &&
                     gpActiveGM->getGameMech()->getCurrentState() ==
                         GameMechanism::MS_Ranking ) {
                    nav.player = GetHudFlashPlayer();
                    nav.page = Screen::Ranking;
                }
                break;
            case GM_CarShowCase:
                movie = "CAR_SHOW";
                break;
            case GM_AvatarShowcase:
                movie = "AVATAR";
                break;
            case GM_CinViewer:
                movie = "VIEWER";
                break;
            case GM_DriveIn:
                movie = "DRIVE_IN";
                break;
            case GM_Club:
                movie = "CLUB";
                break;
            case GM_InstantChallenge:
                movie = "ICE";
                break;
            default:
                break;
            }
        }
        if ( !nav.player && movie )
            nav.player = flash.getFlashPlayer( movie );
        if ( nav.player && !nav.player->getBoundFlashResource() )
            nav.player = nullptr;
        if ( !nav.player ) {
            // The map samples the pad in its existing movie path. Leave all
            // in-car keys with the original input mask.
            nav.cursor = false;
            SwitchShowroom::view = SwitchShowroom::View::None;
            return;
        }
        menuPad.sample();
        if ( !menuPad.connected )
            nav.player = nullptr;
        if ( !nav.player || nav.player != previous ||
             nav.page != previousPage ) {
            nav.cursor = false;
            SwitchShowroom::view = SwitchShowroom::View::None;
            menuPad.pressX = menuPad.pressY = false;
        }
        if ( !nav.player )
            return;
        if ( nav.page == Screen::Entry ) {
            nav.fromStick = !menuPad.dpad;
            nav.routeX = menuPad.stickX;
            nav.routeY = menuPad.stickY;
            nav.routeZoom = menuPad.zoom;
            nav.routeSpeed = menuPad.speed;
        }
        const float step = std::clamp( dt, 0.f, .05f );
        if ( SwitchShowroom::view != SwitchShowroom::View::None ||
             menuPad.direction != Idle ) {
            nav.cursor = false;
        } else if ( menuPad.lookX != 0.f || menuPad.lookY != 0.f ) {
            nav.x =
                std::clamp( nav.x + menuPad.lookX * step * .84f, .001f, .999f );
            nav.y = std::clamp( nav.y + menuPad.lookY * step * 1.48f, .001f,
                                .999f );
            nav.cursor = true;
        }
        SwitchShowroom::pending = SwitchShowroom::View::None;
        SwitchShowroom::horizontal = menuPad.lookX;
        SwitchShowroom::vertical = menuPad.lookY;
        SwitchShowroom::zoom = menuPad.zoom;
        SwitchShowroom::held = menuPad.dpad;
        SwitchShowroom::pressed = menuPad.edge;
        nav.inspectionHeld = menuPad.cabin;
    }

    Key command( uint32_t key ) {
        if ( input.touch )
            return Idle;
        // A held axis must not swallow a simultaneous confirmation.
        auto *cfg = gpConfig->pPlayerConfig;
        if ( cfg && IsActionPressed( cfg->pMenuBack ) )
            return Back;
        if ( cfg && IsActionPressed( cfg->pMenuValidate ) )
            return Accept;
        if ( cfg && IsActionPressed( cfg->pMenuSortLeft ) &&
             IsActionPressed( cfg->pMenuSortRight ) )
            return Idle;
        switch ( key ) {
        case FK_Validate:
            return Accept;
        case FK_Back:
            return Back;
        case FK_Option1:
            return X;
        case FK_Option2:
            return Y;
        case FK_SortLeft:
            return L;
        case FK_SortRight:
            return R;
        case FK_SortInsert:
            return Reverse;
        default:
            break;
        }
        if ( menuPad.pressX != menuPad.pressY )
            return menuPad.pressX ? X : Y;
        return menuPad.direction;
    }
} // namespace

void SwitchFlashTextInputArm() {
    SDL_Window *pWin = (SDL_Window *)gEdSys.getWindow();
    if ( pWin != nullptr && !SDL_TextInputActive( pWin ) ) {
        SwDbg( "swkbd: re-arm (was inactive)\n" );
        SDL_StartTextInput( pWin );
    }
}
#endif

GSFlash::GSFlash()
    : commonPath( "FRONTEND" ),
      rootPath( "FRONTEND" ),
      maxFlashMovies( 32 + 1 ),
      currentLevel( 0 ),
      unicodeFontID( 0 ),
      pNullMaterial( nullptr ),
      pMaskMaterial( nullptr ),
      p2DMMemory{ nullptr, nullptr },
      pActiveMoviePlayer( nullptr ),
      bInitialized( false ),
      bLevelSetupInProgress( false ),
      bUnknownBoolean( true ),
      bValidateButtonPressed( false ),
      bBackButtonPressed( false ),
      bOption1ButtonPressed( false ),
      bOption2ButtonPressed( false ),
      field84_0xfec( false ),
      bUseStick( true ),
      pGamepadButton0{ nullptr, nullptr, nullptr, nullptr } {
    // FUN_0099b590
    OTDU_ASSERT( gpFlash == nullptr );
    gpFlash = this;

    flashMovies.reserve( maxFlashMovies );
    moviePlayers.resize( maxFlashMovies ); // TODO:

    pContactType[0] = '\0';

    gbFlashServiceCreated = true;
}

GSFlash::~GSFlash() {
    // FUN_0099b510
    gbFlashServiceCreated = false;
    mutex.terminate();
}

bool GSFlash::initialize( TestDriveGameInstance * ) {
    // FUN_0099bac0
    if ( bInitialized ) {
        return true;
    }

    uint32_t nullMaterialSize = Render2DM::CalcSize( 0, 0 );

    // Null Material Fallback
    p2DMMemory[0] = TestDrive::Alloc( nullMaterialSize );

    pNullMaterial =
        Render2DM::Create( p2DMMemory[0], 0x230588678a67836d, 0, 0, 0, 0 );
    pNullMaterial->DepthTest = '\x01';
    pNullMaterial->DepthWrite = '\x02';
    pNullMaterial->AlphaTest = eComparisonFunction::CF_Never;
    pNullMaterial->SrcBlend = eBlendMode::BM_SrcAlpha;
    pNullMaterial->DstBlend = eBlendMode::BM_InvSrcAlpha;
    pNullMaterial->BlendOP = eBlendOP::BO_Add;
    pNullMaterial->AlphaSource = '\0';

    MaterialParameter *peVar8 = pNullMaterial->getParameterByIndex( 0 );
    ( peVar8->Flags ).NumPrelight = '\x01';
    ( peVar8->Flags ).NumTextures = '\0';

    MaterialLayer *iVar9 = peVar8->getLayer( 0 );
    iVar9->pLayerTextures[0].SamplerAddress[0] = MTM_Clamp;
    iVar9->pLayerTextures[0].SamplerAddress[1] = MTM_Clamp;

    render2DM[0].initialize( p2DMMemory[0] );
    pNullMaterial->OT = 0x2a; // TODO: I assume 0x2a maps to Flash RenderLayer
                              // (or smthing like that)

    gpWorld->pushGlobal2DM( &render2DM[0] );

    // Masked Material Fallback
    p2DMMemory[1] = TestDrive::Alloc( nullMaterialSize );

    pMaskMaterial =
        Render2DM::Create( p2DMMemory[1], 0x230588678a67836d, 0, 0, 0, 0 );
    pMaskMaterial->DepthTest = '\x02';
    pMaskMaterial->DepthWrite = '\x01';
    pMaskMaterial->AlphaTest = eComparisonFunction::CF_Less;
    pMaskMaterial->SrcBlend = eBlendMode::BM_SrcAlpha;
    pMaskMaterial->DstBlend = eBlendMode::BM_InvSrcAlpha;
    pMaskMaterial->BlendOP = eBlendOP::BO_Add;
    pMaskMaterial->AlphaSource = '\0';

    peVar8 = pMaskMaterial->getParameterByIndex( 0 );
    ( peVar8->Flags ).NumPrelight = '\x01';
    ( peVar8->Flags ).NumTextures = '\0';

    iVar9 = peVar8->getLayer( 0 );
    iVar9->pLayerTextures[0].SamplerAddress[0] = MTM_Clamp;
    iVar9->pLayerTextures[0].SamplerAddress[1] = MTM_Clamp;

    render2DM[1].initialize( p2DMMemory[1] );
    pMaskMaterial->OT = 0x2a;

    gpWorld->pushGlobal2DM( &render2DM[1] );

    mutex.initialize( "Flash" );

    void *pAudioPool =
        TestDrive::AllocAligned( GPSVoice::kMemoryPoolSize, 0x10 );
    audio.initialize( pAudioPool );

    mouse.initialize();

#ifdef OTDU_SWITCH
    SwitchPrompts::Initialize();
#endif
    bInitialized = true;

    gpRender->registerConfigListener( this );

    return true;
}

void GSFlash::tick( float totalTime, float deltaTime ) {
    // FUN_0099c730
    unknown.tick( totalTime, deltaTime );
    gpFlashMessageBox->tick();
#ifdef OTDU_SWITCH
    beginMenu( *this, gpTimer ? gpTimer->SystemDeltaTime : deltaTime );
#endif
    mouse.tick();

    audio.flushPendingSound();

    gEdFlash.Input.field6_0x10 = 0;
    uint32_t uVar8 = getInputMask();
#ifdef OTDU_SWITCH
    auto &nav = SwitchMenu::input;
    const bool touching = gEdFlash.Input.bMouseButton0Down ||
        gEdFlash.Input.bMouseButton1Down || gEdFlash.Input.bMouseButton2Down;
    static bool lastTouch = false;
    nav.touch = touching || lastTouch;
    lastTouch = touching;
    nav.nativeKey = uVar8;
    nav.command = nav.player ? command( uVar8 ) : SwitchMenu::Idle;
    bool dispatched = false;
#endif
    bool bVar7 = false;

    for ( MoviePlayer &moviePlayer : moviePlayers ) {
        pActiveMoviePlayer = &moviePlayer;
        MoviePlayer *pMVar2 = &moviePlayer;

        BankFlash::eBankFlashInit eVar3 = moviePlayer.MovieBank.getState();

        if ( eVar3 == BankFlash::eBankFlashInit::BFI_Unknown2 ||
             eVar3 == BankFlash::eBankFlashInit::BFI_Unknown3 ) {
            bVar7 = true;
            if ( !moviePlayer.MovieBank.isLoaded() ) {
                if ( eVar3 == BankFlash::eBankFlashInit::BFI_Unknown ) {
                    moviePlayer.MovieBank.loadFlashBank( true );
                }
                if ( moviePlayer.MovieBank.getState() ==
                     BankFlash::eBankFlashInit::BFI_Unknown3 ) {
                    pMVar2->MovieBank.markAsLoaded();
                    pMVar2->Flags = 0;
                    pMVar2->field3_0xac8 = 0;
                    pMVar2->IsMoviePaused = 0;
                    pMVar2->field5_0xad0 = 0;
                    setViewport( *pMVar2 );

                    if ( fontResources.isLoaded() ) {
                        FlashMaterial *pSVar10 = nullptr;
                        if ( fontResources.isLoaded() &&
                             ( 0 < fontResources.getNumMaterials() ) ) {
                            pSVar10 = fontResources.getMaterials();
                        }

                        void *puVar9 = fontResources.getFileInBank( 0 );
                        {
                            ScopedMutexLock lock = gpFlash->scopedLock();
                            FlashPlayer *pTickPlayer =
                                pMVar2->MovieBank.getFlashPlayer();
                            if ( pTickPlayer != nullptr &&
                                 pTickPlayer->getBoundFlashResource() != nullptr ) {
                                pTickPlayer->getBoundFlashResource()->setFontResource(
                                    puVar9, pSVar10 );
                            }
                        }
                    }
                }
            }
        } else if ( eVar3 == BankFlash::eBankFlashInit::BFI_Loaded ) {
            DrawList *pRVar1 = pMVar2->MovieBank.getDrawList();
            if ( pRVar1 != nullptr ) {
                pRVar1->reset();
            }

            if ( pActiveMoviePlayer->IsMoviePaused == 0 ) {
                uint32_t uVar6 = pActiveMoviePlayer->Flags;

                FlashPlayer *peVar5 = pMVar2->MovieBank.getFlashPlayer();
                if ( peVar5 == nullptr ||
                     peVar5->getBoundFlashResource() == nullptr ) {
                    SwDbg( "GSFlash::tick: loaded bank with no flash player\n" );
                    continue;
                }
                peVar5->getBoundFlashResource()->setUnknownBool3( uVar6 == 0 );

                if ( gEdFlash.Input.bMouseButton0Down != '\0' ) {
                    peVar5->setVariableValue( "/:WhatMouseButton", 0 );
                } else if ( gEdFlash.Input.bMouseButton1Down != '\0' ) {
                    peVar5->setVariableValue( "/:WhatMouseButton", 1 );
                } else if ( gEdFlash.Input.bMouseButton2Down != '\0' ) {
                    peVar5->setVariableValue( "/:WhatMouseButton", 2 );
                }
                uint32_t movieKey = ( uVar6 != 0 ) - 1 & uVar8;
#ifdef OTDU_SWITCH
                const auto crc = peVar5->getBoundFlashResource()->getHeader()->HeaderCRC;
                if ( nav.player ) {
                    movieKey = 0;
                    if ( !dispatched && !uVar6 && !pActiveMoviePlayer->field5_0xad0 &&
                         nav.player == peVar5 ) {
                        dispatched = true;
                        movieKey = SwitchMenu::kInputToken;
                    }
                } else if ( crc == 0xb568be44 && gpGMMap ) {
                    menuPad.sample();
                    if ( !uVar6 && !pActiveMoviePlayer->field5_0xad0 &&
                         !nav.touch && !SwitchMenuBlocked() &&
                         !SwitchMenu::mapDialog(
                             *peVar5->getBoundFlashResource()->getRoot(), *peVar5,
                             movieKey, menuPad.pressX, menuPad.pressY ) ) {
                        const bool editor = gpGMMap->isSwitchMapFilterPanelOpen();
                        const bool ready = editor || gpGMMap->acceptsSwitchMapShortcut( peVar5 );
                        const bool sort = movieKey == FK_SortLeft || movieKey == FK_SortRight;
                        if ( ready && menuPad.connected && ( !movieKey || sort ) ) {
                            // Only one edge, even if a shoulder is also bound to a menu key.
                            movieKey = menuPad.shoulderEdge == 1 ? FK_SortLeft
                                       : menuPad.shoulderEdge == 2 ? FK_SortRight : 0;
                        }
                        if ( editor && ( movieKey == FK_SortLeft || movieKey == FK_SortRight ) ) {
                            // Refresh the checkboxes after the native map1..4 action,
                            // before drawing the new category in this same frame.
                            const int before = peVar5->getVariableAsInt( "/:num_menu" );
                            // Button 619 gates the normal category action on
                            // filters_opened == 0. Keep the editor clip alive.
                            peVar5->setVariableValue( "/menu:filters_opened", 0 );
                            peVar5->tick( movieKey, pActiveMoviePlayer->field3_0xac8 != 0, false );
                            peVar5->setVariableValue( "/menu:filters_opened", 1 );
                            const int after = peVar5->getVariableAsInt( "/:num_menu" );
                            if ( after != before && after >= 1 && after <= 4 )
                                gpGMMap->updateSwitchMapFilterRows( after );
                            if ( !pActiveMoviePlayer->field5_0xad0 )
                                peVar5->getBoundFlashResource()->draw();
                            continue;
                        }
                        if ( ready && ( !movieKey || movieKey == FK_Option1 ||
                                        movieKey == FK_Option2 ) && menuPad.connected ) {
                            movieKey = 0;
                            const int tab = menuPad.pressX && !menuPad.pressY
                                                ? peVar5->getVariableAsInt( "/:num_menu" ) : 0;
                            // Button 619 opens the delete dialog only on the bookmarks tab.
                            if ( ( tab >= 1 && tab <= 3 ) ||
                                 ( tab == 4 && !editor && gpGMMap->hasSwitchMapBookmark() ) )
                                movieKey = FK_Option1;
                            else if ( menuPad.pressY && !menuPad.pressX && !editor )
                                gpGMMap->toggleSwitchMapGpsTarget();
                        }
                    }
                }
#endif
                peVar5->tick( movieKey,
                              pActiveMoviePlayer->field3_0xac8 != 0,
                              pActiveMoviePlayer->field5_0xad0 == 0 );
            }
        }
    }

#ifdef OTDU_SWITCH
    {
        // Commit the view confirmed during this tick (inspection() writes
        // pending). The camera ticks on the physics thread, so the committed
        // view is only written here (never cleared mid-tick) and is held
        // briefly across ticks where the movie didn't dispatch.
        static uint64_t sHeldSerial = 0;
        if ( SwitchShowroom::pending != SwitchShowroom::View::None ) {
            SwitchShowroom::view = SwitchShowroom::pending;
            sHeldSerial = input.serial;
        } else if ( input.serial - sHeldSerial > 8 ) {
            SwitchShowroom::view = SwitchShowroom::View::None;
        }
        // Reset the interior look only when actually leaving the interior
        // view.
        static bool bWasInterior = false;
        const bool bInterior =
            SwitchShowroom::view == SwitchShowroom::View::Interior;
        if ( !bInterior && bWasInterior ) {
            SwitchShowroom::yaw = SwitchShowroom::pitch = 0;
            SwitchShowroom::magnification = 1.f;
        }
        bWasInterior = bInterior;
    }
    if ( !dispatched )
        nav.cursor = false;
#endif
    pActiveMoviePlayer = nullptr;
    if ( !bVar7 && bLevelSetupInProgress ) {
        bLevelSetupInProgress = false;
        for ( FlashStreamListener *pListener : streamingListeners ) {
            pListener->onResourceStreamed();
        }
        streamingListeners.clear();
    }
}

void GSFlash::terminate() {
    // FUN_0099bed0
    if ( !bInitialized ) {
        return;
    }

    gpRender->unregisterConfigListener( this );
#ifdef OTDU_SWITCH
    SwitchPrompts::Shutdown();
#endif

    while ( 0 < currentLevel ) {
        FUN_0099bd60();
    }

    for ( int32_t i = 0; i < 2; i++ ) {
        if ( p2DMMemory[i] != nullptr ) {
            gpWorld->removeGlobal2DM( &render2DM[i] );
            render2DM[i].destroy();
            TestDrive::Free( p2DMMemory[i] );
            p2DMMemory[i] = nullptr;
        }
    }

    mutex.terminate();

    moviePlayers.clear();
    flashMovies.clear();

    audio.terminate();

    bInitialized = false;
}

void GSFlash::draw( float deltaTime ) {
    // FUN_0099b440
    for ( int32_t pass = 0; pass < 2; pass++ ) {
        const bool bOnTopPass = ( pass == 0 );

        for ( MoviePlayer &player : moviePlayers ) {
            if ( player.bOverlay != bOnTopPass ) {
                continue;
            }

            if ( player.MovieBank.isLoaded() && player.IsMoviePaused == 0 ) {
                gpRender->getRenderPass<eRenderPass::RP_2D>().bIs3DScene =
                    false;
                gpRender->getRenderPass<eRenderPass::RP_2D>()
                    .pScene->getFrustumWrite()
                    .setIs2DFrustum( true );

                DrawList *local_4 = player.MovieBank.getDrawList();
                if ( local_4 != nullptr ) {
                    gpRender->getRenderPass<eRenderPass::RP_2D>()
                        .pScene->enqueueDynamicDrawList( local_4 );
                }
            }
        }
    }
}

void GSFlash::grantMovieInput( const char *pMovieName ) {
    uint32_t level = 0u;
    uint32_t index = 0u;
    if ( !getFlashMovieIndex( &level, &index, pMovieName ) ) {
        return;
    }

    MoviePlayer *pPlayer = getMoviePlayer( (int32_t)level, (int32_t)index );
    if ( pPlayer == nullptr ) {
        return;
    }

    pPlayer->Flags = 0u;
}

void GSFlash::setMovieDrawnOnTop( const char *pMovieName, const bool bOnTop ) {
    uint32_t level = 0u;
    uint32_t index = 0u;
    if ( !getFlashMovieIndex( &level, &index, pMovieName ) ) {
        return;
    }

    MoviePlayer *pPlayer = getMoviePlayer( (int32_t)level, (int32_t)index );
    if ( pPlayer != nullptr ) {
        pPlayer->bOverlay = bOnTop;
    }
}

void GSFlash::pause() {
    // FUN_0099be80
    if ( gpFlashMessageBox->getDisplayState() !=
         ModalMessageBox::MMBDS_Closed ) {
        gpFlashMessageBox->close();
        gpFlashMessageBox->FUN_0099feb0();
    }

    audio.stopAllGroups();

    field84_0xfec = false;

    if ( 1 < currentLevel ) {
        FUN_0099be10();
    }

    FUN_0099bd60();
}

void GSFlash::setCommonPath( const char *pNewPath ) {
    commonPath.clear();
    commonPath += gpConfig->getResRootPath();
    commonPath += pNewPath;
    commonPath += "/";

    if ( !commonResources.isLoaded() ) {
        commonResources.setFilepath( commonPath.c_str() );
        commonResources.setFilename( kCommonFlashBankName );
    }

    updateUnicodeFontBank();
}

void GSFlash::setRootPath( const char *pNewPath ) {
    // "%s%s\\%s\\"
    rootPath.clear();
    rootPath += gpConfig->getResRootPath();
    rootPath += pNewPath;
    rootPath += "/";
    rootPath += gpConfig->getAssetQualityFolder();
    rootPath += "/";
}

void GSFlash::setMaxFlashMovies( const int32_t maxNumMovies ) {
    if ( !bInitialized ) {
        flashMovies.reserve( maxNumMovies );
        maxFlashMovies = maxNumMovies;
    }
}

void GSFlash::initGameMode( const eGameMode gameMode,
                            FlashEntity *pEntity,
                            const bool param_4 ) {
    // FUN_0099c9a0
    MngOpenTDUOptions::RegisterMovie();
    MngCustomRace::RegisterMovies(); // OTDU_ADDITION

    if ( currentLevel == 0 ) {
        initLevel( nullptr );
    }
    addMovieForGameMode( gameMode, pEntity );
    setupLevel( param_4 );

    // TODO: Flash resources seems to be paired with a single player. Is it
    // always the case/safe to assume?
    for ( uint32_t i = 0; i < flashMovies.size(); i++ ) {
        FlashMovie &movie = flashMovies[i];
        MoviePlayer &player = moviePlayers[i];

        if ( movie.GameMode == -1 ) {
            player.pEntityInstance = pEntity;
        }
    }

    if ( gameMode != eGameMode::GM_BootMenu ) {
        audio.loadFrontEndSounds();
    }
}

FlashPlayer *GSFlash::getFlashPlayer( const char *pName ) {
    // FUN_0099a950
    uint32_t validMode = 0u;
    uint32_t movieIndex = 0u;

    bool bVar1 = getFlashMovieIndex( &validMode, &movieIndex, pName );
    if ( bVar1 ) {
        MoviePlayer *pMVar2 = getMoviePlayer( validMode, movieIndex );
        if ( pMVar2 != nullptr && pMVar2->MovieBank.getState() ==
                                      BankFlash::eBankFlashInit::BFI_Loaded ) {
            return pMVar2->MovieBank.getFlashPlayer();
        }
    }

    return nullptr;
}

int32_t GSFlash::forEachLoadedPlayer(
    const std::function<void( FlashPlayer * )> &callback ) {
    int32_t numVisited = 0;

    for ( MoviePlayer &moviePlayer : moviePlayers ) {
        if ( moviePlayer.MovieBank.getState() !=
             BankFlash::eBankFlashInit::BFI_Loaded ) {
            continue;
        }

        FlashPlayer *pPlayer = moviePlayer.MovieBank.getFlashPlayer();
        if ( pPlayer == nullptr ) {
            continue;
        }

        callback( pPlayer );
        numVisited++;
    }

    return numVisited;
}

bool GSFlash::getFlashMovieIndex( uint32_t *pOutIsValidGameMode,
                                  uint32_t *pOutMovieIndex,
                                  const char *param_4 ) {
    // FUN_0099a490
    if ( flashMovies.empty() ) {
        OTDU_LOG_WARN(
            "Trying to retrieve flash movie but cache is empty...\n" );
        *pOutIsValidGameMode = 0;
        *pOutMovieIndex = 0;
        return false;
    }

    uint32_t matchingMovieIndex = 0;
    bool bVar1 = false;
    int32_t gameMode = -1;
    for ( FlashMovie &movie : flashMovies ) {
        bool bGMMatch =
            ( movie.GameMode == gpTestDriveInstance->getActiveGameMode() ||
              movie.GameMode < 0 );
        if ( StringCmpI( movie.Filename.c_str(), param_4 ) == 0 && bGMMatch ) {
            gameMode = movie.GameMode;
            *pOutIsValidGameMode = static_cast<uint32_t>( -1 < gameMode );
            bVar1 = true;
            break;
        }
        matchingMovieIndex++;
    }

    if ( !bVar1 ) {
        OTDU_LOG_WARN( "Unknown flash movie '%s'\n", param_4 );
        *pOutIsValidGameMode = 0;
        *pOutMovieIndex = 0;
        return false;
    }

    uint32_t movieIndex = 0;
    for ( uint32_t i = 0; i < flashMovies.size(); i++ ) {
        if ( i == matchingMovieIndex ) {
            *pOutMovieIndex = movieIndex;
            return true;
        }

        const FlashMovie &movie = flashMovies[i];
        if ( ( movie.GameMode == gameMode ) ||
             ( ( movie.GameMode < 0 && ( gameMode < 0 ) ) ) ) {
            movieIndex++;
        }
    }

    *pOutIsValidGameMode = 0;
    *pOutMovieIndex = 0;
    return false;
}

int32_t GSFlash::GetUnicodeFontIndex( const int32_t locale ) {
    // FUN_0099a050
    switch ( locale ) {
    case 5:
        return 0;
    case 6:
        return 1;
    case 7:
        return 2;
    case 8:
    case 9:
        return 3;
    default:
        return -1;
    }
}

FlashPlayer *GSFlash::getLoadedFlashPlayer( const int32_t levelIndex,
                                            const int32_t movieIndex ) {
    // FUN_0099a920
    MoviePlayer *pMoviePlayer = getMoviePlayer( levelIndex, movieIndex );
    if ( pMoviePlayer == nullptr || !pMoviePlayer->MovieBank.isLoaded() ) {
        return nullptr;
    }

    return pMoviePlayer->MovieBank.getFlashPlayer();
}

int32_t GSFlash::getUnicodeFontLocale() const {
    // FUN_0099a0a0
    switch ( unicodeFontID ) {
    case 0:
        return 5;
    case 1:
        return 6;
    case 2:
        return 7;
    case 3:
        return 8;
    default:
        return -1;
    }
}

void GSFlash::setUnicodeFontLocale( const int32_t locale ) {
    // FUN_0099c4b0
    const int32_t fontIndex = GetUnicodeFontIndex( locale );

    gEdFlash.Config.bUnknown2 = ( fontIndex == 3 );
    for ( MoviePlayer &player : moviePlayers ) {
        if ( player.MovieBank.isInUse() && player.MovieBank.isLoaded() &&
             player.MovieBank.getFlashPlayer() != nullptr &&
             player.MovieBank.getFlashPlayer()->getBoundFlashResource() !=
                 nullptr ) {
            player.MovieBank.getFlashPlayer()
                ->getBoundFlashResource()
                ->setUnknownFlag2( gEdFlash.Config.bUnknown2 );
        }
    }

    if ( fontIndex == unicodeFontID || fontIndex < 0 ||
         fontIndex >= kNumFontBanks ) {
        return;
    }

    unicodeFontID = fontIndex;
    fontResources.destroy();
    updateUnicodeFontBank();
    fontResources.initialize( false );

    for ( MoviePlayer &player : moviePlayers ) {
        if ( !player.MovieBank.isInUse() ) {
            continue;
        }

        FlashPlayer *pPlayer = player.MovieBank.getFlashPlayer();
        FlashResource *pResource =
            ( pPlayer != nullptr ) ? pPlayer->getBoundFlashResource() : nullptr;
        if ( pResource == nullptr ) {
            continue;
        }

        if ( !fontResources.isLoaded() ) {
            ScopedMutexLock lock = scopedLock();
            pResource->setFontResource( nullptr, nullptr );
            continue;
        }

        FlashMaterial *pMaterials = ( 0 < fontResources.getNumMaterials() )
                                        ? fontResources.getMaterials()
                                        : nullptr;
        void *pFontData = fontResources.getFileInBank( 0 );

        ScopedMutexLock lock = scopedLock();
        pResource->setFontResource( pFontData, pMaterials );
    }
}

void GSFlash::releaseUnicodeFont() {
    // FUN_0099b140
    unicodeFontID = -1;
    fontResources.destroy();

    for ( MoviePlayer &player : moviePlayers ) {
        FlashPlayer *pPlayer = player.MovieBank.getFlashPlayer();
        if ( !player.MovieBank.isInUse() || pPlayer == nullptr ||
             pPlayer->getBoundFlashResource() == nullptr ) {
            continue;
        }

        ScopedMutexLock lock = scopedLock();
        pPlayer->getBoundFlashResource()->setFontResource( nullptr, nullptr );
    }
}

int32_t GSFlash::getNumMovies( const int32_t param_1 ) {
    int32_t numPlayers = 0;

    for ( const MoviePlayer &player : moviePlayers ) {
        if ( player.MovieBank.isInUse() && player.Level == param_1 ) {
            numPlayers++;
        }
    }

    return numPlayers;
}

MoviePlayer *GSFlash::getMoviePlayer( int32_t levelIndex, int32_t movieIndex ) {
    // FUN_0099a780
    int32_t iVar3 = -1;
    for ( size_t i = 0; i < moviePlayers.size(); i++ ) {
        MoviePlayer &player = moviePlayers[i];

        if ( player.MovieBank.isInUse() ) {
            if ( player.Level == levelIndex ) {
                iVar3++;
                if ( iVar3 == movieIndex ) {
                    return &moviePlayers[i];
                }
            }
        }
    }
    OTDU_LOG_DEBUG(
        "Could not find movie player with level index %i and movie index %i\n",
        levelIndex, movieIndex );
    return nullptr;
}

void GSFlash::addMovieForGameMode( const int32_t param_1,
                                   FlashEntity *pEntity ) {
    for ( FlashMovie &movie : flashMovies ) {
        if ( movie.GameMode == param_1 ) {
            addMovie( movie, pEntity );
        }
    }
}

void GSFlash::addMovie( FlashMovie &movie, FlashEntity *pEntity ) {
    // FUN_0099aff0
    for ( MoviePlayer &player : moviePlayers ) {
        if ( !player.MovieBank.isInUse() ) {
            player.Level = currentLevel;
            player.pEntityInstance = pEntity;

            BankFlash::eBankFlashInit bankState = player.MovieBank.getState();
            if ( bankState != BankFlash::eBankFlashInit::BFI_Loaded ) {
                player.MovieBank.setUsed();
                // OTDU_ADDITION
                const std::string moviePath =
                    movie.RootPath.empty()
                        ? rootPath
                        : movie.RootPath + gpConfig->getAssetQualityFolder() +
                              "/";
                player.MovieBank.updateFilePaths( moviePath.c_str(),
                                                  movie.Filename.c_str() );
                player.MovieBank.setCommonBankRef( &commonResources );
            }
            player.MovieBank.setMaxNumVars( movie.NumDrawListVertices,
                                            movie.NumDrawListStrips,
                                            movie.MaxNumVars );
            player.MovieBank.setPlayerCallback( std::bind(
                &GSFlash::flashCallback, this, std::placeholders::_1 ) );
            return;
        }
    }

    OTDU_LOG_ERROR( "Failed to add movie: no more movie player available!" );
}

void GSFlash::flashCallback( const char *param_1 ) {
    // FUN_0099a6c0
    // FUN_0099a350 (inlined)
    if ( pActiveMoviePlayer != nullptr ) {
        OTDU_LOG_DEBUG( "FlashMessage '%s'\n", param_1 );

        std::vector<FlashMessage> messages;

        const char *pToken = param_1;
        while ( *pToken != '\0' ) {
            const char *pSeparator = strchr( pToken, ':' );
            const size_t tokenLength = ( pSeparator != nullptr )
                                           ? size_t( pSeparator - pToken )
                                           : strlen( pToken );

            const size_t entryCount = ( tokenLength + 3 ) / 4;
            const size_t firstEntry = messages.size();

            messages.resize( firstEntry + Max( entryCount, size_t( 1 ) ) );
            memcpy( &messages[firstEntry], pToken, tokenLength );

            pToken += tokenLength;
            if ( *pToken == ':' ) {
                pToken++;
            }
        }

        messages.emplace_back();

        FlashPlayer *pPlayer = pActiveMoviePlayer->MovieBank.getFlashPlayer();
        bool cVar4 = unknown.onMessage( messages.data(), pPlayer );

        if ( !cVar4 && pActiveMoviePlayer->pEntityInstance != nullptr ) {
            pActiveMoviePlayer->pEntityInstance->onMessage( messages.data(),
                                                            pPlayer );
        }
    }
}

static void FUN_0099a140( int8_t param_1, bool param_2, MoviePlayer *param_3 ) {
    // FUN_0099a140
    const uint32_t bit = 1u << ( param_1 & 0x1f );
    if ( param_2 ) {
        param_3->field5_0xad0 &= ~bit;
    } else {
        param_3->field5_0xad0 |= bit;
    }
}

static void FUN_0099a440( int8_t param_1,
                          bool param_2,
                          MoviePlayer *param_3,
                          ModalMessageBox::eDisplayState param_4 ) {
    // FUN_0099a440
    const uint32_t bit = 1u << ( param_1 & 0x1f );
    switch ( param_4 ) {
    case ModalMessageBox::MMBDS_Closed:
        break;
    case ModalMessageBox::MMBDS_Opening:
        if ( param_2 ) {
            param_3->field3_0xac8 |= bit;
        } else {
            param_3->field3_0xac8 &= ~bit;
        }
        return;
    case ModalMessageBox::MMBDS_Opened: {
        FUN_0099a140( param_1, param_2, param_3 );
        FlashPlayer *pFlashPlayer = param_3->MovieBank.getFlashPlayer();
        if ( pFlashPlayer != nullptr &&
             pFlashPlayer->getBoundFlashResource() != nullptr ) {
            pFlashPlayer->getBoundFlashResource()->setDrawMode(
                ( param_3->field5_0xad0 != 0 ) ? 2 : 0 );
        }
        return;
    }
    case ModalMessageBox::MMBDS_Closing:
        if ( param_2 ) {
            param_3->IsMoviePaused &= ~bit;
        } else {
            param_3->IsMoviePaused |= bit;
        }
        return;
    default:
        return;
    }
    // MMBDS_Closed falls here
    if ( param_2 ) {
        param_3->Flags &= ~bit;
    } else {
        param_3->Flags |= bit;
    }
}

void GSFlash::enablePlayer( const char *param_2,
                            ModalMessageBox::eDisplayState param_3,
                            bool param_4,
                            int8_t param_5 ) {
    // FUN_0099b3f0
    uint32_t local_4 = 0;
    uint32_t local_8 = 0;
    bool bVar1 = getFlashMovieIndex( &local_8, &local_4, param_2 );
    if ( bVar1 ) {
        MoviePlayer *pMVar2 = getMoviePlayer( local_8, local_4 );
        if ( pMVar2 != nullptr ) {
            FUN_0099a440( param_5, param_4, pMVar2, param_3 );
        }
    }
}

void GSFlash::FUN_0099a740() {
    // FUN_0099a740
    for ( auto &moviePlayer : moviePlayers ) {
        if ( moviePlayer.MovieBank.isInUse() ) {
            setViewport( moviePlayer );
        }
    }
}

void GSFlash::FUN_0099be10() {
    // FUN_0099be10
    for ( size_t iVar3 = 0; iVar3 < flashMovies.size(); iVar3++ ) {
        if ( flashMovies[iVar3].GameMode == -1 ) {
            moviePlayers[iVar3].pEntityInstance = nullptr;
        }
    }

    FUN_0099bd60();
}

void GSFlash::FUN_0099bd60() {
    // FUN_0099bd60
    currentLevel--;

    for ( auto &player : moviePlayers ) {
        if ( currentLevel < player.Level && player.MovieBank.isInUse() ) {
            player.MovieBank.destroy();
        }

        // TODO: Not sure why this is a separate routine in ASM?
        if ( currentLevel == player.Level && player.MovieBank.isInUse() ) {
            player.MovieBank.destroy();
        }
    }

    if ( currentLevel < 1 ) {
        fontResources.destroy();
        commonResources.destroy();
        gpFlashMessageBox->setPlayer( nullptr );
    }
}

void GSFlash::pushMovie( FlashMovie &movie ) { flashMovies.push_back( movie ); }

bool GSFlash::setMovieRootPath( const char *pMovieName,
                                const char *pRootPath ) {
    for ( FlashMovie &movie : flashMovies ) {
        if ( StringCmpI( movie.Filename.c_str(), pMovieName ) == 0 ) {
            movie.RootPath = pRootPath;
            return true;
        }
    }
    return false;
}

void GSFlash::setLocalizedStrings() {
    // FUN_016adfed (inlined)
    uint32_t validGM = 0;
    uint32_t movieIndex = 0;
    bool bVar1 =
        gpFlash->getFlashMovieIndex( &validGM, &movieIndex, "GENERAL" );
    if ( bVar1 ) {
        MoviePlayer *pMVar2 = gpFlash->getMoviePlayer( validGM, movieIndex );
        if ( pMVar2 != nullptr && pMVar2->MovieBank.isLoaded() &&
             pMVar2->MovieBank.getFlashPlayer() != nullptr ) {
            uint32_t uVar4 = 0;
            FlashPlayer *peVar3 = gpFlash->getFlashPlayer( "GENERAL" );
            gpDatabase->setFlashLocalization( uVar4, 0, peVar3 );
        }
    }

    bVar1 = gpFlash->getFlashMovieIndex( &validGM, &movieIndex, "CONFIGPC" );
    if ( bVar1 ) {
        MoviePlayer *pMVar2 = gpFlash->getMoviePlayer( validGM, movieIndex );
        if ( pMVar2 != nullptr && pMVar2->MovieBank.isLoaded() &&
             pMVar2->MovieBank.getFlashPlayer() != nullptr ) {
            uint32_t uVar4 = 0;
            FlashPlayer *peVar3 = gpFlash->getFlashPlayer( "CONFIGPC" );
            gpDatabase->setFlashLocalization( uVar4, 2, peVar3 );
        }
    }
}

void GSFlash::bindPlayerEntity( FlashEntity *param_1, const char *param_2 ) {
    // FUN_0099b0b0
    uint32_t local_8 = 0;
    uint32_t local_4 = 0;
    bool bVar1 = getFlashMovieIndex( &local_8, &local_4, param_2 );
    if ( bVar1 ) {
        MoviePlayer *pMVar2 = getMoviePlayer( local_8, local_4 );
        if ( pMVar2 != nullptr ) {
            pMVar2->pEntityInstance = param_1;
        }
    }
}

#ifdef OTDU_USE_IMGUI
void GSFlash::drawDebug( float deltaTime ) {
    ImGui::SeparatorText( "Movie Players" );
    for ( MoviePlayer &player : moviePlayers ) {
        if ( player.MovieBank.getName().empty() ) {
            continue;
        }

        ImGui::Indent();
        if ( ImGui::CollapsingHeader( player.MovieBank.getName().c_str() ) ) {
            ImGui::InputInt( "Level", &player.Level );
            ImGui::InputInt( "field3_0xac8", &player.field3_0xac8 );
            ImGui::InputInt( "IsMoviePaused", &player.IsMoviePaused );
            ImGui::InputInt( "field5_0xad0", &player.field5_0xad0 );
            ImGui::InputInt( "Flags", (int32_t *)&player.Flags );
        }
        ImGui::Unindent();
    }
    ImGui::SeparatorText( "Mouse" );
    ImGui::Text( "Position: %.3f %.3f (%.3f %.3f)",
                 mouse.MousePositionNormalized[0],
                 mouse.MousePositionNormalized[1], mouse.MousePosition[0],
                 mouse.MousePosition[1] );

    drawFrontEndSoundDebug();
}

void GSFlash::drawFrontEndSoundDebug() {
    ImGui::SeparatorText( "Front end sounds" );

    const auto &soundList = audio.getSoundList();
    ImGui::Text( "%zu messages from sounds.ini", soundList.size() );

    static char message[64] = "ig_move";
    static char group[FlashSounds::kMaxGroupNameLength] = "grpShift";
    static bool bLoop = true;

    ImGui::InputText( "Message", message, IM_ARRAYSIZE( message ) );
    ImGui::InputText( "Group", group, IM_ARRAYSIZE( group ) );
    ImGui::Checkbox( "Loop", &bLoop );

    if ( ImGui::Button( "Play" ) ) {
        std::string request = message;
        if ( group[0] != '\0' ) {
            request += ':';
            request += group;
        }
        audio.playFrontEndSound( request.data(), bLoop ? 1 : 0, false );
    }

    ImGui::SameLine();
    if ( ImGui::Button( "Stop group (cut)" ) ) {
        audio.stopGroup( group, 0.0f );
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Stop group (play out)" ) ) {
        audio.stopGroup( group, -1.0f );
    }

    for ( int32_t i = 0; i < FlashSounds::kNumVoices; i++ ) {
        if ( !audio.isVoicePlaying( i ) ) {
            continue;
        }
        const char *pGroup = audio.getVoiceGroup( i );
        ImGui::Text( "voice %d playing, group '%s'", i,
                     ( pGroup[0] != '\0' ) ? pGroup : "<none>" );
    }
}
#endif

bool GSFlash::onConfigurationChanged( const int32_t ) {
    // FUN_0099b1d0
    gpFlash->FUN_0099a740();
    return true;
}

bool GSFlash::FUN_0099b1e0( const int32_t param_1, const int32_t param_2 ) {
    // FUN_0099b1e0
    int32_t iVar2 = getNumMovies( param_2 );

    int32_t movieIndex = 0;
    if ( 0 < iVar2 ) {
        do {
            MoviePlayer *pMVar3 = getMoviePlayer( param_2, movieIndex );
            bool bVar1 = pMVar3->FUN_0099a3e0( param_1 );
            if ( bVar1 ) {
                return true;
            }
            movieIndex = movieIndex + 1;
        } while ( movieIndex < iVar2 );
    }

    return false;
}

bool GSFlash::FUN_0099b240( const char *param_2, const int32_t param_3 ) {
    // FUN_0099b240
    uint32_t local_8 = 0;
    uint32_t local_4 = 0;

    bool bVar1 = getFlashMovieIndex( &local_8, &local_4, param_2 );
    if ( bVar1 ) {
        MoviePlayer *pMVar2 = getMoviePlayer( local_8, local_4 );
        if ( pMVar2 != (MoviePlayer *)0x0 ) {
            return pMVar2->FUN_0099a3e0( param_3 );
        }
    }

    return false;
}

void GSFlash::registerFlashListener( FlashStreamListener *listener ) {
    streamingListeners.insert( listener );
}

void GSFlash::unregisterFlashListener( FlashStreamListener *listener ) {
    streamingListeners.erase( listener );
}

void GSFlash::initLevel( FlashEntity *param_1 ) {
    const char *pLanguage = gpPlayerData->getLanguage();

    PlayerDataLanguage language( pLanguage );

    int32_t languageFontID = 0;
    if ( language == kLangKO ) {
        languageFontID = 1;
    } else if ( language == kLangCH ) {
        languageFontID = 2;
    } else if ( language == kLangRU || language == kLangPO ) {
        languageFontID = 3;
    }

    if ( languageFontID != unicodeFontID ) {
        unicodeFontID = languageFontID;
        updateUnicodeFontBank();
    }

    addMovieForGameMode( -1, param_1 );
    addMovieForGameMode( -2, param_1 );
    setupLevel( false );
}

void GSFlash::updateUnicodeFontBank() {
    if ( !fontResources.isLoaded() ) {
        fontResources.setFilepath( commonPath.c_str() );
        OTDU_ASSERT( unicodeFontID < kNumFontBanks );
        const char *pFontBank = kFontBanks[unicodeFontID];
        fontResources.setFilename( pFontBank );
    }
}

void GSFlash::setupLevel( const bool param_1 ) {
    // FUN_0099c380
    bLevelSetupInProgress = true;
    fontResources.initialize( false );

    bool bHasInitPlayers = false;
    for ( MoviePlayer &player : moviePlayers ) {
        if ( player.MovieBank.isInUse() && player.Level == currentLevel &&
             !player.MovieBank.isLoaded() ) {
            initMoviePlayer( param_1, player );
            bHasInitPlayers = true;
        }
    }

    if ( param_1 ) {
        currentLevel++;
        return;
    }
    bLevelSetupInProgress = param_1;

    int32_t iVar5 = 0;
    if ( streamingListeners.empty() ) {
        iVar5 = currentLevel;
    } else {
        iVar5 = currentLevel;
        if ( 0 < iVar5 ) {
            if ( bHasInitPlayers ) {
                for ( FlashStreamListener *pListener : streamingListeners ) {
                    pListener->onResourceStreamed();
                }
            }
            streamingListeners.clear();
            iVar5 = currentLevel;
        }
    }

    if ( iVar5 == 0 ) {
        FlashPlayer *peVar6 = gpFlash->getFlashPlayer( "GENERAL" );
        // TODO: Unused output that was not optimized at compile time? (or weird
        // ghidra decomp?)
        uint32_t local_8 = 0;
        uint32_t local_4 = 0;
        getFlashMovieIndex( &local_8, &local_4, "CONFIGPC" );
        if ( peVar6 != nullptr ) {
            gpFlashMessageBox->setPlayer( peVar6 );
            mouse.setPlayer( peVar6 );
            peVar6->setVariableValue( "/:state_Cheats", 0u );
        }
    }

    currentLevel++;
}

void GSFlash::initMoviePlayer( bool param_1, MoviePlayer &param_2 ) {
    // FUN_0099c2a0
    FlashMaterial *pSVar5 = nullptr;
    BankFlash::eBankFlashInit eVar2 = param_2.MovieBank.getState();
    if ( eVar2 == BankFlash::eBankFlashInit::BFI_Loaded ) {
        eVar2 = BankFlash::eBankFlashInit::BFI_Loaded;
    LAB_0099c2d9:
        if ( !param_1 )
            goto LAB_0099c2df;
        if ( eVar2 != BankFlash::eBankFlashInit::BFI_Unknown3 ) {
            return;
        }
        param_2.MovieBank.markAsLoaded();
        param_2.Flags = 0;
        param_2.field3_0xac8 = 0;
        param_2.IsMoviePaused = 0;
        param_2.field5_0xad0 = 0;
        setViewport( param_2 );

        if ( !fontResources.isLoaded() ) {
            return;
        }
        if ( !fontResources.isLoaded() ) {
            pSVar5 = nullptr;
            goto LAB_0099c365;
        }

    LAB_0099c317:
        if ( 0 < fontResources.getNumMaterials() ) {
            pSVar5 = fontResources.getMaterials();
            goto LAB_0099c365;
        }
    } else {
        if ( param_1 ) {
            if ( eVar2 == BankFlash::eBankFlashInit::BFI_Unknown ) {
                param_2.MovieBank.loadFlashBank( true );
            }
            eVar2 = param_2.MovieBank.getState();
            goto LAB_0099c2d9;
        }
        param_2.MovieBank.loadFlashBank( false );

        eVar2 = param_2.MovieBank.getState();
    LAB_0099c2df:
        if ( eVar2 != BankFlash::eBankFlashInit::BFI_Loaded ) {
            return;
        }
        param_2.Flags = 0;
        param_2.field3_0xac8 = 0;
        param_2.IsMoviePaused = 0;
        param_2.field5_0xad0 = 0;
        setViewport( param_2 );
        if ( !fontResources.isLoaded() ) {
            return;
        } else {
            goto LAB_0099c317;
        }
    }
    pSVar5 = nullptr;
LAB_0099c365:
    FlashPlayer *peVar1 = param_2.MovieBank.getFlashPlayer();
    void *puVar4 = fontResources.getFileInBank( 0 );

    // FUN_00440990 (inlined)
    if ( peVar1 == nullptr || peVar1->getBoundFlashResource() == nullptr ) {
        SwDbg( "GSFlash::initMoviePlayer: no flash player for font resource\n" );
        return;
    }
    {
        ScopedMutexLock lock( &mutex );
        peVar1->getBoundFlashResource()->setFontResource( puVar4, pSVar5 );
    }
}

void GSFlash::setViewport( MoviePlayer &param_1 ) {
    // FUN_0099a2d0
    FlashRECT local_10 = { 0.0f, 0.0f, 1.0f, 1.0f };
    if ( gpConfig->b169Ratio ) {
        local_10.Y = -0.16667f;
        local_10.Height = 1.3333f;
    }

    {
        ScopedMutexLock lock( &mutex );
        FlashPlayer *pPlayer = param_1.MovieBank.getFlashPlayer();
        FlashResource *pResource =
            ( pPlayer != nullptr ) ? pPlayer->getBoundFlashResource() : nullptr;
        if ( pResource != nullptr ) {
            pResource->setViewport( local_10 );
        } else {
            // onConfigurationChanged()/FUN_0099a740() call this for every
            // in-use bank — including ones whose async load has not produced
            // a FlashPlayer yet. The original assumed it always exists.
            SwDbg( "GSFlash::setViewport: no player (state=%d)\n",
                   (int)param_1.MovieBank.getState() );
        }
    }
}

// SWF button-action key codes passed to FlashPlayer::tick each frame.
// Values < 0x20 follow the SWF spec; values >= 0x20 are ASCII character codes.

uint32_t GSFlash::getInputMask() {
    // FUN_0099aa60
    PlayerConfiguration *pPVar12 = gpConfig->pPlayerConfig;
    if ( gpConfig->NbMaxPlayers < 1 ) {
        return 0;
    }

#ifdef OTDU_SWITCH
    // On the map the left stick drives the free cursor, so the Flash UI only
    // takes the D-pad directions there
    const bool bSwitchMapMode =
        gpTestDriveInstance != nullptr &&
        gpTestDriveInstance->getActiveGameMode() == GM_Map;
#else
    const bool bSwitchMapMode = false;
#endif
    DeviceAction *pDirUp =
        bSwitchMapMode ? pPVar12->pInGameMenuUp : pPVar12->pMenuUp;
    DeviceAction *pDirDown =
        bSwitchMapMode ? pPVar12->pInGameMenuDown : pPVar12->pMenuDown;
    DeviceAction *pDirLeft =
        bSwitchMapMode ? pPVar12->pInGameMenuLeft : pPVar12->pMenuLeft;
    DeviceAction *pDirRight =
        bSwitchMapMode ? pPVar12->pInGameMenuRight : pPVar12->pMenuRight;

    bool bVar13 = IsActionPressed( pDirUp );
    bool bVar8 = IsActionPressed( pDirDown );
    bool bVar9 = IsActionPressed( pDirLeft );
    bool bVar10 = IsActionPressed( pDirRight );

    bool bVar11 = IsActionDown( pDirUp );
    bool bVar5 = IsActionDown( pDirDown );
    bool bVar6 = IsActionDown( pDirLeft );
    bool bVar7 = IsActionDown( pDirRight );

    if ( bUnknownBoolean ) {
        bVar13 |= IsActionPressed( pPVar12->pMapCursorUp );
        bVar8 |= IsActionPressed( pPVar12->pMapCursorDown );
        bVar9 |= IsActionPressed( pPVar12->pMapCursorLeft );
        bVar10 |= IsActionPressed( pPVar12->pMapCursorRight );

        bVar11 |= IsActionDown( pPVar12->pMapCursorUp );
        bVar5 |= IsActionDown( pPVar12->pMapCursorDown );
        bVar6 |= IsActionDown( pPVar12->pMapCursorLeft );
        bVar7 |= IsActionDown( pPVar12->pMapCursorRight );
    }

    bool bFrontEndDirections = true;
    if ( gpActiveGM != nullptr ) {
        const float gameSpeed =
            ( gpTimer != nullptr ) ? gpTimer->GameSpeed : 0.0f;
        const eGameMode activeGM =
            ( gpTestDriveInstance != nullptr )
                ? gpTestDriveInstance->getActiveGameMode()
                : GM_Invalid;
        const bool bPopupDisplayed = ( gpActiveGameMode != nullptr ) &&
                                     gpActiveGameMode->isMessageBoxVisible();
        if ( !gpActiveGM->isPauseMenuActive() && gameSpeed > 0.0f &&
             !bPopupDisplayed && activeGM != GM_GameModeEdit &&
             !gpActiveGM->usesFrontEndDirections() ) {
            bFrontEndDirections = false;
            if ( IsActionPressed( pPVar12->pInGameMenuUp ) ) {
                return FK_InGameUp;
            }
            if ( IsActionPressed( pPVar12->pInGameMenuDown ) ) {
                return FK_InGameDown;
            }
            if ( IsActionPressed( pPVar12->pInGameMenuLeft ) ) {
                return FK_InGameLeft;
            }
            if ( IsActionPressed( pPVar12->pInGameMenuRight ) ) {
                return FK_InGameRight;
            }
        }
    }

    if ( bFrontEndDirections ) {
        if ( ( ( bVar13 ) && ( !bVar6 ) ) && ( !bVar7 ) ) {
            return FK_Up;
        }
        if ( ( ( bVar8 ) && ( !bVar6 ) ) && ( !bVar7 ) ) {
            return FK_Down;
        }
        if ( ( ( bVar9 ) && ( !bVar11 ) ) && ( !bVar5 ) ) {
            return FK_Left;
        }
        if ( ( ( bVar10 ) && ( !bVar11 ) ) && ( !bVar5 ) ) {
            return FK_Right;
        }
    }

    if ( IsActionPressed( pPVar12->pMenuValidate ) || bValidateButtonPressed ) {
        bValidateButtonPressed = false;
        return FK_Validate;
    }

    if ( IsActionPressed( pPVar12->pMenuBack ) || bBackButtonPressed ) {
        bBackButtonPressed = false;
        return FK_Back;
    }

    bVar13 = IsActionPressed( pPVar12->pMenuPause );
    if ( bVar13 ) {
        return FK_Pause;
    }
    bVar13 = IsActionPressed( pPVar12->pMenuSortInsert );
    if ( bVar13 ) {
        return FK_SortInsert;
    }
    bVar13 = IsActionPressed( pPVar12->pMenuOption3 );
    if ( bVar13 ) {
        return FK_Option3;
    }

    const MouseState &mouseState = gpDevice->getMouseState();
    if ( mouseState.pChannelLeft != nullptr &&
         mouseState.pChannelUp != nullptr ) {
        if ( mouseState.pChannelWheelDown != nullptr &&
             ( ( mouseState.pChannelWheelDown->Flags ) & 0x80 ) != 0 ) {
            return FK_WheelDown;
        }
        if ( mouseState.pChannelWheelUp != nullptr &&
             ( ( mouseState.pChannelWheelUp->Flags ) & 0x80 ) != 0 ) {
            return FK_WheelUp;
        }
    }

    bVar13 = IsActionPressed( pPVar12->pMenuOption1 );
    if ( bVar13 || bOption1ButtonPressed != false ) {
        bOption1ButtonPressed = false;
        return FK_Option1;
    }

    bVar13 = IsActionPressed( pPVar12->pMenuOption2 );
    if ( bVar13 || bOption2ButtonPressed != false ) {
        bOption2ButtonPressed = false;
        return FK_Option2;
    }

    bVar13 = IsActionPressed( pPVar12->pMenuSortRight );
    if ( bVar13 ) {
        return FK_SortRight;
    }
    bVar13 = IsActionPressed( pPVar12->pMenuSortLeft );
    if ( bVar13 ) {
        return FK_SortLeft;
    }
    bVar13 = IsActionPressed( pPVar12->pMenuOption4 );
    if ( bVar13 ) {
        return FK_Option4;
    }

    if ( field84_0xfec != false ) {
        for ( int32_t i = 0; i < 4; i++ ) {
            Device *pDevice = gEdDev.getDevice( eDeviceType::DT_Other, i );
            if ( pDevice == nullptr || !pDevice->isEnabled() ) {
                continue;
            }

            if ( pGamepadButton0[i] == nullptr ) {
                FUN_0099a9e0();
                if ( pGamepadButton0[i] == nullptr ) {
                    return 0;
                }
            }

            if ( ( pGamepadButton0[i]->Flags & 0x10 ) != 0 ) {
                return FK_Validate;
            }
        }
    }

    return 0;
}

void GSFlash::FUN_0099a9e0() {
    // FUN_0099a9e0
    for ( int32_t i = 0; i < 4; i++ ) {
        pGamepadButton0[i] = nullptr;
    }

    for ( int32_t i = 0; i < 4; i++ ) {
        Device *pDevice = gEdDev.getDevice( eDeviceType::DT_Other, i );
        if ( pDevice != nullptr && pDevice->isEnabled() ) {
            pGamepadButton0[i] = pDevice->getChannel( "BUTTON_0" );
        }
    }
}

bool UnknownEntity::onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) {
    // FUN_0099b7a0
    switch ( *pMessage ) {
    case ModalMessageBox::kCloseMessageBox: {
        gpFlashMessageBox->FUN_0099fcc0();
        return true;
    };

    case ModalMessageBox::kOpenMessageBox: {
        gpFlashMessageBox->FUN_009a0110();
        return true;
    };

    case ModalMessageBox::kFriendAccept: {
        if ( gpConfig->pPlayerConfig != nullptr ) {
            ClearActionFlags( gpConfig->pPlayerConfig->pInGameMenuLeft );
        }

        for ( int32_t iVar10 = 0; iVar10 < gpFlash->getNumMovies( 1 );
              iVar10++ ) {
            MoviePlayer *pMVar8 = gpFlash->getMoviePlayer( 1, iVar10 );
            if ( pMVar8 != nullptr ) {
                pMVar8->Flags = pMVar8->Flags & 0xffffdfff;
            }
        }

        gpEdNetGamespyManager->acceptFriendRequest();
        return true;
    };

    case ModalMessageBox::kFriendCancel: {
        for ( int32_t iVar10 = 0; iVar10 < gpFlash->getNumMovies( 1 );
              iVar10++ ) {
            MoviePlayer *pMVar8 = gpFlash->getMoviePlayer( 1, iVar10 );
            if ( pMVar8 != nullptr ) {
                pMVar8->Flags = pMVar8->Flags & 0xffffdfff;
            }
        }

        gpEdNetGamespyManager->denyFriendRequest();
        return true;
    };

    case ModalMessageBox::kMouseIn: {
        gpFlash->getMouse()->ActiveCursorType = eFlashCursorType::FCT_Camera;
        gpFlash->getMouse()->field13_0x31 = true;
        return true;
    };

    case ModalMessageBox::kMouseOut: {
        gpFlash->getMouse()->field13_0x31 = false;
        return true;
    };

    case ModalMessageBox::kCamera:
    case ModalMessageBox::kAnswerNo: {
        gpFlashMessageBox->FUN_0099fc80();
        return true;
    };

    case ModalMessageBox::kTextFocus: {
        char local_20[32];
        bool bVar4 = pPlayer->getVariableAsString( "/:TextToFocus", local_20 );
        if ( !bVar4 ) {
            return true;
        }
        gKeyboardPC.CurNumKeyStrokes = 0;
        gKeyboardPC.KeyStrokeIndex = 0;
        gKeyboardPC.field_0x124 = gKeyboardPC.MaxNumKeyStrokes + -1;
        pPlayer->FUN_00441200( local_20 );
#if defined( OTDU_SWITCH )
        SwDbg( "kTextFocus: '%s'\n", local_20 );
        SwitchFlashTextInputArm();
#endif
        return true;
    };

    case ModalMessageBox::kClms:
    case ModalMessageBox::kAnswerYes:
    case ModalMessageBox::kAnswerOk: {
        gpFlashMessageBox->answer = ePopupAnswer::PA_Accept;
        if ( gpFlashMessageBox->displayState !=
             ModalMessageBox::eDisplayState::MMBDS_Opened ) {
            return true;
        }
        gpFlashMessageBox->displayState =
            ModalMessageBox::eDisplayState::MMBDS_Closing;
        return true;
    };

    case ModalMessageBox::kTutorialOut: {
        gpTutorial->bPopupDisplayed = false;
        if ( gpActiveGameMode != nullptr &&
             gpActiveGameMode->getCurrentGameMode() == GM_Lobby ) {
            static_cast<GMLobby *>( gpActiveGameMode )
                ->setPreviewCameraEnabled( true );
        }
        gpScenaric->getIntroTutorial().setModalHintVisible( false );
        gpFlash->getMouse()->field12_0x30 = bSavedMouseFlag;
        return true;
    }

    case ModalMessageBox::kWend: {
        gpFlashMessageBox->FUN_0099feb0();
        return true;
    };

    case ModalMessageBox::kTutorialIn: {
        bSavedMouseFlag = gpFlash->getMouse()->field12_0x30;
        gpFlash->getMouse()->field12_0x30 = false;
        gpScenaric->getIntroTutorial().setModalHintVisible( true );
        gpTutorial->bPopupDisplayed = true;
        if ( gpActiveGameMode != nullptr &&
             gpActiveGameMode->getCurrentGameMode() == GM_Lobby ) {
            static_cast<GMLobby *>( gpActiveGameMode )
                ->setPreviewCameraEnabled( false );
        }
        return true;
    };

    default:
        break;
    }

    return false;
}

void GSFlash::setLevelMoviesFlag( const int32_t levelIndex,
                                  const int32_t flagType,
                                  const int32_t bit,
                                  const bool bEnable ) {
    // FUN_0099b290
    const int32_t numMovies = getNumMovies( levelIndex );
    const uint32_t mask = 1u << ( bit & 0x1f );
    for ( int32_t movieIndex = 0; movieIndex < numMovies; movieIndex++ ) {
        MoviePlayer *pMoviePlayer = getMoviePlayer( levelIndex, movieIndex );
        if ( pMoviePlayer == nullptr ) {
            continue;
        }
        switch ( flagType ) {
        case 0:
            pMoviePlayer->Flags = bEnable ? ( pMoviePlayer->Flags & ~mask )
                                          : ( pMoviePlayer->Flags | mask );
            break;
        case 1:
            pMoviePlayer->field3_0xac8 =
                bEnable ? ( pMoviePlayer->field3_0xac8 | mask )
                        : ( pMoviePlayer->field3_0xac8 & ~mask );
            break;
        case 2:
            pMoviePlayer->field5_0xad0 =
                bEnable ? ( pMoviePlayer->field5_0xad0 & ~mask )
                        : ( pMoviePlayer->field5_0xad0 | mask );
            {
                FlashPlayer *pFlashPlayer =
                    pMoviePlayer->MovieBank.getFlashPlayer();
                if ( pFlashPlayer != nullptr &&
                     pFlashPlayer->getBoundFlashResource() != nullptr ) {
                    pFlashPlayer->getBoundFlashResource()->setDrawMode(
                        ( pMoviePlayer->field5_0xad0 != 0 ) ? 2 : 0 );
                }
            }
            break;
        case 3:
            pMoviePlayer->IsMoviePaused =
                bEnable ? ( pMoviePlayer->IsMoviePaused & ~mask )
                        : ( pMoviePlayer->IsMoviePaused | mask );
            break;
        default:
            break;
        }
    }
}
