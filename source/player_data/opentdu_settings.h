#pragma once

// Per-profile OpenTDU settings.
// Location: savegame/<profile>/OpenTDU.ini.
namespace OpenTDUSettings {
    void Load();
    void Save();

    // Reads the boot-only settings (pool sizes) of the profile the game will
    // load, before the services allocate their pools. Null = the active one.
    void LoadBootSettings( const char *pProfileName );

    // Profile value of the max visible players (gMaxVisiblePlayers keeps the
    // boot value until a restart)
    int32_t GetMaxVisiblePlayers();
    void SetMaxVisiblePlayers( const int32_t value );
} // namespace OpenTDUSettings
