#include "plugin_log.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>

namespace tmvs {

namespace {
LogSink g_sink = nullptr;
double g_testClock = -1.0;
} // namespace

void setLogSink(LogSink sink) { g_sink = sink; }

void pluginLog(const char* format, ...) {
    if (!g_sink) return;
    char line[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    g_sink(line);
}

double seconds() {
    if (g_testClock >= 0.0) return g_testClock;
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void setTestClock(double now) { g_testClock = now; }

} // namespace tmvs
