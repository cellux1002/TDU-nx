#pragma once

// Per-profile OpenTDU settings.
// Location: savegame/<profile>/OpenTDU.ini.
namespace OpenTDUSettings {
    void Load();
    void Save();

    // Reads the boot-only settings (pool sizes) of the profile the game will
    // load, before the services allocate their pools. Null = the active one.
    void LoadBootSettings( const char *pProfileName );

    // Safe mode (after a crash or with -safemode): the next profile load
    // replaces its graphics settings with the lowest ones and saves them
    void RequestGraphicsReset();

    // Profile value of the max visible players (gMaxVisiblePlayers keeps the
    // boot value until a restart)
    int32_t GetMaxVisiblePlayers();
    void SetMaxVisiblePlayers( const int32_t value );

    // Swap the LB/RB gear shift buttons while driving (Switch)
    bool GetSwapGearButtons();
    void SetSwapGearButtons( const bool bSwap );

    // 3D scene render scale (1.0 = full native resolution, UI stays native)
    float GetRenderScale();
    void SetRenderScale( const float scale );
} // namespace OpenTDUSettings
