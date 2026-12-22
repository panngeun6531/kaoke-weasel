// Unit tests for the Kaoke settings core. Run: TestKaokeSettings.exe <repo-root>
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../WeaselDeployer/kaoke/KaokeActions.h"
#include "../../WeaselDeployer/kaoke/KaokePhraseFile.h"
#include "../../WeaselDeployer/kaoke/KaokeSave.h"
#include "../../WeaselDeployer/kaoke/KaokeSelectKey.h"
#include "../../WeaselDeployer/kaoke/KaokeSettingsModel.h"
#include "../../WeaselDeployer/kaoke/KaokeSuggest.h"

using namespace kaoke::settings;
using Words = std::vector<std::wstring>;

static int g_failures = 0;
static std::filesystem::path g_root;

#define CHECK(cond)                                           \
  do {                                                        \
    if (!(cond)) {                                            \
      ++g_failures;                                           \
      std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
    }                                                         \
  } while (0)

static Dictionary LoadMini() {
  auto path = g_root / L"weasel" / L"test" / L"TestKaokeSettings" / L"testdata" /
              L"mini.dict.yaml";
  auto d = Dictionary::Load(path);
  CHECK(d.has_value());
  return d ? std::move(*d) : Dictionary();
}

static std::wstring First(const Words& w) { return w.empty() ? L"" : w[0]; }

static void test_suggest_basic() {
  auto d = LoadMini();
  CHECK(First(SuggestShortWords(d, L"ຂ້ອຍຮັກເຈົ້າ")) == L"khj");
}

static void test_suggest_longest_match() {
  auto d = LoadMini();
  CHECK(First(SuggestShortWords(d, L"ສະບາຍດີຫຼາຍ")) == L"sbdl");
}

static void test_suggest_single_word() {
  auto d = LoadMini();
  CHECK(First(SuggestShortWords(d, L"ສະບາຍດີ")) == L"sbd");
}

static void test_suggest_alternates() {
  auto d = LoadMini();
  CHECK(SuggestShortWords(d, L"ຂ້ອຍຮັກເຈົ້າ") == Words{L"khj"});
  CHECK(SuggestShortWords(d, L"ຂ້ອຍໄປ") == (Words{L"kp", L"kb"}));
}

static void test_suggest_unknown_part_gives_nothing() {
  auto d = LoadMini();
  CHECK(SuggestShortWords(d, L"ສະບາຍດີ!").empty());
  CHECK(SuggestShortWords(d, L"ສະບາຍດີabc").empty());
  CHECK(SuggestShortWords(d, L"໑໒").empty());
  CHECK(SuggestShortWords(d, L"").empty());
}

static void test_suggest_spaces_skipped() {
  auto d = LoadMini();
  CHECK(First(SuggestShortWords(d, L"ສະບາຍດີ ຫຼາຍ")) == L"sbdl");
  CHECK(First(SuggestShortWords(d, L"ສະບາຍດີ\u200bຫຼາຍ")) == L"sbdl");
  CHECK(SuggestShortWords(d, L"  ").empty());
}

static void test_suggest_cap() {
  // Two parts with three readings each: nine combinations are possible,
  // but only the primary plus one-part swaps are offered.
  auto d = Dictionary::FromUtf8(
      "...\n"
      "\xE0\xBA\x81\ta\t30\n\xE0\xBA\x81\tb\t20\n\xE0\xBA\x81\tc\t10\n"
      "\xE0\xBA\x82\td\t30\n\xE0\xBA\x82\te\t20\n\xE0\xBA\x82\tf\t10\n");
  auto r = SuggestShortWords(d, L"\u0e81\u0e82", 10);
  CHECK(r == (Words{L"ad", L"bd", L"cd", L"ae", L"af"}));
  auto three = SuggestShortWords(d, L"\u0e81\u0e82", 3);
  CHECK(three == (Words{L"ad", L"bd", L"cd"}));
  CHECK(SuggestShortWords(d, L"\u0e81\u0e82", 0).empty());
  CHECK(First(three) == L"ad");
}

static void test_dict_weight_order() {
  auto d = LoadMini();
  auto* r = d.Find(L"ຮັກ");
  CHECK(r != nullptr && r->size() == 2);
  if (r && r->size() == 2) {
    CHECK(r->at(0).code == L"hak" && r->at(0).weight == 353);
    CHECK(r->at(1).code == L"huk" && r->at(1).weight == 88);
  }
  auto* n = d.Find(L"ນຳ");
  CHECK(n != nullptr && n->size() == 1 && n->at(0).weight == 0);
  CHECK(d.Find(L"ບໍ່ມີ") == nullptr);
  CHECK(d.MaxWordLength() == std::wstring(L"ສະບາຍດີ").size());
}

static void test_dict_has_joined_code() {
  auto d = LoadMini();
  CHECK(d.HasJoinedCode(L"sabaidi"));
  CHECK(d.HasJoinedCode(L"hak"));
  CHECK(!d.HasJoinedCode(L"sbdx"));
  CHECK(!d.HasJoinedCode(L"sbd"));
}

static void test_dict_load_missing() {
  CHECK(!Dictionary::Load(g_root / L"no-such-file.yaml").has_value());
}

static void test_dict_load_invalid_utf8() {
  wchar_t dir[MAX_PATH + 1] = {};
  DWORD n = ::GetTempPathW(MAX_PATH, dir);
  CHECK(n > 0 && n < MAX_PATH);
  std::filesystem::path p =
      std::filesystem::path(dir) /
      (L"kaoke-test-" + std::to_wstring(::GetCurrentProcessId()) + L"-" +
       std::to_wstring(::GetTickCount64()) + L".dict.yaml");
  {
    std::ofstream f(p, std::ios::binary);
    f << "...\n\xC3\x28\t\xFF\xFE\t1\n";  // not valid UTF-8
  }
  CHECK(!Dictionary::Load(p).has_value());
  std::error_code ec;
  std::filesystem::remove(p, ec);
}

static void test_suggest_too_long_gives_nothing() {
  auto d = LoadMini();
  std::wstring ok;
  for (int i = 0; i < 100; ++i) ok += L"\u0e94\u0eb5";  // would be 200 units
  CHECK(SuggestShortWords(d, ok).empty());
  std::wstring w101(101, L' ');
  w101 += L"\u0e94\u0eb5";
  CHECK(SuggestShortWords(d, w101).empty());
  // Exactly 100 units is still accepted: 98 spaces + a word.
  std::wstring w100(98, L' ');
  w100 += L"\u0e94\u0eb5";
  CHECK(First(SuggestShortWords(d, w100)) == L"d");
}

static void test_suggest_max_one() {
  auto d = LoadMini();
  CHECK(SuggestShortWords(d, L"ຂ້ອຍໄປ", 1) == Words{L"kp"});
}

static void test_real_dictionary() {
  auto d = Dictionary::Load(g_root / L"schema" / L"lao_karaoke.dict.yaml");
  CHECK(d.has_value());
  if (!d) return;
  CHECK(First(SuggestShortWords(*d, L"ຂ້ອຍຮັກເຈົ້າ")) == L"khj");
  CHECK(First(SuggestShortWords(*d, L"ສະບາຍດີຫຼາຍ")) == L"sbdl");
}

static void test_dict_crlf_bom() {
  auto d = Dictionary::FromUtf8(
      "\xEF\xBB\xBF" "---\r\nname: x\r\n...\r\nword\tcode\t5\r\n");
  const auto* r = d.Find(L"word");
  CHECK(r != nullptr);
  if (r) {
    CHECK(r->size() == 1);
    CHECK((*r)[0].code == L"code");
    CHECK((*r)[0].weight == 5);
  }
}

static std::wstring Rep(wchar_t c, size_t n) { return std::wstring(n, c); }

static void test_validate_short() {
  CHECK(ValidateShortWord(L"khj") == InputError::kNone);
  CHECK(ValidateShortWord(L"a") == InputError::kNone);
  CHECK(ValidateShortWord(Rep(L'a', 32)) == InputError::kNone);
  CHECK(ValidateShortWord(Rep(L'a', 33)) == InputError::kTooLong);
  CHECK(ValidateShortWord(L"KHJ") == InputError::kNotAz);
  CHECK(ValidateShortWord(L"kh j") == InputError::kNotAz);
  CHECK(ValidateShortWord(L"k`") == InputError::kNotAz);
  CHECK(ValidateShortWord(L"\u0E81") == InputError::kNotAz);
  CHECK(ValidateShortWord(L"") == InputError::kEmpty);
}

static void test_validate_full() {
  CHECK(ValidateFullWord(L"ຂ້ອຍຮັກເຈົ້າ") == InputError::kNone);
  CHECK(ValidateFullWord(L"ສະບາຍດີ ຫຼາຍ") == InputError::kNone);
  CHECK(ValidateFullWord(L"a\tb") == InputError::kControlChar);
  CHECK(ValidateFullWord(L"a\nb") == InputError::kControlChar);
  CHECK(ValidateFullWord(L"a\rb") == InputError::kControlChar);
  CHECK(ValidateFullWord(L"a\x85") == InputError::kControlChar);
  CHECK(ValidateFullWord(L"a\x7f") == InputError::kControlChar);
  CHECK(ValidateFullWord(L"a\u2028") == InputError::kControlChar);
  CHECK(ValidateFullWord(L"a\u2029") == InputError::kControlChar);
  CHECK(ValidateFullWord(Rep(L'a', 100)) == InputError::kNone);
  CHECK(ValidateFullWord(Rep(L'a', 101)) == InputError::kTooLong);
  CHECK(ValidateFullWord(L"") == InputError::kEmpty);
  CHECK(ValidateFullWord(L" a") == InputError::kEdgeSpace);
  CHECK(ValidateFullWord(L"a ") == InputError::kEdgeSpace);
  // L5: librime reads a row starting with '#' as a comment.
  CHECK(ValidateFullWord(L"#a") == InputError::kLeadingHash);
  CHECK(ValidateFullWord(L"#abc") == InputError::kLeadingHash);
  CHECK(ValidateFullWord(L"#") == InputError::kLeadingHash);
  CHECK(ValidateFullWord(L"a#") == InputError::kNone);
  CHECK(ValidateFullWord(L"a#b") == InputError::kNone);
  CHECK(ValidateFullWord(L"a\xD800") == InputError::kInvalidChar);
  CHECK(ValidateFullWord(L"\xDC00" L"a") == InputError::kInvalidChar);
  CHECK(ValidateFullWord(L"a\xD83D\xDE00") == InputError::kNone);
  CHECK(ValidateFullWord(L"a\xFEFF") == InputError::kInvalidChar);
  CHECK(ValidateFullWord(L"\xFEFF" L"a") == InputError::kInvalidChar);
}

static const std::string kPhraseInput =
    "\xEF\xBB\xBF" "# mine\r\nສະບາຍດີຫຼາຍ\tsbdl\t9\r\nweird line\r\n"
    "ຂ້ອຍ\tKHOI\r\nຮັກ\th";

static void test_phrase_file_round_trip_and_minimal_edits() {
  auto f = PhraseFile::Parse(kPhraseInput);
  CHECK(f.has_value());
  if (!f) return;
  CHECK(f->Serialize() == kPhraseInput);
  auto e = f->Entries();
  CHECK(e.size() == 2);
  if (e.size() == 2) {
    CHECK(e[0].line == 1 && e[0].word == L"ສະບາຍດີຫຼາຍ" && e[0].code == L"sbdl");
    CHECK(e[1].line == 4 && e[1].word == L"ຮັກ" && e[1].code == L"h");
  }
  {
    auto g = *f;
    CHECK(g.Add(L"ຂ້ອຍຮັກເຈົ້າ", L"khj"));
    CHECK(g.Serialize() == kPhraseInput + "\r\n" + "ຂ້ອຍຮັກເຈົ້າ\tkhj\r\n");
  }
  {
    auto g = *f;
    CHECK(g.Update(e[0], L"ສະບາຍດີຫຼາຍໆ", L"sbdl"));
    CHECK(g.Serialize() ==
          "\xEF\xBB\xBF" "# mine\r\nສະບາຍດີຫຼາຍໆ\tsbdl\t9\r\nweird line\r\n"
          "ຂ້ອຍ\tKHOI\r\nຮັກ\th");
  }
  {
    auto g = *f;
    CHECK(g.Remove(e[1]));
    CHECK(g.Serialize() ==
          "\xEF\xBB\xBF" "# mine\r\nສະບາຍດີຫຼາຍ\tsbdl\t9\r\nweird line\r\n"
          "ຂ້ອຍ\tKHOI\r\n");
  }
  {  // not an entry: nothing happens
    auto g = *f;
    CHECK(!g.Remove({2, L"weird line", L"x"}));
    CHECK(!g.Update({0, L"x", L"y"}, L"x", L"y"));
    CHECK(!g.Remove({99, L"x", L"y"}));
    CHECK(g.Serialize() == kPhraseInput);
  }
}

static void test_phrase_invalid_utf8() {
  CHECK(!PhraseFile::Parse(std::string("\xff\xfe\x00", 3)).has_value());
}

static void test_phrase_duplicates() {
  auto f = PhraseFile::Parse(kPhraseInput);
  CHECK(f.has_value());
  if (!f) return;
  auto d = f->DuplicateCodes(L"sbdl", std::nullopt);
  CHECK(d.size() == 1 && d[0] == L"ສະບາຍດີຫຼາຍ");
  CHECK(f->DuplicateCodes(L"sbdl", size_t(1)).empty());
}

static void test_phrase_empty_file() {
  auto f = PhraseFile::Parse("");
  CHECK(f.has_value());
  if (!f) return;
  CHECK(f->Add(L"word", L"code"));
  CHECK(f->Serialize() == "word\tcode\n");
}

static void test_phrase_entry_edges() {
  // trailing spaces in the code are trimmed; a CR is not part of the code;
  // spaces around the word make the row not an entry.
  auto f = PhraseFile::Parse("a\tcode  \r\n a\tcode\r\na \tcode\nb\tco de\n");
  CHECK(f.has_value());
  if (!f) return;
  auto e = f->Entries();
  CHECK(e.size() == 1 && e[0].line == 0 && e[0].code == L"code");
}

static void test_phrase_validated_words_are_listed() {
  const wchar_t* words[] = {L"a",       L"a#",        L" a",   L"a ",
                            L"#a",      L"a\xD83D\xDE00", L"a\xD800", L"\xFEFF" L"a",
                            L"a b",     L"ສະບາຍດີ", L"a\x85", L"x\xFEFF"};
  for (const wchar_t* w : words) {
    auto f = PhraseFile::Parse("");
    CHECK(f.has_value());
    if (!f) continue;
    const bool ok = ValidateFullWord(w) == InputError::kNone;
    CHECK(f->Add(w, L"abc") == ok);
    auto e = f->Entries();
    CHECK(e.size() == (ok ? 1u : 0u));
    if (ok && e.size() == 1) CHECK(e[0].word == w);
  }
}

// L5: a row starting with '#' is a comment, not an entry, and stays as it
// is; '#' later in the word is an ordinary character.
static void test_phrase_hash_rows() {
  auto f = PhraseFile::Parse("#abc\tabc\na#b\tabc\n# note\n");
  CHECK(f.has_value());
  if (!f) return;
  auto e = f->Entries();
  CHECK(e.size() == 1);
  if (e.size() == 1) CHECK(e[0].line == 1 && e[0].word == L"a#b");
  CHECK(!f->Add(L"#abc", L"abc"));
  CHECK(f->Serialize() == "#abc\tabc\na#b\tabc\n# note\n");
}

static void test_phrase_stale_and_invalid_edits() {
  auto f = PhraseFile::Parse("a\tone\nb\ttwo\nc\tthree\n");
  CHECK(f.has_value());
  if (!f) return;
  auto e = f->Entries();
  CHECK(e.size() == 3);
  if (e.size() != 3) return;
  CHECK(f->Remove(e[0]));
  const std::string after = f->Serialize();
  CHECK(after == "b\ttwo\nc\tthree\n");
  // e[1] and e[2] are stale now: their line indices moved.
  CHECK(!f->Remove(e[2]));
  CHECK(!f->Update(e[1], L"z", L"zz"));
  CHECK(!f->Remove(e[1]));
  CHECK(f->Serialize() == after);
  // invalid input
  CHECK(!f->Add(L"a\tb", L"abc"));
  CHECK(!f->Add(L"", L"abc"));
  CHECK(!f->Add(L"x", L"AB"));
  CHECK(!f->Add(L"x", L""));
  auto e2 = f->Entries();
  CHECK(!f->Update(e2[0], L"a\nb", L"abc"));
  CHECK(!f->Update(e2[0], L"ok", L"A"));
  CHECK(f->Serialize() == after);
}

static void test_phrase_terminators() {
  {  // bare CR on an unterminated last line is not part of the code
    auto f = PhraseFile::Parse("a\tcode\r");
    CHECK(f.has_value());
    if (f) {
      auto e = f->Entries();
      CHECK(e.size() == 1 && e[0].code == L"code");
      CHECK(f->Add(L"b", L"bb"));
      CHECK(f->Serialize() == "a\tcode\r\nb\tbb\n");
    }
  }
  {  // LF-only file: new line uses LF
    auto f = PhraseFile::Parse("a\tone\nb\ttwo");
    CHECK(f.has_value());
    if (f) {
      CHECK(f->Add(L"c", L"cc"));
      CHECK(f->Serialize() == "a\tone\nb\ttwo\nc\tcc\n");
    }
  }
  {  // last line already terminated: no blank line
    auto f = PhraseFile::Parse("a\tone\r\n");
    CHECK(f.has_value());
    if (f) {
      CHECK(f->Add(L"c", L"cc"));
      CHECK(f->Serialize() == "a\tone\r\nc\tcc\r\n");
    }
  }
  {  // Update on a line without a weight: no stray tab
    auto f = PhraseFile::Parse("a\tone\r\n");
    CHECK(f.has_value());
    if (f) {
      auto e = f->Entries();
      CHECK(e.size() == 1 && f->Update(e[0], L"b", L"two"));
      CHECK(f->Serialize() == "b\ttwo\r\n");
    }
  }
}

// ---- select-key patch editor ----

static const std::string kProc =
    "\"engine/processors/@before 1\": lua_processor@*kaoke_space"
    "  # kaoke-settings";
static const std::string kEnterE =
    "- { when: has_menu, accept: Return, send: Shift+space }  # kaoke-settings";
static const std::string kEnterK =
    "- { when: has_menu, accept: KP_Enter, send: Shift+space }"
    "  # kaoke-settings";
static const std::string kBothE =
    "- { when: has_menu, accept: Return, send: space }  # kaoke-settings";
static const std::string kBothK =
    "- { when: has_menu, accept: KP_Enter, send: space }  # kaoke-settings";
// A mode's two managed bindings entries (Return, then numpad Enter) at
// indentation `in`, each ended by `nl`.
static std::string EnterEs(const std::string& in, const std::string& nl = "\n") {
  return in + kEnterE + nl + in + kEnterK + nl;
}
static std::string BothEs(const std::string& in, const std::string& nl = "\n") {
  return in + kBothE + nl + in + kBothK + nl;
}
static const std::string kKey = "\"key_binder/bindings/+\":";
static const std::string kUser =
    "# my note\npatch:\n  \"menu/page_size\": 7\n  \"key_binder/bindings/+\":\n"
    "    - { when: always, accept: Control+j, send: Down }\ncustomization:\n"
    "  distribution_code_name: x\n";
static const SelectKey kModes[] = {SelectKey::kSpace, SelectKey::kEnter,
                                   SelectKey::kBoth};

// Reads a golden file; a missing or unreadable file is a FAIL.
static bool ReadGolden(const wchar_t* name, std::string* out) {
  out->clear();
  std::ifstream f(g_root / L"tests" / L"settings" / name, std::ios::binary);
  if (!f) return false;
  out->assign(std::istreambuf_iterator<char>(f),
              std::istreambuf_iterator<char>());
  return !out->empty();
}

static std::vector<std::string> SplitLf(const std::string& s) {
  std::vector<std::string> v;
  size_t pos = 0;
  while (pos < s.size()) {
    size_t lf = s.find('\n', pos);
    size_t end = lf == std::string::npos ? s.size() : lf + 1;
    v.push_back(s.substr(pos, end - pos));
    pos = end;
  }
  return v;
}

static size_t Count(const std::string& s, const std::string& what) {
  size_t n = 0;
  for (size_t p = s.find(what); p != std::string::npos;
       p = s.find(what, p + what.size()))
    ++n;
  return n;
}

static void test_yaml_goldens() {
  std::string enter, both;
  CHECK(ReadGolden(L"select_key_enter.custom.yaml", &enter));
  CHECK(ReadGolden(L"select_key_both.custom.yaml", &both));
  auto e = ApplySelectKey("", SelectKey::kEnter);
  CHECK(!e.refused && e.reason.empty());
  CHECK(!enter.empty() && e.text == enter);
  auto b = ApplySelectKey("", SelectKey::kBoth);
  CHECK(!b.refused);
  CHECK(!both.empty() && b.text == both);
  auto s = ApplySelectKey("", SelectKey::kSpace);
  CHECK(!s.refused && s.text.empty());
  // The constants agree with the goldens line for line.
  CHECK(enter == "patch:\n  " + kProc + "\n  " + kKey + "\n" + EnterEs("    "));
  CHECK(both == "patch:\n  " + kKey + "\n" + BothEs("    "));
  // Back to Space from either golden: an empty file again.
  CHECK(ApplySelectKey(enter, SelectKey::kSpace).text.empty());
  CHECK(ApplySelectKey(both, SelectKey::kSpace).text.empty());
  CHECK(ApplySelectKey(enter, SelectKey::kBoth).text == both);
  CHECK(ApplySelectKey(both, SelectKey::kEnter).text == enter);
}

static void test_yaml_preserves_user_content() {
  auto e = ApplySelectKey(kUser, SelectKey::kEnter);
  CHECK(!e.refused);
  CHECK(e.text ==
        "# my note\npatch:\n  " + kProc + "\n  \"menu/page_size\": 7\n"
        "  \"key_binder/bindings/+\":\n"
        "    - { when: always, accept: Control+j, send: Down }\n" +
            EnterEs("    ") + "customization:\n  distribution_code_name: x\n");
  // Every user line is kept, in order.
  const auto user_lines = SplitLf(kUser);
  const auto out_lines = SplitLf(e.text);
  size_t at = 0;
  for (const auto& l : user_lines) {
    while (at < out_lines.size() && out_lines[at] != l) ++at;
    CHECK(at < out_lines.size());
    if (at < out_lines.size()) ++at;
  }
  const size_t cj = e.text.find("Control+j");
  const size_t ret = e.text.find("accept: Return");
  const size_t kp = e.text.find("accept: KP_Enter");
  CHECK(cj != std::string::npos && ret != std::string::npos && cj < ret);
  CHECK(kp != std::string::npos && ret < kp);
  // Byte-identical round trip.
  auto s = ApplySelectKey(e.text, SelectKey::kSpace);
  CHECK(!s.refused && s.text == kUser);
  auto b = ApplySelectKey(e.text, SelectKey::kBoth);
  CHECK(!b.refused);
  CHECK(b.text.find("engine/processors") == std::string::npos);
  CHECK(Count(b.text, kBothE) == 1 && Count(b.text, kBothK) == 1);
  CHECK(Count(b.text, "Shift+space") == 0);
  CHECK(Count(b.text, "key_binder/bindings/+") == 1);
  CHECK(ApplySelectKey(b.text, SelectKey::kSpace).text == kUser);
  // Space on a file with no managed lines changes nothing.
  CHECK(ApplySelectKey(kUser, SelectKey::kSpace).text == kUser);
}

static void test_yaml_idempotent() {
  for (const std::string& x : {std::string(), kUser}) {
    for (SelectKey m : kModes) {
      auto once = ApplySelectKey(x, m);
      CHECK(!once.refused);
      auto twice = ApplySelectKey(once.text, m);
      CHECK(!twice.refused && twice.text == once.text);
      CHECK(ReadSelectKey(once.text) == m);
    }
  }
}

static void test_yaml_crlf_bom() {
  const std::string in =
      "\xEF\xBB\xBF" "# c\r\npatch:\r\n  \"menu/page_size\": 7\r\n";
  for (SelectKey m : {SelectKey::kEnter, SelectKey::kBoth}) {
    auto e = ApplySelectKey(in, m);
    CHECK(!e.refused);
    CHECK(e.text.compare(0, 3, "\xEF\xBB\xBF") == 0);
    CHECK(Count(e.text, "\xEF\xBB\xBF") == 1);
    size_t lf = 0;
    bool all_crlf = true;
    for (size_t i = 0; i < e.text.size(); ++i) {
      if (e.text[i] == '\n') {
        ++lf;
        if (i == 0 || e.text[i - 1] != '\r') all_crlf = false;
      } else if (e.text[i] == '\r') {
        if (i + 1 >= e.text.size() || e.text[i + 1] != '\n') all_crlf = false;
      }
    }
    CHECK(all_crlf);
    CHECK(lf == (m == SelectKey::kEnter ? 7u : 6u));
    CHECK(ApplySelectKey(e.text, SelectKey::kSpace).text == in);
  }
  // No patch: yet; it is appended with CRLF after the BOM file's content.
  auto a = ApplySelectKey("\xEF\xBB\xBF" "a: 1\r\n", SelectKey::kBoth);
  CHECK(!a.refused);
  CHECK(a.text == "\xEF\xBB\xBF" "a: 1\r\npatch:\r\n  " + kKey + "\r\n" +
                      BothEs("    ", "\r\n"));
  CHECK(ApplySelectKey(a.text, SelectKey::kSpace).text ==
        "\xEF\xBB\xBF" "a: 1\r\n");
}

static void test_yaml_indent_4() {
  const std::string in = "patch:\n    \"menu/page_size\": 7\n";
  auto e = ApplySelectKey(in, SelectKey::kEnter);
  CHECK(!e.refused);
  CHECK(e.text == "patch:\n    " + kProc + "\n    \"menu/page_size\": 7\n    " +
                      kKey + "\n" + EnterEs("      "));
  CHECK(ApplySelectKey(e.text, SelectKey::kSpace).text == in);
}

static void test_yaml_refuses() {
  const std::string bad[] = {
      "patch:\n  a: \xC3\x28\n",                                  // bad UTF-8
      "patch:\n\t\"menu/page_size\": 7\n",                        // tab
      "patch:\n  \t\"menu/page_size\": 7\n",                      // tab
      "patch:\n  a: 1\npatch:\n  b: 2\n",                         // two patch
      "patch: {a: 1}\n",                                          // flow
      "patch: {}\n",                                              // flow
      "{patch: {a: 1}}\n",                                        // flow
      "patch:\n  \"key_binder/bindings/+\": []\n",                // inline
      "patch:\n  key_binder/bindings/+: [ {when: always} ]\n",    // inline
      "patch:\n  \"engine/processors/@before 1\": lua_processor@*kaoke_space\n",
      "patch:\n  'engine/processors/@before 1': x\n",
      "a: 1\n---\npatch:\n  b: 2\n",                              // --- later
      "---\na: 1\n---\n",                                         // --- later
      // marked line outside patch
      "foo:\n  " + kProc + "\n",
      "patch:\n  a: 1\nfoo:\n  " + kKey + "\n    " + kBothE + "\n",
      // marked entry not in the bindings block
      "patch:\n  \"menu\":\n    " + kBothE + "\n",
      // marked line changed by hand, or commented out
      "patch:\n  " + kKey +
          "\n    - { when: has_menu, accept: Return, send: Control+space }"
          "  # kaoke-settings\n",
      "patch:\n  " + kKey + "\n    " + kBothE + " \n",
      "patch:\n  " + kKey + "\n    # " + kBothE + "\n",
      // the same for the numpad Enter entries
      "patch:\n  a: 1\nfoo:\n  " + kKey + "\n    " + kEnterK + "\n",
      "patch:\n  \"menu\":\n    " + kBothK + "\n",
      "patch:\n  " + kKey +
          "\n    - { when: has_menu, accept: KP_Enter, send: Control+space }"
          "  # kaoke-settings\n",
      "patch:\n  " + kKey + "\n    " + kBothK + " \n",
      "  patch:\n    a: 1\n",                                     // indented
      "foo:\n  patch:\n    a: 1\n",                             // indented
      "\"patch\":\n  a: 1\n",                                   // odd spelling
      "patch:\n  " + kKey + "\n    a: 1\n",                     // not a list
      "patch:\n  " + kKey + "\n    - a\n  " + kKey + "\n    - b\n",  // twice
      "patch:\n  a: \"x\n    y\"\n",                            // multi-line
      "patch:\r  a: 1\r",                                       // bare CR
      "- a\n- b\n",                                             // a list
      "patch:\n- a\n",                                          // patch list
      "a: 1\n...\npatch:\n",                                    // end marker
      // M1: a bracketed list or map spanning lines
      "patch:\n  \"key_binder/bindings/+\":\n    - { when: always,\n"
      "  accept: a, send: b }\n",
      "patch:\n  a: { x: 1,\nb: 2 }\n",
      "patch:\n  a: [ 1,\n    2 ]\n",
      // L1: a double-quoted key with a backslash escape
      "\"pat\\x63h\":\n  a: 1\n",
      "patch:\n  \"key_binder\\/bindings/+\":\n    - x\n",
      // L2: include / merge keys at the top level or in patch
      "patch:\n  __include: common:/patch\n",
      "patch:\n  <<: *base\n",
      "patch:\n  \"__patch\": x\n",
      "patch:\n  '__append': x\n",
      "patch:\n  __merge: x\n",
      "patch:\n  \"<<\": *base\n",
      "__include: common:/patch\npatch:\n  a: 1\n",
      // L3: keep-chomping block scalars
      "patch:\n  \"x\": |+\n    text\n\nfoo: 1\n",
      "patch:\n  x: >+\n    text\n",
      "patch:\n  x: |2+\n    text\n",
      "patch:\n  x: >+1\n    text\n",
      // L-A: a quote the scan does not open (after a tag or an anchor, or
      // right after ':') must not hide an open flow collection or a quote
      // that spans lines.
      "patch:\n  \"key_binder/bindings/+\":\n    - { when: !!str \"}\", accept: a,\n"
      "  send: b }\n",
      "patch:\n  a: { x: !!str \"}\",\nb: 2 }\n",
      "patch:\n  a: { \"x\":\"}\",\nb: 2 }\n",
      "patch:\n  a: !!str \"x\n    y\"\n",
      "patch:\n  a: &anchor 'x\n    y'\n",
  };
  for (const std::string& in : bad) {
    for (SelectKey m : kModes) {
      auto e = ApplySelectKey(in, m);
      CHECK(e.refused);
      CHECK(e.text == in);
      CHECK(!e.reason.empty());
    }
    CHECK(!ReadSelectKey(in).has_value());
  }
}

static void test_yaml_read_mode() {
  std::string enter, both;
  CHECK(ReadGolden(L"select_key_enter.custom.yaml", &enter));
  CHECK(ReadGolden(L"select_key_both.custom.yaml", &both));
  CHECK(ReadSelectKey(enter) == SelectKey::kEnter);
  CHECK(ReadSelectKey(both) == SelectKey::kBoth);
  CHECK(ReadSelectKey("") == SelectKey::kSpace);
  CHECK(ReadSelectKey(kUser) == SelectKey::kSpace);
  CHECK(!ReadSelectKey("patch: {}\n").has_value());
  // Other combinations of managed lines are not a mode.
  CHECK(!ReadSelectKey("patch:\n  " + kProc + "\n").has_value());
  CHECK(!ReadSelectKey("patch:\n  " + kKey + "\n    " + kEnterE + "\n")
             .has_value());
  CHECK(!ReadSelectKey("patch:\n  " + kProc + "\n  " + kKey + "\n    " +
                       kBothE + "\n")
             .has_value());
  CHECK(!ReadSelectKey("patch:\n  " + kKey + "\n    " + kBothE + "\n    " +
                       kBothE + "\n")
             .has_value());
  // Numpad Enter: each mode needs both of its entries, and only those.
  CHECK(!ReadSelectKey("patch:\n  " + kProc + "\n  " + kKey + "\n    " +
                       kEnterE + "\n")
             .has_value());
  CHECK(!ReadSelectKey("patch:\n  " + kProc + "\n  " + kKey + "\n    " +
                       kEnterK + "\n")
             .has_value());
  CHECK(!ReadSelectKey("patch:\n  " + kKey + "\n" + EnterEs("    "))
             .has_value());
  CHECK(!ReadSelectKey("patch:\n  " + kKey + "\n    " + kBothE + "\n")
             .has_value());
  CHECK(!ReadSelectKey("patch:\n  " + kKey + "\n    " + kBothK + "\n")
             .has_value());
  CHECK(!ReadSelectKey("patch:\n  " + kKey + "\n" + BothEs("    ") + "    " +
                       kBothK + "\n")
             .has_value());
  CHECK(!ReadSelectKey("patch:\n  " + kKey + "\n    " + kBothE + "\n    " +
                       kEnterK + "\n")
             .has_value());
  CHECK(!ReadSelectKey("patch:\n  " + kProc + "\n  " + kKey + "\n" +
                       EnterEs("    ") + "    " + kBothK + "\n")
             .has_value());
  // An entry order the editor does not write still reads as the mode.
  CHECK(ReadSelectKey("patch:\n  " + kKey + "\n    " + kBothK + "\n    " +
                      kBothE + "\n") == SelectKey::kBoth);
  // ... but Apply still rewrites them cleanly.
  CHECK(ApplySelectKey("patch:\n  " + kProc + "\n", SelectKey::kBoth).text ==
        both);
  // A file with only the Return entry (no numpad Enter) is rewritten whole.
  CHECK(ApplySelectKey("patch:\n  " + kProc + "\n  " + kKey + "\n    " +
                           kEnterE + "\n",
                       SelectKey::kEnter)
            .text == enter);
  CHECK(ApplySelectKey("patch:\n  " + kKey + "\n    " + kBothE + "\n",
                       SelectKey::kBoth)
            .text == both);
}

static void test_yaml_key_spellings() {
  for (const char* key : {"'key_binder/bindings/+':", "key_binder/bindings/+:",
                          "\"key_binder/bindings/+\":  # mine"}) {
    const std::string in = std::string("patch:\n  ") + key +
                           "\n    - { when: always, accept: Control+j, send: Down }\n";
    auto b = ApplySelectKey(in, SelectKey::kBoth);
    CHECK(!b.refused);
    CHECK(b.text == in + BothEs("    "));
    CHECK(Count(b.text, "key_binder/bindings/+") == 1);
    CHECK(ApplySelectKey(b.text, SelectKey::kSpace).text == in);
  }
  // A patch: line with a comment is the patch key.
  const std::string c = "patch:  # mine\n  a: 1\n";
  auto e = ApplySelectKey(c, SelectKey::kEnter);
  CHECK(!e.refused);
  CHECK(e.text == "patch:  # mine\n  " + kProc + "\n  a: 1\n  " + kKey +
                      "\n" + EnterEs("    "));
  CHECK(ApplySelectKey(e.text, SelectKey::kSpace).text == c);
  // Space drops a left-empty key or patch: line only in the exact form the
  // editor writes; lines the user spelled or commented are kept.
  for (const char* x : {"patch:  # mine\n", "patch:\n  'key_binder/bindings/+':\n",
                        "patch:\n  \"key_binder/bindings/+\":  # mine\n"}) {
    for (SelectKey m : {SelectKey::kEnter, SelectKey::kBoth}) {
      auto on = ApplySelectKey(x, m);
      CHECK(!on.refused && ReadSelectKey(on.text) == m);
      CHECK(ApplySelectKey(on.text, SelectKey::kSpace).text == x);
    }
  }
}

static void test_yaml_items_at_key_indent() {
  const std::string in =
      "patch:\n  key_binder/bindings/+:\n  - { when: always, accept: Control+j, "
      "send: Down }\n  \"menu/page_size\": 7\n";
  auto b = ApplySelectKey(in, SelectKey::kBoth);
  CHECK(!b.refused);
  CHECK(b.text ==
        "patch:\n  key_binder/bindings/+:\n  - { when: always, accept: "
        "Control+j, send: Down }\n" + BothEs("  ") + "  \"menu/page_size\": 7\n");
  CHECK(ReadSelectKey(b.text) == SelectKey::kBoth);
  CHECK(ApplySelectKey(b.text, SelectKey::kSpace).text == in);
}

static void test_yaml_comments_and_block_scalars() {
  const std::string in =
      "---\n# head\npatch:\n  # top note\n  \"schema/description\": |\n"
      "    text\n    # not a comment\n\n  # trailing\ncustomization:\n  x: 1\n";
  auto e = ApplySelectKey(in, SelectKey::kEnter);
  CHECK(!e.refused);
  CHECK(e.text ==
        "---\n# head\npatch:\n  " + kProc + "\n  # top note\n"
        "  \"schema/description\": |\n    text\n    # not a comment\n  " +
            kKey + "\n" + EnterEs("    ") + "\n  # trailing\ncustomization:\n"
            "  x: 1\n");
  CHECK(ApplySelectKey(e.text, SelectKey::kSpace).text == in);
  // A marked line inside a block scalar is refused.
  const std::string inside = "patch:\n  a: |\n    " + kBothE + "\n";
  CHECK(ApplySelectKey(inside, SelectKey::kBoth).refused);
}

static void test_yaml_no_patch_and_unterminated() {
  const std::string other = "customization:\n  x: 1\n";
  auto b = ApplySelectKey(other, SelectKey::kBoth);
  CHECK(!b.refused);
  CHECK(b.text == other + "patch:\n  " + kKey + "\n" + BothEs("    "));
  CHECK(ApplySelectKey(b.text, SelectKey::kSpace).text == other);
  // An unterminated last line gains a terminator, and nothing else changes.
  auto u = ApplySelectKey("patch:\n  a: 1", SelectKey::kEnter);
  CHECK(!u.refused);
  CHECK(u.text == "patch:\n  " + kProc + "\n  a: 1\n  " + kKey + "\n" +
                      EnterEs("    "));
  CHECK(ApplySelectKey(u.text, SelectKey::kSpace).text == "patch:\n  a: 1\n");
  auto v = ApplySelectKey("a: 1", SelectKey::kBoth);
  CHECK(!v.refused);
  CHECK(v.text == "a: 1\npatch:\n  " + kKey + "\n" + BothEs("    "));
  // A user's empty patch: is left alone by Space.
  CHECK(ApplySelectKey("patch:\n", SelectKey::kSpace).text == "patch:\n");
  // Comments-only file: Space leaves it, Enter appends.
  CHECK(ApplySelectKey("# only\n", SelectKey::kSpace).text == "# only\n");
  CHECK(ApplySelectKey("# only\n", SelectKey::kEnter).text ==
        "# only\npatch:\n  " + kProc + "\n  " + kKey + "\n" +
            EnterEs("    "));
}

static void test_yaml_line_endings() {
  {  // mixed: new lines follow the first terminator, the others keep theirs
    const std::string in = "patch:\r\n  a: 1\n  b: 2\r\n";
    auto e = ApplySelectKey(in, SelectKey::kEnter);
    CHECK(!e.refused);
    CHECK(e.text == "patch:\r\n  " + kProc + "\r\n  a: 1\n  b: 2\r\n  " + kKey +
                        "\r\n" + EnterEs("    ", "\r\n"));
    CHECK(ApplySelectKey(e.text, SelectKey::kSpace).text == in);
    const std::string lf_first = "a: 1\nb: 2\r\n";
    auto b = ApplySelectKey(lf_first, SelectKey::kBoth);
    CHECK(!b.refused);
    CHECK(b.text == lf_first + "patch:\n  " + kKey + "\n" + BothEs("    "));
    CHECK(ApplySelectKey(b.text, SelectKey::kSpace).text == lf_first);
  }
  {  // BOM-only file
    const std::string bom = "\xEF\xBB\xBF";
    std::string enter;
    CHECK(ReadGolden(L"select_key_enter.custom.yaml", &enter));
    CHECK(ReadSelectKey(bom) == SelectKey::kSpace);
    CHECK(ApplySelectKey(bom, SelectKey::kSpace).text == bom);
    auto e = ApplySelectKey(bom, SelectKey::kEnter);
    CHECK(!e.refused && e.text == bom + enter);
    CHECK(ApplySelectKey(e.text, SelectKey::kSpace).text == bom);
  }
  {  // "---" then patch: with CRLF
    const std::string in = "---\r\npatch:\r\n  a: 1\r\n";
    auto b = ApplySelectKey(in, SelectKey::kBoth);
    CHECK(!b.refused);
    CHECK(b.text == "---\r\npatch:\r\n  a: 1\r\n  " + kKey + "\r\n" +
                        BothEs("    ", "\r\n"));
    CHECK(ApplySelectKey(b.text, SelectKey::kSpace).text == in);
  }
}

static void test_yaml_documented_behaviour() {
  // A user's own bare `  "key_binder/bindings/+":` with no entries is
  // removed by Enter/Both then Space: it cannot be told apart from the key
  // line the editor writes (ruling T4-b). Nothing else changes.
  const std::string in = "patch:\n  a: 1\n  \"key_binder/bindings/+\":\n";
  for (SelectKey m : {SelectKey::kEnter, SelectKey::kBoth}) {
    auto on = ApplySelectKey(in, m);
    CHECK(!on.refused);
    CHECK(Count(on.text, "key_binder/bindings/+") == 1);
    CHECK(ApplySelectKey(on.text, SelectKey::kSpace).text == "patch:\n  a: 1\n");
  }
  // Space alone leaves it: this call removed no managed line.
  CHECK(ApplySelectKey(in, SelectKey::kSpace).text == in);
  // Single-line flow items are fine; only multi-line ones are refused.
  const std::string flow =
      "patch:\n  \"key_binder/bindings/+\":\n    - { when: always, accept: a, "
      "send: b }\n  \"menu\": { page_size: 7 }\n";
  auto f = ApplySelectKey(flow, SelectKey::kBoth);
  CHECK(!f.refused);
  CHECK(ApplySelectKey(f.text, SelectKey::kSpace).text == flow);
}

// Single-line flow items with quoted values (after ": ") still apply; only
// the quotes the scan cannot place are refused (L-A).
static void test_yaml_quoted_flow_items() {
  for (const char* item :
       {"    - { when: has_menu, accept: \"Control+j\", send: Page_Down }\n",
        "    - { when: composing, accept: 'Control+k', send: \"Up\" }\n",
        "    - { \"when\": has_menu, \"accept\": \"]\", send: \"}\" }\n"}) {
    const std::string in = std::string("patch:\n  ") + kKey + "\n" + item;
    auto e = ApplySelectKey(in, SelectKey::kEnter);
    CHECK(!e.refused);
    CHECK(e.text == "patch:\n  " + kProc + "\n  " + kKey + "\n" + item +
                        EnterEs("    "));
    CHECK(ReadSelectKey(e.text) == SelectKey::kEnter);
    CHECK(ApplySelectKey(e.text, SelectKey::kSpace).text == in);
    auto b = ApplySelectKey(in, SelectKey::kBoth);
    CHECK(!b.refused);
    CHECK(b.text == in + BothEs("    "));
    CHECK(ReadSelectKey(b.text) == SelectKey::kBoth);
    CHECK(ApplySelectKey(b.text, SelectKey::kSpace).text == in);
  }
}

// ---- save with rollback ----

namespace fs = std::filesystem;

// A new, empty folder under %TEMP% for one test.
static fs::path FreshDir(const wchar_t* name) {
  std::error_code ec;
  const fs::path d = fs::temp_directory_path(ec) /
                     (L"kaoke-settings-test-" +
                      std::to_wstring(::GetCurrentProcessId())) /
                     name;
  fs::remove_all(d, ec);
  fs::create_directories(d, ec);
  CHECK(fs::is_directory(d, ec));
  return d;
}

static void Put(const fs::path& p, const std::string& bytes) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  f.close();
  CHECK(!f.fail());
}

static std::optional<std::string> Get(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return std::nullopt;
  return std::string(std::istreambuf_iterator<char>(f),
                     std::istreambuf_iterator<char>());
}

static bool Exists(const fs::path& p) {
  std::error_code ec;
  return fs::exists(p, ec);
}

static fs::path Plus(const fs::path& p, const wchar_t* suffix) {
  fs::path q = p;
  q += suffix;
  return q;
}

// The names of the files in `dir`, sorted.
static std::vector<std::wstring> Names(const fs::path& dir) {
  std::vector<std::wstring> v;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end;
       it.increment(ec))
    v.push_back(it->path().filename().wstring());
  std::sort(v.begin(), v.end());
  return v;
}

static void test_save_writes_atomically() {
  const fs::path dir = FreshDir(L"atomic");
  const fs::path a = dir / L"a.yaml";
  Put(a, "old\n");
  int calls = 0;
  auto ok = [&calls] {
    ++calls;
    return true;
  };
  std::vector<FileChange> ch{{a, "new\r\n"}};
  CHECK(SaveAndDeploy(ch, ok) == SaveOutcome::kSaved);
  CHECK(calls == 1);
  CHECK(Get(a) == std::optional<std::string>("new\r\n"));
  CHECK(Get(Plus(a, L".bak")) == std::optional<std::string>("old\n"));
  CHECK(!Exists(Plus(a, L".tmp")));
  // A new file: written, no .bak for it.
  const fs::path b = dir / L"b.txt";
  calls = 0;
  std::vector<FileChange> nb{{b, "x\n"}};
  CHECK(SaveAndDeploy(nb, ok) == SaveOutcome::kSaved);
  CHECK(calls == 1);
  CHECK(Get(b) == std::optional<std::string>("x\n"));
  CHECK(!Exists(Plus(b, L".bak")) && !Exists(Plus(b, L".tmp")));
  // A .tmp left behind by an earlier failure is replaced, not appended to;
  // the old .bak is overwritten.
  Put(Plus(a, L".tmp"), "junk junk junk junk");
  calls = 0;
  std::vector<FileChange> z{{a, "z"}};
  CHECK(SaveAndDeploy(z, ok) == SaveOutcome::kSaved);
  CHECK(calls == 1);
  CHECK(Get(a) == std::optional<std::string>("z"));
  CHECK(Get(Plus(a, L".bak")) == std::optional<std::string>("new\r\n"));
  CHECK(!Exists(Plus(a, L".tmp")));
  // An empty file is a file.
  std::vector<FileChange> e{{a, ""}};
  CHECK(SaveAndDeploy(e, ok) == SaveOutcome::kSaved);
  CHECK(Get(a) == std::optional<std::string>(""));
}

static void test_save_restores_on_deploy_failure() {
  const fs::path dir = FreshDir(L"restore");
  const fs::path a = dir / L"a.yaml";
  const fs::path b = dir / L"b.txt";
  Put(a, "A old\n");
  Put(b, "B old\r\n");
  const std::vector<FileChange> ch{{a, "A new\n"}, {b, "B new\n"}};
  int n = 0;
  CHECK(SaveAndDeploy(ch, [&n] { return ++n > 1; }) ==
        SaveOutcome::kDeployFailedRestored);
  CHECK(n == 2);
  CHECK(Get(a) == std::optional<std::string>("A old\n"));
  CHECK(Get(b) == std::optional<std::string>("B old\r\n"));
  CHECK(Get(Plus(a, L".bak")) == std::optional<std::string>("A old\n"));
  CHECK(Get(Plus(b, L".bak")) == std::optional<std::string>("B old\r\n"));
  CHECK(!Exists(Plus(a, L".tmp")) && !Exists(Plus(b, L".tmp")));
  // The second deploy fails too (a busy deployer): kDeployBusyRestored, the
  // files are still back.
  n = 0;
  CHECK(SaveAndDeploy(ch, [&n] {
          ++n;
          return false;
        }) == SaveOutcome::kDeployBusyRestored);
  CHECK(n == 2);
  CHECK(Get(a) == std::optional<std::string>("A old\n"));
  CHECK(Get(b) == std::optional<std::string>("B old\r\n"));
  // A deploy that throws counts as failed.
  n = 0;
  CHECK(SaveAndDeploy(ch, [&n]() -> bool {
          if (++n == 1) throw 1;
          return true;
        }) == SaveOutcome::kDeployFailedRestored);
  CHECK(n == 2);
  CHECK(Get(a) == std::optional<std::string>("A old\n"));
}

// I5: when a file cannot be put back after a failed deploy, there is no
// second deploy (it would deploy the new files again).
static void test_save_no_second_deploy_after_failed_restore() {
  const fs::path dir = FreshDir(L"norestore");
  const fs::path a = dir / L"a.yaml";
  Put(a, "A old\n");
  const fs::path blocker = Plus(a, L".tmp");
  const std::vector<FileChange> ch{{a, "A new\n"}};
  int n = 0;
  CHECK(SaveAndDeploy(ch, [&n, &blocker] {
          ++n;
          std::error_code ec;
          fs::create_directory(blocker, ec);  // the restore cannot write
          return false;
        }) == SaveOutcome::kRestoreFailed);
  CHECK(n == 1);
  CHECK(Get(a) == std::optional<std::string>("A new\n"));
  CHECK(Get(Plus(a, L".bak")) == std::optional<std::string>("A old\n"));
  std::error_code ec;
  fs::remove(blocker, ec);
}

// L1: a write fails and an earlier file cannot be put back: kRestoreFailed,
// not kWriteFailed. A successful undo is still kWriteFailed.
static void test_save_failed_undo_is_restore_failed() {
  const fs::path dir = FreshDir(L"undofail");
  const fs::path a = dir / L"a.yaml";
  const fs::path b = dir / L"b.txt";
  Put(a, "A old\n");
  Put(b, "B old\n");
  const std::vector<FileChange> ch{{a, "A new\n"}, {b, "B new\n"}};
  int calls = 0;
  auto deploy = [&calls] {
    ++calls;
    return true;
  };
  // Writer: the first write works, every later one (b, then the undo of a)
  // fails.
  int writes = 0;
  const detail::FileWriter first_only =
      [&writes](const fs::path& p, std::string_view bytes) {
        return ++writes == 1 && WriteFileAtomic(p, bytes);
      };
  CHECK(detail::SaveAndDeployWith(ch, deploy, first_only) ==
        SaveOutcome::kRestoreFailed);
  CHECK(writes == 3);
  CHECK(calls == 0);
  CHECK(Get(a) == std::optional<std::string>("A new\n"));
  CHECK(Get(b) == std::optional<std::string>("B old\n"));
  // Same, but the undo works: kWriteFailed and a has its old bytes.
  Put(a, "A old\n");
  writes = 0;
  const detail::FileWriter second_fails =
      [&writes](const fs::path& p, std::string_view bytes) {
        return ++writes != 2 && WriteFileAtomic(p, bytes);
      };
  CHECK(detail::SaveAndDeployWith(ch, deploy, second_fails) ==
        SaveOutcome::kWriteFailed);
  CHECK(writes == 3);
  CHECK(calls == 0);
  CHECK(Get(a) == std::optional<std::string>("A old\n"));
  CHECK(Get(b) == std::optional<std::string>("B old\n"));
  // A writer that throws counts as a failed write.
  writes = 0;
  const detail::FileWriter throws =
      [&writes](const fs::path& p, std::string_view bytes) -> bool {
        if (++writes == 2) throw 1;
        return WriteFileAtomic(p, bytes);
      };
  CHECK(detail::SaveAndDeployWith(ch, deploy, throws) ==
        SaveOutcome::kWriteFailed);
  CHECK(calls == 0);
  CHECK(Get(a) == std::optional<std::string>("A old\n"));
}

// L2: the unique temporary file never deletes or writes another file.
// fix-mtime: librime rebuilds only when a source file's last-write time
// changes in whole seconds, so a replaced user file must be in a later
// second than the file it replaces, even when written within one second.
static ULONGLONG WriteTicks(const fs::path& p) {
  WIN32_FILE_ATTRIBUTE_DATA d;
  if (!::GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return 0;
  return (static_cast<ULONGLONG>(d.ftLastWriteTime.dwHighDateTime) << 32) |
         d.ftLastWriteTime.dwLowDateTime;
}

static ULONGLONG WriteSeconds(const fs::path& p) {
  return WriteTicks(p) / 10000000ull;
}

static void test_save_bumps_write_time() {
  const fs::path dir = FreshDir(L"mtime");
  const fs::path a = dir / L"a.yaml";
  Put(a, "old\n");  // last written in the current second
  const ULONGLONG s0 = WriteSeconds(a);
  CHECK(s0 != 0);
  auto ok = [] { return true; };
  const std::vector<FileChange> c1{{a, "new\n"}};
  CHECK(SaveAndDeploy(c1, ok) == SaveOutcome::kSaved);
  const ULONGLONG s1 = WriteSeconds(a);
  CHECK(s1 > s0);
  // Set (not waited for): the middle of a second, away from the boundaries
  // librime's time conversion can blur.
  CHECK(WriteTicks(a) % 10000000ull == 5000000ull);
  CHECK(Get(a) == std::optional<std::string>("new\n"));
  // Again at once: later still.
  const std::vector<FileChange> c2{{a, "newer\n"}};
  CHECK(SaveAndDeploy(c2, ok) == SaveOutcome::kSaved);
  const ULONGLONG s2 = WriteSeconds(a);
  CHECK(s2 > s1);
  // Rollback: the restored file is later than the one the failed deploy saw.
  ULONGLONG seen = 0;
  int n = 0;
  auto fail_once = [&n, &seen, &a] {
    if (++n > 1) return true;
    seen = WriteSeconds(a);
    return false;
  };
  const std::vector<FileChange> c3{{a, "bad\n"}};
  CHECK(SaveAndDeploy(c3, fail_once) == SaveOutcome::kDeployFailedRestored);
  CHECK(n == 2);
  CHECK(seen > s2);
  CHECK(WriteSeconds(a) > seen);
  CHECK(Get(a) == std::optional<std::string>("newer\n"));
  // The undo after a failed write too.
  const fs::path b = dir / L"b.txt";
  const ULONGLONG before_undo = WriteSeconds(a);
  int writes = 0;
  ULONGLONG written = 0;
  const detail::FileWriter second_fails =
      [&writes, &written, &a](const fs::path& p, std::string_view bytes) {
        if (++writes == 2) {
          written = WriteSeconds(a);
          return false;
        }
        return WriteFileAtomic(p, bytes);
      };
  const std::vector<FileChange> c4{{a, "x\n"}, {b, "y\n"}};
  CHECK(detail::SaveAndDeployWith(c4, ok, second_fails) ==
        SaveOutcome::kWriteFailed);
  CHECK(written > before_undo);
  CHECK(WriteSeconds(a) > written);
  CHECK(Get(a) == std::optional<std::string>("newer\n"));
  // A new file is written with its own time.
  const fs::path c = dir / L"c.txt";
  const std::vector<FileChange> c5{{c, "c\n"}};
  CHECK(SaveAndDeploy(c5, ok) == SaveOutcome::kSaved);
  CHECK(WriteSeconds(c) != 0);
  // WriteFileAtomic three times in a row: strictly later each time.
  ULONGLONG last = WriteSeconds(a);
  for (const char* x : {"1", "2", "3"}) {
    CHECK(WriteFileAtomic(a, x));
    const ULONGLONG now = WriteSeconds(a);
    CHECK(now > last);
    last = now;
  }
  CHECK(Get(a) == std::optional<std::string>("3"));
}

static void test_write_file_atomic_unique() {
  const fs::path dir = FreshDir(L"unique");
  const fs::path out = dir / L"out.txt";
  Put(Plus(out, L".tmp"), "someone else's");
  CHECK(WriteFileAtomicUnique(out, "one\n"));
  CHECK(Get(out) == std::optional<std::string>("one\n"));
  CHECK(WriteFileAtomicUnique(out, "two\n"));
  CHECK(Get(out) == std::optional<std::string>("two\n"));
  CHECK(Get(Plus(out, L".tmp")) ==
        std::optional<std::string>("someone else's"));
  CHECK(Names(dir) == (std::vector<std::wstring>{L"out.txt", L"out.txt.tmp"}));
  // A missing folder: false, nothing created.
  CHECK(!WriteFileAtomicUnique(dir / L"none" / L"x.txt", "x"));
  CHECK(Names(dir).size() == 2);
}

static void test_save_absent_file_removed_on_failure() {
  const fs::path dir = FreshDir(L"absent");
  const fs::path c = dir / L"c.txt";
  const std::vector<FileChange> ch{{c, "new\n"}};
  int n = 0;
  CHECK(SaveAndDeploy(ch, [&n] { return ++n > 1; }) ==
        SaveOutcome::kDeployFailedRestored);
  CHECK(n == 2);
  CHECK(!Exists(c));
  CHECK(!Exists(Plus(c, L".bak")) && !Exists(Plus(c, L".tmp")));
  CHECK(Names(dir).empty());
}

static void test_save_skips_unchanged() {
  const fs::path dir = FreshDir(L"unchanged");
  const fs::path a = dir / L"a.yaml";
  const fs::path b = dir / L"b.txt";
  Put(a, "same\n");
  int calls = 0;
  auto ok = [&calls] {
    ++calls;
    return true;
  };
  const std::vector<FileChange> same{{a, "same\n"}};
  CHECK(SaveAndDeploy(same, ok) == SaveOutcome::kSaved);
  CHECK(calls == 0);
  CHECK(!Exists(Plus(a, L".bak")));
  CHECK(SaveAndDeploy({}, ok) == SaveOutcome::kSaved);
  CHECK(calls == 0);
  // Only the changed file is written and backed up.
  Put(b, "b\n");
  const std::vector<FileChange> mixed{{a, "same\n"}, {b, "b2\n"}};
  CHECK(SaveAndDeploy(mixed, ok) == SaveOutcome::kSaved);
  CHECK(calls == 1);
  CHECK(!Exists(Plus(a, L".bak")));
  CHECK(Get(b) == std::optional<std::string>("b2\n"));
  CHECK(Get(Plus(b, L".bak")) == std::optional<std::string>("b\n"));
}

static void test_save_write_failure_undoes() {
  const fs::path dir = FreshDir(L"writefail");
  const fs::path a = dir / L"a.yaml";
  Put(a, "old\n");
  int calls = 0;
  auto ok = [&calls] {
    ++calls;
    return true;
  };
  // The second file's folder does not exist: the first write is undone.
  const fs::path missing = dir / L"no-such-folder" / L"x.txt";
  const std::vector<FileChange> ch{{a, "new\n"}, {missing, "x"}};
  CHECK(SaveAndDeploy(ch, ok) == SaveOutcome::kWriteFailed);
  CHECK(calls == 0);
  CHECK(Get(a) == std::optional<std::string>("old\n"));
  CHECK(!Exists(missing) && !Exists(Plus(a, L".tmp")));
  // A folder where a file should be: refused before anything is written.
  const fs::path folder = dir / L"folder";
  std::error_code ec;
  fs::create_directory(folder, ec);
  const fs::path c = dir / L"c.txt";
  const std::vector<FileChange> ch2{{c, "c\n"}, {folder, "x"}};
  CHECK(SaveAndDeploy(ch2, ok) == SaveOutcome::kWriteFailed);
  CHECK(calls == 0);
  CHECK(!Exists(c));
  CHECK(fs::is_directory(folder, ec));
}

static void test_read_file_capped() {
  const fs::path dir = FreshDir(L"read");
  const fs::path p = dir / L"f.txt";
  Put(p, "12345");
  std::string s = "stale";
  CHECK(ReadFileCapped(p, 5, &s) == ReadStatus::kOk && s == "12345");
  CHECK(ReadFileCapped(p, 4, &s) == ReadStatus::kTooBig && s.empty());
  CHECK(ReadFileCapped(dir / L"none", 4, &s) == ReadStatus::kAbsent);
  CHECK(ReadFileCapped(dir / L"nodir" / L"x", 4, &s) == ReadStatus::kAbsent);
  CHECK(ReadFileCapped(dir, 4, &s) == ReadStatus::kFailed);
  Put(p, "");
  s = "stale";
  CHECK(ReadFileCapped(p, 0, &s) == ReadStatus::kOk && s.empty());
}

// ---- /kaoke-* actions (fake deploy) ----

static ActionPaths MakeActionDirs(const wchar_t* name) {
  const fs::path root = FreshDir(name);
  ActionPaths p{root / L"user", root / L"shared"};
  std::error_code ec;
  fs::create_directories(p.user_dir, ec);
  fs::create_directories(p.shared_dir, ec);
  fs::copy_file(g_root / L"weasel" / L"test" / L"TestKaokeSettings" /
                    L"testdata" / L"mini.dict.yaml",
                p.shared_dir / L"lao_karaoke.dict.yaml", ec);
  CHECK(!ec);
  return p;
}

static int Act(const ActionPaths& p, const std::vector<std::wstring>& args,
               int* deploys) {
  return RunSettingsAction(args, p, [deploys] {
    ++*deploys;
    return true;
  });
}

static void test_action_bad_arguments() {
  const ActionPaths p = MakeActionDirs(L"args");
  const std::wstring out = (p.user_dir / L"out.txt").wstring();
  const std::vector<std::vector<std::wstring>> bad = {
      {},
      {L"/kaoke-nope"},
      {L"/kaoke-handed-off"},
      {L"/KAOKE-SELECT-KEY", L"enter"},
      {L"/kaoke-select-key"},
      {L"/kaoke-select-key", L"Enter"},
      {L"/kaoke-select-key", L"tab"},
      {L"/kaoke-select-key", L" enter"},
      {L"/kaoke-select-key", L"enter", L"space"},
      {L"/kaoke-add-phrase", L"khj"},
      {L"/kaoke-add-phrase", L"khj", L"ຂ້ອຍ", L"x"},
      {L"/kaoke-add-phrase", L"KHJ", L"ຂ້ອຍ"},
      {L"/kaoke-add-phrase", L"k j", L"ຂ້ອຍ"},
      {L"/kaoke-add-phrase", L"", L"ຂ້ອຍ"},
      {L"/kaoke-add-phrase", L"khj", L"ຂ້ອຍ\tx"},
      {L"/kaoke-add-phrase", L"khj", L"ຂ້ອຍ\nx"},
      {L"/kaoke-add-phrase", L"khj", L""},
      {L"/kaoke-add-phrase", L"khj", Rep(L'a', 101)},
      {L"/kaoke-add-phrase", L"khj", L"#abc"},
      {L"/kaoke-suggest", L"ຂ້ອຍ"},
      {L"/kaoke-suggest", L"ຂ້ອຍ", L"relative.txt"},
      {L"/kaoke-suggest", L"ຂ້ອຍ", L""},
      {L"/kaoke-suggest", L"ຂ້ອຍ\r", out},
  };
  int deploys = 0;
  for (const auto& args : bad) CHECK(Act(p, args, &deploys) == kExitBadInput);
  CHECK(deploys == 0);
  CHECK(Names(p.user_dir).empty());
}

static void test_action_select_key() {
  const ActionPaths p = MakeActionDirs(L"selectkey");
  const fs::path custom = p.user_dir / L"lao_karaoke.custom.yaml";
  const std::wstring sel = L"/kaoke-select-key";
  int deploys = 0;
  // Space with no file: nothing is written and nothing deployed.
  CHECK(Act(p, {sel, L"space"}, &deploys) == kExitDone);
  CHECK(deploys == 0 && !Exists(custom) && Names(p.user_dir).empty());
  // Enter on a hand-written file.
  const std::string hand = "# my note\npatch:\n  \"menu/page_size\": 7\n";
  Put(custom, hand);
  CHECK(Act(p, {sel, L"enter"}, &deploys) == kExitDone);
  CHECK(deploys == 1);
  CHECK(Get(custom) == std::optional<std::string>(
                           "# my note\npatch:\n  " + kProc +
                           "\n  \"menu/page_size\": 7\n  " + kKey + "\n" +
                           EnterEs("    ")));
  CHECK(Get(Plus(custom, L".bak")) == std::optional<std::string>(hand));
  CHECK(!Exists(Plus(custom, L".tmp")));
  // Enter again: no change, no deploy.
  CHECK(Act(p, {sel, L"enter"}, &deploys) == kExitDone);
  CHECK(deploys == 1);
  // Space: the hand text, byte for byte.
  CHECK(Act(p, {sel, L"space"}, &deploys) == kExitDone);
  CHECK(deploys == 2);
  CHECK(Get(custom) == std::optional<std::string>(hand));
  // A file the editor cannot read: exit 3, unchanged, no deploy.
  const std::string flow = "patch: {\"menu/page_size\": 7}\n";
  Put(custom, flow);
  CHECK(Act(p, {sel, L"enter"}, &deploys) == kExitRefused);
  CHECK(deploys == 2 && Get(custom) == std::optional<std::string>(flow));
  // Too big to read: exit 3, unchanged.
  const std::string big(kMaxUserFileBytes + 1, '#');
  Put(custom, big);
  CHECK(Act(p, {sel, L"both"}, &deploys) == kExitRefused);
  CHECK(deploys == 2 && Get(custom) == std::optional<std::string>(big));
  // The deploy fails: the file is put back and the exit code is 1.
  Put(custom, hand);
  int n = 0;
  CHECK(RunSettingsAction({sel, L"both"}, p, [&n] { return ++n > 1; }) ==
        kExitFailed);
  CHECK(n == 2 && Get(custom) == std::optional<std::string>(hand));
  // No file and Both: the file is created; a failed deploy removes it again.
  std::error_code ec;
  fs::remove(custom, ec);
  n = 0;
  CHECK(RunSettingsAction({sel, L"both"}, p, [&n] { return ++n > 1; }) ==
        kExitFailed);
  CHECK(n == 2 && !Exists(custom));
  // Every deploy fails (the files are back, not deployed): still exit 1.
  Put(custom, hand);
  n = 0;
  CHECK(RunSettingsAction({sel, L"both"}, p, [&n] {
          ++n;
          return false;
        }) == kExitFailed);
  CHECK(n == 2 && Get(custom) == std::optional<std::string>(hand));
}

static void test_action_add_phrase() {
  const ActionPaths p = MakeActionDirs(L"addphrase");
  const fs::path phrase = p.user_dir / L"lao_karaoke_custom_phrase.txt";
  const std::wstring add = L"/kaoke-add-phrase";
  int deploys = 0;
  CHECK(Act(p, {add, L"khj", L"ຂ້ອຍຮັກເຈົ້າ"}, &deploys) == kExitDone);
  CHECK(deploys == 1);
  CHECK(Get(phrase) == std::optional<std::string>("ຂ້ອຍຮັກເຈົ້າ\tkhj\n"));
  CHECK(Act(p, {add, L"sbd", L"ສະບາຍດີ"}, &deploys) == kExitDone);
  CHECK(deploys == 2);
  CHECK(Get(phrase) ==
        std::optional<std::string>("ຂ້ອຍຮັກເຈົ້າ\tkhj\nສະບາຍດີ\tsbd\n"));
  CHECK(Get(Plus(phrase, L".bak")) ==
        std::optional<std::string>("ຂ້ອຍຮັກເຈົ້າ\tkhj\n"));
  // Invalid input: exit 4, the file is unchanged.
  const std::optional<std::string> before = Get(phrase);
  CHECK(Act(p, {add, L"KHJ", L"ຂ້ອຍ"}, &deploys) == kExitBadInput);
  CHECK(Act(p, {add, L"khj", L"ຂ້ອຍ\tເຈົ້າ"}, &deploys) == kExitBadInput);
  CHECK(deploys == 2 && Get(phrase) == before);
  // Not UTF-8, or too big: exit 3, unchanged, no deploy.
  const std::string bad("ok\tx\n\xff\xfe\n");
  Put(phrase, bad);
  CHECK(Act(p, {add, L"khj", L"ຂ້ອຍ"}, &deploys) == kExitRefused);
  CHECK(deploys == 2 && Get(phrase) == std::optional<std::string>(bad));
  const std::string big(kMaxUserFileBytes + 1, '#');
  Put(phrase, big);
  CHECK(Act(p, {add, L"khj", L"ຂ້ອຍ"}, &deploys) == kExitRefused);
  CHECK(deploys == 2 && Get(phrase) == std::optional<std::string>(big));
  // A failed deploy puts the old file back.
  Put(phrase, "# mine\r\n");
  int n = 0;
  CHECK(RunSettingsAction({add, L"khj", L"ຂ້ອຍ"}, p,
                          [&n] { return ++n > 1; }) == kExitFailed);
  CHECK(n == 2 && Get(phrase) == std::optional<std::string>("# mine\r\n"));
}

static void test_action_suggest() {
  const ActionPaths p = MakeActionDirs(L"suggest");
  const fs::path out = p.user_dir / L"s.txt";
  const std::wstring sug = L"/kaoke-suggest";
  int deploys = 0;
  CHECK(Act(p, {sug, L"ຂ້ອຍຮັກເຈົ້າ", out.wstring()}, &deploys) == kExitDone);
  CHECK(Get(out) == std::optional<std::string>("khj\n"));
  CHECK(Act(p, {sug, L"ສະບາຍດີຫຼາຍ", out.wstring()}, &deploys) == kExitDone);
  CHECK(Get(out) == std::optional<std::string>("sbdl\n"));
  CHECK(Act(p, {sug, L"ຂ້ອຍໄປ", out.wstring()}, &deploys) == kExitDone);
  CHECK(Get(out) == std::optional<std::string>("kp\nkb\n"));
  // Nothing to suggest: an empty file.
  CHECK(Act(p, {sug, L"xyz", out.wstring()}, &deploys) == kExitDone);
  CHECK(Get(out) == std::optional<std::string>(""));
  // It deploys nothing and writes only the out-file.
  CHECK(deploys == 0);
  CHECK(Names(p.user_dir) == std::vector<std::wstring>{L"s.txt"});
  // L2: a file at "<out>.tmp" is neither deleted nor written.
  Put(Plus(out, L".tmp"), "keep");
  CHECK(Act(p, {sug, L"ຂ້ອຍຮັກເຈົ້າ", out.wstring()}, &deploys) == kExitDone);
  CHECK(Get(out) == std::optional<std::string>("khj\n"));
  CHECK(Get(Plus(out, L".tmp")) == std::optional<std::string>("keep"));
  CHECK(Names(p.user_dir) ==
        (std::vector<std::wstring>{L"s.txt", L"s.txt.tmp"}));
  // An out-file in a missing folder: exit 1.
  CHECK(Act(p, {sug, L"ຂ້ອຍ", (p.user_dir / L"none" / L"x.txt").wstring()},
            &deploys) == kExitFailed);
  // No dictionary: exit 1.
  std::error_code ec;
  fs::remove(p.shared_dir / L"lao_karaoke.dict.yaml", ec);
  const fs::path out2 = p.user_dir / L"t.txt";
  CHECK(Act(p, {sug, L"ຂ້ອຍ", out2.wstring()}, &deploys) == kExitFailed);
  CHECK(!Exists(out2));
}

// ---- the settings window's logic (KaokeSettingsModel) ----

static bool Has(const std::wstring& text, const std::wstring& part) {
  return text.find(part) != std::wstring::npos;
}

static void test_window_title_and_labels() {
  // The literal compiles to the pinned text (en dash, Lao), whatever the
  // source encoding handling: R7 finds the window by it.
  CHECK(std::wstring(kSettingsTitle) ==
        L"Kaoke Typing \u2013 \u0e95\u0eb1\u0ec9\u0e87\u0e84\u0ec8\u0eb2");
  CHECK(std::wstring(kMessageTitle) != std::wstring(kSettingsTitle));
  CHECK(std::wstring(kColumnShortWord) ==
        L"\u0e84\u0eb3\u0eab\u0e8d\u0ecd\u0ec9 / Short word");
  CHECK(std::wstring(kColumnFullWord) ==
        L"\u0e84\u0eb3\u0ec0\u0e95\u0eb1\u0ea1 / Full word");
  CHECK(std::wstring(kDiscardChanges) ==
        L"\u0e96\u0eb4\u0ec9\u0ea1\u0e81\u0eb2\u0e99\u0e9b\u0ec8\u0ebd"
        L"\u0e99\u0ec1\u0e9b\u0e87\u0e9a\u0ecd? / Discard changes?");
}

static void test_window_load_states() {
  const fs::path dir = FreshDir(L"window-load");
  const fs::path custom = dir / L"lao_karaoke.custom.yaml";
  const fs::path phrase = dir / L"lao_karaoke_custom_phrase.txt";
  // No files: both usable, Space, an empty list.
  SettingsState s = LoadSettings(dir);
  CHECK(!s.custom.refused && !s.phrase.refused);
  CHECK(s.mode == SelectKey::kSpace && s.custom.bytes.empty());
  CHECK(s.phrases.has_value() && s.phrases->Entries().empty());
  CHECK(s.custom.path == custom && s.phrase.path == phrase);
  CHECK(RefusalStatus(s).empty());
  CHECK(Names(dir).empty());  // opening writes nothing
  // The file's mode.
  Put(custom, ApplySelectKey("# mine\n", SelectKey::kBoth).text);
  Put(phrase, "\xe0\xba\x82\xe0\xba\xad\xe0\xba\x8d\tkhoi\n");
  s = LoadSettings(dir);
  CHECK(!s.custom.refused && s.mode == SelectKey::kBoth);
  CHECK(s.phrases.has_value() && s.phrases->Entries().size() == 1);
  // R2: a custom file the editor does not understand: refused with a
  // reason; the phrase part still works.
  Put(custom, "patch: {\n");
  s = LoadSettings(dir);
  CHECK(s.custom.refused && !s.custom.reason.empty());
  CHECK(!s.phrase.refused && s.phrases.has_value());
  CHECK(Has(RefusalStatus(s), L"lao_karaoke.custom.yaml"));
  CHECK(!Has(RefusalStatus(s), L"lao_karaoke_custom_phrase.txt"));
  // Invalid UTF-8 and over the cap: refused.
  Put(custom, "patch:\n  \"menu/page_size\": \xff\n");
  s = LoadSettings(dir);
  CHECK(s.custom.refused && !s.custom.reason.empty());
  Put(custom, std::string(kMaxUserFileBytes + 1, '#'));
  s = LoadSettings(dir);
  CHECK(s.custom.refused && Has(s.custom.reason, L"4 MiB"));
  fs::remove(custom);
  // The phrase file: invalid UTF-8, over the cap, a folder in its place.
  Put(phrase, "\xff\tkhj\n");
  s = LoadSettings(dir);
  CHECK(s.phrase.refused && !s.phrases.has_value() && !s.custom.refused);
  CHECK(Has(RefusalStatus(s), L"lao_karaoke_custom_phrase.txt"));
  Put(phrase, std::string(kMaxUserFileBytes + 1, '#'));
  s = LoadSettings(dir);
  CHECK(s.phrase.refused && !s.phrases.has_value());
  fs::remove(phrase);
  std::error_code ec;
  fs::create_directories(phrase, ec);
  s = LoadSettings(dir);
  CHECK(s.phrase.refused && !s.phrases.has_value() && !s.phrase.reason.empty());
  fs::remove_all(phrase, ec);
}

static void test_window_build_changes() {
  const fs::path dir = FreshDir(L"window-build");
  const fs::path custom = dir / L"lao_karaoke.custom.yaml";
  // An unterminated last line: the same mode writes nothing (T4-c).
  Put(custom, "# mine");
  SettingsState s = LoadSettings(dir);
  std::vector<FileChange> ch{{custom, "stale"}};
  CHECK(BuildChanges(s, SelectKey::kSpace, s.phrases, &ch) && ch.empty());
  // A new mode: only the custom file.
  CHECK(BuildChanges(s, SelectKey::kEnter, s.phrases, &ch) && ch.size() == 1);
  CHECK(ch.size() == 1 && ch[0].path == custom &&
        ch[0].bytes == ApplySelectKey("# mine", SelectKey::kEnter).text);
  // A refused custom file is never in the changes, whatever the mode.
  Put(custom, "patch: {\n");
  s = LoadSettings(dir);
  CHECK(BuildChanges(s, SelectKey::kBoth, s.phrases, &ch) && ch.empty());
  // A refused phrase file is never in the changes either.
  fs::remove(custom);
  Put(dir / L"lao_karaoke_custom_phrase.txt", "\xff\n");
  s = LoadSettings(dir);
  std::optional<PhraseFile> edited = PhraseFile::Parse("");
  CHECK(edited.has_value() && edited->Add(L"ຂ້ອຍ", L"khoi"));
  CHECK(BuildChanges(s, SelectKey::kSpace, edited, &ch) && ch.empty());
}

// M6: Cancel, Esc and X ask only when Save would write something.
static void test_window_unsaved_changes() {
  const fs::path dir = FreshDir(L"window-unsaved");
  const fs::path custom = dir / L"lao_karaoke.custom.yaml";
  SettingsState s = LoadSettings(dir);
  // As opened: nothing unsaved.
  CHECK(!HasUnsavedChanges(s, s.mode, s.phrases));
  // Another mode, or another list, is unsaved.
  CHECK(HasUnsavedChanges(s, SelectKey::kEnter, s.phrases));
  CHECK(HasUnsavedChanges(s, SelectKey::kBoth, s.phrases));
  std::optional<PhraseFile> edited = s.phrases;
  CHECK(edited.has_value() && edited->Add(L"\u0e82\u0ead\u0e8d", L"khoi"));
  CHECK(HasUnsavedChanges(s, s.mode, edited));
  // Added then removed again: the same bytes, nothing unsaved.
  if (edited) {
    const auto entries = edited->Entries();
    CHECK(entries.size() == 1 && edited->Remove(entries.at(0)));
  }
  CHECK(!HasUnsavedChanges(s, s.mode, edited));
  // A refused custom file never counts, whatever the radio says.
  Put(custom, "patch: {\n");
  s = LoadSettings(dir);
  CHECK(s.custom.refused);
  CHECK(!HasUnsavedChanges(s, SelectKey::kEnter, s.phrases));
  // A file in Enter mode, still Enter: nothing unsaved; Space: unsaved.
  Put(custom, ApplySelectKey("", SelectKey::kEnter).text);
  s = LoadSettings(dir);
  CHECK(!s.custom.refused && s.mode == SelectKey::kEnter);
  CHECK(!HasUnsavedChanges(s, SelectKey::kEnter, s.phrases));
  CHECK(HasUnsavedChanges(s, SelectKey::kSpace, s.phrases));
}

static void test_window_save() {
  const fs::path dir = FreshDir(L"window-save");
  const fs::path custom = dir / L"lao_karaoke.custom.yaml";
  const fs::path phrase = dir / L"lao_karaoke_custom_phrase.txt";
  int deploys = 0;
  auto ok = [&deploys] {
    ++deploys;
    return true;
  };
  // Nothing changed: no write, no deploy, no file created.
  SettingsState s = LoadSettings(dir);
  CHECK(SaveSettings(s, s.mode, s.phrases, ok) == SettingsSave::kSaved);
  CHECK(deploys == 0 && Names(dir).empty());
  // A mode and a shortcut: both written, one deploy.
  std::optional<PhraseFile> edited = s.phrases;
  CHECK(edited->Add(L"ຂ້ອຍຮັກເຈົ້າ", L"khj"));
  CHECK(SaveSettings(s, SelectKey::kEnter, edited, ok) == SettingsSave::kSaved);
  CHECK(deploys == 1);
  CHECK(Get(custom) ==
        std::optional<std::string>(ApplySelectKey("", SelectKey::kEnter).text));
  CHECK(Get(phrase) == std::optional<std::string>(edited->Serialize()));
  // The deploy fails once: the files are put back.
  s = LoadSettings(dir);
  const std::string custom_before = *Get(custom);
  const std::string phrase_before = *Get(phrase);
  edited = s.phrases;
  CHECK(edited->Remove(edited->Entries().at(0)));
  int n = 0;
  CHECK(SaveSettings(s, SelectKey::kBoth, edited, [&n] { return ++n > 1; }) ==
        SettingsSave::kDeployFailedRestored);
  CHECK(Get(custom) == std::optional<std::string>(custom_before));
  CHECK(Get(phrase) == std::optional<std::string>(phrase_before));
  // Every deploy fails: kDeployBusyRestored (the files are still put back).
  CHECK(SaveSettings(s, SelectKey::kBoth, edited, [] { return false; }) ==
        SettingsSave::kDeployBusyRestored);
  CHECK(Get(custom) == std::optional<std::string>(custom_before));
  // Another program changed a file after the window read it: nothing is
  // written (not even the other file) and nothing deployed.
  Put(custom, "# changed by hand\n");
  deploys = 0;
  CHECK(SaveSettings(s, SelectKey::kBoth, edited, ok) ==
        SettingsSave::kChangedOnDisk);
  CHECK(deploys == 0);
  CHECK(Get(custom) == std::optional<std::string>("# changed by hand\n"));
  CHECK(Get(phrase) == std::optional<std::string>(phrase_before));
  // Deleted meanwhile counts as changed too.
  s = LoadSettings(dir);
  fs::remove(custom);
  CHECK(SaveSettings(s, SelectKey::kEnter, s.phrases, ok) ==
        SettingsSave::kChangedOnDisk);
  CHECK(!Exists(custom));
}

static void test_window_messages() {
  const fs::path user = L"C:\\Users\\u\\AppData\\Roaming\\KaokeTyping";
  const std::wstring restored =
      L"\u0e9a\u0eb1\u0e99\u0e97\u0eb6\u0e81\u0e9a\u0ecd\u0ec8\u0eaa\u0eb3"
      L"\u0ec0\u0ea5\u0eb1\u0e94, \u0ec4\u0e94\u0ec9\u0e84\u0eb7\u0e99"
      L"\u0e84\u0ec8\u0eb2\u0ec0\u0e81\u0ebb\u0ec8\u0eb2\u0ec1\u0ea5\u0ec9"
      L"\u0ea7 / Not saved; previous settings restored";
  CHECK(SaveFailureMessage(SettingsSave::kSaved, user).empty());
  CHECK(SaveFailureMessage(SettingsSave::kWriteFailed, user) == restored);
  CHECK(SaveFailureMessage(SettingsSave::kDeployFailedRestored, user) ==
        restored);
  // M1: a real restore failure does not claim the files are back; it names
  // the .bak and the folder.
  const std::wstring rf = SaveFailureMessage(SettingsSave::kRestoreFailed, user);
  CHECK(rf ==
        L"\u0e9a\u0eb1\u0e99\u0e97\u0eb6\u0e81\u0e9a\u0ecd\u0ec8\u0eaa\u0eb3"
        L"\u0ec0\u0ea5\u0eb1\u0e94 / Not saved; a file could not be restored"
        L"\r\n\r\nThe old file is kept as <name>.bak (for example "
        L"lao_karaoke.custom.yaml.bak) in this folder:\r\n\r\n" +
            user.wstring() +
            L"\r\n\r\nCopy it back over <name> by hand, then open Settings "
            L"again.");
  CHECK(!Has(rf, restored) && !Has(rf, L"busy"));
  // The deployer stayed busy: the files are back, not yet deployed.
  const std::wstring busy =
      SaveFailureMessage(SettingsSave::kDeployBusyRestored, user);
  CHECK(busy == restored +
                    L"\r\n\r\nThe files are back as they were, but the "
                    L"deployer is busy, so they are not applied yet. Wait a "
                    L"moment.\r\n\r\n\u0ea5\u0ead\u0e87\u0ec3\u0edd\u0ec8"
                    L"\u0ead\u0eb5\u0e81\u0e84\u0eb1\u0ec9\u0e87 / try again");
  CHECK(!Has(busy, L".bak") && !Has(busy, user.wstring()));
  CHECK(busy != rf);
  CHECK(!SaveFailureMessage(SettingsSave::kChangedOnDisk, user).empty());
  CHECK(!SaveFailureMessage(SettingsSave::kNotSaved, user).empty());
  CHECK(!Has(SaveFailureMessage(SettingsSave::kDeployFailedRestored, user),
             user.wstring()));
}

static void test_window_phrase_checks() {
  auto d = LoadMini();
  std::optional<PhraseFile> f =
      PhraseFile::Parse("\xe0\xba\x82\xe0\xba\xad\xe0\xba\x8d\tkhj\n");
  CHECK(f.has_value());
  if (!f) return;
  const std::vector<const Dictionary*> dicts{&d, nullptr};
  const std::wstring word = L"ຂ້ອຍຮັກເຈົ້າ";
  // Empty fields: OK disabled, nothing to say.
  PhraseCheck c = CheckPhrase(L"", L"", *f, std::nullopt, dicts);
  CHECK(!c.ok && PhraseCheckText(c, L"", L"").empty());
  // A plain new shortcut.
  c = CheckPhrase(word, L"khjj", *f, std::nullopt, dicts);
  CHECK(c.ok && !c.duplicate && !c.normal_spelling);
  CHECK(PhraseCheckText(c, word, L"khjj").empty());
  // R3: invalid input disables OK.
  c = CheckPhrase(word, L"KHJ", *f, std::nullopt, dicts);
  CHECK(!c.ok && c.code_error == InputError::kNotAz);
  CHECK(!PhraseCheckText(c, word, L"KHJ").empty());
  c = CheckPhrase(L"#x", L"khjj", *f, std::nullopt, dicts);
  CHECK(!c.ok && c.word_error == InputError::kLeadingHash);
  c = CheckPhrase(L"a\tb", L"khjj", *f, std::nullopt, dicts);
  CHECK(!c.ok && c.word_error == InputError::kControlChar);
  // A code another entry uses: a warning, OK stays enabled.
  c = CheckPhrase(word, L"khj", *f, std::nullopt, dicts);
  CHECK(c.ok && c.duplicate && !c.normal_spelling);
  const std::wstring dup = PhraseCheckText(c, word, L"khj");
  // The pinned texts, exactly (Task 6 brief).
  const std::wstring kDup =
      L"\u0e84\u0eb3\u0eab\u0e8d\u0ecd\u0ec9\u0e99\u0eb5\u0ec9\u0ea1"
      L"\u0eb5\u0ec1\u0ea5\u0ec9\u0ea7 / already used";
  const std::wstring kR4 =
      L"\u0e84\u0eb3\u0eab\u0e8d\u0ecd\u0ec9\u0e99\u0eb5\u0ec9\u0e81"
      L"\u0ebb\u0e87\u0e81\u0eb1\u0e9a\u0e81\u0eb2\u0e99\u0eaa\u0eb0"
      L"\u0e81\u0ebb\u0e94\u0e9b\u0ebb\u0e81\u0e81\u0eb0\u0e95\u0eb4 / "
      L"also a normal spelling \u2014 your shortcut will appear in its list";
  CHECK(dup == kDup);
  // ... but not when that entry is the one being edited.
  c = CheckPhrase(word, L"khj", *f, f->Entries().at(0).line, dicts);
  CHECK(c.ok && !c.duplicate);
  // R4: a dictionary code (spaces removed) warns; OK stays enabled.
  c = CheckPhrase(word, L"sabaidi", *f, std::nullopt, dicts);
  CHECK(c.ok && c.normal_spelling && !c.duplicate);
  const std::wstring r4 = PhraseCheckText(c, word, L"sabaidi");
  CHECK(r4 == kR4);
  // Both warnings at once: one line each.
  PhraseCheck both = c;
  both.duplicate = true;
  CHECK(PhraseCheckText(both, word, L"sabaidi") == kDup + L"\r\n" + kR4);
  CHECK(!Has(r4, word) && !Has(r4, L"sabaidi"));  // no user text in it
  // A dictionary that did not load gives no R4 warning.
  c = CheckPhrase(word, L"sabaidi", *f, std::nullopt, {nullptr, nullptr});
  CHECK(c.ok && !c.normal_spelling);
}

// F1: spaces around the Short word are dropped before it is checked.
static void test_window_trim_short_word() {
  CHECK(TrimShortWord(L"  khj ") == L"khj");
  CHECK(TrimShortWord(L"khj") == L"khj");
  CHECK(TrimShortWord(L"   ").empty());
  CHECK(TrimShortWord(L"").empty());
  CHECK(TrimShortWord(L" k h ") == L"k h");  // inner spaces stay (invalid)
  CHECK(TrimShortWord(L"\tkhj") == L"\tkhj");  // only U+0020 is trimmed
  CHECK(ValidateShortWord(TrimShortWord(L" khj  ")) == InputError::kNone);
  CHECK(ValidateShortWord(TrimShortWord(L" k h ")) != InputError::kNone);
}

static void test_window_auto_fill() {
  using Opt = std::optional<std::wstring>;
  // Add: auto-fill on, nothing typed yet.
  ShortWordAutoFill a(true, L"");
  CHECK(!a.user_owned());
  CHECK(a.SuggestionsChanged({L"khj"}) == Opt(L"khj"));
  CHECK(a.SuggestionsChanged({}) == Opt(L""));  // no suggestion: empty
  CHECK(a.SuggestionsChanged({L"kp", L"kb"}) == Opt(L"kp"));
  // The user types: the box is theirs while it is non-empty.
  a.UserEdited(L"abc");
  CHECK(a.user_owned());
  CHECK(a.SuggestionsChanged({L"khj"}) == std::nullopt);
  CHECK(a.AutoFillChanged(false) == std::nullopt);
  CHECK(a.AutoFillChanged(true) == std::nullopt);
  a.UserEdited(L"");
  CHECK(!a.user_owned());
  CHECK(a.SuggestionsChanged({L"khj"}) == Opt(L"khj"));
  // Unchecking takes the suggestion out of the box (it stays in the list);
  // while unchecked nothing is filled in; checking again fills it in.
  CHECK(a.AutoFillChanged(false) == Opt(L""));
  CHECK(!a.auto_fill());
  CHECK(a.SuggestionsChanged({L"kp"}) == std::nullopt);
  CHECK(a.AutoFillChanged(true) == Opt(L"kp"));
  // Auto-fill off from the start.
  ShortWordAutoFill off(false, L"");
  CHECK(off.SuggestionsChanged({L"khj"}) == std::nullopt);
  // Edit: the entry's code is the user's own.
  ShortWordAutoFill edit(true, L"khj");
  CHECK(edit.user_owned());
  CHECK(edit.SuggestionsChanged({L"kp"}) == std::nullopt);
}

// ---- fonts (owner request) ----

static bool RunsAre(const std::vector<ScriptRun>& runs,
                    const std::vector<std::pair<std::wstring, bool>>& want) {
  if (runs.size() != want.size())
    return false;
  for (size_t i = 0; i < runs.size(); ++i) {
    if (runs[i].text != want[i].first || runs[i].lao != want[i].second)
      return false;
  }
  return true;
}

static void test_window_script_runs() {
  using R = std::vector<std::pair<std::wstring, bool>>;
  // Mixed labels: the Lao words, then " / English".
  CHECK(RunsAre(SplitScriptRuns(L"ປຸ່ມເລືອກຄຳ / Select key"),
                R{{L"ປຸ່ມເລືອກຄຳ", true}, {L" / Select key", false}}));
  CHECK(RunsAre(SplitScriptRuns(L"ຮູບແບບ / Style\u2026"),
                R{{L"ຮູບແບບ", true}, {L" / Style\u2026", false}}));
  CHECK(RunsAre(SplitScriptRuns(L"ຖິ້ມການປ່ຽນແປງບໍ? / Discard changes?"),
                R{{L"ຖິ້ມການປ່ຽນແປງບໍ", true},
                  {L"? / Discard changes?", false}}));
  // Pure Lao, pure Latin (digits, "/", "–" are not Lao).
  CHECK(RunsAre(SplitScriptRuns(L"ຕົກລົງ"), R{{L"ຕົກລົງ", true}}));
  CHECK(RunsAre(SplitScriptRuns(L"Select key"), R{{L"Select key", false}}));
  CHECK(RunsAre(SplitScriptRuns(L"Kaoke Typing 2.0 \u2013 x/y"),
                R{{L"Kaoke Typing 2.0 \u2013 x/y", false}}));
  // Lao vowels and tone marks stay with their base (ກ + ່ + າ).
  CHECK(RunsAre(SplitScriptRuns(L"ab\u0E81\u0EC8\u0EB2cd"),
                R{{L"ab", false}, {L"\u0E81\u0EC8\u0EB2", true},
                  {L"cd", false}}));
  CHECK(RunsAre(SplitScriptRuns(L"\u0EC8"), R{{L"\u0EC8", true}}));
  // A combining mark goes with the character before it.
  CHECK(RunsAre(SplitScriptRuns(L"\u0E81\u0301x"),
                R{{L"\u0E81\u0301", true}, {L"x", false}}));
  CHECK(RunsAre(SplitScriptRuns(L"e\u0301\u0E81"),
                R{{L"e\u0301", false}, {L"\u0E81", true}}));
  // Spaces and punctuation between Lao words stay in the Lao run...
  CHECK(RunsAre(SplitScriptRuns(L"ຕາຕະລາງ ພະຍັນຊະນະ ແລະ ຕົວສະກົດ"),
                R{{L"ຕາຕະລາງ ພະຍັນຊະນະ ແລະ ຕົວສະກົດ", true}}));
  CHECK(RunsAre(SplitScriptRuns(L"ບັນທຶກບໍ່ສຳເລັດ, ໄດ້ຄືນ"),
                R{{L"ບັນທຶກບໍ່ສຳເລັດ, ໄດ້ຄືນ", true}}));
  // ...but not at either end, nor next to Latin or digits.
  CHECK(RunsAre(SplitScriptRuns(L" \u0E81 "),
                R{{L" ", false}, {L"\u0E81", true}, {L" ", false}}));
  CHECK(RunsAre(SplitScriptRuns(L"\u0E81 1 \u0E81"),
                R{{L"\u0E81", true}, {L" 1 ", false}, {L"\u0E81", true}}));
  CHECK(RunsAre(SplitScriptRuns(L"Full ຄຳ"),
                R{{L"Full ", false}, {L"ຄຳ", true}}));
  // Lao digits are Lao.
  CHECK(RunsAre(SplitScriptRuns(L"\u0ED1\u0ED2"), R{{L"\u0ED1\u0ED2", true}}));
  // The empty string has no run.
  CHECK(SplitScriptRuns(L"").empty());
  // The runs together are the text, and neighbours differ.
  const std::wstring status = kLoadFailedStatus;
  std::wstring joined;
  const std::vector<ScriptRun> runs = SplitScriptRuns(kDiscardChanges);
  for (size_t i = 0; i < runs.size(); ++i) {
    joined += runs[i].text;
    CHECK(!runs[i].text.empty());
    if (i > 0)
      CHECK(runs[i].lao != runs[i - 1].lao);
  }
  CHECK(joined == kDiscardChanges);
  CHECK(RunsAre(SplitScriptRuns(status), R{{status, false}}));
}

static void test_window_break_before() {
  CHECK(CanBreakBefore(L"", 0));
  CHECK(CanBreakBefore(L"ab", 0));
  CHECK(CanBreakBefore(L"ab", 1));
  CHECK(CanBreakBefore(L"ab", 2));
  CHECK(CanBreakBefore(L"\u0E81\u0E82", 1));
  CHECK(!CanBreakBefore(L"\u0E81\u0EC8\u0EB2", 1));  // tone mark
  CHECK(!CanBreakBefore(L"\u0E81\u0EC8\u0EB2", 2));  // vowel sign aa
  CHECK(!CanBreakBefore(L"\u0E84\u0EB3", 1));        // sign am
  CHECK(!CanBreakBefore(L"\u0EC0\u0E81", 1));        // after prefix vowel e
  CHECK(!CanBreakBefore(L"e\u0301", 1));
  CHECK(!CanBreakBefore(L"\xD83D\xDE00", 1));  // a surrogate pair
}

static void test_window_pick_font() {
  const std::vector<std::wstring> lao(std::begin(kLaoFontChain),
                                      std::end(kLaoFontChain));
  const std::vector<std::wstring> latin(std::begin(kLatinFontChain),
                                        std::end(kLatinFontChain));
  CHECK(lao == Words({L"Phetsarath OT", L"Saysettha OT", L"Leelawadee UI"}));
  CHECK(latin == Words({L"Times New Roman", L"Segoe UI"}));
  CHECK(PickFont({L"Arial", L"Leelawadee UI", L"Phetsarath OT"}, lao) ==
        L"Phetsarath OT");
  CHECK(PickFont({L"PHETSARATH OT"}, lao) == L"Phetsarath OT");
  // Not installed: the next of the chain.
  CHECK(PickFont({L"Leelawadee UI", L"Saysettha OT"}, lao) ==
        L"Saysettha OT");
  CHECK(PickFont({L"Arial", L"leelawadee ui"}, lao) == L"Leelawadee UI");
  CHECK(PickFont({L"Phetsarath"}, lao) == L"Leelawadee UI");  // another family
  CHECK(PickFont({}, lao) == L"Leelawadee UI");
  CHECK(PickFont({L"Segoe UI", L"Times New Roman"}, latin) ==
        L"Times New Roman");
  CHECK(PickFont({L"Segoe UI"}, latin) == L"Segoe UI");
  CHECK(PickFont({L"Arial"}, {}).empty());
}

static void test_window_scale_font_height() {
  // Phetsarath OT's ກ is 1140 units high, Leelawadee UI's 1053 (2048 per
  // em): 9 pt at 96, 120, 144 and 192 DPI.
  CHECK(ScaleFontHeight(-12, 1053, 1140) == -11);
  CHECK(ScaleFontHeight(-15, 1053, 1140) == -14);
  CHECK(ScaleFontHeight(-18, 1053, 1140) == -17);
  CHECK(ScaleFontHeight(-24, 1053, 1140) == -22);
  CHECK(ScaleFontHeight(-12, 1053, 1053) == -12);
  CHECK(ScaleFontHeight(12, 1053, 1140) == 11);
  CHECK(ScaleFontHeight(-12, 0, 1140) == -12);
  CHECK(ScaleFontHeight(-12, 1053, 0) == -12);
  CHECK(ScaleFontHeight(-12, -5, 10) == -12);
  CHECK(ScaleFontHeight(-1, 1, 100) == -1);  // never 0
  CHECK(ScaleFontHeight(0, 5, 3) == 0);
}

int wmain(int argc, wchar_t** argv) {
  if (argc < 2) {
    std::printf("usage: TestKaokeSettings <repo-root>\n");
    return 2;
  }
  g_root = std::filesystem::path(argv[1]);
  test_suggest_basic();
  test_suggest_longest_match();
  test_suggest_single_word();
  test_suggest_alternates();
  test_suggest_unknown_part_gives_nothing();
  test_suggest_spaces_skipped();
  test_suggest_cap();
  test_dict_weight_order();
  test_dict_has_joined_code();
  test_dict_load_missing();
  test_dict_load_invalid_utf8();
  test_suggest_too_long_gives_nothing();
  test_suggest_max_one();
  test_real_dictionary();
  test_dict_crlf_bom();
  test_validate_short();
  test_validate_full();
  test_phrase_file_round_trip_and_minimal_edits();
  test_phrase_invalid_utf8();
  test_phrase_duplicates();
  test_phrase_empty_file();
  test_phrase_entry_edges();
  test_phrase_validated_words_are_listed();
  test_phrase_hash_rows();
  test_phrase_stale_and_invalid_edits();
  test_phrase_terminators();
  test_yaml_goldens();
  test_yaml_preserves_user_content();
  test_yaml_idempotent();
  test_yaml_crlf_bom();
  test_yaml_indent_4();
  test_yaml_refuses();
  test_yaml_read_mode();
  test_yaml_key_spellings();
  test_yaml_items_at_key_indent();
  test_yaml_comments_and_block_scalars();
  test_yaml_no_patch_and_unterminated();
  test_yaml_line_endings();
  test_yaml_documented_behaviour();
  test_yaml_quoted_flow_items();
  test_save_writes_atomically();
  test_save_restores_on_deploy_failure();
  test_save_no_second_deploy_after_failed_restore();
  test_save_failed_undo_is_restore_failed();
  test_write_file_atomic_unique();
  test_save_bumps_write_time();
  test_save_absent_file_removed_on_failure();
  test_save_skips_unchanged();
  test_save_write_failure_undoes();
  test_read_file_capped();
  test_action_bad_arguments();
  test_action_select_key();
  test_action_add_phrase();
  test_action_suggest();
  test_window_title_and_labels();
  test_window_load_states();
  test_window_build_changes();
  test_window_unsaved_changes();
  test_window_save();
  test_window_messages();
  test_window_phrase_checks();
  test_window_trim_short_word();
  test_window_auto_fill();
  test_window_script_runs();
  test_window_break_before();
  test_window_pick_font();
  test_window_scale_font_height();
  {
    std::error_code ec;
    fs::remove_all(fs::temp_directory_path(ec) /
                       (L"kaoke-settings-test-" +
                        std::to_wstring(::GetCurrentProcessId())),
                   ec);
  }
  if (g_failures) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("all tests passed\n");
  return 0;
}
