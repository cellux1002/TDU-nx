#include "shared.h"
#include "opentdu_flags.h"

#include "core/arg_parser.h"

#include <algorithm>
#include <fstream>
#include <unordered_map>

namespace {
    constexpr const char *kFlagsFileName = "opentdu_flags.ini";

    struct FlagState {
        bool bEnabled = false;
        int32_t Value = 0;
    };

    std::unordered_map<std::string, FlagState> gFlagStates;
    bool gbLoaded = false;

    const OpenTDUFlags::FlagDef *FindFlag( const char *pName ) {
        for ( const OpenTDUFlags::FlagDef &def :
              OpenTDUFlags::GetFlags() ) {
            if ( strcmp( def.pName, pName ) == 0 ) {
                return &def;
            }
        }
        return nullptr;
    }

    void EnsureLoaded() {
        if ( gbLoaded ) {
            return;
        }
        gbLoaded = true;
        std::ifstream stream( kFlagsFileName );
        if ( !stream.is_open() ) {
            return;
        }
        std::string line;
        while ( std::getline( stream, line ) ) {
            const size_t equals = line.find( '=' );
            if ( equals == std::string::npos ) {
                continue;
            }
            const std::string key = line.substr( 0, equals );
            const std::string value = line.substr( equals + 1 );
            const OpenTDUFlags::FlagDef *pDef = FindFlag( key.c_str() );
            if ( pDef == nullptr ) {
                continue;
            }
            FlagState state;
            state.bEnabled = true;
            state.Value = ( pDef->pValue != nullptr ) ? atoi( value.c_str() ) : 0;
            if ( pDef->pValue != nullptr ) {
                state.Value = std::clamp( state.Value, pDef->MinValue,
                                          pDef->MaxValue );
            }
            gFlagStates[key] = state;
        }
    }

    void Save() {
        std::ofstream stream( kFlagsFileName, std::ofstream::trunc );
        if ( !stream.is_open() ) {
            return;
        }
        stream << "; OpenTDU flags toggled from the debug menu (applied on "
                  "the next start)\n";
        for ( const OpenTDUFlags::FlagDef &def : OpenTDUFlags::GetFlags() ) {
            auto it = gFlagStates.find( def.pName );
            if ( it == gFlagStates.end() || !it->second.bEnabled ) {
                continue;
            }
            stream << def.pName << "=" << it->second.Value << "\n";
        }
    }
} // namespace

namespace OpenTDUFlags {
    const std::vector<FlagDef> &GetFlags() {
        static const std::vector<FlagDef> kFlags = {
            { "skipintro", nullptr, 0, 0,
              "Skip intro videos and the new-game intro" },
            { "notraffic", nullptr, 0, 0, "Disable AI traffic" },
            { "nopub", nullptr, 0, 0, "Disable pub/ads bandwith" },
            { "nofarimpostors", nullptr, 0, 0, "Disable far impostors" },
            { "nodrawbatching", nullptr, 0, 0, "Disable draw batching" },
            { "nophysinterp", nullptr, 0, 0,
              "Disable physics render interpolation" },
            { "maxfps", "60", 0, 120, "Frame rate cap (0 = uncapped)" },
            { "jolt_threads", "1", 0, 4, "Jolt physics worker threads" },
            { "hitch_ms", "50", 0, 500, "Hitch log threshold (ms)" },
            { "vk_auto_buffer_placement", nullptr, 0, 0,
              "Vulkan auto buffer memory placement" },
            { "vanilla_loginscreen", nullptr, 0, 0,
              "Use the original stock login screen" },
        };
        return kFlags;
    }

    bool GetFlagEnabled( const char *pName ) {
        EnsureLoaded();
        auto it = gFlagStates.find( pName );
        return it != gFlagStates.end() && it->second.bEnabled;
    }

    int32_t GetFlagValue( const char *pName ) {
        EnsureLoaded();
        const FlagDef *pDef = FindFlag( pName );
        auto it = gFlagStates.find( pName );
        if ( it != gFlagStates.end() && it->second.bEnabled ) {
            return it->second.Value;
        }
        return ( pDef != nullptr && pDef->pValue != nullptr )
                   ? atoi( pDef->pValue )
                   : 0;
    }

    void SetFlag( const char *pName, const bool bEnabled,
                  const int32_t value ) {
        EnsureLoaded();
        const FlagDef *pDef = FindFlag( pName );
        if ( pDef == nullptr ) {
            return;
        }
        FlagState state;
        state.bEnabled = bEnabled;
        state.Value = ( pDef->pValue != nullptr )
                          ? std::clamp( value, pDef->MinValue, pDef->MaxValue )
                          : 0;
        if ( bEnabled ) {
            gFlagStates[pName] = state;
        } else {
            gFlagStates.erase( pName );
        }
        Save();
    }

    void SetFlagEnabled( const char *pName, const bool bEnabled ) {
        SetFlag( pName, bEnabled, GetFlagValue( pName ) );
    }

    void ApplyPersistedFlags() {
        EnsureLoaded();
        std::vector<std::string> tokens;
        for ( const FlagDef &def : GetFlags() ) {
            auto it = gFlagStates.find( def.pName );
            if ( it == gFlagStates.end() || !it->second.bEnabled ) {
                continue;
            }
            tokens.emplace_back( std::string( "-" ) + def.pName );
            if ( def.pValue != nullptr ) {
                tokens.emplace_back( std::to_string( it->second.Value ) );
            }
        }
        if ( tokens.empty() ) {
            return;
        }
        std::vector<const char *> ptrs;
        ptrs.reserve( tokens.size() );
        for ( const std::string &token : tokens ) {
            ptrs.push_back( token.c_str() );
        }
        GetArgParserRegister().parseCmdLineArgs( ptrs.data(),
                                                 static_cast<int32_t>(
                                                     ptrs.size() ) );
    }
} // namespace OpenTDUFlags
