#include "app/decoration.h"

#include <cstdint>
#include <string_view>
#include <utility>

#include <cstdio>

#include <wayland-client.h>

#include "xdg-decoration-unstable-v1-client-protocol.h"

namespace {

const wl_registry_listener kRegistryListener = {
    .global = DecorationManager::handleGlobal,
    .global_remove = DecorationManager::handleGlobalRemove,
};

const zxdg_toplevel_decoration_v1_listener kDecorationListener = {
    .configure = DecorationManager::handleConfigure,
};

} // namespace

DecorationManager::~DecorationManager() { destroy(); }

void DecorationManager::bind(wl_display* display) {
  if (m_registry != nullptr) {
    return;
  }
  m_display = display;
  m_registry = wl_display_get_registry(display);
  if (m_registry == nullptr) {
    return;
  }
  wl_registry_add_listener(m_registry, &kRegistryListener, this);
  // Resolve globals now so the decoration exists before the first frame.
  wl_display_roundtrip(display);
  std::fprintf(stderr, "appimage-manager: xdg-decoration %s\n", m_manager != nullptr ? "available" : "unavailable");
}

void DecorationManager::apply(xdg_toplevel* toplevel, Mode mode) {
  if (m_manager == nullptr || toplevel == nullptr) {
    return;
  }
  if (m_decoration != nullptr) {
    zxdg_toplevel_decoration_v1_destroy(m_decoration);
    m_decoration = nullptr;
  }
  m_decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(m_manager, toplevel);
  if (m_decoration == nullptr) {
    return;
  }
  zxdg_toplevel_decoration_v1_add_listener(m_decoration, &kDecorationListener, this);
  switch (mode) {
  case Mode::ServerSide:
    zxdg_toplevel_decoration_v1_set_mode(m_decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    break;
  case Mode::ClientSide:
    zxdg_toplevel_decoration_v1_set_mode(m_decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
    break;
  case Mode::Auto:
    // Leave the compositor's default in place.
    break;
  }
}

void DecorationManager::setMode(Mode mode) {
  if (m_decoration == nullptr) {
    return;
  }
  switch (mode) {
  case Mode::ServerSide:
    zxdg_toplevel_decoration_v1_set_mode(m_decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    break;
  case Mode::ClientSide:
    zxdg_toplevel_decoration_v1_set_mode(m_decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
    break;
  case Mode::Auto:
    break;
  }
}

void DecorationManager::destroy() {
  if (m_decoration != nullptr) {
    zxdg_toplevel_decoration_v1_destroy(m_decoration);
    m_decoration = nullptr;
  }
  if (m_manager != nullptr) {
    zxdg_decoration_manager_v1_destroy(m_manager);
    m_manager = nullptr;
  }
  if (m_registry != nullptr) {
    wl_registry_destroy(m_registry);
    m_registry = nullptr;
  }
  m_display = nullptr;
}

void DecorationManager::handleGlobal(
    void* data, wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t version
) {
  auto* self = static_cast<DecorationManager*>(data);
  if (self->m_manager != nullptr) {
    return;
  }
  if (std::string_view(interface) == zxdg_decoration_manager_v1_interface.name) {
    (void)version;
    self->m_manager = static_cast<zxdg_decoration_manager_v1*>(
        wl_registry_bind(registry, name, &zxdg_decoration_manager_v1_interface, 1)
    );
  }
}

void DecorationManager::handleGlobalRemove(void* /*data*/, wl_registry* /*registry*/, std::uint32_t /*name*/) {}

void DecorationManager::handleConfigure(
    void* data, zxdg_toplevel_decoration_v1* /*decoration*/, std::uint32_t mode
) {
  auto* self = static_cast<DecorationManager*>(data);
  const bool server_side = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
  std::fprintf(stderr, "appimage-manager: decoration mode = %s\n", server_side ? "server" : "client");
  if (server_side == self->m_serverSide) {
    return;
  }
  self->m_serverSide = server_side;
  if (self->m_callback) {
    self->m_callback();
  }
}
