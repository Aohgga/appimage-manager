#include "app/sandbox.h"

#include "app/config.h"

#include <fstream>
#include <system_error>

namespace aim {

std::filesystem::path sandboxOverridePath(const std::string& slug) {
  return configPath().parent_path() / "sandbox" / (slug + ".toml");
}

SandboxState resolveSandbox(const std::string& slug, const SandboxDefaults& defaults) {
  SandboxState state{
      .enabled = defaults.enabled, .network = defaults.network, .strict = defaults.strict, .maps = defaults.maps
  };
  std::ifstream file(sandboxOverridePath(slug));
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
    if (key == "enabled") {
      state.enabled = value == "true";
    } else if (key == "network") {
      state.network = value == "true";
    } else if (key == "strict") {
      state.strict = value == "true";
    } else if (key == "map") {
      if (!value.empty()) {
        state.maps.push_back(value);
      }
    }
  }
  return state;
}

bool saveSandboxOverride(const std::string& slug, const SandboxState& state, const SandboxDefaults& defaults) {
  const auto path = sandboxOverridePath(slug);
  std::error_code error;
  if (state.enabled == defaults.enabled && state.network == defaults.network && state.strict == defaults.strict &&
      state.maps == defaults.maps) {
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
    file << "enabled = " << (state.enabled ? "true" : "false") << "\n";
    file << "network = " << (state.network ? "true" : "false") << "\n";
    file << "strict = " << (state.strict ? "true" : "false") << "\n";
    for (const auto& map : state.maps) {
      file << "map = " << map << "\n";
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
