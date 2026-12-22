#include "KaokeUtf8.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <climits>

namespace kaoke::settings {

bool DecodeUtf8Strict(std::string_view in, std::wstring* out) noexcept {
  try {
    out->clear();
    if (in.empty()) return true;
    if (in.size() > static_cast<size_t>(INT_MAX)) return false;
    const int n =
        ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, in.data(),
                              static_cast<int>(in.size()), nullptr, 0);
    if (n <= 0) return false;
    out->resize(static_cast<size_t>(n));
    return ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, in.data(),
                                 static_cast<int>(in.size()), out->data(),
                                 n) == n;
  } catch (...) {
    return false;
  }
}

bool EncodeUtf8Strict(std::wstring_view in, std::string* out) noexcept {
  try {
    out->clear();
    if (in.empty()) return true;
    if (in.size() > static_cast<size_t>(INT_MAX)) return false;
    const int n = ::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                        in.data(), static_cast<int>(in.size()),
                                        nullptr, 0, nullptr, nullptr);
    if (n <= 0) return false;
    out->resize(static_cast<size_t>(n));
    return ::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, in.data(),
                                 static_cast<int>(in.size()), out->data(), n,
                                 nullptr, nullptr) == n;
  } catch (...) {
    return false;
  }
}

}  // namespace kaoke::settings
