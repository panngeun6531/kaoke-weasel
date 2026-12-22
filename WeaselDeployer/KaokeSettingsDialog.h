// Kaoke Typing: the settings window (tray menu -> Settings). Select key,
// shortcuts (the user's phrase file), the letter table and the style dialog.
// The logic it uses is in kaoke/KaokeSettingsModel.h.
#pragma once

#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "KaokeFonts.h"
#include "resource.h"
#include "kaoke/KaokeSettingsModel.h"

class Configurator;

class KaokeSettingsDialog : public CDialogImpl<KaokeSettingsDialog> {
 public:
  enum { IDD = IDD_KAOKE_SETTINGS };
  // Posted by the save thread when the save is over. WPARAM is the
  // kaoke::settings::SettingsSave; the window reads the result the thread
  // stored, not the message.
  static constexpr UINT kSaveDone = WM_APP + 1;
  // While a save runs: a fallback that finishes the save if kSaveDone is
  // lost (every 500 ms it checks the thread's done flag).
  static constexpr UINT_PTR kSaveTimer = 1;
  static constexpr UINT kSaveTimerMs = 500;

  explicit KaokeSettingsDialog(Configurator* configurator);
  ~KaokeSettingsDialog();

  // True when the style dialog saved a style that no deploy has applied
  // yet; the caller then deploys.
  bool style_pending() const { return style_pending_; }

 protected:
  BEGIN_MSG_MAP(KaokeSettingsDialog)
  MESSAGE_HANDLER(WM_INITDIALOG, OnInitDialog)
  MESSAGE_HANDLER(WM_CLOSE, OnClose)
  MESSAGE_HANDLER(WM_DESTROY, OnDestroy)
  MESSAGE_HANDLER(WM_SETCURSOR, OnSetCursor)
  MESSAGE_HANDLER(kSaveDone, OnSaveDone)
  MESSAGE_HANDLER(WM_TIMER, OnTimer)
  MESSAGE_HANDLER(WM_QUERYENDSESSION, OnQueryEndSession)
  COMMAND_ID_HANDLER(IDOK, OnSave)
  COMMAND_ID_HANDLER(IDCANCEL, OnCancel)
  COMMAND_HANDLER(IDC_KAOKE_ADD, BN_CLICKED, OnAdd)
  COMMAND_HANDLER(IDC_KAOKE_EDIT, BN_CLICKED, OnEdit)
  COMMAND_HANDLER(IDC_KAOKE_DELETE, BN_CLICKED, OnDelete)
  COMMAND_HANDLER(IDC_KAOKE_TABLE, BN_CLICKED, OnTable)
  COMMAND_HANDLER(IDC_KAOKE_STYLE, BN_CLICKED, OnStyle)
  COMMAND_HANDLER(IDC_KAOKE_OPEN_FOLDER, BN_CLICKED, OnOpenFolder)
  NOTIFY_HANDLER(IDC_KAOKE_PHRASES, LVN_ITEMCHANGED, OnListItemChanged)
  NOTIFY_HANDLER(IDC_KAOKE_PHRASES, NM_DBLCLK, OnListDoubleClick)
  NOTIFY_CODE_HANDLER(NM_CUSTOMDRAW, OnCustomDraw)
  END_MSG_MAP()

  LRESULT OnInitDialog(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnClose(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnDestroy(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnSetCursor(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnSaveDone(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnTimer(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnQueryEndSession(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnSave(WORD, WORD, HWND, BOOL&);
  LRESULT OnCancel(WORD, WORD, HWND, BOOL&);
  LRESULT OnAdd(WORD, WORD, HWND, BOOL&);
  LRESULT OnEdit(WORD, WORD, HWND, BOOL&);
  LRESULT OnDelete(WORD, WORD, HWND, BOOL&);
  LRESULT OnTable(WORD, WORD, HWND, BOOL&);
  LRESULT OnStyle(WORD, WORD, HWND, BOOL&);
  LRESULT OnOpenFolder(WORD, WORD, HWND, BOOL&);
  LRESULT OnListItemChanged(int, LPNMHDR, BOOL&);
  LRESULT OnListDoubleClick(int, LPNMHDR, BOOL&);
  // Buttons and list rows: Lao and Latin runs in their fonts (KaokeFonts).
  LRESULT OnCustomDraw(int, LPNMHDR, BOOL&);

 private:
  // Enables the controls (`on`), except what R2 keeps disabled: the select
  // keys when the custom file is refused, the shortcut table and its
  // buttons when the phrase file is refused; Edit/Delete need a selection.
  // `on` false disables every control and the Close item (a save runs).
  void EnableControls(bool on);
  // M6: true when the window may close: no save runs and either nothing is
  // unsaved or the user answers Yes to kDiscardChanges.
  bool ConfirmDiscard();
  // Ends a save once the thread is done (kSaveDone or the fallback timer):
  // joins it, then closes the window or shows the failure. Does nothing
  // unless a save runs and its thread has finished.
  void FinishSave();
  // R6: cancels an IME composition open in this window or in `focus`.
  void CancelComposition(HWND focus);
  // Releases the shutdown block taken while a save ran (L3).
  void EndShutdownBlock();
  void PopulateList();
  void SelectEntry(const std::wstring& word, const std::wstring& code);
  std::optional<kaoke::settings::PhraseEntry> SelectedEntry() const;
  kaoke::settings::SelectKey SelectedMode() const;
  void ShowStatus(const std::wstring& text);
  // Loads both dictionaries the first time a phrase dialog opens.
  void LoadDictionaries();
  // Opens the phrase dialog for a new entry (no `entry`) or for `entry`.
  void EditPhrase(const std::optional<kaoke::settings::PhraseEntry>& entry);
  void OpenWithShell(const std::filesystem::path& path, const wchar_t* verb);
  void ShowMessage(const std::wstring& text);

  // The save thread: SaveSettings, then posts kSaveDone. Touches no window
  // but `hwnd` (PostMessage only).
  static void SaveThread(HWND hwnd, Configurator* configurator,
                         kaoke::settings::SettingsState state,
                         kaoke::settings::SelectKey mode,
                         std::optional<kaoke::settings::PhraseFile> phrases,
                         std::atomic<bool>* deployed,
                         std::atomic<int>* result, std::atomic<bool>* done);

  Configurator* configurator_;
  std::filesystem::path user_dir_;    // WeaselUserDataPath()
  std::filesystem::path shared_dir_;  // WeaselSharedDataPath()
  kaoke::settings::SettingsState state_;  // the files as opened
  std::optional<kaoke::settings::PhraseFile> phrases_;  // the edited list
  std::vector<kaoke::settings::PhraseEntry> entries_;   // rows of the list
  bool dictionaries_loaded_ = false;
  std::optional<kaoke::settings::Dictionary> dict_;
  std::optional<kaoke::settings::Dictionary> abbrev_;
  bool style_pending_ = false;

  bool saving_ = false;
  std::thread worker_;
  std::atomic<bool> deployed_{false};  // a deploy succeeded in this save
  std::atomic<int> save_result_{0};
  std::atomic<bool> save_done_{false};
  bool save_timer_ = false;       // kSaveTimer is set
  bool shutdown_blocked_ = false;  // ShutdownBlockReasonCreate succeeded

  CListViewCtrl list_;
  KaokeFonts fonts_;  // Lao in Phetsarath OT, the rest in Times New Roman
};
