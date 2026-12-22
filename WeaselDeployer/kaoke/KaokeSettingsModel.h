// The logic of the Kaoke settings window (KaokeSettingsDialog,
// KaokePhraseDialog) without the window: opening the user files (R2), the
// phrase dialog's checks and Short word auto-fill, saving (R1) and the texts
// the window shows. Pure C++17 (no ATL/WTL, no librime, no <windows.h>), so
// the unit tests run it.
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "KaokePhraseFile.h"
#include "KaokeSave.h"
#include "KaokeSelectKey.h"
#include "KaokeSuggest.h"

namespace kaoke::settings {

// The settings window's title. A second Settings start finds the open
// window by it (R7), so no other window of KaokeDeployer.exe may use it.
constexpr wchar_t kSettingsTitle[] = L"Kaoke Typing – ຕັ້ງຄ່າ";
// The caption of the window's message boxes and of the phrase dialog's
// owner-less errors: not kSettingsTitle (R7 looks for that one).
constexpr wchar_t kMessageTitle[] = L"Kaoke Typing";

// The status line when the window could not even read its files (out of
// memory): everything is disabled and nothing will be written.
constexpr wchar_t kLoadFailedStatus[] =
    L"The settings files could not be read (out of memory). Nothing will be "
    L"changed; close this window and open Settings again.";

// M6: asked (Yes/No) when Cancel, Esc or the window's X would drop
// unsaved changes.
constexpr wchar_t kDiscardChanges[] =
    L"ຖິ້ມການປ່ຽນແປງບໍ? / Discard changes?";

// The list view's column headings.
constexpr wchar_t kColumnShortWord[] = L"ຄຳຫຍໍ້ / Short word";
constexpr wchar_t kColumnFullWord[] = L"ຄຳເຕັມ / Full word";

// One user file as the window read it when it opened.
struct UserFile {
  std::filesystem::path path;
  // R2: the window does not understand the file. It shows the reason,
  // disables its part of the window and never writes the file.
  bool refused = false;
  std::wstring reason;  // short English text; set when refused
  std::string bytes;    // the file as read; "" when it is absent
};

struct SettingsState {
  UserFile custom;                     // lao_karaoke.custom.yaml
  SelectKey mode = SelectKey::kSpace;  // the file's mode; unless refused
  UserFile phrase;                     // lao_karaoke_custom_phrase.txt
  std::optional<PhraseFile> phrases;   // set exactly when !phrase.refused
};

// Reads both user files in `user_dir` (an absent file counts as empty).
// The custom file is refused when it is over the cap (kMaxUserFileBytes),
// cannot be read, or ReadSelectKey does not understand it (which includes
// invalid UTF-8); the phrase file when it is over the cap, cannot be read or
// PhraseFile::Parse refuses it. Never throws: out of memory refuses both.
SettingsState LoadSettings(const std::filesystem::path& user_dir) noexcept;

// What the window says about refused files ("" when none is refused). One
// line per refused file: its name, the reason, and that it is not changed.
std::wstring RefusalStatus(const SettingsState& state);

enum class SettingsSave {
  kSaved,                 // written and deployed, or nothing to change
  kWriteFailed,           // SaveOutcome::kWriteFailed
  kDeployFailedRestored,  // SaveOutcome::kDeployFailedRestored
  kRestoreFailed,         // SaveOutcome::kRestoreFailed
  kDeployBusyRestored,    // SaveOutcome::kDeployBusyRestored
  kChangedOnDisk,  // a file to be written is no longer the bytes the window
                   // read (another program changed it): nothing written
  kNotSaved,       // the edit could not be made (refused, out of memory):
                   // nothing written
};

// The files a save writes: the custom file only if it is not refused and
// `mode` differs from state.mode; the phrase file only if it is not refused
// and `phrases` serializes to other bytes. False (and `out` empty) if an
// edit is refused or fails. Never throws.
bool BuildChanges(const SettingsState& state, SelectKey mode,
                  const std::optional<PhraseFile>& phrases,
                  std::vector<FileChange>* out) noexcept;

// M6: true when Save would write a file (BuildChanges succeeds with at least
// one change). A style saved by the style dialog and not yet deployed does
// not count: it is already saved. Never throws.
bool HasUnsavedChanges(const SettingsState& state, SelectKey mode,
                       const std::optional<PhraseFile>& phrases) noexcept;

// BuildChanges, then (if anything is to be written) checks that every file
// to be written still has the bytes in `state`, then SaveAndDeploy. Never
// throws. Runs on the window's worker thread: it touches no window.
SettingsSave SaveSettings(const SettingsState& state, SelectKey mode,
                          const std::optional<PhraseFile>& phrases,
                          const std::function<bool()>& deploy) noexcept;

// The message shown when a save did not succeed ("" for kSaved). For
// kRestoreFailed it says a file could not be put back, that its old bytes
// are in "<name>.bak", and names `user_dir` (a second Save would only find
// the file changed on disk). For kDeployBusyRestored it says
// the old files are back but not yet deployed, and asks to try again.
std::wstring SaveFailureMessage(SettingsSave result,
                                const std::filesystem::path& user_dir);

// ---- the phrase dialog ----

struct PhraseCheck {
  InputError word_error = InputError::kNone;
  InputError code_error = InputError::kNone;
  bool ok = false;               // both valid: OK is enabled
  bool duplicate = false;        // another entry already uses the code
  bool normal_spelling = false;  // R4: a dictionary also has the code
};

// Checks the phrase dialog's fields. `phrases` is the window's current
// (edited) phrase list; `except_line` is the line of the entry being edited
// (it is not a duplicate of itself). `dicts` are the dictionaries that
// loaded (a null pointer is skipped): R4 warns when any has the code.
PhraseCheck CheckPhrase(std::wstring_view word, std::wstring_view code,
                        const PhraseFile& phrases,
                        std::optional<size_t> except_line,
                        const std::vector<const Dictionary*>& dicts);

// F1: the Short word box's text without its leading and trailing ASCII
// spaces (U+0020), as the dialog checks and saves it.
std::wstring TrimShortWord(std::wstring_view text);

// The dialog's warning line for `check` ("" when there is nothing to say).
// An empty field says nothing: OK is just disabled. Never contains the
// words themselves.
std::wstring PhraseCheckText(const PhraseCheck& check, std::wstring_view word,
                             std::wstring_view code);

// ---- fonts (owner request: Lao in Phetsarath OT, English in Times New
// Roman). The window (KaokeFonts) draws every text as script runs, each in
// its own font, on one baseline.

// The Lao runs' font: the first of these that is installed.
constexpr const wchar_t* kLaoFontChain[] = {L"Phetsarath OT", L"Saysettha OT",
                                            L"Leelawadee UI"};
// The other runs' font (Latin, digits, punctuation): likewise.
constexpr const wchar_t* kLatinFontChain[] = {L"Times New Roman",
                                              L"Segoe UI"};

// One piece of a text, drawn in one font.
struct ScriptRun {
  std::wstring text;
  bool lao = false;  // the Lao font (else the Latin font)
};

// Splits `text` into runs: Lao characters (U+0E80-U+0EFF, so Lao marks stay
// with their base) are Lao; spaces and punctuation are Lao only between two
// Lao characters (so "ຄຳ ເຕັມ" is one run, the " / " of "ຄຳ / Word" is not);
// combining marks U+0300-U+036F and ZWNJ/ZWJ go with the character before
// them; everything else (Latin, digits, ...) is not Lao. Adjacent runs
// differ in `lao`; "" gives no run.
std::vector<ScriptRun> SplitScriptRuns(std::wstring_view text);

// True when a line may break (or a text be cut) before text[i]: not before
// a Lao vowel/tone mark or a combining mark, not after a Lao prefix vowel
// (U+0EC0-U+0EC4), not inside a surrogate pair. Always true for i == 0 and
// i >= text.size().
bool CanBreakBefore(std::wstring_view text, size_t i);

// The first name of `chain` that `installed` (font family names) has,
// compared without ASCII case; the last of `chain` when none is (Windows
// then picks a substitute); "" for an empty chain.
std::wstring PickFont(const std::vector<std::wstring>& installed,
                      const std::vector<std::wstring>& chain);

// A LOGFONT height scaled so that a glyph whose ink is `font_ink` high
// comes out as high as one whose ink is `reference_ink` (both measured at
// the same size): height * reference_ink / font_ink, rounded half away from
// zero, keeping the sign and never 0 for a non-zero height. `height` itself
// when either ink is not positive.
int ScaleFontHeight(int height, int reference_ink, int font_ink);

// The Short word box's auto-fill. The Short word is the user's own while
// the user's text in it is non-empty; auto-fill only writes a box that is
// not the user's own.
class ShortWordAutoFill {
 public:
  // `initial_code` is the Short word the dialog opens with: an Edit's code
  // is the user's own.
  ShortWordAutoFill(bool auto_fill, std::wstring_view initial_code);

  // The Full word changed and `suggestions` are its short words. Returns
  // the text to put in the Short word box (the first suggestion, or "" if
  // there is none), or nullopt to leave the box alone.
  std::optional<std::wstring> SuggestionsChanged(
      const std::vector<std::wstring>& suggestions);
  // The user typed in the box, or picked from its list; `text` is the box's
  // text now.
  void UserEdited(std::wstring_view text);
  // The Auto-fill box was checked or unchecked. Returns the text to put in
  // the box (checked: the first suggestion; unchecked: "", so a suggestion
  // stays only in the drop-down list), or nullopt when the box is the
  // user's own.
  std::optional<std::wstring> AutoFillChanged(bool checked);

  bool auto_fill() const { return auto_fill_; }
  bool user_owned() const { return user_owned_; }

 private:
  bool auto_fill_;
  bool user_owned_;
  std::wstring first_;  // the current first suggestion, or ""
};

}  // namespace kaoke::settings
