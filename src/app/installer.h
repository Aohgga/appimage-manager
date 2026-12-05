#pragma once

#include "app/isolation.h"
#include "app/registry.h"
#include "app/updater.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace aim {

struct SandboxState;

enum class InstallMode { Install, Replace, KeepBoth };

struct AppImageInfo {
  std::filesystem::path path;
  std::string name;
  std::string slug;
  std::string version;
};

struct InstallResult {
  bool ok = false;
  std::string message;
  std::filesystem::path installedAppImage;
  std::filesystem::path installedDesktop;
};

struct InstalledApp {
  std::string name;
  std::string slug;
  std::string version;
  std::string description;
  // X-AppImage-UpdateInformation, copied from the bundled desktop entry at install time.
  std::string updateInformation;
  std::uintmax_t size = 0;
  std::filesystem::path appimagePath;
  std::filesystem::path desktopPath;
};

class Installer {
public:
  Installer();
  Installer(const Installer&) = delete;
  Installer& operator=(const Installer&) = delete;

  // Reads the AppImage identity from its file name. No extraction: on NixOS the
  // image is executed directly on every distro, so
  // the manager only has to place the file and register a desktop entry.
  std::optional<AppImageInfo> inspect(const std::filesystem::path& appimage, std::string& error);

  bool isInstalled(const std::string& slug) const;

  // Copies the AppImage, exports the icon it bundles into the hicolor theme, and
  // writes a desktop entry from the .desktop file inside the image when it has one.
  InstallResult install(const AppImageInfo& info, InstallMode mode);

  // Scans the applications directory for AppImages and pairs them with their desktop entries.
  std::vector<InstalledApp> listInstalled();

  // Registers a desktop entry and icon for an AppImage that already sits in the applications
  // directory. Used for files copied there by hand, which were never installed through the app.
  bool createDesktopEntry(InstalledApp& app);

  // Rewrites the desktop entry and icon when the AppImage is newer than them, i.e. it was
  // replaced without going through install().
  bool refreshStale(InstalledApp& app);

  // Checks the update information embedded in the image; nullopt means it is current.
  std::optional<UpdateInfo> checkUpdate(const InstalledApp& app, std::string& error);

  // Downloads, verifies and replaces the AppImage, then rewrites its desktop entry and icon.
  // `progress` receives 0..1 while bytes arrive; `cancel` aborts the transfer.
  bool applyUpdate(
      InstalledApp& app, const UpdateInfo& info, std::string& error,
      std::function<void(double)> progress = {}, std::atomic<bool>* cancel = nullptr, bool delta = false
  );

  // Icon for an installed AppImage: the exported hicolor icon first, then a cache
  // extracted from the image. The cache is refreshed when the AppImage changes.
  std::optional<std::filesystem::path> iconFor(const InstalledApp& app);

  // Icon for an AppImage that is not installed yet, used by the install dialog.
  std::optional<std::filesystem::path> previewIcon(const AppImageInfo& info);

  void setAppsDir(std::filesystem::path dir);
  const std::filesystem::path& appsDir() const noexcept { return m_appsDir; }

  InstallResult uninstall(const InstalledApp& app);

  // Terminal launcher: writes ~/.local/bin/<slug>. The wrapper goes through
  // execs the image directly on every distro.
  // isOnPath() only trusts files carrying our marker.
  bool addToPath(const InstalledApp& app);
  bool removeFromPath(const InstalledApp& app);
  bool isOnPath(const InstalledApp& app) const;

  // Starts an installed AppImage: direct exec
  // elsewhere (selected at build time by meson's appimage_runner option).
  bool launch(const InstalledApp& app) const;

  // Portable isolation: creates/removes `<image>.config`, `<image>.home`,
  // `<image>.share`, `<image>.cache` next to the image. The AppImage runtime
  // redirects XDG_CONFIG_HOME / HOME itself, so no launcher or desktop rewrite
  // is needed. Disabling renames the directory to `.off` instead of deleting it.
  IsolationState isolationFor(const InstalledApp& app) const;
  // Isolation actually used: the sandbox forces the hidden XDG dirs on, so the
  // switches and the launcher always agree.
  IsolationState effectiveIsolation(const InstalledApp& app) const;
  // Sandbox state the launcher uses; the manager itself always runs unjailed.
  SandboxState sandboxFor(const InstalledApp& app) const;
  // True when `image` is the AppImage this process runs from, or a byte-identical
  // installed copy of it (the same check AppManager uses for its own installation).
  bool isSelf(const std::filesystem::path& image) const;
  // True when the running image is already installed (digest match). A non-AppImage
  // process counts as installed.
  bool isSelfInstalled() const;
  // Leftover hidden XDG tree next to the installed copy of the running image (older
  // builds created one). Null when there is none, or it holds nothing but empty dirs.
  std::optional<std::filesystem::path> staleSelfIsolationDir() const;
  void applyIsolation(const InstalledApp& app) const;
  void setIsolation(const InstalledApp& app, const IsolationState& state);
  // Applies the current defaults/overrides to every AppImage in the applications
  // directory; idempotent, called at startup and after the defaults change.
  void syncIsolation() const;

  // Opens the applications directory in the user's file manager.
  bool openAppsDir() const;

  // True when the last update left a <image>.old next to the image.
  bool canRollback(const InstalledApp& app) const;

  // Rewrites the launcher (after launch args/env or isolation changes).
  bool refreshLauncher(const InstalledApp& app) const;

  // Rewrites desktop entries the app itself created (Exec points at the image) so
  // they go through the launcher and inherit isolation/sandbox settings.
  bool syncExtraDesktops(const InstalledApp& app, std::string& error);

  // Rewrites the desktop entry and icon (after a desktop override change).
  bool refreshDesktop(const InstalledApp& app, std::string& error);

  // Swaps the image with <image>.old, restoring the previous version.
  bool rollback(InstalledApp& app, std::string& error);

  // Copies the image, its desktop entry and icons into `dir` (a portable export).
  bool exportApp(const InstalledApp& app, const std::filesystem::path& dir, std::string& error) const;

  // Drops the extracted-icon cache; icons are re-extracted on the next list build.
  void clearIconCache() const;

private:
  bool registerDesktop(InstalledApp& app);

  // Launcher script started by the GUI, the desktop entry and the PATH link. It
  // exports the isolated XDG variables (
  // runtime's own portable detection cannot see the original directories).
  std::filesystem::path launcherPath(const std::string& slug) const;
  bool writeLauncher(const InstalledApp& app, const IsolationState& state, bool plain = false) const;
  bool writeLauncher(const InstalledApp& app) const;

  // Stable symlink to the FHS env compiled into this binary (~/.local/share/...).
  std::filesystem::path fhsRootfsLink() const;
  bool ensureFhsRootfsLink() const;

  std::filesystem::path m_appsDir;
  std::filesystem::path m_applicationsDir;
  std::filesystem::path m_iconsDir;
  std::filesystem::path m_themeIconsDir;
  std::filesystem::path m_launcherDir;
  InstallationRegistry m_registry;
};

} // namespace aim
