#include "app/config.h"

#include <glib.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <string>

namespace aim {
namespace {
Palette builtinDarkPalette() {
  return {
      .primary = hex("#f7e9a8"),
      .onPrimary = hex("#302c1e"),
      .primaryContainer = hex("#585552"),
      .onPrimaryContainer = hex("#f7e9a8"),
      .secondary = hex("#b3b8ed"),
      .onSecondary = hex("#252740"),
      .secondaryContainer = hex("#444667"),
      .onSecondaryContainer = hex("#b3b8ed"),
      .tertiary = hex("#a0ddc0"),
      .onTertiary = hex("#1d3029"),
      .tertiaryContainer = hex("#3e5159"),
      .onTertiaryContainer = hex("#a0ddc0"),
      .error = hex("#ed8296"),
      .onError = hex("#3b2029"),
      .errorContainer = hex("#55364d"),
      .onErrorContainer = hex("#f68b9e"),
      .surface = hex("#15162e"),
      .onSurface = hex("#ece9f4"),
      .onSurfaceVariant = hex("#a5a7c6"),
      .surfaceContainerLow = hex("#1a1b35"),
      .surfaceContainer = hex("#20213d"),
      .surfaceContainerHigh = hex("#27284a"),
      .surfaceContainerHighest = hex("#2e2f58"),
      .outlineVariant = hex("#3e4166"),
      .shadow = hex("#0b0c1b"),
      .scrim = hex("#000000"),
      .hover = hex("#a0ddc0"),
      .onHover = hex("#1d3029"),
  };
}

Palette builtinLightPalette() {
  return {
      .primary = hex("#5058b1"),
      .onPrimary = hex("#f0eff7"),
      .primaryContainer = hex("#b2b5d8"),
      .onPrimaryContainer = hex("#3b3f95"),
      .secondary = hex("#555e88"),
      .onSecondary = hex("#f0eff7"),
      .secondaryContainer = hex("#b3b6cc"),
      .onSecondaryContainer = hex("#3e466f"),
      .tertiary = hex("#3b4168"),
      .onTertiary = hex("#fff0bd"),
      .tertiaryContainer = hex("#abaec3"),
      .onTertiaryContainer = hex("#3b4067"),
      .error = hex("#a53c59"),
      .onError = hex("#f0eff7"),
      .errorContainer = hex("#cbacbe"),
      .onErrorContainer = hex("#861d3f"),
      .surface = hex("#dcddea"),
      .onSurface = hex("#292b45"),
      .onSurfaceVariant = hex("#414765"),
      .surfaceContainerLow = hex("#d5d7e7"),
      .surfaceContainer = hex("#cfd2e4"),
      .surfaceContainerHigh = hex("#c2c6dd"),
      .surfaceContainerHighest = hex("#b5bad5"),
      .outlineVariant = hex("#a4aac9"),
      .shadow = hex("#333652"),
      .scrim = hex("#000000"),
      .hover = hex("#3b4168"),
      .onHover = hex("#fff0bd"),
  };
}
std::map<std::string, Color> readColorsSection(const std::filesystem::path& path, const std::string& section) {
  std::map<std::string, Color> colors;
  std::ifstream file(path);
  if (!file) {
    return colors;
  }
  bool active = false;
  const std::string wanted = "[" + section + "]";
  for (std::string line; std::getline(file, line);) {
    const std::string trimmed = trimText(line);
    if (trimmed.empty() || trimmed.front() == '#') {
      continue;
    }
    if (trimmed.front() == '[') {
      active = trimmed == wanted;
      continue;
    }
    if (!active) {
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
    Color color;
    if (tryParseHexColor(value, color)) {
      colors[key] = color;
    }
  }
  return colors;
}
} // namespace

std::string trimText(std::string_view text) {
  const auto start = text.find_first_not_of(" \t\r");
  if (start == std::string_view::npos) {
    return {};
  }
  const auto end = text.find_last_not_of(" \t\r");
  return std::string(text.substr(start, end - start + 1));
}

std::string stripInlineComment(std::string value) {
  if (value.size() >= 2 && value.front() == '"') {
    for (std::size_t index = 1; index < value.size(); ++index) {
      if (value[index] == '\\') {
        ++index;
        continue;
      }
      if (value[index] == '"') {
        const std::string rest = trimText(value.substr(index + 1));
        if (rest.empty() || rest.front() == '#') {
          return value.substr(0, index + 1);
        }
        return value;
      }
    }
    return value;
  }
  // Bare values keep a '#' that is not preceded by a space: URLs and args use one.
  const auto comment = value.find(" #");
  if (comment != std::string::npos) {
    return trimText(value.substr(0, comment));
  }
  return value;
}

std::string normalizeSystemdSlice(std::string_view value) {
  static constexpr std::string_view kDefault = "app-graphical.slice";
  static constexpr std::string_view kSuffix = ".slice";
  std::string clean;
  for (const char ch : value) {
    if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == '_' || ch == '-') {
      clean += ch;
    }
  }
  if (clean.size() <= kSuffix.size() || clean.compare(clean.size() - kSuffix.size(), kSuffix.size(), kSuffix) != 0) {
    return std::string(kDefault);
  }
  return clean;
}

std::filesystem::path configPath() {
  return std::filesystem::path(g_get_user_config_dir()) / "appimage-manager" / "config.toml";
}

std::filesystem::path colorsPath() {
  const std::filesystem::path config_home = g_get_user_config_dir();
  std::error_code error;
  const auto own = config_home / "appimage-manager" / "colors.toml";
  if (std::filesystem::exists(own, error)) {
    return own;
  }
  return config_home / "luciole" / "colors.toml";
}

std::filesystem::path compositorConfigPath() {
  return std::filesystem::path(g_get_user_config_dir()) / "umbriel" / "config.toml";
}

std::optional<float> compositorCornerRadius() {
  // umbriel writes [appearance] corner_radius in its config; CSD windows draw their
  // own frame, so they follow it instead of a hardcoded radius.
  std::ifstream file(compositorConfigPath());
  if (!file) {
    return std::nullopt;
  }
  bool appearance = false;
  for (std::string line; std::getline(file, line);) {
    const std::string trimmed = trimText(line);
    if (trimmed.empty() || trimmed.front() == '#') {
      continue;
    }
    if (trimmed.front() == '[') {
      appearance = trimmed == "[appearance]";
      continue;
    }
    if (!appearance) {
      continue;
    }
    const auto equals = trimmed.find('=');
    if (equals == std::string::npos) {
      continue;
    }
    if (trimText(trimmed.substr(0, equals)) != "corner_radius") {
      continue;
    }
    const std::string value = stripInlineComment(trimText(trimmed.substr(equals + 1)));
    const auto radius = std::atoi(value.c_str());
    if (radius >= 0) {
      return static_cast<float>(radius);
    }
  }
  return std::nullopt;
}

std::filesystem::path defaultAppsDir() {
  return std::filesystem::path(g_get_home_dir()) / "Applications";
}


Palette noctaliaPalette(int scheme) {
  Palette palette = builtinDarkPalette();
  static constexpr std::pair<std::string_view, Color Palette::*> kSlots[] = {
      {"primary", &Palette::primary},
      {"on_primary", &Palette::onPrimary},
      {"primary_container", &Palette::primaryContainer},
      {"on_primary_container", &Palette::onPrimaryContainer},
      {"secondary", &Palette::secondary},
      {"on_secondary", &Palette::onSecondary},
      {"secondary_container", &Palette::secondaryContainer},
      {"on_secondary_container", &Palette::onSecondaryContainer},
      {"tertiary", &Palette::tertiary},
      {"on_tertiary", &Palette::onTertiary},
      {"tertiary_container", &Palette::tertiaryContainer},
      {"on_tertiary_container", &Palette::onTertiaryContainer},
      {"error", &Palette::error},
      {"on_error", &Palette::onError},
      {"error_container", &Palette::errorContainer},
      {"on_error_container", &Palette::onErrorContainer},
      {"surface", &Palette::surface},
      {"on_surface", &Palette::onSurface},
      {"on_surface_variant", &Palette::onSurfaceVariant},
      {"surface_container_low", &Palette::surfaceContainerLow},
      {"surface_container", &Palette::surfaceContainer},
      {"surface_container_high", &Palette::surfaceContainerHigh},
      {"surface_container_highest", &Palette::surfaceContainerHighest},
      {"outline_variant", &Palette::outlineVariant},
      {"shadow", &Palette::shadow},
      {"scrim", &Palette::scrim},
      {"hover", &Palette::hover},
      {"on_hover", &Palette::onHover},
  };
  // Auto follows Noctalia's live [colors]; dark and light use their own section and
  // fall back to the built-in palettes, never to [colors] (which would make them no-ops).
  if (scheme == 2) {
    palette = builtinLightPalette();
  }
  const std::string section = scheme == 1 ? "dark" : scheme == 2 ? "light" : "colors";
  auto colors = readColorsSection(colorsPath(), section);
  for (const auto& [token, member] : kSlots) {
    if (const auto it = colors.find(std::string(token)); it != colors.end()) {
      palette.*member = it->second;
    }
  }
  return palette;
}


AppConfig loadConfig() {
  AppConfig config;
  config.installDir = defaultAppsDir().string();
  float legacyRadius = -1.0F;
  bool sawCornerScale = false;
  std::ifstream file(configPath());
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
    if (key == "install_dir" && !value.empty()) {
      config.installDir = value;
    } else if (key == "auto_run") {
      config.autoRun = value == "true";
    } else if (key == "layout") {
      config.layout = std::clamp(std::atoi(value.c_str()), 0, 1);
    } else if (key == "list_icon_size") {
      config.listIconSize = std::clamp(static_cast<float>(std::atof(value.c_str())), 24.0F, 64.0F);
    } else if (key == "grid_icon_size") {
      config.gridIconSize = std::clamp(static_cast<float>(std::atof(value.c_str())), 32.0F, 256.0F);
    } else if (key == "opacity") {
      config.opacity = std::clamp(static_cast<float>(std::atof(value.c_str())), 0.5F, 1.0F);
    } else if (key == "corner_radius_scale") {
      config.cornerRadiusScale = std::clamp(static_cast<float>(std::atof(value.c_str())), 0.0F, 2.0F);
      sawCornerScale = true;
    } else if (key == "ui_scale") {
      config.uiScale = std::clamp(static_cast<float>(std::atof(value.c_str())), 0.8F, 1.5F);
    } else if (key == "reduce_animations") {
      config.reduceAnimations = value == "true";
    } else if (key == "compact_menus") {
      config.compactMenus = value == "true";
    } else if (key == "show_borders") {
      config.showBorders = value == "true";
    } else if (key == "show_minimize") {
      config.showMinimize = value == "true";
    } else if (key == "show_maximize") {
      config.showMaximize = value == "true";
    } else if (key == "show_close") {
      config.showClose = value == "true";
    } else if (key == "radius") {
      // Older configs stored the window radius in px at a 12px base.
      legacyRadius = static_cast<float>(std::atof(value.c_str()));
    } else if (key == "scheme") {
      config.scheme = std::clamp(std::atoi(value.c_str()), 0, 2);
    } else if (key == "use_ssd") {
      config.useSSD = value == "true";
    } else if (key == "font_family") {
      config.fontFamily = value;
    } else if (key == "debug_logging") {
      config.debugLogging = value == "true";
    } else if (key == "window_width") {
      config.windowWidth = std::clamp(std::atoi(value.c_str()), 640, 4096);
    } else if (key == "window_height") {
      config.windowHeight = std::clamp(std::atoi(value.c_str()), 480, 4096);
    } else if (key == "sort_order") {
      config.sortOrder = std::clamp(std::atoi(value.c_str()), 0, 2);
    } else if (key == "language") {
      config.language = value;
    } else if (key == "notifications") {
      config.notifications = value == "true";
    } else if (key == "auto_check_updates") {
      config.autoCheckUpdates = value == "true";
    } else if (key == "sandbox") {
      config.sandbox = value == "true";
    } else if (key == "zsync_delta") {
      config.zsyncDelta = value == "true";
    } else if (key == "sandbox_strict") {
      config.sandboxStrict = value == "true";
    } else if (key == "share_fonts") {
      config.shareFonts = value == "true";
    } else if (key == "sandbox_network") {
      config.sandboxNetwork = value == "true";
    } else if (key == "systemd") {
      config.systemd = value == "true";
    } else if (key == "systemd_slice") {
      config.systemdSlice = value;
    } else if (key == "isolate_config") {
      config.isolateConfig = value == "true";
    } else if (key == "decoration") {
      // Older configs stored 0 auto / 1 server / 2 client.
      config.useSSD = std::atoi(value.c_str()) != 2;
    }
  }
  if (!sawCornerScale && legacyRadius >= 0.0F) {
    config.cornerRadiusScale = std::clamp(legacyRadius / 12.0F, 0.0F, 2.0F);
  }
  return config;
}

namespace {
std::string tomlEscape(std::string_view value) {
  std::string out;
  out.reserve(value.size());
  for (const char ch : value) {
    if (ch == '\\' || ch == '"') {
      out += '\\';
    }
    out += ch;
  }
  return out;
}
} // namespace

void saveConfig(const AppConfig& config) {
  std::error_code error;
  const auto path = configPath();
  std::filesystem::create_directories(path.parent_path(), error);
  // Write next to the target and rename: a crash mid-write must not truncate the config.
  const std::string temp = path.string() + ".tmp";
  std::ofstream file(temp, std::ios::trunc);
  if (!file) {
    return;
  }
  file << "install_dir = \"" << tomlEscape(config.installDir) << "\"\n";
  file << "auto_run = " << (config.autoRun ? "true" : "false") << "\n";
  file << "layout = " << config.layout << "\n";
  file << "list_icon_size = " << config.listIconSize << "\n";
  file << "grid_icon_size = " << config.gridIconSize << "\n";
  file << "opacity = " << config.opacity << "\n";
  file << "corner_radius_scale = " << config.cornerRadiusScale << "\n";
  file << "ui_scale = " << config.uiScale << "\n";
  file << "reduce_animations = " << (config.reduceAnimations ? "true" : "false") << "\n";
  file << "compact_menus = " << (config.compactMenus ? "true" : "false") << "\n";
  file << "show_borders = " << (config.showBorders ? "true" : "false") << "\n";
  file << "show_minimize = " << (config.showMinimize ? "true" : "false") << "\n";
  file << "show_maximize = " << (config.showMaximize ? "true" : "false") << "\n";
  file << "show_close = " << (config.showClose ? "true" : "false") << "\n";
  file << "scheme = " << config.scheme << "\n";
  file << "use_ssd = " << (config.useSSD ? "true" : "false") << "\n";
  file << "font_family = \"" << tomlEscape(config.fontFamily) << "\"\n";
  file << "debug_logging = " << (config.debugLogging ? "true" : "false") << "\n";
  file << "window_width = " << config.windowWidth << "\n";
  file << "window_height = " << config.windowHeight << "\n";
  file << "sort_order = " << config.sortOrder << "\n";
  file << "language = \"" << tomlEscape(config.language) << "\"\n";
  file << "notifications = " << (config.notifications ? "true" : "false") << "\n";
  file << "auto_check_updates = " << (config.autoCheckUpdates ? "true" : "false") << "\n";
  file << "sandbox = " << (config.sandbox ? "true" : "false") << "\n";
  file << "zsync_delta = " << (config.zsyncDelta ? "true" : "false") << "\n";
  file << "sandbox_strict = " << (config.sandboxStrict ? "true" : "false") << "\n";
  file << "share_fonts = " << (config.shareFonts ? "true" : "false") << "\n";
  file << "sandbox_network = " << (config.sandboxNetwork ? "true" : "false") << "\n";
  file << "systemd = " << (config.systemd ? "true" : "false") << "\n";
  file << "systemd_slice = \"" << tomlEscape(config.systemdSlice) << "\"\n";
  file << "isolate_config = " << (config.isolateConfig ? "true" : "false") << "\n";
  file.close();
  if (!file) {
    std::filesystem::remove(temp, error);
    return;
  }
  std::filesystem::rename(temp, path, error);
}

} // namespace aim
