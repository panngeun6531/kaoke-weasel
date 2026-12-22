// Strict UTF-8 <-> UTF-16 conversion shared by the Kaoke settings core.
#pragma once

#include <string>
#include <string_view>

namespace kaoke::settings {

// False on invalid UTF-8 (or input over INT_MAX bytes). `out` is cleared.
bool DecodeUtf8Strict(std::string_view in, std::wstring* out) noexcept;
// False on an unpaired surrogate or failure. `out` is cleared.
bool EncodeUtf8Strict(std::wstring_view in, std::string* out) noexcept;

}  // namespace kaoke::settings
