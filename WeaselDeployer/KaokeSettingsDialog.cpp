#include "stdafx.h"
#include "KaokeSettingsDialog.h"

#include <WeaselUtility.h>
#include <shellapi.h>

#include <functional>
#include <utility>

#include "Configurator.h"
#include "KaokePhraseDialog.h"
#include "kaoke/KaokeActions.h"

namespace ks = kaoke::settings;

// Kaoke R11: nothing in this file logs or prints, and it starts no program
// but the shell's "open" on two absolute paths (R10). The save runs
// SaveAndDeploy in this process: never the /kaoke-* command-line actions,
// whose arguments (the shortcut texts) process auditing would record.

KaokeSettingsDialog::KaokeSettingsDialog(Configurator* configurator)
    : configurator_(configurator) {}

KaokeSettingsDialog::~KaokeSettingsDialog() {
  // The window never closes while a save runs (Close is disabled); this is
  // the last line of defence against std::terminate.
  if (worker_.joinable())
    worker_.join();
}

LRESULT KaokeSettingsDialog::OnInitDialog(UINT, WPARAM, LPARAM, BOOL&) {
  // R7: a second Settings start finds this window by its title.
  SetWindowText(ks::kSettingsTitle);
  HICON icon = ::LoadIconW(::GetModuleHandleW(NULL),
                           MAKEINTRESOURCEW(IDI_DEPLOY));
  if (icon) {
    SetIcon(icon, TRUE);
    SetIcon(icon, FALSE);
  }

  list_.Attach(GetDlgItem(IDC_KAOKE_PHRASES));
  list_.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
  RECT client = {0};
  list_.GetClientRect(&client);
  const int width = client.right - client.left -
                    ::GetSystemMetrics(SM_CXVSCROLL);
  list_.InsertColumn(0, ks::kColumnShortWord, LVCFMT_LEFT, width / 3);
  list_.InsertColumn(1, ks::kColumnFullWord, LVCFMT_LEFT, width - width / 3);

  try {
    user_dir_ = WeaselUserDataPath();
    shared_dir_ = WeaselSharedDataPath();
    state_ = ks::LoadSettings(user_dir_);
    phrases_ = state_.phrases;
  } catch (...) {
    // Out of memory: treat both files as refused (R2: write nothing).
    state_.custom.refused = true;
    state_.phrase.refused = true;
    state_.phrases.reset();
    phrases_.reset();
  }

  // A refused custom file has no known mode: no radio is checked (and
  // EnableControls keeps them disabled).
  if (!state_.custom.refused) {
    int radio = IDC_KAOKE_KEY_SPACE;
    if (state_.mode == ks::SelectKey::kEnter)
      radio = IDC_KAOKE_KEY_ENTER;
    else if (state_.mode == ks::SelectKey::kBoth)
      radio = IDC_KAOKE_KEY_BOTH;
    CheckRadioButton(IDC_KAOKE_KEY_SPACE, IDC_KAOKE_KEY_BOTH, radio);
  }

  try {
    PopulateList();
    ShowStatus(ks::RefusalStatus(state_));
  } catch (...) {
  }
  EnableControls(true);
  CenterWindow();
  BringWindowToTop();
  return TRUE;
}

LRESULT KaokeSettingsDialog::OnClose(UINT, WPARAM, LPARAM, BOOL&) {
  if (!saving_)
    EndDialog(IDCANCEL);
  return 0;
}

LRESULT KaokeSettingsDialog::OnDestroy(UINT, WPARAM, LPARAM, BOOL& handled) {
  if (worker_.joinable())
    worker_.join();
  handled = FALSE;
  return 0;
}

LRESULT KaokeSettingsDialog::OnSetCursor(UINT, WPARAM, LPARAM, BOOL& handled) {
  if (!saving_) {
    handled = FALSE;
    return 0;
  }
  ::SetCursor(::LoadCursorW(NULL, IDC_WAIT));
  return TRUE;
}

LRESULT KaokeSettingsDialog::OnCancel(WORD, WORD, HWND, BOOL&) {
  if (!saving_)
    EndDialog(IDCANCEL);
  return 0;
}

// ---- save (R1, R6) ----

LRESULT KaokeSettingsDialog::OnSave(WORD, WORD, HWND, BOOL&) {
  if (saving_)
    return 0;
  // R6: take the focus out of any text box, which ends an IME composition
  // in this window before the deploy restarts the engine.
  if (list_.IsWindowEnabled())
    list_.SetFocus();
  else
    GetDlgItem(IDOK).SetFocus();
  const ks::SelectKey mode = SelectedMode();

  saving_ = true;
  deployed_ = false;
  save_done_ = false;
  save_result_ = static_cast<int>(ks::SettingsSave::kNotSaved);
  EnableControls(false);
  ::SetCursor(::LoadCursorW(NULL, IDC_WAIT));
  try {
    worker_ = std::thread(&KaokeSettingsDialog::SaveThread, m_hWnd,
                          configurator_, state_, mode, phrases_, &deployed_,
                          &save_result_, &save_done_);
  } catch (...) {
    saving_ = false;
    EnableControls(true);
    ShowMessage(ks::SaveFailureMessage(ks::SettingsSave::kNotSaved, user_dir_));
  }
  return 0;
}

void KaokeSettingsDialog::SaveThread(HWND hwnd,
                                     Configurator* configurator,
                                     ks::SettingsState state,
                                     ks::SelectKey mode,
                                     std::optional<ks::PhraseFile> phrases,
                                     std::atomic<bool>* deployed,
                                     std::atomic<int>* result,
                                     std::atomic<bool>* done) {
  ks::SettingsSave outcome = ks::SettingsSave::kNotSaved;
  try {
    const std::function<bool()> deploy = [configurator, deployed] {
      const bool ok = configurator->DeployAndVerify();
      if (ok)
        deployed->store(true);
      return ok;
    };
    outcome = ks::SaveSettings(state, mode, phrases, deploy);
  } catch (...) {
    outcome = ks::SettingsSave::kNotSaved;
  }
  result->store(static_cast<int>(outcome));
  done->store(true);
  // The window waits for this message with every control disabled; a full
  // message queue only delays it.
  for (int i = 0; i < 200; ++i) {
    if (::PostMessageW(hwnd, kSaveDone, static_cast<WPARAM>(outcome), 0))
      break;
    ::Sleep(50);
  }
}

LRESULT KaokeSettingsDialog::OnSaveDone(UINT, WPARAM, LPARAM, BOOL&) {
  // Only the save thread's own result counts: a stray WM_APP + 1 (another
  // program can post one) before the thread is done is ignored.
  if (!saving_ || !save_done_.load())
    return 0;
  if (worker_.joinable())
    worker_.join();
  saving_ = false;
  if (deployed_.load())
    style_pending_ = false;  // the deploy also applied the style
  const int value = save_result_.load();
  const ks::SettingsSave result =
      value >= static_cast<int>(ks::SettingsSave::kSaved) &&
              value <= static_cast<int>(ks::SettingsSave::kNotSaved)
          ? static_cast<ks::SettingsSave>(value)
          : ks::SettingsSave::kNotSaved;
  if (result == ks::SettingsSave::kSaved) {
    EndDialog(IDOK);
    return 0;
  }
  EnableControls(true);
  try {
    if (result == ks::SettingsSave::kRestoreFailed) {
      std::wstring status = ks::RefusalStatus(state_);
      if (!status.empty())
        status += L"\r\n";
      status += user_dir_.wstring();
      ShowStatus(status);
    }
    ShowMessage(ks::SaveFailureMessage(result, user_dir_));
  } catch (...) {
  }
  GetDlgItem(IDOK).SetFocus();
  return 0;
}

// ---- shortcuts ----

LRESULT KaokeSettingsDialog::OnAdd(WORD, WORD, HWND, BOOL&) {
  if (!saving_ && phrases_)
    EditPhrase(std::nullopt);
  return 0;
}

LRESULT KaokeSettingsDialog::OnEdit(WORD, WORD, HWND, BOOL&) {
  if (saving_ || !phrases_)
    return 0;
  const std::optional<ks::PhraseEntry> entry = SelectedEntry();
  if (entry)
    EditPhrase(entry);
  return 0;
}

LRESULT KaokeSettingsDialog::OnDelete(WORD, WORD, HWND, BOOL&) {
  if (saving_ || !phrases_)
    return 0;
  try {
    const std::optional<ks::PhraseEntry> entry = SelectedEntry();
    if (!entry)
      return 0;
    if (!phrases_->Remove(*entry))
      ShowMessage(L"The shortcut could not be deleted.");
    // Remove shifts the lines after it: always re-read the entries.
    PopulateList();
  } catch (...) {
  }
  EnableControls(true);
  return 0;
}

LRESULT KaokeSettingsDialog::OnListItemChanged(int, LPNMHDR, BOOL&) {
  if (!saving_)
    EnableControls(true);
  return 0;
}

LRESULT KaokeSettingsDialog::OnListDoubleClick(int, LPNMHDR, BOOL&) {
  BOOL handled = TRUE;
  return OnEdit(0, 0, NULL, handled);
}

void KaokeSettingsDialog::EditPhrase(
    const std::optional<ks::PhraseEntry>& entry) {
  try {
    LoadDictionaries();
    const ks::Dictionary* suggest = dict_ ? &*dict_ : nullptr;
    std::vector<const ks::Dictionary*> dicts;
    dicts.push_back(suggest);
    dicts.push_back(abbrev_ ? &*abbrev_ : nullptr);
    KaokePhraseDialog dialog(
        *phrases_, suggest, std::move(dicts),
        entry ? std::optional<size_t>(entry->line) : std::nullopt,
        entry ? entry->word : std::wstring(),
        entry ? entry->code : std::wstring());
    if (dialog.DoModal(m_hWnd) != IDOK)
      return;
    // Add/Update check both fields again and refuse a stale entry.
    const bool ok = entry ? phrases_->Update(*entry, dialog.word(),
                                             dialog.code())
                          : phrases_->Add(dialog.word(), dialog.code());
    PopulateList();
    if (ok)
      SelectEntry(dialog.word(), dialog.code());
    else
      ShowMessage(L"The shortcut could not be saved in the list.");
  } catch (...) {
  }
  EnableControls(true);
}

void KaokeSettingsDialog::LoadDictionaries() {
  if (dictionaries_loaded_)
    return;
  dictionaries_loaded_ = true;
  HCURSOR previous = ::SetCursor(::LoadCursorW(NULL, IDC_WAIT));
  // R10: absolute paths in the install folder. A dictionary that does not
  // load gives no suggestions and no R4 warning.
  if (shared_dir_.is_absolute()) {
    dict_ = ks::Dictionary::Load(shared_dir_ / ks::kDictYaml);
    abbrev_ = ks::Dictionary::Load(shared_dir_ / ks::kAbbrevDictYaml);
  }
  ::SetCursor(previous);
}

void KaokeSettingsDialog::PopulateList() {
  list_.DeleteAllItems();
  entries_.clear();
  if (!phrases_)
    return;
  entries_ = phrases_->Entries();
  for (size_t i = 0; i < entries_.size(); ++i) {
    const int row =
        list_.InsertItem(static_cast<int>(i), entries_[i].code.c_str());
    if (row < 0)
      continue;
    list_.SetItemText(row, 1, entries_[i].word.c_str());
    list_.SetItemData(row, static_cast<DWORD_PTR>(i));
  }
}

void KaokeSettingsDialog::SelectEntry(const std::wstring& word,
                                      const std::wstring& code) {
  for (int row = list_.GetItemCount() - 1; row >= 0; --row) {
    const DWORD_PTR i = list_.GetItemData(row);
    if (i < entries_.size() && entries_[i].word == word &&
        entries_[i].code == code) {
      list_.SelectItem(row);
      return;
    }
  }
}

std::optional<ks::PhraseEntry> KaokeSettingsDialog::SelectedEntry() const {
  const int row = list_.GetSelectedIndex();
  if (row < 0)
    return std::nullopt;
  const DWORD_PTR i = list_.GetItemData(row);
  if (i >= entries_.size())
    return std::nullopt;
  return entries_[i];
}

ks::SelectKey KaokeSettingsDialog::SelectedMode() const {
  if (IsDlgButtonChecked(IDC_KAOKE_KEY_ENTER) == BST_CHECKED)
    return ks::SelectKey::kEnter;
  if (IsDlgButtonChecked(IDC_KAOKE_KEY_BOTH) == BST_CHECKED)
    return ks::SelectKey::kBoth;
  return ks::SelectKey::kSpace;
}

// ---- the other buttons ----

LRESULT KaokeSettingsDialog::OnTable(WORD, WORD, HWND, BOOL&) {
  if (saving_)
    return 0;
  try {
    // R10: the absolute path of the page in the install folder.
    OpenWithShell(shared_dir_.parent_path() / L"KaokeTable.html");
  } catch (...) {
  }
  return 0;
}

LRESULT KaokeSettingsDialog::OnStyle(WORD, WORD, HWND, BOOL&) {
  if (saving_)
    return 0;
  if (configurator_->ConfigureStyle())
    style_pending_ = true;
  return 0;
}

LRESULT KaokeSettingsDialog::OnOpenFolder(WORD, WORD, HWND, BOOL&) {
  if (!saving_)
    OpenWithShell(user_dir_);
  return 0;
}

void KaokeSettingsDialog::OpenWithShell(const std::filesystem::path& path) {
  // R10: only absolute paths; never the current folder or PATH.
  if (!path.is_absolute())
    return;
  const HINSTANCE result = ::ShellExecuteW(NULL, L"open", path.c_str(), NULL,
                                           NULL, SW_SHOWNORMAL);
  if (reinterpret_cast<INT_PTR>(result) <= 32) {
    try {
      ShowMessage(L"This cannot be opened:\r\n" + path.wstring());
    } catch (...) {
    }
  }
}

// ---- helpers ----

void KaokeSettingsDialog::EnableControls(bool on) {
  const BOOL keys = on && !state_.custom.refused ? TRUE : FALSE;
  const BOOL table = on && phrases_.has_value() ? TRUE : FALSE;
  const BOOL selected =
      table && list_.GetSelectedIndex() >= 0 ? TRUE : FALSE;
  for (int id : {IDC_KAOKE_KEY_SPACE, IDC_KAOKE_KEY_ENTER, IDC_KAOKE_KEY_BOTH})
    GetDlgItem(id).EnableWindow(keys);
  list_.EnableWindow(table);
  GetDlgItem(IDC_KAOKE_ADD).EnableWindow(table);
  GetDlgItem(IDC_KAOKE_EDIT).EnableWindow(selected);
  GetDlgItem(IDC_KAOKE_DELETE).EnableWindow(selected);
  for (int id : {IDC_KAOKE_OPEN_FOLDER, IDC_KAOKE_TABLE, IDC_KAOKE_STYLE, IDOK,
                 IDCANCEL})
    GetDlgItem(id).EnableWindow(on ? TRUE : FALSE);
  HMENU menu = GetSystemMenu(FALSE);
  if (menu)
    ::EnableMenuItem(menu, SC_CLOSE,
                     MF_BYCOMMAND | (on ? MF_ENABLED : MF_GRAYED));
}

void KaokeSettingsDialog::ShowStatus(const std::wstring& text) {
  SetDlgItemText(IDC_KAOKE_STATUS, text.c_str());
  // R2: a refused file (or a failed restore) offers its folder.
  GetDlgItem(IDC_KAOKE_OPEN_FOLDER).ShowWindow(text.empty() ? SW_HIDE
                                                            : SW_SHOW);
}

void KaokeSettingsDialog::ShowMessage(const std::wstring& text) {
  ::MessageBoxW(m_hWnd, text.c_str(), ks::kMessageTitle,
                MB_OK | MB_ICONWARNING);
}
