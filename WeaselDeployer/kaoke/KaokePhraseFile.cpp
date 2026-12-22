#include "KaokePhraseFile.h"

#include "KaokeUtf8.h"

#include <utility>

namespace kaoke::settings {

namespace {

// Splits the terminator ("\n", "\r\n" or none) off a raw line.
std::string_view Body(std::string_view raw, std::string_view* term) {
  size_t n = raw.size();
  if (n > 0 && raw[n - 1] == '\n') --n;
  // A "\r" before the "\n", or a bare "\r" ending an unterminated last line,
  // is part of the terminator, never of the code.
  if (n > 0 && raw[n - 1] == '\r') --n;
  *term = raw.substr(n);
  return raw.substr(0, n);
}

struct Fields {
  std::wstring word;
  std::wstring code;   // trailing spaces trimmed
  std::string suffix;  // raw bytes from the 2nd tab on (weight), may be ""
  std::string term;
};

// Is this raw line an entry? Fills `f` when so.
bool ParseEntry(std::string_view raw, Fields* f) {
  std::string_view term;
  std::string_view body = Body(raw, &term);
  const size_t t1 = body.find('\t');
  if (t1 == std::string_view::npos || t1 == 0) return false;
  std::string_view rest = body.substr(t1 + 1);
  const size_t t2 = rest.find('\t');
  std::string_view code_b = rest.substr(0, t2);
  std::string_view suffix =
      t2 == std::string_view::npos ? std::string_view() : rest.substr(t2);
  std::wstring word, code;
  if (!DecodeUtf8Strict(body.substr(0, t1), &word)) return false;
  if (!DecodeUtf8Strict(code_b, &code)) return false;
  while (!code.empty() && code.back() == L' ') code.pop_back();
  if (ValidateFullWord(word) != InputError::kNone) return false;
  if (ValidateShortWord(code) != InputError::kNone) return false;
  f->word = std::move(word);
  f->code = std::move(code);
  f->suffix.assign(suffix);
  f->term.assign(term);
  return true;
}

bool Matches(const std::vector<std::string>& lines, const PhraseEntry& e,
             Fields* f) {
  return e.line < lines.size() && ParseEntry(lines[e.line], f) &&
         f->word == e.word && f->code == e.code;
}

}  // namespace

InputError ValidateShortWord(std::wstring_view code) {
  if (code.empty()) return InputError::kEmpty;
  if (code.size() > 32) return InputError::kTooLong;
  for (wchar_t c : code)
    if (c < L'a' || c > L'z') return InputError::kNotAz;
  return InputError::kNone;
}

InputError ValidateFullWord(std::wstring_view word) {
  if (word.empty()) return InputError::kEmpty;
  for (size_t i = 0; i < word.size(); ++i) {
    const wchar_t c = word[i];
    if (c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == 0x2028 || c == 0x2029)
      return InputError::kControlChar;
    if (c == 0xFEFF) return InputError::kInvalidChar;
    if (c >= 0xD800 && c <= 0xDBFF) {
      if (i + 1 < word.size() && word[i + 1] >= 0xDC00 && word[i + 1] <= 0xDFFF)
        ++i;
      else
        return InputError::kInvalidChar;
    } else if (c >= 0xDC00 && c <= 0xDFFF) {
      return InputError::kInvalidChar;
    }
  }
  if (word.front() == L'#') return InputError::kInvalidChar;
  if (word.front() == L' ' || word.back() == L' ')
    return InputError::kEdgeSpace;
  if (word.size() > 100) return InputError::kTooLong;
  return InputError::kNone;
}

std::optional<PhraseFile> PhraseFile::Parse(std::string_view bytes) noexcept {
  try {
    // The whole-file decode is for validation only; lines stay raw bytes.
    std::wstring tmp;
    if (!DecodeUtf8Strict(bytes, &tmp)) return std::nullopt;
    PhraseFile f;
    if (bytes.substr(0, 3) == "\xEF\xBB\xBF") {
      f.bom_ = "\xEF\xBB\xBF";
      bytes.remove_prefix(3);
    }
    while (!bytes.empty()) {
      const size_t nl = bytes.find('\n');
      const size_t len = nl == std::string_view::npos ? bytes.size() : nl + 1;
      f.lines_.emplace_back(bytes.substr(0, len));
      bytes.remove_prefix(len);
    }
    return f;
  } catch (...) {
    return std::nullopt;
  }
}

std::vector<PhraseEntry> PhraseFile::Entries() const {
  std::vector<PhraseEntry> out;
  Fields f;
  for (size_t i = 0; i < lines_.size(); ++i)
    if (ParseEntry(lines_[i], &f)) out.push_back({i, f.word, f.code});
  return out;
}

bool PhraseFile::Add(std::wstring_view word, std::wstring_view code) {
  if (ValidateFullWord(word) != InputError::kNone ||
      ValidateShortWord(code) != InputError::kNone)
    return false;
  std::string w, k;
  if (!EncodeUtf8Strict(word, &w) || !EncodeUtf8Strict(code, &k)) return false;
  std::string nl = "\n";
  for (const auto& l : lines_) {
    std::string_view term;
    Body(l, &term);
    if (!term.empty() && term.back() == '\n') {
      if (term == "\r\n") nl = "\r\n";
      break;
    }
  }
  if (!lines_.empty()) {
    std::string_view term;
    Body(lines_.back(), &term);
    if (term.empty()) {
      lines_.back() += nl;
    } else if (term == "\r") {  // bare CR at the end: complete it
      lines_.back() += '\n';
    }
  }
  lines_.push_back(w + "\t" + k + nl);
  return true;
}

bool PhraseFile::Update(const PhraseEntry& expected, std::wstring_view word,
                        std::wstring_view code) {
  if (ValidateFullWord(word) != InputError::kNone ||
      ValidateShortWord(code) != InputError::kNone)
    return false;
  Fields f;
  if (!Matches(lines_, expected, &f)) return false;
  std::string w, k;
  if (!EncodeUtf8Strict(word, &w) || !EncodeUtf8Strict(code, &k)) return false;
  lines_[expected.line] = w + "\t" + k + f.suffix + f.term;
  return true;
}

bool PhraseFile::Remove(const PhraseEntry& expected) {
  Fields f;
  if (!Matches(lines_, expected, &f)) return false;
  lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(expected.line));
  return true;
}

std::vector<std::wstring> PhraseFile::DuplicateCodes(
    std::wstring_view code, std::optional<size_t> except_line) const {
  std::vector<std::wstring> out;
  for (const auto& e : Entries()) {
    if (e.code == code && !(except_line && *except_line == e.line))
      out.push_back(e.word);
  }
  return out;
}

std::string PhraseFile::Serialize() const {
  std::string s = bom_;
  for (const auto& l : lines_) s += l;
  return s;
}

}  // namespace kaoke::settings
