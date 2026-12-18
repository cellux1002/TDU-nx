#include "shared.h"
#include "opentdu_settings.h"

#include "core/arg_parser.h"
#include "core/format.h"
#include "filesystem/gs_file.h"
#include "game/first_person_mode.h"
#include "game/vehicle/vehicle_base.h"
#include "input/input_templates.h"
#include "gs_timer.h"
#include "online/p2p_limits.h"
#include "player_data/gs_playerdata.h"
#include "player_data/user_profile.h"
#include "render/ed_render.h"
#include "render/gs_render.h"
#include "render/mng_env_map.h"
#include "render/postfx/effects/postfx_hdri.h"
#include "render/render_buckets.h"
#include "render/render_device.h"
#include "system/ed_sys.h"
#include "system/mng_options.h"

#include "config/gs_config.h"

#include <algorithm>

static constexpr const char *kSettingsFilename = "OpenTDU.ini";

static int32_t gProfileMaxVisiblePlayers = kP2PMaxPlayers;
static bool gbSwapGearButtons = false;
static float gRenderScale = 1.0f;

// Profile value kept while -maxfps overrides it, so saving does not persist the
// command line value
static int32_t gProfileMaxFrameRate = 0;

static bool gbHDROutput = false;
static float gHDRPaperWhiteNits = kDefaultHDRPaperWhiteNits;
static float gHDRPeakNits = kAutoHDRPeakNits;
static float gHDRHighlightStrength = kDefaultHDRHighlightStrength;

static bool gbGraphicsResetPending = false;
static CmdLineArg CmdLineArgSafeMode( "safemode", []( const char * ) {
    gbGraphicsResetPending = true;
} );

static constexpr const char *kDisplayModeNames[int32_t(
    eDisplayMode::DM_Count )] = { "Windowed", "Fullscreen", "Borderless" };
static constexpr const char *kDrawDistanceNames[DD_Count] = { "Low", "Default",
                                                              "High", "Ultra" };

static bool GetSettingsPath( std::filesystem::path &outPath,
                             const char *pProfileName = nullptr ) {
    const std::string profileName =
        ( pProfileName != nullptr && pProfileName[0] != '\0' )
            ? std::string( pProfileName )
            : gUserProfileRegister.getActiveProfileName();
    if ( gpFile == nullptr || profileName.empty() ) {
        return false;
    }

    outPath = std::filesystem::path( gpFile->getSaveFolder() );
    outPath /= "savegame";
    outPath /= profileName;
    outPath /= kSettingsFilename;
    return true;
}

static void ApplySetting( const std::string &key, const std::string &value ) {
    if ( StringCmpI( key.c_str(), "DisplayMode" ) == 0 ) {
        for ( int32_t i = 0; i < int32_t( eDisplayMode::DM_Count ); i++ ) {
            if ( StringCmpI( value.c_str(), kDisplayModeNames[i] ) == 0 ) {
                ApplyDisplayMode( eDisplayMode( i ) );
                return;
            }
        }
        OTDU_LOG_WARN( "%s: unknown display mode '%s'\n", kSettingsFilename,
                       value.c_str() );
    } else if ( StringCmpI( key.c_str(), "MaxFrameRate" ) == 0 ) {
        gProfileMaxFrameRate = std::max( atoi( value.c_str() ), 0 );
        if ( !IsMaxFrameRateForced() ) {
            SetMaxFrameRate( gProfileMaxFrameRate );
        }
    } else if ( StringCmpI( key.c_str(), "DenseReflections" ) == 0 ) {
        gbDebugEnvMapDenseReflection = atoi( value.c_str() ) != 0;
    } else if ( StringCmpI( key.c_str(), "SmoothLOD" ) == 0 ) {
        gbLODCrossfade = atoi( value.c_str() ) != 0;
    } else if ( StringCmpI( key.c_str(), "DrawDistance" ) == 0 ||
                StringCmpI( key.c_str(), "NightLights" ) == 0 ) {
        // NightLights: same levels, written before the draw distance setting
        for ( int32_t i = 0; i < int32_t( DD_Count ); i++ ) {
            if ( StringCmpI( value.c_str(), kDrawDistanceNames[i] ) == 0 ) {
                SetDrawDistance( eDrawDistance( i ) );
                return;
            }
        }
        OTDU_LOG_WARN( "%s: unknown draw distance '%s'\n", kSettingsFilename,
                       value.c_str() );
    } else if ( StringCmpI( key.c_str(), "CalibratedCustomPaint" ) == 0 ) {
        VehicleBase::bCalibratedDeluxePaint = atoi( value.c_str() ) != 0;
    } else if ( StringCmpI( key.c_str(), "MaxVisiblePlayers" ) == 0 ) {
        gProfileMaxVisiblePlayers =
            std::clamp( atoi( value.c_str() ), 0, kP2PMaxPlayers );
    } else if ( StringCmpI( key.c_str(), "AlwaysWalkInInteriors" ) == 0 ) {
        FirstPersonMode::bAlwaysWalk = atoi( value.c_str() ) != 0;
    } else if ( StringCmpI( key.c_str(), "SwapGearButtons" ) == 0 ) {
        gbSwapGearButtons = atoi( value.c_str() ) != 0;
    } else if ( StringCmpI( key.c_str(), "RenderScale" ) == 0 ) {
        gRenderScale = std::clamp( float( atof( value.c_str() ) ), 0.5f, 1.0f );
    } else if ( StringCmpI( key.c_str(), "SoftHighlights" ) == 0 ) {
        gbSoftHighlights = atoi( value.c_str() ) != 0;
    } else if ( StringCmpI( key.c_str(), "HDRHighlights" ) == 0 ) {
        gHDRHighlightStrength = float( atof( value.c_str() ) );
    } else if ( StringCmpI( key.c_str(), "HDRPeak" ) == 0 ) {
        gHDRPeakNits = ( StringCmpI( value.c_str(), "Auto" ) == 0 )
                           ? kAutoHDRPeakNits
                           : float( atof( value.c_str() ) );
    } else if ( StringCmpI( key.c_str(), "HDROutput" ) == 0 ) {
        gbHDROutput = atoi( value.c_str() ) != 0;
    } else if ( StringCmpI( key.c_str(), "HDRPaperWhite" ) == 0 ) {
        gHDRPaperWhiteNits = float( atof( value.c_str() ) );
    } else if ( StringCmpI( key.c_str(), "VSync" ) == 0 ) {
        if ( gpRender != nullptr && gpConfig != nullptr ) {
            gpRender->setVSyncMode(
                ( atoi( value.c_str() ) != 0 )
                    ? eVSyncMode( Clamp( gpConfig->NbVBL, 1, 4 ) )
                    : eVSyncMode::VSM_Immediate );
        }
    } else {
        InputTemplates::ParseSetting( key, value );
    }
}

static void ApplyLowestGraphicsSettings() {
    ApplyDisplayMode( eDisplayMode::DM_Windowed );
    SetDrawDistance( DD_Low );
    gbDebugEnvMapDenseReflection = false;
    gbLODCrossfade = false;
    gbHDROutput = false;
    gbSoftHighlights = false;

    // Applied by the login (ApplySavedVideoSettings)
    LocalPlayerData &localPlayerData = gpPlayerData->getLocalPlayerData();
    localPlayerData.AntiAliasing = eAntiAliasingMethod::AAM_Disabled;
    localPlayerData.bHDREnabled = false;
    if ( gpRender != nullptr ) {
        gpRender->setLODQuality( 0u );
    } else {
        localPlayerData.LODQuality = 0u;
    }
}

namespace OpenTDUSettings {
    void Load() {
        std::filesystem::path settingsPath;
        if ( !GetSettingsPath( settingsPath ) ) {
            return;
        }

        gProfileMaxFrameRate = IsMaxFrameRateForced() ? 0 : GetMaxFrameRate();
        SetDrawDistance( DD_Low );
        VehicleBase::bCalibratedDeluxePaint = false;
        FirstPersonMode::bAlwaysWalk = false;
        gbSwapGearButtons = false;
        gRenderScale = 1.0f;
        gProfileMaxVisiblePlayers = kP2PMaxPlayers;
        InputTemplates::ResetSettings();
        gbHDROutput = false;
        gHDRPaperWhiteNits = kDefaultHDRPaperWhiteNits;
        gHDRPeakNits = kAutoHDRPeakNits;
        gHDRHighlightStrength = kDefaultHDRHighlightStrength;
        gbSoftHighlights = false;

        std::ifstream stream( settingsPath );
        const bool bHasSettingsFile = stream.is_open();
        const bool bGraphicsReset = gbGraphicsResetPending;

        const eVSyncMode vsyncModeBeforeLoad = ( gpRender != nullptr )
                                                   ? gpRender->getVSyncMode()
                                                   : eVSyncMode::VSM_Immediate;

        std::string line;
        while ( bHasSettingsFile && std::getline( stream, line ) ) {
            const size_t comment = line.find_first_of( ";#" );
            if ( comment != std::string::npos ) {
                line.erase( comment );
            }

            const size_t equals = line.find( '=' );
            if ( equals == std::string::npos ) {
                continue;
            }

            ApplySetting( TrimWhitespace( line.substr( 0, equals ) ),
                          TrimWhitespace( line.substr( equals + 1 ) ) );
        }
        stream.close();

        if ( bGraphicsReset ) {
            ApplyLowestGraphicsSettings();
        }

        // Applied once so that resetting the defaults does not recreate the
        // swapchain
        gEdRender.pRenderDevice->setHDROutput( gbHDROutput,
                                               gHDRPaperWhiteNits );
        gEdRender.pRenderDevice->setHDRPeakNits( gHDRPeakNits );
        gEdRender.pRenderDevice->setHDRHighlightStrength(
            gHDRHighlightStrength );

        if ( gpRender != nullptr && gpRender->isInitialized() ) {
            gpRender->setRenderScale( gRenderScale );
        }

        if ( bGraphicsReset ) {
            gbGraphicsResetPending = false;
            Save();
            OTDU_LOG_ALWAYS( "Safe mode: graphics settings reset to the lowest "
                             "values ('%s')\n",
                             settingsPath.u8string().c_str() );
        }

        if ( !bHasSettingsFile && !bGraphicsReset ) {
            return;
        }

        if ( gpRender != nullptr && gpRender->isInitialized() &&
             gpConfig != nullptr &&
             ( !gEdSys.isWindowStateApplied( gpConfig->FullscreenMode,
                                             bool( gpConfig->bWindowed ) ) ||
               gpRender->getVSyncMode() != vsyncModeBeforeLoad ) ) {
            gpRender->resize(
                gWindowWidth, gWindowHeight, uint32_t( gPickedRefreshRate ),
                gpRender->getAAMethod(), gpRender->isHDREnabled() );
        }
    }

    void Save() {
        std::filesystem::path settingsPath;
        if ( !GetSettingsPath( settingsPath ) ) {
            return;
        }

        std::error_code errorCode;
        std::filesystem::create_directories( settingsPath.parent_path(),
                                             errorCode );

        std::ofstream stream( settingsPath, std::ofstream::trunc );
        if ( !stream.is_open() ) {
            OTDU_LOG_ERROR( "Failed to write '%s'\n",
                            settingsPath.string().c_str() );
            return;
        }

        stream << "[Video]\n";
        stream << "DisplayMode = "
               << kDisplayModeNames[int32_t( GetActiveDisplayMode() )] << "\n";
        stream << "MaxFrameRate = "
               << ( IsMaxFrameRateForced() ? gProfileMaxFrameRate
                                           : GetMaxFrameRate() )
               << "\n";
        stream << "DenseReflections = "
               << ( gbDebugEnvMapDenseReflection ? 1 : 0 ) << "\n";
        stream << "DrawDistance = " << kDrawDistanceNames[GetDrawDistance()]
               << "\n";
        stream << "SmoothLOD = " << ( gbLODCrossfade ? 1 : 0 ) << "\n";
        stream << "CalibratedCustomPaint = "
               << ( VehicleBase::bCalibratedDeluxePaint ? 1 : 0 ) << "\n";
        if ( gpRender != nullptr ) {
            stream << "VSync = "
                   << ( gpRender->getVSyncMode() != eVSyncMode::VSM_Immediate
                            ? 1
                            : 0 )
                   << "\n";
        }

        stream << "HDROutput = "
               << ( gEdRender.pRenderDevice->isHDROutputEnabled() ? 1 : 0 )
               << "\n";
        stream << "HDRPaperWhite = "
               << gEdRender.pRenderDevice->getHDRPaperWhiteNits() << "\n";
        stream << "HDRPeak = ";
        if ( gEdRender.pRenderDevice->isHDRPeakAuto() ) {
            stream << "Auto\n";
        } else {
            stream << gEdRender.pRenderDevice->getHDRPeakNits() << "\n";
        }
        stream << "HDRHighlights = "
               << gEdRender.pRenderDevice->getHDRHighlightStrength() << "\n";
        stream << "SoftHighlights = " << ( gbSoftHighlights ? 1 : 0 ) << "\n";
        stream << "RenderScale = " << gRenderScale << "\n";

        stream << "[Gameplay]\n";
        stream << "AlwaysWalkInInteriors = "
               << ( FirstPersonMode::bAlwaysWalk ? 1 : 0 ) << "\n";
        stream << "SwapGearButtons = " << ( gbSwapGearButtons ? 1 : 0 )
               << "\n";

        stream << "[Online]\n";
        stream << "MaxVisiblePlayers = " << gProfileMaxVisiblePlayers << "\n";

        InputTemplates::WriteSettings( stream );
    }

    void LoadBootSettings( const char *pProfileName ) {
        std::filesystem::path settingsPath;
        if ( !GetSettingsPath( settingsPath, pProfileName ) ) {
            return;
        }
        std::ifstream stream( settingsPath );
        std::string line;
        while ( stream.is_open() && std::getline( stream, line ) ) {
            const size_t equals = line.find( '=' );
            if ( equals == std::string::npos ) {
                continue;
            }
            const std::string key = TrimWhitespace( line.substr( 0, equals ) );
            // DrawDistance: the level (far impostor field) loads before the
            // profile settings are applied
            if ( StringCmpI( key.c_str(), "MaxVisiblePlayers" ) == 0 ||
                 StringCmpI( key.c_str(), "DrawDistance" ) == 0 ||
                 StringCmpI( key.c_str(), "NightLights" ) == 0 ) {
                ApplySetting( key,
                              TrimWhitespace( line.substr( equals + 1 ) ) );
            }
        }
        if ( gbGraphicsResetPending ) {
            SetDrawDistance( DD_Low );
        }
        if ( !gbMaxVisiblePlayersFromCmdLine ) {
            gMaxVisiblePlayers = gProfileMaxVisiblePlayers;
        }
        OTDU_LOG_INFO( "Max visible players: %d (%s)\n", gMaxVisiblePlayers,
                       gbMaxVisiblePlayersFromCmdLine ? "command line"
                                                      : "profile" );
    }

    void RequestGraphicsReset() { gbGraphicsResetPending = true; }

    int32_t GetMaxVisiblePlayers() { return gProfileMaxVisiblePlayers; }

    void SetMaxVisiblePlayers( const int32_t value ) {
        gProfileMaxVisiblePlayers = std::clamp( value, 0, kP2PMaxPlayers );
    }

    bool GetSwapGearButtons() { return gbSwapGearButtons; }

    void SetSwapGearButtons( const bool bSwap ) { gbSwapGearButtons = bSwap; }

    float GetRenderScale() { return gRenderScale; }

    void SetRenderScale( const float scale ) {
        gRenderScale = std::clamp( scale, 0.5f, 1.0f );
        if ( gpRender != nullptr && gpRender->isInitialized() ) {
            gpRender->setRenderScale( gRenderScale );
        }
    }
} // namespace OpenTDUSettings
