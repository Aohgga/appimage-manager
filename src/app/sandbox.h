#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace aim {

// bwrap sandbox settings. The jail makes the system read-only; HOME stays
// writable (the isolation switches control where that HOME lives).
struct SandboxState {
  bool enabled = false;
  bool network = true;
  // Strict mode hides the rest of the real home from the jail.
  bool strict = false;
  // Extra bind mounts: "source:target[:ro]" entries. Empty target means same path.
  std::vector<std::string> maps;
  // Symlinks created inside the hidden dir: "real:path/inside/hidden".
  std::vector<std::string> links;
};

struct SandboxDefaults {
  bool enabled = false;
  bool network = true;
  bool strict = false;
  std::vector<std::string> maps;
  // Symlinks created inside the hidden dir: "real:path/inside/hidden".
  std::vector<std::string> links;
};

// One user-defined bind mount from a "source[:target][:ro|rw]" entry.
struct SandboxBind {
  std::string source;
  std::string target;
  bool readonly = false;
};

// Parses map entries, expanding ~ and $HOME. A relative target — or an omitted
// one — is resolved against the app's hidden dir, so "src:lib:rw" mounts at
// <hidden>/lib and "src:rw" at <hidden>/<src relative to $HOME>. Pure function
// (unit-tested).
std::vector<SandboxBind> parseSandboxMaps(
    const std::vector<std::string>& maps, const std::string& realHome, const std::string& appRoot
);

std::filesystem::path sandboxOverridePath(const std::string& slug);
SandboxState resolveSandbox(const std::string& slug, const SandboxDefaults& defaults);
// Removes the file when the state matches the defaults.
bool saveSandboxOverride(const std::string& slug, const SandboxState& state, const SandboxDefaults& defaults);

} // namespace aim
