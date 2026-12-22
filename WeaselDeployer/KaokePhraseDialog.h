// Kaoke Typing: the settings window's Add/Edit dialog for one shortcut
// (Full word, Short word, Auto-fill). The checks and the auto-fill are in
// kaoke/KaokeSettingsModel.h.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "KaokeFonts.h"
#include "resource.h"
#include "kaoke/KaokeSettingsModel.h"

class KaokePhraseDialog : public CDialogImpl<KaokePhraseDialog> {
 public:
  enum { IDD = IDD_KAOKE_PHRASE };

  // `phrases` is the settings window's current list (for the duplicate
  // warning), `except_line` the line of the entry being edited. `suggest`
  // gives the Short word suggestions and `dicts` the R4 warning; null when
  // a dictionary did not load. All must outlive the dialog.
  KaokePhraseDialog(const kaoke::settings::PhraseFile& phrases,
                    const kaoke::settings::Dictionary* suggest,
                    std::vector<const kaoke::settings::Dictionary*> dicts,
                    std::optional<size_t> except_line, std::wstring word,
                    std::wstring code);

  // The fields after OK: both valid (ValidateFullWord/ValidateShortWord).
  const std::wstring& word() const { return word_; }
  const std::wstring& code() const { return code_; }

 protected:
  BEGIN_MSG_MAP(KaokePhraseDialog)
  MESSAGE_HANDLER(WM_INITDIALOG, OnInitDialog)
  MESSAGE_HANDLER(WM_DESTROY, OnDestroy)
  COMMAND_ID_HANDLER(IDOK, OnOK)
  COMMAND_ID_HANDLER(IDCANCEL, OnCancel)
  COMMAND_HANDLER(IDC_KAOKE_FULL, EN_CHANGE, OnFullWordChange)
  COMMAND_HANDLER(IDC_KAOKE_SHORT, CBN_EDITCHANGE, OnShortWordEditChange)
  COMMAND_HANDLER(IDC_KAOKE_SHORT, CBN_SELCHANGE, OnShortWordSelChange)
  COMMAND_HANDLER(IDC_KAOKE_AUTOFILL, BN_CLICKED, OnAutoFillClicked)
  NOTIFY_CODE_HANDLER(NM_CUSTOMDRAW, OnCustomDraw)
  END_MSG_MAP()

  LRESULT OnInitDialog(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnDestroy(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnOK(WORD, WORD, HWND, BOOL&);
  LRESULT OnCancel(WORD, WORD, HWND, BOOL&);
  LRESULT OnFullWordChange(WORD, WORD, HWND, BOOL&);
  LRESULT OnShortWordEditChange(WORD, WORD, HWND, BOOL&);
  LRESULT OnShortWordSelChange(WORD, WORD, HWND, BOOL&);
  LRESULT OnAutoFillClicked(WORD, WORD, HWND, BOOL&);
  // Buttons and the check box: Lao and Latin runs in their fonts.
  LRESULT OnCustomDraw(int, LPNMHDR, BOOL&);

 private:
  // Refills the Short word list with the Full word's suggestions and lets
  // the auto-fill set the text.
  void RefreshSuggestions();
  // Puts `text` in the Short word box (not the user's typing).
  void SetShortWord(const std::wstring& text);
  // Enables OK and shows the warnings for the current fields.
  void UpdateChecks();
  std::wstring FullWord() const;
  // The Short word box's text without leading/trailing spaces (F1).
  std::wstring ShortWord() const;

  const kaoke::settings::PhraseFile& phrases_;
  const kaoke::settings::Dictionary* suggest_;
  std::vector<const kaoke::settings::Dictionary*> dicts_;
  std::optional<size_t> except_line_;
  std::wstring word_;
  std::wstring code_;
  kaoke::settings::ShortWordAutoFill auto_fill_;
  bool ready_ = false;     // OnInitDialog is done
  bool setting_ = false;   // the dialog itself is changing the Short word

  CEdit full_word_;
  CComboBox short_word_;
  CButton auto_fill_box_;
  KaokeFonts fonts_;  // Lao in Phetsarath OT, the rest in Times New Roman
};
