#include "KaokeSelectKey.h"

#include "KaokeUtf8.h"

#include <cstddef>
#include <utility>
#include <vector>

namespace kaoke::settings {

namespace {

constexpr size_t npos = std::string_view::npos;

constexpr std::string_view kBom = "\xEF\xBB\xBF";
constexpr std::string_view kMarker = "  # kaoke-settings";
constexpr std::string_view kMarkerText = "# kaoke-settings";
constexpr std::string_view kProcKey = "engine/processors/@before 1";
constexpr std::string_view kBindKey = "key_binder/bindings/+";

// The managed lines of the Task 1 goldens (tests/settings/*.custom.yaml),
// without their indentation. Each mode binds Return and numpad Enter
// (KP_Enter). kBindKeyLine is the key line the editor writes when the block
// does not exist; it carries no marker.
constexpr std::string_view kProcLine =
    "\"engine/processors/@before 1\": lua_processor@*kaoke_space"
    "  # kaoke-settings";
constexpr std::string_view kEnterEntry =
    "- { when: has_menu, accept: Return, send: Shift+space }"
    "  # kaoke-settings";
constexpr std::string_view kEnterKpEntry =
    "- { when: has_menu, accept: KP_Enter, send: Shift+space }"
    "  # kaoke-settings";
constexpr std::string_view kBothEntry =
    "- { when: has_menu, accept: Return, send: space }  # kaoke-settings";
constexpr std::string_view kBothKpEntry =
    "- { when: has_menu, accept: KP_Enter, send: space }  # kaoke-settings";
constexpr std::string_view kBindKeyLine = "\"key_binder/bindings/+\":";

// librime keys that pull in or merge other content: the editor cannot see
// what they add, so a file using them at the top level or in patch is refused.
constexpr std::string_view kMergeKeys[] = {"__include", "__patch", "__append",
                                           "__merge", "<<"};

constexpr const wchar_t* kInternal = L"internal error; the file was not changed";
constexpr const wchar_t* kMisplaced =
    L"a kaoke-settings line is in an unexpected place";
constexpr const wchar_t* kChanged = L"a kaoke-settings line was changed by hand";
constexpr const wchar_t* kNotKeys = L"patch is not a list of keys";
constexpr const wchar_t* kTopNotKeys =
    L"the top level of the file is not a list of keys";
constexpr const wchar_t* kBindNotList = L"key_binder/bindings/+ is not a list";

enum class Kind {
  kBlank,     // only spaces
  kComment,   // first non-space character is '#'
  kDocStart,  // "---" as the first content line
  kContent,
  kScalar,    // inside a block scalar ("|" or ">"): opaque text
};

struct Line {
  std::string_view body;  // without the terminator
  std::string_view term;  // "\n", "\r\n" or "" (last line only)
  size_t indent = 0;
  Kind kind = Kind::kBlank;
};

struct Doc {
  std::string_view bom;
  std::vector<Line> lines;
  std::string_view nl = "\n";  // the file's first terminator
  std::optional<size_t> patch;
  size_t patch_end = 0;      // first line after the patch block
  size_t child_indent = 2;   // indentation of patch's first child
  std::optional<size_t> bind;  // the "key_binder/bindings/+" key line
  size_t bind_end = 0;         // first line after its block
  std::optional<size_t> item_indent;
  std::vector<size_t> managed;  // marked lines, all in their expected places
  int proc = 0;
  int enter = 0;     // kEnterEntry lines
  int enter_kp = 0;  // kEnterKpEntry lines
  int both = 0;      // kBothEntry lines
  int both_kp = 0;   // kBothKpEntry lines
};

// The managed-line counts of each mode: exactly these, nothing else.
bool IsSpaceMode(const Doc& d) {
  return d.proc == 0 && d.enter == 0 && d.enter_kp == 0 && d.both == 0 &&
         d.both_kp == 0;
}
bool IsEnterMode(const Doc& d) {
  return d.proc == 1 && d.enter == 1 && d.enter_kp == 1 && d.both == 0 &&
         d.both_kp == 0;
}
bool IsBothMode(const Doc& d) {
  return d.proc == 0 && d.enter == 0 && d.enter_kp == 0 && d.both == 1 &&
         d.both_kp == 1;
}

struct KeyInfo {
  std::string_view text;  // the key without quotes (not unescaped)
  char quote = 0;         // '"', '\'' or 0
  size_t colon = 0;       // index of the ':' in the body
  std::string_view rest;  // everything after the ':'
};

struct Ins {
  size_t pos;  // inserted before line `pos`
  std::string text;
};

bool IsSpace(char c) { return c == ' ' || c == '\t'; }

// Content or block-scalar text: a line that is part of a value.
bool IsBody(Kind k) { return k == Kind::kContent || k == Kind::kScalar; }

bool EndsWith(std::string_view s, std::string_view m) {
  return s.size() >= m.size() && s.substr(s.size() - m.size()) == m;
}

std::string_view TrimLeft(std::string_view s) {
  size_t i = 0;
  while (i < s.size() && IsSpace(s[i])) ++i;
  return s.substr(i);
}

std::string_view TrimRight(std::string_view s) {
  size_t n = s.size();
  while (n > 0 && IsSpace(s[n - 1])) --n;
  return s.substr(0, n);
}

// After a key's ':' there is only whitespace and maybe a comment.
bool NoInlineValue(std::string_view rest) {
  rest = TrimLeft(rest);
  return rest.empty() || rest[0] == '#';
}

bool IsSeqItem(const Line& ln) {
  const std::string_view b = ln.body;
  const size_t i = ln.indent;
  return i < b.size() && b[i] == '-' && (i + 1 == b.size() || IsSpace(b[i + 1]));
}

bool IsDocMarker(std::string_view body, std::string_view m) {
  return body.substr(0, 3) == m && (body.size() == 3 || IsSpace(body[3]));
}

// The index of the quote closing the quoted scalar opened at `open` (a '"'
// or '\''), or npos if it is not closed on this line.
size_t SkipQuoted(std::string_view body, size_t open) {
  const char q = body[open];
  size_t i = open + 1;
  while (i < body.size()) {
    if (q == '"' && body[i] == '\\') {
      i += 2;
      continue;
    }
    if (body[i] == q) {
      if (q == '\'' && i + 1 < body.size() && body[i + 1] == '\'') {
        i += 2;
        continue;
      }
      return i;
    }
    ++i;
  }
  return npos;
}

// A block mapping key starting at `pos`: plain, "double" or 'single' quoted,
// followed by ':' and then whitespace or the end of the line.
std::optional<KeyInfo> ParseKey(std::string_view body, size_t pos) {
  if (pos >= body.size()) return std::nullopt;
  KeyInfo k;
  size_t i = pos;
  const char c = body[pos];
  if (c == '"' || c == '\'') {
    const size_t close = SkipQuoted(body, pos);
    if (close == npos) return std::nullopt;
    k.quote = c;
    k.text = body.substr(pos + 1, close - pos - 1);
    i = close + 1;
    while (i < body.size() && IsSpace(body[i])) ++i;
    if (i >= body.size() || body[i] != ':') return std::nullopt;
  } else {
    if (std::string_view("-?:,[]{}#&*!|>%@`").find(c) != npos) {
      // "-", "?" and ":" start a plain key only before a non-space.
      const bool plain_ok = (c == '-' || c == '?' || c == ':') &&
                            pos + 1 < body.size() && !IsSpace(body[pos + 1]);
      if (!plain_ok) return std::nullopt;
    }
    for (;; ++i) {
      if (i >= body.size()) return std::nullopt;
      if (body[i] == '#' && i > pos && IsSpace(body[i - 1]))
        return std::nullopt;
      if (body[i] == ':' && (i + 1 == body.size() || IsSpace(body[i + 1])))
        break;
    }
    k.text = TrimRight(body.substr(pos, i - pos));
  }
  if (i + 1 < body.size() && !IsSpace(body[i + 1])) return std::nullopt;
  k.colon = i;
  k.rest = body.substr(i + 1);
  return k;
}

// Keys the editor will not work around, at the top level or in patch.
const wchar_t* CheckKeyAllowed(const KeyInfo& k) {
  if (k.quote == '"' && k.text.find('\\') != npos)
    return L"a quoted key uses a backslash escape";
  for (std::string_view m : kMergeKeys)
    if (k.text == m)
      return L"the file uses __include, __patch, __append, __merge or <<";
  return nullptr;
}

// Does a quote at `i` open a quoted scalar? `prev` is the last non-space
// character before it on the line (0 if none).
bool QuoteStarts(std::string_view body, size_t i, char prev) {
  if (prev == 0 || prev == '[' || prev == '{' || prev == ',') return true;
  return (prev == ':' || prev == '-' || prev == '?') && i > 0 &&
         IsSpace(body[i - 1]);
}

struct Scan {
  bool open_quote = false;  // a quoted scalar is not closed on this line
  bool open_flow = false;   // a '[' or '{' is not closed on this line
  bool odd_quote = false;   // a quote the scan cannot place (see below)
  size_t end = 0;           // end of the content before any comment, trimmed
};

Scan ScanContent(std::string_view body, size_t from) {
  Scan s;
  char prev = 0;
  char tok = 0;       // first character of the current space-separated token
  char prev_tok = 0;  // first character of the token before it
  int depth = 0;
  size_t end = body.size();
  for (size_t i = from; i < body.size(); ++i) {
    const char c = body[i];
    if (IsSpace(c)) continue;
    const bool tok_start = i == 0 || IsSpace(body[i - 1]);
    if (tok_start) {
      prev_tok = tok;
      tok = c;
    }
    if (c == '#' && (i == 0 || IsSpace(body[i - 1]))) {
      end = i;
      break;
    }
    if ((c == '"' || c == '\'') && !QuoteStarts(body, i, prev)) {
      // L-A: a quote QuoteStarts does not open may still open a quoted
      // scalar: after a tag or an anchor ("!!str \"x\"", "&a 'x'"), or right
      // after ':' in a flow collection ("{ \"k\":\"v\" }"). Its contents
      // could then hide a ']' or '}', or a quote spanning lines. Refuse:
      // inside brackets, and after a token starting with '!' or '&'.
      const char lead = tok_start ? prev_tok : tok;
      if (depth > 0 || lead == '!' || lead == '&') {
        s.odd_quote = true;
        return s;
      }
    } else if (c == '"' || c == '\'') {
      const size_t close = SkipQuoted(body, i);
      if (close == npos) {
        s.open_quote = true;
        return s;
      }
      i = close;
    } else if (c == '[' || c == '{') {
      ++depth;
    } else if ((c == ']' || c == '}') && depth > 0) {
      --depth;
    }
    prev = c;
  }
  s.open_flow = depth > 0;
  s.end = TrimRight(body.substr(0, end)).size();
  return s;
}

struct Header {
  size_t parent = npos;  // the column the text must be deeper than
  bool keep = false;     // "+" chomping: trailing blank lines are content
};

// Does the line open a block scalar ("key: |", "- >-", "key: !!str |")?
Header BlockScalarHeader(std::string_view body, size_t indent, size_t end) {
  Header h;
  const std::string_view content = body.substr(0, end);
  const size_t sp = content.find_last_of(" \t");
  size_t tok_start = sp == npos ? 0 : sp + 1;
  if (tok_start < indent) tok_start = indent;
  const std::string_view tok = content.substr(tok_start);
  if (tok.empty() || (tok[0] != '|' && tok[0] != '>')) return h;
  for (size_t i = 1; i < tok.size(); ++i) {
    const char c = tok[i];
    if (!((c >= '0' && c <= '9') || c == '+' || c == '-')) return h;
  }
  size_t pos = indent;  // past any "- " sequence indicators
  while (pos < body.size() && body[pos] == '-' &&
         (pos + 1 == body.size() || IsSpace(body[pos + 1]))) {
    ++pos;
    while (pos < body.size() && IsSpace(body[pos])) ++pos;
  }
  h.keep = tok.find('+') != npos;
  if (tok_start <= pos) {  // "|" or "- |" alone
    h.parent = indent;
    return h;
  }
  const std::string_view before = TrimRight(content.substr(0, tok_start));
  const size_t p = before.find_last_of(" \t");
  const std::string_view prev_tok = before.substr(p == npos ? 0 : p + 1);
  if (!prev_tok.empty() && (prev_tok.back() == ':' || prev_tok[0] == '!' ||
                            prev_tok[0] == '&'))
    h.parent = pos;
  return h;
}

bool HasBody(const Doc& d, size_t from, size_t to) {
  for (size_t i = from; i < to && i < d.lines.size(); ++i)
    if (IsBody(d.lines[i].kind)) return true;
  return false;
}

std::optional<size_t> LastBody(const Doc& d, size_t from, size_t to) {
  std::optional<size_t> last;
  for (size_t i = from; i < to && i < d.lines.size(); ++i)
    if (IsBody(d.lines[i].kind)) last = i;
  return last;
}

// ---- Analyze, phase by phase. Each returns nullptr or the refusal reason.

// BOM, strict UTF-8, lines and terminators.
const wchar_t* SplitLines(std::string_view text, Doc* d) {
  if (text.substr(0, kBom.size()) == kBom) {
    d->bom = text.substr(0, kBom.size());
    text.remove_prefix(kBom.size());
  }
  {
    std::wstring ignored;
    if (!DecodeUtf8Strict(text, &ignored)) return L"the file is not valid UTF-8";
  }
  for (size_t pos = 0; pos < text.size();) {
    const size_t lf = text.find('\n', pos);
    const size_t end = lf == npos ? text.size() : lf + 1;
    const std::string_view raw = text.substr(pos, end - pos);
    size_t b = raw.size();
    if (b > 0 && raw[b - 1] == '\n') {
      --b;
      if (b > 0 && raw[b - 1] == '\r') --b;
    }
    Line ln;
    ln.body = raw.substr(0, b);
    ln.term = raw.substr(b);
    if (ln.body.find('\r') != npos) return L"the file has a bare CR line break";
    d->lines.push_back(ln);
    pos = end;
  }
  for (const Line& ln : d->lines) {
    if (!ln.term.empty()) {
      d->nl = ln.term;
      break;
    }
  }
  return nullptr;
}

// Sorts one content line: quotes, brackets and block scalars.
const wchar_t* ScanContentLine(const Line& ln, size_t* scalar_parent) {
  const Scan s = ScanContent(ln.body, ln.indent);
  if (s.odd_quote)
    return L"a quoted value follows a tag, an anchor or another value";
  if (s.open_quote) return L"a quoted value spans more than one line";
  if (s.open_flow) return L"a bracketed list or map spans more than one line";
  const Header h = BlockScalarHeader(ln.body, ln.indent, s.end);
  if (h.parent != npos && h.keep)
    return L"a block of text keeps its trailing blank lines (|+ or >+)";
  *scalar_parent = h.parent;
  return nullptr;
}

// Indentation and the kind of every line.
const wchar_t* ClassifyLines(Doc* d) {
  bool seen_content = false;
  size_t scalar_parent = npos;
  for (Line& ln : d->lines) {
    const std::string_view b = ln.body;
    size_t ws = 0;
    while (ws < b.size() && IsSpace(b[ws])) ++ws;
    if (b.substr(0, ws).find('\t') != npos)
      return L"a tab is used for indentation";
    ln.indent = ws;
    ln.kind = Kind::kBlank;
    if (ws == b.size()) continue;
    if (scalar_parent != npos) {
      if (ws > scalar_parent) {
        ln.kind = Kind::kScalar;
        continue;
      }
      scalar_parent = npos;
    }
    if (b[ws] == '#') {
      ln.kind = Kind::kComment;
      continue;
    }
    if (ws == 0 && IsDocMarker(b, "---")) {
      if (seen_content)
        return L"the file has a document marker (---) after its first line";
      if (!NoInlineValue(b.substr(3)))
        return L"the file has text after its document marker (---)";
      ln.kind = Kind::kDocStart;
      seen_content = true;
      continue;
    }
    if (ws == 0 && IsDocMarker(b, "..."))
      return L"the file has a document end marker (...)";
    ln.kind = Kind::kContent;
    seen_content = true;
    if (const wchar_t* why = ScanContentLine(ln, &scalar_parent)) return why;
  }
  return nullptr;
}

// A block mapping at column 0 with at most one plain "patch:".
const wchar_t* CheckTopLevel(Doc* d) {
  std::optional<size_t> first_content;
  bool prev_open = false;  // the last top-level key has no inline value
  bool prev_is_patch = false;
  for (size_t i = 0; i < d->lines.size(); ++i) {
    const Line& ln = d->lines[i];
    if (ln.kind != Kind::kContent) continue;
    if (!first_content) first_content = i;
    if (ln.indent != 0) continue;
    if (IsSeqItem(ln)) {
      if (prev_is_patch) return kNotKeys;
      if (!prev_open) return kTopNotKeys;
      continue;
    }
    const std::optional<KeyInfo> k = ParseKey(ln.body, 0);
    if (!k) {
      if (ln.body[0] == '{' || ln.body[0] == '[')
        return L"the file is written in flow style";
      return kTopNotKeys;
    }
    if (const wchar_t* why = CheckKeyAllowed(*k)) return why;
    prev_open = NoInlineValue(k->rest);
    prev_is_patch = false;
    if (k->text != "patch") continue;
    if (k->quote != 0 || k->colon != 5)
      return L"the patch key is written in an unusual way";
    if (!prev_open) return L"patch is written in flow style";
    if (d->patch) return L"the file has more than one patch key";
    d->patch = i;
    prev_is_patch = true;
  }
  if (!d->patch) {
    for (const Line& ln : d->lines) {
      if (ln.kind != Kind::kContent || ln.indent == 0) continue;
      const std::optional<KeyInfo> k = ParseKey(ln.body, ln.indent);
      if (k && k->text == "patch")
        return L"patch: is not at the start of its line";
    }
  }
  if (first_content && d->lines[*first_content].indent != 0)
    return L"the top level of the file is indented";
  return nullptr;
}

// Any processor line must be the managed one.
const wchar_t* CheckProcessorLines(const Doc& d) {
  for (const Line& ln : d.lines) {
    if (ln.kind != Kind::kContent) continue;
    const std::optional<KeyInfo> k = ParseKey(ln.body, ln.indent);
    if (k && k->text == kProcKey && ln.body.substr(ln.indent) != kProcLine)
      return L"an engine/processors/@before 1 line has no kaoke-settings marker";
  }
  return nullptr;
}

// The patch block: a block mapping. Finds the bindings key among its children.
const wchar_t* FindPatchBlock(Doc* d) {
  if (!d->patch) return nullptr;
  const size_t n = d->lines.size();
  size_t e = *d->patch + 1;
  while (e < n &&
         !(d->lines[e].kind == Kind::kContent && d->lines[e].indent == 0))
    ++e;
  d->patch_end = e;
  bool has_children = false;
  bool key_open = false;  // the last child key has no inline value
  for (size_t i = *d->patch + 1; i < e; ++i) {
    const Line& ln = d->lines[i];
    if (ln.kind != Kind::kContent) continue;
    if (!has_children) {
      has_children = true;
      d->child_indent = ln.indent;
    }
    if (ln.indent < d->child_indent)
      return L"the patch block's indentation is uneven";
    if (ln.indent > d->child_indent) continue;
    if (IsSeqItem(ln)) {
      if (!key_open) return kNotKeys;
      continue;  // a list item at its key's own indentation
    }
    const std::optional<KeyInfo> k = ParseKey(ln.body, ln.indent);
    if (!k) return kNotKeys;
    if (const wchar_t* why = CheckKeyAllowed(*k)) return why;
    key_open = NoInlineValue(k->rest);
    if (k->text != kBindKey) continue;
    if (d->bind) return L"key_binder/bindings/+ appears more than once";
    if (!key_open) return L"key_binder/bindings/+ has its value on the same line";
    d->bind = i;
  }
  return nullptr;
}

// The bindings block: a block sequence.
const wchar_t* FindBindBlock(Doc* d) {
  if (!d->bind) return nullptr;
  const size_t kb = *d->bind;
  const size_t ki = d->lines[kb].indent;
  size_t j = kb + 1;
  for (; j < d->patch_end; ++j) {
    const Line& ln = d->lines[j];
    if (ln.kind != Kind::kContent) continue;
    if (ln.indent > ki) continue;
    if (ln.indent == ki && IsSeqItem(ln)) continue;
    break;
  }
  d->bind_end = j;
  for (size_t i = kb + 1; i < j; ++i) {
    const Line& ln = d->lines[i];
    if (ln.kind != Kind::kContent) continue;
    if (!d->item_indent) {
      if (!IsSeqItem(ln)) return kBindNotList;
      d->item_indent = ln.indent;
    }
    if (ln.indent < *d->item_indent)
      return L"the key_binder/bindings/+ list's indentation is uneven";
    if (ln.indent == *d->item_indent && !IsSeqItem(ln)) return kBindNotList;
  }
  return nullptr;
}

// One marked line: exactly a managed line, in its expected place.
const wchar_t* CheckMarkedLine(Doc* d, size_t i) {
  const Line& ln = d->lines[i];
  if (ln.kind != Kind::kContent) return kMisplaced;
  const std::string_view rest = ln.body.substr(ln.indent);
  if (rest == kProcLine) {
    if (!d->patch || i <= *d->patch || i >= d->patch_end ||
        ln.indent != d->child_indent)
      return kMisplaced;
    ++d->proc;
  } else if (rest == kEnterEntry || rest == kEnterKpEntry ||
             rest == kBothEntry || rest == kBothKpEntry) {
    if (!d->bind || i <= *d->bind || i >= d->bind_end || !d->item_indent ||
        ln.indent != *d->item_indent)
      return kMisplaced;
    if (rest == kEnterEntry)
      ++d->enter;
    else if (rest == kEnterKpEntry)
      ++d->enter_kp;
    else if (rest == kBothEntry)
      ++d->both;
    else
      ++d->both_kp;
  } else {
    return kChanged;
  }
  d->managed.push_back(i);
  return nullptr;
}

const wchar_t* CheckMarked(Doc* d) {
  for (size_t i = 0; i < d->lines.size(); ++i) {
    const Line& ln = d->lines[i];
    if (EndsWith(ln.body, kMarker)) {
      if (const wchar_t* why = CheckMarkedLine(d, i)) return why;
    } else if (ln.kind == Kind::kContent &&
               ln.body.find(kMarkerText) != npos) {
      return kChanged;
    }
  }
  return nullptr;
}

// Splits and checks the file. Returns nullptr when it is understood, or the
// reason it is refused. `d` holds views into `text`.
const wchar_t* Analyze(std::string_view text, Doc* d) {
  if (const wchar_t* why = SplitLines(text, d)) return why;
  if (const wchar_t* why = ClassifyLines(d)) return why;
  if (const wchar_t* why = CheckTopLevel(d)) return why;
  if (const wchar_t* why = CheckProcessorLines(*d)) return why;
  if (const wchar_t* why = FindPatchBlock(d)) return why;
  if (const wchar_t* why = FindBindBlock(d)) return why;
  return CheckMarked(d);
}

// ---- Apply, phase by phase.

std::string Join(const Doc& d, const std::vector<bool>& drop,
                 const std::vector<Ins>& ins, std::string_view nl) {
  std::string out(d.bom);
  bool open = false;  // the last line written has no terminator
  auto emit = [&](size_t pos) {
    for (const Ins& x : ins) {
      if (x.pos != pos) continue;
      if (open) {
        out += nl;
        open = false;
      }
      out += x.text;
    }
  };
  for (size_t i = 0; i < d.lines.size(); ++i) {
    emit(i);
    if (i < drop.size() && drop[i]) continue;
    out += d.lines[i].body;
    out += d.lines[i].term;
    open = d.lines[i].term.empty();
  }
  emit(d.lines.size());
  return out;
}

std::vector<bool> ManagedMask(const Doc& d) {
  std::vector<bool> drop(d.lines.size(), false);
  for (size_t i : d.managed) drop[i] = true;
  return drop;
}

YamlEdit Refuse(std::string_view current, const wchar_t* why) noexcept {
  try {
    return YamlEdit{true, std::string(current), why};
  } catch (...) {
  }
  // The input could not be copied: `text` stays empty. Callers branch on
  // `refused` and never write `text` then.
  YamlEdit e{true, std::string(), std::wstring()};
  try {
    e.reason = kInternal;
  } catch (...) {
  }
  return e;
}

YamlEdit Done(std::string text) noexcept {
  return YamlEdit{false, std::move(text), std::wstring()};
}

// Space mode: the key and patch: lines the strip left empty, in the exact
// form the editor writes (a line the user spelled or commented stays). A
// user's own bare `"key_binder/bindings/+":` with no entries is dropped too:
// it cannot be told apart from one the editor created (ruling T4-b).
std::vector<bool> EmptyScaffolding(const Doc& d, const Doc& s) {
  std::vector<bool> drop(s.lines.size(), false);
  bool key_dropped = false;
  if (s.bind && d.enter + d.enter_kp + d.both + d.both_kp > 0 &&
      !HasBody(s, *s.bind + 1, s.bind_end) &&
      s.lines[*s.bind].body.substr(s.lines[*s.bind].indent) == kBindKeyLine) {
    drop[*s.bind] = true;
    key_dropped = true;
  }
  if (s.patch && s.lines[*s.patch].body == "patch:") {
    bool children = false;
    for (size_t i = *s.patch + 1; i < s.patch_end; ++i) {
      if (s.lines[i].kind != Kind::kContent) continue;
      if (key_dropped && i == *s.bind) continue;
      children = true;
    }
    if (!children) drop[*s.patch] = true;
  }
  return drop;
}

YamlEdit ApplySpace(std::string_view current, const Doc& d, const Doc& s,
                    std::string_view nl) {
  if (d.managed.empty()) return Done(std::string(current));
  std::string out = Join(s, EmptyScaffolding(d, s), {}, nl);
  Doc check;
  if (Analyze(out, &check) || !check.managed.empty())
    return Refuse(current, kInternal);
  return Done(std::move(out));
}

struct Plan {
  std::vector<Ins> ins;
  bool created_key = false;
};

// Where the managed lines go in `t`, a stripped file that has patch:.
Plan PlanManaged(const Doc& t, SelectKey mode, const std::string& nl) {
  Plan plan;
  const size_t p = *t.patch;
  const std::string ci(t.child_indent, ' ');
  const bool enter = mode == SelectKey::kEnter;
  const std::string entry(enter ? kEnterEntry : kBothEntry);
  const std::string kp_entry(enter ? kEnterKpEntry : kBothKpEntry);
  if (enter)
    plan.ins.push_back({p + 1, ci + std::string(kProcLine) + nl});
  if (t.bind) {
    const size_t kb = *t.bind;
    const size_t ii = t.item_indent ? *t.item_indent : t.lines[kb].indent + 2;
    const size_t at = LastBody(t, kb + 1, t.bind_end).value_or(kb) + 1;
    const std::string in(ii, ' ');
    plan.ins.push_back({at, in + entry + nl + in + kp_entry + nl});
  } else {
    plan.created_key = true;
    const size_t at = LastBody(t, p + 1, t.patch_end).value_or(p) + 1;
    const std::string in(t.child_indent + 2, ' ');
    plan.ins.push_back({at, ci + std::string(kBindKeyLine) + nl + in + entry +
                                nl + in + kp_entry + nl});
  }
  return plan;
}

// `out` reads back as `mode` and, without what was inserted, is `base`. An
// unterminated last line gains a terminator when lines go after it.
bool CheckInserted(const std::string& out, const Doc& t, const Plan& plan,
                   const std::string& base, SelectKey mode,
                   const std::string& nl) {
  std::string expected = base;
  if (!t.lines.empty() && t.lines.back().term.empty()) {
    for (const Ins& x : plan.ins) {
      if (x.pos == t.lines.size()) {
        expected += nl;
        break;
      }
    }
  }
  Doc check;
  if (Analyze(out, &check)) return false;
  const bool mode_ok =
      mode == SelectKey::kEnter ? IsEnterMode(check) : IsBothMode(check);
  if (!mode_ok) return false;
  std::vector<bool> drop = ManagedMask(check);
  if (plan.created_key) {
    if (!check.bind) return false;
    drop[*check.bind] = true;
  }
  return Join(check, drop, {}, nl) == expected;
}

// Enter and Both: append patch: if needed, then insert the managed lines.
YamlEdit InsertManaged(std::string_view current, const Doc& s,
                       const std::string& stripped, SelectKey mode,
                       const std::string& nl) {
  std::string with_patch;
  Doc w;
  const Doc* t = &s;
  const std::string* base = &stripped;
  if (!s.patch) {
    with_patch = stripped;
    if (!s.lines.empty() && s.lines.back().term.empty()) with_patch += nl;
    with_patch += "patch:";
    with_patch += nl;
    if (Analyze(with_patch, &w) || !w.patch) return Refuse(current, kInternal);
    t = &w;
    base = &with_patch;
  }
  const Plan plan = PlanManaged(*t, mode, nl);
  std::string out = Join(*t, {}, plan.ins, nl);
  if (!CheckInserted(out, *t, plan, *base, mode, nl))
    return Refuse(current, kInternal);
  return Done(std::move(out));
}

YamlEdit Apply(std::string_view current, SelectKey mode) {
  Doc d;
  if (const wchar_t* why = Analyze(current, &d)) return Refuse(current, why);
  const std::string nl(d.nl);
  // Drop every managed line, then work on what is left.
  const std::string stripped = Join(d, ManagedMask(d), {}, nl);
  Doc s;
  if (Analyze(stripped, &s) || !s.managed.empty())
    return Refuse(current, kInternal);
  if (mode == SelectKey::kSpace) return ApplySpace(current, d, s, nl);
  return InsertManaged(current, s, stripped, mode, nl);
}

}  // namespace

YamlEdit ApplySelectKey(std::string_view current, SelectKey mode) noexcept {
  try {
    return Apply(current, mode);
  } catch (...) {
    return Refuse(current, kInternal);
  }
}

std::optional<SelectKey> ReadSelectKey(std::string_view current) noexcept {
  try {
    Doc d;
    if (Analyze(current, &d)) return std::nullopt;
    if (IsSpaceMode(d)) return SelectKey::kSpace;
    if (IsEnterMode(d)) return SelectKey::kEnter;
    if (IsBothMode(d)) return SelectKey::kBoth;
    return std::nullopt;
  } catch (...) {
    return std::nullopt;
  }
}

}  // namespace kaoke::settings
