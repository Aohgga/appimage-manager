#pragma once

#include "render/core/color.h"
#include "ui/palette.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace aim {

struct AppConfig {
  std::string installDir;
  bool autoRun = false;
  int layout = 0; // 0 list, 1 grid
  float listIconSize = 32.0F;
  float gridIconSize = 96.0F;
  float opacity = 1.0F;
  float cornerRadiusScale = 1.0F;
  float uiScale = 1.0F;
  bool reduceAnimations = false;
  bool showBorders = true;
  bool showMinimize = true;
  bool showMaximize = true;
  bool showClose = true;
  int scheme = 0; // 0 auto, 1 dark, 2 light
  bool useSSD = true; // let the compositor draw the window frame, like luciole useSSD
  std::string fontFamily; // empty = the system GTK font
  bool debugLogging = false;
  bool compactMenus = true;
  int windowWidth = 920;
  int windowHeight = 640;
  int sortOrder = 0; // 0 name, 1 size, 2 installed time
  std::string language; // empty = auto, "zh" / "en"
  // Portable isolation defaults: create <image>.config / <image>.home next to the
  // AppImage so the runtime keeps the app's files there instead of the real home.
  bool notifications = true;
  bool autoCheckUpdates = false;
  bool sandbox = true;
  bool zsyncDelta = false;
  bool sandboxStrict = false;
  bool shareFonts = true;
  bool sandboxNetwork = true;
  // Run apps in a systemd user scope (like app2unit/uwsm) instead of a pid namespace.
  bool systemd = true;
  // Slice the transient units land in (app2unit's default is app-graphical.slice).
  std::string systemdSlice = "app-graphical.slice";
  bool isolateConfig = false;
};

std::string trimText(std::string_view text);
// Drops a trailing comment from a hand-edited value ("\"x\"  # note", "true # note").
// Bare values only lose a comment after a space, so paths/args may contain '#'.
std::string stripInlineComment(std::string value);
// Keeps a systemd slice name usable, falling back to app-graphical.slice.
std::string normalizeSystemdSlice(std::string_view value);
std::filesystem::path configPath();
std::filesystem::path colorsPath();
std::filesystem::path defaultAppsDir();
Palette noctaliaPalette(int scheme);
// Compositor window corner radius (umbriel [appearance] corner_radius), if readable.
// CSD windows draw their own frame, so they have to match it.
std::filesystem::path compositorConfigPath();
std::optional<float> compositorCornerRadius();
AppConfig loadConfig();
void saveConfig(const AppConfig& config);

} // namespace aim
