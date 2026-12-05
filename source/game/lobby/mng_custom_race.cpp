#include "shared.h"
#include "mng_custom_race.h"

#include "database/gs_database.h"
#include "filesystem/gs_file.h"
#include "flash/flash_callbacks_register.h"
#include "flash/gs_flash.h"
#include "flash/implementation/ed_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/implementation/flash_sprite.h"
#include "flash/movie_player.h"
#include "game/gm_base.h"
#include "game/mng_hud.h"
#include "game/scenaric/event_parameters.h"
#include "render/draw_list.h"
#include "system/gs_pc_options.h"
#include "tdu_instance.h"

static constexpr const char *kMenuMovieName = "CUSTRACE";
static constexpr const char *kPromptMovieName = "CRPROMPT";
static constexpr const char *kChallengeMovieName = "CHALLENG";
static constexpr const char *kGeneralMovieName = "GENERAL";

// Takes the input of CHALLENG while the menu is up (MngOpenTDUOptions uses 5)
static constexpr int8_t kCustomRaceFlagBit = 6;
// GMLobby::reset pauses every lobby movie but CHALLENG
static constexpr int32_t kLobbyPauseFlag = 2;

// CUSTRACE shares the OpenTDU options page layout (see MngOpenTDUOptions)
static constexpr const char *kPageClips[] = { "/menus", "/help" };
static constexpr const char *kSettingsClip = "/keymap";
static constexpr const char *kBackgroundClip = "/fond";
static constexpr const char *kMenusClip = "/menus";
static constexpr const char *kHelpClip = "/help";
static constexpr const char *kMouseClip = "/mouse";
static constexpr const char *kListPath = "/menus/ss_menus/ssm";
static constexpr const char *kListOwnerClip = "/menus/ss_menus";
static constexpr const char *kListOwnerVariable = "/:WhereTo";
static constexpr const char *kOptionsListOwner = "options";
// The single list entry has the generated labels 'custrace_1', which open
// the controls page (AssetExtractor kGeneratedMovies)
static constexpr const char *kListOwner = "custrace";
static constexpr int32_t kMenuEntry = 1;
static constexpr int32_t kMaxListEntries = 12;
static constexpr const char *kValidatedEntryVariable = "/:num_ssm_temp";
static constexpr const char *kTitleVariable = "/:m_Options";
static constexpr uint32_t kLocalizationContextConfigPC = 2;

// Invisible copy of the settings panel (AssetExtractor kSettingsPictureArea)
static constexpr const char *kPictureAreaName = "picture_area";
static constexpr const char *kPictureAreaPath = "/keymap/list/picture_area";
// Right of the setting rows, as fractions of the panel
static constexpr float kPictureLeft = 0.40f;
static constexpr float kPictureRight = 0.96f;
static constexpr float kPictureTop = 0.08f;
static constexpr float kPictureBottom = 0.92f;
// Width over height of the race entry screen's event picture
static constexpr float kPictureAspect = 400.0f / 340.0f;

static constexpr const char *kPromptClip = "/custom_race";
// Its highlight, a copy of the retail entries' one, which also bounds the
// entry (AssetExtractor BuildCustomRacePrompt)
static constexpr const char *kPromptGlowClip = "/custom_race/glow";
// The CHANGE VEHICLE label the entry is a copy of
static constexpr const char *kPromptLabelVariable = "/:m_ChangeVehicle";

// CHALLENG's help bar: the prompt only shows with its solo state (TEST RUN,
// START, CHANGE VEHICLE, EXIT), whose entries are moved to make room. Each
// entry is drawn in '/help'; its mouse area is a button of the root.
static constexpr const char *kRootPath = "/";
static constexpr const char *kHelpPath = "/help";
static constexpr const char *kHelpStateVariable = "/help:last_help";
static constexpr const char *kSoloHelpState = "solo";
// Root position of CHALLENG's '/help', and stage width (twips)
static constexpr float kHelpOriginX = -878.0f;
static constexpr float kStageWidth = 25600.0f;
// Prompt (CRPROMPT '/custom_race') visual left edge and width (twips, as the
// TEST RUN... entries below)
static constexpr float kPromptLeftFromOrigin = -84.0f;
static constexpr float kPromptWidth = 3430.0f;

// Where the mouse area of a hidden entry goes
static constexpr float kHiddenOffsetX = -40000.0f;

struct HelpBarObject {
    bool bRoot; // else in '/help'
    uint16_t Depth;
    // Placed at 'Depth' by the solo layout; other layouts (e.g. the vehicle
    // list's) reuse the depths for other characters
    uint16_t CharacterId;
    // In the retail layout (twips)
    float RetailX;
};

struct HelpBarEntry {
    // The first one positions the entry
    const HelpBarObject *pObjects;
    int32_t NumObjects;
    // Visual left edge of the icon, from the first object
    float LeftFromAnchor;
    // Icon to the end of the English label
    float Width;
    // Shown only with this clip (nullptr: always)
    const char *pVisibilityClip;
};

// TEST RUN, START, CHANGE VEHICLE, EXIT: icon (or icon and label), label,
// '/help' button (its highlight) and root button (mouse area)
static constexpr HelpBarObject kTestRunObjects[] = {
    {false, 70,   112, 6372.0f},
    {false, 29,   19,  6250.0f},
    {true,  1243, 626, 5397.0f},
};
static constexpr HelpBarObject kStartObjects[] = {
    {false, 61,   123, 11010.0f},
    {false, 69,   137, 11699.0f},
    {false, 22,   19,  10850.0f},
    {true,  1242, 625, 9841.0f },
};
static constexpr HelpBarObject kChangeVehicleObjects[] = {
    {false, 54,  36,  15496.0f},
    {false, 60,  136, 16110.0f},
    {false, 39,  19,  15370.0f},
    {true,  859, 624, 14441.0f},
};
static constexpr HelpBarObject kExitObjects[] = {
    {false, 85,  139, 20687.0f},
    {false, 15,  19,  20690.0f},
    {true,  858, 623, 19841.0f},
};

static constexpr HelpBarEntry kSoloHelpEntries[] = {
    {kTestRunObjects,       3, -54.0f, 2560.0f, "/help/training"},
    {kStartObjects,         4, -84.0f, 1946.0f, nullptr         },
    {kChangeVehicleObjects, 4, -90.0f, 3942.0f, nullptr         },
    {kExitObjects,          3, 69.0f,  1460.0f, nullptr         },
};

static void MoveHelpBarObject( FlashPlayer *pChallenge,
                               const HelpBarObject &object,
                               const float x ) {
    const char *pParentPath = object.bRoot ? kRootPath : kHelpPath;
    float matrix[6] = {};
    if ( !pChallenge->getObjectMatrix( pParentPath, object.Depth, matrix ) ||
         std::abs( matrix[4] - x ) < 0.5f ) {
        return;
    }

    matrix[4] = x;
    pChallenge->setObjectMatrix( pParentPath, object.Depth, matrix );
}

// 'offset' from the retail layout; the mouse area of a hidden entry is moved
// away (its retail spot may now be another entry's)
static void MoveHelpBarEntry( FlashPlayer *pChallenge,
                              const HelpBarEntry &entry,
                              const float offset,
                              const bool bShown ) {
    for ( int32_t i = 0; i < entry.NumObjects; i++ ) {
        const HelpBarObject &object = entry.pObjects[i];
        const float hiddenOffset =
            ( !bShown && object.bRoot ) ? kHiddenOffsetX : 0.0f;
        MoveHelpBarObject( pChallenge, object,
                           object.RetailX + offset + hiddenOffset );
    }
}

static bool IsSoloHelpBarPlaced( FlashPlayer *pChallenge ) {
    for ( const HelpBarEntry &entry : kSoloHelpEntries ) {
        for ( int32_t i = 0; i < entry.NumObjects; i++ ) {
            const HelpBarObject &object = entry.pObjects[i];
            uint32_t characterId = 0;
            if ( !pChallenge->getObjectCharacterId(
                     object.bRoot ? kRootPath : kHelpPath, object.Depth,
                     characterId ) ||
                 characterId != object.CharacterId ) {
                return false;
            }
        }
    }
    return true;
}

static bool IsHelpBarEntryShown( FlashPlayer *pChallenge,
                                 const HelpBarEntry &entry ) {
    if ( entry.pVisibilityClip == nullptr ) {
        return true;
    }

    FlashClip clip;
    return pChallenge->getClipPlayer( entry.pVisibilityClip, &clip ) &&
           clip.pSprite != nullptr &&
           clip.getProperty( eFlashProperty::FP_Visible );
}

static bool
SetClipVisible( FlashPlayer *pPlayer, const char *pPath, const bool bVisible ) {
    FlashClip clip;
    if ( pPlayer == nullptr || !pPlayer->getClipPlayer( pPath, &clip ) ||
         clip.pSprite == nullptr ) {
        return false;
    }

    clip.setProperty( eFlashProperty::FP_Visible, bVisible );
    return true;
}

static bool IsListOwner( FlashPlayer *pPlayer, const char *pOwner ) {
    char owner[256] = {};
    return pPlayer->getVariableAsString( kListOwnerVariable, owner ) &&
           strcmp( owner, pOwner ) == 0;
}

static std::string GetEntryPath( const int32_t entry ) {
    return std::string( kListPath ) + "/sur" + std::to_string( entry );
}

static void SetEntryVariable( FlashPlayer *pPlayer,
                              const char *pName,
                              const int32_t entry,
                              const char *pValue ) {
    const std::string path =
        std::string( kListPath ) + ":" + pName + std::to_string( entry );
    pPlayer->setVariableValueNonLinked( path.c_str(), pValue );
}

static void SetEntryCount( FlashPlayer *pPlayer, const int32_t count ) {
    const std::string path = std::string( kListPath ) + ":nb_ssms";
    pPlayer->setVariableValue( path.c_str(), count );

    for ( int32_t i = 1; i <= kMaxListEntries; i++ ) {
        SetClipVisible( pPlayer, GetEntryPath( i ).c_str(), i <= count );
    }
}

static void ResumeLobbyMovie( const char *pMovieName ) {
    uint32_t levelIndex = 0u;
    uint32_t movieIndex = 0u;
    if ( !gpFlash->getFlashMovieIndex( &levelIndex, &movieIndex,
                                       pMovieName ) ) {
        return;
    }

    MoviePlayer *pMovie =
        gpFlash->getMoviePlayer( int32_t( levelIndex ), int32_t( movieIndex ) );
    if ( pMovie != nullptr ) {
        pMovie->IsMoviePaused &= ~kLobbyPauseFlag;
    }
}

MngCustomRace::MngCustomRace()
    : Manager(),
      FlashEntity(),
      pMovie( nullptr ),
      pPromptMovie( nullptr ),
      settingsPage(),
      editSettings(),
      onClose(),
      pPicture( nullptr ),
      state( MS_Closed ),
      bPageRequested( false ),
      bValidated( false ),
      bBackLatched( false ),
      bPageHidden( false ),
      bPromptHovered( false ),
      bPromptClicked( false ),
      bMouseDown( false ) {}

MngCustomRace::~MngCustomRace() { unbind(); }

void MngCustomRace::RegisterMovies() {
    if ( gpFlash == nullptr ) {
        return;
    }

    static bool bRegistered = false;
    if ( bRegistered ) {
        return;
    }
    bRegistered = true;

    // Generated there by AssetExtractor::BuildGeneratedMovies
    FlashMovie menu;
    menu.Filename = kMenuMovieName;
    menu.GameMode = GM_Lobby;
    menu.MaxNumVars = 2048;
    // As OPENTDU (see MngOpenTDUOptions::RegisterMovie)
    menu.NumDrawListStrips = 2500;
    menu.NumDrawListVertices = 30000;
    menu.RootPath = GSFile::kGeneratedMoviesRoot;
    gpFlash->pushMovie( menu );

    FlashMovie prompt;
    prompt.Filename = kPromptMovieName;
    prompt.GameMode = GM_Lobby;
    prompt.MaxNumVars = 64;
    prompt.NumDrawListStrips = 256;
    prompt.NumDrawListVertices = 4096;
    prompt.RootPath = GSFile::kGeneratedMoviesRoot;
    gpFlash->pushMovie( prompt );
}

void MngCustomRace::reset() {
    // Bound on the next tick, once the movie is loaded
    unbind();
}

void MngCustomRace::pause() { unbind(); }

void MngCustomRace::terminate() { unbind(); }

bool MngCustomRace::bind() {
    pMovie = gpFlash->getFlashPlayer( kMenuMovieName );
    if ( pMovie == nullptr ) {
        return false;
    }

    gpFlash->bindPlayerEntity( this, kMenuMovieName );
    settingsPage.bind( pMovie );
    state = MS_Closed;
    bBackLatched = false;
    bPageHidden = false;
    return true;
}

void MngCustomRace::unbind() {
    pPromptMovie = nullptr;
    bPromptHovered = false;
    bPromptClicked = false;
    if ( pMovie == nullptr ) {
        return;
    }

    // Leaving the lobby: nobody to report to
    onClose = nullptr;
    if ( state != MS_Closed ) {
        finishClose();
    }
    pMovie = nullptr;
}

void MngCustomRace::keepMoviesRunning() {
    // The menu's root frame has to run before its page can be opened, and a
    // paused movie is not drawn either
    ResumeLobbyMovie( kMenuMovieName );
    ResumeLobbyMovie( kPromptMovieName );
}

bool MngCustomRace::setMovieActive( const bool bActive ) {
    bool bPageFound = SetClipVisible( pMovie, kBackgroundClip, false );
    for ( const char *pClip : kPageClips ) {
        bPageFound &= SetClipVisible( pMovie, pClip, bActive );
    }
    bPageFound &= SetClipVisible( pMovie, kSettingsClip, bActive );

    gpFlash->enablePlayer( kMenuMovieName, ModalMessageBox::MMBDS_Closed,
                           bActive, kCustomRaceFlagBit );
    gpFlash->enablePlayer( kChallengeMovieName, ModalMessageBox::MMBDS_Closed,
                           !bActive, kCustomRaceFlagBit );
    gpFlash->setMovieDrawnOnTop( kMenuMovieName, bActive );
    // GENERAL holds the message boxes, drawn over every other movie
    gpFlash->setMovieDrawnOnTop( kGeneralMovieName, bActive );

    // As OPENTDU: GENERAL's cursor cannot be raised over the whole page
    SetClipVisible( pMovie, kMouseClip, false );
    if ( FlashPlayer *pGeneral =
             gpFlash->getFlashPlayer( kGeneralMovieName ) ) {
        SetClipVisible( pGeneral, kMouseClip, !bActive );
        gpFlash->getMouse()->setPlayer( bActive ? pMovie : pGeneral );
    }
    return bPageFound;
}

void MngCustomRace::openMenu( const CustomRace::Settings &settings,
                              Material *pNewPicture,
                              CloseCallback_t &&onNewClose ) {
    if ( pMovie == nullptr || state != MS_Closed ) {
        return;
    }

    editSettings = settings;
    onClose = std::move( onNewClose );
    pPicture = pNewPicture;
    state = MS_Open;
    bPageRequested = false;
    bValidated = false;
    bBackLatched = true;

    pMovie->setVariableValueNonLinked( kListOwnerVariable, "" );

    // Done here rather than on bind: the movie's first frame resets every
    // string to its placeholder
    uint32_t localizationIndex = 0;
    gpDatabase->setFlashLocalization( localizationIndex,
                                      kLocalizationContextConfigPC, pMovie );
    pMovie->setVariableValueNonLinked( kTitleVariable,
                                       GetPortString( PS_CustomRace ) );

    setMovieActive( true );
    pMovie->setClipProperty( kHelpClip, eFlashProperty::FP_Alpha, 100.0f );
    pMovie->showFrame( "open", kMenusClip, true );

    if ( pPicture != nullptr ) {
        gFlashCallbacksRegister.add( kPictureAreaName,
                                     &MngCustomRace::DrawPicture, this );
    }
}

void MngCustomRace::close() {
    if ( state != MS_Open ) {
        return;
    }

    state = MS_Closing;
    pMovie->showFrame( "close", kMenusClip, true );
}

void MngCustomRace::finishClose() {
    state = MS_Closed;
    settingsPage.close();
    setMovieActive( false );
    gFlashCallbacksRegister.removeAllSynonyms( &MngCustomRace::DrawPicture );
    pPicture = nullptr;
    gpPCOptions->setMainMenuAllowed( true );

    CloseCallback_t callback = std::move( onClose );
    onClose = nullptr;
    if ( callback ) {
        callback( bValidated, editSettings );
    }
}

void MngCustomRace::tickList() {
    // The list goes to the options owner as it opens (and back to it from a
    // page): straight to the page from there
    if ( !IsListOwner( pMovie, kOptionsListOwner ) ) {
        return;
    }

    pMovie->setVariableValueNonLinked( kListOwnerVariable, kListOwner );
    pMovie->setVariableValue( kValidatedEntryVariable, 0 );
    settingsPage.onListRestored();

    const char *pTitle = GetPortString( PS_CustomRace );
    SetEntryCount( pMovie, 1 );
    SetEntryVariable( pMovie, "name_", kMenuEntry, pTitle );
    SetEntryVariable( pMovie, "lock_", kMenuEntry, "0" );

    if ( bPageRequested ) {
        return;
    }
    bPageRequested = true;

    // The page header names the list entry under the cursor
    const std::string cursorPath = std::string( kListPath ) + ":num_ssm";
    pMovie->setVariableValue( cursorPath.c_str(), kMenuEntry );
    const std::string entryLabel =
        std::string( kListOwner ) + "_" + std::to_string( kMenuEntry );
    pMovie->showFrame( entryLabel.c_str(), kListOwnerClip, true );
    settingsPage.open(
        buildTabs(), [this]() { bValidated = true; },
        [this]() { bValidated = false; } );
}

void MngCustomRace::tick( float deltaTime, float /*totalTime*/ ) {
    // The lobby keeps ticking for a while once another mode is requested
    if ( gpTestDriveInstance->getActiveGameMode() != GM_Lobby ) {
        return;
    }

    keepMoviesRunning();
    if ( pMovie == nullptr && !bind() ) {
        return;
    }

    switch ( state ) {
    case MS_Closed:
        if ( !bPageHidden ) {
            bPageHidden = setMovieActive( false );
        }
        break;
    case MS_Open: {
        gpFlash->grantMovieInput( kMenuMovieName );
        gpPCOptions->setMainMenuAllowed( false );
        if ( pMovie->isClipAtLabel( kMenusClip, "default" ) ) {
            finishClose();
            break;
        }

        const bool bPageOpen = settingsPage.isOpen();
        tickList();
        settingsPage.tick( deltaTime );

        // The page is the menu: closing it closes the menu
        if ( bPageRequested && bPageOpen && !settingsPage.isOpen() ) {
            finishClose();
            break;
        }

        const bool bBackDown = gpFlash->getInputMask() == FK_Back;
        if ( bBackDown && !bBackLatched && !bPageOpen &&
             IsListOwner( pMovie, kListOwner ) ) {
            close();
        }
        bBackLatched = bBackDown;
        break;
    }
    case MS_Closing:
        if ( pMovie->isClipAtLabel( kMenusClip, "default" ) ) {
            finishClose();
        }
        break;
    }
}

bool MngCustomRace::onMessage( FlashMessage *pMessage,
                               FlashPlayer * /*pPlayer*/ ) {
    static constexpr FlashMessage kPlaySound = FlashMessage( "sndp" );

    if ( pMessage == nullptr ) {
        return false;
    }

    if ( state != MS_Closed && settingsPage.onMessage( pMessage ) ) {
        return true;
    }

    if ( *pMessage == kPlaySound ) {
        return gpFlash->getFlashSound()->playFrontEndSound( pMessage[1].pAsChar,
                                                            0, false );
    }
    return false;
}

void MngCustomRace::DrawPicture( FlashRECT * /*pViewport*/,
                                 float /*depth*/,
                                 DrawList *pDrawList,
                                 void *pUserData,
                                 FlashResource *pResource,
                                 const char * /*pClipName*/ ) {
    MngCustomRace *pManager = static_cast<MngCustomRace *>( pUserData );
    if ( pManager == nullptr || pManager->pMovie == nullptr ||
         pManager->pPicture == nullptr || pManager->state == MS_Closed ) {
        return;
    }

    FlashClip area;
    if ( !pManager->pMovie->getClipPlayer( kPictureAreaPath, &area ) ) {
        return;
    }

    FlashRECT viewport;
    area.getPropertyViewport( eFlashProperty::FP_Viewport, viewport );
    float left = viewport.X + viewport.Width * kPictureLeft;
    float right = viewport.X + viewport.Width * kPictureRight;
    float top = viewport.Y + viewport.Height * kPictureTop;
    float bottom = viewport.Y + viewport.Height * kPictureBottom;
    if ( right <= left || bottom <= top ) {
        return;
    }

    // Fitted, centered
    const float width = right - left;
    const float height = bottom - top;
    if ( width / height > kPictureAspect ) {
        const float margin = ( width - height * kPictureAspect ) * 0.5f;
        left += margin;
        right -= margin;
    } else {
        const float margin = ( height - width / kPictureAspect ) * 0.5f;
        top += margin;
        bottom -= margin;
    }

    pDrawList->setActiveMaterial( pManager->pPicture );
    pDrawList->setDiffuse( 0, 0xffffffffu );
    DrawGaugeQuad( 0.0f, 0.0f, 1.0f, 1.0f, left, top, right, bottom,
                   pResource );
}

bool MngCustomRace::showPrompt( const bool bVisible, const bool bActive ) {
    if ( gpTestDriveInstance->getActiveGameMode() != GM_Lobby ) {
        return true;
    }

    FlashPlayer *pPlayer = gpFlash->getFlashPlayer( kPromptMovieName );
    FlashClip clip;
    if ( pPlayer == nullptr || !pPlayer->getClipPlayer( kPromptClip, &clip ) ||
         clip.pSprite == nullptr ) {
        // The retail entries are still spread evenly
        layoutHelpBar( nullptr, false );
        return false;
    }

    if ( pPlayer != pPromptMovie ) {
        gpFlash->bindPlayerEntity( this, kPromptMovieName );
        pPromptMovie = pPlayer;
    }

    const bool bShown = layoutHelpBar( pPlayer, bVisible ) && bVisible;
    if ( bShown ) {
        pPlayer->setVariableValueNonLinked(
            kPromptLabelVariable,
            GetPortString( bActive ? PS_CustomRaceHelpActive
                                   : PS_CustomRace ) );
    }
    clip.setProperty( eFlashProperty::FP_Visible, bShown );
    gpFlash->setMovieDrawnOnTop( kPromptMovieName, bShown );
    tickPromptMouse( pPlayer, bShown );
    return true;
}

bool MngCustomRace::consumePromptClick() {
    const bool bClicked = bPromptClicked;
    bPromptClicked = false;
    return bClicked;
}

void MngCustomRace::tickPromptMouse( FlashPlayer *pPrompt, const bool bShown ) {
    const bool bButtonDown = gEdFlash.Input.bMouseButton0Down != 0;
    const bool bPressed = bButtonDown && !bMouseDown;
    bMouseDown = bButtonDown;

    bool bHovered = false;
    FlashClip hitArea;
    if ( bShown && pPrompt->getClipPlayer( kPromptGlowClip, &hitArea ) &&
         hitArea.pSprite != nullptr ) {
        FlashRECT viewport;
        hitArea.getPropertyViewport( eFlashProperty::FP_Viewport, viewport );
        const float mouseX = gEdFlash.Input.MouseCoordinates[0];
        const float mouseY = gEdFlash.Input.MouseCoordinates[1];
        bHovered =
            viewport.X <= mouseX && mouseX <= viewport.X + viewport.Width &&
            viewport.Y <= mouseY && mouseY <= viewport.Y + viewport.Height;
    }

    // As the retail entries: the hand cursor, the highlight in and out
    if ( bHovered ) {
        gEdFlash.Input.field6_0x10 = 1;
    }
    if ( bHovered != bPromptHovered ) {
        bPromptHovered = bHovered;
        pPrompt->showFrame( bHovered ? "in" : "out", kPromptGlowClip, true );
    }
    if ( bHovered && bPressed ) {
        bPromptClicked = true;
        gpFlash->getFlashSound()->playFrontEndSound( "valid", 0, false );
    }
}

bool MngCustomRace::layoutHelpBar( FlashPlayer *pPrompt,
                                   const bool bWithEntry ) {
    FlashPlayer *pChallenge = gpFlash->getFlashPlayer( kChallengeMovieName );
    char helpState[64] = {};
    if ( pChallenge == nullptr ||
         !pChallenge->getVariableAsString( kHelpStateVariable, helpState ) ||
         strcmp( helpState, kSoloHelpState ) != 0 ||
         !IsSoloHelpBarPlaced( pChallenge ) ) {
        return false;
    }

    // Same gap between the entries and on both sides of the screen, with or
    // without the Custom Race entry (and TEST RUN)
    const bool bPromptEntry = bWithEntry && pPrompt != nullptr;
    float totalWidth = bPromptEntry ? kPromptWidth : 0.0f;
    int32_t numEntries = bPromptEntry ? 1 : 0;
    bool bShown[std::size( kSoloHelpEntries )] = {};
    for ( size_t i = 0; i < std::size( kSoloHelpEntries ); i++ ) {
        bShown[i] = IsHelpBarEntryShown( pChallenge, kSoloHelpEntries[i] );
        if ( bShown[i] ) {
            totalWidth += kSoloHelpEntries[i].Width;
            numEntries++;
        }
    }
    const float gap =
        std::max( kStageWidth - totalWidth, 0.0f ) / float( numEntries + 1 );

    // '/help' space
    float left = gap - kHelpOriginX;
    if ( bPromptEntry ) {
        pPrompt->setClipProperty(
            kPromptClip, eFlashProperty::FP_X,
            ( left - kPromptLeftFromOrigin + kHelpOriginX ) / 20.0f );
        left += kPromptWidth + gap;
    }

    for ( size_t i = 0; i < std::size( kSoloHelpEntries ); i++ ) {
        const HelpBarEntry &entry = kSoloHelpEntries[i];
        if ( !bShown[i] ) {
            MoveHelpBarEntry( pChallenge, entry, 0.0f, false );
            continue;
        }
        MoveHelpBarEntry(
            pChallenge, entry,
            left - entry.LeftFromAnchor - entry.pObjects[0].RetailX, true );
        left += entry.Width + gap;
    }
    return true;
}

OptionsRow MngCustomRace::makeToggleRow( const ePortString label,
                                         bool *pValue ) {
    OptionsRow row;
    row.Type = eOptionsRowType::ORT_Arrows;
    row.GetLabel = [label]() { return std::string( GetPortString( label ) ); };
    row.GetValue = [pValue]() {
        return std::string(
            GetPortString( *pValue ? PS_ModEnabled : PS_ModDisabled ) );
    };
    row.Step = [pValue]( int32_t ) { *pValue = !*pValue; };
    return row;
}

std::vector<OptionsTab> MngCustomRace::buildTabs() {
    std::vector<OptionsRow> rows;

    if ( CustomRace::IsGameTypeSelectable( editSettings ) ) {
        OptionsRow typeRow;
        typeRow.Type = eOptionsRowType::ORT_Arrows;
        typeRow.GetLabel = []() {
            return std::string( GetPortString( PS_CustomRaceEventType ) );
        };
        typeRow.GetValue = [this]() {
            return CustomRace::GetGameTypeName( editSettings.GameType );
        };
        typeRow.Step = [this]( int32_t ) {
            editSettings.GameType =
                ( editSettings.GameType == EventParameters::EGT_Race )
                    ? EventParameters::EGT_TimeAttack
                    : EventParameters::EGT_Race;
        };
        rows.push_back( typeRow );
    }

    OptionsRow classRow;
    classRow.Type = eOptionsRowType::ORT_Arrows;
    classRow.GetLabel = []() {
        return std::string( GetPortString( PS_CustomRaceVehicleClass ) );
    };
    classRow.GetValue = [this]() {
        return CustomRace::GetVehicleClassName( editSettings.VehicleClass );
    };
    classRow.Step = [this]( int32_t direction ) {
        editSettings.VehicleClass = ( editSettings.VehicleClass + direction +
                                      CustomRace::kNumVehicleClasses ) %
                                    CustomRace::kNumVehicleClasses;
    };
    rows.push_back( classRow );

    if ( editSettings.bCircuit ) {
        OptionsRow lapsRow;
        lapsRow.Type = eOptionsRowType::ORT_Arrows;
        lapsRow.GetLabel = []() {
            return std::string( GetPortString( PS_CustomRaceLaps ) );
        };
        lapsRow.GetValue = [this]() {
            return std::to_string( editSettings.NumLaps );
        };
        lapsRow.Step = [this]( int32_t direction ) {
            editSettings.NumLaps =
                std::clamp( editSettings.NumLaps + direction,
                            CustomRace::kMinLaps, CustomRace::kMaxLaps );
        };
        rows.push_back( lapsRow );
    }

    if ( CustomRace::IsGameTypeSelectable( editSettings ) ) {
        OptionsRow opponentsRow;
        opponentsRow.Type = eOptionsRowType::ORT_Arrows;
        opponentsRow.GetLabel = []() {
            return std::string( GetPortString( PS_CustomRaceOpponents ) );
        };
        opponentsRow.GetValue = [this]() {
            return std::to_string( editSettings.NumOpponents );
        };
        opponentsRow.Step = [this]( int32_t direction ) {
            editSettings.NumOpponents = std::clamp(
                editSettings.NumOpponents + direction,
                CustomRace::kMinOpponents, CustomRace::kMaxOpponents );
        };
        opponentsRow.IsEnabled = [this]() {
            return editSettings.GameType == EventParameters::EGT_Race;
        };
        rows.push_back( opponentsRow );
    }

    rows.push_back(
        makeToggleRow( PS_CustomRaceTraffic, &editSettings.bTraffic ) );
    rows.push_back( makeToggleRow( PS_CustomRaceCops, &editSettings.bCops ) );

    OptionsTab tab;
    tab.Label = GetPortString( PS_CustomRace );
    tab.Rows = std::move( rows );

    std::vector<OptionsTab> tabs;
    tabs.push_back( std::move( tab ) );
    return tabs;
}
