#pragma once

#include <string>

namespace versus::diagnostics {

struct CrashReporterConfig {
    std::string crashDirectory;
    std::string logPath;
    std::string appVersion;
};

std::string defaultCrashDirectory();
void installCrashReporter(const CrashReporterConfig &config);
enum class Activity { Startup, Idle, Capture, Connecting, LocalTest, Live, Stopping };
void setActivity(Activity activity);
const char *activityName();

} // namespace versus::diagnostics
