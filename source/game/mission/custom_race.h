#pragma once

class EventParameters;

// OTDU_ADDITION: Custom Race. A solo event won with a gold medal can be
// replayed with its restrictions lifted: event type (race or time trial),
// vehicle class (player and AI), laps (circuits) and number of AI opponents.
// Nothing is written to the rankings, so the campaign is left untouched.
// The lobby side (menu and help bar entry) is MngCustomRace.
namespace CustomRace {
    // The 7 car classes (kGameParameterCarCategoryOptions) then the 2 bike ones
    // (kGameParameterBikeCategoryOptions)
    static constexpr int32_t kNumCarClasses = 7;
    static constexpr int32_t kNumVehicleClasses = 9;
    static constexpr int32_t kMinLaps = 1;
    static constexpr int32_t kMaxLaps = 99;
    static constexpr int32_t kMinOpponents = 1;
    static constexpr int32_t kMaxOpponents = 7;

    struct Settings {
        uint64_t SpotHashcode = 0ull;
        // From the original event
        int32_t OriginalGameType = -1;
        bool bCircuit = false;

        int32_t GameType = -1;
        int32_t VehicleClass = 0;
        int32_t NumLaps = kMinLaps;
        int32_t NumOpponents = kMinOpponents;
        bool bTraffic = false;
        bool bCops = false;
    };

    // Localized game mode name (EventParameters::eGameType)
    std::string GetGameTypeName( const int32_t gameType );
    std::string GetVehicleClassName( const int32_t vehicleClass );
    // Race and time trial events can be played as either
    bool IsGameTypeSelectable( const Settings &settings );

    // Hashcode of the spot an event was requested for (its IGE file name)
    uint64_t GetSpotHashcode( const char *pRequestedName );

    // Solo time attack, speed or race event already won with a gold medal.
    // 'eventParameters' must hold the original event.
    bool IsAvailable( const uint64_t spotHashcode,
                      EventParameters &eventParameters );

    bool IsActive( const uint64_t spotHashcode );
    const Settings &GetSettings();
    // Settings of a new custom race, from the original event
    Settings CreateSettings( const uint64_t spotHashcode,
                             EventParameters &eventParameters );
    void Activate( const Settings &settings );
    void Deactivate();

    // Overrides the event with the active settings
    void Apply( EventParameters &eventParameters );

    // Called as a mission starts, before it loads its event
    void ResetMission();
    // Called once the mission loaded its event: applies the active settings if
    // they are for this event
    void OnMissionEventLoaded( EventParameters &eventParameters );
    // The running mission is a custom race
    bool IsMissionCustom();
    int32_t GetMissionGameType();
} // namespace CustomRace
