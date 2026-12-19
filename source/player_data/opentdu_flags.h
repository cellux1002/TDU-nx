#pragma once

#include <string>
#include <vector>

// Curated OpenTDU command-line flags that can be toggled from the in-game
// debug menu. The selection is stored persistently and applied at the next
// start before the normal command-line parsing (explicit CLI flags win).
namespace OpenTDUFlags {
    struct FlagDef {
        const char *pName;       // flag name without '-'
        const char *pValue;      // default value for value flags (nullptr = bool)
        int32_t MinValue;        // value range for the debug menu slider
        int32_t MaxValue;
        const char *pDescription;
    };

    const std::vector<FlagDef> &GetFlags();

    bool GetFlagEnabled( const char *pName );
    int32_t GetFlagValue( const char *pName );
    void SetFlag( const char *pName, bool bEnabled, int32_t value );
    void SetFlagEnabled( const char *pName, bool bEnabled );

    // Boot: parse the persisted flags (called before the command line args).
    void ApplyPersistedFlags();
} // namespace OpenTDUFlags
