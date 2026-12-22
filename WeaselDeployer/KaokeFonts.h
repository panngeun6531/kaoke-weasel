// Kaoke Typing (owner request): the settings window and its phrase dialog
// draw Lao text in Phetsarath OT (else Saysettha OT, else Leelawadee UI)
// and everything else in Times New Roman (else Segoe UI). Every text is cut
// into script runs (kaoke::settings::SplitScriptRuns), each drawn in its
// own font on one shared baseline.
//
// Covered: static texts, group box captions, push buttons, radio buttons,
// check boxes (NM_CUSTOMDRAW, drawn with the visual-styles theme), the list
// view's rows and column headers. An edit box takes the Lao font, a combo
// box the Latin font (one font each). The title bar and message boxes are
// drawn by Windows in the system font.
//
// Use: one KaokeFonts per dialog; Attach in WM_INITDIALOG, OnCustomDraw for
// the dialog's NM_CUSTOMDRAW, Detach in WM_DESTROY.
#pragma once

#include <windows.h>
#include <commctrl.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kaoke/KaokeSettingsModel.h"

class KaokeFonts {
 public:
  KaokeFonts() = default;
  ~KaokeFonts();
  KaokeFonts(const KaokeFonts&) = delete;
  KaokeFonts& operator=(const KaokeFonts&) = delete;

  // Creates the two fonts from `dialog`'s own font (its size at the
  // dialog's DPI), gives the Lao font to the dialog's list views (and their
  // headers) and edit boxes and the Latin font to its combo boxes, and
  // takes over the painting of its static texts and group boxes. Does
  // nothing more when a font cannot be created (Windows draws as before).
  void Attach(HWND dialog);
  // Undoes Attach and deletes the fonts. Safe to call twice.
  void Detach();

  // The dialog's NM_CUSTOMDRAW: draws its push buttons, radio buttons,
  // check boxes and list view rows. True, with `*result` the value for the
  // notification, when the notification was handled; false to leave it to
  // Windows.
  bool OnCustomDraw(NMHDR* hdr, LRESULT* result);

 private:
  enum Kind : UINT_PTR { kStaticText = 1, kGroupBox = 2, kListView = 3 };
  enum LineFlags : unsigned { kCenter = 1, kVCenter = 2, kEllipsis = 4 };

  static LRESULT CALLBACK SubclassProc(HWND hwnd, UINT message, WPARAM wparam,
                                       LPARAM lparam, UINT_PTR kind,
                                       DWORD_PTR self);

  void Subclass(HWND hwnd, Kind kind);
  void SetControlFont(HWND hwnd, HFONT font);

  void PaintStatic(HWND hwnd, HDC hdc) const;
  void PaintGroupBox(HWND hwnd, HDC hdc) const;
  bool DrawButton(NMCUSTOMDRAW* cd, LRESULT* result) const;
  LRESULT DrawListView(NMLVCUSTOMDRAW* cd) const;
  void DrawListCell(HWND list, NMLVCUSTOMDRAW* cd) const;
  void DrawListFocus(HWND list, NMLVCUSTOMDRAW* cd) const;
  // The list view's header (subclassed list view, WM_NOTIFY).
  bool OnHeaderNotify(HWND list, NMHDR* hdr, LRESULT* result) const;
  void DrawHeaderItem(HWND header, NMCUSTOMDRAW* cd) const;

  // The width of `runs`, each in its font.
  int MeasureRuns(HDC hdc,
                  const std::vector<kaoke::settings::ScriptRun>& runs) const;
  // Draws `runs` from `x` on the baseline `baseline`, clipped to `clip`, in
  // the DC's text colour.
  void DrawRuns(HDC hdc,
                const std::vector<kaoke::settings::ScriptRun>& runs,
                int x, int baseline, const RECT& clip) const;
  // Draws `text` on one line in `rect` (LineFlags; else left and top
  // aligned), clipped to `rect`. `*drawn` (if given) is the line's box.
  void DrawLine(HDC hdc, std::wstring_view text, const RECT& rect,
                unsigned flags, RECT* drawn = nullptr) const;
  // Draws `text` word-wrapped from the top of `rect` ("\r\n" starts a new
  // line), clipped to `rect`.
  void DrawWrapped(HDC hdc, std::wstring_view text, const RECT& rect) const;
  // One paragraph of DrawWrapped from `top`; returns the next line's top.
  int DrawParagraph(HDC hdc, std::wstring_view para, const RECT& rect,
                    int top) const;

  int line_height() const { return ascent_ + descent_; }

  bool ready_ = false;
  HWND dialog_ = NULL;
  HFONT dialog_font_ = NULL;  // the dialog's own font (not ours)
  HFONT lao_ = NULL;
  HFONT latin_ = NULL;
  int ascent_ = 0;   // the larger tmAscent of the two fonts
  int descent_ = 0;  // the larger tmDescent of the two fonts
  int unit_ = 1;     // padding: the Latin font's average character width
  std::vector<std::pair<HWND, Kind>> subclassed_;
  std::vector<HWND> refonted_;  // controls given lao_ or latin_
};
