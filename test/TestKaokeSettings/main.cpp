// Unit tests for the Kaoke settings core. Run: TestKaokeSettings.exe <repo-root>
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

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
  if (g_failures) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("all tests passed\n");
  return 0;
}
