#pragma once

#include <filesystem>
#include <string>

namespace aim {

// User overrides for the generated desktop entry; empty fields keep the values
// extracted from the AppImage.
struct DesktopOverride {
  std::string name;
  std::string comment;
  std::string categories;
};

std::filesystem::path desktopOverridePath(const std::string& slug);
DesktopOverride loadDesktopOverride(const std::string& slug);
// Removes the file when all fields are empty.
bool saveDesktopOverride(const std::string& slug, const DesktopOverride& override);

} // namespace aim
