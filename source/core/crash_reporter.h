#pragma once

namespace CrashReporter {
#ifdef OTDU_CRASH_REPORTER
    void ProcessPendingReports( const std::filesystem::path &crashFolder );
    void Install( const std::filesystem::path &crashFolder,
                  const char *pLogFilePath,
                  const char **pCmdLineArgs,
                  const int32_t argCount );
#else
    inline void ProcessPendingReports( const std::filesystem::path & ) {}
    inline void Install( const std::filesystem::path &,
                         const char *pLogFilePath,
                         const char **pCmdLineArgs,
                         const int32_t argCount ) {}
#endif
} // namespace CrashReporter
