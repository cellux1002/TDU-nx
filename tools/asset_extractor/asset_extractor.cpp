#include "asset_extractor.h"

#include "shared.h"

#include "core/assert.h"
#include "core/logger.h"

#include "filesystem/bank.h"
#include "filesystem/bank_writer.h"
#include "flash/vmf/vmf_movie_builder.h"
#include "render/shaders/shader_binary_cache.h"
#include "render/shaders/shader_table_master.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <vector>

#ifdef OTDU_UNIX
#include "filesystem/virtual_file_system.h"
#endif

namespace {

    // Labels '<prefix><first>'..'<prefix><last>' on the frame 'FrameOffset'
    // frames past the one of an existing label
    struct GeneratedFrameLabels {
        const char *pSpritePath;
        const char *pExistingLabel;
        int32_t FrameOffset;
        const char *pLabelPrefix;
        int32_t First;
        int32_t Last;
    };

    // Front-end movies built from characters of a retail movie (ids kept, so
    // the copied bank keeps serving the same materials and sounds)
    struct GeneratedMovie {
        const char *pSourceBank;
        const char *pBankName;
        std::vector<const char *> RootInstances;
        std::vector<uint16_t> RootScriptFrames; // variable defaults, etc.
        std::vector<GeneratedFrameLabels> FrameLabels;
        // Movie specific additions, run last
        bool ( *pBuildExtras )( VMFMovieBuilder &builder );
        // Set for a full copy of the source movie: edits it in place (the
        // fields above are then ignored)
        bool ( *pPatchCopy )( VMFDocument &movie ) = nullptr;
    };

    // OPENTDU settings page: the controls page shell (panel, tabs, scrollbar,
    // open/close animation) with pools of the arrow, checkbox and gauge
    // widgets of its OPTIONS tab in place of its lines.
    // OptionsWidgetPage lays the pools out and drives them; the shell's
    // buttons go, their key handling is hardcoded for the retail layout.
    constexpr int32_t kSettingsWidgetPoolSize = 10;

    struct SettingsWidgetPool {
        const char *pTemplate; // instance of the OPTIONS tab
        const char *pPrefix;
    };

    constexpr SettingsWidgetPool kSettingsWidgetPools[] = {
        {"sur5", "arr"}, // arrows
        {"sur3", "chk"}, // checkbox
        {"sur1", "gau"}, // gauge
    };

    constexpr int32_t kSettingsDetailPoolSize = 8;
    // OPTIONS tab: right column widgets minus left column ones (sur9 - sur1)
    constexpr float kSettingsSplitColumnOffsetX = 9592.0f;

    // OPTIONS tab depths of its two columns background and of their divider
    constexpr uint16_t kSettingsSplitPieceDepths[] = { 0, 1 };

    // A placement at 'depth' of a new sprite placing 'pieces' as they are
    VMFPlacement WrapInSprite( VMFMovieBuilder &builder,
                               const std::vector<VMFPlacement> &pieces,
                               const uint16_t depth,
                               const char *pName ) {
        VMFPlacement wrapper;
        wrapper.Depth = depth;
        wrapper.Flags = VMFPlacement::PF_HasCharacter |
                        VMFPlacement::PF_HasMatrix | VMFPlacement::PF_HasName;
        wrapper.CharacterIndex = builder.addSprite( pieces );
        wrapper.Name = pName;
        return wrapper;
    }

    // OTDU_ADDITION: drawn into by pages with a picture (see MngCustomRace)
    constexpr const char *kSettingsPictureArea = "picture_area";

    // The scrollbar arrows: they send 'widg:<list msg>:scru' / ':scrd'
    constexpr uint16_t kSettingsShellKeptButtons[] = { 245, 246 };

    constexpr const char *kSettingsShellDroppedInstances[] = {
        "sur", "line", "barre", "avert", "test", "change_line" };

    // OTDU_ADDITION: OPENTDU CONTROLS: an untouched copy of the retail key
    // mapping list, placed by a holder whose first frame is empty (the list
    // plays and takes over the help bar as soon as it exists); see
    // MngOpenTDUOptions
    constexpr const char *kSettingsKeymapHolder = "kholder";
    constexpr const char *kSettingsKeymapHolderOnLabel = "on";
    constexpr const char *kSettingsKeymapList = "klist";

    bool BuildSettingsPage( VMFMovieBuilder &builder,
                            const bool bPictureArea,
                            const bool bKeymapList ) {
        // The list tabs' single panel, and the OPTIONS tab's widgets
        std::vector<VMFPlacement> shell;
        std::vector<VMFPlacement> optionsTab;
        if ( !builder.snapshotFrame( "keymap/list", "list", 0, shell ) ||
             !builder.snapshotFrame( "keymap/list", "close_options", -1,
                                     optionsTab ) ) {
            return false;
        }

        std::vector<VMFPlacement> placements;
        uint16_t depth = 0;
        VMFPlacement panel;
        bool bPanelFound = false;
        for ( const VMFPlacement &placement : shell ) {
            depth = std::max<uint16_t>( depth, placement.Depth + 1 );
            const bool bKeptButton =
                std::find( std::begin( kSettingsShellKeptButtons ),
                           std::end( kSettingsShellKeptButtons ),
                           placement.CharacterIndex ) !=
                std::end( kSettingsShellKeptButtons );
            if ( builder.getDefinitionTagId( placement.CharacterIndex ) ==
                     0x07 && // DefineButton
                 !bKeptButton ) {
                continue;
            }
            const bool bDropped =
                std::any_of( std::begin( kSettingsShellDroppedInstances ),
                             std::end( kSettingsShellDroppedInstances ),
                             [&]( const char *pPrefix ) {
                                 return placement.Name.rfind( pPrefix, 0 ) == 0;
                             } );
            if ( bDropped ) {
                continue;
            }

            if ( placement.Depth == 0 ) {
                // Shapes cannot be hidden by name: wrapped in a sprite
                placements.push_back(
                    WrapInSprite( builder, { placement }, 0, "bg_list" ) );
                panel = placement;
                bPanelFound = true;
                continue;
            }
            placements.push_back( placement );
        }

        // OTDU_ADDITION: an invisible copy of the panel, over the backgrounds
        // and under the widgets, where a page may draw a picture (a Flash
        // draw callback on its name)
        if ( bPictureArea && bPanelFound ) {
            VMFPlacement pictureArea = panel;
            pictureArea.Flags |= VMFPlacement::PF_HasColorTransform;
            const uint16_t kTransparent[8] = { 256, 256, 256, 0, 0, 0, 0, 0 };
            std::copy( std::begin( kTransparent ), std::end( kTransparent ),
                       std::begin( pictureArea.ColorTransform ) );
            placements.push_back( WrapInSprite(
                builder, { pictureArea }, depth++, kSettingsPictureArea ) );
        }

        // The OPTIONS tab's two columns, for the split layout (list on the
        // left, details on the right); OptionsWidgetPage shows one
        // background or the other
        std::vector<VMFPlacement> splitPieces;
        for ( const uint16_t pieceDepth : kSettingsSplitPieceDepths ) {
            auto it = std::find_if( optionsTab.begin(), optionsTab.end(),
                                    [&]( const VMFPlacement &placement ) {
                                        return placement.Depth == pieceDepth;
                                    } );
            if ( it == optionsTab.end() ) {
                OTDU_LOG_ALWAYS(
                    "The controls page has no split background\n" );
                return false;
            }
            splitPieces.push_back( *it );
        }
        placements.push_back(
            WrapInSprite( builder, splitPieces, 1, "bg_split" ) );

        for ( const SettingsWidgetPool &pool : kSettingsWidgetPools ) {
            auto it = std::find_if( optionsTab.begin(), optionsTab.end(),
                                    [&]( const VMFPlacement &placement ) {
                                        return placement.Name == pool.pTemplate;
                                    } );
            if ( it == optionsTab.end() ) {
                OTDU_LOG_ALWAYS( "The controls page has no '%s' widget\n",
                                 pool.pTemplate );
                return false;
            }

            for ( int32_t i = 1; i <= kSettingsWidgetPoolSize; i++ ) {
                VMFPlacement widget = *it;
                widget.Name = pool.pPrefix + std::to_string( i );
                widget.Depth = depth++;
                placements.push_back( widget );
            }

            // Read-only arrow widgets in the right column
            if ( strcmp( pool.pPrefix, "arr" ) == 0 ) {
                for ( int32_t i = 1; i <= kSettingsDetailPoolSize; i++ ) {
                    VMFPlacement widget = *it;
                    widget.Name = "inf" + std::to_string( i );
                    widget.Depth = depth++;
                    widget.Translate[0] += kSettingsSplitColumnOffsetX;
                    placements.push_back( widget );
                }
            }
        }

        VMFPlacement list;
        if ( !builder.findPlacement( "keymap", "open", "list", list ) ) {
            return false;
        }

        if ( bKeymapList ) {
            VMFPlacement retailList;
            retailList.Flags =
                VMFPlacement::PF_HasCharacter | VMFPlacement::PF_HasName;
            retailList.CharacterIndex = list.CharacterIndex;
            retailList.Name = kSettingsKeymapList;

            VMFPlacement holder;
            holder.Depth = depth++;
            holder.Flags = VMFPlacement::PF_HasCharacter |
                           VMFPlacement::PF_HasMatrix |
                           VMFPlacement::PF_HasName;
            holder.CharacterIndex = builder.addSwitchSprite(
                retailList, kSettingsKeymapHolderOnLabel );
            holder.Name = kSettingsKeymapHolder;
            placements.push_back( holder );
        }

        list.CharacterIndex = builder.addSprite( placements );
        return builder.setPlacement( "keymap", "open", list.Depth, &list );
    }

    bool BuildOpenTDUSettingsPage( VMFMovieBuilder &builder ) {
        return BuildSettingsPage( builder, false, true );
    }

    // OTDU_ADDITION: CUSTRACE (see MngCustomRace), the Custom Race menu: the
    // OPENTDU settings page in a movie of its own, with a picture area
    bool BuildCustomRaceMenu( VMFMovieBuilder &builder ) {
        return BuildSettingsPage( builder, true, false );
    }

    // OTDU_ADDITION: CRPROMPT (see MngCustomRace), the Custom Race
    // entry of the race entry screen's help bar, in a movie of its own drawn
    // over CHALLENG: the help bar arrow in a colour of its own and a copy of
    // the CHANGE VEHICLE label, whose variable the game sets.
    constexpr uint16_t kChallengeHelpArrow = 26;
    // The help bar buttons' highlight ('off', 'in', 'out'); its 'off' frame
    // also bounds an entry
    constexpr uint16_t kChallengeHelpHighlight = 19;
    constexpr uint16_t kChallengeChangeVehicleText = 136; // /:m_ChangeVehicle
    constexpr uint16_t kCustomRaceArrowColor[3] = { 170, 110, 230 };
    // On the help bar's row, left of TEST RUN (root space, twips); its
    // horizontal position is set at runtime (MngCustomRace::layoutHelpBar)
    constexpr float kCustomRacePromptPosition[2] = { 622.0f, 15419.0f };

    bool BuildCustomRacePrompt( VMFMovieBuilder &builder ) {
        if ( builder.getDefinitionTagId( kChallengeHelpArrow ) != 0x27 ||
             builder.getDefinitionTagId( kChallengeHelpHighlight ) != 0x27 ||
             builder.getDefinitionTagId( kChallengeChangeVehicleText ) !=
                 0x25 ) {
            OTDU_LOG_ALWAYS( "CHALLENG has no help bar arrow or label\n" );
            return false;
        }

        constexpr uint16_t kPlacedFlags = VMFPlacement::PF_HasCharacter |
                                          VMFPlacement::PF_HasMatrix |
                                          VMFPlacement::PF_HasTranslate;

        // As the help bar places them (highlight, arrow sprite, label)
        VMFPlacement highlight;
        highlight.Depth = 0;
        highlight.Flags = kPlacedFlags | VMFPlacement::PF_HasName;
        highlight.CharacterIndex = kChallengeHelpHighlight;
        highlight.Translate[0] = -126.0f;
        highlight.Translate[1] = -1.0f;
        highlight.Name = "glow";

        VMFPlacement arrow;
        arrow.Depth = 1;
        arrow.Flags = kPlacedFlags | VMFPlacement::PF_HasColorTransform;
        arrow.CharacterIndex = kChallengeHelpArrow;
        arrow.Translate[0] = -108.0f;
        arrow.Translate[1] = 355.0f - 264.0f;
        const uint16_t colorTransform[8] = { 0,
                                             0,
                                             0,
                                             256,
                                             kCustomRaceArrowColor[0],
                                             kCustomRaceArrowColor[1],
                                             kCustomRaceArrowColor[2],
                                             0 };
        std::copy( std::begin( colorTransform ), std::end( colorTransform ),
                   std::begin( arrow.ColorTransform ) );

        VMFPlacement label;
        label.Depth = 2;
        label.Flags = kPlacedFlags;
        label.CharacterIndex = kChallengeChangeVehicleText;
        label.Translate[0] = 614.0f;
        label.Translate[1] = 54.0f;

        VMFPlacement prompt;
        prompt.Depth = 1;
        prompt.Flags = kPlacedFlags | VMFPlacement::PF_HasName;
        prompt.CharacterIndex =
            builder.addSprite( { highlight, arrow, label } );
        prompt.Translate[0] = kCustomRacePromptPosition[0];
        prompt.Translate[1] = kCustomRacePromptPosition[1];
        prompt.Name = "custom_race";
        builder.addPlacement( prompt );
        return true;
    }

    constexpr uint32_t kTagFrameLabel = 0x2b;
    constexpr uint32_t kTagDoAction = 0x0c;
    constexpr uint32_t kTagRemoveObject2 = 0x1c;

    // LOG_IN 'boot' frame: the backdrop (a stage-sized fill at depth 0 and the
    // background picture at depth 1) moves into a sprite named 'otdu_bg' at
    // depth 1, so LoginWorldScene can hide it and show the world through
    constexpr const char *kLoginBootLabel = "boot";
    constexpr const char *kLoginBackdropName = "otdu_bg";
    constexpr uint16_t kLoginFillDepth = 0;
    constexpr uint16_t kLoginPictureDepth = 1;

    bool PatchLoginMovie( VMFDocument &movie ) {
        std::vector<VMFTag> &children = movie.Root.Children;

        auto bootIt = std::find_if(
            children.begin(), children.end(), []( const VMFTag &tag ) {
                return tag.TagId == kTagFrameLabel &&
                       strncmp( (const char *)tag.Payload.data(),
                                kLoginBootLabel, tag.Payload.size() ) == 0;
            } );
        if ( bootIt == children.end() ) {
            OTDU_LOG_ALWAYS( "LOG_IN has no '%s' label\n", kLoginBootLabel );
            return false;
        }

        size_t fillIndex = 0;
        size_t pictureIndex = 0;
        VMFPlacement fill;
        VMFPlacement picture;
        for ( size_t i = size_t( bootIt - children.begin() );
              i < children.size() && children[i].TagId != kVMFTagShowFrame;
              i++ ) {
            VMFPlacement placement;
            if ( children[i].TagId != kVMFTagPlaceObject2 ||
                 !placement.decode( children[i].Payload ) ||
                 ( placement.Flags & VMFPlacement::PF_HasCharacter ) == 0 ) {
                continue;
            }
            if ( placement.Depth == kLoginFillDepth ) {
                fillIndex = i;
                fill = placement;
            } else if ( placement.Depth == kLoginPictureDepth ) {
                pictureIndex = i;
                picture = placement;
            }
        }
        // The fill replaces the legal screens' one (a move); the picture is a
        // new placement
        if ( fillIndex == 0 || pictureIndex == 0 ||
             ( fill.Flags & VMFPlacement::PF_Move ) == 0 ||
             ( picture.Flags & VMFPlacement::PF_Move ) != 0 ) {
            OTDU_LOG_ALWAYS( "LOG_IN '%s' frame does not have the expected "
                             "backdrop placements\n",
                             kLoginBootLabel );
            return false;
        }

        fill.Flags = VMFPlacement::PF_HasCharacter | VMFPlacement::PF_HasMatrix;
        fill.Trailing.clear();
        picture.Trailing.clear();

        VMFTag backdrop;
        backdrop.TagId = kVMFTagDefineSprite;
        backdrop.CharacterIndex = movie.computeNumCharacters();
        backdrop.NumDepths = kLoginPictureDepth + 1;
        for ( const VMFPlacement *pPiece : { &fill, &picture } ) {
            VMFTag tag;
            tag.TagId = kVMFTagPlaceObject2;
            tag.Payload = pPiece->encode();
            backdrop.Children.push_back( std::move( tag ) );
        }
        VMFTag stop;
        stop.TagId = kTagDoAction;
        stop.Payload = { 0x07, 0x00, 0x00, 0x00 }; // Stop, End
        backdrop.Children.push_back( std::move( stop ) );
        VMFTag showFrame;
        showFrame.TagId = kVMFTagShowFrame;
        backdrop.Children.push_back( std::move( showFrame ) );

        VMFPlacement wrapper;
        wrapper.Depth = kLoginPictureDepth;
        wrapper.Flags = VMFPlacement::PF_HasCharacter |
                        VMFPlacement::PF_HasMatrix | VMFPlacement::PF_HasName;
        wrapper.CharacterIndex = uint16_t( backdrop.CharacterIndex );
        wrapper.Name = kLoginBackdropName;
        children[pictureIndex].Payload = wrapper.encode();

        VMFTag removeFill;
        removeFill.TagId = kTagRemoveObject2;
        removeFill.Payload = { uint8_t( kLoginFillDepth & 0xff ),
                               uint8_t( kLoginFillDepth >> 8 ), 0x00, 0x00 };
        children[fillIndex] = std::move( removeFill );

        // Defined before the frame that places it
        children.insert( bootIt, std::move( backdrop ) );

        movie.NumCharacters =
            std::max( movie.NumCharacters, movie.computeNumCharacters() );
        movie.NumDisplayList += 2;
        movie.NumSprites += 1;
        return true;
    }

    // OPENTDU (see MngOpenTDUOptions): a validated options list entry sends
    // 'ss_menus' and 'help' to the label '<list owner>_<entry>' (and plays).
    // The OpenTDU list owner gets labels that leave the list in place and
    // show a generic help line (select + back); they sit one frame before
    // 'options_stop', where the list rests: a goto to the current frame would
    // play on into the next page. Entries 1 to 4 (CONTROLS, GAME SETTINGS,
    // VIDEO, MODS) open the controls page, which holds the settings page.
    // 'BindKey' is the key capture popup of the CONTROLS page.
    const GeneratedMovie kGeneratedMovies[] = {
        { "ConfigPC.bnk",
         "OPENTDU.bnk", { "fond", "menus", "help", "keymap", "BindKey", "mouse" },
         { 1 },
         { { "menus/ss_menus", "options_3", 0, "opentdu_", 1, 4 },
            { "menus/ss_menus", "options_stop", -1, "opentdu_", 5, 12 },
            { "help", "options_2", 0, "opentdu_", 1, 12 } },
         BuildOpenTDUSettingsPage },
        // OTDU_ADDITION: Custom Race. CUSTRACE has a single list entry,
        // which opens the controls page (as OPENTDU's VIDEO)
        { "ConfigPC.bnk",
         "CUSTRACE.bnk", { "fond", "menus", "help", "keymap", "mouse" },
         { 1 },
         { { "menus/ss_menus", "options_3", 0, "custrace_", 1, 1 },
            { "help", "options_2", 0, "custrace_", 1, 1 } },
         BuildCustomRaceMenu },
        { "CHALLENG.bnk", "CRPROMPT.bnk", {}, {}, {}, BuildCustomRacePrompt },
        { "LOG_IN.bnk", "LOG_IN.bnk", {}, {}, {}, nullptr, PatchLoginMovie },
    };

    // Generated movies go to OpenTDU's own data, never next to the retail
    // files (see MngOpenTDUOptions::RegisterMovie)
    struct GeneratedMovieFolders {
        const char *pSourceFolder;
        const char *pOutputFolder;
    };

    constexpr GeneratedMovieFolders kGeneratedMovieFolders[] = {
        {"EURO/BNK/FrontEnd/HiRes/",  "opentdu_data/flash/HiRes/" },
        {"EURO/BNK/FrontEnd/LowRes/", "opentdu_data/flash/LowRes/"},
    };

    bool ReadBinaryFile( const std::string &path,
                         std::vector<uint8_t> &outData ) {
        std::ifstream file( path, std::ios::binary );
        if ( !file ) {
            return false;
        }
        outData.assign( std::istreambuf_iterator<char>( file ),
                        std::istreambuf_iterator<char>() );
        return true;
    }

    bool BuildMovie( const std::string &sourcePath,
                     const VMFDocument &sourceMovie,
                     const GeneratedMovie &movie,
                     std::vector<uint8_t> &outMovie ) {
        VMFMovieBuilder builder( sourceMovie );
        for ( const char *pInstance : movie.RootInstances ) {
            if ( !builder.addRootInstance( pInstance ) ) {
                OTDU_LOG_ALWAYS( "'%s': %s\n", sourcePath.c_str(),
                                 builder.getError().c_str() );
                return false;
            }
        }

        for ( const uint16_t frame : movie.RootScriptFrames ) {
            builder.addRootFrameActions( frame );
        }

        for ( const GeneratedFrameLabels &labels : movie.FrameLabels ) {
            for ( int32_t i = labels.First; i <= labels.Last; i++ ) {
                const std::string label =
                    labels.pLabelPrefix + std::to_string( i );
                if ( !builder.addFrameLabel(
                         labels.pSpritePath, labels.pExistingLabel,
                         labels.FrameOffset, label.c_str() ) ) {
                    OTDU_LOG_ALWAYS( "'%s': %s\n", sourcePath.c_str(),
                                     builder.getError().c_str() );
                    return false;
                }
            }
        }

        if ( movie.pBuildExtras != nullptr && !movie.pBuildExtras( builder ) ) {
            OTDU_LOG_ALWAYS( "'%s': %s\n", sourcePath.c_str(),
                             builder.getError().c_str() );
            return false;
        }

        outMovie = builder.build().serialize();
        return true;
    }

    bool BuildGeneratedMovie( const std::string &sourceFolder,
                              const std::string &outputFolder,
                              const GeneratedMovie &movie ) {
        std::string sourcePath = sourceFolder + movie.pSourceBank;
#ifdef OTDU_UNIX
        std::filesystem::path insensitivePath =
            ResolvePathInsensitive( sourcePath );
        if ( !insensitivePath.empty() ) {
            sourcePath = insensitivePath.string();
        }
#endif
        std::vector<uint8_t> sourceBank;
        if ( !ReadBinaryFile( sourcePath, sourceBank ) ) {
            OTDU_LOG_ALWAYS( "Cannot read '%s'\n", sourcePath.c_str() );
            return false;
        }

        const int32_t entryIndex =
            FindBankEntryByMagic( sourceBank, kVMFMagic );
        if ( entryIndex < 0 ) {
            OTDU_LOG_ALWAYS( "'%s' holds no movie\n", sourcePath.c_str() );
            return false;
        }

        BankHeader header;
        BankSection entry;
        std::memcpy( &header, sourceBank.data() + 8, sizeof( header ) );
        std::memcpy( &entry,
                     sourceBank.data() + header.SectionOffsetTable + 8 +
                         entryIndex * sizeof( BankSection ),
                     sizeof( entry ) );

        VMFDocument sourceMovie;
        if ( !sourceMovie.parse( sourceBank.data() + entry.Offset,
                                 entry.Size ) ) {
            OTDU_LOG_ALWAYS( "Cannot parse the movie of '%s': %s\n",
                             sourcePath.c_str(),
                             sourceMovie.getError().c_str() );
            return false;
        }

        std::vector<uint8_t> generatedMovie;
        if ( movie.pPatchCopy != nullptr ) {
            VMFDocument copy = sourceMovie;
            if ( !movie.pPatchCopy( copy ) ) {
                OTDU_LOG_ALWAYS( "Cannot patch the movie of '%s'\n",
                                 sourcePath.c_str() );
                return false;
            }
            generatedMovie = copy.serialize();
        } else if ( !BuildMovie( sourcePath, sourceMovie, movie,
                                 generatedMovie ) ) {
            return false;
        }

        std::vector<uint8_t> bank;
        std::string error;
        if ( !ReplaceBankEntry( sourceBank, entryIndex, generatedMovie, bank,
                                error ) ) {
            OTDU_LOG_ALWAYS( "Cannot rewrite '%s': %s\n", sourcePath.c_str(),
                             error.c_str() );
            return false;
        }

        // Written next to the retail banks by earlier builds (never the
        // retail bank a copy is made from)
        std::error_code errorCode;
        if ( strcmp( movie.pBankName, movie.pSourceBank ) != 0 ) {
            std::filesystem::remove( sourceFolder + movie.pBankName,
                                     errorCode );
        }

        const std::string outputPath = outputFolder + movie.pBankName;
        std::filesystem::create_directories( outputFolder, errorCode );
        std::vector<uint8_t> existingBank;
        if ( ReadBinaryFile( outputPath, existingBank ) &&
             existingBank == bank ) {
            return true;
        }

        std::ofstream file( outputPath, std::ios::binary );
        file.write( (const char *)bank.data(), bank.size() );
        if ( !file ) {
            OTDU_LOG_ALWAYS( "Cannot write '%s'\n", outputPath.c_str() );
            return false;
        }

        OTDU_LOG_ALWAYS( "Generated '%s' (%zu bytes)\n", outputPath.c_str(),
                         bank.size() );
        return true;
    }

    struct TestDrivePackedIniEntry {
        uint32_t OffsetInBytes =
            0u; // Absolute offset in game executable (MC 1.66A)
        uint32_t LengthInBytes = 0u;
        const char *Name = nullptr;
    };

    constexpr TestDrivePackedIniEntry kSystemPCIni = {
        0x00f9c460, 0x357, "SystemPC.ini" }; // 0x5B082A0A
    constexpr TestDrivePackedIniEntry kGamePCIni = {
        0x00f9c7b8, 0x14ab, "GamePC.ini" }; // 0x5B093D1A
    constexpr TestDrivePackedIniEntry kDevicesPCIni = {
        0x00f9dc68, 0x1545, "DevicesPC.ini" }; // 0x5B083611
    constexpr TestDrivePackedIniEntry kAudioIni = { 0x00f9f1b0, 0x1265,
                                                    "Audio.ini" }; // 0x0d070707
    constexpr TestDrivePackedIniEntry kReplayIni = {
        0x00fa0418, 0x407, "Replay.ini" }; // 0x5B093715
    constexpr TestDrivePackedIniEntry kPhysicsIni = {
        0x00fa0820, 0xdfe, "Physics.ini" }; // 0x5B182213

    constexpr uint32_t kPackedIniFileCount = 6;
    constexpr TestDrivePackedIniEntry kPackedIniFiles[kPackedIniFileCount] = {
        kSystemPCIni, kGamePCIni, kDevicesPCIni,
        kAudioIni,    kReplayIni, kPhysicsIni };

    // Bundles the extraction settings shared across the helpers below.
    struct ExtractorContext {
        std::string OutputPath;
        bool bForceExtraction = false;
    };

    constexpr uint32_t kTangentReflectionPS[] = { 0x00d95b18, 0x00d95f48 };
    constexpr uint32_t kTangentReflectionVS[] = { 0x00d95758, 0x00d96c78,
                                                  0x00d97080, 0x00d97488 };
    constexpr uint32_t kTangentBasisRegister = 5;

    constexpr uint32_t kDxsoOpAdd = 0x02;
    constexpr uint32_t kDxsoOpMad = 0x04;
    constexpr uint32_t kDxsoOpMul = 0x05;
    constexpr uint32_t kDxsoOpDp3 = 0x08;
    constexpr uint32_t kDxsoOpMov = 0x01;
    constexpr uint32_t kDxsoOpDcl = 0x1f;
    constexpr uint32_t kDxsoOpComment = 0xfffe;
    constexpr uint32_t kDxsoOpEnd = 0xffff;

    constexpr uint32_t kDxsoRegTemp = 0;
    constexpr uint32_t kDxsoRegConst = 2;
    constexpr uint32_t kDxsoRegTexture = 3;
    constexpr uint32_t kDxsoRegTexCoordOut = 6;

    constexpr uint32_t kDxsoMaxTempPS20 = 12;
    constexpr uint32_t kDxsoMaskXYZ = 0x7;

    inline uint32_t DxsoInstruction( uint32_t opcode, uint32_t numParams ) {
        return opcode | ( numParams << 24 );
    }

    inline uint32_t DxsoRegType( uint32_t token ) {
        return ( ( token >> 28 ) & 0x7 ) | ( ( token >> 8 ) & 0x18 );
    }

    inline uint32_t DxsoRegNumber( uint32_t token ) { return token & 0x7ff; }

    inline uint32_t DxsoWriteMask( uint32_t token ) {
        return ( token >> 16 ) & 0xf;
    }

    inline uint32_t DxsoRegTypeBits( uint32_t type ) {
        return ( ( type & 0x7 ) << 28 ) | ( ( type & 0x18 ) << 8 );
    }

    inline uint32_t DxsoDst( uint32_t type, uint32_t number, uint32_t mask ) {
        return 0x80000000 | DxsoRegTypeBits( type ) | ( mask << 16 ) | number;
    }

    inline uint32_t DxsoSrc( uint32_t type, uint32_t number ) {
        return 0x80000000 | DxsoRegTypeBits( type ) | ( 0xe4 << 16 ) | number;
    }

    // Broadcasts one component of a (possibly swizzled) source operand.
    inline uint32_t DxsoReplicate( uint32_t src, uint32_t component ) {
        uint32_t swizzle = ( src >> 16 ) & 0xff;
        uint32_t channel = ( swizzle >> ( component * 2 ) ) & 0x3;
        return ( src & ~0x00ff0000u ) | ( ( channel * 0x55 ) << 16 );
    }

    // fn( offset, opcode, numParams ) for every instruction token (SM2+).
    template <typename Fn>
    void DxsoForEachInstruction( const std::vector<uint32_t> &tokens, Fn fn ) {
        size_t offset = 1;
        while ( offset < tokens.size() ) {
            uint32_t token = tokens[offset];
            uint32_t opcode = token & 0xffff;
            if ( opcode == kDxsoOpEnd ) {
                return;
            }
            if ( opcode == kDxsoOpComment ) {
                offset += 1 + ( ( token >> 16 ) & 0x7fff );
                continue;
            }

            uint32_t numParams = ( token >> 24 ) & 0xf;
            if ( offset + numParams >= tokens.size() ) {
                return;
            }
            fn( offset, opcode, numParams );
            offset += 1 + numParams;
        }
    }

    // After each dp3 writing the tangent-space view vector (c119 - v0), copy
    // the basis vector it projected onto to oT5 (T) / oT6 (TxN) / oT7 (N).
    bool PatchTangentReflectionVS( std::vector<uint32_t> &tokens ) {
        uint32_t viewTemp = UINT32_MAX;
        std::array<size_t, 3> insertOffsets = {};
        std::array<uint32_t, 3> basisSources = {};
        uint32_t foundComponents = 0;
        bool bBasisRegisterUsed = false;

        DxsoForEachInstruction(
            tokens, [&]( size_t offset, uint32_t opcode, uint32_t numParams ) {
                if ( opcode == kDxsoOpDcl || numParams == 0 ) {
                    return;
                }

                uint32_t dst = tokens[offset + 1];
                if ( DxsoRegType( dst ) == kDxsoRegTexCoordOut &&
                     DxsoRegNumber( dst ) >= kTangentBasisRegister ) {
                    bBasisRegisterUsed = true;
                }

                if ( opcode == kDxsoOpAdd && numParams == 3 &&
                     DxsoRegType( dst ) == kDxsoRegTemp ) {
                    for ( uint32_t i = 2; i <= numParams; i++ ) {
                        uint32_t src = tokens[offset + i];
                        if ( DxsoRegType( src ) == kDxsoRegConst &&
                             DxsoRegNumber( src ) == 119 ) {
                            viewTemp = DxsoRegNumber( dst );
                        }
                    }
                }

                if ( opcode == kDxsoOpDp3 &&
                     DxsoRegType( dst ) == kDxsoRegTexCoordOut ) {
                    uint32_t src0 = tokens[offset + 2];
                    if ( DxsoRegType( src0 ) != kDxsoRegTemp ||
                         DxsoRegNumber( src0 ) != viewTemp ) {
                        return;
                    }

                    uint32_t mask = DxsoWriteMask( dst );
                    uint32_t component = ( mask == 0x1 )   ? 0
                                         : ( mask == 0x2 ) ? 1
                                         : ( mask == 0x4 ) ? 2
                                                           : 3;
                    if ( component < 3 ) {
                        insertOffsets[component] = offset + 1 + numParams;
                        basisSources[component] = tokens[offset + 3];
                        foundComponents |= 1 << component;
                    }
                }
            } );

        if ( foundComponents != 0x7 || bBasisRegisterUsed ) {
            return false;
        }

        // Insert from the back so the recorded offsets stay valid.
        std::array<uint32_t, 3> order = { 0, 1, 2 };
        std::sort( order.begin(), order.end(), [&]( uint32_t a, uint32_t b ) {
            return insertOffsets[a] > insertOffsets[b];
        } );
        for ( uint32_t component : order ) {
            const uint32_t mov[3] = {
                DxsoInstruction( kDxsoOpMov, 2 ),
                DxsoDst( kDxsoRegTexCoordOut, kTangentBasisRegister + component,
                         kDxsoMaskXYZ ),
                basisSources[component] };
            tokens.insert( tokens.begin() + insertOffsets[component],
                           std::begin( mov ), std::end( mov ) );
        }
        return true;
    }

    // Rebuild the object-space reflection (R.x * T + R.y * TxN + R.z * N) from
    // t5-t7 and feed it to the three dp3 against c8-c10.
    bool PatchTangentReflectionPS( std::vector<uint32_t> &tokens ) {
        size_t dclEndOffset = 0;
        size_t firstDp3Offset = SIZE_MAX;
        std::array<size_t, 3> dp3Offsets = {};
        uint32_t reflectionSource = 0;
        uint32_t foundRows = 0;
        uint32_t maxTemp = 0;
        bool bBasisRegisterUsed = false;
        bool bMismatchingSource = false;

        DxsoForEachInstruction(
            tokens, [&]( size_t offset, uint32_t opcode, uint32_t numParams ) {
                if ( opcode == kDxsoOpDcl ) {
                    dclEndOffset = offset + 1 + numParams;
                    uint32_t dst = tokens[offset + 2];
                    if ( DxsoRegType( dst ) == kDxsoRegTexture &&
                         DxsoRegNumber( dst ) >= kTangentBasisRegister ) {
                        bBasisRegisterUsed = true;
                    }
                    return;
                }

                for ( uint32_t i = 1; i <= numParams; i++ ) {
                    uint32_t param = tokens[offset + i];
                    if ( DxsoRegType( param ) == kDxsoRegTemp ) {
                        maxTemp = std::max( maxTemp, DxsoRegNumber( param ) );
                    }
                }

                if ( opcode != kDxsoOpDp3 ) {
                    return;
                }

                uint32_t src1 = tokens[offset + 3];
                uint32_t row = DxsoRegNumber( src1 ) - 8;
                if ( DxsoRegType( src1 ) != kDxsoRegConst || row > 2 ) {
                    return;
                }

                uint32_t src0 = tokens[offset + 2];
                if ( foundRows != 0 && src0 != reflectionSource ) {
                    bMismatchingSource = true;
                }
                reflectionSource = src0;
                dp3Offsets[row] = offset;
                foundRows |= 1 << row;
                firstDp3Offset = std::min( firstDp3Offset, offset );
            } );

        uint32_t freeTemp = maxTemp + 1;
        if ( foundRows != 0x7 || bBasisRegisterUsed || bMismatchingSource ||
             freeTemp >= kDxsoMaxTempPS20 ) {
            return false;
        }

        for ( size_t dp3Offset : dp3Offsets ) {
            tokens[dp3Offset + 2] = DxsoSrc( kDxsoRegTemp, freeTemp );
        }

        const uint32_t rebuild[] = {
            DxsoInstruction( kDxsoOpMul, 3 ),
            DxsoDst( kDxsoRegTemp, freeTemp, kDxsoMaskXYZ ),
            DxsoSrc( kDxsoRegTexture, kTangentBasisRegister ),
            DxsoReplicate( reflectionSource, 0 ),
            DxsoInstruction( kDxsoOpMad, 4 ),
            DxsoDst( kDxsoRegTemp, freeTemp, kDxsoMaskXYZ ),
            DxsoSrc( kDxsoRegTexture, kTangentBasisRegister + 1 ),
            DxsoReplicate( reflectionSource, 1 ),
            DxsoSrc( kDxsoRegTemp, freeTemp ),
            DxsoInstruction( kDxsoOpMad, 4 ),
            DxsoDst( kDxsoRegTemp, freeTemp, kDxsoMaskXYZ ),
            DxsoSrc( kDxsoRegTexture, kTangentBasisRegister + 2 ),
            DxsoReplicate( reflectionSource, 2 ),
            DxsoSrc( kDxsoRegTemp, freeTemp ) };
        tokens.insert( tokens.begin() + firstDp3Offset, std::begin( rebuild ),
                       std::end( rebuild ) );

        for ( uint32_t i = 0; i < 3; i++ ) {
            const uint32_t dcl[3] = {
                DxsoInstruction( kDxsoOpDcl, 2 ), 0x80000000,
                DxsoDst( kDxsoRegTexture, kTangentBasisRegister + i,
                         kDxsoMaskXYZ ) };
            tokens.insert( tokens.begin() + dclEndOffset + i * 3,
                           std::begin( dcl ), std::end( dcl ) );
        }
        return true;
    }

    template <size_t N>
    bool IsOffsetInList( const uint32_t ( &list )[N], uint64_t offset ) {
        return std::find( std::begin( list ), std::end( list ), offset ) !=
               std::end( list );
    }

    void PatchRetailShaderBytecode( const ShaderTableEntry &entry,
                                    std::vector<int8_t> &bytecode ) {
        bool bPatchVS =
            entry.ShaderStage == eShaderType::ST_Vertex &&
            IsOffsetInList( kTangentReflectionVS, entry.OffsetInExecutable );
        bool bPatchPS =
            entry.ShaderStage == eShaderType::ST_Pixel &&
            IsOffsetInList( kTangentReflectionPS, entry.OffsetInExecutable );
        if ( !bPatchVS && !bPatchPS ) {
            return;
        }

        // The extracted stream stops on the first 0xffff word, so the end
        // token may be truncated; keep the trailing bytes untouched.
        size_t numTokens = bytecode.size() / sizeof( uint32_t );
        std::vector<uint32_t> tokens( numTokens );
        memcpy( tokens.data(), bytecode.data(),
                numTokens * sizeof( uint32_t ) );
        std::vector<int8_t> tail(
            bytecode.begin() + numTokens * sizeof( uint32_t ), bytecode.end() );

        bool bPatched = bPatchVS ? PatchTangentReflectionVS( tokens )
                                 : PatchTangentReflectionPS( tokens );
        if ( !bPatched ) {
            OTDU_LOG_WARN( "Failed to patch tangent space reflection in shader "
                           "%llx (offset %llx); keeping retail bytecode\n",
                           (unsigned long long)entry.Hashcode,
                           (unsigned long long)entry.OffsetInExecutable );
            return;
        }

        bytecode.resize( tokens.size() * sizeof( uint32_t ) );
        memcpy( bytecode.data(), tokens.data(),
                tokens.size() * sizeof( uint32_t ) );
        bytecode.insert( bytecode.end(), tail.begin(), tail.end() );
    }

    // Unpack .ini (in place).
    void UnpackIniFromMemory( int8_t *pBuffer,
                              const uint32_t bufferSizeInBytes ) {
        int8_t *pBufferStart = pBuffer;
        int8_t *pBufferEnd = pBuffer + bufferSizeInBytes;

        int8_t currentByte = 0x0;
        while ( pBufferStart != pBufferEnd ) {
            int8_t readByte = *pBufferStart;
            readByte ^= currentByte;
            *pBufferStart = readByte;
            pBufferStart++;
            currentByte = readByte;
        }
    }

    constexpr const char *kSupportedExecutableVersion = "MC 1.66 A";

    // Reads the 'FileVersion' string of the executable version resource
    std::string ReadExecutableFileVersion( std::ifstream &fileStream ) {
        fileStream.seekg( 0, std::ios::end );
        std::vector<char> fileContent( size_t( fileStream.tellg() ) );
        fileStream.seekg( 0, std::ios::beg );
        fileStream.read( fileContent.data(), fileContent.size() );
        fileStream.clear();

        static constexpr char kKey[] = "FileVersion";
        std::string keyUTF16;
        for ( size_t i = 0; i < sizeof( kKey ); i++ ) {
            keyUTF16 += kKey[i];
            keyUTF16 += '\0';
        }

        auto keyIt = std::search( fileContent.begin(), fileContent.end(),
                                  keyUTF16.begin(), keyUTF16.end() );
        if ( keyIt == fileContent.end() ) {
            return std::string();
        }

        size_t offset = size_t( keyIt - fileContent.begin() ) + keyUTF16.size();
        offset = ( offset + 3 ) & ~size_t( 3 );

        std::string version;
        for ( ; offset + 1 < fileContent.size(); offset += 2 ) {
            const char character = fileContent[offset];
            if ( character == '\0' && fileContent[offset + 1] == '\0' ) {
                break;
            }
            version += character;
        }
        return version;
    }

    bool IsIniFileText( const std::string &filePath ) {
        std::ifstream fileStream( filePath, std::ios::binary );
        char buffer[64] = {};
        fileStream.read( buffer, sizeof( buffer ) );
        const std::streamsize readCount = fileStream.gcount();
        for ( std::streamsize i = 0; i < readCount; i++ ) {
            const uint8_t character = uint8_t( buffer[i] );
            if ( character < 0x20 && character != '\t' && character != '\r' &&
                 character != '\n' ) {
                return false;
            }
        }
        return readCount > 0;
    }

    std::string GetIniOutputPath( const ExtractorContext &ctx ) {
        return ctx.OutputPath + "/";
    }

    std::string GetShaderOutputPath( const ExtractorContext &ctx ) {
        return ctx.OutputPath + "/" + kShadersRootFolder;
    }

    void CheckAndCreateOutputFolder( const std::string &folder ) {
        std::filesystem::path folderFS = std::filesystem::path( folder );
        if ( !std::filesystem::exists( folderFS ) ) {
            OTDU_LOG_DEBUG( "'%s' does not exist yet; creating directory...\n",
                            folder.c_str() );
            std::filesystem::create_directories( folderFS );
        }
    }

    void WriteShaderTableHeaderToStream( const ShaderTableHeader &header,
                                         const size_t shaderBytecodeSize,
                                         std::ofstream &outputFileStream ) {
        uint64_t tableSize = header.GetHeaderSize();
        const uint64_t numEntries = header.NumEntries;
        outputFileStream.write( (const char *)&numEntries, sizeof( uint64_t ) );
        for ( auto &headerEntry : header.Entries ) {
            uint64_t offsetInFile = headerEntry.Offset;
            offsetInFile += tableSize;

            uint64_t metadataOffsetInFile = headerEntry.MetadataOffset;
            if ( metadataOffsetInFile != kInvalidMetadataOffset ) {
                metadataOffsetInFile += ( shaderBytecodeSize + tableSize );
            }

            outputFileStream.write( (const char *)&headerEntry.Hashcode,
                                    sizeof( uint64_t ) );
            outputFileStream.write( (const char *)&offsetInFile,
                                    sizeof( uint64_t ) );
            outputFileStream.write( (const char *)&headerEntry.Size,
                                    sizeof( uint64_t ) );
            outputFileStream.write( (const char *)&metadataOffsetInFile,
                                    sizeof( uint64_t ) );
        }
    }

    bool WriteShaderTableToDisk( const ExtractorContext &ctx,
                                 const ShaderTable &shaderTable,
                                 const std::string &fileOutputPath ) {
        std::filesystem::path folderFS =
            std::filesystem::path( fileOutputPath );
        if ( !ctx.bForceExtraction && std::filesystem::exists( folderFS ) ) {
            OTDU_LOG_INFO( "'%s' already exists; skipping...\n",
                           fileOutputPath.c_str() );
            return false;
        }

        std::ofstream outputFileStream;
        outputFileStream.open( fileOutputPath.c_str(),
                               std::ios_base::out | std::ios_base::binary );

        WriteShaderTableHeaderToStream(
            shaderTable.Header, shaderTable.Shaders.size(), outputFileStream );
        outputFileStream.write( (const char *)shaderTable.Shaders.data(),
                                sizeof( char ) * shaderTable.Shaders.size() );
        outputFileStream.write( (const char *)shaderTable.Metadata.data(),
                                sizeof( char ) * shaderTable.Metadata.size() );
        outputFileStream.close();

        OTDU_LOG_INFO( "Wrote shader table '%s'\n", fileOutputPath.c_str() );
        return true;
    }

    void WriteShaderTablesToDisk( const ExtractorContext &ctx,
                                  const std::string &currentTableName,
                                  ShaderTable &tableDXSO,
                                  uint32_t &shaderExtractedCount ) {
        if ( tableDXSO.Header.Empty() ) {
            return;
        }

        std::string filename = currentTableName + kShaderTableExtension;

        std::string fileOutputPath =
            GetShaderOutputPath( ctx ) + kShadersD3D9Folder + filename;
        bool bWroteToDisk =
            WriteShaderTableToDisk( ctx, tableDXSO, fileOutputPath );
        if ( bWroteToDisk ) {
            shaderExtractedCount++;
        }

        tableDXSO.Clear();
    }

    // Retail shader tables (DXSO). The client runs the shaders rebuilt from
    // source; these are the reference for the shader lifter tools.
    void ExtractShaderTables( const ExtractorContext &ctx,
                              std::ifstream &fileStream,
                              uint32_t &shaderExtractedCount ) {
        constexpr uint32_t kNumShaderEntries =
            sizeof( kMasterShaderTable ) / sizeof( kMasterShaderTable[0] );

        ShaderTable tableDXSO = {};

        std::string currentTableName = "";
        for ( uint32_t i = 0; i < kNumShaderEntries; i++ ) {
            if ( ( i % 100 ) == 0 ) {
                OTDU_LOG_INFO( "Shader(s) extracted: %u/%u\n", i,
                               kNumShaderEntries );
            }

            const ShaderTableEntry &entry = kMasterShaderTable[i];

            if ( currentTableName != entry.pShaderCategory ) {
                WriteShaderTablesToDisk( ctx, currentTableName, tableDXSO,
                                         shaderExtractedCount );
                currentTableName = entry.pShaderCategory;
            }

            std::vector<int8_t> shaderBytecode;

            if ( currentTableName == "imgui" ||
                 currentTableName == "dbg_font" ) {
                // Load precompiled .dxso binaries from disk (this way we can
                // avoid runtime hacks and streamline shader binary
                // management)
                std::string shaderBinPath =
                    GetShaderOutputPath( ctx ) + kShadersD3D9Folder;

                if ( entry.ShaderStage == eShaderType::ST_Vertex ) {
                    shaderBinPath += currentTableName + "_vs.bin";
                } else if ( entry.ShaderStage == eShaderType::ST_Pixel ) {
                    shaderBinPath += currentTableName + "_ps.bin";
                }

                std::ifstream customShaderBinStream(
                    shaderBinPath.c_str(),
                    std::ios_base::in | std::ios_base::binary );
                if ( customShaderBinStream.is_open() &&
                     customShaderBinStream.good() ) {
                    customShaderBinStream.seekg( 0, std::ios_base::end );
                    auto fileSize = customShaderBinStream.tellg();
                    customShaderBinStream.seekg( 0, std::ios_base::beg );

                    shaderBytecode.resize( fileSize );
                    customShaderBinStream.read(
                        reinterpret_cast<char *>( shaderBytecode.data() ),
                        fileSize * sizeof( int8_t ) );
                    customShaderBinStream.close();
                } else {
                    OTDU_LOG_WARN(
                        "Failed to open %s shader binary (path: '%s')!\n",
                        currentTableName.c_str(), shaderBinPath.c_str() );
                    continue;
                }
            } else {
                shaderBytecode.reserve( 2
                                        << 10 ); // Should be large enough
                                                 // (biggest shaders are ~2KiB)
                shaderBytecode.resize( 0x18 );

                size_t offsetToSeek = entry.OffsetInExecutable - 0x400000;
                fileStream.seekg( offsetToSeek, std::ios::beg );

                fileStream.read(
                    reinterpret_cast<char *>( shaderBytecode.data() ),
                    0x18 * sizeof( int8_t ) );

                if ( shaderBytecode[8] == 'C' && shaderBytecode[9] == 'T' &&
                     shaderBytecode[10] == 'A' && shaderBytecode[11] == 'B' ) {
                    OTDU_LOG_DEBUG( "Reading shader binary at offset %x\n",
                                    entry.OffsetInExecutable );

                    int16_t word = 0;
                    constexpr int16_t kEndShaderMarker = 0xffff;
                    while ( word != kEndShaderMarker ) {
                        fileStream.read( reinterpret_cast<char *>( &word ),
                                         sizeof( int16_t ) );

                        shaderBytecode.push_back( word & 0xff );
                        shaderBytecode.push_back( ( word >> 8 ) & 0xff );
                    }
                } else {
                    OTDU_FATAL_ERROR( "Invalid magic found (shader table entry "
                                      "might be invalid)\n" );
                }

                PatchRetailShaderBytecode( entry, shaderBytecode );
            }

            ShaderTableHeaderEntry headerEntry;
            headerEntry.Hashcode = entry.Hashcode;
            headerEntry.Offset = tableDXSO.Shaders.size();
            headerEntry.Size = shaderBytecode.size();
            headerEntry.MetadataOffset = kInvalidMetadataOffset;

            tableDXSO.Header.Add( headerEntry );
            tableDXSO.Shaders.insert( tableDXSO.Shaders.end(),
                                      shaderBytecode.begin(),
                                      shaderBytecode.end() );
        }

        // Write current shader table to disk.
        WriteShaderTablesToDisk( ctx, currentTableName, tableDXSO,
                                 shaderExtractedCount );
    }

} // namespace

namespace AssetExtractor {

    ExtractionResult Run( const ExtractionParams &params ) {
        ExtractionResult result = {};

        OTDU_ASSERT( params.pExecutablePath != nullptr );
        OTDU_ASSERT( params.pOutputPath != nullptr );
        if ( params.pExecutablePath == nullptr ||
             params.pOutputPath == nullptr ) {
            return result;
        }

        ExtractorContext ctx;
        ctx.OutputPath = params.pOutputPath;
        ctx.bForceExtraction = params.bForceExtraction;

        OTDU_LOG_DEBUG( "executable: '%s'\n", params.pExecutablePath );
        OTDU_LOG_DEBUG( "asset_output_path: '%s'\n", ctx.OutputPath.c_str() );

        // Prepare output
        CheckAndCreateOutputFolder( GetIniOutputPath( ctx ) );
        if ( params.bExtractShaders ) {
            CheckAndCreateOutputFolder( GetShaderOutputPath( ctx ) +
                                        kShadersD3D9Folder );
        }

        uint32_t shaderExtractedCount = 0;
        uint32_t iniExtractedCount = 0;

        std::ifstream fileStream;
        fileStream.open( params.pExecutablePath,
                         std::ios_base::binary | std::ios_base::in );
        if ( !fileStream.is_open() || !fileStream.good() ) {
            OTDU_LOG_ALWAYS( "Failed to open executable '%s' for read!\n",
                             params.pExecutablePath );
            return result;
        }

        result.ExecutableVersion = ReadExecutableFileVersion( fileStream );
        if ( result.ExecutableVersion != kSupportedExecutableVersion ) {
            OTDU_LOG_ALWAYS( "Unsupported executable '%s' (version '%s'; "
                             "expected '%s')!\n",
                             params.pExecutablePath,
                             result.ExecutableVersion.c_str(),
                             kSupportedExecutableVersion );
            result.bUnsupportedExecutable = true;
            return result;
        }

        if ( params.bExtractShaders ) {
            ExtractShaderTables( ctx, fileStream, shaderExtractedCount );
        }

        // .ini files
        for ( uint32_t i = 0; i < kPackedIniFileCount; i++ ) {
            const TestDrivePackedIniEntry &packedIni = kPackedIniFiles[i];

            std::string fileOutputPath =
                GetIniOutputPath( ctx ) + packedIni.Name;
            if ( !ctx.bForceExtraction && IsIniFileText( fileOutputPath ) ) {
                OTDU_LOG_INFO( "'%s' already exists; skipping...\n",
                               fileOutputPath.c_str() );
                continue;
            }

            size_t offsetToSeek = packedIni.OffsetInBytes - 0x400000;
            fileStream.seekg( offsetToSeek, std::ios::beg );

            OTDU_LOG_INFO( "Reading packed config file '%s' at offset %p...\n",
                           packedIni.Name, offsetToSeek );

            int8_t *pBuffer = new int8_t[packedIni.LengthInBytes];
            memset( pBuffer, 0, sizeof( int8_t ) * packedIni.LengthInBytes );

            fileStream.read( (char *)pBuffer,
                             sizeof( int8_t ) * packedIni.LengthInBytes );
            UnpackIniFromMemory( pBuffer, packedIni.LengthInBytes );

            // Write to disk
            std::ofstream outputFileStream;
            outputFileStream.open( fileOutputPath.c_str(),
                                   std::ios_base::out | std::ios_base::binary );
            outputFileStream.write( (char *)pBuffer,
                                    sizeof( char ) * packedIni.LengthInBytes );
            outputFileStream.close();

            OTDU_LOG_INFO( "Wrote .ini to '%s'\n", fileOutputPath.c_str() );

            delete[] pBuffer;

            iniExtractedCount++;
        }
        fileStream.close();

        OTDU_LOG_ALWAYS( "==== Summary ====\nFound and extracted %u shader "
                         "table(s) and %u .ini file(s) to disk\n",
                         shaderExtractedCount, iniExtractedCount );

        result.bSuccess = true;
        result.ShaderTablesExtracted = shaderExtractedCount;
        result.IniFilesExtracted = iniExtractedCount;
        return result;
    }

    uint64_t FingerprintSourceFiles(
        const std::vector<std::filesystem::path> &sourceFiles ) {
        // FNV-1a over the absolute path, size and write time of each file
        uint64_t fingerprint = 0xcbf29ce484222325ull;
        const auto mix = [&fingerprint]( const void *pData, size_t size ) {
            const uint8_t *pBytes = static_cast<const uint8_t *>( pData );
            for ( size_t i = 0; i < size; i++ ) {
                fingerprint = ( fingerprint ^ pBytes[i] ) * 0x100000001b3ull;
            }
        };

        for ( const std::filesystem::path &sourceFile : sourceFiles ) {
            std::error_code errorCode;
            const std::filesystem::path absolutePath =
                std::filesystem::absolute( sourceFile, errorCode );
            const auto &nativePath = absolutePath.native();
            mix( nativePath.data(),
                 nativePath.size() * sizeof( nativePath[0] ) );

            uint64_t size = std::filesystem::file_size( sourceFile, errorCode );
            if ( errorCode ) {
                size = UINT64_MAX;
            }
            mix( &size, sizeof( size ) );

            const int64_t writeTime = static_cast<int64_t>(
                std::filesystem::last_write_time( sourceFile, errorCode )
                    .time_since_epoch()
                    .count() );
            mix( &writeTime, sizeof( writeTime ) );
        }
        return fingerprint;
    }

    static std::filesystem::path
    GetStampPath( const std::filesystem::path &assetPath ) {
        std::filesystem::path stampPath = assetPath;
        stampPath += ".stamp";
        return stampPath;
    }

    bool IsGeneratedAssetStampCurrent( const std::filesystem::path &assetPath,
                                       const uint32_t version,
                                       const uint64_t fingerprint ) {
        std::ifstream stamp( GetStampPath( assetPath ) );
        uint32_t stampVersion = 0;
        uint64_t stampFingerprint = 0;
        return ( stamp >> stampVersion >> stampFingerprint ) &&
               stampVersion == version && stampFingerprint == fingerprint;
    }

    bool WriteGeneratedAssetStamp( const std::filesystem::path &assetPath,
                                   const uint32_t version,
                                   const uint64_t fingerprint ) {
        const std::filesystem::path stampPath = GetStampPath( assetPath );
        std::error_code errorCode;
        std::filesystem::create_directories( stampPath.parent_path(),
                                             errorCode );
        std::ofstream stamp( stampPath );
        stamp << version << ' ' << fingerprint << '\n';
        return static_cast<bool>( stamp );
    }

    // Bump when kGeneratedMovies or a builder changes: movies stamped with
    // another version are generated again
    constexpr uint32_t kGeneratedMoviesVersion = 4;
    constexpr const char *kGeneratedMoviesStamp =
        "opentdu_data/flash/generated_movies";

    static uint64_t
    FingerprintGeneratedMovieSources( const char *pSourcePath ) {
        std::vector<std::filesystem::path> sourceBanks;
        for ( const GeneratedMovieFolders &folders : kGeneratedMovieFolders ) {
            for ( const GeneratedMovie &movie : kGeneratedMovies ) {
                std::filesystem::path sourceBank =
                    std::filesystem::path( pSourcePath ) /
                    folders.pSourceFolder / movie.pSourceBank;
#ifdef OTDU_UNIX
                const std::filesystem::path insensitivePath =
                    ResolvePathInsensitive( sourceBank );
                if ( !insensitivePath.empty() ) {
                    sourceBank = insensitivePath;
                }
#endif
                sourceBanks.push_back( sourceBank );
            }
        }
        return FingerprintSourceFiles( sourceBanks );
    }

    bool BuildGeneratedMovies( const char *pSourcePath,
                               const char *pOutputPath ) {
        bool bSuccess = true;
        const std::string sourceRoot = std::string( pSourcePath ) + "/";
        const std::string outputRoot = std::string( pOutputPath ) + "/";
        for ( const GeneratedMovieFolders &folders : kGeneratedMovieFolders ) {
            for ( const GeneratedMovie &movie : kGeneratedMovies ) {
                bSuccess &= BuildGeneratedMovie(
                    sourceRoot + folders.pSourceFolder,
                    outputRoot + folders.pOutputFolder, movie );
            }
        }

        if ( bSuccess ) {
            WriteGeneratedAssetStamp(
                std::filesystem::path( pOutputPath ) / kGeneratedMoviesStamp,
                kGeneratedMoviesVersion,
                FingerprintGeneratedMovieSources( pSourcePath ) );
        }
        return bSuccess;
    }

    bool AreGeneratedMoviesBuilt( const char *pSourcePath,
                                  const char *pOutputPath ) {
        if ( !IsGeneratedAssetStampCurrent(
                 std::filesystem::path( pOutputPath ) / kGeneratedMoviesStamp,
                 kGeneratedMoviesVersion,
                 FingerprintGeneratedMovieSources( pSourcePath ) ) ) {
            return false;
        }

        const std::string outputRoot = std::string( pOutputPath ) + "/";
        for ( const GeneratedMovieFolders &folders : kGeneratedMovieFolders ) {
            for ( const GeneratedMovie &movie : kGeneratedMovies ) {
                std::error_code errorCode;
                if ( !std::filesystem::exists(
                         outputRoot + folders.pOutputFolder + movie.pBankName,
                         errorCode ) ) {
                    return false;
                }
            }
        }
        return true;
    }

    bool AreIniFilesExtracted( const char *pOutputPath,
                               const char *pFallbackPath ) {
        ExtractorContext ctx;
        ctx.OutputPath = pOutputPath;
        ExtractorContext fallbackCtx;
        fallbackCtx.OutputPath =
            ( pFallbackPath != nullptr ) ? pFallbackPath : "";

        for ( const TestDrivePackedIniEntry &packedIni : kPackedIniFiles ) {
            const std::string filePath =
                GetIniOutputPath( ctx ) + packedIni.Name;
            if ( IsIniFileText( filePath ) ||
                 ( pFallbackPath != nullptr &&
                   IsIniFileText( GetIniOutputPath( fallbackCtx ) +
                                  packedIni.Name ) ) ) {
                continue;
            }

            OTDU_LOG_ALWAYS( "'%s' not found or invalid\n", filePath.c_str() );
            return false;
        }
        return true;
    }

} // namespace AssetExtractor
