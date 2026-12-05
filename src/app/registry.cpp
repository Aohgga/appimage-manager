#include "app/registry.h"

#include <glib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <ctime>
#include <fstream>
#include <system_error>
#include <utility>

namespace aim {
namespace {

nlohmann::json toJson(const InstallRecord& record) {
  return {
      {"id", record.id},
      {"name", record.name},
      {"version", record.version},
      {"path", record.path.string()},
      {"desktop", record.desktop.string()},
      {"checksum", record.checksum},
      {"size", record.size},
      {"update_information", record.updateInformation},
      {"installed_at", record.installedAt},
      {"updated_at", record.updatedAt},
  };
}

InstallRecord fromJson(const nlohmann::json& object) {
  const auto text = [&object](const char* key) -> std::string {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
  };
  const auto number = [&object](const char* key) -> std::uintmax_t {
    const auto it = object.find(key);
    return it != object.end() && it->is_number_unsigned() ? it->get<std::uintmax_t>() : 0;
  };
  const auto integer = [&object](const char* key) -> std::int64_t {
    const auto it = object.find(key);
    return it != object.end() && it->is_number() ? it->get<std::int64_t>() : 0;
  };
  InstallRecord record;
  record.id = text("id");
  record.name = text("name");
  record.version = text("version");
  record.path = text("path");
  record.desktop = text("desktop");
  record.checksum = text("checksum");
  record.updateInformation = text("update_information");
  record.size = number("size");
  record.installedAt = integer("installed_at");
  record.updatedAt = integer("updated_at");
  return record;
}

} // namespace

std::filesystem::path registryPath() {
  return std::filesystem::path(g_get_user_data_dir()) / "appimage-manager" / "registry.json";
}

InstallationRegistry::InstallationRegistry() : InstallationRegistry(registryPath()) {}

InstallationRegistry::InstallationRegistry(std::filesystem::path file) : m_file(std::move(file)) {
  reload();
}

void InstallationRegistry::reload() {
  m_records.clear();
  std::ifstream input(m_file);
  if (!input) {
    return;
  }
  try {
    const auto root = nlohmann::json::parse(input);
    const auto installations = root.find("installations");
    if (installations == root.end() || !installations->is_array()) {
      return;
    }
    for (const auto& entry : *installations) {
      if (!entry.is_object()) {
        continue;
      }
      auto record = fromJson(entry);
      if (!record.id.empty()) {
        m_records.push_back(std::move(record));
      }
    }
  } catch (const nlohmann::json::exception&) {
    // A corrupt file must not stop the app; the registry rebuilds from the disk.
  }
}

bool InstallationRegistry::save() const {
  std::error_code error;
  std::filesystem::create_directories(m_file.parent_path(), error);
  nlohmann::json root;
  root["installations"] = nlohmann::json::array();
  for (const auto& record : m_records) {
    root["installations"].push_back(toJson(record));
  }
  const std::string temp = m_file.string() + ".tmp";
  {
    std::ofstream output(temp, std::ios::trunc);
    if (!output) {
      return false;
    }
    output << root.dump(2) << '\n';
    output.close();
    if (!output) {
      std::filesystem::remove(temp, error);
      return false;
    }
  }
  std::filesystem::rename(temp, m_file, error);
  return !error;
}

std::optional<InstallRecord> InstallationRegistry::find(std::string_view id) const {
  for (const auto& record : m_records) {
    if (record.id == id) {
      return record;
    }
  }
  return std::nullopt;
}

std::optional<InstallRecord> InstallationRegistry::findByChecksum(std::string_view checksum) const {
  if (checksum.empty()) {
    return std::nullopt;
  }
  const std::string wanted(checksum);
  for (const auto& record : m_records) {
    if (!record.checksum.empty() && g_ascii_strcasecmp(record.checksum.c_str(), wanted.c_str()) == 0) {
      return record;
    }
  }
  return std::nullopt;
}

void InstallationRegistry::upsert(const InstallRecord& record) {
  for (auto& existing : m_records) {
    if (existing.id == record.id) {
      auto updated = record;
      if (updated.installedAt == 0) {
        updated.installedAt = existing.installedAt;
      }
      updated.updatedAt = std::time(nullptr);
      existing = std::move(updated);
      return;
    }
  }
  auto added = record;
  if (added.installedAt == 0) {
    added.installedAt = std::time(nullptr);
  }
  m_records.push_back(std::move(added));
}

void InstallationRegistry::remove(std::string_view id) {
  m_records.erase(
      std::remove_if(m_records.begin(), m_records.end(), [id](const InstallRecord& record) {
        return record.id == id;
      }),
      m_records.end()
  );
}

bool InstallationRegistry::pruneMissing() {
  const auto before = m_records.size();
  m_records.erase(
      std::remove_if(m_records.begin(), m_records.end(), [](const InstallRecord& record) {
        std::error_code error;
        return !std::filesystem::is_regular_file(record.path, error);
      }),
      m_records.end()
  );
  return m_records.size() != before;
}

} // namespace aim
