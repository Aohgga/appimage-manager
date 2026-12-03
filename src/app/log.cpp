#include "app/log.h"

#include <glib.h>
#include <unistd.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace aim::debug {
namespace {

std::mutex g_mutex;
std::ofstream g_file;
std::string g_path;
bool g_enabled = false;

constexpr std::uintmax_t kMaxLogBytes = 2 * 1024 * 1024;

std::string formatNow() {
  timespec now{};
  clock_gettime(CLOCK_REALTIME, &now);
  std::tm local{};
  localtime_r(&now.tv_sec, &local);
  char clock_text[16];
  std::strftime(clock_text, sizeof(clock_text), "%H:%M:%S", &local);
  char millis[16];
  std::snprintf(millis, sizeof(millis), ".%03d", static_cast<int>(now.tv_nsec / 1000000));
  return std::string(clock_text) + millis;
}

void openLocked() {
  if (g_file.is_open()) {
    return;
  }
  g_path = (std::filesystem::path(g_get_user_state_dir()) / "appimage-manager" / "debug.log").string();
  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(g_path).parent_path(), error);
  const auto size = std::filesystem::file_size(g_path, error);
  if (!error && size > kMaxLogBytes) {
    std::filesystem::remove(g_path + ".1", error);
    std::filesystem::rename(g_path, g_path + ".1", error);
  }
  g_file.open(g_path, std::ios::out | std::ios::app);
}

} // namespace

void initialize(bool enabled) {
  std::lock_guard lock(g_mutex);
  const bool forced = std::getenv("APPIMAGE_MANAGER_DEBUG") != nullptr;
  g_enabled = enabled || forced;
  if (!g_enabled) {
    if (g_file.is_open()) {
      g_file.close();
    }
    return;
  }
  openLocked();
  if (g_file.is_open()) {
    g_file << "=== appimage-manager " << formatNow() << " ===\n";
    g_file.flush();
  }
}

std::string logPath() {
  std::lock_guard lock(g_mutex);
  if (g_path.empty()) {
    return (std::filesystem::path(g_get_user_state_dir()) / "appimage-manager" / "debug.log").string();
  }
  return g_path;
}

bool enabled() {
  std::lock_guard lock(g_mutex);
  return g_enabled;
}

void write(const char* format, ...) {
  std::lock_guard lock(g_mutex);
  if (!g_enabled || !g_file.is_open()) {
    return;
  }
  char line[2048];
  va_list args;
  va_start(args, format);
  std::vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  g_file << formatNow() << " [" << getpid() << "] " << line << '\n';
  g_file.flush();
}

} // namespace aim::debug
