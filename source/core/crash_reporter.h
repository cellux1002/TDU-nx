#pragma once

namespace CrashReporter {
#ifdef OTDU_CRASH_REPORTER
    // Returns true if the user asked to reset the graphics settings
    bool ProcessPendingReports( const std::filesystem::path &crashFolder );
    void Install( const std::filesystem::path &crashFolder,
                  const char *pLogFilePath,
                  const char **pCmdLineArgs,
                  const int32_t argCount );
#else
    inline bool ProcessPendingReports( const std::filesystem::path & ) {
        return false;
    }
    inline void Install( const std::filesystem::path &,
                         const char *pLogFilePath,
                         const char **pCmdLineArgs,
                         const int32_t argCount ) {}
#endif
} // namespace CrashReporter
