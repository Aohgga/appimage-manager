#pragma once

#include <optional>
#include <string>

namespace aim {

int runApplication(
    const std::optional<std::string>& appimagePath, bool settingsOnly = false,
    const std::optional<std::string>& detailsSlug = std::nullopt
);

} // namespace aim
