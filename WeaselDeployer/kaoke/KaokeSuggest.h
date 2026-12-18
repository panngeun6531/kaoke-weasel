// Short-word suggestion for the Kaoke settings window.
// Pure C++17: no ATL/WTL, no librime. Only <windows.h> is used, for the
// UTF-8 decoding in the .cpp file.
#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kaoke::settings {

struct Reading {
  std::wstring code;  // as in the dictionary: L"sa bai di"
  long long weight;
};

class Dictionary {
 public:
  // Rows after the "..." line; '#' lines are skipped.
  // Row format: word<TAB>code[<TAB>weight] (no weight = 0).
  // Invalid UTF-8 gives an empty dictionary.
  static Dictionary FromUtf8(std::string_view text);
  // Like FromUtf8, but nullopt for invalid UTF-8 (a corrupt file).
  static std::optional<Dictionary> TryFromUtf8(std::string_view text) noexcept;
  // nullopt if the file cannot be read, is over 64 MiB, or is not valid
  // UTF-8. Never throws.
  static std::optional<Dictionary> Load(
      const std::filesystem::path& path) noexcept;

  // Readings by weight, highest first; file order on ties. nullptr if absent.
  const std::vector<Reading>* Find(std::wstring_view word) const;
  // True if some code, with its spaces removed, equals `code`.
  bool HasJoinedCode(std::wstring_view code) const;
  size_t MaxWordLength() const { return max_word_length_; }

 private:
  static std::optional<Dictionary> Parse(std::string_view text);
  std::unordered_map<std::wstring, std::vector<Reading>> words_;
  std::unordered_set<std::wstring> joined_codes_;
  size_t max_word_length_ = 0;
};

// Short spellings (first letter of every syllable) for a full Lao text.
// The first entry is the primary suggestion. Empty if any part is unknown,
// or if the text is over 100 UTF-16 units. Never throws.
std::vector<std::wstring> SuggestShortWords(const Dictionary& dict,
                                            std::wstring_view full_word,
                                            size_t max = 5) noexcept;

}  // namespace kaoke::settings
