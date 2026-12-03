#include "app/isolation.h"

#include "app/config.h"

#include <fstream>
#include <string_view>
#include <system_error>

namespace aim {

IsolationState loadIsolationDefaults() {
  const auto config = loadConfig();
  return IsolationState{.config = config.isolateConfig, .home = config.isolateHome};
}

std::filesystem::path isolationOverridePath(const std::string& slug) {
  return configPath().parent_path() / "isolation" / (slug + ".toml");
}

IsolationState resolveIsolation(const std::string& slug, const IsolationState& defaults) {
  IsolationState state = defaults;
  std::ifstream file(isolationOverridePath(slug));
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
    const std::string value = trimText(trimmed.substr(equals + 1));
    if (key == "config") {
      state.config = value == "true";
    } else if (key == "home") {
      state.home = value == "true";
    }
  }
  return state;
}

bool saveIsolationOverride(const std::string& slug, const IsolationState& state, const IsolationState& defaults) {
  const auto path = isolationOverridePath(slug);
  std::error_code error;
  if (state.config == defaults.config && state.home == defaults.home) {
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
    file << "config = " << (state.config ? "true" : "false") << "\n";
    file << "home = " << (state.home ? "true" : "false") << "\n";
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
