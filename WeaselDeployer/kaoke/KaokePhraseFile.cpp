#include "KaokePhraseFile.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <climits>
#include <utility>

namespace kaoke::settings {

namespace {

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

std::string EncodeUtf8(std::wstring_view in) {
  if (in.empty() || in.size() > static_cast<size_t>(INT_MAX)) return {};
  const int n = ::WideCharToMultiByte(CP_UTF8, 0, in.data(),
                                      static_cast<int>(in.size()), nullptr, 0,
                                      nullptr, nullptr);
  if (n <= 0) return {};
  std::string out(static_cast<size_t>(n), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, in.data(), static_cast<int>(in.size()),
                        out.data(), n, nullptr, nullptr);
  return out;
}

// Splits the terminator ("\n", "\r\n" or none) off a raw line.
std::string_view Body(std::string_view raw, std::string_view* term) {
  size_t n = raw.size();
  if (n > 0 && raw[n - 1] == '\n') {
    --n;
    if (n > 0 && raw[n - 1] == '\r') --n;
  }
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
  if (body.front() == '#') return false;
  std::string_view rest = body.substr(t1 + 1);
  const size_t t2 = rest.find('\t');
  std::string_view code_b = rest.substr(0, t2);
  std::string_view suffix =
      t2 == std::string_view::npos ? std::string_view() : rest.substr(t2);
  std::wstring word, code;
  if (!DecodeUtf8(body.substr(0, t1), &word)) return false;
  if (!DecodeUtf8(code_b, &code)) return false;
  while (!code.empty() && code.back() == L' ') code.pop_back();
  if (word.empty() || word.front() == L' ' || word.back() == L' ')
    return false;
  if (ValidateFullWord(word) != InputError::kNone) return false;
  if (ValidateShortWord(code) != InputError::kNone) return false;
  f->word = std::move(word);
  f->code = std::move(code);
  f->suffix.assign(suffix);
  f->term.assign(term);
  return true;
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
  for (wchar_t c : word) {
    if (c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == 0x2028 || c == 0x2029)
      return InputError::kControlChar;
  }
  if (word.size() > 100) return InputError::kTooLong;
  return InputError::kNone;
}

std::optional<PhraseFile> PhraseFile::Parse(std::string_view bytes) noexcept {
  try {
    std::wstring tmp;
    if (!DecodeUtf8(bytes, &tmp)) return std::nullopt;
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

void PhraseFile::Add(std::wstring_view word, std::wstring_view code) {
  std::string nl = "\n";
  for (const auto& l : lines_) {
    std::string_view term;
    Body(l, &term);
    if (!term.empty()) {
      if (term == "\r\n") nl = "\r\n";
      break;
    }
  }
  if (!lines_.empty()) {
    std::string_view term;
    Body(lines_.back(), &term);
    if (term.empty()) lines_.back() += nl;
  }
  lines_.push_back(EncodeUtf8(word) + "\t" + EncodeUtf8(code) + nl);
}

void PhraseFile::Update(size_t line, std::wstring_view word,
                        std::wstring_view code) {
  Fields f;
  if (line >= lines_.size() || !ParseEntry(lines_[line], &f)) return;
  lines_[line] = EncodeUtf8(word) + "\t" + EncodeUtf8(code) + f.suffix + f.term;
}

void PhraseFile::Remove(size_t line) {
  Fields f;
  if (line >= lines_.size() || !ParseEntry(lines_[line], &f)) return;
  lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(line));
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
