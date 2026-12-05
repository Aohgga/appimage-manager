#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aim {

// One installed AppImage. This is the authoritative record AppManager-style: the
// digest answers "is this exact image installed", the version answers "which build",
// and the paths say what to clean up. The applications directory is still scanned so
// images dropped in by hand keep working; the registry is what the app trusts.
struct InstallRecord {
  std::string id;
  std::string name;
  std::string version;
  std::filesystem::path path;
  std::filesystem::path desktop;
  std::string checksum;
  std::uintmax_t size = 0;
  std::string updateInformation;
  std::int64_t installedAt = 0;
  std::int64_t updatedAt = 0;
};

// $XDG_DATA_HOME/appimage-manager/registry.json
std::filesystem::path registryPath();

class InstallationRegistry {
public:
  InstallationRegistry();
  explicit InstallationRegistry(std::filesystem::path file);

  void reload();
  bool save() const;

  const std::vector<InstallRecord>& records() const noexcept { return m_records; }
  std::optional<InstallRecord> find(std::string_view id) const;
  std::optional<InstallRecord> findByChecksum(std::string_view checksum) const;
  // Adds or replaces the record with the same id; the original installedAt is kept.
  void upsert(const InstallRecord& record);
  void remove(std::string_view id);
  // Drops records whose image no longer exists (removed or renamed outside the app).
  // Returns true when the in-memory list changed.
  bool pruneMissing();

private:
  std::filesystem::path m_file;
  std::vector<InstallRecord> m_records;
};

} // namespace aim
