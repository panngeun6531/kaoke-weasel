#include "KaokeSuggest.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <climits>
#include <fstream>
#include <cstdint>
#include <iterator>
#include <system_error>

namespace kaoke::settings {

namespace {

// Strict UTF-8 decode. Returns false on invalid input.
bool DecodeUtf8(std::string_view in, std::wstring* out) {
  out->clear();
  if (in.empty()) return true;
  if (in.size() > static_cast<size_t>(INT_MAX)) return false;
  const int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, in.data(),
                                      static_cast<int>(in.size()), nullptr, 0);
  if (n <= 0) return false;
  out->resize(static_cast<size_t>(n));
  return ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, in.data(),
                               static_cast<int>(in.size()), out->data(),
                               n) == n;
}

// Weight column: digits only (optional leading '-'); anything else is 0.
long long ParseWeight(std::wstring_view s) {
  while (!s.empty() && (s.front() == L' ' || s.front() == L'\r')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == L' ' || s.back() == L'\r')) s.remove_suffix(1);
  if (s.empty()) return 0;
  bool neg = false;
  if (s.front() == L'-') {
    neg = true;
    s.remove_prefix(1);
  }
  if (s.empty() || s.size() > 18) return 0;
  long long v = 0;
  for (wchar_t c : s) {
    if (c < L'0' || c > L'9') return 0;
    v = v * 10 + (c - L'0');
  }
  return neg ? -v : v;
}

std::wstring StripSpaces(std::wstring_view s) {
  std::wstring r;
  for (wchar_t c : s)
    if (c != L' ') r.push_back(c);
  return r;
}

// "sa bai di" -> "sbd". False if the code holds anything but a-z and spaces,
// or has no syllable.
bool Initials(const std::wstring& code, std::wstring* out) {
  out->clear();
  bool start = true;
  for (wchar_t c : code) {
    if (c == L' ') {
      start = true;
      continue;
    }
    if (c < L'a' || c > L'z') return false;
    if (start) out->push_back(c);
    start = false;
  }
  return !out->empty();
}

void AddUnique(std::vector<std::wstring>* v, const std::wstring& s) {
  if (std::find(v->begin(), v->end(), s) == v->end()) v->push_back(s);
}

}  // namespace

Dictionary Dictionary::FromUtf8(std::string_view text) {
  return TryFromUtf8(text).value_or(Dictionary());
}

std::optional<Dictionary> Dictionary::TryFromUtf8(
    std::string_view text) noexcept {
  try {
    return Parse(text);
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<Dictionary> Dictionary::Parse(std::string_view text) {
  Dictionary d;
  std::wstring w;
  if (!DecodeUtf8(text, &w)) return std::nullopt;
  std::wstring_view all(w);
  if (!all.empty() && all.front() == 0xFEFF) all.remove_prefix(1);

  // The rows follow a line "...". Without one, every line is tried as a row.
  bool in_header = false;
  for (size_t p = 0; p < all.size();) {
    size_t eol = all.find(L'\n', p);
    std::wstring_view line = all.substr(
        p, eol == std::wstring_view::npos ? std::wstring_view::npos : eol - p);
    if (!line.empty() && line.back() == L'\r') line.remove_suffix(1);
    if (line == L"...") {
      in_header = true;
      break;
    }
    if (eol == std::wstring_view::npos) break;
    p = eol + 1;
  }

  size_t pos = 0;
  while (pos <= all.size()) {
    size_t eol = all.find(L'\n', pos);
    std::wstring_view line =
        all.substr(pos, eol == std::wstring_view::npos ? eol : eol - pos);
    pos = (eol == std::wstring_view::npos) ? all.size() + 1 : eol + 1;
    if (!line.empty() && line.back() == L'\r') line.remove_suffix(1);

    if (in_header) {
      if (line == L"...") in_header = false;
      continue;
    }
    if (line.empty() || line.front() == L'#') continue;

    const size_t t1 = line.find(L'\t');
    if (t1 == std::wstring_view::npos) continue;
    std::wstring_view word = line.substr(0, t1);
    std::wstring_view rest = line.substr(t1 + 1);
    const size_t t2 = rest.find(L'\t');
    std::wstring_view code = rest.substr(0, t2);
    long long weight =
        (t2 == std::wstring_view::npos) ? 0 : ParseWeight(rest.substr(t2 + 1));
    if (word.empty() || code.empty()) continue;

    d.words_[std::wstring(word)].push_back(Reading{std::wstring(code), weight});
    d.joined_codes_.insert(StripSpaces(code));
    d.max_word_length_ = (std::max)(d.max_word_length_, word.size());
  }

  for (auto& kv : d.words_) {
    std::stable_sort(kv.second.begin(), kv.second.end(),
                     [](const Reading& a, const Reading& b) {
                       return a.weight > b.weight;
                     });
  }
  return d;
}

std::optional<Dictionary> Dictionary::Load(
    const std::filesystem::path& path) noexcept {
  try {
    constexpr std::uintmax_t kMaxBytes = 64ull * 1024 * 1024;
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > kMaxBytes) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string bytes((std::istreambuf_iterator<char>(in)),
                      std::istreambuf_iterator<char>());
    if (in.bad()) return std::nullopt;
    return TryFromUtf8(bytes);
  } catch (...) {
    return std::nullopt;
  }
}

const std::vector<Reading>* Dictionary::Find(std::wstring_view word) const {
  auto it = words_.find(std::wstring(word));
  return it == words_.end() ? nullptr : &it->second;
}

bool Dictionary::HasJoinedCode(std::wstring_view code) const {
  return joined_codes_.count(std::wstring(code)) != 0;
}

static std::vector<std::wstring> SuggestImpl(const Dictionary& dict,
                                             std::wstring_view full_word,
                                             size_t max);

std::vector<std::wstring> SuggestShortWords(const Dictionary& dict,
                                            std::wstring_view full_word,
                                            size_t max) noexcept {
  try {
    return SuggestImpl(dict, full_word, max);
  } catch (...) {
    return {};
  }
}

static std::vector<std::wstring> SuggestImpl(const Dictionary& dict,
                                             std::wstring_view full_word,
                                             size_t max) {
  if (full_word.size() > 100 || max == 0) return {};
  // Longest-match split. Spaces and zero-width spaces only separate.
  std::vector<std::vector<std::wstring>> parts;  // distinct initials per part
  size_t i = 0;
  while (i < full_word.size()) {
    const wchar_t c = full_word[i];
    if (c == L' ' || c == 0x200B) {
      ++i;
      continue;
    }
    const std::vector<Reading>* found = nullptr;
    size_t len = (std::min)(dict.MaxWordLength(), full_word.size() - i);
    for (; len >= 1; --len) {
      found = dict.Find(full_word.substr(i, len));
      if (found) break;
    }
    if (!found) return {};

    std::vector<std::wstring> initials;
    for (const Reading& r : *found) {
      std::wstring s;
      if (Initials(r.code, &s)) AddUnique(&initials, s);
    }
    if (initials.empty()) return {};
    parts.push_back(std::move(initials));
    i += len;
  }
  if (parts.empty()) return {};

  std::vector<std::wstring> result;
  std::wstring primary;
  for (const auto& p : parts) primary += p[0];
  AddUnique(&result, primary);

  for (size_t k = 0; k < parts.size() && result.size() < max; ++k) {
    for (size_t a = 1; a < parts[k].size() && result.size() < max; ++a) {
      std::wstring s;
      for (size_t j = 0; j < parts.size(); ++j)
        s += (j == k) ? parts[k][a] : parts[j][0];
      AddUnique(&result, s);
    }
  }
  if (result.size() > max) result.resize(max);
  return result;
}

}  // namespace kaoke::settings
