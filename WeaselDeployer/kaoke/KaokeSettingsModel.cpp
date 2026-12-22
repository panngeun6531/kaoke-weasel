#include "KaokeSettingsModel.h"

#include "KaokeActions.h"
#include "KaokeSave.h"

#include <initializer_list>
#include <utility>

namespace kaoke::settings {

namespace {

constexpr wchar_t kNotSavedRestored[] =
    L"ບັນທຶກບໍ່ສຳເລັດ, ໄດ້ຄືນຄ່າເກົ່າແລ້ວ / Not saved; previous settings "
    L"restored";
constexpr wchar_t kTryAgain[] = L"ລອງໃໝ່ອີກຄັ້ງ / try again";
constexpr wchar_t kNotSavedFile[] =
    L"ບັນທຶກບໍ່ສຳເລັດ / Not saved; a file could not be restored";
constexpr wchar_t kAlreadyUsed[] = L"ຄຳຫຍໍ້ນີ້ມີແລ້ວ / already used";
constexpr wchar_t kNormalSpelling[] =
    L"ຄຳຫຍໍ້ນີ້ກົງກັບການສະກົດປົກກະຕິ / also a normal spelling — your "
    L"shortcut will appear in its list";

// Marks `file` refused with `reason`. Never throws (an unset reason is
// still a refusal).
void Refuse(UserFile* file, std::wstring_view reason) noexcept {
  file->refused = true;
  file->bytes.clear();
  try {
    file->reason.assign(reason.data(), reason.size());
  } catch (...) {
    file->reason.clear();
  }
}

// Reads file->path into file->bytes (ReadUserFile: the 4 MiB cap, an absent
// file is ""). False, and the file refused, on failure.
bool ReadInto(UserFile* file) {
  int code = kExitFailed;
  std::optional<std::string> bytes = ReadUserFile(file->path, &code);
  if (!bytes) {
    Refuse(file, code == kExitRefused ? L"the file is over 4 MiB"
                                      : L"the file cannot be read");
    return false;
  }
  file->bytes = std::move(*bytes);
  return true;
}

const wchar_t* WordErrorText(InputError e) {
  switch (e) {
    case InputError::kNone:
    case InputError::kEmpty:
      return nullptr;
    case InputError::kTooLong:
      return L"Full word: at most 100 characters";
    case InputError::kControlChar:
      return L"Full word: no tab, new line or other control character";
    case InputError::kEdgeSpace:
      return L"Full word: no space at the start or the end";
    case InputError::kLeadingHash:
      return L"Full word: it cannot start with #";
    default:
      return L"Full word: it has a character that cannot be saved";
  }
}

const wchar_t* CodeErrorText(InputError e) {
  switch (e) {
    case InputError::kNone:
    case InputError::kEmpty:
      return nullptr;
    case InputError::kTooLong:
      return L"Short word: at most 32 letters";
    default:
      return L"Short word: only the letters a–z (lower case)";
  }
}

}  // namespace

SettingsState LoadSettings(const std::filesystem::path& user_dir) noexcept {
  SettingsState state;
  try {
    state.custom.path = user_dir / kCustomYaml;
    state.phrase.path = user_dir / kPhraseTxt;
    if (ReadInto(&state.custom)) {
      const std::optional<SelectKey> mode = ReadSelectKey(state.custom.bytes);
      if (mode) {
        state.mode = *mode;
      } else {
        // ReadSelectKey gives no reason; ApplySelectKey refuses the same
        // files and says why.
        const YamlEdit probe =
            ApplySelectKey(state.custom.bytes, SelectKey::kSpace);
        Refuse(&state.custom,
               probe.refused && !probe.reason.empty()
                   ? std::wstring_view(probe.reason)
                   : std::wstring_view(
                         L"the select-key lines in the file match no mode"));
      }
    }
    if (ReadInto(&state.phrase)) {
      state.phrases = PhraseFile::Parse(state.phrase.bytes);
      if (!state.phrases) Refuse(&state.phrase, L"the file is not valid UTF-8");
    }
  } catch (...) {
    state.phrases.reset();
    Refuse(&state.custom, L"out of memory");
    Refuse(&state.phrase, L"out of memory");
  }
  return state;
}

std::wstring RefusalStatus(const SettingsState& state) {
  std::wstring out;
  for (const UserFile* f : {&state.custom, &state.phrase}) {
    if (!f->refused) continue;
    if (!out.empty()) out += L"\r\n";
    out += f->path.filename().wstring();
    out += L": ";
    out += f->reason.empty() ? std::wstring(L"not understood") : f->reason;
    out += L" (not changed)";
  }
  return out;
}

bool BuildChanges(const SettingsState& state, SelectKey mode,
                  const std::optional<PhraseFile>& phrases,
                  std::vector<FileChange>* out) noexcept {
  try {
    out->clear();
    if (!state.custom.refused && mode != state.mode) {
      YamlEdit edit = ApplySelectKey(state.custom.bytes, mode);
      if (edit.refused) {
        out->clear();
        return false;
      }
      if (edit.text != state.custom.bytes)
        out->push_back(FileChange{state.custom.path, std::move(edit.text)});
    }
    if (!state.phrase.refused && state.phrases && phrases) {
      std::string bytes = phrases->Serialize();
      if (bytes != state.phrase.bytes)
        out->push_back(FileChange{state.phrase.path, std::move(bytes)});
    }
    return true;
  } catch (...) {
    out->clear();
    return false;
  }
}

bool HasUnsavedChanges(const SettingsState& state, SelectKey mode,
                       const std::optional<PhraseFile>& phrases) noexcept {
  std::vector<FileChange> changes;
  return BuildChanges(state, mode, phrases, &changes) && !changes.empty();
}

SettingsSave SaveSettings(const SettingsState& state, SelectKey mode,
                          const std::optional<PhraseFile>& phrases,
                          const std::function<bool()>& deploy) noexcept {
  try {
    std::vector<FileChange> changes;
    if (!BuildChanges(state, mode, phrases, &changes))
      return SettingsSave::kNotSaved;
    // Never overwrite what another program (or a second window) wrote after
    // this window read the file.
    for (const FileChange& change : changes) {
      const std::string& read_then = change.path == state.custom.path
                                         ? state.custom.bytes
                                         : state.phrase.bytes;
      int code = kExitFailed;
      const std::optional<std::string> now = ReadUserFile(change.path, &code);
      if (!now || *now != read_then) return SettingsSave::kChangedOnDisk;
    }
    switch (SaveAndDeploy(changes, deploy)) {
      case SaveOutcome::kSaved:
        return SettingsSave::kSaved;
      case SaveOutcome::kWriteFailed:
        return SettingsSave::kWriteFailed;
      case SaveOutcome::kDeployFailedRestored:
        return SettingsSave::kDeployFailedRestored;
      case SaveOutcome::kDeployBusyRestored:
        return SettingsSave::kDeployBusyRestored;
      default:
        return SettingsSave::kRestoreFailed;
    }
  } catch (...) {
    return SettingsSave::kNotSaved;
  }
}

std::wstring SaveFailureMessage(SettingsSave result,
                                const std::filesystem::path& user_dir) {
  switch (result) {
    case SettingsSave::kSaved:
      return std::wstring();
    case SettingsSave::kWriteFailed:
    case SettingsSave::kDeployFailedRestored:
      return kNotSavedRestored;
    case SettingsSave::kDeployBusyRestored:
      return std::wstring(kNotSavedRestored) + L"\r\n\r\n" +
             L"The files are back as they were, but the deployer is busy, "
             L"so they are not applied yet. Wait a moment." +
             L"\r\n\r\n" + kTryAgain;
    case SettingsSave::kRestoreFailed:
      return std::wstring(kNotSavedFile) + L"\r\n\r\n" +
             L"The old file is kept as <name>.bak (for example "
             L"lao_karaoke.custom.yaml.bak) in this folder:" + L"\r\n\r\n" +
             user_dir.wstring() + L"\r\n\r\n" +
             L"Copy it back over <name> by hand, then open Settings again.";
    case SettingsSave::kChangedOnDisk:
      return L"Not saved: a settings file was changed by another program "
             L"(or cannot be read) after this window opened. Nothing was "
             L"written. Close this window and open Settings again.";
    default:
      return L"Not saved: the change could not be made. Nothing was "
             L"written.";
  }
}

PhraseCheck CheckPhrase(std::wstring_view word, std::wstring_view code,
                        const PhraseFile& phrases,
                        std::optional<size_t> except_line,
                        const std::vector<const Dictionary*>& dicts) {
  PhraseCheck check;
  check.word_error = ValidateFullWord(word);
  check.code_error = ValidateShortWord(code);
  check.ok = check.word_error == InputError::kNone &&
             check.code_error == InputError::kNone;
  if (check.code_error == InputError::kNone) {
    check.duplicate = !phrases.DuplicateCodes(code, except_line).empty();
    for (const Dictionary* dict : dicts) {
      if (dict != nullptr && dict->HasJoinedCode(code)) {
        check.normal_spelling = true;
        break;
      }
    }
  }
  return check;
}

std::wstring TrimShortWord(std::wstring_view text) {
  const size_t first = text.find_first_not_of(L' ');
  if (first == std::wstring_view::npos) return std::wstring();
  const size_t last = text.find_last_not_of(L' ');
  return std::wstring(text.substr(first, last - first + 1));
}

// ---- fonts ----

namespace {

enum class CharKind { kLao, kNeutral, kMark, kOther };

CharKind KindOf(wchar_t c) {
  if (c >= 0x0E80 && c <= 0x0EFF)
    return CharKind::kLao;
  if ((c >= 0x0300 && c <= 0x036F) || c == 0x200C || c == 0x200D)
    return CharKind::kMark;
  if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x00A0 ||
      c == 0x200B)
    return CharKind::kNeutral;
  // ASCII punctuation.
  if ((c >= 0x21 && c <= 0x2F) || (c >= 0x3A && c <= 0x40) ||
      (c >= 0x5B && c <= 0x60) || (c >= 0x7B && c <= 0x7E))
    return CharKind::kNeutral;
  // Dashes, quotation marks, bullets, the ellipsis; guillemets.
  if ((c >= 0x2010 && c <= 0x2027) || c == 0x00AB || c == 0x00BB)
    return CharKind::kNeutral;
  return CharKind::kOther;
}

wchar_t AsciiLower(wchar_t c) {
  return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c - L'A' + L'a') : c;
}

bool SameFontName(std::wstring_view a, std::wstring_view b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (AsciiLower(a[i]) != AsciiLower(b[i]))
      return false;
  }
  return true;
}

}  // namespace

std::vector<ScriptRun> SplitScriptRuns(std::wstring_view text) {
  const size_t n = text.size();
  // A mark takes the kind of the character before it.
  std::vector<CharKind> kind(n, CharKind::kOther);
  for (size_t i = 0; i < n; ++i) {
    kind[i] = KindOf(text[i]);
    if (kind[i] == CharKind::kMark)
      kind[i] = i > 0 ? kind[i - 1] : CharKind::kOther;
  }
  // Spaces and punctuation are Lao only between two Lao characters.
  std::vector<bool> lao(n, false);
  size_t i = 0;
  while (i < n) {
    if (kind[i] != CharKind::kNeutral) {
      lao[i] = kind[i] == CharKind::kLao;
      ++i;
      continue;
    }
    size_t end = i;
    while (end < n && kind[end] == CharKind::kNeutral)
      ++end;
    const bool between = i > 0 && kind[i - 1] == CharKind::kLao && end < n &&
                         kind[end] == CharKind::kLao;
    for (size_t j = i; j < end; ++j)
      lao[j] = between;
    i = end;
  }
  std::vector<ScriptRun> runs;
  for (size_t k = 0; k < n; ++k) {
    if (runs.empty() || runs.back().lao != lao[k])
      runs.push_back(ScriptRun{std::wstring(), lao[k]});
    runs.back().text.push_back(text[k]);
  }
  return runs;
}

bool CanBreakBefore(std::wstring_view text, size_t i) {
  if (i == 0 || i >= text.size())
    return true;
  const wchar_t c = text[i];
  const wchar_t before = text[i - 1];
  // Lao dependent vowels, signs and tone marks follow their consonant.
  if ((c >= 0x0EB0 && c <= 0x0EBC) || (c >= 0x0EC8 && c <= 0x0ECE))
    return false;
  if ((c >= 0x0300 && c <= 0x036F) || c == 0x200C || c == 0x200D)
    return false;
  // A Lao prefix vowel (ເ ແ ໂ ໃ ໄ) goes before its consonant.
  if (before >= 0x0EC0 && before <= 0x0EC4)
    return false;
  if (c >= 0xDC00 && c <= 0xDFFF && before >= 0xD800 && before <= 0xDBFF)
    return false;
  return true;
}

std::wstring PickFont(const std::vector<std::wstring>& installed,
                      const std::vector<std::wstring>& chain) {
  for (const std::wstring& name : chain) {
    for (const std::wstring& have : installed) {
      if (SameFontName(name, have))
        return name;
    }
  }
  return chain.empty() ? std::wstring() : chain.back();
}

int ScaleFontHeight(int height, int reference_ink, int font_ink) {
  if (reference_ink <= 0 || font_ink <= 0 || height == 0)
    return height;
  const long long magnitude =
      (static_cast<long long>(height < 0 ? -static_cast<long long>(height)
                                         : height) *
           reference_ink +
       font_ink / 2) /
      font_ink;
  const long long scaled = magnitude == 0 ? 1 : magnitude;
  return static_cast<int>(height < 0 ? -scaled : scaled);
}

std::wstring PhraseCheckText(const PhraseCheck& check, std::wstring_view word,
                             std::wstring_view code) {
  std::wstring out;
  auto add = [&out](const wchar_t* line) {
    if (line == nullptr) return;
    if (!out.empty()) out += L"\r\n";
    out += line;
  };
  if (!word.empty()) add(WordErrorText(check.word_error));
  if (!code.empty()) add(CodeErrorText(check.code_error));
  if (check.duplicate) add(kAlreadyUsed);
  if (check.normal_spelling) add(kNormalSpelling);
  return out;
}

ShortWordAutoFill::ShortWordAutoFill(bool auto_fill,
                                     std::wstring_view initial_code)
    : auto_fill_(auto_fill), user_owned_(!initial_code.empty()) {}

std::optional<std::wstring> ShortWordAutoFill::SuggestionsChanged(
    const std::vector<std::wstring>& suggestions) {
  first_ = suggestions.empty() ? std::wstring() : suggestions.front();
  if (!auto_fill_ || user_owned_) return std::nullopt;
  return first_;
}

void ShortWordAutoFill::UserEdited(std::wstring_view text) {
  user_owned_ = !text.empty();
}

std::optional<std::wstring> ShortWordAutoFill::AutoFillChanged(bool checked) {
  auto_fill_ = checked;
  if (user_owned_) return std::nullopt;
  return checked ? first_ : std::wstring();
}

}  // namespace kaoke::settings
