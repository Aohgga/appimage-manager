// Focused checks for the pure-ish helpers: config parsing, override files and the
// isolation state machine. Everything runs against a temporary XDG_CONFIG_HOME.

#include "app/config.h"
#include "app/desktop_override.h"
#include "app/isolation.h"
#include "app/launch_config.h"
#include "app/sandbox.h"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <string>
#include <unistd.h>

using namespace aim;

int main() {
  const auto root = std::filesystem::temp_directory_path() / ("aim-test-" + std::to_string(::getpid()));
  std::filesystem::create_directories(root);
  setenv("XDG_CONFIG_HOME", root.c_str(), 1);

  int failures = 0;
  const auto check = [&failures](bool ok, const char* what) {
    if (!ok) {
      std::fprintf(stderr, "FAIL: %s\n", what);
      ++failures;
    }
  };

  check(trimText("  a b  ") == "a b", "trimText strips surrounding spaces");
  check(trimText("\t\r ") == "", "trimText handles blank input");

  {
    DesktopOverride override;
    override.name = "My App";
    override.comment = "A comment";
    override.categories = "Utility;Test;";
    check(saveDesktopOverride("probe", override), "save desktop override");
    const auto loaded = loadDesktopOverride("probe");
    check(loaded.name == "My App", "desktop name roundtrip");
    check(loaded.comment == "A comment", "desktop comment roundtrip");
    check(loaded.categories == "Utility;Test;", "desktop categories roundtrip");
    check(loadDesktopOverride("missing").name.empty(), "missing override is empty");
    check(saveDesktopOverride("probe", DesktopOverride{}), "clear desktop override");
    check(loadDesktopOverride("probe").name.empty(), "cleared override is empty");
  }

  {
    LaunchConfig config;
    config.args = "--flag value";
    config.env = {"FOO=bar", "BAZ=1"};
    check(saveLaunchConfig("probe", config), "save launch config");
    const auto loaded = loadLaunchConfig("probe");
    check(loaded.args == "--flag value", "launch args roundtrip");
    check(loaded.env.size() == 2 && loaded.env.front() == "FOO=bar", "launch env roundtrip");
    check(saveLaunchConfig("probe", LaunchConfig{}), "clear launch config");
    check(loadLaunchConfig("probe").args.empty(), "cleared launch config is empty");
  }

  {
    const IsolationState defaults{.config = false};
    check(!resolveIsolation("probe", defaults).config, "isolation follows defaults");
    const IsolationState on{.config = true};
    check(saveIsolationOverride("probe", on, defaults), "save isolation override");
    const auto resolved = resolveIsolation("probe", defaults);
    check(resolved.config, "isolation override applied");
    check(saveIsolationOverride("probe", defaults, defaults), "clear isolation override");
    check(!resolveIsolation("probe", defaults).config, "isolation override cleared");
  }

  {
    const auto binds =
        parseSandboxMaps({"/a:/b:ro", "/c:rw", "~/d", "/e:/f", "$HOME/g:/h"}, "/home/u", "/apps/.x.AppImage");
    check(binds.size() == 5, "map count");
    check(binds[0].source == "/a" && binds[0].target == "/b" && binds[0].readonly, "map src:dst:ro");
    check(binds[1].source == "/c" && binds[1].target == "/c" && !binds[1].readonly, "map src:rw");
    check(binds[2].source == "/home/u/d" && binds[2].target == "/apps/.x.AppImage/d", "map ~ expansion");
    check(binds[3].source == "/e" && binds[3].target == "/f" && !binds[3].readonly, "map src:dst");
    check(binds[4].source == "/home/u/g" && binds[4].target == "/h", "map $HOME expansion");
    const auto app_binds =
        parseSandboxMaps({"~/libx:lib:rw", "~/liby:rw", "/mnt/z:lib:ro"}, "/home/u", "/apps/.x.AppImage");
    check(app_binds[0].target == "/apps/.x.AppImage/lib", "relative target lands in the hidden dir");
    check(app_binds[1].target == "/apps/.x.AppImage/liby", "omitted target mirrors $HOME inside the hidden dir");
    check(app_binds[2].target == "/apps/.x.AppImage/lib" && app_binds[2].readonly, "relative readonly target");
    const auto reverse_binds = parseSandboxMaps({"lib:~/.local/lib:rw"}, "/home/u", "/apps/.x.AppImage");
    check(reverse_binds[0].source == "/apps/.x.AppImage/lib", "relative source lands in the hidden dir");
    check(reverse_binds[0].target == "/home/u/.local/lib" && !reverse_binds[0].readonly, "relative source keeps its target");
  }

  std::error_code error;
  std::filesystem::remove_all(root, error);
  if (failures == 0) {
    std::printf("all unit checks passed\n");
    return 0;
  }
  std::printf("%d unit checks failed\n", failures);
  return 1;
}
