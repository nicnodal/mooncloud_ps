// Windows dialog: live preview (drag to aim), yaw / pitch / roll, options.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <cstdio>
#include <cwchar>
#include "terminology.h"
#include "ui.h"

namespace mooncloud {
namespace {

enum { idSlider = 100, idEdit = 110, idLayout = 120, idSampling, idReset };
const wchar_t* const kNames[3] = {L"Yaw", L"Pitch", L"Roll"};

struct State {
  const Preview* src;
  EquirectParams p;
  std::vector<float> rotated;
  std::vector<uint32_t> bgra;
  RECT view{};
  bool updating = false, dragging = false;
  POINT last{};
  HFONT font = nullptr;
  double* angle(int i) { return i == 0 ? &p.yawDeg : i == 1 ? &p.pitchDeg : &p.rollDeg; }
};

double wrap180(double d) {
  d = std::fmod(d, 360.0);
  return d > 180 ? d - 360 : d < -180 ? d + 360 : d;
}

uint8_t display(float v, bool linear) {
  if (!(v > 0)) return 0;
  if (v >= 1) return 255;
  if (linear) v = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f;
  return (uint8_t)(v * 255 + 0.5f);
}

void renderPreview(HWND dlg, State& s) {
  const Preview& v = *s.src;
  EquirectParams q = s.p;
  q.maxSamples = 2;
  q.sampling = Sampling::Smooth;
  const long long stride = (long long)v.width * 4;
  ImageF in{const_cast<float*>(v.rgba.data()), v.width, v.height, 4, stride};
  s.rotated.resize(v.rgba.size());
  ImageF out{s.rotated.data(), v.width, v.height, 4, stride};
  EquirectTransform(q, v.width, v.height).render(in, out, 0, v.height);
  s.bgra.resize((size_t)v.width * v.height);
  for (int y = 0; y < v.height; ++y)
    for (int x = 0; x < v.width; ++x) {
      const float* p = &s.rotated[((size_t)y * v.width + x) * 4];
      const int check = ((x / 8 + y / 8) & 1) ? 110 : 80;  // transparency checkerboard
      const float a = std::max(0.0f, std::min(1.0f, p[3]));
      uint32_t c = 0;
      for (int i = 0; i < 3; ++i) {
        // Un-premultiply, encode, then composite over the checkerboard.
        const float col = a > 1e-6f ? p[i] / a : 0.0f;
        c = (c << 8) | (uint32_t)(display(col, v.linear) * a + check * (1 - a));
      }
      s.bgra[(size_t)y * v.width + x] = c;
    }
  InvalidateRect(dlg, &s.view, FALSE);
}

void showAngle(HWND dlg, State& s, int i, bool edit) {
  s.updating = true;
  SendDlgItemMessageW(dlg, idSlider + i, TBM_SETPOS, TRUE, (LPARAM)std::lround(*s.angle(i) * 10) + 1800);
  if (edit) {
    wchar_t t[32];
    swprintf(t, 32, L"%.2f", *s.angle(i));
    SetDlgItemTextW(dlg, idEdit + i, t);
  }
  s.updating = false;
}

void showAll(HWND dlg, State& s) {
  for (int i = 0; i < 3; ++i) showAngle(dlg, s, i, true);
  SendDlgItemMessageW(dlg, idLayout, CB_SETCURSEL, (WPARAM)s.p.layout, 0);
  SendDlgItemMessageW(dlg, idSampling, CB_SETCURSEL, (WPARAM)s.p.sampling, 0);
  renderPreview(dlg, s);
}

void build(HWND dlg, State& s) {
  HDC dc = GetDC(dlg);
  const double k = GetDeviceCaps(dc, LOGPIXELSX) / 96.0;
  ReleaseDC(dlg, dc);
  auto S = [k](int v) { return (int)std::lround(v * k); };
  s.font = CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  auto add = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id, int x, int y, int w, int h) {
    HWND c = CreateWindowExW(wcscmp(cls, L"EDIT") ? 0 : WS_EX_CLIENTEDGE, cls, text, WS_CHILD | WS_VISIBLE | style,
                             S(x), S(y), S(w), S(h), dlg, (HMENU)(intptr_t)id, nullptr, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)s.font, TRUE);
    return c;
  };
  const int pw = 640, ph = std::max(40, pw * s.src->height / std::max(1, s.src->width));
  s.view = {S(12), S(12), S(12 + pw), S(12 + ph)};
  int y = 12 + ph + 6;
  add(L"STATIC", L"Drag the preview to aim: sideways is yaw, up and down is pitch.", 0, -1, 12, y, 640, 18);
  y += 24;
  for (int i = 0; i < 3; ++i, y += 30) {
    add(L"STATIC", kNames[i], 0, -1, 12, y + 4, 50, 18);
    HWND t = add(TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_NOTICKS, idSlider + i, 62, y, 500, 26);
    SendMessageW(t, TBM_SETRANGE, TRUE, MAKELPARAM(0, 3600));
    SendMessageW(t, TBM_SETPAGESIZE, 0, 50);
    add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | ES_RIGHT, idEdit + i, 572, y + 1, 66, 22);
    add(L"STATIC", L"\u00B0", 0, -1, 642, y + 4, 10, 18);
  }
  y += 6;
  add(L"STATIC", L"Image", 0, -1, 12, y + 4, 50, 18);
  HWND c = add(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, idLayout, 62, y, 250, 120);
  SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"Full sphere (360 x 180)");
  SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"Sky only, half equirect (360 x 90)");
  add(L"STATIC", L"Sampling", 0, -1, 340, y + 4, 60, 18);
  c = add(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, idSampling, 402, y, 250, 120);
  SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"Smooth (bilinear)");
  SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"Sharp (bicubic, no ringing)");
  y += 40;
  add(L"BUTTON", L"Reset", WS_TABSTOP, idReset, 12, y, 80, 26);
  add(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, 484, y, 80, 26);
  add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL, 572, y, 80, 26);
  y += 38;

  RECT r{0, 0, S(664), S(y)};
  AdjustWindowRectEx(&r, (DWORD)GetWindowLongW(dlg, GWL_STYLE), FALSE, (DWORD)GetWindowLongW(dlg, GWL_EXSTYLE));
  const int w = r.right - r.left, h = r.bottom - r.top;
  MONITORINFO mi{}; mi.cbSize = sizeof mi;
  HWND parent = GetParent(dlg);
  GetMonitorInfoW(MonitorFromWindow(parent ? parent : dlg, MONITOR_DEFAULTTONEAREST), &mi);
  SetWindowPos(dlg, nullptr, (mi.rcWork.left + mi.rcWork.right - w) / 2, (mi.rcWork.top + mi.rcWork.bottom - h) / 2,
               w, h, SWP_NOZORDER);
}

INT_PTR CALLBACK proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
  State* s = (State*)GetWindowLongPtrW(dlg, DWLP_USER);
  if (msg == WM_INITDIALOG) {
    s = (State*)lp;
    SetWindowLongPtrW(dlg, DWLP_USER, lp);
    SetWindowTextW(dlg, L"Equirectangular Transform");
    build(dlg, *s);
    showAll(dlg, *s);
    return TRUE;
  }
  if (!s) return FALSE;
  switch (msg) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(dlg, &ps);
      BITMAPINFO bi{};
      bi.bmiHeader.biSize = sizeof bi.bmiHeader;
      bi.bmiHeader.biWidth = s->src->width;
      bi.bmiHeader.biHeight = -s->src->height;
      bi.bmiHeader.biPlanes = 1;
      bi.bmiHeader.biBitCount = 32;
      SetStretchBltMode(dc, HALFTONE);
      StretchDIBits(dc, s->view.left, s->view.top, s->view.right - s->view.left, s->view.bottom - s->view.top,
                    0, 0, s->src->width, s->src->height, s->bgra.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
      EndPaint(dlg, &ps);
      return TRUE;
    }
    case WM_HSCROLL: {
      const int i = GetDlgCtrlID((HWND)lp) - idSlider;
      if (i < 0 || i > 2 || s->updating) return FALSE;
      *s->angle(i) = ((int)SendMessageW((HWND)lp, TBM_GETPOS, 0, 0) - 1800) / 10.0;
      showAngle(dlg, *s, i, true);
      renderPreview(dlg, *s);
      return TRUE;
    }
    case WM_LBUTTONDOWN: {
      POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      if (PtInRect(&s->view, p)) { s->dragging = true; s->last = p; SetCapture(dlg); }
      return TRUE;
    }
    case WM_MOUSEMOVE: {
      if (!s->dragging) return FALSE;
      const double perPixel = 360.0 / (s->view.right - s->view.left);
      const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
      s->p.yawDeg = wrap180(s->p.yawDeg + (x - s->last.x) * perPixel);
      s->p.pitchDeg = wrap180(s->p.pitchDeg + (s->last.y - y) * perPixel);
      s->last = {x, y};
      showAngle(dlg, *s, 0, true);
      showAngle(dlg, *s, 1, true);
      renderPreview(dlg, *s);
      return TRUE;
    }
    case WM_LBUTTONUP:
      if (s->dragging) ReleaseCapture();
      return TRUE;
    case WM_CAPTURECHANGED:
      s->dragging = false;
      return TRUE;
    case WM_COMMAND: {
      const int id = LOWORD(wp), code = HIWORD(wp);
      if (id == IDOK || id == IDCANCEL) { EndDialog(dlg, id); return TRUE; }
      if (id == idReset) {
        s->p.yawDeg = s->p.pitchDeg = s->p.rollDeg = 0;
        showAll(dlg, *s);
        return TRUE;
      }
      if (id >= idEdit && id < idEdit + 3) {
        const int i = id - idEdit;
        if (code == EN_CHANGE && !s->updating) {
          wchar_t t[64], *end = nullptr;
          GetDlgItemTextW(dlg, id, t, 64);
          for (wchar_t* q = t; *q; ++q) if (*q == L',') *q = L'.';
          const double v = wcstod(t, &end);
          if (end != t && std::isfinite(v)) {
            *s->angle(i) = wrap180(v);
            showAngle(dlg, *s, i, false);
            renderPreview(dlg, *s);
          }
        } else if (code == EN_KILLFOCUS) {
          showAngle(dlg, *s, i, true);
        }
        return TRUE;
      }
      if (code == CBN_SELCHANGE && (id == idLayout || id == idSampling)) {
        const int v = (int)SendDlgItemMessageW(dlg, id, CB_GETCURSEL, 0, 0);
        if (id == idLayout) s->p.layout = (Layout)v; else s->p.sampling = (Sampling)v;
        renderPreview(dlg, *s);
        return TRUE;
      }
      return FALSE;
    }
    case WM_DESTROY:
      if (s->font) DeleteObject(s->font);
      s->font = nullptr;
      return TRUE;
  }
  return FALSE;
}

}  // namespace

bool showDialog(void* parent, const Preview& preview, EquirectParams& p) {
  INITCOMMONCONTROLSEX icc{sizeof icc, ICC_BAR_CLASSES};
  InitCommonControlsEx(&icc);
  State s;
  s.src = &preview;
  s.p = p;
  // Empty dialog template; controls are added in build().
  struct { DLGTEMPLATE t; WORD menu, cls, title; } tpl{};
  tpl.t.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
  tpl.t.cx = tpl.t.cy = 100;
  const INT_PTR r = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &tpl.t, (HWND)parent, proc, (LPARAM)&s);
  if (r != IDOK) return false;
  p = s.p;
  return true;
}

void showAbout(void* parent) {
  MessageBoxA((HWND)parent, "Mooncloud Equirectangular Transform 1.0\nRotates equirectangular panoramas in yaw, pitch and roll.",
              mcPluginName, MB_OK | MB_ICONINFORMATION);
}

}  // namespace mooncloud
