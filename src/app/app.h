#pragma once

#include <optional>
#include <string>

namespace aim {

int runApplication(const std::optional<std::string>& appimagePath, bool settingsOnly = false);

} // namespace aim
