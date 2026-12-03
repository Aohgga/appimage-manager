#pragma once

#include <filesystem>
#include <string>

namespace aim {

// bwrap sandbox settings. The jail makes the system read-only; HOME stays
// writable (the isolation switches control where that HOME lives).
struct SandboxState {
  bool enabled = false;
  bool network = true;
  // Strict mode hides the rest of the real home from the jail.
  bool strict = false;
};

struct SandboxDefaults {
  bool enabled = false;
  bool network = true;
  bool strict = false;
};

std::filesystem::path sandboxOverridePath(const std::string& slug);
SandboxState resolveSandbox(const std::string& slug, const SandboxDefaults& defaults);
// Removes the file when the state matches the defaults.
bool saveSandboxOverride(const std::string& slug, const SandboxState& state, const SandboxDefaults& defaults);

} // namespace aim
