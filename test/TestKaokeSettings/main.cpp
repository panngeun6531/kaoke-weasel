// Unit tests for the Kaoke settings core. Run: TestKaokeSettings.exe <repo-root>
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "../../WeaselDeployer/kaoke/KaokePhraseFile.h"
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
  CHECK(ValidateFullWord(L"#a") == InputError::kInvalidChar);
  CHECK(ValidateFullWord(L"a#") == InputError::kNone);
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
  test_phrase_stale_and_invalid_edits();
  test_phrase_terminators();
  if (g_failures) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("all tests passed\n");
  return 0;
}
