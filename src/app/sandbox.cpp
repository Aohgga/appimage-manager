#include "app/sandbox.h"

#include "app/config.h"

#include <fstream>
#include <system_error>

namespace aim {
namespace {

std::vector<std::string> splitString(const std::string& text, char delimiter) {
  std::vector<std::string> parts;
  std::size_t start = 0;
  while (true) {
    const auto position = text.find(delimiter, start);
    parts.push_back(text.substr(start, position == std::string::npos ? std::string::npos : position - start));
    if (position == std::string::npos) {
      break;
    }
    start = position + 1;
  }
  return parts;
}

} // namespace

std::vector<SandboxBind> parseSandboxMaps(const std::vector<std::string>& maps, const std::string& realHome) {
  std::vector<SandboxBind> result;
  for (const auto& entry : maps) {
    const auto parts = splitString(entry, ':');
    if (parts.empty() || parts.front().empty()) {
      continue;
    }
    SandboxBind bind{.source = parts.front(), .target = parts.front(), .readonly = false};
    if (parts.size() == 2 && !parts[1].empty()) {
      if (parts[1] == "ro" || parts[1] == "rw") {
        bind.readonly = parts[1] == "ro";
      } else {
        bind.target = parts[1];
      }
    } else if (parts.size() >= 3 && !parts[1].empty()) {
      bind.target = parts[1];
      bind.readonly = parts[2] == "ro";
    }
    const auto expand = [&realHome](std::string& value) {
      if (value.rfind("$HOME", 0) == 0) {
        value = realHome + value.substr(5);
      } else if (!value.empty() && value.front() == '~') {
        value = realHome + value.substr(1);
      }
    };
    expand(bind.source);
    expand(bind.target);
    result.push_back(bind);
  }
  return result;
}

std::filesystem::path sandboxOverridePath(const std::string& slug) {
  return configPath().parent_path() / "sandbox" / (slug + ".toml");
}

SandboxState resolveSandbox(const std::string& slug, const SandboxDefaults& defaults) {
  SandboxState state{
      .enabled = defaults.enabled, .network = defaults.network, .strict = defaults.strict, .maps = defaults.maps,
      .links = defaults.links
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
    } else if (key == "link") {
      if (!value.empty()) {
        state.links.push_back(value);
      }
    }
  }
  return state;
}

bool saveSandboxOverride(const std::string& slug, const SandboxState& state, const SandboxDefaults& defaults) {
  const auto path = sandboxOverridePath(slug);
  std::error_code error;
  if (state.enabled == defaults.enabled && state.network == defaults.network && state.strict == defaults.strict &&
      state.maps == defaults.maps && state.links == defaults.links) {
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
    for (const auto& link : state.links) {
      file << "link = " << link << "\n";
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
