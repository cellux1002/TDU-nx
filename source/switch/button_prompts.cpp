#include "shared.h"
#include "button_prompts.h"
#include "menu_navigation.h"

#include "config/gs_config.h"
#include "flash/flash_global_materials.h"
#include "flash/implementation/flash_resource.h"
#include "flash/implementation/flash_tags.h"
#include "input/input_device.h"
#include "render/2db.h"
#include "render/2dm.h"
#include "render/draw_list.h"
#include "render/gs_render.h"
#include "render/material.h"

namespace SwitchPrompts {
    namespace {
        constexpr int kWidth = 256, kHeight = 192;
        enum Glyph { A, B, X, Y, L, R, ZL, ZR, RightStick, Horizontal, Vertical, LeftStick, None };
        struct Bounds {
            int left, top, right, bottom;
        };
#include "switch_buttons.inc"
        static_assert( sizeof( kPixels ) == kWidth * kHeight * 4 );
        static_assert( std::size( kBounds ) == None );

        Render2DB bitmap;
        Render2DM material;
        void *pBitmapData = nullptr;
        void *pMaterialData = nullptr;
        Material *pAtlas = nullptr;

        Material *CreateAtlas() {
            constexpr auto format = VF_A8R8G8B8;
            const auto size =
                Render2DB::CalcSize( kWidth, kHeight, 1, 1, format, 0 );
            pBitmapData = TestDrive::Alloc( size );
            if ( !pBitmapData )
                return nullptr;
            memset( pBitmapData, 0, size );
            bitmap.create( pBitmapData, kWidth, kHeight, 1, 1, format, 0,
                           "SwitchButtons" );
            if ( !bitmap.initialize( pBitmapData ) )
                return nullptr;
            auto *texture = bitmap.getFirstBitmap();
            memcpy( Render2DB::GetTexelsPointer( texture, 0 ), kPixels,
                    sizeof( kPixels ) );
            if ( !Render2DB::CreateAndUploadTexture( texture ) ||
                 !Render2DB::UploadTextureToGPU( texture ) )
                return nullptr;
            texture->bUploaded = true;

            pMaterialData = TestDrive::Alloc( Render2DM::CalcSize( 0, 0 ) );
            if ( !pMaterialData )
                return nullptr;
            auto *mat = Render2DM::Create( pMaterialData, 0x230588678a67836d, 1,
                                           0, 0, 0 );
            if ( !mat )
                return nullptr;
            mat->DepthTest = 1;
            mat->DepthWrite = 2;
            mat->AlphaTest = eComparisonFunction::CF_Never;
            mat->SrcBlend = eBlendMode::BM_SrcAlpha;
            mat->DstBlend = eBlendMode::BM_InvSrcAlpha;
            mat->BlendOP = eBlendOP::BO_Add;
            mat->AlphaSource = 0;
            mat->BackfaceCullingMode = eCullMode::CM_Disabled;

            auto *param = mat->getParameterByIndex( 0 );
            param->Flags.NumPrelight = 1;
            param->Flags.NumUVMaps = 1;
            param->Flags.NumTextures = 1;
            auto *layer = param->getLayer( 0 );
            memset( layer->pLayerTextures, 0,
                    sizeof( MaterialLayerTexture ) *
                        MaterialLayer::kMaxNumTextures );
            auto &sampler = layer->pLayerTextures[0];
            sampler.Hashcode = bitmap.getBitmapHashcode();
            sampler.pTextureSection = bitmap.getBitmapSection();
            for ( auto &address : sampler.SamplerAddress )
                address = MTM_Clamp;
            sampler.MipFilter = eTextureFiltering::TF_Point;
            if ( !material.initialize( pMaterialData ) )
                return nullptr;
            mat->OT = 0x2a;
            return mat;
        }
    } // namespace

    void Initialize() {
        pAtlas = CreateAtlas();
        if ( !pAtlas )
            Shutdown();
    }

    void Shutdown() {
        pAtlas = nullptr;
        material.destroy();
        bitmap.destroy();
        if ( pMaterialData )
            TestDrive::Free( pMaterialData );
        if ( pBitmapData )
            TestDrive::Free( pBitmapData );
        pBitmapData = pMaterialData = nullptr;
    }

    // Header CRC and top-level sprite ID identify the tested MC 1.66A
    // timelines. Unknown movies and bindings keep their native prompt.
    enum Panel : unsigned {
        Config = 775,
        Map = 722,
        MapTabs = 620,
        MapPopup = 315,
        Shop = 732,
        Clothes = 1364,
        Home = 597,
        Challenge = 152,
        TrackPreview = 352,
        Tutorial = 274,
        Dialog = 472,
        FreeRide = 1080,
        Race = 779
    };

    Panels GetPanels( FlashResource &movie ) {
        if ( !pAtlas || movie.getDrawMode() == 2 )
            return { 0 };
        switch ( movie.getHeader()->HeaderCRC ) {
        case 0x60d7c77b:
            return { Config };
        case 0xb568be44:
            return { Map, MapTabs, MapPopup };
        case 0x1b149915:
            return { Shop, Clothes };
        case 0xec962954:
            return { Home };
        case 0x5eb6181e:
            return { Challenge, TrackPreview };
        case 0xa12f43b6:
            return { Tutorial, Dialog, 152 };
        case 0xab18557a:
            return { FreeRide };
        case 0x8e180466:
            return { Race };
        default:
            return { 0 };
        }
    }

    namespace {
        Glyph BoundButton( const DeviceAction *action ) {
            // DeviceJoystick numbers the face buttons by SDL position, south
            // first.
            constexpr Glyph buttons[] = { B, A, Y, X, L, R };
            if ( !action || !action->pChannel ||
                 ( action->bIndividualAction && action->NumAddedChannels > 1 ) )
                return None;
            for ( int i = 0; i < action->NumAddedChannels; ++i ) {
                const auto &binding = action->pChannel[i];
                const auto *channel = binding.pChannel;
                if ( !channel || binding.Inverted || binding.Combination ||
                     !channel->pParent || !channel->pParent->isEnabled() ||
                     channel->pParent->getSpecialization() !=
                         eDeviceSpecialization::DS_Gamepad )
                    continue;
                const char *name = channel->pName;
                if ( strncmp( name, "BUTTON_", 7 ) == 0 && name[7] >= '0' &&
                     name[7] <= '5' && !name[8] )
                    return buttons[name[7] - '0'];
            }
            return None;
        }

        bool Has( FlashSprite &sprite, unsigned id ) {
            for ( auto *e = sprite.getDisplayList()->getFirstEntry(); e;
                  e = e->pNext ) {
                if ( e->Index == id )
                    return true;
            }
            return false;
        }

        // Some mouse shapes are shared by several actions. Check the owning
        // slot and, for reused slots, the sibling caption ID (independent of
        // language).
        struct Prompt {
            Glyph first = None;
            Glyph second = None;
        };

        Prompt Resolve( FlashDisplayListEntry *const *path,
                        int depth,
                        unsigned shape,
                        const PlayerConfiguration &cfg ) {
            auto &help = *path[0]->pSprite;
            const unsigned slot = path[1]->Index;
            const unsigned holder = path[depth - 2]->Index;
            const auto shortcut = []( const DeviceAction *action, Glyph fallback ) {
                const auto glyph = BoundButton( action );
                return Prompt{ glyph == None ? fallback : glyph };
            };
            const auto accept = [&] {
                return Prompt{ BoundButton( cfg.pMenuValidate ) };
            };
            const auto back = [&] {
                return Prompt{ BoundButton( cfg.pMenuBack ) };
            };
            switch ( path[0]->Index ) {
            case Config:
                if ( depth == 3 && shape == 40 ) {
                    if ( slot == 667 )
                        return accept();
                    if ( slot == 49 )
                        return back();
                }
                break;
            case Tutorial:
                if ( depth == 3 && slot == 141 && shape == 138 )
                    return accept();
                break;
            case Dialog:
                if ( shape == 138 && holder == 141 )
                    return accept();
                if ( shape == 138 && holder == 140 )
                    return back();
                break;
            case MapPopup:
                if ( depth == 4 && slot == 314 && shape == 302 ) {
                    if ( holder == 304 )
                        return accept();
                    if ( holder == 305 )
                        return { X };
                    if ( holder == 306 )
                        return { Y };
                }
                break;
            case MapTabs:
                // /menu/selector/help_cursor/arr_l and arr_r share their shape.
                if ( depth == 5 && slot == 573 && path[2]->Index == 572 &&
                     path[4]->Index == 303 && shape == 302 ) {
                    if ( holder == 570 )
                        return { L };
                    if ( holder == 571 )
                        return { R };
                }
                break;
            case Map:
                if ( depth == 3 && shape == 302 ) {
                    if ( slot == 669 )
                        return back();
                    if ( slot == 304 )
                        return accept();
                    if ( slot == 305 && Has( help, 682 ) )
                        return { X };
                    if ( slot == 305 && Has( help, 709 ) )
                        return { Y };
                    if ( slot == 305 && Has( help, 700 ) )
                        return { X };
                    if ( slot == 306 && Has( help, 708 ) )
                        return { Horizontal };
                    if ( slot == 706 )
                        return { ZL };
                    if ( slot == 707 )
                        return { ZR };
                }
                if ( depth == 2 ) {
                    if ( slot == 673 && shape == 672 )
                        return accept();
                    if ( slot == 676 && shape == 675 && Has( help, 670 ) )
                        return { X };
                    if ( slot == 676 && shape == 675 &&
                         ( Has( help, 684 ) || Has( help, 702 ) ) )
                        return { Y };
                    if ( slot == 690 && shape == 689 && Has( help, 687 ) )
                        return { LeftStick };
                    if ( slot == 693 && shape == 692 && Has( help, 686 ) )
                        return { Horizontal };
                    // GMMap reads the triggers directly; MngMapViewer pans with
                    // RS.
                    if ( slot == 679 && shape == 678 )
                        return { RightStick };
                    if ( slot == 696 && shape == 695 )
                        return { ZL, ZR };
                }
                break;
            case Home:
                if ( slot == 321 && shape == 299 )
                    return back();
                if ( shape == 425 && ( slot == 427 || slot == 429 ) )
                    return { slot == 427 ? Vertical : Horizontal };
                if ( Has( help, 410 ) && Has( help, 414 ) ) {
                    if ( slot == 413 && shape == 299 )
                        return accept();
                    if ( slot == 311 && shape == 299 )
                        return { X };
                    if ( ( slot == 419 && shape == 418 ) ||
                         ( slot == 308 && shape == 299 ) )
                        return { Y };
                    if ( slot == 416 && shape == 299 )
                        return { BoundButton( cfg.pMenuSortLeft ) };
                }
                if ( shape == 299 && ( Has( help, 451 ) || Has( help, 456 ) ||
                                       Has( help, 464 ) || Has( help, 469 ) ) ) {
                    if ( slot == 438 )
                        return { Y };
                    if ( slot == 305 )
                        return { BoundButton( cfg.pMenuSortLeft ) };
                    if ( slot == 301 )
                        return { BoundButton( cfg.pMenuSortRight ) };
                    if ( slot == 308 && Has( help, 473 ) )
                        return { X };
                }
                if ( slot == 407 && shape == 406 &&
                     ( Has( help, 464 ) || Has( help, 469 ) ) )
                    return accept();
                if ( Has( help, 542 ) || Has( help, 546 ) ) {
                    if ( slot == 407 && shape == 406 )
                        return accept();
                    if ( slot == 438 && shape == 299 )
                        return { Y };
                    if ( slot == 419 && shape == 418 && Has( help, 543 ) )
                        return { X };
                }
                if ( Has( help, 420 ) || Has( help, 430 ) ) {
                    if ( slot == 419 && shape == 418 )
                        return accept();
                    if ( slot == 407 && shape == 406 )
                        return { RightStick };
                    if ( slot == 334 && shape == 333 )
                        return { ZL, ZR };
                }
                if ( shape == 299 &&
                     ( Has( help, 442 ) || Has( help, 448 ) ) ) {
                    if ( slot == 301 )
                        return { Y };
                    if ( slot == 305 )
                        return { R };
                    if ( slot == 447 )
                        return { X };
                }
                if ( slot == 407 && shape == 406 &&
                     ( Has( help, 592 ) || Has( help, 594 ) ) )
                    return accept();
                if ( slot == 413 && shape == 299 &&
                     ( Has( help, 541 ) || Has( help, 596 ) ) )
                    return accept();
                break;
            case Clothes:
                if ( slot == 593 && shape == 493 )
                    return back();
                if ( ( slot == 597 && shape == 596 && Has( help, 1358 ) ) ||
                     ( slot == 601 && shape == 493 &&
                       ( Has( help, 1362 ) || Has( help, 1363 ) ) ) )
                    return accept();
                if ( slot == 1361 && shape == 493 && Has( help, 1358 ) )
                    return { X };
                break;
            case Shop:
                if ( shape == 658 && ( slot == 660 || slot == 662 ) )
                    return { slot == 660 ? Vertical : Horizontal };
                if ( Has( help, 653 ) || Has( help, 663 ) ) {
                    if ( slot == 626 && shape == 625 )
                        return accept();
                    if ( slot == 597 && shape == 596 )
                        return { RightStick };
                    if ( slot == 644 && shape == 643 )
                        return { ZL, ZR };
                }
                if ( shape == 493 &&
                     ( Has( help, 667 ) || Has( help, 675 ) ) ) {
                    if ( slot == 673 )
                        return { X };
                    if ( slot == 674 )
                        return { Y };
                    if ( slot == 495 )
                        return { R };
                }
                if ( Has( help, 694 ) || Has( help, 708 ) || Has( help, 730 ) ) {
                    if ( slot == 698 && shape == 493 )
                        return { Y };
                    if ( slot == 495 && shape == 493 )
                        return { BoundButton( cfg.pMenuSortLeft ) };
                    if ( slot == 674 && shape == 493 )
                        return { BoundButton( cfg.pMenuSortRight ) };
                    if ( slot == 597 && shape == 596 )
                        return { X };
                    if ( slot == 601 && shape == 493 )
                        return accept();
                }
                if ( slot == 597 && shape == 596 &&
                     ( Has( help, 592 ) || Has( help, 726 ) ||
                       Has( help, 686 ) || Has( help, 678 ) ||
                       Has( help, 682 ) ) )
                    return accept();
                if ( slot == 601 && shape == 493 &&
                     ( Has( help, 689 ) || Has( help, 692 ) ||
                       Has( help, 700 ) || Has( help, 703 ) ||
                       Has( help, 706 ) ) )
                    return accept();
                if ( slot == 616 && shape == 493 &&
                     ( Has( help, 687 ) || Has( help, 701 ) ||
                       Has( help, 704 ) || Has( help, 679 ) ||
                       Has( help, 683 ) ) )
                    return { X };
                if ( slot == 626 && shape == 625 &&
                     ( Has( help, 680 ) || Has( help, 684 ) ) )
                    return { Y };
                if ( slot == 593 && shape == 493 )
                    return back();
                if ( slot == 601 && shape == 493 &&
                     ( Has( help, 637 ) || Has( help, 691 ) ||
                       Has( help, 722 ) ) )
                    return accept(); // wheels, paint and single-OK dialogs
                if ( slot == 621 && shape == 596 &&
                     Has( *path[1]->pSprite, 618 ) )
                    return accept(); // Buy only, not Reserve
                if ( slot == 616 && shape == 493 &&
                     ( Has( help, 613 ) || Has( help, 627 ) ||
                       Has( help, 631 ) ) )
                    return shortcut( cfg.pMenuOption1, X );
                if ( slot == 626 && shape == 625 &&
                     ( Has( help, 614 ) || Has( help, 628 ) ||
                       Has( help, 632 ) ) )
                    return shortcut( cfg.pMenuOption2, Y );
                // The dealer's Test Drive uses key '3', unlike a challenge test
                // run.
                if ( shape == 493 &&
                     ( slot == 623 || ( slot == 495 && Has( help, 630 ) ) ) )
                    return { BoundButton( cfg.pMenuSortLeft ) };
                break;
            case TrackPreview:
                if ( depth == 2 && slot == 46 && shape == 45 )
                    return { LeftStick };
                if ( depth == 2 && slot == 70 && shape == 69 )
                    return { L, R };
                break;
            case Challenge:
                // GENERAL and CHALLENG both number this sprite 152.
                if ( slot == 144 && depth == 5 && shape == 138 ) {
                    if ( path[2]->Index == 141 )
                        return accept();
                    if ( path[2]->Index == 140 )
                        return back();
                }
                if ( Has( help, 40 ) && Has( help, 43 ) ) {
                    if ( slot == 46 && shape == 45 )
                        return accept();
                    if ( shape == 25 && slot == 33 )
                        return { BoundButton( cfg.pMenuSortLeft ) };
                    if ( shape == 25 && slot == 30 )
                        return { BoundButton( cfg.pMenuSortRight ) };
                    if ( shape == 25 && slot == 32 )
                        return shortcut( cfg.pMenuSortInsert, Y );
                }
                if ( shape == 25 && ( holder == 28 || slot == 139 ) )
                    return back();
                if ( shape == 25 && slot == 123 )
                    return accept();
                if ( shape == 25 && slot == 36 && Has( help, 136 ) )
                    return shortcut( cfg.pMenuOption1, X );
                if ( shape == 25 && slot == 112 && Has( help, 137 ) )
                    return shortcut( cfg.pMenuOption2, Y );
                break;
            case FreeRide:
                if ( slot == 353 && shape == 351 &&
                     ( Has( help, 1045 ) || Has( help, 1049 ) ||
                       Has( help, 1054 ) || Has( help, 1060 ) ) )
                    return back();
                break;
            case Race:
                if ( shape == 106 && slot == 764 && holder == 550 )
                    return accept();
                if ( shape == 106 && slot == 762 && holder == 761 )
                    return shortcut( cfg.pMenuOption2, Y );
                if ( shape == 106 && slot == 745 && holder == 743 )
                    return shortcut( cfg.pMenuOption1, X );
                if ( shape == 106 && slot == 729 &&
                     ( Has( help, 730 ) || Has( help, 732 ) ||
                       Has( help, 737 ) || Has( help, 738 ) ) )
                    return back();
                if ( shape == 106 && slot == 550 &&
                     ( Has( help, 740 ) || Has( help, 746 ) || Has( help, 773 ) || Has( help, 774 ) || Has( help, 775 ) ) )
                    return accept();
                break;
            }
            return {};
        }
    } // namespace

    bool Draw( FlashResource &movie,
               FlashSprite &clip,
               FlashDisplayListEntry &shape,
               FlashDisplayListEntry *const *parents,
               int depth ) {
        const auto *cfg = GetPlayerConfig();
        if ( !cfg || depth < 2 || depth > 5 || shape.pTags->TagId != 2 ||
             ( depth == 5 && parents[0]->Index != MapTabs && parents[0]->Index != Challenge ) )
            return false;
        const auto pair = Resolve( parents, depth, shape.Index, *cfg );
        if ( pair.first == None )
            return false;

        auto &tr = shape.Transform;
        ColorRGBA white( 0xffffffffu );
        if ( tr.Flags & 1 )
            white.A = FUN_00442940( &tr.Transform, white ).A;
        // The original Move caption remains visible on ineligible cars.
        // Keep its shortcut dimmed instead of reviving the mouse graphic.
        if ( parents[0]->Index == Home && parents[1]->Index == 419 &&
             pair.first == X && !SwitchMenu::canMoveCar )
            white.A /= 3;
        if ( !white.A )
            return true;

        // Project the original centre, but keep the glyph upright even in
        // mirrored Back slots. Match the panel's 480-twip key, not mouse art.
        const auto &box =
            static_cast<FlashTagDefineShapeData *>( shape.pTags )->BB;
        const float x = ( box.X + box.Y ) * 0.5f;
        const float y = ( box.Width + box.Height ) * 0.5f;
        const auto *m = tr.ScalarsFloat;
        const auto *r = movie.getScreenRatioArray();
        const float cx = ( m[0] * x + m[3] * y + m[4] ) * r[0] + r[2];
        const float cy = ( m[2] * x + m[1] * y + m[5] ) * r[1] + r[3];
        const float w = gpRender->getWidth(), h = gpRender->getHeight();
        if ( w <= 0 || h <= 0 )
            return false;
        const auto *panel =
            parents[0]->pSprite->getDisplayList()->getInstanceTransform();
        const float *s = panel->ScalarsFloat;
        const float keyHeight =
            396.f * std::min( std::hypot( s[0] * r[0] * w, s[2] * r[1] * h ),
                              std::hypot( s[3] * r[0] * w, s[1] * r[1] * h ) );
        if ( keyHeight <= 0 )
            return false;
        // The route panel has two original mouse slots. Put the zoom pair
        // under the stick in the camera slot, keeping both captions intact.
        const bool route = parents[0]->Index == TrackPreview;
        const bool zoom = route && pair.first == LeftStick;
        const bool two = pair.second != None;
        const float height = route && two ? .76f * keyHeight
                                         : two ? .86f * keyHeight : keyHeight;
        const int count = two || zoom ? 6 : 4;
        movie.beginDraw( &clip );
        auto &state = *movie.getState();
        auto &draw = *state.pDrawList;
        gFlashGlobalMaterials.setEnabled( false );
        draw.setActiveMaterial( pAtlas );
        if ( !draw.beginPrimitive( count == 6 ? PT_Triangle : PT_TriangleStrip,
                                   zoom ? 18 : two ? 12 : 4 ) )
            return false;
        state.CurrentDepth += state.DepthRange;
        draw.setDiffuse( 0, PackFlashDiffuse( white ) );

        // Fit both triggers in the gap between the camera and zoom captions.
        auto emit = [&]( Glyph glyph, float center, float mid, float size ) {
            const auto &b = kBounds[glyph];
            const float width =
                size * ( b.right - b.left ) / ( b.bottom - b.top );
            for ( int i = 0; i < count; ++i ) {
                constexpr int corners[] = { 0, 1, 2, 2, 1, 3 };
                const int corner = count == 6 ? corners[i] : i;
                const bool right = corner & 2, bottom = corner & 1;
                draw.setTexCoords(
                    0, { float( right ? b.right : b.left ) / kWidth,
                         float( bottom ? b.bottom : b.top ) / kHeight } );
                draw.pushVertex( center + ( right ? 0.5f : -0.5f ) * width / w,
                                 mid + ( bottom ? 0.5f : -0.5f ) * size / h,
                                 state.CurrentDepth );
            }
        };
        if ( zoom ) {
            emit( LeftStick, cx, cy, height );
            // Place the triggers below the 1.55x separator (edit text 347).
            const float size = height * .7f;
            const float below = cy + 1.66f * height / h;
            emit( ZL, cx - .78f * size / w, below, size );
            emit( ZR, cx + .78f * size / w, below, size );
        } else if ( two ) {
            const float center = route ? cx : cx - .47f * height / w;
            emit( pair.first, center - .77f * height / w, cy, height );
            emit( pair.second, center + .77f * height / w, cy, height );
        } else {
            // The free map has two narrower key slots instead of a mouse.
            const float gap = pair.first == ZL ? 0.36f * height / w : 0.f;
            emit( pair.first, cx - gap, cy, height );
        }
        draw.commitPrimitive();
        return true;
    }
} // namespace SwitchPrompts
