#include "stdafx.h"
#include "KaokePhraseDialog.h"

#include <imm.h>

#include <utility>

namespace ks = kaoke::settings;

namespace {

// The longest texts the fields take (R3: ValidateFullWord/ShortWord check
// the same limits; these only stop typing past them).
constexpr int kFullWordLimit = 100;
constexpr int kShortWordLimit = 32;

std::wstring TextOf(HWND hwnd) {
  const int length = ::GetWindowTextLengthW(hwnd);
  if (length <= 0)
    return std::wstring();
  std::wstring text(static_cast<size_t>(length) + 1, L'\0');
  const int got = ::GetWindowTextW(hwnd, &text[0], length + 1);
  text.resize(got > 0 ? static_cast<size_t>(got) : 0);
  return text;
}

}  // namespace

KaokePhraseDialog::KaokePhraseDialog(
    const ks::PhraseFile& phrases,
    const ks::Dictionary* suggest,
    std::vector<const ks::Dictionary*> dicts,
    std::optional<size_t> except_line,
    std::wstring word,
    std::wstring code)
    : phrases_(phrases),
      suggest_(suggest),
      dicts_(std::move(dicts)),
      except_line_(except_line),
      word_(std::move(word)),
      code_(std::move(code)),
      auto_fill_(true, code_) {}

LRESULT KaokePhraseDialog::OnInitDialog(UINT, WPARAM, LPARAM, BOOL&) {
  // Owner request: Lao text in Phetsarath OT, English in Times New Roman
  // (the Full word box takes the Lao font, the Short word box the Latin).
  fonts_.Attach(m_hWnd);
  full_word_.Attach(GetDlgItem(IDC_KAOKE_FULL));
  short_word_.Attach(GetDlgItem(IDC_KAOKE_SHORT));
  auto_fill_box_.Attach(GetDlgItem(IDC_KAOKE_AUTOFILL));
  full_word_.LimitText(kFullWordLimit);
  short_word_.LimitText(kShortWordLimit);
  // F1: the Short word is Latin (a-z). No IME in its edit box, not even
  // Kaoke's own in Lao mode: the letters typed go in as they are.
  COMBOBOXINFO cbi = {};
  cbi.cbSize = sizeof(cbi);
  if (::GetComboBoxInfo(short_word_, &cbi) && cbi.hwndItem != NULL)
    ::ImmAssociateContextEx(cbi.hwndItem, NULL, 0);
  auto_fill_box_.SetCheck(auto_fill_.auto_fill() ? BST_CHECKED
                                                 : BST_UNCHECKED);
  try {
    full_word_.SetWindowText(word_.c_str());
    SetShortWord(code_);
    ready_ = true;
    RefreshSuggestions();
  } catch (...) {
    ready_ = true;
  }
  UpdateChecks();
  CenterWindow(GetParent());
  full_word_.SetFocus();
  return FALSE;  // the focus is set
}

LRESULT KaokePhraseDialog::OnDestroy(UINT, WPARAM, LPARAM, BOOL& handled) {
  fonts_.Detach();
  handled = FALSE;
  return 0;
}

LRESULT KaokePhraseDialog::OnCustomDraw(int, LPNMHDR hdr, BOOL& handled) {
  LRESULT result = CDRF_DODEFAULT;
  if (!fonts_.OnCustomDraw(hdr, &result))
    handled = FALSE;
  return result;
}

LRESULT KaokePhraseDialog::OnOK(WORD, WORD, HWND, BOOL&) {
  try {
    const std::wstring word = FullWord();
    const std::wstring code = ShortWord();
    const ks::PhraseCheck check =
        ks::CheckPhrase(word, code, phrases_, except_line_, dicts_);
    if (!check.ok) {
      UpdateChecks();
      return 0;
    }
    word_ = word;
    code_ = code;
  } catch (...) {
    return 0;
  }
  EndDialog(IDOK);
  return 0;
}

LRESULT KaokePhraseDialog::OnCancel(WORD, WORD, HWND, BOOL&) {
  EndDialog(IDCANCEL);
  return 0;
}

LRESULT KaokePhraseDialog::OnFullWordChange(WORD, WORD, HWND, BOOL&) {
  if (!ready_)
    return 0;
  try {
    RefreshSuggestions();
  } catch (...) {
  }
  UpdateChecks();
  return 0;
}

LRESULT KaokePhraseDialog::OnShortWordEditChange(WORD, WORD, HWND, BOOL&) {
  if (!ready_ || setting_)
    return 0;
  try {
    auto_fill_.UserEdited(ShortWord());
  } catch (...) {
  }
  UpdateChecks();
  return 0;
}

LRESULT KaokePhraseDialog::OnShortWordSelChange(WORD, WORD, HWND, BOOL&) {
  if (!ready_ || setting_)
    return 0;
  try {
    // The edit part still has the old text here: take the picked item.
    const int index = short_word_.GetCurSel();
    if (index == CB_ERR)
      return 0;
    const int length = short_word_.GetLBTextLen(index);
    if (length == CB_ERR)
      return 0;
    std::wstring picked(static_cast<size_t>(length) + 1, L'\0');
    const int got = short_word_.GetLBText(index, &picked[0]);
    picked.resize(got > 0 ? static_cast<size_t>(got) : 0);
    // Picking a suggestion is the user's choice.
    auto_fill_.UserEdited(picked);
    SetShortWord(picked);
  } catch (...) {
  }
  UpdateChecks();
  return 0;
}

LRESULT KaokePhraseDialog::OnAutoFillClicked(WORD, WORD, HWND, BOOL&) {
  try {
    const std::optional<std::wstring> text =
        auto_fill_.AutoFillChanged(auto_fill_box_.GetCheck() == BST_CHECKED);
    if (text)
      SetShortWord(*text);
  } catch (...) {
  }
  UpdateChecks();
  return 0;
}

void KaokePhraseDialog::RefreshSuggestions() {
  std::vector<std::wstring> suggestions;
  if (suggest_ != nullptr)
    suggestions = ks::SuggestShortWords(*suggest_, FullWord());
  const std::optional<std::wstring> fill =
      auto_fill_.SuggestionsChanged(suggestions);
  // CB_RESETCONTENT also empties the edit part: keep its text.
  const std::wstring current = ShortWord();
  setting_ = true;
  short_word_.ResetContent();
  for (const std::wstring& s : suggestions)
    short_word_.AddString(s.c_str());
  short_word_.SetWindowText(fill ? fill->c_str() : current.c_str());
  setting_ = false;
}

void KaokePhraseDialog::SetShortWord(const std::wstring& text) {
  setting_ = true;
  short_word_.SetWindowText(text.c_str());
  setting_ = false;
}

void KaokePhraseDialog::UpdateChecks() {
  bool ok = false;
  std::wstring warning;
  try {
    const std::wstring word = FullWord();
    const std::wstring code = ShortWord();
    const ks::PhraseCheck check =
        ks::CheckPhrase(word, code, phrases_, except_line_, dicts_);
    ok = check.ok;
    warning = ks::PhraseCheckText(check, word, code);
  } catch (...) {
    ok = false;
    warning.clear();
  }
  GetDlgItem(IDOK).EnableWindow(ok ? TRUE : FALSE);
  SetDlgItemText(IDC_KAOKE_WARNING, warning.c_str());
}

std::wstring KaokePhraseDialog::FullWord() const {
  return TextOf(full_word_.m_hWnd);
}

std::wstring KaokePhraseDialog::ShortWord() const {
  // F1: spaces around the short word are not part of it.
  return ks::TrimShortWord(TextOf(short_word_.m_hWnd));
}
