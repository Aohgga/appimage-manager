#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace aim {

// Per-app launch customization, stored next to the isolation overrides.
// `args` is inserted verbatim before "$@" in the launcher; each env entry is KEY=VALUE.
struct LaunchConfig {
  std::string args;
  std::vector<std::string> env;
};

std::filesystem::path launchConfigPath(const std::string& slug);
LaunchConfig loadLaunchConfig(const std::string& slug);
// Removes the file when the config is empty.
bool saveLaunchConfig(const std::string& slug, const LaunchConfig& config);

} // namespace aim
