#include "shared.h"
#include "custom_race.h"

#include "core/hash/tdu_concat.h"
#include "database/gs_database.h"
#include "game/scenaric/event_parameters.h"
#include "game/vehicle/car_desc.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_ranking.h"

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

    static bool IsSupportedGameType( const int32_t gameType ) {
        return gameType == EventParameters::EGT_TimeAttack ||
               gameType == EventParameters::EGT_Speed ||
               gameType == EventParameters::EGT_Race;
    }

    bool IsGameTypeSelectable( const Settings &settings ) {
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
        if ( gameType < 0 ||
             gameType >= int32_t( std::size( kGameModeHashcodes ) ) ) {
            return "";
        }
        const char *pName =
            gpDatabase->getStringByHashcode( 0, kGameModeHashcodes[gameType] );
        return ( pName != nullptr ) ? pName : "";
    }

    std::string GetVehicleClassName( const int32_t vehicleClass ) {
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
        const int32_t numLaps =
            int32_t( eventParameters.getNumLaps().getValue() );
        settings.NumLaps =
            ( numLaps <= 0 ) ? 3 : std::clamp( numLaps, kMinLaps, kMaxLaps );
        settings.NumOpponents =
            std::clamp( int32_t( eventParameters.getNumOpponents().getValue() ),
                        kMinOpponents, kMaxOpponents );
        settings.bTraffic = eventParameters.getTraffic().getValue() != 0 &&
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
        // No driving meter (see GameMechanism's loop races)
        eventParameters.getOffRoad().setValue( 0, false );
        eventParameters.getCollisions().setValue( 0, false );

        if ( gSettings.bCircuit ) {
            eventParameters.getNumLaps().setValue( gSettings.NumLaps, false );
        }
        if ( gSettings.GameType == EventParameters::EGT_Race ) {
            eventParameters.getNumOpponents().setValue( gSettings.NumOpponents,
                                                        false );
        }
        ApplyToggle( eventParameters.getTraffic(),
                     eventParameters.getTrafficDensity(), gSettings.bTraffic );
        ApplyToggle( eventParameters.getCops(),
                     eventParameters.getCopsDensity(), gSettings.bCops );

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
} // namespace CustomRace
