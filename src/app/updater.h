#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace aim {

struct UpdateInfo {
  std::string filename;
  std::string url;
  std::string sha1;
  // URL of the .zsync control file, used by the optional delta path.
  std::string zsyncUrl;
  std::uintmax_t size = 0;
};

// SHA-256 hex digest of a file; empty when it cannot be read.
std::string checksumSha256(const std::filesystem::path& path);

// Reads the ELF .upd_info section, which is where appimagetool records the update source.
// Empty when the image carries none. This is the canonical source: the bundled desktop
// entry is optional, the ELF section is not.
std::string readUpdateInformation(const std::filesystem::path& image);

// Reads X-AppImage-UpdateInformation (zsync or gh-releases-zsync) and compares the remote
// image with localImage. A value means an update exists; nullopt with an empty error means
// the local image is current. Errors are reported through `error`.
std::optional<UpdateInfo> checkUpdate(
    const std::string& updateInformation, const std::filesystem::path& localImage, std::string& error
);

// Downloads `url` to `path`; when `sha256` is non-empty the file is verified against it.
bool downloadFile(
    const std::string& url, const std::filesystem::path& path, const std::string& sha256, std::string& error
);

// Downloads the new image next to localImage, verifies its SHA-1, then replaces localImage.
// `progress` receives 0..1 while the bytes arrive; `cancel` aborts the transfer.
bool downloadUpdate(
    const std::filesystem::path& localImage, const UpdateInfo& info, std::string& error,
    std::function<void(double)> progress = {}, std::atomic<bool>* cancel = nullptr, bool delta = false
);

} // namespace aim
