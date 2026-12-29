#pragma once

#include <string>

namespace Pi {

struct CrashReporterConfig {
    std::string appName = "Pi Engine";
    bool enableWatchdog = true;
};

class CrashReporter {
public:
    static void Install(const CrashReporterConfig& cfg);
    static void Shutdown();

    // Deliberate fatal null-pointer write for automated crash-handler verification (--test-crash only).
    static void TriggerTestCrash();

    static std::string GetSessionLogPath();
    static std::string GetCrashesDir();
};

} // namespace Pi
