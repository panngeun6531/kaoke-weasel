// Select-key patch editor for the user's lao_karaoke.custom.yaml. It is a
// line-based editor, not a YAML library: every byte the settings window does
// not own is kept. The window owns only lines that end with the marker
// "  # kaoke-settings". A file it cannot read exactly is refused (R2) and left
// unchanged. Pure C++17.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace kaoke::settings {

enum class SelectKey { kSpace, kEnter, kBoth };

struct YamlEdit {
  bool refused;
  // The new file. When refused it equals the input (or, only if even copying
  // the input failed, is empty: never write `text` when `refused` is set).
  std::string text;
  // Short English reason, shown in the window. Empty unless refused.
  std::wstring reason;
};

// Sets the select key by editing the managed lines. Never throws.
YamlEdit ApplySelectKey(std::string_view current, SelectKey mode) noexcept;
// The mode the file is in. kSpace when there are no managed lines; nullopt
// when the file is refused or its managed lines match no mode. Never throws.
std::optional<SelectKey> ReadSelectKey(std::string_view current) noexcept;

}  // namespace kaoke::settings
