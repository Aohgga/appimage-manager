#include "app/installer.h"

#include "app/config.h"

#ifndef AIM_FHS_ROOTFS
#define AIM_FHS_ROOTFS ""
#endif
#include "app/desktop_override.h"
#include "app/sandbox.h"
#include "app/launch_config.h"

#include "app/updater.h"

#include "i18n/i18n.h"

#include <gio/gio.h>
#include <glib.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <pwd.h>
#include <unistd.h>
#include <optional>
#include <optional>
#include <string_view>
#include <system_error>
#include <vector>


namespace aim {
namespace {

std::string sanitizeName(std::string value) {
  for (auto& ch : value) {
    const auto byte = static_cast<unsigned char>(ch);
    // Non-ASCII bytes are kept: a Chinese or Cyrillic file name keeps its identity
    // instead of every such image collapsing into the same "appimage" slug.
    if (std::isalnum(byte) || byte >= 0x80 || ch == '.' || ch == '_' || ch == '-') {
      continue;
    }
    ch = '-';
  }
  while (!value.empty() && value.front() == '-') {
    value.erase(value.begin());
  }
  while (!value.empty() && value.back() == '-') {
    value.pop_back();
  }
  if (value.empty()) {
    value = "appimage";
  }
  return value;
}

std::string displayName(std::string value) {
  for (auto& ch : value) {
    if (ch == '_') {
      ch = ' ';
    }
  }
  while (!value.empty() && value.front() == ' ') {
    value.erase(value.begin());
  }
  while (!value.empty() && value.back() == ' ') {
    value.pop_back();
  }
  return value.empty() ? "AppImage" : value;
}

// Desktop entry values are single lines; strip control characters that would split a field.
std::string cleanDesktopValue(std::string value) {
  for (auto& ch : value) {
    if (ch == '\n' || ch == '\r' || ch == '\t') {
      ch = ' ';
    }
  }
  while (!value.empty() && value.back() == ' ') {
    value.pop_back();
  }
  return value;
}

bool runProcess(const std::vector<std::string>& args) {
  std::vector<gchar*> argv;
  argv.reserve(args.size() + 1);
  for (const auto& arg : args) {
    argv.push_back(const_cast<gchar*>(arg.c_str()));
  }
  argv.push_back(nullptr);
  gchar* standard_output = nullptr;
  gchar* standard_error = nullptr;
  GError* error = nullptr;
  gint wait_status = 0;
  const gboolean spawned =
      g_spawn_sync(nullptr, argv.data(), nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, &standard_output,
                   &standard_error, &wait_status, &error);
  g_free(standard_output);
  g_free(standard_error);
  if (error != nullptr) {
    g_error_free(error);
    return false;
  }
  return spawned != FALSE && g_spawn_check_wait_status(wait_status, nullptr);
}

std::optional<std::filesystem::path> findExisting(const std::filesystem::path& dir, const std::string& filename) {
  std::error_code error;
  if (!std::filesystem::is_directory(dir, error)) {
    return std::nullopt;
  }
  for (const auto& entry : std::filesystem::directory_iterator(dir, error)) {
    if (error) {
      break;
    }
    const auto name = entry.path().filename().string();
    if (name.size() == filename.size() && g_ascii_strcasecmp(name.c_str(), filename.c_str()) == 0) {
      return entry.path();
    }
  }
  return std::nullopt;
}

// The manager itself keeps no hidden XDG tree next to its image. Older builds
// created one; drop it when it holds nothing but empty scaffolding (and no links).
bool onlyEmptyDirectories(const std::filesystem::path& dir) {
  std::error_code error;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(dir, error)) {
    if (error) {
      return false;
    }
    if (entry.is_symlink() || !entry.is_directory(error)) {
      return false;
    }
  }
  return !error;
}

void removeEmptyScaffold(const std::filesystem::path& dir) {
  std::error_code error;
  if (!std::filesystem::is_directory(dir, error)) {
    return;
  }
  if (onlyEmptyDirectories(dir)) {
    std::filesystem::remove_all(dir, error);
  }
}

std::string detectIconExtension(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return {};
  }
  std::array<unsigned char, 4> head{};
  file.read(reinterpret_cast<char*>(head.data()), head.size());
  const auto count = static_cast<std::size_t>(file.gcount());
  if (count >= 3 && head[0] == 0x89 && head[1] == 0x50 && head[2] == 0x4E) {
    return ".png";
  }
  if (count >= 4 && head[0] == 0x3C && (head[1] == 's' || head[1] == '?' || head[1] == '!')) {
    return ".svg";
  }
  return {};
}

std::optional<std::uint64_t> findSquashfsOffset(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return std::nullopt;
  }
  constexpr std::array<char, 4> magic{'h', 's', 'q', 's'};
  // The runtime and its squashfs live at the start of the file. Cap the scan so a
  // corrupt or non-AppImage file cannot make us read gigabytes.
  constexpr std::uint64_t kMaxScan = 16ULL << 20;
  std::vector<char> buffer(1 << 20);
  std::uint64_t position = 0;
  while (file && position < kMaxScan) {
    file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    const auto count = static_cast<std::size_t>(file.gcount());
    if (count < magic.size()) {
      break;
    }
    const std::string_view view(buffer.data(), count);
    for (std::size_t found = 0; (found = view.find(std::string_view(magic.data(), magic.size()), found)) !=
                                std::string_view::npos;
         ++found) {
      // A real superblock follows the magic with a valid block_size and squashfs 4.0 major/minor.
      const auto absolute = position + found;
      std::uint32_t block_size = 0;
      std::uint16_t major = 0;
      std::uint16_t minor = 0;
      if (found + 32 <= view.size()) {
        std::memcpy(&block_size, view.data() + found + 12, sizeof(block_size));
        std::memcpy(&major, view.data() + found + 28, sizeof(major));
        std::memcpy(&minor, view.data() + found + 30, sizeof(minor));
      } else {
        std::ifstream probe(path, std::ios::binary);
        probe.seekg(static_cast<std::streamoff>(absolute + 12));
        probe.read(reinterpret_cast<char*>(&block_size), sizeof(block_size));
        probe.seekg(static_cast<std::streamoff>(absolute + 28));
        probe.read(reinterpret_cast<char*>(&major), sizeof(major));
        probe.read(reinterpret_cast<char*>(&minor), sizeof(minor));
      }
      const bool known_block = block_size == 4096 || block_size == 8192 || block_size == 16384 ||
          block_size == 32768 || block_size == 65536 || block_size == 131072 || block_size == 262144;
      if (known_block && major == 4 && minor == 0) {
        return absolute;
      }
    }
    if (count < magic.size()) {
      break;
    }
    position += count - (magic.size() - 1);
    file.clear();
    file.seekg(static_cast<std::streamoff>(position));
  }
  return std::nullopt;
}

// Files the AppImage bundles describe it better than its file name does: the
// desktop entry carries the real display name and category, and the icon is what
// the launcher should show. Both are extracted with unsquashfs; a missing piece is
// fine and falls back to the generated values.
struct BundledEntry {
  std::string name;
  std::string comment;
  std::string categories;
  std::string keywords;
  std::string startup_wm_class;
  std::string version;
  std::string generic_name;
  std::string mime_types;
  std::string update_information;
  std::filesystem::path icon;
  std::filesystem::path temp;
};

BundledEntry extractBundledEntry(const std::filesystem::path& appimage) {
  BundledEntry entry;
  const auto offset = findSquashfsOffset(appimage);
  if (!offset.has_value()) {
    return entry;
  }
  gchar* temp_dir = g_dir_make_tmp("appimage-manager-entry-XXXXXX", nullptr);
  if (temp_dir == nullptr) {
    return entry;
  }
  entry.temp = temp_dir;
  g_free(temp_dir);
  const std::string squashfs_offset = std::to_string(*offset);
  const auto unsquashfs = [&](std::initializer_list<std::string_view> paths) {
    std::vector<std::string> args = {"unsquashfs", "-no-progress", "-o", squashfs_offset, "-d", entry.temp.string(),
                                     appimage.string()};
    for (const auto path : paths) {
      args.emplace_back(path);
    }
    runProcess(args);
  };

  unsquashfs({"*.desktop"});
  std::error_code error;
  std::filesystem::path desktop_file;
  for (const auto& candidate : std::filesystem::directory_iterator(entry.temp, error)) {
    if (candidate.is_regular_file() && candidate.path().extension() == ".desktop") {
      desktop_file = candidate.path();
      break;
    }
  }
  std::string icon_name;
  if (!desktop_file.empty()) {
    GKeyFile* key_file = g_key_file_new();
    if (g_key_file_load_from_file(key_file, desktop_file.c_str(), G_KEY_FILE_NONE, nullptr)) {
      const auto read = [&](const char* key) -> std::string {
        gchar* value = g_key_file_get_string(key_file, "Desktop Entry", key, nullptr);
        std::string result = value != nullptr ? value : "";
        g_free(value);
        return cleanDesktopValue(result);
      };
      entry.name = read("Name");
      entry.comment = read("Comment");
      entry.categories = read("Categories");
      entry.keywords = read("Keywords");
      entry.startup_wm_class = read("StartupWMClass");
      entry.version = read("X-AppImage-Version");
      entry.generic_name = read("GenericName");
      entry.mime_types = read("MimeType");
      entry.update_information = read("X-AppImage-UpdateInformation");
      icon_name = read("Icon");
    }
    g_key_file_free(key_file);
  }

  // .DirIcon is the portable icon slot; fall back to the icon the desktop entry names.
  unsquashfs({".DirIcon"});
  std::filesystem::path icon_path = entry.temp / ".DirIcon";
  if (!std::filesystem::is_regular_file(icon_path, error)) {
    // .DirIcon is usually a chain of relative symlinks into the image; pull every target.
    std::string relative = ".DirIcon";
    for (int depth = 0; depth < 6; ++depth) {
      const auto local = entry.temp / relative;
      if (!std::filesystem::is_symlink(local, error)) {
        break;
      }
      const auto target = std::filesystem::read_symlink(local, error);
      if (error || target.empty()) {
        break;
      }
      std::string next = (std::filesystem::path(relative).parent_path() / target).lexically_normal().string();
      while (!next.empty() && next.front() == '/') {
        next.erase(next.begin());
      }
      relative = std::move(next);
      unsquashfs({relative});
    }
    icon_path = entry.temp / relative;
  }
  if (!std::filesystem::is_regular_file(icon_path, error) && !icon_name.empty()) {
    const std::string name = std::filesystem::path(icon_name).filename().string();
    unsquashfs(
        {"usr/share/icons/hicolor/256x256/apps/" + name + ".png",
         "usr/share/icons/hicolor/256x256/apps/" + name + ".svg",
         "usr/share/icons/hicolor/scalable/apps/" + name + ".svg",
         "usr/share/icons/hicolor/128x128/apps/" + name + ".png",
         "usr/share/icons/hicolor/apps/" + name + ".png"}
    );
    for (const auto& candidate :
         {entry.temp / "usr/share/icons/hicolor/256x256/apps" / (name + ".png"),
          entry.temp / "usr/share/icons/hicolor/256x256/apps" / (name + ".svg"),
          entry.temp / "usr/share/icons/hicolor/scalable/apps" / (name + ".svg"),
          entry.temp / "usr/share/icons/hicolor/128x128/apps" / (name + ".png"),
          entry.temp / "usr/share/icons/hicolor/apps" / (name + ".png")}) {
      if (std::filesystem::is_regular_file(candidate, error)) {
        icon_path = candidate;
        break;
      }
    }
  }
  if (std::filesystem::is_regular_file(icon_path, error) && !detectIconExtension(icon_path).empty()) {
    entry.icon = icon_path;
  }
  return entry;
}

void removeFileQuietly(const std::filesystem::path& path) {
  std::error_code error;
  std::filesystem::remove(path, error);
}

bool isElfExecutable(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }
  unsigned char magic[4] = {};
  file.read(reinterpret_cast<char*>(magic), sizeof(magic));
  return file.gcount() == static_cast<std::streamsize>(sizeof(magic)) && magic[0] == 0x7F && magic[1] == 'E' &&
      magic[2] == 'L' && magic[3] == 'F';
}

// All portable data for one image lives in a single hidden directory next to it:
//   ~/Applications/.<image name>/{config,home,share,cache}
// The launcher points XDG_CONFIG_HOME / HOME / XDG_DATA_HOME / XDG_CACHE_HOME into it.
std::filesystem::path sandboxRoot(const std::filesystem::path& appimage) {
  return appimage.parent_path() / ("." + appimage.filename().string());
}

// A previous build kept the app's files under isolated/<kind>/<name>. The XDG layout
// expects them under config/cache/share/state, so move them back once.
void migrateIsolatedRootsBack(const std::filesystem::path& root) {
  const std::pair<const char*, const char*> kinds[] = {
      {"config", "config"},
      {"data", "share"},
      {"state", "state"},
      {"cache", "cache"},
  };
  std::error_code error;
  for (const auto& [kind, legacy] : kinds) {
    std::filesystem::directory_iterator it(root / "isolated" / kind, error);
    if (error) {
      continue;
    }
    for (const auto& entry : it) {
      const auto target = root / legacy / entry.path().filename();
      std::error_code entry_error;
      if (std::filesystem::exists(target, entry_error)) {
        continue;
      }
      std::filesystem::create_directories(target.parent_path(), entry_error);
      std::filesystem::rename(entry.path(), target, entry_error);
    }
  }
  // Only remove the old tree once it is empty; home/abs entries are left alone.
  for (const char* kind : {"config", "data", "state", "cache"}) {
    std::filesystem::remove(root / "isolated" / kind, error);
  }
  std::filesystem::remove(root / "isolated", error);
}

// Older builds wrote the dirs directly next to the image (<image>.config, and on
// disable <image>.config.off, <image>.config.off-2, ...). Collect every variant so
// none of them is left loose in the applications directory.
struct LegacyPortableDir {
  std::filesystem::path path;
  std::string kind;
  int priority = 0;
};

std::vector<LegacyPortableDir> legacyPortableDirs(const std::filesystem::path& appimage) {
  std::vector<LegacyPortableDir> found;
  std::error_code error;
  const auto parent = appimage.parent_path();
  if (parent.empty() || !std::filesystem::is_directory(parent, error)) {
    return found;
  }
  const std::string prefix = appimage.filename().string() + ".";
  for (const auto& entry : std::filesystem::directory_iterator(parent, error)) {
    if (error) {
      break;
    }
    std::error_code type_error;
    if (!entry.is_directory(type_error)) {
      continue;
    }
    const std::string name = entry.path().filename().string();
    if (name.rfind(prefix, 0) != 0) {
      continue;
    }
    const std::string rest = name.substr(prefix.size());
    for (const char* kind : {"config", "home", "share", "cache"}) {
      const std::string plain = kind;
      if (rest == plain) {
        found.push_back({.path = entry.path(), .kind = plain, .priority = 3});
        break;
      }
      if (rest == plain + ".off") {
        found.push_back({.path = entry.path(), .kind = plain, .priority = 2});
        break;
      }
      const std::string off_prefix = plain + ".off-";
      if (rest.rfind(off_prefix, 0) == 0) {
        found.push_back({.path = entry.path(), .kind = plain, .priority = 1});
        break;
      }
    }
  }
  return found;
}

// Copies what is missing from `from` into `to`, then deletes `from`; files already
// present in `to` win.
void mergeDirectoryInto(const std::filesystem::path& from, const std::filesystem::path& to) {
  std::error_code error;
  std::filesystem::create_directories(to, error);
  std::vector<std::filesystem::path> entries;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(from, error)) {
    if (error) {
      break;
    }
    entries.push_back(entry.path());
  }
  for (const auto& path : entries) {
    std::error_code relative_error;
    const auto relative = std::filesystem::relative(path, from, relative_error);
    if (relative_error || relative.empty()) {
      continue;
    }
    const auto target = to / relative;
    std::error_code type_error;
    if (std::filesystem::is_directory(path, type_error)) {
      std::filesystem::create_directories(target, type_error);
    } else if (std::filesystem::is_regular_file(path, type_error) &&
               !std::filesystem::exists(target, type_error)) {
      std::filesystem::create_directories(target.parent_path(), type_error);
      std::filesystem::copy_file(path, target, std::filesystem::copy_options::none, type_error);
    }
  }
  std::filesystem::remove_all(from, error);
}

// Moves legacy dirs into the hidden dir; the active one is renamed, older copies
// are merged in so no loose `.off` directory remains next to the image.
void migrateLegacyPortable(const std::filesystem::path& appimage, const std::filesystem::path& root) {
  auto legacy = legacyPortableDirs(appimage);
  if (legacy.empty()) {
    return;
  }
  std::sort(legacy.begin(), legacy.end(), [](const LegacyPortableDir& a, const LegacyPortableDir& b) {
    return a.priority > b.priority;
  });
  for (const auto& item : legacy) {
    std::error_code error;
    if (item.kind == "cache") {
      // Caches are rebuildable; dropping the old copies avoids copying hundreds
      // of megabytes into the new directory.
      std::filesystem::remove_all(item.path, error);
      continue;
    }
    const auto target = root / item.kind;
    if (!std::filesystem::exists(target, error)) {
      std::filesystem::create_directories(root, error);
      std::filesystem::rename(item.path, target, error);
      if (!error) {
        continue;
      }
    }
    mergeDirectoryInto(item.path, target);
  }
}

// Creates the subdirectories the isolated environment points at. Disabled
// isolation leaves an existing sandbox alone: it still holds the app's data.
void createSandboxDirs(const std::filesystem::path& root, const IsolationState& state) {
  std::error_code error;
  if (state.config) {
    std::filesystem::create_directories(root / "config", error);
    std::filesystem::create_directories(root / "cache", error);
    std::filesystem::create_directories(root / "share", error);
    std::filesystem::create_directories(root / "state", error);
  }
}

// Older builds let apps write into home/.config even with config isolation off.
// Move that content to wherever config lives now: the sandbox config dir when
// config isolation is on, otherwise the real user config dir.
void migrateNestedConfig(const std::filesystem::path& root, const std::filesystem::path& target) {
  const auto nested = root / "home" / ".config";
  std::error_code error;
  if (!std::filesystem::exists(nested, error)) {
    return;
  }
  if (!std::filesystem::exists(target, error)) {
    std::filesystem::create_directories(target, error);
    std::filesystem::rename(nested, target, error);
    return;
  }
  mergeDirectoryInto(nested, target);
}

// Desktop entry values escape backslashes; newlines/tabs were already folded to spaces
// by cleanDesktopValue when the value was read.
std::string escapeDesktopValue(std::string_view value) {
  std::string out;
  out.reserve(value.size());
  for (const char ch : value) {
    if (ch == '\\') {
      out += "\\\\";
    } else {
      out += ch;
    }
  }
  return out;
}

// Desktop entries quote Exec arguments; an unescaped quote or backslash in the install
// path would otherwise produce an entry that never launches.
std::string quoteExecArgument(std::string_view value) {
  std::string out;
  out.reserve(value.size() + 2);
  for (const char ch : value) {
    if (ch == '%') {
      // '%' introduces field codes (%U, %f) inside Exec; a literal one must be doubled.
      out += "%%";
      continue;
    }
    if (ch == '\\' || ch == '"' || ch == '`' || ch == '$') {
      out += '\\';
    }
    out += ch;
  }
  return out;
}

// Exports the AppImage icon into the hicolor theme (for launchers) and the list cache.
void exportIcon(
    const BundledEntry& bundled, const std::string& slug, const std::filesystem::path& icons_dir,
    const std::filesystem::path& theme_icons_dir
) {
  std::error_code error;
  std::string icon_extension;
  if (!bundled.icon.empty()) {
    icon_extension = detectIconExtension(bundled.icon);
  }
  removeFileQuietly(theme_icons_dir / "hicolor" / "scalable" / "apps" / (slug + ".svg"));
  removeFileQuietly(theme_icons_dir / "hicolor" / "256x256" / "apps" / (slug + ".png"));
  removeFileQuietly(theme_icons_dir / "hicolor" / "256x256" / "apps" / (slug + ".svg"));
  removeFileQuietly(icons_dir / (slug + ".png"));
  removeFileQuietly(icons_dir / (slug + ".svg"));
  if (icon_extension.empty()) {
    return;
  }
  const auto destination = icon_extension == ".svg"
      ? theme_icons_dir / "hicolor" / "scalable" / "apps" / (slug + icon_extension)
      : theme_icons_dir / "hicolor" / "256x256" / "apps" / (slug + icon_extension);
  std::filesystem::create_directories(destination.parent_path(), error);
  std::filesystem::copy_file(bundled.icon, destination, std::filesystem::copy_options::overwrite_existing, error);
  std::filesystem::permissions(
      destination,
      std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
          std::filesystem::perms::group_read | std::filesystem::perms::others_read,
      std::filesystem::perm_options::replace, error
  );
  std::filesystem::create_directories(icons_dir, error);
  std::filesystem::copy_file(
      bundled.icon, icons_dir / (slug + icon_extension), std::filesystem::copy_options::overwrite_existing, error
  );
  if (!error) {
    // A real icon supersedes an earlier "nothing extractable" marker.
    removeFileQuietly(icons_dir / (slug + ".none"));
  }
}

// install() and refreshStale() share this so a replaced AppImage gets the same desktop
// entry as a fresh install.
std::optional<std::filesystem::path> writeDesktopEntry(
    const std::filesystem::path& applications_dir, const std::string& slug,
    const std::filesystem::path& launcher, const BundledEntry& bundled, const std::string& name,
    const std::string& version
) {
  std::filesystem::path desktop_path = applications_dir / (slug + ".desktop");
  if (const auto existing = findExisting(applications_dir, slug + ".desktop"); existing.has_value()) {
    desktop_path = *existing;
  }

  // User overrides win over the values extracted from the image.
  const DesktopOverride override = loadDesktopOverride(slug);
  const std::string desktop_name = override.name.empty() ? name : override.name;
  const std::string desktop_comment = override.comment.empty() ? bundled.comment : override.comment;
  const std::string desktop_categories =
      override.categories.empty() ? (bundled.categories.empty() ? "Utility;" : bundled.categories)
                                  : override.categories;
  std::string desktop = "[Desktop Entry]\n"
                        "Type=Application\n"
                        "Name=" + escapeDesktopValue(cleanDesktopValue(desktop_name)) + "\n";
  if (!bundled.generic_name.empty()) {
    desktop += "GenericName=" + escapeDesktopValue(bundled.generic_name) + "\n";
  }
  if (!desktop_comment.empty()) {
    desktop += "Comment=" + escapeDesktopValue(desktop_comment) + "\n";
  }
  // The launcher owns the runner and the isolated environment; the desktop entry
  // only has to start it.
  desktop += "Exec=\"" + quoteExecArgument(launcher.string()) + "\" %U\n";
  desktop += "Icon=" + slug + "\n";
  desktop += "Terminal=false\n";
  desktop += "Categories=" + escapeDesktopValue(desktop_categories) + "\n";
  if (!bundled.mime_types.empty()) {
    desktop += "MimeType=" + escapeDesktopValue(bundled.mime_types) + "\n";
  }
  if (!bundled.keywords.empty()) {
    desktop += "Keywords=" + escapeDesktopValue(bundled.keywords) + "\n";
  }
  if (!bundled.startup_wm_class.empty()) {
    desktop += "StartupWMClass=" + escapeDesktopValue(bundled.startup_wm_class) + "\n";
  }
  if (!version.empty()) {
    desktop += "X-AppImage-Version=" + version + "\n";
  }
  // Kept verbatim: update checks read it back from this entry without reopening the image.
  if (!bundled.update_information.empty()) {
    desktop += "X-AppImage-UpdateInformation=" + bundled.update_information + "\n";
  }

  GError* gerror = nullptr;
  if (!g_file_set_contents(desktop_path.c_str(), desktop.c_str(), static_cast<gssize>(desktop.size()), &gerror)) {
    std::fprintf(
        stderr, "appimage-manager: cannot write %s: %s\n", desktop_path.c_str(),
        gerror != nullptr ? gerror->message : "unknown error"
    );
    if (gerror != nullptr) {
      g_error_free(gerror);
    }
    return std::nullopt;
  }
  std::error_code error;
  std::filesystem::permissions(
      desktop_path,
      std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
          std::filesystem::perms::group_read | std::filesystem::perms::others_read,
      std::filesystem::perm_options::replace, error
  );
  runProcess({"update-desktop-database", applications_dir.string()});
  return desktop_path;
}

} // namespace

Installer::Installer()
    : m_appsDir(std::filesystem::path(g_get_home_dir()) / "Applications"),
      m_applicationsDir(std::filesystem::path(g_get_user_data_dir()) / "applications"),
      m_iconsDir(std::filesystem::path(g_get_user_cache_dir()) / "appimage-manager" / "icons"),
      m_themeIconsDir(std::filesystem::path(g_get_user_data_dir()) / "icons"),
      m_launcherDir(std::filesystem::path(g_get_user_data_dir()) / "appimage-manager" / "launchers") {
  // Drop records of images removed behind our back; files dropped into the directory
  // by hand still show up through the scan.
  if (m_registry.pruneMissing()) {
    m_registry.save();
  }
}

void Installer::setAppsDir(std::filesystem::path dir) {
  std::error_code error;
  if (dir.empty()) {
    return;
  }
  // Nothing expands a typed "~/Apps"; do it here so the setting is not taken literally.
  const std::string text = dir.string();
  if (text == "~" || text.rfind("~/", 0) == 0) {
    dir = std::filesystem::path(g_get_home_dir()) / text.substr(text == "~" ? 1 : 2);
  }
  m_appsDir = std::move(dir);
  std::filesystem::create_directories(m_appsDir, error);
}

std::optional<AppImageInfo> Installer::inspect(const std::filesystem::path& appimage, std::string& error) {
  std::error_code fs_error;
  if (!std::filesystem::exists(appimage, fs_error)) {
    error = i18n::tr("error.file-not-found") + appimage.string();
    return std::nullopt;
  }

  AppImageInfo info;
  info.path = std::filesystem::absolute(appimage, fs_error);
  if (fs_error) {
    info.path = appimage;
  }

  // Install as the app name without architecture/platform/version suffixes, e.g.
  // "ELYTerminal-0.2.8-linux-x86_64.AppImage" becomes "ELYTerminal.AppImage".
  std::string stem = appimage.stem().string();
  static constexpr std::string_view kSuffixes[] = {
      "-linux-x86_64", "-linux-amd64", "-linux-aarch64", "-linux-arm64", "-linux64",
      "-x86_64",       "-amd64",       "-aarch64",     "-arm64",       "-i686",
      "-i386",         "-linux",       "-musl",        "-glibc",       "-gnu",
  };
  bool changed = true;
  while (changed) {
    changed = false;
    for (const std::string_view suffix : kSuffixes) {
      if (stem.size() > suffix.size() && stem.ends_with(suffix)) {
        stem.resize(stem.size() - suffix.size());
        changed = true;
        break;
      }
    }
    if (changed) {
      continue;
    }
    if (const auto dash = stem.rfind('-'); dash != std::string::npos && dash + 1 < stem.size()) {
      const std::string tail = stem.substr(dash + 1);
      bool digits = tail.find_first_of("0123456789") != std::string::npos;
      bool version_like = true;
      for (const char ch : tail) {
        const auto byte = static_cast<unsigned char>(ch);
        if (!std::isdigit(byte) && ch != '.') {
          version_like = false;
          break;
        }
      }
      if (digits && version_like && dash > 0) {
        if (info.version.empty()) {
          info.version = tail;
        }
        stem.resize(dash);
        changed = true;
      }
    }
  }

  info.name = displayName(stem);
  info.slug = sanitizeName(stem);

  error.clear();
  return info;
}

bool Installer::isInstalled(const std::string& slug) const {
  // The registry is the authority: it keeps the installed path, checksum and version.
  // Files dropped into the directory by hand still count through the scan.
  if (const auto record = m_registry.find(slug); record.has_value()) {
    std::error_code record_error;
    if (std::filesystem::is_regular_file(record->path, record_error)) {
      return true;
    }
  }
  return findExisting(m_appsDir, slug + ".AppImage").has_value();
}

InstallResult Installer::install(const AppImageInfo& info, InstallMode mode) {
  InstallResult result;
  if (!isElfExecutable(info.path)) {
    result.message = i18n::tr("error.not-appimage");
    return result;
  }
  std::error_code error;
  std::filesystem::create_directories(m_appsDir, error);
  std::filesystem::create_directories(m_applicationsDir, error);

  const std::string slug = sanitizeName(info.slug);
  std::filesystem::path target = m_appsDir / (slug + ".AppImage");
  std::string suffix;
  if (mode == InstallMode::KeepBoth) {
    if (std::filesystem::exists(target, error)) {
      int index = 2;
      do {
        suffix = "-" + std::to_string(index++);
        target = m_appsDir / (slug + suffix + ".AppImage");
      } while (std::filesystem::exists(target, error));
    }
  } else if (const auto existing = findExisting(m_appsDir, slug + ".AppImage"); existing.has_value()) {
    target = *existing;
  }

  const auto source_path = std::filesystem::weakly_canonical(info.path, error);
  const auto target_path = std::filesystem::weakly_canonical(target, error);
  if (source_path == target_path) {
    // Re-installing the file that already lives in the applications directory.
  } else {
    std::filesystem::copy_file(info.path, target, std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
      result.message = i18n::tr("error.cannot-write") + target.string() + "：" + error.message();
      return result;
    }
  }
  std::filesystem::permissions(
      target,
      std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
          std::filesystem::perms::owner_exec | std::filesystem::perms::group_read |
          std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
          std::filesystem::perms::others_exec,
      std::filesystem::perm_options::replace, error
  );

  const std::string final_slug = target.stem().string();
  BundledEntry bundled = extractBundledEntry(target);
  // The ELF .upd_info section is the canonical update source (appimagetool writes it);
  // the desktop entry inside the image usually has no X-AppImage-UpdateInformation.
  if (bundled.update_information.empty()) {
    bundled.update_information = readUpdateInformation(target);
  }

  // The icon the AppImage bundles goes into the hicolor theme (launchers resolve
  // "Icon=<slug>" through it) and into the list cache. refreshStale() reuses this.
  exportIcon(bundled, final_slug, m_iconsDir, m_themeIconsDir);
  std::error_code cleanup_error;
  if (!bundled.temp.empty()) {
    std::filesystem::remove_all(bundled.temp, cleanup_error);
  }

  std::string name = bundled.name.empty() ? info.name : bundled.name;
  if (!suffix.empty() && name.size() > 1) {
    name += " " + suffix.substr(1);
  }
  const std::string version = bundled.version.empty() ? info.version : bundled.version;

  // The manager's own image is installed without hidden XDG dirs or a sandbox, so a
  // self install stays readable and needs no bubblewrap on the target distribution.
  const bool self = isSelf(info.path);
  InstalledApp applied;
  applied.appimagePath = target;
  applied.slug = final_slug;
  if (!self) {
    applyIsolation(applied);
  }
  const auto launcher = launcherPath(final_slug);
  if (!writeLauncher(applied, isolationFor(applied), self)) {
    result.message = i18n::tr("error.cannot-write") + launcher.string();
    return result;
  }

  const auto desktop_path = writeDesktopEntry(m_applicationsDir, final_slug, launcher, bundled, name, version);
  if (!desktop_path.has_value()) {
    result.message = i18n::tr("error.desktop-write");
    return result;
  }

  InstallRecord record;
  record.id = final_slug;
  record.name = name;
  record.version = version;
  record.path = target;
  record.desktop = *desktop_path;
  record.checksum = checksumSha256(target);
  std::error_code record_size_error;
  record.size = std::filesystem::file_size(target, record_size_error);
  if (record_size_error) {
    record.size = 0;
  }
  record.updateInformation = bundled.update_information;
  m_registry.upsert(record);
  m_registry.save();

  result.ok = true;
  result.installedAppImage = target;
  result.installedDesktop = *desktop_path;
  result.message = suffix.empty() ? i18n::tr("notice.installed") : i18n::tr("notice.installed-another");
  return result;
}

std::vector<InstalledApp> Installer::listInstalled() {
  if (m_registry.pruneMissing()) {
    m_registry.save();
  }
  std::vector<InstalledApp> apps;
  bool registry_changed = false;
  std::error_code error;
  if (!std::filesystem::is_directory(m_appsDir, error)) {
    return apps;
  }
  for (const auto& entry : std::filesystem::directory_iterator(m_appsDir, error)) {
    if (error) {
      break;
    }
    std::error_code file_error;
    const std::string extension = entry.path().extension().string();
    if (!entry.is_regular_file(file_error) || g_ascii_strcasecmp(extension.c_str(), ".AppImage") != 0) {
      continue;
    }
    InstalledApp app;
    app.appimagePath = entry.path();
    app.slug = entry.path().stem().string();
    app.name = displayName(app.slug);
    app.size = std::filesystem::file_size(entry.path(), file_error);
    if (file_error) {
      app.size = 0;
    }
    if (const auto desktop = findExisting(m_applicationsDir, app.slug + ".desktop"); desktop.has_value()) {
      app.desktopPath = *desktop;
      GKeyFile* key_file = g_key_file_new();
      if (g_key_file_load_from_file(key_file, desktop->c_str(), G_KEY_FILE_NONE, nullptr)) {
        gchar* name = g_key_file_get_string(key_file, "Desktop Entry", "Name", nullptr);
        if (name != nullptr && name[0] != '\0') {
          app.name = name;
        }
        g_free(name);
        gchar* version = g_key_file_get_string(key_file, "Desktop Entry", "X-AppImage-Version", nullptr);
        if (version != nullptr) {
          app.version = version;
        }
        g_free(version);
        gchar* comment = g_key_file_get_string(key_file, "Desktop Entry", "Comment", nullptr);
        if (comment != nullptr) {
          app.description = comment;
        }
        g_free(comment);
        gchar* update = g_key_file_get_string(key_file, "Desktop Entry", "X-AppImage-UpdateInformation", nullptr);
        if (update != nullptr) {
          app.updateInformation = update;
        }
        g_free(update);
      }
      g_key_file_free(key_file);
    }
    // An AppImage replaced behind our back leaves a stale desktop entry and icon; the
    // list would otherwise keep showing the old name, version and artwork.
    refreshStale(app);
    if (!m_registry.find(app.slug).has_value()) {
      // A missing record (fresh directory, dropped-in file, deleted registry) is
      // rebuilt from what is on disk, so "is this installed" stays answerable.
      InstallRecord record;
      record.id = app.slug;
      record.name = app.name;
      record.version = app.version;
      record.path = app.appimagePath;
      record.desktop = app.desktopPath;
      record.checksum = checksumSha256(app.appimagePath);
      std::error_code record_size_error;
      record.size = std::filesystem::file_size(app.appimagePath, record_size_error);
      if (record_size_error) {
        record.size = 0;
      }
      record.updateInformation = app.updateInformation;
      m_registry.upsert(record);
      registry_changed = true;
    }
    apps.push_back(std::move(app));
  }
  if (registry_changed) {
    m_registry.save();
  }
  std::sort(apps.begin(), apps.end(), [](const InstalledApp& a, const InstalledApp& b) {
    return g_ascii_strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
  });
  return apps;
}

bool Installer::registerDesktop(InstalledApp& app) {
  std::string inspect_error;
  const auto info = inspect(app.appimagePath, inspect_error);
  if (!info.has_value()) {
    return false;
  }
  const std::string slug = app.appimagePath.stem().string();
  BundledEntry bundled = extractBundledEntry(app.appimagePath);
  if (bundled.update_information.empty()) {
    bundled.update_information = readUpdateInformation(app.appimagePath);
  }

  std::string name = bundled.name.empty() ? info->name : bundled.name;
  // A numbered side-by-side copy keeps its " 2": the suffix lives in the slug, and the
  // base app's desktop entry is what marks it as a copy.
  const auto dash = slug.rfind('-');
  if (dash != std::string::npos && dash + 1 < slug.size()) {
    const std::string tail = slug.substr(dash + 1);
    const bool numbered = std::all_of(tail.begin(), tail.end(), [](char ch) {
      return std::isdigit(static_cast<unsigned char>(ch)) != 0;
    });
    std::error_code base_error;
    if (numbered && std::filesystem::exists(m_applicationsDir / (slug.substr(0, dash) + ".desktop"), base_error)) {
      name += " " + tail;
    }
  }
  const std::string version = bundled.version.empty() ? info->version : bundled.version;

  exportIcon(bundled, slug, m_iconsDir, m_themeIconsDir);
  if (!isSelf(app.appimagePath)) {
    applyIsolation(app);
  }
  const auto launcher = launcherPath(slug);
  if (!writeLauncher(app)) {
    return false;
  }
  const auto desktop_path = writeDesktopEntry(m_applicationsDir, slug, launcher, bundled, name, version);
  if (!bundled.temp.empty()) {
    std::error_code cleanup_error;
    std::filesystem::remove_all(bundled.temp, cleanup_error);
  }
  if (!desktop_path.has_value()) {
    return false;
  }

  app.name = name;
  app.version = version;
  app.description = bundled.comment;
  app.desktopPath = *desktop_path;
  InstallRecord record;
  record.id = slug;
  record.name = name;
  record.version = version;
  record.path = app.appimagePath;
  record.desktop = *desktop_path;
  record.checksum = checksumSha256(app.appimagePath);
  std::error_code record_size_error;
  record.size = std::filesystem::file_size(app.appimagePath, record_size_error);
  if (record_size_error) {
    record.size = 0;
  }
  record.updateInformation = bundled.update_information;
  m_registry.upsert(record);
  m_registry.save();
  return true;
}

bool Installer::createDesktopEntry(InstalledApp& app) {
  std::error_code error;
  if (!std::filesystem::is_regular_file(app.appimagePath, error)) {
    return false;
  }
  const std::string slug = app.appimagePath.stem().string();
  // The menu only offers this for entries without one; stay idempotent anyway.
  if (findExisting(m_applicationsDir, slug + ".desktop").has_value()) {
    return false;
  }
  return registerDesktop(app);
}

bool Installer::refreshStale(InstalledApp& app) {
  // Only repair entries that exist; a plain file dropped into the directory is not
  // registered behind the user's back.
  if (app.desktopPath.empty()) {
    return false;
  }
  std::error_code error;
  const auto appimage_mtime = std::filesystem::last_write_time(app.appimagePath, error);
  if (error) {
    return false;
  }
  const auto desktop_mtime = std::filesystem::last_write_time(app.desktopPath, error);
  if (!error && desktop_mtime >= appimage_mtime) {
    // Older entries started the image directly; the launcher owns the isolated
    // environment now, so rebuild once when the entry does not reference it.
    const auto launcher = launcherPath(app.appimagePath.stem().string());
    std::error_code launcher_error;
    bool points_at_launcher = false;
    if (std::filesystem::is_regular_file(launcher, launcher_error)) {
      std::ifstream desktop_file(app.desktopPath);
      for (std::string line; std::getline(desktop_file, line);) {
        if (line.rfind("Exec=", 0) == 0 && line.find(launcher.string()) != std::string::npos) {
          points_at_launcher = true;
          break;
        }
      }
    }
    if (points_at_launcher) {
      return false;
    }
    return registerDesktop(app);
  }
  return registerDesktop(app);
}

std::optional<UpdateInfo> Installer::checkUpdate(const InstalledApp& app, std::string& error) {
  error.clear();
  // Preferences: the ELF section, then the copy cached in our desktop entry.
  std::string information = readUpdateInformation(app.appimagePath);
  if (information.empty()) {
    information = app.updateInformation;
  }
  if (information.empty()) {
    error = i18n::tr("error.no-update-info");
    return std::nullopt;
  }
  return aim::checkUpdate(information, app.appimagePath, error);
}

bool Installer::applyUpdate(
    InstalledApp& app, const UpdateInfo& info, std::string& error, std::function<void(double)> progress,
    std::atomic<bool>* cancel, bool delta
) {
  error.clear();
  if (!downloadUpdate(app.appimagePath, info, error, std::move(progress), cancel, delta)) {
    return false;
  }
  return registerDesktop(app);
}

std::optional<std::filesystem::path> Installer::previewIcon(const AppImageInfo& info) {
  InstalledApp app;
  app.name = info.name;
  app.slug = info.slug;
  app.appimagePath = info.path;
  return iconFor(app);
}

std::optional<std::filesystem::path> Installer::iconFor(const InstalledApp& app) {
  std::error_code error;
  const std::string slug = app.appimagePath.stem().string();

  // Icons exported at install time live in the hicolor theme.
  for (const auto& candidate :
       {m_themeIconsDir / "hicolor" / "scalable" / "apps" / (slug + ".svg"),
        m_themeIconsDir / "hicolor" / "256x256" / "apps" / (slug + ".png")}) {
    if (std::filesystem::is_regular_file(candidate, error)) {
      return candidate;
    }
  }

  // A cached extraction is only trusted while the AppImage has not changed since.
  const auto appimage_mtime = [&]() -> std::optional<std::filesystem::file_time_type> {
    std::error_code mtime_error;
    const auto mtime = std::filesystem::last_write_time(app.appimagePath, mtime_error);
    if (mtime_error) {
      return std::nullopt;
    }
    return mtime;
  }();
  for (const std::string_view extension : {".png", ".svg"}) {
    const auto cached = m_iconsDir / (slug + std::string(extension));
    std::error_code stat_error;
    if (!std::filesystem::is_regular_file(cached, stat_error)) {
      continue;
    }
    std::error_code mtime_error;
    const auto cached_mtime = std::filesystem::last_write_time(cached, mtime_error);
    if (appimage_mtime.has_value() && !mtime_error && cached_mtime >= *appimage_mtime) {
      return cached;
    }
  }

  // A previous extraction found no icon; retry only after the AppImage itself changed.
  // Without this a missing icon re-runs unsquashfs on every list rebuild.
  if (appimage_mtime.has_value()) {
    const auto missing_marker = m_iconsDir / (slug + ".none");
    std::error_code marker_error;
    if (std::filesystem::is_regular_file(missing_marker, marker_error) && !marker_error) {
      std::error_code marker_mtime_error;
      const auto marker_mtime = std::filesystem::last_write_time(missing_marker, marker_mtime_error);
      if (!marker_mtime_error && marker_mtime >= *appimage_mtime) {
        return std::nullopt;
      }
    }
  }

  BundledEntry bundled = extractBundledEntry(app.appimagePath);
  std::optional<std::filesystem::path> result;
  if (!bundled.icon.empty()) {
    const std::string extension = detectIconExtension(bundled.icon);
    if (!extension.empty()) {
      std::filesystem::create_directories(m_iconsDir, error);
      const auto destination = m_iconsDir / (slug + extension);
      std::filesystem::copy_file(bundled.icon, destination, std::filesystem::copy_options::overwrite_existing, error);
      if (!error) {
        result = destination;
      }
    }
  }
  if (!bundled.temp.empty()) {
    std::error_code cleanup_error;
    std::filesystem::remove_all(bundled.temp, cleanup_error);
  }
  const auto missing_marker = m_iconsDir / (slug + ".none");
  if (result.has_value()) {
    removeFileQuietly(missing_marker);
  } else {
    std::filesystem::create_directories(m_iconsDir, error);
    std::ofstream marker(missing_marker, std::ios::trunc);
    marker << "no extractable icon\n";
  }
  return result;
}

namespace {

// Moves one file to the freedesktop trash so uninstall is undoable.
bool trashFile(const std::filesystem::path& path) {
  GFile* file = g_file_new_for_path(path.c_str());
  GError* error = nullptr;
  const gboolean trashed = g_file_trash(file, nullptr, &error);
  g_object_unref(file);
  if (error != nullptr) {
    g_error_free(error);
  }
  return trashed != FALSE;
}

} // namespace

namespace {

std::filesystem::path userBinDir() {
  return std::filesystem::path(g_get_home_dir()) / ".local" / "bin";
}

constexpr std::string_view kPathLinkMarker = "appimage-manager path link";
constexpr std::string_view kLauncherMarker = "appimage-manager launcher";

// Single-quote the path for /bin/sh; a literal quote becomes '\''.
std::string shellQuote(std::string_view value) {
  std::string out = "'";
  for (const char ch : value) {
    if (ch == '\'') {
      out += "'\\''";
    } else {
      out += ch;
    }
  }
  out += "'";
  return out;
}

} // namespace

bool Installer::addToPath(const InstalledApp& app) {
  if (!writeLauncher(app)) {
    return false;
  }
  std::error_code error;
  const auto dir = userBinDir();
  std::filesystem::create_directories(dir, error);
  const auto link = dir / app.slug;
  std::ofstream file(link, std::ios::trunc);
  if (!file) {
    return false;
  }
  file << "#!/bin/sh\n# " << kPathLinkMarker << "\nexec "
       << shellQuote(launcherPath(app.appimagePath.stem().string()).string()) << " \"$@\"\n";
  file.close();
  if (!file) {
    return false;
  }
  std::filesystem::permissions(
      link,
      std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
          std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
          std::filesystem::perms::others_exec,
      std::filesystem::perm_options::replace, error
  );
  return true;
}

bool Installer::isOnPath(const InstalledApp& app) const {
  std::ifstream file(userBinDir() / app.slug);
  if (!file) {
    return false;
  }
  const std::string launcher = launcherPath(app.appimagePath.stem().string()).string();
  bool marker = false;
  bool path = false;
  for (std::string line; std::getline(file, line);) {
    if (line.find(kPathLinkMarker) != std::string::npos) {
      marker = true;
    }
    if (line.find(launcher) != std::string::npos || line.find(app.appimagePath.string()) != std::string::npos) {
      path = true;
    }
  }
  std::error_code launcher_error;
  const bool launcher_ok =
      std::filesystem::is_regular_file(launcherPath(app.appimagePath.stem().string()), launcher_error);
  return marker && path && launcher_ok;
}

bool Installer::removeFromPath(const InstalledApp& app) {
  const auto link = userBinDir() / app.slug;
  std::ifstream file(link);
  if (!file) {
    return false;
  }
  // Only remove our own script: a file without the marker belongs to the user.
  bool marker = false;
  for (std::string line; std::getline(file, line);) {
    if (line.find(kPathLinkMarker) != std::string::npos) {
      marker = true;
      break;
    }
  }
  if (!marker) {
    return false;
  }
  std::error_code error;
  std::filesystem::remove(link, error);
  return !error;
}

InstallResult Installer::uninstall(const InstalledApp& app) {
  InstallResult result;
  std::error_code error;
  if (!trashFile(app.appimagePath)) {
    result.message = i18n::tr("error.trash") + app.appimagePath.string();
    return result;
  }
  // Only the AppImage itself is recoverable; metadata and links are disposable.
  if (!app.desktopPath.empty()) {
    removeFileQuietly(app.desktopPath);
  }
  const std::string slug = app.appimagePath.stem().string();
  // Binaries and icons are regenerated on the next install; remove the copies we own.
  removeFileQuietly(m_themeIconsDir / "hicolor" / "scalable" / "apps" / (slug + ".svg"));
  removeFileQuietly(m_themeIconsDir / "hicolor" / "256x256" / "apps" / (slug + ".png"));
  removeFileQuietly(m_themeIconsDir / "hicolor" / "256x256" / "apps" / (slug + ".svg"));
  removeFileQuietly(m_iconsDir / (slug + ".png"));
  removeFileQuietly(m_iconsDir / (slug + ".svg"));
  removeFileQuietly(m_iconsDir / (slug + ".none"));
  // The hidden sandbox dir (<image>.config/.home live there) stays: it holds the app's data.
  removeFileQuietly(launcherPath(slug));
  removeFileQuietly(std::filesystem::path(app.appimagePath.string() + ".old"));
  removeFileQuietly(std::filesystem::path(app.appimagePath.string() + ".old.1"));
  // Desktop entries the app created itself (ElyOffice-style) and we rewrote.
  {
    std::ifstream record(sandboxRoot(app.appimagePath) / "extra-desktops");
    std::string name;
    while (std::getline(record, name)) {
      if (!name.empty()) {
        removeFileQuietly(m_applicationsDir / name);
      }
    }
  }
  removeFromPath(app);
  runProcess({"update-desktop-database", m_applicationsDir.string()});
  m_registry.remove(app.appimagePath.stem().string());
  m_registry.save();
  result.ok = true;
  result.message = i18n::tr("notice.trashed") + app.name;
  return result;
}

bool Installer::launch(const InstalledApp& app) const {
  const auto launcher = launcherPath(app.appimagePath.stem().string());
  std::error_code fs_error;
  if (!std::filesystem::is_regular_file(launcher, fs_error) && !writeLauncher(app)) {
    return false;
  }
  std::vector<std::string> args = {launcher.string()};
  // The launcher is an absolute path; no PATH search needed.
  const auto spawn_flags = static_cast<GSpawnFlags>(G_SPAWN_DEFAULT);
  std::vector<gchar*> argv;
  argv.reserve(args.size() + 1);
  for (auto& arg : args) {
    argv.push_back(const_cast<gchar*>(arg.c_str()));
  }
  argv.push_back(nullptr);
  GError* error = nullptr;
  const gboolean spawned =
      g_spawn_async(nullptr, argv.data(), nullptr, spawn_flags, nullptr, nullptr, nullptr, &error);
  if (error != nullptr) {
    g_error_free(error);
    return false;
  }
  return spawned != FALSE;
}

std::filesystem::path Installer::launcherPath(const std::string& slug) const {
  return m_launcherDir / slug;
}

std::filesystem::path Installer::fhsRootfsLink() const {
  return std::filesystem::path(g_get_home_dir()) / ".local" / "share" / "appimage-manager" / "fhs-rootfs";
}

bool Installer::ensureFhsRootfsLink() const {
  const std::string rootfs = AIM_FHS_ROOTFS;
  if (rootfs.empty()) {
    return false;
  }
  const auto link = fhsRootfsLink();
  std::error_code error;
  std::filesystem::create_directories(link.parent_path(), error);
  const auto current = std::filesystem::read_symlink(link, error);
  if (!error && current == std::filesystem::path(rootfs)) {
    return true;
  }
  error.clear();
  // Never touch a real file or directory that happens to sit there.
  if (std::filesystem::exists(link, error) && !std::filesystem::is_symlink(link, error)) {
    return false;
  }
  // Swap atomically: removing first would leave a window where a launcher started
  // right then sees no FHS env at all.
  const auto staged = std::filesystem::path(link.string() + ".tmp");
  std::filesystem::remove(staged, error);
  std::filesystem::create_symlink(rootfs, staged, error);
  if (error) {
    return false;
  }
  std::filesystem::rename(staged, link, error);
  return !error;
}


bool Installer::isSelf(const std::filesystem::path& image) const {
  const char* self = g_getenv("APPIMAGE");
  if (self == nullptr || *self == '\0') {
    return false;
  }
  const auto self_path = std::filesystem::path(self);
  std::error_code error;
  if (std::filesystem::equivalent(image, self_path, error) && !error) {
    return true;
  }
  // The installed copy is a byte copy of the image it was installed from. A digest
  // match recognizes it even when the manager was started from a download folder,
  // which keeps its own copy out of isolation and sandbox handling.
  std::error_code image_error;
  if (!std::filesystem::is_regular_file(image, image_error) || image_error) {
    return false;
  }
  std::error_code self_error;
  if (!std::filesystem::is_regular_file(self_path, self_error) || self_error) {
    return false;
  }
  std::error_code image_size_error;
  const auto image_size = std::filesystem::file_size(image, image_size_error);
  if (image_size_error) {
    return false;
  }
  std::error_code self_size_error;
  if (std::filesystem::file_size(self_path, self_size_error) != image_size || self_size_error) {
    return false;
  }
  const auto digest = checksumSha256(image);
  return !digest.empty() && digest == checksumSha256(self_path);
}

bool Installer::isSelfInstalled() const {
  const char* self = g_getenv("APPIMAGE");
  if (self == nullptr || *self == '\0') {
    return true;
  }
  const auto self_path = std::filesystem::path(self);
  std::error_code error;
  if (!std::filesystem::is_regular_file(self_path, error)) {
    // Moved or removed during setup: there is nothing left to install.
    return true;
  }
  // Fast path: the running file is the installed copy itself.
  const auto slug = sanitizeName(self_path.stem().string());
  if (const auto record = m_registry.find(slug); record.has_value()) {
    std::error_code equivalent_error;
    if (std::filesystem::equivalent(record->path, self_path, equivalent_error) && !equivalent_error) {
      return true;
    }
  }
  // The registry answers by content, so a renamed or re-downloaded copy still counts.
  const auto self_digest = checksumSha256(self_path);
  if (!self_digest.empty()) {
    if (const auto record = m_registry.findByChecksum(self_digest); record.has_value()) {
      std::error_code record_error;
      if (std::filesystem::is_regular_file(record->path, record_error)) {
        return true;
      }
    }
  }
  // Installs made before the registry existed: same slug and bytes in the directory.
  const auto installed = findExisting(m_appsDir, slug + ".AppImage");
  if (!installed.has_value()) {
    return false;
  }
  std::error_code size_error;
  const auto installed_size = std::filesystem::file_size(*installed, size_error);
  if (size_error) {
    return false;
  }
  std::error_code self_size_error;
  if (std::filesystem::file_size(self_path, self_size_error) != installed_size || self_size_error) {
    return false;
  }
  const auto installed_digest = checksumSha256(*installed);
  return !installed_digest.empty() && installed_digest == self_digest;
}

std::optional<std::filesystem::path> Installer::staleSelfIsolationDir() const {
  const char* self = g_getenv("APPIMAGE");
  if (self == nullptr || *self == '\0') {
    return std::nullopt;
  }
  const auto self_path = std::filesystem::path(self);
  std::filesystem::path installed_path;
  const auto self_digest = checksumSha256(self_path);
  if (!self_digest.empty()) {
    if (const auto record = m_registry.findByChecksum(self_digest); record.has_value()) {
      installed_path = record->path;
    }
  }
  if (installed_path.empty()) {
    const auto slug = sanitizeName(self_path.stem().string());
    if (const auto installed = findExisting(m_appsDir, slug + ".AppImage"); installed.has_value()) {
      installed_path = *installed;
    }
  }
  if (installed_path.empty()) {
    return std::nullopt;
  }
  const auto root = sandboxRoot(installed_path);
  std::error_code error;
  if (!std::filesystem::is_directory(root, error) || error) {
    return std::nullopt;
  }
  if (onlyEmptyDirectories(root)) {
    return std::nullopt;
  }
  return root;
}

bool Installer::writeLauncher(const InstalledApp& app, const IsolationState& state, bool plain) const {
  std::error_code error;
  std::filesystem::create_directories(m_launcherDir, error);
  const auto path = launcherPath(app.appimagePath.stem().string());
  const std::string temp = path.string() + ".tmp";
  if (plain) {
    // The manager installs itself without isolation and without the sandbox: it is
    // the only copy of its own config, and a jail around the manager would add a
    // bubblewrap requirement for no gain.
    {
      std::ofstream file(temp, std::ios::trunc);
      if (!file) {
        return false;
      }
      file << "#!/bin/sh\n# " << kLauncherMarker << "\nexport AIM_LAUNCHED=1\nexec "
           << shellQuote(app.appimagePath.string()) << " \"$@\"\n";
    }
    std::filesystem::permissions(
        temp,
        std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
            std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
            std::filesystem::perms::others_exec,
        std::filesystem::perm_options::replace, error
    );
    std::filesystem::rename(temp, path, error);
    return !error;
  }
  ensureFhsRootfsLink();
  {
    std::ofstream file(temp, std::ios::trunc);
    if (!file) {
      return false;
    }
    file << "#!/bin/sh\n# " << kLauncherMarker << "\n";
    if (!std::string(AIM_FHS_ROOTFS).empty()) {
      // Stable path, not the compiled-in store path: syncIsolation() refreshes the
      // symlink on every start, so launchers survive manager upgrades untouched.
      file << "AIM_FHS=\"$HOME/.local/share/appimage-manager/fhs-rootfs\"\n";
    }
    // Sandboxed apps always get their own config/data directory: the jail makes the
    // rest of the filesystem read-only, so the app's own hidden dir must be writable.
    const auto app_config = loadConfig();
    const SandboxState sandbox = resolveSandbox(
        app.appimagePath.stem().string(),
        SandboxDefaults{.enabled = app_config.sandbox, .network = app_config.sandboxNetwork,
                        .strict = app_config.sandboxStrict}
    );
    IsolationState effective = state;
    if (sandbox.enabled) {
      effective.config = true;
    }
    const LaunchConfig launch = loadLaunchConfig(app.appimagePath.stem().string());
    for (const auto& entry : launch.env) {
      const auto equals = entry.find('=');
      if (equals == std::string::npos || equals == 0) {
        continue;
      }
      file << "export " << entry.substr(0, equals) << "=" << shellQuote(entry.substr(equals + 1)) << "\n";
    }
    const auto root = sandboxRoot(app.appimagePath);
    // Earlier builds kept the app's files under isolated/<kind>/<name>; the XDG layout
    // expects them directly under config/cache/share/state, so put them back once.
    migrateIsolatedRootsBack(root);
    if (effective.config) {
      // HOME stays real; only the XDG dirs move into the hidden directory.
      file << "export XDG_CONFIG_HOME=" << shellQuote((root / "config").string()) << "\n";
      file << "export XDG_CACHE_HOME=" << shellQuote((root / "cache").string()) << "\n";
      file << "export XDG_DATA_HOME=" << shellQuote((root / "share").string()) << "\n";
      file << "export XDG_STATE_HOME=" << shellQuote((root / "state").string()) << "\n";
      // Marker so shell rc snippets can restore the real XDG dirs for child processes
      // (terminals: the emulator keeps its own hidden config, its children get the user's).
      file << "export AIM_ISOLATED_DIR=" << shellQuote(root.string()) << "\n";
      file << "mkdir -p \"$XDG_CONFIG_HOME\" \"$XDG_CACHE_HOME\" \"$XDG_DATA_HOME\" \"$XDG_STATE_HOME\"\n";
    }
    if (launch.terminal) {
      // Terminal mode: the emulator keeps its isolated config, while the shell it
      // starts (and everything inside it) gets the real XDG dirs back.
      const auto wrapper_path = root / "shell-wrapper.sh";
      std::error_code wrapper_error;
      const auto make_executable = [](const std::filesystem::path& target_path) {
        std::error_code error;
        std::filesystem::permissions(
            target_path,
            std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
                std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
                std::filesystem::perms::others_exec,
            std::filesystem::perm_options::replace, error
        );
      };
      // The hidden dir may not exist yet on a first install; creating it here keeps
      // the wrapper write from silently failing.
      std::filesystem::create_directories(root, wrapper_error);
      // Write next to it and rename, so a shell re-execing the wrapper mid-update
      // never sees a truncated script.
      const auto temp_wrapper = std::filesystem::path(wrapper_path.string() + ".tmp");
      {
        // The real XDG dirs are captured here, on the host, and written verbatim:
        // the wrapper then works on any distro regardless of where the session put
        // them, without assuming ~/.config and friends.
        const char* state_env = g_getenv("XDG_STATE_HOME");
        const std::string real_config = g_get_user_config_dir();
        const std::string real_cache = g_get_user_cache_dir();
        const std::string real_data = g_get_user_data_dir();
        const std::string real_state =
            (state_env != nullptr && *state_env != '\0')
                ? std::string(state_env)
                : std::string(g_get_home_dir()) + "/.local/state";

        std::ofstream wrapper(temp_wrapper, std::ios::trunc);
        wrapper << "#!/bin/sh\n"
                   "# Generated by appimage-manager: restore the user's real XDG dirs for the\n"
                   "# shell (and everything it starts), then exec it. POSIX sh only, no\n"
                   "# distro-specific paths.\n"
                   "unset AIM_ISOLATED_DIR\n"
                   "export XDG_CONFIG_HOME=" << shellQuote(real_config) << "\n"
                   "export XDG_CACHE_HOME=" << shellQuote(real_cache) << "\n"
                   "export XDG_DATA_HOME=" << shellQuote(real_data) << "\n"
                   "export XDG_STATE_HOME=" << shellQuote(real_state) << "\n";
        // Drop the shim dir first: the shell we are about to start has to resolve
        // to the real binary, otherwise a bare name would bounce back into us.
        wrapper << "aim_kept=\n"
                   "aim_old_ifs=\"$IFS\"\n"
                   "IFS=:\n"
                   "for aim_dir in $PATH; do\n"
                   "  [ \"$aim_dir\" = \"${AIM_SHELL_SHIM_DIR:-}\" ] || "
                   "aim_kept=\"${aim_kept:+$aim_kept:}$aim_dir\"\n"
                   "done\n"
                   "IFS=\"$aim_old_ifs\"\n"
                   "PATH=\"$aim_kept\"\n"
                   "export PATH\n"
                   "aim_target=\"${AIM_WRAP_SHELL:-${AIM_REAL_SHELL:-/bin/sh}}\"\n"
                   "unset AIM_WRAP_SHELL\n"
                   "aim_resolved=$(command -v \"$aim_target\" 2>/dev/null) || aim_resolved=\n"
                   "if [ -n \"$aim_resolved\" ]; then\n"
                   "  aim_target=\"$aim_resolved\"\n"
                   "fi\n"
                   // $SHELL must name the shell that is actually running, not this
                   // wrapper: git, vim :terminal and friends exec $SHELL directly.
                   "SHELL=\"$aim_target\"\n"
                   "export SHELL\n"
                   "exec \"$aim_target\" \"$@\"\n";
      }
      make_executable(temp_wrapper);
      {
        std::error_code wrapper_rename_error;
        std::filesystem::rename(temp_wrapper, wrapper_path, wrapper_rename_error);
      }

      // Apps may run the shell from their own setting (ELYTerminal's `shell` field)
      // instead of $SHELL, which would bypass the wrapper and leave the shell on the
      // isolated XDG dirs. A shim directory first in PATH routes those lookups back
      // through the wrapper; only bare names reach it (absolute paths do not).
      const auto shims_dir = root / "shells";
      std::filesystem::create_directories(shims_dir, wrapper_error);
      // Built-in fallbacks plus whatever this host lists as a login shell, so a
      // shell the app is configured to run is not missed just because it is not in
      // the hardcoded list.
      std::vector<std::string> shim_names = {"sh", "bash", "zsh", "fish", "dash", "ksh", "nu"};
      {
        std::ifstream shell_list("/etc/shells");
        for (std::string line; std::getline(shell_list, line);) {
          const auto trimmed = trimText(line);
          if (trimmed.empty() || trimmed.front() == '#') {
            continue;
          }
          const auto name = std::filesystem::path(trimmed).filename().string();
          if (!name.empty() && std::find(shim_names.begin(), shim_names.end(), name) == shim_names.end()) {
            shim_names.push_back(name);
          }
        }
      }
      for (const auto& name : shim_names) {
        const auto shim = shims_dir / name;
        // Atomic, so a terminal re-execing its shell never reads a half-written shim.
        const auto temp_shim = std::filesystem::path(shim.string() + ".tmp");
        {
          std::ofstream shim_file(temp_shim, std::ios::trunc);
          shim_file << "#!/bin/sh\n"
                       "AIM_WRAP_SHELL=" << shellQuote(name) << "\n"
                       "export AIM_WRAP_SHELL\n"
                       "exec " << shellQuote(wrapper_path.string()) << " \"$@\"\n";
        }
        make_executable(temp_shim);
        std::error_code shim_error;
        std::filesystem::rename(temp_shim, shim, shim_error);
      }

      const std::string login_shell = [] {
        const passwd* entry = getpwuid(getuid());
        if (entry != nullptr && entry->pw_shell != nullptr && entry->pw_shell[0] != '\0') {
          return std::string(entry->pw_shell);
        }
        return std::string("/bin/sh");
      }();
      // Opening a terminal from inside another wrapped terminal makes $SHELL our own
      // wrapper; fall back to the account's login shell in that case.
      file << "unset AIM_WRAP_SHELL\n";
      file << "AIM_REAL_SHELL=\"${SHELL:-" << login_shell << "}\"\n";
      file << "case \"$AIM_REAL_SHELL\" in */shell-wrapper.sh) AIM_REAL_SHELL="
           << shellQuote(login_shell) << " ;; esac\n";
      file << "export AIM_REAL_SHELL\n";
      file << "export AIM_SHELL_SHIM_DIR=" << shellQuote(shims_dir.string()) << "\n";
      file << "export PATH=\"$AIM_SHELL_SHIM_DIR:$PATH\"\n";
      file << "export SHELL=" << shellQuote(wrapper_path.string()) << "\n";
    }
    {
      // "link = real:path/inside/hidden": expose real dirs inside the hidden XDG tree
      // (works with or without the sandbox, like the font links). A record file makes
      // removed entries drop their symlink instead of leaving it behind forever.
      const auto real_home = std::string(g_get_home_dir());
      const auto record_path = root / "sandbox-links";
      std::vector<std::string> previous;
      {
        std::ifstream in(record_path);
        for (std::string line; std::getline(in, line);) {
          if (!line.empty()) {
            previous.push_back(line);
          }
        }
      }
      std::vector<std::string> created;
      if (effective.config) {
        for (const auto& spec : sandbox.links) {
          const auto colon = spec.find(':');
          if (colon == std::string::npos) {
            continue;
          }
          std::string source = spec.substr(0, colon);
          std::string target = spec.substr(colon + 1);
          const auto expand = [&real_home](std::string& value) {
            if (value.rfind("$HOME", 0) == 0) {
              value = real_home + value.substr(5);
            } else if (!value.empty() && value.front() == '~') {
              value = real_home + value.substr(1);
            }
          };
          expand(source);
          expand(target);
          std::error_code link_error;
          if (source.empty() || target.empty() || !std::filesystem::exists(source, link_error)) {
            continue;
          }
          const auto link_path = target.front() == '/' ? std::filesystem::path(target) : root / target;
          std::filesystem::create_directories(link_path.parent_path(), link_error);
          std::error_code remove_error;
          std::filesystem::remove(link_path, remove_error);
          std::filesystem::create_symlink(source, link_path, link_error);
          created.push_back(link_path.string());
        }
      }
      // Only symlinks are dropped: a real file at a recorded path belongs to the user.
      for (const auto& old : previous) {
        if (std::find(created.begin(), created.end(), old) != created.end()) {
          continue;
        }
        std::error_code link_error;
        if (std::filesystem::is_symlink(old, link_error)) {
          std::filesystem::remove(old, link_error);
        }
      }
      if (!previous.empty() || !created.empty()) {
        std::filesystem::create_directories(record_path.parent_path(), error);
        std::ofstream out(record_path, std::ios::trunc);
        for (const auto& link_path : created) {
          out << link_path << '\n';
        }
      }
    }
    if (effective.config && app_config.shareFonts) {
      // Fonts live in the real home; link them into the hidden XDG dirs so apps that
      // look under XDG_DATA_HOME/fonts or read fontconfig config still see them.
      const auto real_home = std::filesystem::path(g_get_home_dir());
      const auto link_into = [](const std::filesystem::path& target, const std::filesystem::path& link) {
        std::error_code error;
        if (!std::filesystem::is_directory(target, error)) {
          return;
        }
        std::filesystem::create_directories(link.parent_path(), error);
        std::error_code remove_error;
        std::filesystem::remove(link, remove_error);
        std::error_code link_error;
        std::filesystem::create_symlink(target, link, link_error);
      };
      link_into(real_home / ".local" / "share" / "fonts", root / "share" / "fonts");
      link_into(real_home / ".config" / "fontconfig", root / "config" / "fontconfig");
    }
    const std::string extra = launch.args.empty() ? std::string() : launch.args + " ";
    if (sandbox.enabled) {
      // FUSE mounts are unreliable inside the jail; let the runtime extract instead.
      file << "export APPIMAGE_EXTRACT_AND_RUN=1\n";
    }
    const std::string common_mounts =
        " --dev-bind /dev /dev --proc /proc --tmpfs /tmp"
        " --bind \"$HOME\" \"$HOME\""
        " --bind \"${XDG_RUNTIME_DIR:-/run/user/$(id -u)}\" \"${XDG_RUNTIME_DIR:-/run/user/$(id -u)}\""
        // A pid namespace makes --die-with-parent cascade (bwrap is PID 1, nothing
        // outlives it). Under systemd the scope already owns the process tree and
        // the app must keep the host's /proc, so the systemd path clears this.
        " --new-session $AIM_PID_ARGS";
    const std::string net_arg = sandbox.network ? std::string() : " --unshare-net";
    std::string sandbox_prefix;
    std::string image_command;
    const std::string fhs_rootfs = AIM_FHS_ROOTFS;
    // Source builds have no bundled FHS env and run against the host's own /usr.
    const bool uses_fhs = sandbox.enabled && !fhs_rootfs.empty();
    const std::vector<const char*> host_etc = {
        "/etc/ld.so.cache", "/etc/ld.so.conf", "/etc/ld.so.conf.d",
        "/etc/passwd", "/etc/group", "/etc/hosts", "/etc/resolv.conf",
        "/etc/nsswitch.conf", "/etc/localtime", "/etc/machine-id",
        "/etc/os-release", "/etc/shells", "/etc/fonts", "/etc/ssl", "/etc/pki",
        // NixOS session/shell plumbing: per-user profiles, the /etc/static
        // targets they link into, and login-shell rc files. Without these a
        // shell started inside the sandbox loses the system profile and the
        // PATH entries that come with it.
        "/etc/static", "/etc/profiles", "/etc/nix", "/etc/profile",
        "/etc/bashrc", "/etc/zshenv", "/etc/zshrc", "/etc/zprofile",
        "/etc/zlogin", "/etc/inputrc", "/etc/fish", "/etc/set-environment",
        "/etc/zoneinfo", "/etc/alsa", "/etc/asound.conf", "/etc/dconf",
        // Vulkan ICDs live here on distros that do not set VK_ICD_FILENAMES.
        "/etc/egl", "/etc/vulkan", "/etc/ca-certificates",
    };
    if (sandbox.enabled) {
      if (uses_fhs) {
        // One bwrap layer: mount our own FHS rootfs (same idea as appimage-run) and
        // run the image inside it. No nested sandboxes.
        sandbox_prefix = "bwrap --cap-drop ALL --ro-bind /nix /nix --ro-bind-try /run /run"
                         " --ro-bind-try /home /home --ro-bind-try /root /root" + common_mounts;
        // $AIM_FHS is a stable symlink the manager keeps pointed at the env compiled
        // into the running binary, so launchers written by an older version keep
        // working after an upgrade instead of binding a garbage-collected path.
        sandbox_prefix += " --ro-bind \"$AIM_FHS/usr\" /usr"
                          " --ro-bind \"$AIM_FHS/usr/lib\" /lib"
                          " --ro-bind \"$AIM_FHS/usr/lib\" /lib64"
                          " --ro-bind \"$AIM_FHS/usr/bin\" /bin";
        for (const char* host_path : host_etc) {
          sandbox_prefix += " --ro-bind-try " + shellQuote(host_path) + " " + shellQuote(host_path);
        }
        // The bundled rootfs has no ld.so.cache and a Nix glibc only searches its own
        // store path, so nothing would look under /usr/lib. Put the FHS lib dirs on
        // the search path explicitly; images that bundle their own libs still win
        // because AppRun prepends its own directories. AIM_EXTRA_LIBS carries the
        // host's extra library dirs (NixOS: programs.appimage-manager.extraPackages)
        // into the jail, which otherwise starts with a clean environment.
        sandbox_prefix += " --setenv LD_LIBRARY_PATH \"/usr/lib:/usr/lib64${AIM_EXTRA_LIBS:+:$AIM_EXTRA_LIBS}\"";
        sandbox_prefix += net_arg + " ";
      } else {
        // Other distros have a normal FHS; a plain host-read-only sandbox is enough.
        sandbox_prefix = "bwrap --cap-drop ALL --ro-bind / / --bind " + shellQuote(root.string()) + " " +
            shellQuote(root.string()) + " --tmpfs /etc" + common_mounts + net_arg + " ";
        for (const char* host_path : host_etc) {
          sandbox_prefix += " --ro-bind-try " + shellQuote(host_path) + " " + shellQuote(host_path);
        }
      }
    }
    image_command = shellQuote(app.appimagePath.string()) + " " + extra + "\"$@\"";
    if (sandbox.enabled) {
      const std::string real_home = g_get_home_dir();
      // User-defined binds: "source:target[:ro]".
      for (const auto& bind : parseSandboxMaps(sandbox.maps, real_home, root.string())) {
        // The target must sit on a writable mount (HOME or /tmp); the read-only root
        // cannot grow new mount points. try-variants skip a missing source.
        sandbox_prefix += (bind.readonly ? " --ro-bind-try " : " --bind-try ") + shellQuote(bind.source) + " " +
            shellQuote(bind.target);
      }
    }
    sandbox_prefix += " ";
    if (uses_fhs) {
      // The parts of buildFHSEnv's /etc/profile that matter in here: its tools on
      // PATH, the opengl-driver dirs the Vulkan loader scans through XDG_DATA_DIRS,
      // locales and timezones from the rootfs, and gstreamer's plugin path.
      // Terminal mode has to keep its shell shim first; anywhere else the FHS tools
      // go in front of the host's, like appimage-run does.
      file << "export PATH=\""
           << (launch.terminal ? "${PATH:-/run/current-system/sw/bin}:/usr/bin"
                               : "/usr/bin:${PATH:-/run/current-system/sw/bin}")
           << "\"\n"
              "export XDG_DATA_DIRS=\"/run/opengl-driver/share:/usr/local/share:/usr/share"
              "${XDG_DATA_DIRS:+:$XDG_DATA_DIRS}\"\n"
              "export LOCALE_ARCHIVE=\"${LOCALE_ARCHIVE:-/usr/lib/locale/locale-archive}\"\n"
              "export TZDIR=\"${TZDIR:-/etc/zoneinfo}\"\n"
              "export GST_PLUGIN_SYSTEM_PATH_1_0=\"/usr/lib/gstreamer-1.0\"\n";
    }
    if (!uses_fhs) {
      // Without an FHS env the host's own libraries are all there is; the session
      // hands the extra ones down through AIM_EXTRA_LIBS.
      file << "[ -n \"$AIM_EXTRA_LIBS\" ] && export LD_LIBRARY_PATH=\"$AIM_EXTRA_LIBS"
              "${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}\"\n";
    }
    if (uses_fhs) {
      // A dangling symlink means the env was collected; say so instead of letting
      // bwrap fail with a bare mount error.
      file << "if [ ! -e \"$AIM_FHS\" ]; then\n"
              "  echo \"appimage-manager: FHS env missing, open the manager once to refresh\" >&2\n"
              "  exit 1\n"
              "fi\n";
    }
    const std::string redirect = sandbox.enabled ? " 2>>\"$AIM_LOG\"" : std::string();
    if (sandbox.enabled) {
      // Keep some stderr for diagnostics, but do not let the file grow forever.
      file << "AIM_LOG=" << shellQuote((root / "launch.log").string()) << "\n"
              "if [ -f \"$AIM_LOG\" ]; then\n"
              "  AIM_LOG_SIZE=$(wc -c <\"$AIM_LOG\" 2>/dev/null || echo 0)\n"
              "  [ \"${AIM_LOG_SIZE:-0}\" -gt 4194304 ] && : >\"$AIM_LOG\"\n"
              "fi\n";
      file << "AIM_PID_ARGS=\"--die-with-parent --unshare-pid\"\n";
    }
    const std::string command = sandbox_prefix + image_command;
    if (sandbox.enabled) {
      // bubblewrap is not installed everywhere. Failing to find it would leave the
      // app unstarted, so fall back to running the image without the sandbox.
      file << "if ! command -v bwrap >/dev/null 2>&1; then\n"
              "  echo \"appimage-manager: bubblewrap missing, starting without the sandbox\" >&2\n"
              "  exec "
           << image_command << "\n"
              "fi\n";
    }
    if (app_config.systemd) {
      // Hand the jail to systemd, like app2unit/uwsm do: the app lands in
      // app-graphical.slice, gets its own transient unit and survives this script.
      // That is also why systemd mode drops the pid namespace: btop and friends
      // have to see the host's /proc.
      std::string unit_slug;
      for (const char ch : app.appimagePath.stem().string()) {
        unit_slug += std::isalnum(static_cast<unsigned char>(ch))
                         ? static_cast<char>(std::tolower(static_cast<unsigned char>(ch)))
                         : '-';
      }
      const std::string slice = normalizeSystemdSlice(app_config.systemdSlice);
      file << "if command -v systemd-run >/dev/null 2>&1 &&"
              " [ -S \"${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/systemd/private\" ]; then\n"
              // Probe once: if the user manager refuses scopes, fall through to the
              // plain bwrap path instead of leaving the app unstarted.
              "  if systemd-run --user --scope --quiet --collect --unit=\"app-aim-probe-$$\" -- true 2>/dev/null; then\n"
              "  AIM_PID_ARGS=\"\"\n"
              // Unit name follows app2unit: app-<desktop>-<app>-<pid>.scope.
              "  AIM_DESKTOP=\"${XDG_SESSION_DESKTOP:-${XDG_CURRENT_DESKTOP%%:*}}\"\n"
              "  AIM_DESKTOP=$(printf '%s' \"$AIM_DESKTOP\" | tr -cd 'A-Za-z0-9_.-')\n"
              "  [ -n \"$AIM_DESKTOP\" ] || AIM_DESKTOP=NoDesktop\n"
              "  systemd-run --user --scope --quiet --collect --same-dir --slice="
           << shellQuote(slice) << " --unit=\"app-${AIM_DESKTOP}-" << unit_slug << "-$$.scope\""
           << " --description=" << shellQuote(app.name.empty() ? app.slug : app.name)
           << " -- " << command << redirect << "\n"
              "  exit $?\n"
              "  fi\n"
              "fi\n";
    }
    file << "exec " << command << redirect << "\n";
    file.close();
    if (!file) {
      std::filesystem::remove(temp, error);
      return false;
    }
  }
  std::filesystem::permissions(
      temp,
      std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
          std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
          std::filesystem::perms::others_exec,
      std::filesystem::perm_options::replace, error
  );
  std::filesystem::rename(temp, path, error);
  if (error) {
    std::filesystem::remove(temp, error);
    return false;
  }
  return true;
}

bool Installer::writeLauncher(const InstalledApp& app) const {
  return writeLauncher(app, isolationFor(app), isSelf(app.appimagePath));
}

IsolationState Installer::isolationFor(const InstalledApp& app) const {
  // The manager itself always runs unisolated, so its settings show as off.
  if (isSelf(app.appimagePath)) {
    return IsolationState{};
  }
  return resolveIsolation(app.appimagePath.stem().string(), loadIsolationDefaults());
}

IsolationState Installer::effectiveIsolation(const InstalledApp& app) const {
  auto state = isolationFor(app);
  if (sandboxFor(app).enabled) {
    state.config = true;
  }
  return state;
}

SandboxState Installer::sandboxFor(const InstalledApp& app) const {
  // The manager itself always runs unjailed, so its settings show as off.
  if (isSelf(app.appimagePath)) {
    return SandboxState{};
  }
  const auto config = loadConfig();
  return resolveSandbox(
      app.appimagePath.stem().string(),
      SandboxDefaults{.enabled = config.sandbox, .network = config.sandboxNetwork, .strict = config.sandboxStrict}
  );
}

void Installer::applyIsolation(const InstalledApp& app) const {
  const auto state = effectiveIsolation(app);
  const auto root = sandboxRoot(app.appimagePath);
  migrateLegacyPortable(app.appimagePath, root);
  migrateNestedConfig(root, state.config ? root / "config" : std::filesystem::path(g_get_user_config_dir()));
  createSandboxDirs(root, state);
}

bool Installer::refreshLauncher(const InstalledApp& app) const { return writeLauncher(app); }

bool Installer::syncExtraDesktops(const InstalledApp& app, std::string& error) {
  error.clear();
  if (isSelf(app.appimagePath)) {
    return true;
  }
  std::error_code fs_error;
  const auto launcher = launcherPath(app.appimagePath.stem().string());
  const auto root = sandboxRoot(app.appimagePath);
  std::vector<std::filesystem::path> sources;
  // Entries the app wrote into its own XDG_DATA_HOME (ElyOffice writes there).
  const auto hidden_apps = root / "share" / "applications";
  for (const auto& entry : std::filesystem::directory_iterator(hidden_apps, fs_error)) {
    if (entry.is_regular_file() && entry.path().extension() == ".desktop") {
      sources.push_back(entry.path());
    }
  }
  // Entries already in the applications dir that still reference the image.
  for (const auto& entry : std::filesystem::directory_iterator(m_applicationsDir, fs_error)) {
    if (entry.is_regular_file() && entry.path().extension() == ".desktop") {
      sources.push_back(entry.path());
    }
  }
  std::vector<std::string> recorded;
  for (const auto& source : sources) {
    std::ifstream in(source);
    if (!in) {
      continue;
    }
    const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (content.find(app.appimagePath.string()) == std::string::npos) {
      continue;
    }
    std::string rewritten;
    std::size_t start = 0;
    bool touched = false;
    while (start < content.size()) {
      auto end = content.find('\n', start);
      if (end == std::string::npos) {
        end = content.size();
      }
      std::string line = content.substr(start, end - start);
      if (line.rfind("Exec=", 0) == 0) {
        const auto position = line.find(app.appimagePath.string());
        if (position != std::string::npos) {
          std::string args = line.substr(position + app.appimagePath.string().size());
          while (!args.empty() && (args.front() == '"' || args.front() == ' ')) {
            args.erase(0, 1);
          }
          if (!args.empty()) {
            args = " " + args;
          }
          line = "Exec=\"" + launcher.string() + "\"" + args;
          touched = true;
        }
      }
      rewritten += line + "\n";
      start = end + 1;
    }
    if (!touched) {
      continue;
    }
    const auto target = m_applicationsDir / source.filename();
    std::ofstream out(target, std::ios::trunc);
    if (!out) {
      error = i18n::tr("error.cannot-write") + target.string();
      return false;
    }
    out << rewritten;
    recorded.push_back(source.filename().string());
  }
  std::error_code dir_error;
  std::filesystem::create_directories(root, dir_error);
  std::ofstream record(root / "extra-desktops");
  for (const auto& name : recorded) {
    record << name << "\n";
  }
  return true;
}

bool Installer::refreshDesktop(const InstalledApp& app, std::string& error) {
  InstalledApp target = app;
  if (!registerDesktop(target)) {
    error = i18n::tr("error.desktop-write");
    return false;
  }
  return true;
}

void Installer::setIsolation(const InstalledApp& app, const IsolationState& state) {
  // The manager itself always runs unisolated, so its isolation settings do nothing.
  if (isSelf(app.appimagePath)) {
    return;
  }
  saveIsolationOverride(app.appimagePath.stem().string(), state, loadIsolationDefaults());
  applyIsolation(app);
  writeLauncher(app, state);
}

void Installer::syncIsolation() const {
  std::error_code error;
  if (!std::filesystem::is_directory(m_appsDir, error)) {
    return;
  }
  for (const auto& entry : std::filesystem::directory_iterator(m_appsDir, error)) {
    if (error) {
      break;
    }
    std::error_code file_error;
    if (!entry.is_regular_file(file_error)) {
      continue;
    }
    if (g_ascii_strcasecmp(entry.path().extension().string().c_str(), ".AppImage") != 0) {
      continue;
    }
    InstalledApp app;
    app.appimagePath = entry.path();
    app.slug = entry.path().stem().string();
    const bool self = isSelf(app.appimagePath);
    if (self) {
      removeEmptyScaffold(sandboxRoot(app.appimagePath));
    } else {
      // applyIsolation uses the effective state, so a sandboxed app gets its hidden
      // XDG dirs even when the global "isolate config" switch is off.
      applyIsolation(app);
    }
    writeLauncher(app, isolationFor(app), self);
  }
}

bool Installer::canRollback(const InstalledApp& app) const {
  std::error_code error;
  return std::filesystem::is_regular_file(std::filesystem::path(app.appimagePath.string() + ".old"), error);
}

bool Installer::rollback(InstalledApp& app, std::string& error) {
  error.clear();
  const auto backup = std::filesystem::path(app.appimagePath.string() + ".old");
  std::error_code fs_error;
  if (!std::filesystem::is_regular_file(backup, fs_error)) {
    error = i18n::tr("error.no-rollback");
    return false;
  }
  const auto staging = std::filesystem::path(app.appimagePath.string() + ".rollback-tmp");
  std::filesystem::rename(app.appimagePath, staging, fs_error);
  if (fs_error) {
    error = i18n::tr("error.replace-file") + fs_error.message();
    return false;
  }
  std::filesystem::rename(backup, app.appimagePath, fs_error);
  if (fs_error) {
    std::error_code restore_error;
    std::filesystem::rename(staging, app.appimagePath, restore_error);
    error = i18n::tr("error.replace-file") + fs_error.message();
    return false;
  }
  std::filesystem::rename(staging, backup, fs_error);
  return registerDesktop(app);
}

bool Installer::exportApp(const InstalledApp& app, const std::filesystem::path& dir, std::string& error) const {
  error.clear();
  std::error_code fs_error;
  std::filesystem::create_directories(dir, fs_error);
  if (fs_error) {
    error = i18n::tr("error.cannot-write") + dir.string();
    return false;
  }
  std::filesystem::copy_file(
      app.appimagePath, dir / app.appimagePath.filename(), std::filesystem::copy_options::overwrite_existing,
      fs_error
  );
  if (fs_error) {
    error = i18n::tr("error.cannot-write") + dir.string();
    return false;
  }
  if (!app.desktopPath.empty()) {
    std::error_code desktop_error;
    std::filesystem::copy_file(
        app.desktopPath, dir / app.desktopPath.filename(), std::filesystem::copy_options::overwrite_existing,
        desktop_error
    );
  }
  const std::string slug = app.appimagePath.stem().string();
  for (const auto& icon : {m_themeIconsDir / "hicolor" / "scalable" / "apps" / (slug + ".svg"),
                           m_themeIconsDir / "hicolor" / "256x256" / "apps" / (slug + ".png")}) {
    std::error_code icon_error;
    if (std::filesystem::is_regular_file(icon, icon_error)) {
      std::filesystem::copy_file(
          icon, dir / icon.filename(), std::filesystem::copy_options::overwrite_existing, icon_error
      );
    }
  }
  return true;
}

void Installer::clearIconCache() const {
  std::error_code error;
  std::filesystem::remove_all(m_iconsDir, error);
}

bool Installer::openAppsDir() const {
  GFile* dir = g_file_new_for_path(m_appsDir.c_str());
  gchar* uri = g_file_get_uri(dir);
  GError* error = nullptr;
  const gboolean launched = g_app_info_launch_default_for_uri(uri, nullptr, &error);
  if (error != nullptr) {
    g_error_free(error);
  }
  g_free(uri);
  g_object_unref(dir);
  return launched != FALSE;
}

} // namespace aim
