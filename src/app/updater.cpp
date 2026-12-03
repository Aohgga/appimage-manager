#include "app/updater.h"

#include "i18n/i18n.h"

#include <curl/curl.h>
#include <glib.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string_view>
#include <thread>
#include <vector>

namespace aim {
namespace {

struct CurlGlobal {
  CurlGlobal() { curl_global_init(CURL_GLOBAL_DEFAULT); }
  ~CurlGlobal() { curl_global_cleanup(); }
};
const CurlGlobal g_curl_global;

std::string trim(std::string_view text) {
  const auto start = text.find_first_not_of(" \t\r\n");
  if (start == std::string_view::npos) {
    return {};
  }
  const auto end = text.find_last_not_of(" \t\r\n");
  return std::string(text.substr(start, end - start + 1));
}

bool startsWith(std::string_view text, std::string_view prefix) { return text.rfind(prefix, 0) == 0; }

struct DownloadSink {
  FILE* file = nullptr;
  const std::function<void(double)>* progress = nullptr;
  std::atomic<bool>* cancel = nullptr;
  std::uintmax_t expected = 0;
};

std::size_t writeCallback(char* data, std::size_t size, std::size_t count, void* user) {
  auto* sink = static_cast<DownloadSink*>(user);
  return std::fwrite(data, size, count, sink->file);
}

int progressCallback(void* user, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
  auto* sink = static_cast<DownloadSink*>(user);
  if (sink->cancel != nullptr && sink->cancel->load(std::memory_order_relaxed)) {
    return 1;
  }
  if (sink->progress != nullptr && *sink->progress) {
    // Chunked responses report total 0; fall back to the size from the .zsync header.
    const double denominator = total > 0 ? static_cast<double>(total) : static_cast<double>(sink->expected);
    if (denominator > 0.0) {
      (*sink->progress)(std::min(1.0, static_cast<double>(now) / denominator));
    }
  }
  return 0;
}

// libcurl keeps the download cancellable and reports progress, unlike a curl subprocess.
// Flaky proxies and mobile links are common, so the transfer is retried; a cancel
// request is not.
bool downloadTo(
    const std::string& url, const std::filesystem::path& path, std::string& error,
    std::function<void(double)> progress = {}, std::atomic<bool>* cancel = nullptr,
    const std::vector<std::string>& headers = {}, std::uintmax_t expected = 0
) {
  constexpr int kAttempts = 3;
  for (int attempt = 0; attempt < kAttempts; ++attempt) {
    if (attempt > 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(400 * attempt));
    }
    CURL* handle = curl_easy_init();
    if (handle == nullptr) {
      error = i18n::tr("error.network-init");
      return false;
    }
    FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
      curl_easy_cleanup(handle);
      error = i18n::tr("error.cannot-write") + path.string();
      return false;
    }
    DownloadSink sink{.file = file, .progress = &progress, .cancel = cancel, .expected = expected};
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(handle, CURLOPT_USERAGENT, "appimage-manager");
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, progressCallback);
    curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &sink);
    curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
    struct curl_slist* header_list = nullptr;
    for (const auto& header : headers) {
      header_list = curl_slist_append(header_list, header.c_str());
    }
    if (header_list != nullptr) {
      curl_easy_setopt(handle, CURLOPT_HTTPHEADER, header_list);
    }
    const CURLcode code = curl_easy_perform(handle);
    long status = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
    if (header_list != nullptr) {
      curl_slist_free_all(header_list);
    }
    curl_easy_cleanup(handle);
    std::fclose(file);
    if (code == CURLE_OK) {
      return true;
    }
    std::error_code remove_error;
    std::filesystem::remove(path, remove_error);
    if (code == CURLE_ABORTED_BY_CALLBACK) {
      error = i18n::tr("update.cancelled");
      return false;
    }
    if (attempt + 1 == kAttempts) {
      error = url + "（HTTP " + std::to_string(status) + "）";
      return false;
    }
  }
  return false;
}

std::string readWholeFile(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return {};
  }
  file.seekg(0, std::ios::end);
  const auto size = file.tellg();
  if (size <= 0) {
    return {};
  }
  std::string data(static_cast<std::size_t>(size), '\0');
  file.seekg(0);
  file.read(data.data(), size);
  return data;
}

std::string checksumHex(const std::filesystem::path& path, GChecksumType type) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return {};
  }
  GChecksum* checksum = g_checksum_new(type);
  if (checksum == nullptr) {
    return {};
  }
  std::vector<char> buffer(64 * 1024);
  while (file) {
    file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    const auto count = file.gcount();
    if (count > 0) {
      g_checksum_update(checksum, reinterpret_cast<const guchar*>(buffer.data()), static_cast<gsize>(count));
    }
  }
  std::string result = g_checksum_get_string(checksum);
  g_checksum_free(checksum);
  return result;
}

std::string checksumSha1(const std::filesystem::path& path) { return checksumHex(path, G_CHECKSUM_SHA1); }

std::string checksumSha256(const std::filesystem::path& path) { return checksumHex(path, G_CHECKSUM_SHA256); }

bool sameHex(std::string_view left, std::string_view right) {
  if (left.size() != right.size()) {
    return false;
  }
  for (std::size_t index = 0; index < left.size(); ++index) {
    if (g_ascii_tolower(left[index]) != g_ascii_tolower(right[index])) {
      return false;
    }
  }
  return true;
}

// Minimal glob for release asset names: '*' matches any run of characters.
bool globMatches(std::string_view pattern, std::string_view text) {
  std::size_t p = 0;
  std::size_t t = 0;
  std::size_t star = std::string_view::npos;
  std::size_t mark = 0;
  while (t < text.size()) {
    if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
      ++p;
      ++t;
    } else if (p < pattern.size() && pattern[p] == '*') {
      star = p++;
      mark = t;
    } else if (star != std::string_view::npos) {
      p = star + 1;
      t = ++mark;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == '*') {
    ++p;
  }
  return p == pattern.size();
}

std::string resolveUrl(const std::string& base, const std::string& relative) {
  gchar* resolved = g_uri_resolve_relative(base.c_str(), relative.c_str(), G_URI_FLAGS_NONE, nullptr);
  std::string result = resolved != nullptr ? resolved : relative;
  g_free(resolved);
  return result;
}

std::vector<std::string> splitFields(std::string_view spec) {
  std::vector<std::string> fields;
  std::size_t start = 0;
  while (start <= spec.size()) {
    const auto end = spec.find('|', start);
    if (end == std::string_view::npos) {
      fields.emplace_back(spec.substr(start));
      break;
    }
    fields.emplace_back(spec.substr(start, end - start));
    start = end + 1;
  }
  return fields;
}

std::optional<std::string> githubZsyncUrl(const std::string& spec, std::string& error) {
  const auto fields = splitFields(spec);
  if (fields.size() < 5) {
    error = i18n::tr("update.missing-fields");
    return std::nullopt;
  }
  const std::string& owner = fields[1];
  const std::string& repo = fields[2];
  const std::string& tag = fields[3];
  const std::string& pattern = fields[4];

  std::string api = "https://api.github.com/repos/" + owner + "/" + repo + "/releases/";
  api += (tag.empty() || tag == "latest") ? "latest" : "tags/" + tag;

  gchar* temp = g_dir_make_tmp("appimage-manager-gh-XXXXXX", nullptr);
  if (temp == nullptr) {
    error = i18n::tr("error.temp-dir");
    return std::nullopt;
  }
  const std::filesystem::path temp_path = temp;
  g_free(temp);

  std::optional<std::string> result;
  const auto response = temp_path / "release.json";
  std::vector<std::string> headers;
  if (const char* token = std::getenv("GITHUB_TOKEN"); token != nullptr && *token != '\0') {
    headers.push_back(std::string("Authorization: Bearer ") + token);
  }
  if (!downloadTo(api, response, error, {}, nullptr, headers)) {
    // A 403 here is the anonymous API rate limit, not a missing release.
    error = i18n::tr("error.github-release") + error;
    if (error.find("HTTP 403") != std::string::npos) {
      error += i18n::tr("error.github-rate-limit");
    }
  } else {
    const std::string json = readWholeFile(response);
    constexpr std::string_view key = "\"browser_download_url\"";
    std::size_t pos = 0;
    while ((pos = json.find(key, pos)) != std::string::npos) {
      pos += key.size();
      // GitHub returns pretty-printed JSON: `"key": "value"`, with whitespace after the colon.
      while (pos < json.size() &&
             (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n' || json[pos] == '\r' || json[pos] == ':')) {
        ++pos;
      }
      if (pos >= json.size() || json[pos] != '"') {
        continue;
      }
      ++pos;
      const auto end = json.find('"', pos);
      if (end == std::string::npos) {
        break;
      }
      const std::string url = json.substr(pos, end - pos);
      const auto slash = url.rfind('/');
      const std::string name = slash == std::string::npos ? url : url.substr(slash + 1);
      if (globMatches(pattern, name)) {
        result = url;
        break;
      }
      pos = end;
    }
    if (!result.has_value()) {
      error = i18n::tr("update.asset.none") + pattern + i18n::tr("update.asset.suffix");
    }
  }
  std::error_code cleanup;
  std::filesystem::remove_all(temp_path, cleanup);
  return result;
}

std::optional<std::string> resolveZsyncUrl(const std::string& updateInformation, std::string& error) {
  if (startsWith(updateInformation, "zsync|")) {
    return updateInformation.substr(6);
  }
  if (startsWith(updateInformation, "gh-releases-zsync|")) {
    return githubZsyncUrl(updateInformation, error);
  }
  error = i18n::tr("update.unsupported");
  return std::nullopt;
}

struct ZsyncHeader {
  std::string filename;
  std::string url;
  std::string sha1;
  std::uintmax_t size = 0;
};

std::optional<ZsyncHeader> parseZsyncHeader(std::string_view text) {
  ZsyncHeader header;
  std::size_t start = 0;
  // The textual header is short; stop at SHA-1, which is followed by binary block data.
  while (start < text.size() && start < 16384) {
    auto end = text.find('\n', start);
    if (end == std::string_view::npos) {
      end = text.size();
    }
    const auto line = text.substr(start, end - start);
    start = end + 1;
    if (startsWith(line, "Filename: ")) {
      header.filename = trim(line.substr(10));
    } else if (startsWith(line, "URL: ")) {
      header.url = trim(line.substr(5));
    } else if (startsWith(line, "SHA-1: ")) {
      header.sha1 = trim(line.substr(7));
      break;
    } else if (startsWith(line, "Length: ")) {
      const std::string value = trim(line.substr(8));
      header.size = g_ascii_strtoull(value.c_str(), nullptr, 10);
    }
  }
  if (header.filename.empty() || header.sha1.empty()) {
    return std::nullopt;
  }
  return header;
}

} // namespace

std::string readUpdateInformation(const std::filesystem::path& image) {
  std::ifstream file(image, std::ios::binary);
  if (!file) {
    return {};
  }
  unsigned char ident[16] = {};
  file.read(reinterpret_cast<char*>(ident), sizeof(ident));
  if (file.gcount() != static_cast<std::streamsize>(sizeof(ident)) || ident[0] != 0x7F || ident[1] != 'E' ||
      ident[2] != 'L' || ident[3] != 'F') {
    return {};
  }
  // Only 64-bit little-endian ELF; every AppImage in practice is.
  if (ident[4] != 2 || ident[5] != 1) {
    return {};
  }

  const auto read_at = [&file](std::uint64_t offset, void* out, std::size_t size) {
    file.seekg(static_cast<std::streamoff>(offset));
    file.read(static_cast<char*>(out), static_cast<std::streamsize>(size));
    return file.gcount() == static_cast<std::streamsize>(size);
  };

  std::uint64_t section_offset = 0;
  std::uint16_t section_entry_size = 0;
  std::uint16_t section_count = 0;
  std::uint16_t names_index = 0;
  if (!read_at(40, &section_offset, sizeof(section_offset)) ||
      !read_at(58, &section_entry_size, sizeof(section_entry_size)) ||
      !read_at(60, &section_count, sizeof(section_count)) || !read_at(62, &names_index, sizeof(names_index))) {
    return {};
  }
  if (section_offset == 0 || section_count == 0 || names_index >= section_count || section_entry_size < 64) {
    return {};
  }

  // Section name string table.
  std::uint64_t names_offset = 0;
  std::uint64_t names_size = 0;
  {
    unsigned char header[64];
    if (!read_at(section_offset + static_cast<std::uint64_t>(names_index) * section_entry_size, header, sizeof(header))) {
      return {};
    }
    std::memcpy(&names_offset, header + 24, sizeof(names_offset));
    std::memcpy(&names_size, header + 32, sizeof(names_size));
  }
  if (names_size == 0 || names_size > (1U << 20)) {
    return {};
  }
  std::string names(names_size, '\0');
  if (!read_at(names_offset, names.data(), names.size())) {
    return {};
  }

  for (std::uint16_t index = 0; index < section_count; ++index) {
    unsigned char header[64];
    if (!read_at(section_offset + static_cast<std::uint64_t>(index) * section_entry_size, header, sizeof(header))) {
      return {};
    }
    std::uint32_t name_offset = 0;
    std::memcpy(&name_offset, header, sizeof(name_offset));
    if (name_offset >= names_size) {
      continue;
    }
    if (std::strcmp(names.c_str() + name_offset, ".upd_info") != 0) {
      continue;
    }
    std::uint64_t content_offset = 0;
    std::uint64_t content_size = 0;
    std::memcpy(&content_offset, header + 24, sizeof(content_offset));
    std::memcpy(&content_size, header + 32, sizeof(content_size));
    if (content_size == 0 || content_size > 4096) {
      return {};
    }
    std::string value(content_size, '\0');
    if (!read_at(content_offset, value.data(), value.size())) {
      return {};
    }
    if (const auto nul = value.find('\0'); nul != std::string::npos) {
      value.resize(nul);
    }
    return trim(value);
  }
  return {};
}

std::optional<UpdateInfo> checkUpdate(
    const std::string& updateInformation, const std::filesystem::path& localImage, std::string& error
) {
  error.clear();
  if (updateInformation.empty()) {
    error = i18n::tr("error.no-update-info");
    return std::nullopt;
  }
  const auto zsync_url = resolveZsyncUrl(updateInformation, error);
  if (!zsync_url.has_value()) {
    return std::nullopt;
  }

  gchar* temp = g_dir_make_tmp("appimage-manager-zsync-XXXXXX", nullptr);
  if (temp == nullptr) {
    error = i18n::tr("error.temp-dir");
    return std::nullopt;
  }
  const std::filesystem::path temp_path = temp;
  g_free(temp);

  std::optional<UpdateInfo> result;
  const auto zsync_file = temp_path / "update.zsync";
  if (!downloadTo(*zsync_url, zsync_file, error)) {
    error = i18n::tr("update.download-info-failed") + error;
  } else if (const auto header = parseZsyncHeader(readWholeFile(zsync_file)); !header.has_value()) {
    error = i18n::tr("error.zsync-parse");
  } else {
    std::error_code size_error;
    const auto local_size = std::filesystem::file_size(localImage, size_error);
    // Size differs => definitely another image. Same size needs the hash comparison.
    const bool current = header->size != 0 && !size_error && header->size == local_size &&
        sameHex(checksumSha1(localImage), header->sha1);
    if (!current) {
      UpdateInfo info;
      info.filename = header->filename;
      info.sha1 = header->sha1;
      info.size = header->size;
      info.url = resolveUrl(*zsync_url, header->url.empty() ? header->filename : header->url);
      info.zsyncUrl = *zsync_url;
      result = info;
    }
  }
  std::error_code cleanup_error;
  std::filesystem::remove_all(temp_path, cleanup_error);
  return result;
}

bool downloadFile(
    const std::string& url, const std::filesystem::path& path, const std::string& sha256, std::string& error
) {
  error.clear();
  if (!downloadTo(url, path, error)) {
    return false;
  }
  if (!sha256.empty() && !sameHex(checksumSha256(path), sha256)) {
    std::error_code remove_error;
    std::filesystem::remove(path, remove_error);
    error = i18n::tr("update.sha256-failed");
    return false;
  }
  return true;
}

// Moves a verified download into place, keeping the previous image as <image>.old
// for the rollback action.
bool replaceImage(const std::filesystem::path& temp, const std::filesystem::path& localImage, std::string& error) {
  std::error_code filesystem_error;
  std::filesystem::permissions(
      temp,
      std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
          std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
          std::filesystem::perms::others_exec,
      std::filesystem::perm_options::replace, filesystem_error
  );
  const auto backup = std::filesystem::path(localImage.string() + ".old");
  const auto older = std::filesystem::path(localImage.string() + ".old.1");
  std::error_code backup_error;
  // Keep the two most recent versions for rollback.
  std::filesystem::remove(older, backup_error);
  if (std::filesystem::exists(backup, backup_error)) {
    std::filesystem::rename(backup, older, backup_error);
  }
  std::filesystem::rename(localImage, backup, backup_error);
  const bool had_backup = !backup_error && std::filesystem::is_regular_file(backup, backup_error);
  std::filesystem::rename(temp, localImage, filesystem_error);
  if (filesystem_error) {
    // Cache and applications directory can live on different filesystems.
    std::filesystem::copy_file(
        temp, localImage, std::filesystem::copy_options::overwrite_existing, filesystem_error
    );
    std::filesystem::remove(temp, filesystem_error);
    if (filesystem_error) {
      if (had_backup) {
        std::error_code restore_error;
        std::filesystem::rename(backup, localImage, restore_error);
      }
      error = i18n::tr("error.replace-file") + filesystem_error.message();
      return false;
    }
  }
  return true;
}

// Delta update: zsync-rs reuses the local image as a seed and only fetches the
// changed ranges. Missing tool / unsupported server simply falls back to the full
// download in downloadUpdate().
bool deltaUpdate(
    const std::filesystem::path& localImage, const UpdateInfo& info, std::string& error,
    std::function<void(double)> progress, std::atomic<bool>* cancel
) {
  if (info.zsyncUrl.empty()) {
    return false;
  }
  if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
    error = i18n::tr("update.cancelled");
    return false;
  }
  // zsync-rs is the modern implementation; plain zsync (0.6) accepts the same
  // -i/-o arguments.
  gchar* program = g_find_program_in_path("zsync-rs");
  if (program == nullptr) {
    program = g_find_program_in_path("zsync");
  }
  if (program == nullptr) {
    return false;
  }
  std::error_code filesystem_error;
  const auto download_dir = std::filesystem::path(g_get_user_cache_dir()) / "appimage-manager" / "downloads";
  std::filesystem::create_directories(download_dir, filesystem_error);
  const auto temp = download_dir / (localImage.filename().string() + ".delta");
  std::filesystem::remove(temp, filesystem_error);
  if (progress != nullptr) {
    progress(0.0);
  }
  gchar* argv[] = {
      program,
      const_cast<gchar*>("-o"),
      const_cast<gchar*>(temp.c_str()),
      const_cast<gchar*>("-i"),
      const_cast<gchar*>(localImage.c_str()),
      const_cast<gchar*>(info.zsyncUrl.c_str()),
      nullptr,
  };
  gint exit_status = 0;
  gchar* standard_output = nullptr;
  gchar* standard_error = nullptr;
  const gboolean spawned = g_spawn_sync(
      nullptr, argv, nullptr, static_cast<GSpawnFlags>(0), nullptr, nullptr, &standard_output, &standard_error,
      &exit_status, nullptr
  );
  g_free(program);
  g_free(standard_output);
  const std::string delta_error = standard_error != nullptr ? standard_error : "";
  g_free(standard_error);
  const bool succeeded = spawned && g_spawn_check_wait_status(exit_status, nullptr);
  if (!succeeded) {
    std::filesystem::remove(temp, filesystem_error);
    return false;
  }
  if (!sameHex(checksumSha1(temp), info.sha1)) {
    std::filesystem::remove(temp, filesystem_error);
    error = i18n::tr("update.sha1-failed");
    return false;
  }
  if (!replaceImage(temp, localImage, error)) {
    return false;
  }
  if (progress != nullptr) {
    progress(1.0);
  }
  return true;
}

bool downloadUpdate(
    const std::filesystem::path& localImage, const UpdateInfo& info, std::string& error,
    std::function<void(double)> progress, std::atomic<bool>* cancel, bool delta
) {
  error.clear();
  if (delta && cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
    error = i18n::tr("update.cancelled");
    return false;
  }
  if (delta && deltaUpdate(localImage, info, error, progress, cancel)) {
    return true;
  }
  // Delta missing or failed: continue with a full download.
  error.clear();
  // Never stage the download next to the installed AppImage: the apps directory is
  // watched by the UI, and a file appearing there would rebuild the list mid-download.
  std::error_code filesystem_error;
  const auto download_dir =
      std::filesystem::path(g_get_user_cache_dir()) / "appimage-manager" / "downloads";
  std::filesystem::create_directories(download_dir, filesystem_error);
  const auto temp = download_dir / (localImage.filename().string() + ".download");
  std::filesystem::remove(temp, filesystem_error);
  if (!downloadTo(info.url, temp, error, std::move(progress), cancel, {}, info.size)) {
    error = i18n::tr("update.download-failed") + error;
    return false;
  }
  if (!sameHex(checksumSha1(temp), info.sha1)) {
    std::filesystem::remove(temp, filesystem_error);
    error = i18n::tr("update.sha1-failed");
    return false;
  }
  return replaceImage(temp, localImage, error);
}

} // namespace aim
