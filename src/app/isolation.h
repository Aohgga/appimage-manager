#pragma once

#include <filesystem>
#include <string>

namespace aim {

// Portable isolation for one AppImage: the AppImage runtime looks for a directory
// named `<image>.config` and `<image>.home` next to the image and points
// XDG_CONFIG_HOME / HOME at them. The manager only creates or removes those
// directories; the runtime does the actual redirection.
struct IsolationState {
  bool config = false;
  bool home = false;
};

// Defaults from config.toml (`isolate_config`, `isolate_home`).
IsolationState loadIsolationDefaults();

// Per-app override: $XDG_CONFIG_HOME/appimage-manager/isolation/<slug>.toml.
// A missing file means "follow the defaults".
std::filesystem::path isolationOverridePath(const std::string& slug);
IsolationState resolveIsolation(const std::string& slug, const IsolationState& defaults);

// Writes the override, or deletes it when the state matches the defaults.
bool saveIsolationOverride(const std::string& slug, const IsolationState& state, const IsolationState& defaults);

} // namespace aim
