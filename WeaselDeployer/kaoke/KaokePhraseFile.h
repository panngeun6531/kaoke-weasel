// Model of the user's Kaoke phrase file (lao_karaoke_custom_phrase.txt) and
// the input validation for the settings window. Pure C++17 plus <windows.h>
// (UTF-8 conversion, in the .cpp). Lines that are not entries are kept
// byte-for-byte. Line indices are 0-based.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kaoke::settings {

enum class InputError { kNone, kEmpty, kNotAz, kTooLong, kControlChar };

// ^[a-z]{1,32}$
InputError ValidateShortWord(std::wstring_view code);
// 1-100 UTF-16 units; no char below U+0020, none of U+007F-U+009F,
// U+2028, U+2029.
InputError ValidateFullWord(std::wstring_view word);

struct PhraseEntry {
  size_t line;
  std::wstring word;
  std::wstring code;
};

class PhraseFile {
 public:
  // nullopt on invalid UTF-8 (R2). Never throws.
  static std::optional<PhraseFile> Parse(std::string_view bytes) noexcept;
  // Rows "word<TAB>code[<TAB>weight]" with a valid word and a valid code,
  // in file order.
  std::vector<PhraseEntry> Entries() const;
  // The caller validates first; these do not re-validate.
  void Add(std::wstring_view word, std::wstring_view code);
  // Keeps the weight field of that line. Does nothing if `line` is not an
  // entry.
  void Update(size_t line, std::wstring_view word, std::wstring_view code);
  // Does nothing if `line` is not an entry.
  void Remove(size_t line);
  // Full words that already use `code`.
  std::vector<std::wstring> DuplicateCodes(
      std::wstring_view code, std::optional<size_t> except_line) const;
  std::string Serialize() const;

 private:
  std::string bom_;
  std::vector<std::string> lines_;  // raw bytes, each with its terminator
};

}  // namespace kaoke::settings
