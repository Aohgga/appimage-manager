#include "app/notify.h"

#include <gio/gio.h>

namespace aim {

void notify(const std::string& title, const std::string& body) {
  GError* error = nullptr;
  GDBusConnection* connection = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
  if (connection == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    return;
  }
  GVariant* params = g_variant_new(
      "(susssasa{sv}i)", "appimage-manager", 0U, "appimage-manager", title.c_str(), body.c_str(),
      g_variant_new_strv(nullptr, 0), g_variant_new_array(G_VARIANT_TYPE("{sv}"), nullptr, 0), -1
  );
  GVariant* result = g_dbus_connection_call_sync(
      connection, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
      "org.freedesktop.Notifications", "Notify", params, nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr, &error
  );
  if (result != nullptr) {
    g_variant_unref(result);
  }
  if (error != nullptr) {
    g_error_free(error);
  }
  g_object_unref(connection);
}

} // namespace aim
