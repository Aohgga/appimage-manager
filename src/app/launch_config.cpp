#include "app/launch_config.h"

#include "app/config.h"

#include <fstream>
#include <system_error>

namespace aim {

std::filesystem::path launchConfigPath(const std::string& slug) {
  return configPath().parent_path() / "launch" / (slug + ".toml");
}

LaunchConfig loadLaunchConfig(const std::string& slug) {
  LaunchConfig config;
  std::ifstream file(launchConfigPath(slug));
  for (std::string line; std::getline(file, line);) {
    const std::string trimmed = trimText(line);
    if (trimmed.empty() || trimmed.front() == '#') {
      continue;
    }
    const auto equals = trimmed.find('=');
    if (equals == std::string::npos) {
      continue;
    }
    const std::string key = trimText(trimmed.substr(0, equals));
    const std::string value = stripInlineComment(trimText(trimmed.substr(equals + 1)));
    if (key == "args") {
      config.args = value;
    } else if (key == "env") {
      if (!value.empty()) {
        config.env.push_back(value);
      }
    } else if (key == "terminal") {
      config.terminal = value == "true";
    }
  }
  return config;
}

bool saveLaunchConfig(const std::string& slug, const LaunchConfig& config) {
  const auto path = launchConfigPath(slug);
  std::error_code error;
  if (config.args.empty() && config.env.empty() && !config.terminal) {
    std::filesystem::remove(path, error);
    return true;
  }
  std::filesystem::create_directories(path.parent_path(), error);
  const std::string temp = path.string() + ".tmp";
  {
    std::ofstream file(temp, std::ios::trunc);
    if (!file) {
      return false;
    }
    if (!config.args.empty()) {
      file << "args = " << config.args << "\n";
    }
    for (const auto& env : config.env) {
      file << "env = " << env << "\n";
    }
    if (config.terminal) {
      file << "terminal = true\n";
    }
    file.close();
    if (!file) {
      std::filesystem::remove(temp, error);
      return false;
    }
  }
  std::filesystem::rename(temp, path, error);
  return !error;
}

} // namespace aim
