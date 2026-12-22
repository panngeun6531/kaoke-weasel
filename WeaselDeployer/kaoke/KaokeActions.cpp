#include "KaokeActions.h"

#include "KaokePhraseFile.h"
#include "KaokeSave.h"
#include "KaokeSelectKey.h"
#include "KaokeSuggest.h"
#include "KaokeUtf8.h"

#include <optional>
#include <string>
#include <utility>

namespace kaoke::settings {

namespace {

constexpr wchar_t kCustomYaml[] = L"lao_karaoke.custom.yaml";
constexpr wchar_t kPhraseTxt[] = L"lao_karaoke_custom_phrase.txt";
constexpr wchar_t kDictYaml[] = L"lao_karaoke.dict.yaml";

int ExitCodeOf(SaveOutcome outcome) {
  return outcome == SaveOutcome::kSaved ? kExitDone : kExitFailed;
}

// A user file's bytes, or "" if it is absent. On failure nullopt, and
// `*code` is the exit code: 3 if the file is too big, 1 if unreadable.
std::optional<std::string> ReadUserFile(const std::filesystem::path& path,
                                        int* code) {
  std::string bytes;
  switch (ReadFileCapped(path, kMaxUserFileBytes, &bytes)) {
    case ReadStatus::kOk:
      return std::optional<std::string>(std::move(bytes));
    case ReadStatus::kAbsent:
      return std::optional<std::string>(std::string());
    case ReadStatus::kTooBig:
      *code = kExitRefused;
      return std::nullopt;
    default:
      *code = kExitFailed;
      return std::nullopt;
  }
}

std::optional<SelectKey> ParseMode(const std::wstring& arg) {
  if (arg == L"space") return SelectKey::kSpace;
  if (arg == L"enter") return SelectKey::kEnter;
  if (arg == L"both") return SelectKey::kBoth;
  return std::nullopt;
}

// /kaoke-suggest <full-word> <out-file>: the suggestions, one per line, as
// UTF-8 without BOM, into the out-file only (through a uniquely named
// temporary file next to it). No deploy.
int Suggest(const std::wstring& word, const std::wstring& out_arg,
            const ActionPaths& paths) {
  if (ValidateFullWord(word) != InputError::kNone) return kExitBadInput;
  if (out_arg.empty()) return kExitBadInput;
  const std::filesystem::path out(out_arg);
  if (!out.is_absolute()) return kExitBadInput;
  // R10: an absolute path under the install folder.
  const std::optional<Dictionary> dict =
      Dictionary::Load(paths.shared_dir / kDictYaml);
  if (!dict) return kExitFailed;
  std::string text;
  for (const std::wstring& s : SuggestShortWords(*dict, word)) {
    std::string utf8;
    if (!EncodeUtf8Strict(s, &utf8)) return kExitFailed;
    text += utf8;
    text += '\n';
  }
  // R8: only the out-file is written; its temporary file has a unique name
  // and no other file is deleted.
  return WriteFileAtomicUnique(out, text) ? kExitDone : kExitFailed;
}

// /kaoke-select-key space|enter|both
int SelectKeyAction(const std::wstring& mode_arg, const ActionPaths& paths,
                    const std::function<bool()>& deploy) {
  const std::optional<SelectKey> mode = ParseMode(mode_arg);
  if (!mode) return kExitBadInput;
  const std::filesystem::path path = paths.user_dir / kCustomYaml;
  int code = kExitFailed;
  const std::optional<std::string> current = ReadUserFile(path, &code);
  if (!current) return code;
  const YamlEdit edit = ApplySelectKey(*current, *mode);
  if (edit.refused) return kExitRefused;
  // The same bytes (e.g. Space and no file): no change, so no write (the
  // file is not created) and no deploy.
  std::vector<FileChange> changes;
  if (edit.text != *current) changes.push_back(FileChange{path, edit.text});
  return ExitCodeOf(SaveAndDeploy(changes, deploy));
}

// /kaoke-add-phrase <code> <full-word>
int AddPhrase(const std::wstring& code, const std::wstring& word,
              const ActionPaths& paths, const std::function<bool()>& deploy) {
  if (ValidateShortWord(code) != InputError::kNone ||
      ValidateFullWord(word) != InputError::kNone)
    return kExitBadInput;
  const std::filesystem::path path = paths.user_dir / kPhraseTxt;
  int rc = kExitFailed;
  const std::optional<std::string> current = ReadUserFile(path, &rc);
  if (!current) return rc;
  std::optional<PhraseFile> file = PhraseFile::Parse(*current);
  if (!file) return kExitRefused;  // not valid UTF-8 (R2)
  if (!file->Add(word, code)) return kExitBadInput;
  std::vector<FileChange> changes;
  changes.push_back(FileChange{path, file->Serialize()});
  return ExitCodeOf(SaveAndDeploy(changes, deploy));
}

}  // namespace

int RunSettingsAction(const std::vector<std::wstring>& args,
                      const ActionPaths& paths,
                      const std::function<bool()>& deploy) noexcept {
  try {
    if (args.empty()) return kExitBadInput;
    const std::wstring& action = args[0];
    if (action == L"/kaoke-suggest" && args.size() == 3)
      return Suggest(args[1], args[2], paths);
    if (action == L"/kaoke-select-key" && args.size() == 2)
      return SelectKeyAction(args[1], paths, deploy);
    if (action == L"/kaoke-add-phrase" && args.size() == 3)
      return AddPhrase(args[1], args[2], paths, deploy);
    return kExitBadInput;
  } catch (...) {
    // Only before a save starts: SaveAndDeploy never throws.
    return kExitFailed;
  }
}

}  // namespace kaoke::settings
