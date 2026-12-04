#include "app/text_clipboard.h"

#include <glib.h>
#include <unistd.h>

#include <cstddef>
#include <optional>

namespace aim {
namespace {

// Runs `command` and captures stdout. Returns false when the command is missing or
// exits non-zero (no Wayland session, empty clipboard, ...).
bool captureOutput(const char* command, std::string& output) {
  gchar* buffer = nullptr;
  gint status = 0;
  GError* error = nullptr;
  const gboolean spawned = g_spawn_command_line_sync(command, &buffer, nullptr, &status, &error);
  if (error != nullptr) {
    g_error_free(error);
  }
  if (!spawned) {
    return false;
  }
  output.assign(buffer != nullptr ? buffer : "");
  g_free(buffer);
  return g_spawn_check_wait_status(status, nullptr);
}

} // namespace

std::optional<std::string> ShellTextClipboard::clipboardText() {
  std::string text;
  if (!captureOutput("wl-paste --no-newline", text)) {
    return std::nullopt;
  }
  return text;
}

void ShellTextClipboard::setClipboardText(std::string text) {
  gchar* argv[] = { const_cast<gchar*>("wl-copy"), nullptr };
  gint stdin_fd = -1;
  GError* error = nullptr;
  // No G_SPAWN_DO_NOT_REAP_CHILD: glib reaps the child itself, so no zombie is left.
  if (!g_spawn_async_with_pipes(
          nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, &stdin_fd, nullptr, nullptr,
          &error
      )) {
    if (error != nullptr) {
      g_error_free(error);
    }
    return;
  }
  std::size_t written = 0;
  while (written < text.size()) {
    const auto chunk = ::write(stdin_fd, text.data() + written, text.size() - written);
    if (chunk <= 0) {
      break;
    }
    written += static_cast<std::size_t>(chunk);
  }
  ::close(stdin_fd);
}

} // namespace aim
