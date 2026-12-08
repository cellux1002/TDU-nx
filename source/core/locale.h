#pragma once

enum eLocale : uint32_t {
    L_Japanese = 0,
    L_English = 1,
    L_French = 2,
    L_Spanish = 3,
    L_German = 4,
    L_Italian = 5,
    L_Dutch = 6,
    L_Portuguese = 7,
    L_Chinese = 8,
    L_Korean = 9,
    L_Russian = 10,
    L_Polish = 11,

    L_Count,

    L_Unknown = 0xffffffff,
};

struct PlayerDataLanguage {
    union {
        uint16_t ID = 0;
        char Str[2];
    };

    constexpr PlayerDataLanguage( const uint16_t langID ) : ID( langID ) {}
    constexpr PlayerDataLanguage( const char *langStr ) {
        Str[0] = langStr[0];
        Str[1] = langStr[1];
    }

    constexpr operator uint16_t() const { return ID; }

    constexpr bool operator==( PlayerDataLanguage r ) { return ID == r.ID; }

    constexpr bool operator==( const char *r ) {
        return Str[0] == r[0] && Str[1] == r[1];
    }

    constexpr operator eLocale() const {
        switch ( ID ) {
        case 0x6a61:
            return eLocale::L_Japanese;
        case 0x6762:
        case 0x7573:
            return eLocale::L_English;
        case 0x6672:
            return eLocale::L_French;
        case 0x7370:
            return eLocale::L_Spanish;
        case 0x6765:
            return eLocale::L_German;
        case 0x6974:
            return eLocale::L_Italian;
        case 0x6368:
            return eLocale::L_Chinese;
        case 0x6b6f:
            return eLocale::L_Korean;
        case 0x7275:
            return eLocale::L_Russian;
        case 0x706f:
            return eLocale::L_Polish;
        case 0x7074:
            return eLocale::L_Portuguese;
        case 0x6465:
            return eLocale::L_Dutch;
        default:
            return eLocale::L_English;
        }
    }
};

struct TDULanguageEntry {
    uint64_t LabelHashcode;
    int32_t LocaleIndex;
};

static constexpr int32_t kNumTDULanguages = 5;
static constexpr TDULanguageEntry kTDULanguages[kNumTDULanguages] = {
    // DAT_00f6b260
    {0x035FE382ull, 0}, // us / gb
    {0x036F25C2ull, 1}, // fr
    {0x037E6802ull, 2}, // it
    {0x038DAA42ull, 3}, // ge
    {0x039CEC82ull, 4}, // sp
};

namespace TestDrive {
    // FUN_009a96d0
    inline eLocale StringToLocale( const char *pLocale ) {
        static constexpr struct {
            char Code[3];
            eLocale Locale;
        } kLocales[] = {
            {"gb", eLocale( 0 )},
            {"us", eLocale( 0 )},
            {"fr", eLocale( 1 )},
            {"it", eLocale( 2 )},
            {"ge", eLocale( 3 )},
            {"sp", eLocale( 4 )},
            {"ja", eLocale( 5 )},
            {"ko", eLocale( 6 )},
            {"ch", eLocale( 7 )},
            {"ru", eLocale( 8 )},
            {"po", eLocale( 9 )},
        };

        for ( const auto &entry : kLocales ) {
            if ( strncmp( pLocale, entry.Code, 3 ) == 0 ) {
                return entry.Locale;
            }
        }

        return eLocale( 0 );
    }

    inline void LocaleToString( const eLocale locale, char *pOutLocale ) {
        // FUN_009a95d0
        static constexpr const char *kLocaleCodes[] = {
            "us", "fr", "it", "ge", "sp", "ja", "ko", "ch", "ru", "po" };

        const uint32_t index = uint32_t( locale );
        const char *pCode = ( index < 10u ) ? kLocaleCodes[index] : "us";
        pOutLocale[0] = pCode[0];
        pOutLocale[1] = pCode[1];
        pOutLocale[2] = '\0';
    }

    // Index into kTDULanguages for the given language code (0 when unknown).
    inline int32_t LanguageToAudioLanguageIndex( const char *pLocale ) {
        const eLocale locale = StringToLocale( pLocale );
        for ( int32_t i = 0; i < kNumTDULanguages; i++ ) {
            if ( kTDULanguages[i].LocaleIndex == int32_t( locale ) ) {
                return i;
            }
        }

        return 0;
    }
} // namespace TestDrive

static constexpr PlayerDataLanguage kLangUS( 0x7573 );
static constexpr PlayerDataLanguage kLangGB( 0x6762 );
static constexpr PlayerDataLanguage kLangFR( 0x6672 );
static constexpr PlayerDataLanguage kLangIT( 0x6974 );
static constexpr PlayerDataLanguage kLangGE( 0x6765 );
static constexpr PlayerDataLanguage kLangSP( 0x7370 );
static constexpr PlayerDataLanguage kLangKO( 0x6b6f );
static constexpr PlayerDataLanguage kLangJP( 0x6a61 );
static constexpr PlayerDataLanguage kLangCH( 0x6368 );
static constexpr PlayerDataLanguage kLangRU( 0x7275 );
static constexpr PlayerDataLanguage kLangPO( 0x706f );
static constexpr PlayerDataLanguage kLangPT( 0x7074 );
static constexpr PlayerDataLanguage kLangDE( 0x6465 );

#if OTDU_WIN32
inline eLocale GetLocaleFromSystem() {
    LCID LVar1 = GetUserDefaultLCID();
    switch ( PRIMARYLANGID( LVar1 ) ) {
    case LANG_CHINESE:                       // Chinese
        if ( SUBLANGID( LVar1 ) == 0x400 ) { // SUBLANGID
            return L_Chinese;
        }
        break;
    case LANG_GERMAN: // German
        return L_German;
    case LANG_SPANISH: // Spanish
        return L_Spanish;
    case LANG_FRENCH:
        return L_French;
    case LANG_ITALIAN:
        return L_Italian;
    case LANG_JAPANESE:
        return L_Japanese;
    case LANG_KOREAN:
        return L_Korean;
    case LANG_DUTCH:
        return L_Dutch;
    case LANG_POLISH:
        return L_Polish;
    case LANG_PORTUGUESE:
        return L_Portuguese;
    case LANG_RUSSIAN:
        return L_Russian;
    case LANG_ENGLISH: // English
    default:
        return L_English;
    }

    return L_Unknown;
}
#elif OTDU_UNIX
inline const char *GetSystemLocaleName() {
    for ( const char *pVar : { "LC_ALL", "LC_MESSAGES", "LANG" } ) {
        const char *pValue = getenv( pVar );
        if ( pValue != nullptr && pValue[0] != '\0' ) {
            return pValue;
        }
    }
    return "C";
}

inline eLocale GetLocaleFromSystem() {
    const char *pLocale = GetSystemLocaleName();

    if ( strstr( pLocale, "zh_" ) ) {
        return L_Chinese;
    } else if ( strstr( pLocale, "de_" ) ) {
        return L_German;
    } else if ( strstr( pLocale, "es_" ) ) {
        return L_Spanish;
    } else if ( strstr( pLocale, "fr_" ) ) {
        return L_French;
    } else if ( strstr( pLocale, "it_" ) ) {
        return L_Italian;
    } else if ( strstr( pLocale, "ja_" ) ) {
        return L_Japanese;
    } else if ( strstr( pLocale, "ko_" ) ) {
        return L_Korean;
    } else if ( strstr( pLocale, "nl_" ) ) {
        return L_Dutch;
    } else if ( strstr( pLocale, "pl_" ) ) {
        return L_Polish;
    } else if ( strstr( pLocale, "pt_" ) ) {
        return L_Portuguese;
    } else if ( strstr( pLocale, "ru_" ) ) {
        return L_Russian;
    } else if ( strstr( pLocale, "en_" ) ) {
        return L_English;
    }

    return L_Unknown;
}
#endif

#if OTDU_WIN32
inline uint32_t GetCountryCodeFromSystem() {
    char pCountryCode[8] = {};
    if ( GetLocaleInfoA( LOCALE_USER_DEFAULT, LOCALE_ICOUNTRY, pCountryCode,
                         sizeof( pCountryCode ) ) > 0 ) {
        return uint32_t( atoi( pCountryCode ) );
    }
    return 0u;
}
#elif OTDU_UNIX
// Unix has no LOCALE_ICOUNTRY: map the locale region (ll_RR) to the dialing
// code Windows reports for it.
inline uint32_t GetCountryCodeFromSystem() {
    struct RegionCountryCode {
        const char *pRegion;
        uint32_t CountryCode;
    };
    static constexpr RegionCountryCode kRegions[] = {
        {"AE", 971},
        {"AL", 355},
        {"AM", 374},
        {"AR", 54 },
        {"AT", 43 },
        {"AU", 61 },
        {"AZ", 994},
        {"BE", 32 },
        {"BG", 359},
        {"BH", 973},
        {"BN", 673},
        {"BO", 591},
        {"BR", 55 },
        {"BY", 375},
        {"BZ", 501},
        {"CA", 2  },
        {"CH", 41 },
        {"CL", 56 },
        {"CN", 86 },
        {"CO", 57 },
        {"CR", 506},
        {"CZ", 420},
        {"DE", 49 },
        {"DK", 45 },
        {"DZ", 213},
        {"EC", 593},
        {"EE", 372},
        {"EG", 20 },
        {"ES", 34 },
        {"FI", 358},
        {"FO", 298},
        {"FR", 33 },
        {"GB", 44 },
        {"GE", 995},
        {"GR", 30 },
        {"GT", 502},
        {"HK", 852},
        {"HN", 504},
        {"HR", 385},
        {"HU", 36 },
        {"ID", 62 },
        {"IE", 353},
        {"IL", 972},
        {"IN", 91 },
        {"IQ", 964},
        {"IR", 981},
        {"IS", 354},
        {"IT", 39 },
        {"JO", 962},
        {"JP", 81 },
        {"KE", 254},
        {"KG", 996},
        {"KR", 82 },
        {"KW", 965},
        {"KZ", 7  },
        {"LB", 961},
        {"LI", 41 },
        {"LT", 370},
        {"LU", 352},
        {"LV", 371},
        {"LY", 218},
        {"MA", 212},
        {"MC", 33 },
        {"MK", 389},
        {"MN", 976},
        {"MO", 853},
        {"MV", 960},
        {"MX", 52 },
        {"MY", 60 },
        {"NI", 505},
        {"NL", 31 },
        {"NO", 47 },
        {"NZ", 64 },
        {"OM", 968},
        {"PA", 507},
        {"PE", 51 },
        {"PH", 63 },
        {"PK", 92 },
        {"PL", 48 },
        {"PR", 1  },
        {"PT", 351},
        {"PY", 595},
        {"QA", 974},
        {"RO", 40 },
        {"RU", 7  },
        {"SA", 966},
        {"SE", 46 },
        {"SG", 65 },
        {"SI", 386},
        {"SK", 421},
        {"SV", 503},
        {"SY", 963},
        {"TH", 66 },
        {"TN", 216},
        {"TR", 90 },
        {"TT", 1  },
        {"TW", 886},
        {"UA", 380},
        {"US", 1  },
        {"UY", 598},
        {"VE", 58 },
        {"VN", 84 },
        {"YE", 967},
        {"ZA", 27 },
        {"ZW", 263},
    };

    const char *pLocale = GetSystemLocaleName();
    const char *pSeparator =
        ( pLocale != nullptr ) ? strchr( pLocale, '_' ) : nullptr;
    if ( pSeparator == nullptr ) {
        return 0u;
    }

    for ( const RegionCountryCode &region : kRegions ) {
        if ( strncmp( pSeparator + 1, region.pRegion, 2 ) == 0 ) {
            return region.CountryCode;
        }
    }
    return 0u;
}
#endif

static inline int32_t GetUTF8CodepointLength( const char *pStr ) {
    const uint8_t byte = (uint8_t)*pStr;
    if ( ( byte & 0x80u ) == 0 ) {
        return 1;
    }
    if ( ( byte & 0xe0u ) == 0xc0u ) {
        return 2;
    }
    if ( ( byte & 0xf0u ) == 0xe0u ) {
        return 3;
    }
    return 1;
}

inline int32_t ToUTF8( int32_t maxChars,
                       char *pDest,
                       const char *pSource,
                       const int32_t destSize ) {
    // FUN_00451c90
    if ( destSize < 1 ) {
        return 0;
    }
    if ( maxChars == -1 ) {
        maxChars = INT32_MAX;
    }

    uint8_t *pOut = reinterpret_cast<uint8_t *>( pDest );
    const uint8_t *pIn = reinterpret_cast<const uint8_t *>( pSource );
    for ( int32_t count = 0; *pIn != 0 && count < maxChars; count++ ) {
        uint8_t character = *pIn;
        if ( ( character & 0x80 ) != 0 ) {
            *pOut++ = ( ( character >> 6 ) & 3 ) | 0xc0;
            character = ( character & 0x3f ) | 0x80;
        }
        *pOut++ = character;
        pIn++;
    }

    if ( maxChars == INT32_MAX ||
         pIn - reinterpret_cast<const uint8_t *>( pSource ) < maxChars ) {
        *pOut++ = 0;
    }

    return static_cast<int32_t>( pOut - reinterpret_cast<uint8_t *>( pDest ) );
}

static int32_t
UTF8ToWChar( uint16_t *pDst, int32_t maxOut, const char *pSrc, int32_t maxIn ) {
    // FUN_00451ba0
    if ( maxIn < 1 )
        return 0;

    int32_t nProcessed = 0;
    if ( maxOut == -1 )
        maxOut = 0x7fffffff;

    char srcByte = *pSrc;
    uint16_t *pDstCur = pDst;
    while ( true ) {
        if ( srcByte == 0 || nProcessed >= maxOut ) {
            if ( maxOut == 0x7fffffff || nProcessed < maxOut ) {
                *pDstCur = 0;
                pDstCur++;
            }
            return (int32_t)( ( (uintptr_t)pDstCur - (uintptr_t)pDst ) >> 1 );
        }
        *pDstCur = 0;
        srcByte = *pSrc;
        uint16_t wc;
        if ( (char)srcByte < '\0' ) {
            if ( ( srcByte & 0xe0 ) == 0xc0 ) {
                wc = (uint16_t)(char)( srcByte & 0x1f ) << 6;
                wc |= (uint16_t)(char)( pSrc[1] & 0x3f );
                pSrc += 2;
            } else {
                if ( ( srcByte & 0xf0 ) != 0xe0 )
                    return -1;
                wc = (uint16_t)(char)srcByte << 12;
                wc |= (uint16_t)(char)( pSrc[1] & 0x3f ) << 6;
                wc |= (uint16_t)(char)( pSrc[2] & 0x3f );
                pSrc += 3;
            }
        } else {
            wc = (uint16_t)(char)srcByte;
            pSrc++;
        }
        *pDstCur = wc;
        pDstCur++;
        nProcessed++;
        if ( nProcessed >= maxIn )
            break;
        srcByte = *pSrc;
    }
    return (int32_t)( ( ( (uintptr_t)pDstCur - (uintptr_t)pDst ) >> 1 ) + 1 );
}

inline std::string WideToUtf8( const wchar_t *pString ) {
    std::string result;
    if ( pString == nullptr ) {
        return result;
    }

    for ( const wchar_t *pChar = pString; *pChar != L'\0'; pChar++ ) {
        uint32_t codepoint = static_cast<uint32_t>( *pChar );

        if constexpr ( sizeof( wchar_t ) == 2 ) {
            codepoint &= 0xffff;
            if ( codepoint >= 0xd800 && codepoint <= 0xdbff ) {
                const uint32_t lowSurrogate =
                    static_cast<uint32_t>( pChar[1] ) & 0xffff;
                if ( lowSurrogate >= 0xdc00 && lowSurrogate <= 0xdfff ) {
                    codepoint = 0x10000 + ( ( codepoint - 0xd800 ) << 10 ) +
                                ( lowSurrogate - 0xdc00 );
                    pChar++;
                }
            }
        }

        if ( ( codepoint >= 0xd800 && codepoint <= 0xdfff ) ||
             codepoint > 0x10ffff ) {
            codepoint = 0xfffd;
        }

        if ( codepoint < 0x80 ) {
            result += static_cast<char>( codepoint );
        } else if ( codepoint < 0x800 ) {
            result += static_cast<char>( 0xc0 | ( codepoint >> 6 ) );
            result += static_cast<char>( 0x80 | ( codepoint & 0x3f ) );
        } else if ( codepoint < 0x10000 ) {
            result += static_cast<char>( 0xe0 | ( codepoint >> 12 ) );
            result += static_cast<char>( 0x80 | ( ( codepoint >> 6 ) & 0x3f ) );
            result += static_cast<char>( 0x80 | ( codepoint & 0x3f ) );
        } else {
            result += static_cast<char>( 0xf0 | ( codepoint >> 18 ) );
            result +=
                static_cast<char>( 0x80 | ( ( codepoint >> 12 ) & 0x3f ) );
            result += static_cast<char>( 0x80 | ( ( codepoint >> 6 ) & 0x3f ) );
            result += static_cast<char>( 0x80 | ( codepoint & 0x3f ) );
        }
    }

    return result;
}

inline std::wstring Utf8ToWide( const char *pString ) {
    std::wstring result;
    if ( pString == nullptr ) {
        return result;
    }

    const unsigned char *pByte =
        reinterpret_cast<const unsigned char *>( pString );
    while ( *pByte != 0 ) {
        uint32_t codepoint = 0xfffd;
        int32_t numContinuations = 0;
        uint32_t minCodepoint = 0;

        const unsigned char lead = *pByte++;
        if ( lead < 0x80 ) {
            codepoint = lead;
        } else if ( ( lead & 0xe0 ) == 0xc0 ) {
            codepoint = lead & 0x1f;
            numContinuations = 1;
            minCodepoint = 0x80;
        } else if ( ( lead & 0xf0 ) == 0xe0 ) {
            codepoint = lead & 0x0f;
            numContinuations = 2;
            minCodepoint = 0x800;
        } else if ( ( lead & 0xf8 ) == 0xf0 ) {
            codepoint = lead & 0x07;
            numContinuations = 3;
            minCodepoint = 0x10000;
        }

        for ( int32_t i = 0; i < numContinuations; i++ ) {
            if ( ( *pByte & 0xc0 ) != 0x80 ) {
                codepoint = 0xfffd;
                numContinuations = 0;
                break;
            }
            codepoint = ( codepoint << 6 ) | ( *pByte++ & 0x3f );
        }

        if ( numContinuations != 0 &&
             ( codepoint < minCodepoint || codepoint > 0x10ffff ||
               ( codepoint >= 0xd800 && codepoint <= 0xdfff ) ) ) {
            codepoint = 0xfffd;
        }

        if constexpr ( sizeof( wchar_t ) == 2 ) {
            if ( codepoint >= 0x10000 ) {
                codepoint -= 0x10000;
                result += static_cast<wchar_t>( 0xd800 + ( codepoint >> 10 ) );
                result +=
                    static_cast<wchar_t>( 0xdc00 + ( codepoint & 0x3ff ) );
                continue;
            }
        }
        result += static_cast<wchar_t>( codepoint );
    }

    return result;
}

static int32_t CountUTF8Chars( char *pStr ) {
    // FUN_00451d10
    int32_t count = 0;
    char ch = *pStr;
    while ( ch != 0 ) {
        if ( ch < '\0' ) {
            if ( ( ch & 0xe0 ) == 0xc0 )
                pStr += 2;
            else if ( ( ch & 0xf0 ) == 0xe0 )
                pStr += 3;
            else
                pStr += 1;
        } else {
            pStr += 1;
        }
        ch = *pStr;
        count++;
    }
    return count;
}
