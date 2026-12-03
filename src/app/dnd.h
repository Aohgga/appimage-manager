#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <vector>

struct wl_data_device;
struct wl_data_device_manager;
struct wl_data_offer;
struct wl_registry;
struct wl_surface;

class WaylandConnection;

namespace aim {

// Accepts file drops (text/uri-list) on one surface. Wayland hands the drop as a pipe;
// the client reads it at drop time. All work happens on the UI thread.
class DropReceiver {
public:
  using DropCallback = std::function<void(const std::vector<std::filesystem::path>&)>;
  using VoidCallback = std::function<void()>;

  explicit DropReceiver(WaylandConnection& connection);
  ~DropReceiver();
  DropReceiver(const DropReceiver&) = delete;
  DropReceiver& operator=(const DropReceiver&) = delete;

  void setTargetSurface(wl_surface* surface) { m_target = surface; }
  void setOnDrop(DropCallback callback) { m_onDrop = std::move(callback); }
  // Called after a drop or a cancelled drag, to restore the pointer cursor.
  void setOnDragEnd(VoidCallback callback) { m_onDragEnd = std::move(callback); }

  // Wayland listener entry points; public because the C listener struct cannot use
  // private members.
  static void handleGlobal(
      void* data, wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t version
  );
  static void handleGlobalRemove(void* data, wl_registry* registry, std::uint32_t name);
  static void handleOffer(void* data, wl_data_device* device, wl_data_offer* offer);
  static void handleEnter(
      void* data, wl_data_device* device, std::uint32_t serial, wl_surface* surface, std::int32_t x, std::int32_t y,
      wl_data_offer* offer
  );
  static void handleLeave(void* data, wl_data_device* device);
  static void handleMotion(void* data, wl_data_device* device, std::uint32_t time, std::int32_t x, std::int32_t y);
  static void handleDrop(void* data, wl_data_device* device);
  static void handleSelection(void* data, wl_data_device* device, wl_data_offer* offer);

private:
  void destroyOffer();
  void deliverDrop();

  WaylandConnection& m_connection;
  wl_registry* m_registry = nullptr;
  wl_data_device_manager* m_manager = nullptr;
  wl_data_device* m_device = nullptr;
  wl_data_offer* m_offer = nullptr;
  wl_surface* m_target = nullptr;
  std::uint32_t m_enterSerial = 0;
  DropCallback m_onDrop;
  VoidCallback m_onDragEnd;
};

} // namespace aim
