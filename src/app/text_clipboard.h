#pragma once

#include "core/text_clipboard.h"

#include <string>

namespace aim {

// Text clipboard for the UI controls, backed by wl-clipboard (wl-copy/wl-paste),
// which the Nix wrapper puts on PATH. Reads are synchronous but only happen when a
// paste shortcut is used; a missing copy fails quietly, leaving the field unchanged.
class ShellTextClipboard final : public TextClipboard {
public:
  std::optional<std::string> clipboardText() override;
  void setClipboardText(std::string text) override;
};

} // namespace aim
