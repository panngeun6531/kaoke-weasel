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

enum class InputError {
  kNone,
  kEmpty,
  kNotAz,
  kTooLong,
  kControlChar,
  kEdgeSpace,    // leading or trailing U+0020
  kInvalidChar,  // unpaired surrogate, or U+FEFF
  kLeadingHash,  // first character '#': librime reads the row as a comment
};

// ^[a-z]{1,32}$
InputError ValidateShortWord(std::wstring_view code);
// 1-100 UTF-16 units; no char below U+0020, none of U+007F-U+009F,
// U+2028, U+2029; no leading/trailing space; no leading '#' (kLeadingHash);
// no unpaired surrogate; no U+FEFF. Anything accepted here is listed by
// Entries().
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
  // Re-validate both fields; false (no change) if invalid or the encoding
  // fails.
  bool Add(std::wstring_view word, std::wstring_view code);
  // False (no change) unless line expected.line is still an entry whose word
  // AND code equal expected's, and the new values are valid. Keeps the
  // weight field.
  bool Update(const PhraseEntry& expected, std::wstring_view word,
              std::wstring_view code);
  // False (no change) unless the line still matches expected word+code.
  // NOTE: Remove shifts the indices of later lines, so callers must re-read
  // Entries() after every change.
  bool Remove(const PhraseEntry& expected);
  // Full words that already use `code`.
  std::vector<std::wstring> DuplicateCodes(
      std::wstring_view code, std::optional<size_t> except_line) const;
  std::string Serialize() const;

 private:
  std::string bom_;
  std::vector<std::string> lines_;  // raw bytes, each with its terminator
};

}  // namespace kaoke::settings
