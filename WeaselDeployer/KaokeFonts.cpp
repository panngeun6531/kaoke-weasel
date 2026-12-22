#include "stdafx.h"
#include "KaokeFonts.h"

#include <uxtheme.h>
#include <vssym32.h>

#include <iterator>

#pragma comment(lib, "uxtheme.lib")

namespace ks = kaoke::settings;

// Kaoke R11: nothing here logs or prints; the texts drawn are the
// controls' own.

namespace {

// The Lao letter KO (U+0E81): its ink height sizes the Lao font.
constexpr wchar_t kLaoKo = 0x0E81;
// The size (pixels per em) the ink heights are measured at: large, so that
// rounding to whole pixels does not matter.
constexpr LONG kCalibrationEm = 1024;
// The longest list view or header text read (the Full word is at most 100).
constexpr int kTextMax = 512;

std::wstring WindowText(HWND hwnd) {
  const int length = ::GetWindowTextLengthW(hwnd);
  if (length <= 0)
    return std::wstring();
  std::wstring text(static_cast<size_t>(length) + 1, L'\0');
  const int got = ::GetWindowTextW(hwnd, &text[0], length + 1);
  text.resize(got > 0 ? static_cast<size_t>(got) : 0);
  return text;
}

bool ClassIs(HWND hwnd, const wchar_t* name) {
  wchar_t found[64] = {};
  return ::GetClassNameW(hwnd, found, 64) > 0 && ::lstrcmpiW(found, name) == 0;
}

bool HighContrast() {
  HIGHCONTRASTW contrast = {};
  contrast.cbSize = sizeof(contrast);
  return ::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast),
                                 &contrast, 0) &&
         (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

// The text colour for `part` in `state`: the theme's (for a disabled state
// only when the theme gives it its own colour, else COLOR_GRAYTEXT); the
// system colours in high contrast or without a theme.
COLORREF TextColor(HTHEME theme, int part, int state, int normal_state,
                   bool disabled, int system_color) {
  if (theme != NULL && !HighContrast()) {
    COLORREF color = 0;
    if (SUCCEEDED(::GetThemeColor(theme, part, state, TMT_TEXTCOLOR, &color))) {
      if (!disabled)
        return color;
      COLORREF normal = 0;
      if (FAILED(::GetThemeColor(theme, part, normal_state, TMT_TEXTCOLOR,
                                 &normal)) ||
          normal != color)
        return color;
    }
  }
  return ::GetSysColor(disabled ? COLOR_GRAYTEXT : system_color);
}

// A dotted focus rectangle (XOR), as Windows draws it.
void FocusRect(HDC hdc, const RECT& rect) {
  const COLORREF text = ::SetTextColor(hdc, RGB(0, 0, 0));
  const COLORREF back = ::SetBkColor(hdc, RGB(255, 255, 255));
  ::DrawFocusRect(hdc, &rect);
  ::SetTextColor(hdc, text);
  ::SetBkColor(hdc, back);
}

bool FocusCues(HWND hwnd) {
  return (::SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS) == 0;
}

int CALLBACK AddFamily(const LOGFONTW* font,
                       const TEXTMETRICW*,
                       DWORD,
                       LPARAM param) {
  auto* names = reinterpret_cast<std::vector<std::wstring>*>(param);
  try {
    names->push_back(font->lfFaceName);
  } catch (...) {
    return 0;
  }
  return 1;
}

// The font families installed (EnumFontFamiliesExW; nothing is written).
std::vector<std::wstring> InstalledFonts(HDC hdc) {
  std::vector<std::wstring> names;
  LOGFONTW filter = {};
  filter.lfCharSet = DEFAULT_CHARSET;
  ::EnumFontFamiliesExW(hdc, &filter, &AddFamily,
                        reinterpret_cast<LPARAM>(&names), 0);
  return names;
}

// `base` (the dialog's font) with another face and height.
HFONT MakeFont(const LOGFONTW& base, const std::wstring& face, LONG height) {
  LOGFONTW font = base;
  font.lfHeight = height;
  font.lfWidth = 0;
  font.lfCharSet = DEFAULT_CHARSET;
  ::lstrcpynW(font.lfFaceName, face.c_str(), LF_FACESIZE);
  return ::CreateFontIndirectW(&font);
}

// The ink height of KO in `face` at kCalibrationEm pixels per em; 0 when it
// cannot be measured.
int InkHeight(HDC hdc, const LOGFONTW& base, const std::wstring& face) {
  HFONT font = MakeFont(base, face, -kCalibrationEm);
  if (font == NULL)
    return 0;
  const HGDIOBJ old = ::SelectObject(hdc, font);
  GLYPHMETRICS metrics = {};
  const MAT2 identity = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};
  const DWORD result = ::GetGlyphOutlineW(hdc, kLaoKo, GGO_METRICS, &metrics,
                                          0, NULL, &identity);
  ::SelectObject(hdc, old);
  ::DeleteObject(font);
  return result == GDI_ERROR ? 0 : static_cast<int>(metrics.gmBlackBoxY);
}

}  // namespace

KaokeFonts::~KaokeFonts() {
  Detach();
}

void KaokeFonts::Attach(HWND dialog) {
  Detach();
  dialog_ = dialog;
  dialog_font_ =
      reinterpret_cast<HFONT>(::SendMessageW(dialog, WM_GETFONT, 0, 0));
  LOGFONTW base = {};
  if (dialog_font_ == NULL ||
      ::GetObjectW(dialog_font_, sizeof(base), &base) == 0)
    return;
  HDC hdc = ::GetDC(dialog);
  if (hdc == NULL)
    return;
  try {
    const std::vector<std::wstring> installed = InstalledFonts(hdc);
    const std::vector<std::wstring> lao_chain(std::begin(ks::kLaoFontChain),
                                              std::end(ks::kLaoFontChain));
    const std::vector<std::wstring> latin_chain(
        std::begin(ks::kLatinFontChain), std::end(ks::kLatinFontChain));
    const std::wstring lao_face = ks::PickFont(installed, lao_chain);
    const std::wstring latin_face = ks::PickFont(installed, latin_chain);
    // The Latin font: the dialog's size (9 pt at the dialog's DPI). The Lao
    // font: scaled so that its KO is as high as the dialog font's (Leelawadee
    // UI 9 pt), measured, not assumed.
    const int reference_ink = InkHeight(hdc, base, base.lfFaceName);
    const int lao_ink = InkHeight(hdc, base, lao_face);
    lao_ = MakeFont(base, lao_face,
                    ks::ScaleFontHeight(base.lfHeight, reference_ink, lao_ink));
    latin_ = MakeFont(base, latin_face, base.lfHeight);
    if (lao_ != NULL && latin_ != NULL) {
      TEXTMETRICW lao_metrics = {};
      TEXTMETRICW latin_metrics = {};
      const HGDIOBJ old = ::SelectObject(hdc, lao_);
      const BOOL lao_ok = ::GetTextMetricsW(hdc, &lao_metrics);
      ::SelectObject(hdc, latin_);
      const BOOL latin_ok = ::GetTextMetricsW(hdc, &latin_metrics);
      ::SelectObject(hdc, old);
      if (lao_ok && latin_ok) {
        ascent_ = lao_metrics.tmAscent > latin_metrics.tmAscent
                      ? lao_metrics.tmAscent
                      : latin_metrics.tmAscent;
        descent_ = lao_metrics.tmDescent > latin_metrics.tmDescent
                       ? lao_metrics.tmDescent
                       : latin_metrics.tmDescent;
        unit_ = latin_metrics.tmAveCharWidth > 0
                    ? latin_metrics.tmAveCharWidth
                    : 1;
        ready_ = true;
      }
    }
  } catch (...) {
    ready_ = false;
  }
  ::ReleaseDC(dialog, hdc);
  if (!ready_) {
    Detach();
    return;
  }
  try {
    for (HWND child = ::GetWindow(dialog, GW_CHILD); child != NULL;
         child = ::GetWindow(child, GW_HWNDNEXT)) {
      const LONG style = ::GetWindowLongW(child, GWL_STYLE);
      if (ClassIs(child, L"Static")) {
        const LONG type = style & SS_TYPEMASK;
        if (type == SS_LEFT || type == SS_LEFTNOWORDWRAP)
          Subclass(child, kStaticText);
      } else if (ClassIs(child, L"Button")) {
        if ((style & BS_TYPEMASK) == BS_GROUPBOX)
          Subclass(child, kGroupBox);
      } else if (ClassIs(child, L"SysListView32")) {
        SetControlFont(child, lao_);
        HWND header = ListView_GetHeader(child);
        if (header != NULL)
          SetControlFont(header, lao_);
        Subclass(child, kListView);
      } else if (ClassIs(child, L"Edit")) {
        SetControlFont(child, lao_);  // the Full word
      } else if (ClassIs(child, L"ComboBox")) {
        SetControlFont(child, latin_);  // the Short word and its list
      }
    }
  } catch (...) {
    Detach();
  }
}

void KaokeFonts::Detach() {
  for (const auto& entry : subclassed_)
    ::RemoveWindowSubclass(entry.first, &KaokeFonts::SubclassProc,
                           entry.second);
  subclassed_.clear();
  for (HWND hwnd : refonted_) {
    if (::IsWindow(hwnd))
      ::SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(dialog_font_),
                     FALSE);
  }
  refonted_.clear();
  if (lao_ != NULL) {
    ::DeleteObject(lao_);
    lao_ = NULL;
  }
  if (latin_ != NULL) {
    ::DeleteObject(latin_);
    latin_ = NULL;
  }
  ready_ = false;
  dialog_ = NULL;
  dialog_font_ = NULL;
}

void KaokeFonts::Subclass(HWND hwnd, Kind kind) {
  subclassed_.emplace_back(hwnd, kind);
  if (!::SetWindowSubclass(hwnd, &KaokeFonts::SubclassProc, kind,
                           reinterpret_cast<DWORD_PTR>(this)))
    subclassed_.pop_back();
}

void KaokeFonts::SetControlFont(HWND hwnd, HFONT font) {
  refonted_.push_back(hwnd);
  ::SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

LRESULT CALLBACK KaokeFonts::SubclassProc(HWND hwnd,
                                          UINT message,
                                          WPARAM wparam,
                                          LPARAM lparam,
                                          UINT_PTR kind,
                                          DWORD_PTR data) {
  const KaokeFonts* self = reinterpret_cast<const KaokeFonts*>(data);
  const bool painted = kind == kStaticText || kind == kGroupBox;
  switch (message) {
    case WM_PAINT:
    case WM_PRINTCLIENT:
      if (painted) {
        PAINTSTRUCT paint = {};
        HDC hdc = message == WM_PAINT ? ::BeginPaint(hwnd, &paint)
                                      : reinterpret_cast<HDC>(wparam);
        if (hdc != NULL) {
          const int saved = ::SaveDC(hdc);
          try {
            if (kind == kGroupBox)
              self->PaintGroupBox(hwnd, hdc);
            else
              self->PaintStatic(hwnd, hdc);
          } catch (...) {
          }
          if (saved != 0)
            ::RestoreDC(hdc, saved);
        }
        if (message == WM_PAINT)
          ::EndPaint(hwnd, &paint);
        return 0;
      }
      break;
    case WM_SETTEXT:
    case WM_ENABLE:
    case WM_UPDATEUISTATE:
      if (painted) {
        // The control may draw itself here: draw it again our way.
        const LRESULT result = ::DefSubclassProc(hwnd, message, wparam, lparam);
        ::InvalidateRect(hwnd, NULL, FALSE);
        return result;
      }
      break;
    case WM_NOTIFY:
      if (kind == kListView) {
        LRESULT result = 0;
        bool handled = false;
        try {
          handled = self->OnHeaderNotify(
              hwnd, reinterpret_cast<NMHDR*>(lparam), &result);
        } catch (...) {
          handled = false;
        }
        if (handled)
          return result;
      }
      break;
    case WM_NCDESTROY:
      ::RemoveWindowSubclass(hwnd, &KaokeFonts::SubclassProc, kind);
      break;
  }
  return ::DefSubclassProc(hwnd, message, wparam, lparam);
}

// ---- static texts and group boxes ----

void KaokeFonts::PaintStatic(HWND hwnd, HDC hdc) const {
  RECT rect = {};
  ::GetClientRect(hwnd, &rect);
  // The dialog's background and text colour, as the static itself asks.
  HBRUSH brush = reinterpret_cast<HBRUSH>(
      ::SendMessageW(::GetParent(hwnd), WM_CTLCOLORSTATIC,
                     reinterpret_cast<WPARAM>(hdc),
                     reinterpret_cast<LPARAM>(hwnd)));
  if (brush == NULL)
    brush = ::GetSysColorBrush(COLOR_BTNFACE);
  ::FillRect(hdc, &rect, brush);
  if (!::IsWindowEnabled(hwnd))
    ::SetTextColor(hdc, ::GetSysColor(COLOR_GRAYTEXT));
  const std::wstring text = WindowText(hwnd);
  if ((::GetWindowLongW(hwnd, GWL_STYLE) & SS_TYPEMASK) == SS_LEFTNOWORDWRAP)
    DrawLine(hdc, text, rect, 0);
  else
    DrawWrapped(hdc, text, rect);
}

void KaokeFonts::PaintGroupBox(HWND hwnd, HDC hdc) const {
  RECT rect = {};
  ::GetClientRect(hwnd, &rect);
  const std::wstring text = WindowText(hwnd);
  const bool disabled = !::IsWindowEnabled(hwnd);
  const int line = line_height();
  HBRUSH brush = reinterpret_cast<HBRUSH>(
      ::SendMessageW(::GetParent(hwnd), WM_CTLCOLORSTATIC,
                     reinterpret_cast<WPARAM>(hdc),
                     reinterpret_cast<LPARAM>(hwnd)));
  if (brush == NULL)
    brush = ::GetSysColorBrush(COLOR_BTNFACE);
  const COLORREF parent_color = ::GetTextColor(hdc);
  // The caption: one unit in from the left, half a unit of space around it.
  const int pad = unit_ / 2 > 0 ? unit_ / 2 : 1;
  const int text_left = rect.left + unit_ + pad;
  int text_right = text_left + MeasureRuns(hdc, ks::SplitScriptRuns(text));
  if (text_right > rect.right - unit_ - pad)
    text_right = rect.right - unit_ - pad;
  const RECT caption = {text_left - pad, rect.top, text_right + pad,
                        rect.top + line};
  // The caption's band first (whatever was drawn there before), then the
  // frame around everything but the caption, then the caption.
  const RECT band = {rect.left, rect.top, rect.right, rect.top + line};
  ::FillRect(hdc, &band, brush);
  RECT frame = rect;
  frame.top += line / 2;
  HTHEME theme = ::OpenThemeData(hwnd, L"Button");
  const int saved = ::SaveDC(hdc);
  if (!text.empty())
    ::ExcludeClipRect(hdc, caption.left, caption.top, caption.right,
                      caption.bottom);
  if (theme != NULL)
    ::DrawThemeBackground(theme, hdc, BP_GROUPBOX,
                          disabled ? GBS_DISABLED : GBS_NORMAL, &frame, NULL);
  else
    ::DrawEdge(hdc, &frame, EDGE_ETCHED, BF_RECT);
  if (saved != 0)
    ::RestoreDC(hdc, saved);
  if (!text.empty()) {
    ::SetTextColor(hdc, disabled ? TextColor(theme, BP_GROUPBOX, GBS_DISABLED,
                                             GBS_NORMAL, true, COLOR_WINDOWTEXT)
                                 : parent_color);
    const RECT label = {text_left, rect.top, text_right, rect.top + line};
    DrawLine(hdc, text, label, 0);
  }
  if (theme != NULL)
    ::CloseThemeData(theme);
}

// ---- buttons, radio buttons, check boxes ----

bool KaokeFonts::OnCustomDraw(NMHDR* hdr, LRESULT* result) {
  if (!ready_ || hdr == nullptr || result == nullptr ||
      hdr->code != NM_CUSTOMDRAW)
    return false;
  const bool button = ClassIs(hdr->hwndFrom, L"Button");
  const bool list = !button && ClassIs(hdr->hwndFrom, L"SysListView32");
  if (!button && !list)
    return false;
  NMCUSTOMDRAW* cd = reinterpret_cast<NMCUSTOMDRAW*>(hdr);
  const int saved = cd->hdc != NULL ? ::SaveDC(cd->hdc) : 0;
  bool handled = false;
  try {
    if (button) {
      handled = DrawButton(cd, result);
    } else {
      *result = DrawListView(reinterpret_cast<NMLVCUSTOMDRAW*>(hdr));
      handled = true;
    }
  } catch (...) {
    handled = false;
  }
  if (saved != 0)
    ::RestoreDC(cd->hdc, saved);
  return handled;
}

bool KaokeFonts::DrawButton(NMCUSTOMDRAW* cd, LRESULT* result) const {
  HWND button = cd->hdr.hwndFrom;
  const LONG style = ::GetWindowLongW(button, GWL_STYLE);
  const LONG type = style & BS_TYPEMASK;
  int part = 0;
  if (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON)
    part = BP_PUSHBUTTON;
  else if (type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON)
    part = BP_RADIOBUTTON;
  else if (type == BS_CHECKBOX || type == BS_AUTOCHECKBOX ||
           type == BS_3STATE || type == BS_AUTO3STATE)
    part = BP_CHECKBOX;
  if (part == 0 || (style & (BS_BITMAP | BS_ICON | BS_PUSHLIKE)) != 0 ||
      cd->dwDrawStage != CDDS_PREPAINT || cd->hdc == NULL)
    return false;

  HDC hdc = cd->hdc;
  const RECT rect = cd->rc;
  const LRESULT state = ::SendMessageW(button, BM_GETSTATE, 0, 0);
  const bool disabled =
      !::IsWindowEnabled(button) || (cd->uItemState & CDIS_DISABLED) != 0;
  const bool pressed =
      (state & BST_PUSHED) != 0 || (cd->uItemState & CDIS_SELECTED) != 0;
  const bool hot = (cd->uItemState & CDIS_HOT) != 0;
  const bool focused = ::GetFocus() == button;
  const bool cues = FocusCues(button);
  const std::wstring text = WindowText(button);  // the accessible name
  HTHEME theme = ::OpenThemeData(button, L"Button");
  ::SetBkMode(hdc, TRANSPARENT);

  if (part == BP_PUSHBUTTON) {
    const bool is_default =
        type == BS_DEFPUSHBUTTON || (cd->uItemState & CDIS_DEFAULT) != 0;
    const int part_state = disabled  ? PBS_DISABLED
                           : pressed ? PBS_PRESSED
                           : hot     ? PBS_HOT
                           : is_default ? PBS_DEFAULTED
                                        : PBS_NORMAL;
    RECT content = rect;
    if (theme != NULL) {
      if (::IsThemeBackgroundPartiallyTransparent(theme, part, part_state))
        ::DrawThemeParentBackground(button, hdc, &rect);
      ::DrawThemeBackground(theme, hdc, part, part_state, &rect, NULL);
      if (FAILED(::GetThemeBackgroundContentRect(theme, hdc, part, part_state,
                                                 &rect, &content)))
        content = rect;
    } else {
      RECT face = rect;
      ::FillRect(hdc, &face, ::GetSysColorBrush(COLOR_BTNFACE));
      if (is_default) {
        ::FrameRect(hdc, &face, ::GetSysColorBrush(COLOR_WINDOWFRAME));
        ::InflateRect(&face, -::GetSystemMetrics(SM_CXBORDER),
                      -::GetSystemMetrics(SM_CYBORDER));
      }
      ::DrawFrameControl(hdc, &face, DFC_BUTTON,
                         DFCS_BUTTONPUSH | (pressed ? DFCS_PUSHED : 0) |
                             (disabled ? DFCS_INACTIVE : 0));
      content = face;
      ::InflateRect(&content, -::GetSystemMetrics(SM_CXEDGE),
                    -::GetSystemMetrics(SM_CYEDGE));
    }
    ::SetTextColor(hdc, TextColor(theme, part, part_state, PBS_NORMAL,
                                  disabled, COLOR_BTNTEXT));
    DrawLine(hdc, text, content, kCenter | kVCenter);
    if (focused && cues)
      FocusRect(hdc, content);
  } else {
    const bool checked = (state & BST_CHECKED) != 0;
    const bool mixed = (state & BST_INDETERMINATE) != 0;
    int normal_state = 0;
    if (part == BP_RADIOBUTTON)
      normal_state = checked ? RBS_CHECKEDNORMAL : RBS_UNCHECKEDNORMAL;
    else
      normal_state = checked ? CBS_CHECKEDNORMAL
                     : mixed ? CBS_MIXEDNORMAL
                             : CBS_UNCHECKEDNORMAL;
    // Each group is NORMAL, HOT, PRESSED, DISABLED.
    const int part_state =
        normal_state + (disabled ? 3 : pressed ? 2 : hot ? 1 : 0);
    if (FAILED(::DrawThemeParentBackground(button, hdc, &rect)))
      ::FillRect(hdc, &rect, ::GetSysColorBrush(COLOR_BTNFACE));
    SIZE glyph = {};
    if (theme == NULL ||
        FAILED(::GetThemePartSize(theme, hdc, part, part_state, NULL, TS_DRAW,
                                  &glyph))) {
      glyph.cx = ::GetSystemMetrics(SM_CXMENUCHECK);
      glyph.cy = ::GetSystemMetrics(SM_CYMENUCHECK);
    }
    RECT box = rect;
    box.top = rect.top + (rect.bottom - rect.top - glyph.cy) / 2;
    box.bottom = box.top + glyph.cy;
    box.right = box.left + glyph.cx;
    if (theme != NULL) {
      ::DrawThemeBackground(theme, hdc, part, part_state, &box, NULL);
    } else {
      ::DrawFrameControl(
          hdc, &box, DFC_BUTTON,
          (part == BP_RADIOBUTTON ? DFCS_BUTTONRADIO : DFCS_BUTTONCHECK) |
              (checked ? DFCS_CHECKED : 0) | (pressed ? DFCS_PUSHED : 0) |
              (disabled ? DFCS_INACTIVE : 0));
    }
    RECT label = rect;
    label.left = box.right + (unit_ / 2 > 0 ? unit_ / 2 : 1);
    ::SetTextColor(hdc, TextColor(theme, part, part_state, normal_state,
                                  disabled, COLOR_BTNTEXT));
    RECT drawn = {};
    DrawLine(hdc, text, label, kVCenter, &drawn);
    if (focused && cues && !text.empty()) {
      RECT focus = drawn;
      ::InflateRect(&focus, ::GetSystemMetrics(SM_CXFOCUSBORDER), 0);
      ::IntersectRect(&focus, &focus, &rect);
      FocusRect(hdc, focus);
    }
  }
  if (theme != NULL)
    ::CloseThemeData(theme);
  *result = CDRF_SKIPDEFAULT;
  return true;
}

// ---- the list view ----

LRESULT KaokeFonts::DrawListView(NMLVCUSTOMDRAW* cd) const {
  HWND list = cd->nmcd.hdr.hwndFrom;
  switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
      return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
      // The cells below draw the selection, CDDS_ITEMPOSTPAINT the focus
      // rectangle: the list view draws neither.
      cd->nmcd.uItemState &= ~static_cast<UINT>(CDIS_SELECTED | CDIS_FOCUS);
      return CDRF_NOTIFYSUBITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM:
      if (cd->nmcd.hdc == NULL)
        return CDRF_DODEFAULT;
      DrawListCell(list, cd);
      return CDRF_SKIPDEFAULT;
    case CDDS_ITEMPOSTPAINT:
      if (cd->nmcd.hdc != NULL)
        DrawListFocus(list, cd);
      return CDRF_DODEFAULT;
    default:
      return CDRF_DODEFAULT;
  }
}

void KaokeFonts::DrawListCell(HWND list, NMLVCUSTOMDRAW* cd) const {
  HDC hdc = cd->nmcd.hdc;
  const int item = static_cast<int>(cd->nmcd.dwItemSpec);
  const int sub = cd->iSubItem;
  RECT cell = {};
  if (!ListView_GetSubItemRect(list, item, sub, LVIR_BOUNDS, &cell))
    return;
  if (sub == 0)  // subitem 0's bounds are the whole row
    cell.right = cell.left + ListView_GetColumnWidth(list, 0);
  const bool selected =
      (ListView_GetItemState(list, item, LVIS_SELECTED) & LVIS_SELECTED) != 0;
  const bool focused = ::GetFocus() == list;
  const bool always =
      (::GetWindowLongW(list, GWL_STYLE) & LVS_SHOWSELALWAYS) != 0;
  COLORREF back = 0;
  COLORREF fore = 0;
  if (selected && focused) {
    back = ::GetSysColor(COLOR_HIGHLIGHT);
    fore = ::GetSysColor(COLOR_HIGHLIGHTTEXT);
  } else if (selected && always) {
    back = ::GetSysColor(COLOR_BTNFACE);
    fore = ::GetSysColor(COLOR_BTNTEXT);
  } else {
    back = ListView_GetBkColor(list);
    if (back == CLR_NONE || back == CLR_DEFAULT)
      back = ::GetSysColor(COLOR_WINDOW);
    fore = ::GetSysColor(::IsWindowEnabled(list) ? COLOR_WINDOWTEXT
                                                 : COLOR_GRAYTEXT);
  }
  ::SetDCBrushColor(hdc, back);
  ::FillRect(hdc, &cell, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
  wchar_t text[kTextMax] = {};
  LVITEMW lvi = {};
  lvi.iSubItem = sub;
  lvi.pszText = text;
  lvi.cchTextMax = kTextMax;
  ::SendMessageW(list, LVM_GETITEMTEXTW, static_cast<WPARAM>(item),
                 reinterpret_cast<LPARAM>(&lvi));
  ::SetTextColor(hdc, fore);
  RECT label = cell;
  label.left += unit_;
  label.right -= unit_ / 2;
  DrawLine(hdc, text, label, kVCenter | kEllipsis);
}

void KaokeFonts::DrawListFocus(HWND list, NMLVCUSTOMDRAW* cd) const {
  const int item = static_cast<int>(cd->nmcd.dwItemSpec);
  if (::GetFocus() != list || !FocusCues(list))
    return;
  if ((ListView_GetItemState(list, item, LVIS_FOCUSED) & LVIS_FOCUSED) == 0)
    return;
  RECT row = {};
  if (ListView_GetItemRect(list, item, &row, LVIR_BOUNDS))
    FocusRect(cd->nmcd.hdc, row);
}

bool KaokeFonts::OnHeaderNotify(HWND list, NMHDR* hdr, LRESULT* result) const {
  if (!ready_ || hdr == nullptr || hdr->code != NM_CUSTOMDRAW ||
      hdr->hwndFrom != ListView_GetHeader(list))
    return false;
  NMCUSTOMDRAW* cd = reinterpret_cast<NMCUSTOMDRAW*>(hdr);
  if (cd->dwDrawStage == CDDS_PREPAINT) {
    *result = CDRF_NOTIFYITEMDRAW;
    return true;
  }
  if (cd->dwDrawStage != CDDS_ITEMPREPAINT || cd->hdc == NULL)
    return false;
  const int saved = ::SaveDC(cd->hdc);
  bool drawn = true;
  try {
    DrawHeaderItem(hdr->hwndFrom, cd);
  } catch (...) {
    drawn = false;  // the header draws the item itself
  }
  if (saved != 0)
    ::RestoreDC(cd->hdc, saved);
  if (!drawn)
    return false;
  *result = CDRF_SKIPDEFAULT;
  return true;
}

void KaokeFonts::DrawHeaderItem(HWND header, NMCUSTOMDRAW* cd) const {
  HDC hdc = cd->hdc;
  const RECT rect = cd->rc;
  const bool pressed = (cd->uItemState & CDIS_SELECTED) != 0;
  const bool hot = (cd->uItemState & CDIS_HOT) != 0;
  const bool disabled = !::IsWindowEnabled(header);
  const int state = pressed ? HIS_PRESSED : hot ? HIS_HOT : HIS_NORMAL;
  HTHEME theme = ::OpenThemeData(header, L"Header");
  if (theme != NULL) {
    ::DrawThemeBackground(theme, hdc, HP_HEADERITEM, state, &rect, NULL);
  } else {
    RECT face = rect;
    ::DrawFrameControl(hdc, &face, DFC_BUTTON,
                       DFCS_BUTTONPUSH | (pressed ? DFCS_PUSHED : 0));
  }
  wchar_t text[kTextMax] = {};
  HDITEMW item = {};
  item.mask = HDI_TEXT;
  item.pszText = text;
  item.cchTextMax = kTextMax;
  ::SendMessageW(header, HDM_GETITEMW, static_cast<WPARAM>(cd->dwItemSpec),
                 reinterpret_cast<LPARAM>(&item));
  ::SetTextColor(hdc, TextColor(theme, HP_HEADERITEM, state, HIS_NORMAL,
                                disabled, COLOR_BTNTEXT));
  RECT label = rect;
  label.left += unit_;
  label.right -= unit_;
  DrawLine(hdc, text, label, kVCenter | kEllipsis);
  if (theme != NULL)
    ::CloseThemeData(theme);
}

// ---- text ----

int KaokeFonts::MeasureRuns(HDC hdc,
                            const std::vector<ks::ScriptRun>& runs) const {
  int width = 0;
  const HGDIOBJ old = ::SelectObject(hdc, latin_);
  for (const ks::ScriptRun& run : runs) {
    if (run.text.empty())
      continue;
    ::SelectObject(hdc, run.lao ? lao_ : latin_);
    SIZE size = {};
    if (::GetTextExtentPoint32W(hdc, run.text.c_str(),
                                static_cast<int>(run.text.size()), &size))
      width += size.cx;
  }
  ::SelectObject(hdc, old);
  return width;
}

void KaokeFonts::DrawRuns(HDC hdc,
                          const std::vector<ks::ScriptRun>& runs,
                          int x,
                          int baseline,
                          const RECT& clip) const {
  // Every run on the same baseline: each font is placed by its own ascent.
  const UINT old_align =
      ::SetTextAlign(hdc, TA_LEFT | TA_BASELINE | TA_NOUPDATECP);
  const int old_mode = ::SetBkMode(hdc, TRANSPARENT);
  const HGDIOBJ old_font = ::SelectObject(hdc, latin_);
  for (const ks::ScriptRun& run : runs) {
    if (run.text.empty())
      continue;
    ::SelectObject(hdc, run.lao ? lao_ : latin_);
    const int length = static_cast<int>(run.text.size());
    ::ExtTextOutW(hdc, x, baseline, ETO_CLIPPED, &clip, run.text.c_str(),
                  static_cast<UINT>(length), NULL);
    SIZE size = {};
    if (::GetTextExtentPoint32W(hdc, run.text.c_str(), length, &size))
      x += size.cx;
  }
  ::SelectObject(hdc, old_font);
  if (old_mode != 0)
    ::SetBkMode(hdc, old_mode);
  if (old_align != GDI_ERROR)
    ::SetTextAlign(hdc, old_align);
}

void KaokeFonts::DrawLine(HDC hdc,
                          std::wstring_view text,
                          const RECT& rect,
                          unsigned flags,
                          RECT* drawn) const {
  std::vector<ks::ScriptRun> runs = ks::SplitScriptRuns(text);
  const int avail = rect.right - rect.left;
  int width = MeasureRuns(hdc, runs);
  if ((flags & kEllipsis) != 0 && width > avail) {
    // The longest start of the text (whole clusters) that fits with an ellipsis.
    std::vector<ks::ScriptRun> cut;
    for (size_t k = text.size(); k-- > 1;) {
      if (!ks::CanBreakBefore(text, k))
        continue;
      cut = ks::SplitScriptRuns(text.substr(0, k));
      cut.push_back(ks::ScriptRun{L"\u2026", false});
      if (MeasureRuns(hdc, cut) <= avail)
        break;
      cut.clear();
    }
    if (cut.empty())
      cut.push_back(ks::ScriptRun{L"\u2026", false});
    runs.swap(cut);
    width = MeasureRuns(hdc, runs);
  }
  int x = rect.left;
  if ((flags & kCenter) != 0 && width < avail)
    x += (avail - width) / 2;
  int top = rect.top;
  if ((flags & kVCenter) != 0)
    top += (rect.bottom - rect.top - line_height()) / 2;
  DrawRuns(hdc, runs, x, top + ascent_, rect);
  if (drawn != nullptr) {
    drawn->left = x;
    drawn->top = top;
    drawn->right = x + width < rect.right ? x + width : rect.right;
    drawn->bottom = top + line_height();
  }
}

void KaokeFonts::DrawWrapped(HDC hdc,
                             std::wstring_view text,
                             const RECT& rect) const {
  int top = rect.top;
  size_t start = 0;
  while (top < rect.bottom) {
    size_t end = text.find(L'\n', start);
    if (end == std::wstring_view::npos)
      end = text.size();
    std::wstring_view para = text.substr(start, end - start);
    if (!para.empty() && para.back() == L'\r')
      para.remove_suffix(1);
    top = DrawParagraph(hdc, para, rect, top);
    if (end >= text.size())
      break;
    start = end + 1;
  }
}

int KaokeFonts::DrawParagraph(HDC hdc,
                              std::wstring_view para,
                              const RECT& rect,
                              int top) const {
  const int line = line_height();
  if (para.empty())
    return top + line;
  const size_t n = para.size();
  const int avail = rect.right - rect.left > 0 ? rect.right - rect.left : 1;
  // The script of every character, from the whole paragraph.
  std::vector<bool> lao;
  lao.reserve(n);
  for (const ks::ScriptRun& run : ks::SplitScriptRuns(para))
    lao.insert(lao.end(), run.text.size(), run.lao);
  auto runs_of = [&](size_t begin, size_t end) {
    std::vector<ks::ScriptRun> out;
    for (size_t k = begin; k < end; ++k) {
      if (out.empty() || out.back().lao != lao[k])
        out.push_back(ks::ScriptRun{std::wstring(), lao[k]});
      out.back().text.push_back(para[k]);
    }
    return out;
  };
  auto width_of = [&](size_t begin, size_t end) {
    return MeasureRuns(hdc, runs_of(begin, end));
  };
  size_t begin = 0;
  while (begin < n && top < rect.bottom) {
    // The most words that fit; a word wider than the line is cut between
    // clusters.
    size_t end = begin;
    size_t next = begin;
    while (next < n) {
      size_t word_end = next;
      while (word_end < n && para[word_end] != L' ')
        ++word_end;
      size_t after = word_end;
      while (after < n && para[after] == L' ')
        ++after;
      if (width_of(begin, word_end) <= avail) {
        end = after;
        next = after;
        continue;
      }
      if (end == begin) {
        size_t fit = begin;
        for (size_t k = begin + 1; k <= word_end; ++k) {
          if (k < word_end && !ks::CanBreakBefore(para, k))
            continue;
          if (width_of(begin, k) > avail)
            break;
          fit = k;
        }
        if (fit == begin) {  // not even one cluster fits: take one anyway
          fit = begin + 1;
          while (fit < word_end && !ks::CanBreakBefore(para, fit))
            ++fit;
        }
        end = fit;
      }
      break;
    }
    size_t shown = end;
    while (shown > begin && para[shown - 1] == L' ')
      --shown;
    DrawRuns(hdc, runs_of(begin, shown), rect.left, top + ascent_, rect);
    top += line;
    begin = end;
    while (begin < n && para[begin] == L' ')
      ++begin;
  }
  return top;
}
