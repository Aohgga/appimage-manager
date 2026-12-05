#include "app/cli.h"

#include "app/config.h"

#include "app/desktop_override.h"
#include "app/installer.h"

#include "core/files/resource_paths.h"

#include "i18n/i18n.h"

#include <glib.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifndef AIM_VERSION
#define AIM_VERSION "unknown"
#endif

namespace aim {
namespace {

std::string trim(std::string_view text) {
  const auto start = text.find_first_not_of(" \t\r");
  if (start == std::string_view::npos) {
    return {};
  }
  const auto end = text.find_last_not_of(" \t\r");
  return std::string(text.substr(start, end - start + 1));
}

// The GUI stores the install directory in config.toml; the CLI has to agree with it.
std::filesystem::path configuredAppsDir() {
  const auto path = std::filesystem::path(g_get_user_config_dir()) / "appimage-manager" / "config.toml";
  std::ifstream file(path);
  for (std::string line; std::getline(file, line);) {
    const auto trimmed = trim(line);
    const auto equals = trimmed.find('=');
    if (equals == std::string::npos || trim(trimmed.substr(0, equals)) != "install_dir") {
      continue;
    }
    std::string value = trim(trimmed.substr(equals + 1));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
    }
    if (!value.empty()) {
      return value;
    }
  }
  return std::filesystem::path(g_get_home_dir()) / "Applications";
}

std::string jsonEscape(std::string_view value) {
  std::string out;
  out.reserve(value.size() + 2);
  for (const char ch : value) {
    switch (ch) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      out += ch;
      break;
    }
  }
  return out;
}

void printUsage() {
  std::printf("appimage-manager %s\n\n", AIM_VERSION);
  std::printf("%s", i18n::tr("cli.usage").c_str());
  std::printf("%s", i18n::tr("cli.usage.manager").c_str());
  std::printf("%s", i18n::tr("cli.usage.install-window").c_str());
  std::printf(
      "  appimage-manager install [--keep-both] <file.AppImage>\n"
      "  appimage-manager install --url <URL> [--sha256 <hex>]\n"
      "  appimage-manager uninstall <file.AppImage|slug>\n"
      "  appimage-manager list [--json]\n"
      "  appimage-manager export <slug> <dir>\n"
      "  appimage-manager rollback <slug>\n"
      "  appimage-manager set-desktop <slug> [--name N] [--comment C] [--categories G]\n"
      "  appimage-manager sync-desktop <slug>\n"
      "  appimage-manager update-check\n"
      "  appimage-manager update [--all] [<file.AppImage|slug>]\n"
      "  appimage-manager --is-installed <file.AppImage>\n"
      "  appimage-manager --version\n"
      "  appimage-manager --help\n"
  );
}

int commandInstall(Installer& installer, int argc, char** argv) {
  std::string file;
  std::string url;
  std::string sha256;
  bool keep_both = false;
  for (int index = 2; index < argc; ++index) {
    const std::string arg = argv[index];
    if (arg == "--keep-both") {
      keep_both = true;
    } else if (arg == "--url" && index + 1 < argc) {
      url = argv[++index];
    } else if (arg == "--sha256" && index + 1 < argc) {
      sha256 = argv[++index];
    } else if (!arg.empty() && arg.front() == '-') {
      std::fprintf(stderr, i18n::tr("cli.unknown-option").c_str(), arg.c_str());
      return 2;
    } else {
      file = arg;
    }
  }
  if (file.empty() && url.empty()) {
    std::fputs(i18n::tr("cli.missing-path").c_str(), stderr);
    return 2;
  }
  if (!url.empty()) {
    std::string name = url;
    const auto slash = name.rfind('/');
    if (slash != std::string::npos) {
      name = name.substr(slash + 1);
    }
    const auto query = name.find('?');
    if (query != std::string::npos) {
      name = name.substr(0, query);
    }
    constexpr std::string_view kAppImageSuffix = ".AppImage";
    if (name.size() < kAppImageSuffix.size() ||
        name.compare(name.size() - kAppImageSuffix.size(), kAppImageSuffix.size(), kAppImageSuffix) != 0) {
      name += kAppImageSuffix;
    }
    const auto download =
        std::filesystem::path(g_get_user_cache_dir()) / "appimage-manager" / "downloads" / name;
    std::error_code download_error;
    std::filesystem::create_directories(download.parent_path(), download_error);
    std::string error;
    if (!downloadFile(url, download, sha256, error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }
    file = download.string();
  }

  std::string error;
  const auto info = installer.inspect(file, error);
  if (!info.has_value()) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  const InstallMode mode =
      keep_both ? InstallMode::KeepBoth : (installer.isInstalled(info->slug) ? InstallMode::Replace : InstallMode::Install);
  const auto result = installer.install(*info, mode);
  if (!result.ok) {
    std::fprintf(stderr, "%s\n", result.message.c_str());
    return 1;
  }
  std::printf("%s\n", result.installedAppImage.c_str());
  return 0;
}

std::optional<InstalledApp> findInstalled(Installer& installer, const std::string& argument) {
  auto apps = installer.listInstalled();
  std::error_code error;
  const auto absolute = std::filesystem::absolute(argument, error);
  for (auto& app : apps) {
    if (app.slug == argument || app.name == argument) {
      return app;
    }
    if (app.appimagePath.filename().string() == argument) {
      return app;
    }
    std::error_code canonical_error;
    if (!error && std::filesystem::weakly_canonical(app.appimagePath, canonical_error) == absolute) {
      return app;
    }
  }
  return std::nullopt;
}

int commandUninstall(Installer& installer, int argc, char** argv) {
  if (argc < 3) {
    std::fputs(i18n::tr("cli.missing-path-slug").c_str(), stderr);
    return 2;
  }
  const auto app = findInstalled(installer, argv[2]);
  if (!app.has_value()) {
    std::fprintf(stderr, i18n::tr("cli.not-found").c_str(), argv[2]);
    return 1;
  }
  const auto result = installer.uninstall(*app);
  if (!result.ok) {
    std::fprintf(stderr, "%s\n", result.message.c_str());
    return 1;
  }
  std::printf("%s\n", result.message.c_str());
  return 0;
}

int commandList(Installer& installer, bool json) {
  auto apps = installer.listInstalled();
  if (json) {
    std::printf("[");
    for (std::size_t index = 0; index < apps.size(); ++index) {
      const auto& app = apps[index];
      std::printf(
          "%s\n  {\"name\":\"%s\",\"slug\":\"%s\",\"version\":\"%s\",\"description\":\"%s\","
          "\"size\":%llu,\"path\":\"%s\",\"desktop\":\"%s\"}",
          index == 0 ? "" : ",", jsonEscape(app.name).c_str(), jsonEscape(app.slug).c_str(),
          jsonEscape(app.version).c_str(), jsonEscape(app.description).c_str(),
          static_cast<unsigned long long>(app.size), jsonEscape(app.appimagePath.string()).c_str(),
          jsonEscape(app.desktopPath.string()).c_str()
      );
    }
    std::printf("\n]\n");
    return 0;
  }
  for (const auto& app : apps) {
    std::printf("%s\t%s\t%llu\t%s\n", app.name.c_str(), app.version.c_str(),
                static_cast<unsigned long long>(app.size), app.appimagePath.c_str());
  }
  return 0;
}

int commandUpdateCheck(Installer& installer) {
  auto apps = installer.listInstalled();
  int failures = 0;
  for (auto& app : apps) {
    std::string error;
    const auto update = installer.checkUpdate(app, error);
    if (!error.empty()) {
      std::printf("%s\terror\t%s\n", app.name.c_str(), error.c_str());
      ++failures;
    } else if (update.has_value()) {
      std::printf(
          "%s\tupdate\t%s\t%llu\t%s\n", app.name.c_str(), update->filename.c_str(),
          static_cast<unsigned long long>(update->size), update->url.c_str()
      );
    } else {
      std::printf("%s\tup-to-date\n", app.name.c_str());
    }
  }
  return failures == 0 ? 0 : 1;
}

int commandUpdate(Installer& installer, int argc, char** argv) {
  bool all = false;
  std::string target;
  for (int index = 2; index < argc; ++index) {
    const std::string arg = argv[index];
    if (arg == "--all") {
      all = true;
    } else if (!arg.empty() && arg.front() == '-') {
      std::fprintf(stderr, i18n::tr("cli.unknown-option").c_str(), arg.c_str());
      return 2;
    } else {
      target = arg;
    }
  }

  std::vector<InstalledApp> apps;
  if (all || target.empty()) {
    apps = installer.listInstalled();
  } else {
    const auto found = findInstalled(installer, target);
    if (!found.has_value()) {
      std::fprintf(stderr, i18n::tr("cli.not-found").c_str(), target.c_str());
      return 1;
    }
    apps.push_back(*found);
  }

  int failures = 0;
  for (auto& app : apps) {
    std::string error;
    const auto update = installer.checkUpdate(app, error);
    if (!error.empty()) {
      std::printf(i18n::tr("cli.up.check-failed").c_str(), app.name.c_str(), error.c_str());
      ++failures;
      continue;
    }
    if (!update.has_value()) {
      std::printf(i18n::tr("cli.up.to-date").c_str(), app.name.c_str());
      continue;
    }
    if (installer.applyUpdate(app, *update, error, {}, nullptr, loadConfig().zsyncDelta)) {
      std::printf(i18n::tr("cli.up.updated").c_str(), app.name.c_str(), update->filename.c_str());
    } else {
      std::printf(i18n::tr("cli.up.failed").c_str(), app.name.c_str(), error.c_str());
      ++failures;
    }
  }
  return failures == 0 ? 0 : 1;
}

int commandSetDesktop(Installer& installer, int argc, char** argv) {
  if (argc < 3) {
    std::fputs(i18n::tr("cli.desktop-usage").c_str(), stderr);
    return 2;
  }
  auto app = findInstalled(installer, argv[2]);
  if (!app.has_value()) {
    std::fprintf(stderr, i18n::tr("cli.not-found").c_str(), argv[2]);
    return 1;
  }
  DesktopOverride override = loadDesktopOverride(app->appimagePath.stem().string());
  for (int index = 3; index < argc; ++index) {
    const std::string arg = argv[index];
    if (arg == "--name" && index + 1 < argc) {
      override.name = argv[++index];
    } else if (arg == "--comment" && index + 1 < argc) {
      override.comment = argv[++index];
    } else if (arg == "--categories" && index + 1 < argc) {
      override.categories = argv[++index];
    } else {
      std::fprintf(stderr, i18n::tr("cli.unknown-option").c_str(), arg.c_str());
      return 2;
    }
  }
  saveDesktopOverride(app->appimagePath.stem().string(), override);
  std::string error;
  if (!installer.refreshDesktop(*app, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  std::printf("%s\n", app->desktopPath.c_str());
  return 0;
}

int commandSyncDesktop(Installer& installer, int argc, char** argv) {
  if (argc < 3) {
    std::fputs(i18n::tr("cli.missing-path-slug").c_str(), stderr);
    return 2;
  }
  auto app = findInstalled(installer, argv[2]);
  if (!app.has_value()) {
    std::fprintf(stderr, i18n::tr("cli.not-found").c_str(), argv[2]);
    return 1;
  }
  std::string error;
  if (!installer.syncExtraDesktops(*app, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  std::printf("%s\n", app->appimagePath.c_str());
  return 0;
}

int commandRollback(Installer& installer, int argc, char** argv) {
  if (argc < 3) {
    std::fputs(i18n::tr("cli.missing-path-slug").c_str(), stderr);
    return 2;
  }
  auto app = findInstalled(installer, argv[2]);
  if (!app.has_value()) {
    std::fprintf(stderr, i18n::tr("cli.not-found").c_str(), argv[2]);
    return 1;
  }
  std::string error;
  if (!installer.rollback(*app, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  std::printf("%s\n", app->appimagePath.c_str());
  return 0;
}

int commandExport(Installer& installer, int argc, char** argv) {
  if (argc < 4) {
    std::fputs(i18n::tr("cli.export-usage").c_str(), stderr);
    return 2;
  }
  const auto app = findInstalled(installer, argv[2]);
  if (!app.has_value()) {
    std::fprintf(stderr, i18n::tr("cli.not-found").c_str(), argv[2]);
    return 1;
  }
  std::string error;
  if (!installer.exportApp(*app, argv[3], error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  std::printf("%s\n", argv[3]);
  return 0;
}

int commandIsInstalled(Installer& installer, int argc, char** argv) {
  if (argc < 3) {
    std::fputs(i18n::tr("cli.missing-path").c_str(), stderr);
    return 2;
  }
  std::string error;
  const auto info = installer.inspect(argv[2], error);
  if (!info.has_value()) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  const bool installed = installer.isInstalled(info->slug);
  std::printf("%s\n", installed ? "yes" : "no");
  return installed ? 0 : 1;
}

} // namespace

int runCli(int argc, char** argv) {
  if (argc < 2) {
    return -1;
  }
  const std::string command = argv[1];
  const bool is_install = command == "install";
  const bool is_uninstall = command == "uninstall";
  const bool is_list = command == "list";
  const bool is_is_installed = command == "--is-installed";
  const bool is_update_check = command == "update-check";
  const bool is_update = command == "update";
  const bool is_export = command == "export";
  const bool is_rollback = command == "rollback";
  const bool is_sync_desktop = command == "sync-desktop";
  const bool is_set_desktop = command == "set-desktop";
  const bool is_version = command == "--version" || command == "-V";
  const bool is_help = command == "--help" || command == "-h" || command == "help";
  if (!is_version && !is_help && !is_install && !is_uninstall && !is_list && !is_is_installed && !is_update_check &&
      !is_update && !is_export && !is_rollback && !is_set_desktop && !is_sync_desktop) {
    // Not a command: the first argument is an AppImage path for the install window.
    // Return before configuring the asset roots; the GUI configures them itself and a
    // second setAssetRoots() after an asset lookup aborts the process.
    return -1;
  }

  // The CLI runs before the GUI, so the asset roots and catalogs need setting up here.
  // AppImage builds carry their own assets under $APPDIR.
  std::filesystem::path assets = AIM_ASSETSDIR;
  if (const char* appdir = g_getenv("APPDIR"); appdir != nullptr && *appdir != '\0') {
    const auto bundled = std::filesystem::path(appdir) / "usr/share/appimage-manager/assets";
    if (std::filesystem::exists(bundled)) {
      assets = bundled;
    }
  }
  paths::setAssetRoots({.application = assets, .library = assets});
  i18n::Service::instance().init({});
  if (is_version) {
    std::printf("%s\n", AIM_VERSION);
    return 0;
  }
  if (is_help) {
    printUsage();
    return 0;
  }

  Installer installer;
  installer.setAppsDir(configuredAppsDir());
  // Keep launchers in sync with the on-disk config even when only the CLI runs.
  installer.syncIsolation();

  if (is_install) {
    return commandInstall(installer, argc, argv);
  }
  if (is_uninstall) {
    return commandUninstall(installer, argc, argv);
  }
  if (is_update_check) {
    return commandUpdateCheck(installer);
  }
  if (is_update) {
    return commandUpdate(installer, argc, argv);
  }
  if (is_export) {
    return commandExport(installer, argc, argv);
  }
  if (is_rollback) {
    return commandRollback(installer, argc, argv);
  }
  if (is_set_desktop) {
    return commandSetDesktop(installer, argc, argv);
  }
  if (is_sync_desktop) {
    return commandSyncDesktop(installer, argc, argv);
  }
  if (is_list) {
    bool json = false;
    for (int index = 2; index < argc; ++index) {
      if (std::strcmp(argv[index], "--json") == 0) {
        json = true;
      } else {
        std::fprintf(stderr, i18n::tr("cli.unknown-option").c_str(), argv[index]);
        return 2;
      }
    }
    return commandList(installer, json);
  }
  return commandIsInstalled(installer, argc, argv);
}

} // namespace aim
