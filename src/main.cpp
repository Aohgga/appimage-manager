#include "app/app.h"
#include "app/cli.h"
#include "app/log.h"
#include "core/application_identity.h"

#include <glib.h>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <optional>
#include <pwd.h>
#include <string>
#include <unistd.h>

namespace {

// URuntime redirects HOME/XDG_CONFIG_HOME to <image>.home / <image>.config when those
// folders sit next to the image. The manager keeps its state under the real HOME, so a
// redirected HOME hides its config and makes it act uninstalled; undo it before GLib
// caches any user directory (the same guard AppManager uses for itself).
void neutralizePortableDirs() {
  const char* appimage = g_getenv("APPIMAGE");
  if (appimage == nullptr || *appimage == '\0') {
    return;
  }
  const std::string image = appimage;
  const char* home = g_getenv("HOME");
  if (home != nullptr && image + ".home" == home) {
    const char* host_home = g_getenv("HOST_HOME");
    if (host_home != nullptr && *host_home != '\0') {
      setenv("HOME", host_home, 1);
    } else {
      const passwd* entry = getpwuid(getuid());
      if (entry != nullptr && entry->pw_dir != nullptr && entry->pw_dir[0] != '\0') {
        setenv("HOME", entry->pw_dir, 1);
      }
    }
  }
  const char* config = g_getenv("XDG_CONFIG_HOME");
  if (config != nullptr && image + ".config" == config) {
    const char* host_config = g_getenv("HOST_XDG_CONFIG_HOME");
    if (host_config != nullptr && *host_config != '\0') {
      setenv("XDG_CONFIG_HOME", host_config, 1);
    } else {
      unsetenv("XDG_CONFIG_HOME");
    }
  }
}

} // namespace

int main(int argc, char* argv[]) {
  neutralizePortableDirs();
  setApplicationIdentity({.name = "appimage-manager", .envPrefix = "APPIMAGE_MANAGER"});
  // --settings runs the standalone settings window: skip the CLI parser, which
  // configures asset roots on the way and would make the GUI init throw.
  bool settings = false;
  std::optional<std::string> details;
  for (int index = 1; index < argc; ++index) {
    if (std::string(argv[index]) == "--settings") {
      settings = true;
    } else if (std::string(argv[index]) == "--details" && index + 1 < argc) {
      details = argv[++index];
    }
  }
  if (!settings && !details.has_value()) {
    const int cli_result = aim::runCli(argc, argv);
    if (cli_result >= 0) {
      return cli_result;
    }
  }
  std::optional<std::string> path;
  if (!settings && !details.has_value() && argc >= 2) {
    path = argv[1];
  }
  try {
    return aim::runApplication(path, settings, details);
  } catch (const std::exception& error) {
    AIM_LOG("fatal: %s", error.what());
    std::fprintf(stderr, "appimage-manager: %s\n", error.what());
  } catch (...) {
    AIM_LOG("fatal: unknown exception");
    std::fprintf(stderr, "appimage-manager: unknown exception\n");
  }
  return 1;
}
