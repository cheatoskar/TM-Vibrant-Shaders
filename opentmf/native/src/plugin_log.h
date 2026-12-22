// One line in OpenTMF's plugin log (printf style), and the plugin's clock. opentmf_main.cpp sets the sink.
#pragma once

namespace tmvs {

using LogSink = void (*)(const char* text);
void setLogSink(LogSink sink); // nullptr: no log
#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
void pluginLog(const char* format, ...);

// Seconds on a steady clock (TMVS: QueryPerformanceCounter). OpenTMF's own frame time is capped at 0.25 s, so a pause of
// the frames would not show in it.
double seconds();
void setTestClock(double now); // tests: seconds() returns this from now on (< 0: the real clock again)

} // namespace tmvs
