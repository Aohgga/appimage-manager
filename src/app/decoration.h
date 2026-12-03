#pragma once

#include <cstdint>
#include <functional>

struct wl_display;
struct wl_registry;
struct xdg_toplevel;
struct zxdg_decoration_manager_v1;
struct zxdg_toplevel_decoration_v1;

// xdg-decoration support: lets the compositor draw the window frame (server-side)
// or leaves it to the app (client-side, the drawn strip).
class DecorationManager {
public:
  enum class Mode { Auto, ServerSide, ClientSide };

  DecorationManager() = default;
  DecorationManager(const DecorationManager&) = delete;
  DecorationManager& operator=(const DecorationManager&) = delete;
  ~DecorationManager();

  void bind(wl_display* display);
  // Creates (or recreates) the decoration for a toplevel and requests a mode.
  // Auto leaves the compositor's default in place.
  void apply(xdg_toplevel* toplevel, Mode mode);
  // Switches the mode on the existing decoration; recreating the object after the
  // surface has a buffer is a protocol error.
  void setMode(Mode mode);
  void destroy();

  bool available() const noexcept { return m_manager != nullptr; }
  // True once the compositor confirmed it draws the decorations itself.
  bool serverSide() const noexcept { return m_serverSide; }

  void setModeChangedCallback(std::function<void()> callback) { m_callback = std::move(callback); }

  // Public only so the file-scope wayland listener tables can name them.
  static void handleGlobal(void* data, wl_registry* registry, std::uint32_t name, const char* interface,
                           std::uint32_t version);
  static void handleGlobalRemove(void* data, wl_registry* registry, std::uint32_t name);
  static void handleConfigure(void* data, zxdg_toplevel_decoration_v1* decoration, std::uint32_t mode);

private:
  wl_display* m_display = nullptr;
  wl_registry* m_registry = nullptr;
  zxdg_decoration_manager_v1* m_manager = nullptr;
  zxdg_toplevel_decoration_v1* m_decoration = nullptr;
  bool m_serverSide = false;
  std::function<void()> m_callback;
};
