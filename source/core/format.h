#pragma once

inline float StringToFloat( const char *inparam_1 ) {
    // FUN_00718f20
    char *pcVar1;
    char cVar2;
    int32_t iVar3;
    double dVar4;
    char local_20[32];

    char *param_1 = (char *)inparam_1;
    iVar3 = 0;
    cVar2 = *param_1;
    while ( cVar2 != '\0' ) {
        if ( ( '/' < cVar2 ) && ( cVar2 < ':' ) ) {
            local_20[iVar3] = cVar2;
            iVar3 = iVar3 + 1;
        }
        pcVar1 = param_1 + 1;
        param_1 = param_1 + 1;
        cVar2 = *pcVar1;
    }
    local_20[iVar3] = '\0';

    dVar4 = atof( local_20 );
    return static_cast<float>( dVar4 );
}

const char *FormatMoneyString( char *param_1, int32_t param_2 );
char *FormatRaceTime( char *pOutText, const float seconds );
char *FormatCentiseconds( char *pOutText, const uint32_t centiseconds );
char *FormatTimeLeft( char *pOutText, const uint32_t seconds );

inline std::string TrimWhitespace( const std::string &string ) {
    const size_t first = string.find_first_not_of( " \t\r\n" );
    if ( first == std::string::npos ) {
        return std::string();
    }
    const size_t last = string.find_last_not_of( " \t\r\n" );
    return string.substr( first, last - first + 1 );
}

inline bool HasSuffixI( const std::string &string, const char *pSuffix ) {
    const size_t suffixLength = strlen( pSuffix );
    return string.size() >= suffixLength &&
           StringCmpI( string.c_str() + string.size() - suffixLength,
                       pSuffix ) == 0;
}
