#pragma once

#include <string>

namespace aim {

// Sends a desktop notification through the session bus; silently does nothing
// when no notification service is available.
void notify(const std::string& title, const std::string& body);

} // namespace aim
