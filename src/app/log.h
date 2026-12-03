#pragma once

#include <string>

namespace aim::debug {

// Opens or closes the debug log. Enabled from the settings page, or forced with
// APPIMAGE_MANAGER_DEBUG=1 so a crash can be reproduced without touching the UI.
void initialize(bool enabled);

// Where the log lives ($XDG_STATE_HOME/appimage-manager/debug.log).
std::string logPath();

bool enabled();

void write(const char* format, ...) __attribute__((format(printf, 1, 2)));

} // namespace aim::debug

// Every line is flushed immediately: a crash must keep the last lines on disk.
#define AIM_LOG(...)                                                                                  \
  do {                                                                                                \
    if (::aim::debug::enabled()) {                                                                    \
      ::aim::debug::write(__VA_ARGS__);                                                               \
    }                                                                                                 \
  } while (false)
