#include "shared.h"
#include "custom_race.h"

#include "core/hash/tdu_concat.h"
#include "database/gs_database.h"
#include "database/port_strings.h"
#include "flash/flash_callbacks_register.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/implementation/flash_sprite.h"
#include "flash/movie_player.h"
#include "game/gm_base.h"
#include "game/mng_hud.h"
#include "render/draw_list.h"
#include "game/scenaric/event_parameters.h"
#include "game/vehicle/car_desc.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_ranking.h"
#include "system/mng_opentdu_options.h"
#include "system/options_widget_page.h"
#include "tdu_instance.h"

namespace CustomRace {
static constexpr int32_t kGoldCup = 1;

// GameParameterVehicleRestriction value (eOpponentRestriction)
static constexpr int32_t kRestrictionCategory = 3;
// GameParameterChoice values of the vehicle type parameters
static constexpr int32_t kVehicleTypeCars = 1;
static constexpr int32_t kVehicleTypeBikes = 2;

// Game mode names (GMLobby::refreshChallengeInfos), by game type
static constexpr uint64_t kGameModeHashcodes[4] = { 0x340be70, 0x35000b0,
                                                    0x35f42f0, 0x36e8530 };
// Car classes names are in the same database as the category choices
static constexpr uint32_t kVehicleClassDatabase = 1;

static Settings gSettings;
static bool gbActive = false;
static bool gbMissionCustom = false;
static int32_t gMissionGameType = -1;

static Settings gEditSettings;
static std::function<void( bool, const Settings & )> gOnClose;
static Material *gpMenuPicture = nullptr;

static constexpr const char *kOptionsMovieName = "OPENTDU";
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

static constexpr const char *kPromptMovieName = "CRPROMPT";
static constexpr const char *kPromptClip = "/custom_race";
static constexpr const char *kPromptLabelVariable = "/:m_ChangeVehicle";

static bool IsSupportedGameType( const int32_t gameType ) {
    return gameType == EventParameters::EGT_TimeAttack ||
           gameType == EventParameters::EGT_Speed ||
           gameType == EventParameters::EGT_Race;
}

static bool IsGameTypeSelectable( const Settings &settings ) {
    return settings.OriginalGameType == EventParameters::EGT_TimeAttack ||
           settings.OriginalGameType == EventParameters::EGT_Race;
}

static uint64_t GetVehicleClassHashcode( const int32_t vehicleClass ) {
    if ( vehicleClass < kNumCarClasses ) {
        return kGameParameterCarCategoryOptions[vehicleClass];
    }
    return kGameParameterBikeCategoryOptions[vehicleClass - kNumCarClasses];
}

static int32_t FindVehicleClass( const uint64_t groupHashcode ) {
    for ( int32_t i = 0; i < kNumVehicleClasses; i++ ) {
        if ( GetVehicleClassHashcode( i ) == groupHashcode ) {
            return i;
        }
    }
    return -1;
}

static int32_t GetCurrentCarVehicleClass() {
    const CarDesc *pCar = gpPlayerData->getCurrentCar();
    if ( pCar == nullptr ) {
        return -1;
    }
    DBEntryCarPhysicsData *pEntry =
        gpDatabase->getCarDBEntry( int32_t( pCar->getCarConfigID() ) );
    if ( pEntry == nullptr ) {
        return -1;
    }
    return FindVehicleClass(
        gpDatabase->getGameDB().Databases[1].getHashcodeForPointer(
            pEntry->CarGroup.pAsRawPointer ) );
}

std::string GetGameTypeName( const int32_t gameType ) {
    if ( gameType < 0 || gameType >= int32_t( std::size( kGameModeHashcodes ) ) ) {
        return "";
    }
    const char *pName =
        gpDatabase->getStringByHashcode( 0, kGameModeHashcodes[gameType] );
    return ( pName != nullptr ) ? pName : "";
}

static std::string GetVehicleClassName( const int32_t vehicleClass ) {
    const char *pName = gpDatabase->getStringByHashcode(
        kVehicleClassDatabase, GetVehicleClassHashcode( vehicleClass ) );
    return ( pName != nullptr ) ? pName : "";
}

// Single class restriction, for the player or the opponents
static void ApplyVehicleClass( GameParameterChoice &vehicleType,
                               GameParameterVehicleRestriction &restriction,
                               const int32_t vehicleClass ) {
    const bool bBike = vehicleClass >= kNumCarClasses;
    vehicleType.setValue( bBike ? kVehicleTypeBikes : kVehicleTypeCars,
                          false );
    // Refreshes the category choice (its options follow the vehicle type)
    restriction.setValue( kRestrictionCategory, true );

    GameParameterChoice &category = restriction.getCategory();
    if ( bBike ) {
        category.setupOptions( 0, kNumVehicleClasses - kNumCarClasses - 1,
                               vehicleClass - kNumCarClasses,
                               kGameParameterBikeCategoryOptions );
    } else {
        category.setupOptions( 0, kNumCarClasses - 1, vehicleClass,
                               kGameParameterCarCategoryOptions );
    }
}

// Traffic or cops; an event without them has no density either, -1 is the
// one of the world zones (as in free ride)
static void ApplyToggle( GameParameterBool &toggle,
                         GameParameterLevel &density,
                         const bool bEnabled ) {
    toggle.setValue( bEnabled ? 1 : 0, false );
    if ( bEnabled && density.getValue() == 0 ) {
        density.setValue( -1, false );
    }
}

uint64_t GetSpotHashcode( const char *pRequestedName ) {
    if ( pRequestedName == nullptr || *pRequestedName == '\0' ) {
        return 0ull;
    }
    return TestDriveConcatToString8( pRequestedName );
}

bool IsAvailable( const uint64_t spotHashcode,
                  EventParameters &eventParameters ) {
    if ( spotHashcode == 0ull || gpPlayerData == nullptr ||
         gpPlayerData->getLoadedSave() == nullptr ) {
        return false;
    }
    if ( eventParameters.getSpotType() != EventParameters::EST_Solo ) {
        return false;
    }

    const int32_t gameType = IsActive( spotHashcode )
                                 ? gSettings.OriginalGameType
                                 : eventParameters.getGameType();
    if ( !IsSupportedGameType( gameType ) ) {
        return false;
    }

    return gpPlayerData->getLoadedSave()->getRanking()->getChallengeResult(
               spotHashcode ) == kGoldCup;
}

bool IsActive( const uint64_t spotHashcode ) {
    return gbActive && spotHashcode != 0ull &&
           gSettings.SpotHashcode == spotHashcode;
}

const Settings &GetSettings() { return gSettings; }

Settings CreateSettings( const uint64_t spotHashcode,
                         EventParameters &eventParameters ) {
    Settings settings;
    settings.SpotHashcode = spotHashcode;
    settings.OriginalGameType = eventParameters.getGameType();
    settings.bCircuit = eventParameters.getLoop().getValue() >= 1;
    settings.GameType = settings.OriginalGameType;

    // The original class when the event has one, else the current car's
    int32_t vehicleClass = -1;
    GameParameterVehicleRestriction &restriction =
        eventParameters.getVehicleRestriction();
    if ( int32_t( restriction.getValue() ) == kRestrictionCategory ) {
        vehicleClass = FindVehicleClass(
            restriction.getCategory().getSelectedOption() );
    }
    if ( vehicleClass < 0 ) {
        vehicleClass = GetCurrentCarVehicleClass();
    }
    settings.VehicleClass = std::max( vehicleClass, 0 );

    // 0 laps is the endless (elimination) race
    const int32_t numLaps = int32_t( eventParameters.getNumLaps().getValue() );
    settings.NumLaps =
        ( numLaps <= 0 ) ? 3 : std::clamp( numLaps, kMinLaps, kMaxLaps );
    settings.NumOpponents =
        std::clamp( int32_t( eventParameters.getNumOpponents().getValue() ),
                    kMinOpponents, kMaxOpponents );
    settings.bTraffic =
        eventParameters.getTraffic().getValue() != 0 &&
        eventParameters.getTrafficDensity().getValue() != 0;
    settings.bCops = eventParameters.getCops().getValue() != 0 &&
                     eventParameters.getCopsDensity().getValue() != 0;
    return settings;
}

void Activate( const Settings &settings ) {
    gSettings = settings;
    gbActive = true;
}

void Deactivate() {
    gbActive = false;
    gSettings = Settings();
}

void Apply( EventParameters &eventParameters ) {
    if ( !gbActive ) {
        return;
    }

    if ( IsGameTypeSelectable( gSettings ) ) {
        eventParameters.getGameTypeParameter().setValue( gSettings.GameType,
                                                         false );
    }

    ApplyVehicleClass( eventParameters.getVehicleType(),
                       eventParameters.getVehicleRestriction(),
                       gSettings.VehicleClass );
    ApplyVehicleClass( eventParameters.getOpponentVehicleType(),
                       eventParameters.getOpponentRestriction(),
                       gSettings.VehicleClass );
    eventParameters.getLevel().setValue( 0, false );
    // The original time limit is for the original route, laps and class
    eventParameters.getCountdownMode().setValue( 0, false );

    if ( gSettings.bCircuit ) {
        eventParameters.getNumLaps().setValue( gSettings.NumLaps, false );
    }
    if ( gSettings.GameType == EventParameters::EGT_Race ) {
        eventParameters.getNumOpponents().setValue( gSettings.NumOpponents,
                                                    false );
    }
    ApplyToggle( eventParameters.getTraffic(),
                 eventParameters.getTrafficDensity(), gSettings.bTraffic );
    ApplyToggle( eventParameters.getCops(), eventParameters.getCopsDensity(),
                 gSettings.bCops );

    // Time trials give no medal, hence no reward
    if ( gSettings.GameType == EventParameters::EGT_TimeAttack ) {
        eventParameters.getRewardMoney().setValue( 0, false );
    }
}

void ResetMission() {
    gbMissionCustom = false;
    gMissionGameType = -1;
}

void OnMissionEventLoaded( EventParameters &eventParameters ) {
    gbMissionCustom =
        eventParameters.getSource() == EventParameters::ES_IGEFile &&
        IsActive( GetSpotHashcode( eventParameters.getRequestedName() ) );
    gMissionGameType = -1;
    if ( !gbMissionCustom ) {
        return;
    }

    Apply( eventParameters );
    gMissionGameType = eventParameters.getGameType();
}

bool IsMissionCustom() { return gbMissionCustom; }

int32_t GetMissionGameType() { return gMissionGameType; }

static OptionsRow MakeToggleRow( const ePortString label, bool *pValue ) {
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

static std::vector<OptionsTab> BuildMenuTabs() {
    std::vector<OptionsRow> rows;

    if ( IsGameTypeSelectable( gEditSettings ) ) {
        OptionsRow typeRow;
        typeRow.Type = eOptionsRowType::ORT_Arrows;
        typeRow.GetLabel = []() {
            return std::string( GetPortString( PS_CustomRaceEventType ) );
        };
        typeRow.GetValue = []() {
            return GetGameTypeName( gEditSettings.GameType );
        };
        typeRow.Step = []( int32_t ) {
            gEditSettings.GameType =
                ( gEditSettings.GameType == EventParameters::EGT_Race )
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
    classRow.GetValue = []() {
        return GetVehicleClassName( gEditSettings.VehicleClass );
    };
    classRow.Step = []( int32_t direction ) {
        gEditSettings.VehicleClass =
            ( gEditSettings.VehicleClass + direction + kNumVehicleClasses ) %
            kNumVehicleClasses;
    };
    rows.push_back( classRow );

    if ( gEditSettings.bCircuit ) {
        OptionsRow lapsRow;
        lapsRow.Type = eOptionsRowType::ORT_Arrows;
        lapsRow.GetLabel = []() {
            return std::string( GetPortString( PS_CustomRaceLaps ) );
        };
        lapsRow.GetValue = []() {
            return std::to_string( gEditSettings.NumLaps );
        };
        lapsRow.Step = []( int32_t direction ) {
            gEditSettings.NumLaps = std::clamp(
                gEditSettings.NumLaps + direction, kMinLaps, kMaxLaps );
        };
        rows.push_back( lapsRow );
    }

    if ( IsGameTypeSelectable( gEditSettings ) ) {
        OptionsRow opponentsRow;
        opponentsRow.Type = eOptionsRowType::ORT_Arrows;
        opponentsRow.GetLabel = []() {
            return std::string( GetPortString( PS_CustomRaceOpponents ) );
        };
        opponentsRow.GetValue = []() {
            return std::to_string( gEditSettings.NumOpponents );
        };
        opponentsRow.Step = []( int32_t direction ) {
            gEditSettings.NumOpponents =
                std::clamp( gEditSettings.NumOpponents + direction,
                            kMinOpponents, kMaxOpponents );
        };
        opponentsRow.IsEnabled = []() {
            return gEditSettings.GameType == EventParameters::EGT_Race;
        };
        rows.push_back( opponentsRow );
    }

    rows.push_back(
        MakeToggleRow( PS_CustomRaceTraffic, &gEditSettings.bTraffic ) );
    rows.push_back( MakeToggleRow( PS_CustomRaceCops, &gEditSettings.bCops ) );

    OptionsTab tab;
    tab.Label = GetPortString( PS_CustomRace );
    tab.Rows = std::move( rows );

    std::vector<OptionsTab> tabs;
    tabs.push_back( std::move( tab ) );
    return tabs;
}

static void DrawMenuPicture( FlashRECT * /*pViewport*/,
                             float /*depth*/,
                             DrawList *pDrawList,
                             void * /*pUserData*/,
                             FlashResource *pResource,
                             const char * /*pClipName*/ ) {
    if ( gpMenuPicture == nullptr || !IsMenuOpen() ) {
        return;
    }

    FlashPlayer *pPlayer = gpFlash->getFlashPlayer( kOptionsMovieName );
    FlashClip area;
    if ( pPlayer == nullptr ||
         !pPlayer->getClipPlayer( kPictureAreaPath, &area ) ) {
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

    pDrawList->setActiveMaterial( gpMenuPicture );
    pDrawList->setDiffuse( 0, 0xffffffffu );
    DrawGaugeQuad( 0.0f, 0.0f, 1.0f, 1.0f, left, top, right, bottom,
                   pResource );
}

static void SetMenuPicture( Material *pPicture ) {
    gFlashCallbacksRegister.removeAllSynonyms( &DrawMenuPicture );
    gpMenuPicture = pPicture;
    if ( pPicture != nullptr ) {
        gFlashCallbacksRegister.add( kPictureAreaName, &DrawMenuPicture,
                                     nullptr );
    }
}

void OpenMenu( const Settings &settings,
               Material *pPicture,
               std::function<void( bool, const Settings & )> &&onClose,
               const char *pBlockedMovie ) {
    if ( gpOpenTDUOptions == nullptr || gpOpenTDUOptions->isOpen() ) {
        return;
    }

    gEditSettings = settings;
    gOnClose = std::move( onClose );
    SetMenuPicture( pPicture );

    gpOpenTDUOptions->openExternalPage(
        GetPortString( PS_CustomRace ),
        []( OptionsWidgetPage &page ) {
            const auto close = []( const bool bValidated ) {
                SetMenuPicture( nullptr );
                std::function<void( bool, const Settings & )> onClose =
                    std::move( gOnClose );
                gOnClose = nullptr;
                if ( onClose ) {
                    onClose( bValidated, gEditSettings );
                }
            };
            page.open(
                BuildMenuTabs(), [close]() { close( true ); },
                [close]() { close( false ); } );
        },
        pBlockedMovie );
}

bool IsMenuOpen() {
    return gpOpenTDUOptions != nullptr && gpOpenTDUOptions->isOpen();
}

void RegisterPromptMovie() {
    if ( gpFlash == nullptr ) {
        return;
    }

    static bool bRegistered = false;
    if ( bRegistered ) {
        return;
    }
    bRegistered = true;

    FlashMovie movie;
    movie.Filename = kPromptMovieName;
    movie.GameMode = GM_Lobby;
    movie.MaxNumVars = 64;
    movie.NumDrawListStrips = 256;
    movie.NumDrawListVertices = 4096;
    // Generated there by AssetExtractor::BuildGeneratedMovies
    movie.RootPath = "opentdu_data/flash/";
    gpFlash->pushMovie( movie );
}

bool ShowPrompt( const bool bVisible, const bool bActive ) {
    // The lobby keeps ticking for a while once the mission is requested
    if ( gpTestDriveInstance->getActiveGameMode() != GM_Lobby ) {
        return true;
    }

    FlashPlayer *pPlayer = gpFlash->getFlashPlayer( kPromptMovieName );
    if ( pPlayer == nullptr ) {
        return false;
    }

    // GMLobby::reset pauses every lobby movie but CHALLENG (a paused movie is
    // neither ticked nor drawn)
    uint32_t levelIndex = 0u;
    uint32_t movieIndex = 0u;
    if ( gpFlash->getFlashMovieIndex( &levelIndex, &movieIndex,
                                      kPromptMovieName ) ) {
        MoviePlayer *pMovie = gpFlash->getMoviePlayer( int32_t( levelIndex ),
                                                       int32_t( movieIndex ) );
        if ( pMovie != nullptr ) {
            pMovie->IsMoviePaused &= ~2;
        }
    }

    FlashClip clip;
    if ( !pPlayer->getClipPlayer( kPromptClip, &clip ) ||
         clip.pSprite == nullptr ) {
        return false;
    }

    if ( bVisible ) {
        pPlayer->setVariableValueNonLinked(
            kPromptLabelVariable,
            GetPortString( bActive ? PS_CustomRaceHelpActive
                                   : PS_CustomRace ) );
    }
    clip.setProperty( eFlashProperty::FP_Visible, bVisible );
    gpFlash->setMovieDrawnOnTop( kPromptMovieName, bVisible );
    return true;
}
} // namespace CustomRace
