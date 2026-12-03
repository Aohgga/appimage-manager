#include "app/app.h"
#include "app/cli.h"
#include "app/log.h"
#include "core/application_identity.h"

#include <cstdio>
#include <exception>
#include <optional>
#include <string>

int main(int argc, char* argv[]) {
  setApplicationIdentity({.name = "appimage-manager", .envPrefix = "APPIMAGE_MANAGER"});
  // --settings runs the standalone settings window: skip the CLI parser, which
  // configures asset roots on the way and would make the GUI init throw.
  bool settings = false;
  for (int index = 1; index < argc; ++index) {
    if (std::string(argv[index]) == "--settings") {
      settings = true;
      break;
    }
  }
  if (!settings) {
    const int cli_result = aim::runCli(argc, argv);
    if (cli_result >= 0) {
      return cli_result;
    }
  }
  std::optional<std::string> path;
  if (!settings && argc >= 2) {
    path = argv[1];
  }
  try {
    return aim::runApplication(path, settings);
  } catch (const std::exception& error) {
    AIM_LOG("fatal: %s", error.what());
    std::fprintf(stderr, "appimage-manager: %s\n", error.what());
  } catch (...) {
    AIM_LOG("fatal: unknown exception");
    std::fprintf(stderr, "appimage-manager: unknown exception\n");
  }
  return 1;
}
