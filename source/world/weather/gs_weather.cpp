#include "shared.h"
#include "gs_weather.h"
#include "render/gs_render.h"
#include "render/text_renderer.h"
#include "world/world_listener.h"

#ifdef OTDU_USE_IMGUI
#include "world/mng_background.h"
#endif

#ifdef OTDU_USE_IMGUI
#include "imgui.h"
#endif

GSWeather *gpWeather = nullptr;

static constexpr const char *kDefaultWeatherCfgName = "DEFAULT";

static constexpr float kSunTintAmbientWeight = 1.0f; // FLOAT_00f4165c
static constexpr float kSunTintDiffuseWeight = 0.9f; // DAT_00f416a0
static constexpr float kSunTintMax = 1.0f;           // FLOAT_00f4165c
static constexpr float kSunTintScale = 255.0f;       // DAT_00f41688

ColorRGBA ComputeWeatherSunTintColor() {
    // FUN_00414380
    if ( gpWeather == nullptr ) {
        return gColorWhite;
    }

    const WeatherConfig &config = gpWeather->getActiveWeatherConfig();
    const Eigen::Vector4f sunAmbient = config.getSunAmbientColor();
    const Eigen::Vector4f sunDiffuse = config.getSunDiffuseColor();

    ColorRGBA color;
    for ( int32_t i = 0; i < 3; i++ ) {
        float channel = sunDiffuse[i] * kSunTintDiffuseWeight +
                        sunAmbient[i] * kSunTintAmbientWeight;
        if ( channel < 0.0f ) {
            channel = 0.0f;
        } else if ( channel > kSunTintMax ) {
            channel = kSunTintMax;
        }
        color[i] = static_cast<uint8_t>( channel * kSunTintScale );
    }
    color.A = 0xff;
    return color;
}

GSWeather::GSWeather()
    : GameSystem(),
      bEnabled( true ),
      bFreezeTime( false ),
      bUpdateTimerEnabled( false ),
      bDirtyConfig( true ),
      bDisplayWeatherInfo( false ),
      todInterpolationCoeff( 0.0f ),
      timeScale( 50.0f ),
      currentTimeOfDay( 0u ),
      defaultWeatherConfig( WeatherConfig::kDefaultName ),
      defaultHDRWeatherConfig( WeatherConfig::kDefaultNameHDR, true ),
      pDefaultWeatherDesc( nullptr ),
      pCurrentWeatherDesc( nullptr ),
      timeRefreshInterval{ 0.0f, 30.0f, 0.0f },
      pUpdateConfigCallback( nullptr ),
      pUpdateHDRConfigCallback( nullptr ) {
    // FUN_007d14d0
    OTDU_ASSERT( gpWeather == nullptr );
    gpWeather = this;

    gameModeWeatherDescs.resize( 32 );

    registerConfig( &defaultWeatherConfig );
    registerConfig( &defaultHDRWeatherConfig );

    defaultWeatherDesc.setName( kDefaultWeatherCfgName );
    registerDesc( &defaultWeatherDesc );
    defaultWeatherDesc.registerStaticConfigs( kDefaultWeatherCfgName, "" );

    defaultWeatherDescName = kDefaultWeatherCfgName;
    pDefaultWeatherDesc = &defaultWeatherDesc;
    pCurrentWeatherDesc = &defaultWeatherDesc;

    computePeriodsStart();
    gustModifier.reset();

    activeWeatherConfig.setHDRConfig( &activeHDRIConfig );
    activeRandomizedWeatherConfig.setHDRConfig( &activeHDRIConfig );
}

GSWeather::~GSWeather() {
    // FUN_009ea920
    gpWeather = nullptr;
}

bool GSWeather::initialize( TestDriveGameInstance *pGameInstance ) {
    // FUN_007d1280
    this->pGameInstance = pGameInstance;
    bPaused = false;

    WeatherDesc *pDesc = getWeatherDescByName( defaultWeatherDescName.c_str() );
    if ( pDesc == nullptr ) {
        defaultWeatherDescName = kDefaultWeatherCfgName;
    }
    pDesc = getWeatherDescByName( defaultWeatherDescName.c_str() );
    pDefaultWeatherDesc = pDesc;

    todInterpolationCoeff = 0.0f;
    currentTimeOfDay = 0;
    bDirtyConfig = false;
    return true;
}

void GSWeather::tick( float totalTime, float deltaTime ) {
    // FUN_007d23f0
    bDirtyConfig = true;

    float advancedSecs = 0.0f;
    if ( !bFreezeTime && bEnabled ) {
        advancedSecs = currentTOD.Minutes * 60.0f + currentTOD.Hours * 3600.0f +
                       currentTOD.Seconds + timeScale * deltaTime;
        TimeOfDay::ToStdUnit( advancedSecs, currentTOD );
    }

    const int32_t newPeriod = getDayPeriodFromTOD( &currentTOD );
    int32_t nextPeriod = newPeriod + 1;
    if ( pCurrentWeatherDesc != nullptr &&
         newPeriod == pCurrentWeatherDesc->getNumDayPeriods() - 1 ) {
        nextPeriod = 0;
    }

    todInterpolationCoeff = computeDayPeriodInterpolationCoeff(
        nextPeriod, newPeriod, &currentTOD );

    const bool periodChanged = ( newPeriod != currentTimeOfDay );
    if ( periodChanged ) {
        currentTimeOfDay = newPeriod;
    }

    if ( !bFreezeTime ) {
        if ( periodChanged ) {
            updateActiveConfig();
            for ( auto *pListener : registeredListeners ) {
                pListener->onTimeOfDayChange( currentTimeOfDay );
            }
        }
        updateActiveConfig();
        for ( auto *pListener : registeredListeners ) {
            pListener->onWeatherConfigChange( &activeWeatherConfig );
        }
    }

    if ( bDisplayWeatherInfo ) {
        displayDebugInfos();
    }
}

static const char *FormatTimeOfDay( const TimeOfDay &tod ) {
    // FUN_007d0b80
    static char sTimeOfDayString[16]; // DAT_016a6a24
    snprintf( sTimeOfDayString, sizeof( sTimeOfDayString ), "%02d:%02d:%02d",
              static_cast<int32_t>( floorf( tod.Hours ) ),
              static_cast<int32_t>( floorf( tod.Minutes ) ),
              static_cast<int32_t>( floorf( tod.Seconds ) ) );
    return sTimeOfDayString;
}

void GSWeather::displayDebugInfos() {
    // FUN_007d1c90
    static constexpr uint32_t kTextX = 10;
    static constexpr size_t kLineLength = 0x100;

    char line[kLineLength] = {};
    auto printLine = [&]( const uint32_t y, const char *pFormat,
                          auto... args ) {
        snprintf( line, sizeof( line ), pFormat, args... );
        DrawDebugText( kTextX, y, line );
    };

    if ( bDirtyConfig ) {
        updateActiveConfig();
    }
    const WeatherConfig &config = activeWeatherConfig;

    DrawDebugText( kTextX, 0xfa, FormatTimeOfDay( currentTOD ) );
    DrawDebugText( kTextX, 0x109, "============ WEATHER SERVICE ============" );

    const char *pDescName = ( pCurrentWeatherDesc != nullptr )
                                ? pCurrentWeatherDesc->getName().c_str()
                                : "";
    const int32_t numDayPeriods = ( pCurrentWeatherDesc != nullptr )
                                      ? pCurrentWeatherDesc->getNumDayPeriods()
                                      : 0;
    printLine( 0x118, "Current weather desc      : %s", pDescName );
    printLine( 0x127, "Current day period          : %d/%d (%f)",
               currentTimeOfDay + 1, numDayPeriods,
               static_cast<double>( todInterpolationCoeff ) );
    printLine( 0x136, "Current weather config      : %s",
               config.getName().c_str() );

    const WeatherConfig *pPeriodConfig =
        getConfigForDayPeriod( currentTimeOfDay );
    const HDRIConfig *pHDRConfig =
        ( pPeriodConfig != nullptr ) ? pPeriodConfig->getHDRConfig() : nullptr;
    printLine( 0x145, "Current hdr config      : %s",
               ( pHDRConfig != nullptr ) ? pHDRConfig->Name.c_str() : "" );

    DrawDebugText( kTextX, 0x154, "================= LIGHT =================" );
    const Eigen::Vector4f ambient = config.getSunAmbientColor();
    const Eigen::Vector4f diffuse = config.getSunDiffuseColor();
    const Eigen::Vector4f specular = config.getSunSpecularColor();
    printLine( 0x163, "Ambient\t  : %f %f %f",
               static_cast<double>( ambient.x() ),
               static_cast<double>( ambient.y() ),
               static_cast<double>( ambient.z() ) );
    printLine( 0x172, "Diffuse\t  : %f %f %f",
               static_cast<double>( diffuse.x() ),
               static_cast<double>( diffuse.y() ),
               static_cast<double>( diffuse.z() ) );
    printLine( 0x181, "Specular : %f %f %f",
               static_cast<double>( specular.x() ),
               static_cast<double>( specular.y() ),
               static_cast<double>( specular.z() ) );

    DrawDebugText( kTextX, 0x190, "================= OCEAN =================" );
    printLine( 0x19f, "Amplitude : %f",
               static_cast<double>( config.getOceanAmplitude() ) );

    DrawDebugText( kTextX, 0x19f, "================== SUN ==================" );
    printLine( 0x1ae, "Dazzle Threshold   : %f ",
               static_cast<double>( config.getSunDazzleThreshold() ) );
    printLine( 0x1bd, "Dazzle Decrease Speed : %f ",
               static_cast<double>( config.getSunDazzleDecreaseSpeed() ) );

    DrawDebugText( kTextX, 0x1cc, "================== FOG ==================" );
    printLine( 0x1db, "[Start][End][Max] : [%f][%f][%f] ",
               static_cast<double>( config.getFogStart() ),
               static_cast<double>( config.getFogEnd() ),
               static_cast<double>( config.getFogMax() ) );
    // Retail prints the sun ambient blue as the third fog color component.
    printLine( 0x1ea, "Color : %f %f %f",
               static_cast<double>( config.getFogColor().x() ),
               static_cast<double>( config.getFogColor().y() ),
               static_cast<double>( ambient.z() ) );

    DrawDebugText( kTextX, 0x1f9, "================= CLOUDS ================" );
    const Eigen::Vector4f cloudsColor = config.getCloudsColor();
    printLine( 0x208, "[Cover][Sharpness] : [%f][%f] ",
               static_cast<double>( config.getCloudsCoverage() ),
               static_cast<double>( config.getCloudsSharpness() ) );
    printLine( 0x217, "Color : %f %f %f",
               static_cast<double>( cloudsColor.x() ),
               static_cast<double>( cloudsColor.y() ),
               static_cast<double>( cloudsColor.z() ) );
    printLine( 0x226, "[Alpha Start][Length] : [%f][%f]",
               static_cast<double>( config.getCloudsAlphaStart() ),
               static_cast<double>( config.getCloudsAlphaLength() ) );

    DrawDebugText( kTextX, 0x235, "================= WIND ================" );
    const Eigen::Vector4f windDirection = config.getWindDirection();
    printLine( 0x244, "[Wind Dir][Wind speed] : [%f %f ][%f] ",
               static_cast<double>( windDirection.x() ),
               static_cast<double>( windDirection.z() ),
               static_cast<double>( config.getWindSpeed() ) );

    Eigen::Vector4f noisePosition = Eigen::Vector4f::Zero(); // DAT_00fac360
    const Eigen::Vector3f perturbedDirection =
        config.getRandomizedWindDirection( 1.0f, noisePosition );
    const float perturbedSpeed = config.getTreeWindSpeed( 1.0f, noisePosition );
    printLine( 0x253, "[Wind Dir P][Wind speed P] : [%f %f ][%f] ",
               static_cast<double>( perturbedDirection.x() ),
               static_cast<double>( perturbedDirection.z() ),
               static_cast<double>( perturbedSpeed ) );

    if ( bDirtyConfig ) {
        updateActiveConfig();
    }
    const WeatherConfig &perturbedConfig = activeRandomizedWeatherConfig;
    const Eigen::Vector4f perturbedWind = perturbedConfig.getWindDirection();
    printLine( 0x262, "[Wind P Dir][Wind P speed] : [%f %f ][%f] ",
               static_cast<double>( perturbedWind.x() ),
               static_cast<double>( perturbedWind.z() ),
               static_cast<double>( perturbedConfig.getWindSpeed() ) );

    DrawDebugText( kTextX, 0x271, "================= FILTER ================" );
    const Eigen::Vector3f balance = config.getBalance();
    printLine(
        0x280, "[Contrast][Desaturation][Balance R;G;B] : [%f][%f][%f %f %f] ",
        static_cast<double>( config.getContrast() ),
        static_cast<double>( config.getDesaturation() ),
        static_cast<double>( balance.x() ), static_cast<double>( balance.y() ),
        static_cast<double>( balance.z() ) );

    DrawDebugText( kTextX, 0x28f,
                   "================= CAR DISPLAY ================" );
    printLine( 0x29e, "Global Factor : %f",
               static_cast<double>( perturbedConfig.getCarGlobalFactor() ) );
    printLine( 0x2ad, "[Lum Min][Lum Max] : [%f][%f]",
               static_cast<double>( perturbedConfig.getCarLumMin() ),
               static_cast<double>( perturbedConfig.getCarLumMax() ) );
    printLine( 0x2bc, "[Ambiant][Diffuse][Specular] Factor : [%f][%f][%f]",
               static_cast<double>( perturbedConfig.getCarAmbiantFactor() ),
               static_cast<double>( perturbedConfig.getCarDiffuseFactor() ),
               static_cast<double>( perturbedConfig.getCarSpecularFactor() ) );
    printLine(
        0x2cb, "[Reflection][ReflectionLum][CloudsGround] Factor : [%f][%f]",
        static_cast<double>( perturbedConfig.getCarReflectionFactor() ),
        static_cast<double>( perturbedConfig.getCarReflectionLum() ),
        static_cast<double>( perturbedConfig.getCarCloudsGroundFactor() ) );
}

void GSWeather::terminate() {
    // FUN_007d0e10
    for ( HDRIConfig *pConfig : registeredHDRIConfigs ) {
        if ( pConfig != nullptr ) {
            pConfig->~HDRIConfig();
            TestDrive::Free( pConfig );
        }
    }
    registeredHDRIConfigs.clear();

    // The first two configs (defaultWeatherConfig/defaultHDRWeatherConfig) and
    // the first desc (defaultWeatherDesc) are embedded in this instance; only
    // the entries registered by the config parser are heap allocated.
    for ( size_t i = 2; i < registeredWeatherConfigs.size(); i++ ) {
        WeatherConfig *pConfig = registeredWeatherConfigs[i];
        if ( pConfig != nullptr ) {
            pConfig->~WeatherConfig();
            TestDrive::Free( pConfig );
        }
    }
    registeredWeatherConfigs.clear();

    for ( size_t i = 1; i < registeredWeatherDescs.size(); i++ ) {
        WeatherDesc *pDesc = registeredWeatherDescs[i];
        if ( pDesc != nullptr ) {
            pDesc->~WeatherDesc();
            TestDrive::Free( pDesc );
        }
    }
    registeredWeatherDescs.clear();
}

void GSWeather::registerListener( WorldListener *pListener ) {
    registeredListeners.push_back( pListener );
}

void GSWeather::unregisterListener( WorldListener *pListener ) {
    registeredListeners.remove( pListener );
}

void GSWeather::updateActiveConfig() {
    // FUN_007d19b0
    if ( !bDirtyConfig ) {
        return;
    }
    if ( pCurrentWeatherDesc == nullptr ) {
        return;
    }

    const int32_t numPeriods = pCurrentWeatherDesc->getNumDayPeriods();
    const int32_t iVar5 = currentTimeOfDay;
    const int32_t iVar7 = ( iVar5 == numPeriods - 1 ) ? 0 : iVar5 + 1;

    WeatherConfig *local_40c = getConfigForDayPeriod( iVar5 );
    if ( local_40c == nullptr )
        local_40c = getConfigForDayPeriod( 0 );

    WeatherConfig *local_408 = getConfigForDayPeriod( iVar7 );

    const float local_410 =
        Max( 0.0f, Min( 1.0f, 1.0f - todInterpolationCoeff ) );
    const float fVar4 = 1.0f - local_410;

    if ( local_40c != nullptr ) {
        activeWeatherConfig = *local_40c;
        activeWeatherConfig.scaleBy( local_410 );
        if ( local_408 != nullptr ) {
            WeatherConfig local_3f0 = *local_408;
            local_3f0.scaleBy( fVar4 );
            activeWeatherConfig.addFrom( local_3f0 );
        }
    }

    if ( pUpdateConfigCallback != nullptr ) {
        pUpdateConfigCallback( &activeWeatherConfig );
    }

    activeWeatherConfig.setGlobalAmbientColor(
        activeWeatherConfig.computeGlobalAmbientColor() );

    const HDRIConfig *pHVar1 = local_40c ? local_40c->getHDRConfig() : nullptr;
    const HDRIConfig *pHVar2 = local_408 ? local_408->getHDRConfig() : nullptr;
    if ( pHVar1 != nullptr && pHVar2 != nullptr ) {
        activeHDRIConfig.BrightThresholdGlow =
            pHVar1->BrightThresholdGlow * fVar4 +
            pHVar2->BrightThresholdGlow * local_410;
        activeHDRIConfig.GlowMod =
            pHVar1->GlowMod * fVar4 + pHVar2->GlowMod * local_410;
        activeHDRIConfig.BrightThresholdStar =
            pHVar1->BrightThresholdStar * fVar4 +
            pHVar2->BrightThresholdStar * local_410;
        activeHDRIConfig.StarMod =
            pHVar1->StarMod * fVar4 + pHVar2->StarMod * local_410;
    }
    activeWeatherConfig.setHDRConfig( &activeHDRIConfig );

    if ( pUpdateHDRConfigCallback != nullptr ) {
        pUpdateHDRConfigCallback( &activeHDRIConfig );
    }

    activeRandomizedWeatherConfig = activeWeatherConfig;

    gustModifier.apply( activeRandomizedWeatherConfig );

    activeWeatherConfig.normalizeWindAndSunDir();
    activeRandomizedWeatherConfig.normalizeWindAndSunDir();
    bDirtyConfig = false;
}

void GSWeather::setEnabled( bool param_1 ) { bEnabled = param_1; }

void GSWeather::setDefaultWeatherDesc( const char *pName ) {
    if ( pName != nullptr ) {
        defaultWeatherDescName = pName;
    }
}

void GSWeather::setWeatherDesc( int32_t index, const char *pName ) {
    OTDU_ASSERT( index > -1 && index < 31 );
    gameModeWeatherDescs[index] = pName;
}

void GSWeather::setTimeScale( float param_1 ) { timeScale = param_1; }

void GSWeather::setCurrentWeatherDesc( const char *pWeatherDesc ) {
    // FUN_007d25d0
    pCurrentWeatherDesc = nullptr;
    bDirtyConfig = true;

    if ( pWeatherDesc != nullptr && *pWeatherDesc != '\0' ) {
        pCurrentWeatherDesc = getWeatherDescByName( pWeatherDesc );
    }
    if ( pCurrentWeatherDesc == nullptr ) {
        pCurrentWeatherDesc = pDefaultWeatherDesc;
    }

    computePeriodsStart();
    currentTimeOfDay = getDayPeriodFromTOD( &currentTOD );
    gustModifier.reset();

    updateActiveConfig();
    for ( auto *pListener : registeredListeners ) {
        pListener->onWeatherDescChange( pCurrentWeatherDesc );
    }

    updateActiveConfig();
    for ( auto *pListener : registeredListeners ) {
        pListener->onTimeOfDayChange( currentTimeOfDay );
    }

    updateActiveConfig();
    for ( auto *pListener : registeredListeners ) {
        pListener->onWeatherConfigChange( &activeWeatherConfig );
    }
}

void GSWeather::setTime( bool bNotifyListeners, const TimeOfDay *pTime ) {
    // FUN_007d2530
    const int32_t previousPeriod = currentTimeOfDay;
    currentTOD = *pTime;
    currentTimeOfDay = getDayPeriodFromTOD( &currentTOD );

    if ( !bNotifyListeners ) {
        return;
    }

    if ( previousPeriod != currentTimeOfDay ) {
        bDirtyConfig = true;
        updateActiveConfig();
        for ( auto *pListener : registeredListeners ) {
            pListener->onTimeOfDayChange( currentTimeOfDay );
        }
    }

    bDirtyConfig = true;
    updateActiveConfig();
    for ( auto *pListener : registeredListeners ) {
        pListener->onWeatherConfigChange( &activeWeatherConfig );
    }
}

void GSWeather::setUpdateTimer( const bool bEnabled,
                                const TimeOfDay &interval ) {
    // FUN_007d1340
    bUpdateTimerEnabled = bEnabled;
    if ( bEnabled ) {
        TimeOfDay::Add( currentTOD, interval, nextTOD );
    }
}

int32_t GSWeather::getWeatherConfigIndex( const char *pWeatherCfg ) {
    // FUN_007d1040
    for ( uint32_t i = 0; i < registeredWeatherConfigs.size(); i++ ) {
        if ( registeredWeatherConfigs[i]->getName() == pWeatherCfg ) {
            return i;
        }
    }

    return -1;
}

int32_t GSWeather::getDayPeriodFromTOD( const TimeOfDay *pTOD ) const {
    // FUN_007d11c0
    if ( pCurrentWeatherDesc == nullptr )
        return 0;
    const int32_t numPeriods = pCurrentWeatherDesc->getNumDayPeriods();
    if ( numPeriods == 1 || numPeriods <= 0 )
        return 0;

    const float todSecs =
        pTOD->Hours * 3600.0f + pTOD->Minutes * 60.0f + pTOD->Seconds;
    for ( int32_t i = 0; i < numPeriods; i++ ) {
        const float startSecs = periodsStart[i].Hours * 3600.0f +
                                periodsStart[i].Minutes * 60.0f +
                                periodsStart[i].Seconds;
        const TimeOfDay *pNext =
            ( i == numPeriods - 1 ) ? &kTimeOfDayMax : &periodsStart[i + 1];
        const float endSecs =
            pNext->Hours * 3600.0f + pNext->Minutes * 60.0f + pNext->Seconds;
        if ( startSecs <= todSecs && todSecs < endSecs )
            return i;
    }
    return 0;
}

WeatherConfig *GSWeather::getConfigForDayPeriod( int32_t period ) const {
    if ( pCurrentWeatherDesc == nullptr || period < 0 ||
         period >= pCurrentWeatherDesc->getNumDayPeriods() ) {
        return nullptr;
    }

    const int32_t idx = gpRender->isHDREnabled()
                            ? pCurrentWeatherDesc->getHDRConfigIndex( period )
                            : pCurrentWeatherDesc->getSDRConfigIndex( period );
    if ( idx < 0 || idx >= (int32_t)registeredWeatherConfigs.size() ) {
        return nullptr;
    }

    return registeredWeatherConfigs[idx];
}

float GSWeather::computeDayPeriodInterpolationCoeff(
    int32_t nextPeriod, int32_t currentPeriod, const TimeOfDay *pTOD ) const {
    // FUN_007d10b0
    const TimeOfDay *pCurrentStart = &periodsStart[currentPeriod];
    const TimeOfDay *pNextStart =
        ( nextPeriod == 0 ) ? &kTimeOfDayMax : &periodsStart[nextPeriod];

    const float todSecs = pTOD->toSeconds();

    const float currentStartSecs = pCurrentStart->toSeconds();
    if ( currentStartSecs == todSecs ) {
        return 0.0f;
    }

    const float nextStartSecs = pNextStart->toSeconds();
    if ( nextStartSecs == todSecs ) {
        return 1.0f;
    }

    const float coeff =
        ( todSecs - currentStartSecs ) / ( nextStartSecs - currentStartSecs );
    if ( coeff < 0.0f ) {
        return 0.0f;
    }
    if ( 1.0f < coeff ) {
        return 1.0f;
    }

    return coeff;
}

void GSWeather::computePeriodsStart() {
    const int32_t numPeriods = pCurrentWeatherDesc->getNumDayPeriods();
    if ( numPeriods <= 0 ) {
        return;
    }
    OTDU_ASSERT( numPeriods <= (int32_t)kMaxNumConfig );

    // FUN_007d08e0 (inlined)
    TimeOfDay periodDuration;
    TimeOfDay::ToStdUnit( ( kTimeOfDayMax.Hours * 3600.0f +
                            kTimeOfDayMax.Minutes * 60.0f +
                            kTimeOfDayMax.Seconds ) /
                              numPeriods,
                          periodDuration );

    const float periodDurationSecs = periodDuration.Hours * 3600.0f +
                                     periodDuration.Minutes * 60.0f +
                                     periodDuration.Seconds;
    for ( int32_t i = 0; i < numPeriods; i++ ) {
        TimeOfDay::ToStdUnit( periodDurationSecs * i, periodsStart[i] );
    }
}

WeatherConfig *GSWeather::getWeatherConfigByIndex( const int32_t param_1 ) {
    if ( param_1 == -1 || param_1 < 0 ||
         registeredWeatherConfigs.size() <= (uint32_t)param_1 ) {
        return nullptr;
    }

    return registeredWeatherConfigs[param_1];
}

WeatherDesc *GSWeather::getWeatherDescByName( const char *pName ) {
    // FUN_007d0c60
    for ( uint32_t i = 0; i < registeredWeatherDescs.size(); i++ ) {
        if ( registeredWeatherDescs[i]->getName() == pName ) {
            return registeredWeatherDescs[i];
        }
    }

    return nullptr;
}

bool GSWeather::registerConfig( WeatherConfig *pConfig ) {
    // FUN_007d1490
    if ( pConfig != nullptr && registeredWeatherConfigs.size() < 0xa0 ) {
        bool bVar1 = pConfig->normalizeWindAndSunDir();
        if ( bVar1 ) {
            registeredWeatherConfigs.push_back( pConfig );
            return true;
        }
    }
    return false;
}

bool GSWeather::registerDesc( WeatherDesc *pDesc ) {
    if ( pDesc != nullptr && registeredWeatherDescs.size() < 80 ) {
        registeredWeatherDescs.push_back( pDesc );
        return true;
    }

    return false;
}

int32_t GSWeather::getNumRegisteredWeatherConfig() const {
    return static_cast<int32_t>( registeredWeatherConfigs.size() );
}

HDRIConfig *GSWeather::getHDRConfigByName( const char *pName ) {
    // FUN_007d0be0
    for ( uint32_t i = 0; i < registeredHDRIConfigs.size(); i++ ) {
        if ( registeredHDRIConfigs[i]->Name == pName ) {
            return registeredHDRIConfigs[i];
        }
    }

    return nullptr;
}

HDRIConfig *GSWeather::registerHDRConfig() {
    // FUN_007d0f60
    if ( registeredHDRIConfigs.size() >= 16 ) {
        return nullptr;
    }

    HDRIConfig *pConfig =
        new ( TestDrive::Alloc( sizeof( HDRIConfig ) ) ) HDRIConfig();
    registeredHDRIConfigs.push_back( pConfig );
    return pConfig;
}

#ifdef OTDU_USE_IMGUI
void GSWeather::drawDebug( float deltaTime ) {
    ImGui::SeparatorText( "Time of day" );

    bool bFreeze = bFreezeTime;
    if ( ImGui::Checkbox( "Freeze time", &bFreeze ) ) {
        bFreezeTime = bFreeze;
    }
    bool bDisplayInfo = bDisplayWeatherInfo;
    if ( ImGui::Checkbox( "On-screen weather info", &bDisplayInfo ) ) {
        bDisplayWeatherInfo = bDisplayInfo;
    }
    ImGui::DragFloat( "Time scale", &timeScale, 1.0f, 0.0f, 10000.0f );

    auto applyTimeOfDay = [this]( const TimeOfDay &tod ) {
        setTime( true, &tod );

        const int32_t periods = ( pCurrentWeatherDesc != nullptr )
                                    ? pCurrentWeatherDesc->getNumDayPeriods()
                                    : 0;
        const int32_t next = ( periods > 0 && currentTimeOfDay == periods - 1 )
                                 ? 0
                                 : currentTimeOfDay + 1;
        todInterpolationCoeff = computeDayPeriodInterpolationCoeff(
            next, currentTimeOfDay, &currentTOD );

        bDirtyConfig = true;
        updateActiveConfig();
    };

    int32_t hms[3] = { (int32_t)currentTOD.Hours, (int32_t)currentTOD.Minutes,
                       (int32_t)currentTOD.Seconds };
    bool bTimeChanged = false;
    bTimeChanged |= ImGui::SliderInt( "Hours", &hms[0], 0, 23 );
    bTimeChanged |= ImGui::SliderInt( "Minutes", &hms[1], 0, 59 );
    bTimeChanged |= ImGui::SliderInt( "Seconds", &hms[2], 0, 59 );
    if ( bTimeChanged ) {
        const TimeOfDay tod = { (float)hms[0], (float)hms[1], (float)hms[2] };
        applyTimeOfDay( tod );
    }
    ImGui::Text( "Active day period: %d", currentTimeOfDay );

    ImGui::SeparatorText( "Day period blend" );
    const int32_t numPeriods = ( pCurrentWeatherDesc != nullptr )
                                   ? pCurrentWeatherDesc->getNumDayPeriods()
                                   : 0;
    if ( numPeriods <= 0 ) {
        ImGui::TextDisabled( "No weather desc is active." );
    } else {
        const int32_t nextPeriod =
            ( currentTimeOfDay == numPeriods - 1 ) ? 0 : currentTimeOfDay + 1;

        WeatherConfig *pCurrentConfig =
            getConfigForDayPeriod( currentTimeOfDay );
        if ( pCurrentConfig == nullptr ) {
            pCurrentConfig = getConfigForDayPeriod( 0 );
        }
        WeatherConfig *pNextConfig = getConfigForDayPeriod( nextPeriod );

        const float currentWeight =
            Max( 0.0f, Min( 1.0f, 1.0f - todInterpolationCoeff ) );

        ImGui::Text( "Coeff (t) : %.5f", todInterpolationCoeff );
        ImGui::Text( "%-32s x %.5f",
                     pCurrentConfig != nullptr
                         ? pCurrentConfig->getName().c_str()
                         : "<none>",
                     currentWeight );
        ImGui::Text( "%-32s x %.5f",
                     pNextConfig != nullptr ? pNextConfig->getName().c_str()
                                            : "<none>",
                     1.0f - currentWeight );

        const TimeOfDay &periodStart = periodsStart[currentTimeOfDay];
        const TimeOfDay &periodEnd =
            ( nextPeriod == 0 ) ? kTimeOfDayMax : periodsStart[nextPeriod];
        ImGui::Text( "Period %d spans %02d:%02d:%02d -> %02d:%02d:%02d",
                     currentTimeOfDay, (int32_t)periodStart.Hours,
                     (int32_t)periodStart.Minutes, (int32_t)periodStart.Seconds,
                     (int32_t)periodEnd.Hours, (int32_t)periodEnd.Minutes,
                     (int32_t)periodEnd.Seconds );

        static float targetCoeff = 0.0f;
        ImGui::DragFloat( "Target t", &targetCoeff, 0.001f, 0.0f, 1.0f,
                          "%.5f" );
        ImGui::SameLine();
        if ( ImGui::Button( "Go to t" ) ) {
            const float startSecs = periodStart.toSeconds();
            const float endSecs = periodEnd.toSeconds();
            TimeOfDay tod;
            TimeOfDay::ToStdUnit(
                startSecs + targetCoeff * ( endSecs - startSecs ), tod );
            applyTimeOfDay( tod );
        }

        const Eigen::Vector3f sunDir = activeWeatherConfig.getSunDirection();
        const Eigen::Vector3f sunDirRandomized =
            activeRandomizedWeatherConfig.getSunDirection();
        ImGui::Text( "SUNDIR working   : %.6f %.6f %.6f (%.2f deg)", sunDir.x(),
                     sunDir.y(), sunDir.z(),
                     -asinf( Max( -1.0f, Min( 1.0f, sunDir.y() ) ) ) *
                         57.29578f );
        ImGui::Text( "SUNDIR random : %.6f %.6f %.6f", sunDirRandomized.x(),
                     sunDirRandomized.y(), sunDirRandomized.z() );
        ImGui::Text( "HEIGHTMAPCONTRAST: %.6f working / %.6f random",
                     activeWeatherConfig.getTerrainContrast(),
                     activeRandomizedWeatherConfig.getTerrainContrast() );
    }

    ImGui::SeparatorText( "Sky dome 2DB override" );
    if ( gpMngBackground == nullptr ) {
        ImGui::TextDisabled( "MngBackground is not active." );
    } else {
        // Gather the unique dome 2DB names referenced by every registered
        // weather config (these are the names the dome material resolves
        // through GetIdentifier64bit).
        std::vector<std::string> domeNames;
        for ( WeatherConfig *pConfig : registeredWeatherConfigs ) {
            const std::string &name = pConfig->getDome2DBFilename();
            if ( name.empty() ) {
                continue;
            }
            if ( std::find( domeNames.begin(), domeNames.end(), name ) ==
                 domeNames.end() ) {
                domeNames.push_back( name );
            }
        }

        const bool bOverride = gpMngBackground->isDomeOverrideEnabled();
        const uint64_t activeHashcode =
            gpMngBackground->getDomeOverrideHashcode();

        const char *pNoOverrideLabel = "None (weather-driven)";
        std::string preview = bOverride ? "<unknown>" : pNoOverrideLabel;
        for ( const std::string &name : domeNames ) {
            if ( bOverride &&
                 GetIdentifier64bit( name.c_str() ) == activeHashcode ) {
                preview = name;
                break;
            }
        }

        if ( ImGui::BeginCombo( "Active dome", preview.c_str() ) ) {
            if ( ImGui::Selectable( pNoOverrideLabel, !bOverride ) ) {
                gpMngBackground->setDomeOverride( false, 0 );
            }
            for ( const std::string &name : domeNames ) {
                const uint64_t hashcode = GetIdentifier64bit( name.c_str() );
                const bool bSelected = bOverride && hashcode == activeHashcode;
                if ( ImGui::Selectable( name.c_str(), bSelected ) ) {
                    gpMngBackground->setDomeOverride( true, hashcode );
                }
            }
            ImGui::EndCombo();
        }
    }

    ImGui::SeparatorText( "Weather Config" );

    ImGui::Text( "%s", activeWeatherConfig.getName().c_str() );
    auto color = activeWeatherConfig.getSunAmbientColor();
    if ( ImGui::DragFloat4( "SunAmbientColor", color.data() ) ) {
        activeWeatherConfig.setSunAmbientColor( color );
    }
    color = activeWeatherConfig.getSunDiffuseColor();
    if ( ImGui::DragFloat4( "SunDiffuseColor", color.data() ) ) {
        activeWeatherConfig.setSunDiffuseColor( color );
    }
    color = activeWeatherConfig.getSunSpecularColor();
    if ( ImGui::DragFloat4( "SunSpecularColor", color.data() ) ) {
        activeWeatherConfig.setSunSpecularColor( color );
    }
}
#endif
