#pragma once

#include <string>

namespace esp32flasher::crash {

// Installs handlers for fatal signals and std::terminate. On a crash they write the reason and a
// backtrace to `dir`/crash.log, then let the process die. Also ignores SIGPIPE, so a closed
// socket never kills the app.
void install(const std::string& dir);

// True when crash.log exists (the last run crashed). `consume` removes the marker so the
// notice shows once. The log text stays in crash-last.log for bug reports.
bool last_run_crashed(const std::string& dir, bool consume);

}  // namespace esp32flasher::crash
