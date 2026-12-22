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
// without their indentation. kBindKeyLine is the key line the editor writes
// when the block does not exist; it carries no marker.
constexpr std::string_view kProcLine =
    "\"engine/processors/@before 1\": lua_processor@*kaoke_space"
    "  # kaoke-settings";
constexpr std::string_view kEnterEntry =
    "- { when: has_menu, accept: Return, send: Shift+space }"
    "  # kaoke-settings";
constexpr std::string_view kBothEntry =
    "- { when: has_menu, accept: Return, send: space }  # kaoke-settings";
constexpr std::string_view kBindKeyLine = "\"key_binder/bindings/+\":";

constexpr const wchar_t* kInternal = L"internal error; the file was not changed";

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
  int enter = 0;
  int both = 0;
};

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

// A block mapping key starting at `pos`: plain, "double" or 'single' quoted,
// followed by ':' and then whitespace or the end of the line.
std::optional<KeyInfo> ParseKey(std::string_view body, size_t pos) {
  if (pos >= body.size()) return std::nullopt;
  KeyInfo k;
  size_t i = pos;
  const char c = body[pos];
  if (c == '"' || c == '\'') {
    k.quote = c;
    ++i;
    for (;;) {
      if (i >= body.size()) return std::nullopt;
      if (c == '"' && body[i] == '\\') {
        i += 2;
        continue;
      }
      if (body[i] == c) {
        if (c == '\'' && i + 1 < body.size() && body[i + 1] == '\'') {
          i += 2;
          continue;
        }
        break;
      }
      ++i;
    }
    k.text = body.substr(pos + 1, i - pos - 1);
    ++i;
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

// Does a quote at `i` open a quoted scalar? `prev` is the last non-space
// character before it on the line (0 if none).
bool QuoteStarts(std::string_view body, size_t i, char prev) {
  if (prev == 0 || prev == '[' || prev == '{' || prev == ',') return true;
  return (prev == ':' || prev == '-' || prev == '?') && i > 0 &&
         IsSpace(body[i - 1]);
}

struct Scan {
  bool open_quote = false;  // a quoted scalar is not closed on this line
  size_t end = 0;           // end of the content before any comment, trimmed
};

Scan ScanContent(std::string_view body, size_t from) {
  Scan s;
  char prev = 0;
  size_t i = from;
  size_t end = body.size();
  while (i < body.size()) {
    const char c = body[i];
    if (IsSpace(c)) {
      ++i;
      continue;
    }
    if (c == '#' && (i == 0 || IsSpace(body[i - 1]))) {
      end = i;
      break;
    }
    if ((c == '"' || c == '\'') && QuoteStarts(body, i, prev)) {
      size_t j = i + 1;
      bool closed = false;
      while (j < body.size()) {
        if (c == '"' && body[j] == '\\') {
          j += 2;
          continue;
        }
        if (body[j] == c) {
          if (c == '\'' && j + 1 < body.size() && body[j + 1] == '\'') {
            j += 2;
            continue;
          }
          closed = true;
          break;
        }
        ++j;
      }
      if (!closed) {
        s.open_quote = true;
        return s;
      }
      prev = c;
      i = j + 1;
      continue;
    }
    prev = c;
    ++i;
  }
  s.end = TrimRight(body.substr(0, end)).size();
  return s;
}

// If the line opens a block scalar ("key: |", "- >-", "key: !!str |"), the
// column its text must be deeper than; otherwise npos.
size_t BlockScalarParent(std::string_view body, size_t indent, size_t end) {
  const std::string_view content = body.substr(0, end);
  const size_t sp = content.find_last_of(" \t");
  size_t tok_start = sp == npos ? 0 : sp + 1;
  if (tok_start < indent) tok_start = indent;
  const std::string_view tok = content.substr(tok_start);
  if (tok.empty() || (tok[0] != '|' && tok[0] != '>')) return npos;
  for (size_t i = 1; i < tok.size(); ++i) {
    const char c = tok[i];
    if (!((c >= '0' && c <= '9') || c == '+' || c == '-')) return npos;
  }
  size_t pos = indent;  // past any "- " sequence indicators
  while (pos < body.size() && body[pos] == '-' &&
         (pos + 1 == body.size() || IsSpace(body[pos + 1]))) {
    ++pos;
    while (pos < body.size() && IsSpace(body[pos])) ++pos;
  }
  if (tok_start <= pos) return indent;  // "|" or "- |" alone
  const std::string_view before = TrimRight(content.substr(0, tok_start));
  const size_t p = before.find_last_of(" \t");
  const std::string_view prev_tok = before.substr(p == npos ? 0 : p + 1);
  if (prev_tok.empty()) return npos;
  if (prev_tok.back() == ':' || prev_tok[0] == '!' || prev_tok[0] == '&')
    return pos;
  return npos;
}

bool HasContent(const Doc& d, size_t from, size_t to) {
  for (size_t i = from; i < to && i < d.lines.size(); ++i)
    if (d.lines[i].kind == Kind::kContent || d.lines[i].kind == Kind::kScalar)
      return true;
  return false;
}

std::optional<size_t> LastContent(const Doc& d, size_t from, size_t to) {
  std::optional<size_t> last;
  for (size_t i = from; i < to && i < d.lines.size(); ++i)
    if (d.lines[i].kind == Kind::kContent || d.lines[i].kind == Kind::kScalar)
      last = i;
  return last;
}

// Splits and checks the file. Returns nullptr when it is understood, or the
// reason it is refused. `d` holds views into `text`.
const wchar_t* Analyze(std::string_view text, Doc* d) {
  if (text.substr(0, kBom.size()) == kBom) {
    d->bom = text.substr(0, kBom.size());
    text.remove_prefix(kBom.size());
  }
  {
    std::wstring ignored;
    if (!DecodeUtf8Strict(text, &ignored)) return L"the file is not valid UTF-8";
  }

  // Lines and terminators.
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

  // Kinds.
  bool seen_content = false;
  size_t scalar_parent = npos;
  for (Line& ln : d->lines) {
    const std::string_view b = ln.body;
    size_t ws = 0;
    while (ws < b.size() && IsSpace(b[ws])) ++ws;
    if (b.substr(0, ws).find('\t') != npos)
      return L"a tab is used for indentation";
    ln.indent = ws;
    if (ws == b.size()) {
      ln.kind = Kind::kBlank;
      continue;
    }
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
    const Scan s = ScanContent(b, ws);
    if (s.open_quote) return L"a quoted value spans more than one line";
    scalar_parent = BlockScalarParent(b, ws, s.end);
  }

  const size_t n = d->lines.size();

  // The top level: a block mapping at column 0 with at most one patch key.
  std::optional<size_t> first_content;
  bool prev_open = false;     // the last top-level key has no inline value
  bool prev_is_patch = false;
  for (size_t i = 0; i < n; ++i) {
    const Line& ln = d->lines[i];
    if (ln.kind != Kind::kContent) continue;
    if (!first_content) first_content = i;
    if (ln.indent != 0) continue;
    if (IsSeqItem(ln)) {
      if (prev_is_patch) return L"patch is not a list of keys";
      if (!prev_open) return L"the top level of the file is not a list of keys";
      continue;
    }
    const std::optional<KeyInfo> k = ParseKey(ln.body, 0);
    if (!k) {
      if (ln.body[0] == '{' || ln.body[0] == '[')
        return L"the file is written in flow style";
      return L"the top level of the file is not a list of keys";
    }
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
      if (k && k->text == "patch") return L"patch: is not at the start of its line";
    }
  }
  if (first_content && d->lines[*first_content].indent != 0)
    return L"the top level of the file is indented";

  // Any processor line must be the managed one.
  for (const Line& ln : d->lines) {
    if (ln.kind != Kind::kContent) continue;
    const std::optional<KeyInfo> k = ParseKey(ln.body, ln.indent);
    if (k && k->text == kProcKey && ln.body.substr(ln.indent) != kProcLine)
      return L"an engine/processors/@before 1 line has no kaoke-settings marker";
  }

  // The patch block: a block mapping.
  if (d->patch) {
    const size_t p = *d->patch;
    size_t e = p + 1;
    while (e < n && !(d->lines[e].kind == Kind::kContent &&
                      d->lines[e].indent == 0))
      ++e;
    d->patch_end = e;
    bool has_children = false;
    bool key_open = false;  // the last child key has no inline value
    for (size_t i = p + 1; i < e; ++i) {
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
        if (!key_open) return L"patch is not a list of keys";
        continue;  // a list item at its key's own indentation
      }
      const std::optional<KeyInfo> k = ParseKey(ln.body, ln.indent);
      if (!k) return L"patch is not a list of keys";
      key_open = NoInlineValue(k->rest);
      if (k->text == kBindKey) {
        if (d->bind) return L"key_binder/bindings/+ appears more than once";
        if (!key_open)
          return L"key_binder/bindings/+ has its value on the same line";
        d->bind = i;
      }
    }
  }

  // The bindings block: a block sequence.
  if (d->bind) {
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
        if (!IsSeqItem(ln)) return L"key_binder/bindings/+ is not a list";
        d->item_indent = ln.indent;
      }
      if (ln.indent < *d->item_indent)
        return L"the key_binder/bindings/+ list's indentation is uneven";
      if (ln.indent == *d->item_indent && !IsSeqItem(ln))
        return L"key_binder/bindings/+ is not a list";
    }
  }

  // Marked lines: each one exactly a managed line, in its expected place.
  for (size_t i = 0; i < n; ++i) {
    const Line& ln = d->lines[i];
    const bool marked = EndsWith(ln.body, kMarker);
    if (!marked) {
      if (ln.kind == Kind::kContent && ln.body.find(kMarkerText) != npos)
        return L"a kaoke-settings line was changed by hand";
      continue;
    }
    if (ln.kind != Kind::kContent)
      return L"a kaoke-settings line is in an unexpected place";
    const std::string_view rest = ln.body.substr(ln.indent);
    if (rest == kProcLine) {
      if (!d->patch || i <= *d->patch || i >= d->patch_end ||
          ln.indent != d->child_indent)
        return L"a kaoke-settings line is in an unexpected place";
      ++d->proc;
    } else if (rest == kEnterEntry || rest == kBothEntry) {
      if (!d->bind || i <= *d->bind || i >= d->bind_end || !d->item_indent ||
          ln.indent != *d->item_indent)
        return L"a kaoke-settings line is in an unexpected place";
      ++(rest == kEnterEntry ? d->enter : d->both);
    } else {
      return L"a kaoke-settings line was changed by hand";
    }
    d->managed.push_back(i);
  }
  return nullptr;
}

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
    return YamlEdit{true, std::string(), std::wstring()};
  }
}

YamlEdit Done(std::string text) noexcept {
  return YamlEdit{false, std::move(text), std::wstring()};
}

YamlEdit Apply(std::string_view current, SelectKey mode) {
  Doc d;
  if (const wchar_t* why = Analyze(current, &d)) return Refuse(current, why);
  const std::string nl(d.nl);

  // 1. Drop every managed line.
  const std::string stripped = Join(d, ManagedMask(d), {}, nl);
  Doc s;
  if (Analyze(stripped, &s) || !s.managed.empty())
    return Refuse(current, kInternal);

  if (mode == SelectKey::kSpace) {
    if (d.managed.empty()) return Done(std::string(current));
    // 2. Drop the key and patch: lines that are left empty, but only in the
    // exact form the editor writes: a line with the user's comment stays.
    std::vector<bool> drop(s.lines.size(), false);
    bool key_dropped = false;
    if (s.bind && d.enter + d.both > 0 &&
        !HasContent(s, *s.bind + 1, s.bind_end) &&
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
    std::string out = Join(s, drop, {}, nl);
    Doc check;
    if (Analyze(out, &check) || !check.managed.empty())
      return Refuse(current, kInternal);
    return Done(std::move(out));
  }

  // 2. Append patch: if there is none.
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

  // 3. Insert the managed lines.
  const size_t p = *t->patch;
  const std::string ci(t->child_indent, ' ');
  const std::string_view entry =
      mode == SelectKey::kEnter ? kEnterEntry : kBothEntry;
  std::vector<Ins> ins;
  if (mode == SelectKey::kEnter)
    ins.push_back({p + 1, ci + std::string(kProcLine) + nl});
  const bool create_key = !t->bind;
  if (t->bind) {
    const size_t kb = *t->bind;
    const size_t ii =
        t->item_indent ? *t->item_indent : t->lines[kb].indent + 2;
    const size_t at = LastContent(*t, kb + 1, t->bind_end).value_or(kb) + 1;
    ins.push_back({at, std::string(ii, ' ') + std::string(entry) + nl});
  } else {
    const size_t at = LastContent(*t, p + 1, t->patch_end).value_or(p) + 1;
    ins.push_back({at, ci + std::string(kBindKeyLine) + nl +
                           std::string(t->child_indent + 2, ' ') +
                           std::string(entry) + nl});
  }
  std::string out = Join(*t, {}, ins, nl);

  // 4. Check the result: it reads back as `mode`, and without the managed
  // lines (and the key line, if it was created) it is the base text. An
  // unterminated last line gains a terminator when lines go after it.
  std::string expected = *base;
  if (!t->lines.empty() && t->lines.back().term.empty()) {
    for (const Ins& x : ins) {
      if (x.pos == t->lines.size()) {
        expected += nl;
        break;
      }
    }
  }
  Doc check;
  if (Analyze(out, &check)) return Refuse(current, kInternal);
  const bool mode_ok = mode == SelectKey::kEnter
                           ? (check.proc == 1 && check.enter == 1 &&
                              check.both == 0)
                           : (check.proc == 0 && check.enter == 0 &&
                              check.both == 1);
  if (!mode_ok) return Refuse(current, kInternal);
  std::vector<bool> drop = ManagedMask(check);
  if (create_key) {
    if (!check.bind) return Refuse(current, kInternal);
    drop[*check.bind] = true;
  }
  if (Join(check, drop, {}, nl) != expected) return Refuse(current, kInternal);
  return Done(std::move(out));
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
    if (d.proc == 0 && d.enter == 0 && d.both == 0) return SelectKey::kSpace;
    if (d.proc == 1 && d.enter == 1 && d.both == 0) return SelectKey::kEnter;
    if (d.proc == 0 && d.enter == 0 && d.both == 1) return SelectKey::kBoth;
    return std::nullopt;
  } catch (...) {
    return std::nullopt;
  }
}

}  // namespace kaoke::settings
