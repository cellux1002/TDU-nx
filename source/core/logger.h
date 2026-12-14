#pragma once

class GlobalLogger {
public:
    static bool bLogTransientToFile;
    static bool bVerbose;
    static bool bSilent;

    static bool OpenLogFile( const char *pFilePath );
    static void CloseLogFile();
    static void Write( const char *pFormat, ... );
    static void WriteTransient( const char *pFormat, ... );
    static void WriteVerbose( const char *pFormat, ... );
};

#if OTDU_MSVC
#define OTDU_STRINGIFY_EXPAND( x ) #x
#define OTDU_STRINGIFY( x ) OTDU_STRINGIFY_EXPAND( x )
#else
#define OTDU_STRINGIFY( x )
#endif

#if defined( OTDU_DEVBUILD ) || defined( OTDU_SWITCH )
// Path relative to the last "source" folder
constexpr const char *OtduStripSourcePath( const char *pPath ) {
    const char *pResult = pPath;
    for ( const char *p = pPath; *p != '\0'; p++ ) {
        if ( ( p[0] == '/' || p[0] == '\\' ) && p[1] == 's' && p[2] == 'o' &&
             p[3] == 'u' && p[4] == 'r' && p[5] == 'c' && p[6] == 'e' &&
             ( p[7] == '/' || p[7] == '\\' ) ) {
            pResult = p + 8;
        }
    }
    return pResult;
}

#ifndef OTDU_FILENAME
#define OTDU_FILENAME OtduStripSourcePath( __FILE__ )
#endif

#define OTDU_LOG_INFO( format, ... )                                           \
    GlobalLogger::Write( "[LOG]   %s:%u >> " format, OTDU_FILENAME, __LINE__,  \
                         ##__VA_ARGS__ )
#define OTDU_LOG_WARN( format, ... )                                           \
    GlobalLogger::Write( "[WARN]  %s:%u >> " format, OTDU_FILENAME, __LINE__,  \
                         ##__VA_ARGS__ )
#define OTDU_LOG_ERROR( format, ... )                                          \
    GlobalLogger::Write( "[ERROR] %s:%u >> " format, OTDU_FILENAME, __LINE__,  \
                         ##__VA_ARGS__ )
#define OTDU_LOG_ERROR_TRANSIENT( format, ... )                                \
    GlobalLogger::WriteTransient( "[ERROR] %s:%u >> " format, OTDU_FILENAME,   \
                                  __LINE__, ##__VA_ARGS__ )
#define OTDU_LOG_DEBUG( format, ... )                                          \
    GlobalLogger::WriteVerbose( "[DEBUG] %s:%u >> " format, OTDU_FILENAME,     \
                                __LINE__, ##__VA_ARGS__ )
#else
#define OTDU_LOG_INFO( format, ... )
#define OTDU_LOG_WARN( format, ... )
#define OTDU_LOG_ERROR( format, ... )
#define OTDU_LOG_ERROR_TRANSIENT( format, ... )
#define OTDU_LOG_DEBUG( format, ... )
#endif

#define OTDU_LOG_ALWAYS( format, ... )                                         \
    GlobalLogger::Write( format, ##__VA_ARGS__ )
