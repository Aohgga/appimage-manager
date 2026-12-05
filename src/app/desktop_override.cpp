#include "app/desktop_override.h"

#include "app/config.h"

#include <fstream>
#include <system_error>

namespace aim {

std::filesystem::path desktopOverridePath(const std::string& slug) {
  return configPath().parent_path() / "desktop" / (slug + ".toml");
}

DesktopOverride loadDesktopOverride(const std::string& slug) {
  DesktopOverride override;
  std::ifstream file(desktopOverridePath(slug));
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
    std::string value = stripInlineComment(trimText(trimmed.substr(equals + 1)));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
    }
    if (key == "name") {
      override.name = value;
    } else if (key == "comment") {
      override.comment = value;
    } else if (key == "categories") {
      override.categories = value;
    }
  }
  return override;
}

namespace {
bool isEmpty(const DesktopOverride& override) {
  return override.name.empty() && override.comment.empty() && override.categories.empty();
}
} // namespace

bool saveDesktopOverride(const std::string& slug, const DesktopOverride& override) {
  const auto path = desktopOverridePath(slug);
  std::error_code error;
  if (isEmpty(override)) {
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
    if (!override.name.empty()) {
      file << "name = \"" << override.name << "\"\n";
    }
    if (!override.comment.empty()) {
      file << "comment = \"" << override.comment << "\"\n";
    }
    if (!override.categories.empty()) {
      file << "categories = \"" << override.categories << "\"\n";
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
