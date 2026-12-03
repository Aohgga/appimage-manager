#include "app/dnd.h"

#include "app/log.h"
#include "wayland/wayland_connection.h"

#include <glib.h>
#include <wayland-client.h>

#include <algorithm>
#include <cerrno>
#include <poll.h>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace aim {
namespace {

const wl_registry_listener kRegistryListener = {
    .global = DropReceiver::handleGlobal,
    .global_remove = DropReceiver::handleGlobalRemove,
};

const wl_data_device_listener kDeviceListener = {
    .data_offer = DropReceiver::handleOffer,
    .enter = DropReceiver::handleEnter,
    .leave = DropReceiver::handleLeave,
    .motion = DropReceiver::handleMotion,
    .drop = DropReceiver::handleDrop,
    .selection = DropReceiver::handleSelection,
};

} // namespace

DropReceiver::DropReceiver(WaylandConnection& connection) : m_connection(connection) {
  m_registry = wl_display_get_registry(connection.display());
  if (m_registry == nullptr) {
    return;
  }
  wl_registry_add_listener(m_registry, &kRegistryListener, this);
  // Resolve the manager before asking for the device.
  wl_display_roundtrip(connection.display());
  if (m_manager == nullptr || connection.seat() == nullptr) {
    return;
  }
  m_device = wl_data_device_manager_get_data_device(m_manager, connection.seat());
  if (m_device != nullptr) {
    wl_data_device_add_listener(m_device, &kDeviceListener, this);
  }
  AIM_LOG("dnd: manager=%p device=%p", static_cast<void*>(m_manager), static_cast<void*>(m_device));
}

DropReceiver::~DropReceiver() {
  destroyOffer();
  if (m_device != nullptr) {
    wl_data_device_destroy(m_device);
    m_device = nullptr;
  }
  if (m_manager != nullptr) {
    wl_data_device_manager_destroy(m_manager);
    m_manager = nullptr;
  }
  if (m_registry != nullptr) {
    wl_registry_destroy(m_registry);
    m_registry = nullptr;
  }
}

void DropReceiver::handleGlobal(
    void* data, wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t version
) {
  auto* self = static_cast<DropReceiver*>(data);
  if (self->m_manager != nullptr) {
    return;
  }
  if (std::string_view(interface) == wl_data_device_manager_interface.name) {
    self->m_manager = static_cast<wl_data_device_manager*>(
        wl_registry_bind(registry, name, &wl_data_device_manager_interface, std::min(version, 3U))
    );
  }
}

void DropReceiver::handleGlobalRemove(void* /*data*/, wl_registry* /*registry*/, std::uint32_t /*name*/) {}

void DropReceiver::handleOffer(void* data, wl_data_device* /*device*/, wl_data_offer* offer) {
  auto* self = static_cast<DropReceiver*>(data);
  // Keep it: the enter event hands the same object back.
  self->destroyOffer();
  self->m_offer = offer;
  AIM_LOG("dnd: offer=%p", static_cast<void*>(offer));
}

void DropReceiver::handleEnter(
    void* data, wl_data_device* /*device*/, std::uint32_t serial, wl_surface* surface, std::int32_t /*x*/,
    std::int32_t /*y*/, wl_data_offer* offer
) {
  auto* self = static_cast<DropReceiver*>(data);
  AIM_LOG(
      "dnd: enter surface=%p target=%p offer=%p", static_cast<void*>(surface), static_cast<void*>(self->m_target),
      static_cast<void*>(offer)
  );
  if (self->m_target == nullptr || surface != self->m_target || offer == nullptr) {
    return;
  }
  if (self->m_offer != offer) {
    self->destroyOffer();
    self->m_offer = offer;
  }
  self->m_enterSerial = serial;
  // Accepting the type is what makes the source send drop.
  wl_data_offer_accept(offer, serial, "text/uri-list");
  // set_actions exists from version 3 of the offer; calling it on an older one is a
  // protocol error that drops the connection.
  if (wl_proxy_get_version(reinterpret_cast<wl_proxy*>(offer)) >= 3) {
    wl_data_offer_set_actions(
        offer, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY
    );
  }
}

void DropReceiver::handleLeave(void* data, wl_data_device* /*device*/) {
  auto* self = static_cast<DropReceiver*>(data);
  self->destroyOffer();
  if (self->m_onDragEnd) {
    self->m_onDragEnd();
  }
}

void DropReceiver::handleMotion(
    void* /*data*/, wl_data_device* /*device*/, std::uint32_t /*time*/, std::int32_t /*x*/, std::int32_t /*y*/
) {}

void DropReceiver::handleDrop(void* data, wl_data_device* /*device*/) {
  static_cast<DropReceiver*>(data)->deliverDrop();
}

void DropReceiver::handleSelection(void* /*data*/, wl_data_device* /*device*/, wl_data_offer* /*offer*/) {}

void DropReceiver::destroyOffer() {
  if (m_offer != nullptr) {
    wl_data_offer_destroy(m_offer);
    m_offer = nullptr;
  }
  m_enterSerial = 0;
}

void DropReceiver::deliverDrop() {
  if (m_offer == nullptr) {
    return;
  }
  int fds[2] = {-1, -1};
  if (pipe(fds) != 0) {
    destroyOffer();
    if (m_onDragEnd) {
      m_onDragEnd();
    }
    return;
  }
  wl_data_offer_receive(m_offer, "text/uri-list", fds[1]);
  close(fds[1]);
  // The receive request has to reach the compositor before the source can attach its
  // write end; without the flush the read below sees EOF immediately.
  if (wl_display_flush(m_connection.display()) < 0 && errno != EAGAIN) {
    close(fds[0]);
    destroyOffer();
    if (m_onDragEnd) {
      m_onDragEnd();
    }
    return;
  }

  std::string payload;
  // Bounded wait, and a short one: this runs on the UI thread. The source writes its
  // end as soon as the receive request lands, so a healthy transfer finishes in a few
  // milliseconds; the loop only exists so a slow source cannot hang the window.
  for (int round = 0; round < 100; ++round) {
    // The request may still sit in the client buffer; flush while waiting for the source.
    if (wl_display_flush(m_connection.display()) < 0 && errno != EAGAIN && errno != EINTR) {
      break;
    }
    pollfd descriptor{.fd = fds[0], .events = POLLIN, .revents = 0};
    const int ready = poll(&descriptor, 1, 5);
    if (ready > 0 && (descriptor.revents & POLLIN) != 0) {
      char buffer[4096];
      const ssize_t count = read(fds[0], buffer, sizeof(buffer));
      if (count > 0) {
        payload.append(buffer, static_cast<std::size_t>(count));
        continue;
      }
      if (count == 0) {
        break;
      }
      if (errno != EINTR) {
        break;
      }
      continue;
    }
    if (ready > 0 && (descriptor.revents & (POLLHUP | POLLERR)) != 0) {
      // No writer yet: the source attaches its end asynchronously. Wait for it
      // instead of treating the pipe as empty.
      usleep(2 * 1000);
      continue;
    }
    if (ready < 0 && errno != EINTR) {
      break;
    }
  }
  close(fds[0]);
  destroyOffer();

  std::vector<std::filesystem::path> paths;
  std::size_t start = 0;
  while (start < payload.size()) {
    auto end = payload.find_first_of("\r\n", start);
    if (end == std::string::npos) {
      end = payload.size();
    }
    const std::string line = payload.substr(start, end - start);
    start = end + 1;
    if (line.empty() || line.front() == '#') {
      continue;
    }
    gchar* path = g_filename_from_uri(line.c_str(), nullptr, nullptr);
    if (path != nullptr) {
      paths.emplace_back(path);
      g_free(path);
    }
  }
  if (!paths.empty() && m_onDrop) {
    AIM_LOG("dnd: drop payload=%zu bytes paths=%zu", payload.size(), paths.size());
    m_onDrop(paths);
  } else {
    AIM_LOG("dnd: drop payload=%zu bytes, no usable paths", payload.size());
  }
  if (m_onDragEnd) {
    m_onDragEnd();
  }
}

} // namespace aim
