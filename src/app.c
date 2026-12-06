/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Program entry: single instance, tray icon, hotkeys, the brightness flyout
 * and the schedule that follows the clock. The flyout is painted by hand
 * (draw.c) so it matches the Windows 11 look without any library.
 */
#include "dolumen.h"
#include "resource.h"
#include "version.h"
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <math.h>
#include <wchar.h>

#define WM_APP_TRAY   (WM_APP + 1)
#define WM_APP_SHOW   (WM_APP + 3)

#define TRAY_ID       1
#define HK_UP         1
#define HK_DOWN       2
#define TIMER_OSD     1
#define TIMER_RESCAN  2
#define TIMER_SCHED   3
#define SCHED_TICK_MS 20000
#define HOTKEY_STEP   10
#define WHEEL_STEP    5

enum {
    IDM_ALL_0 = 100, /* ..IDM_ALL_0 + 4: 0, 25, 50, 75, 100 % */
    IDM_RESCAN = 120,
    IDM_SCHED_ON,
    IDM_SCHED_EDIT,
    IDM_STARTUP,
    IDM_INSTALL,
    IDM_UNINSTALL,
    IDM_UPDATE,
    IDM_ABOUT,
    IDM_EXIT
};

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif

static const wchar_t FLY_CLASS[]  = L"DolumenFlyout";

static HINSTANCE g_inst;
static HANDLE g_mutex;
static HWND  g_main, g_fly;
static UINT  g_msg_taskbar;
static HICON g_tray_icon;
static int   g_tray_added;

static DispView g_view[MAX_DISPLAYS];
static int      g_nview;
static unsigned g_gen;

/* Flyout state */
static Theme g_theme;
static int   g_dpi = 96;
static HFONT g_font, g_font_title;
static int   g_font_dpi;
static int   g_focus;        /* keyboard focus row */
static int   g_show_focus;   /* draw the focus ring (after keyboard use) */
static int   g_hover = -1;   /* row under the mouse, or HOVER_* */
static int   g_drag = -1;
static int   g_wheel_acc;
static int   g_osd;          /* shown by a hotkey, without activation */
static DWORD g_closed_tick;

#define HOVER_SWITCH (-10)
#define HOVER_EDIT   (-11)

/* Schedule state */
static Schedule g_sched;
static int   g_sched_on;
static int   g_hold;         /* a change by hand is being respected */
static DWORD g_hold_tick;
static int   g_previewing;   /* the schedule window shows a value */
static int   g_saved[MAX_DISPLAYS];
static int   g_nsaved;

/* ---- helpers ------------------------------------------------------------ */

static int S(int v) { return MulDiv(v, g_dpi, 96); }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int taskbar_is_light(void)
{
    return reg_dword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", 0) != 0;
}

/* Minutes until the schedule takes over again after a change by hand. */
static int hold_minutes_left(void)
{
    DWORD gone = GetTickCount() - g_hold_tick;
    if (!g_hold || gone >= SCHED_HOLD_MS) return 0;
    return (int)((SCHED_HOLD_MS - gone + 59999) / 60000);
}

static void sched_status(wchar_t *out, size_t cap)
{
    if (!g_sched_on) {
        wcsncpy_s(out, cap, L"Schedule off", _TRUNCATE);
        return;
    }
    int v = sched_value_at(&g_sched, sched_now_minute());
    int left = hold_minutes_left();
    if (left > 0)
        swprintf(out, cap, L"Back to %d%% in %d min", v, left);
    else
        swprintf(out, cap, L"Schedule \x00B7 %d%% now", v);
}

/* ---- tray icon ---------------------------------------------------------- */

static void tray_tip(wchar_t *tip, size_t cap)
{
    wcsncpy_s(tip, cap, L"Dolumen", _TRUNCATE);
    if (!disp_ready()) {
        wcsncat_s(tip, cap, L"\nLooking for displays...", _TRUNCATE);
        return;
    }
    if (g_nview == 0) {
        wcsncat_s(tip, cap, L"\nNo adjustable display", _TRUNCATE);
        return;
    }
    for (int i = 0; i < g_nview; i++) {
        wchar_t line[128];
        swprintf(line, 128, L"\n%ls: %d%%", g_view[i].name, g_view[i].percent);
        wcsncat_s(tip, cap, line, _TRUNCATE);
    }
    if (g_sched_on) wcsncat_s(tip, cap, L"\nFollowing the schedule", _TRUNCATE);
}

static void tray_update(DWORD action)
{
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof nid);
    nid.cbSize = sizeof nid;
    nid.hWnd = g_main;
    nid.uID = TRAY_ID;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = g_tray_icon;
    tray_tip(nid.szTip, ARRAYSIZE(nid.szTip));
    if (action == NIM_ADD) {
        g_tray_added = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
        if (g_tray_added) {
            nid.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &nid);
        }
    } else if (g_tray_added) {
        Shell_NotifyIconW(action, &nid);
    }
}

static void tray_make_icon(void)
{
    HICON old = g_tray_icon;
    int size = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem());
    g_tray_icon = icon_create(size, taskbar_is_light() ? RGB(0, 0, 0) : RGB(255, 255, 255));
    if (old) DestroyIcon(old);
}

static void tray_remove(void)
{
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof nid);
    nid.cbSize = sizeof nid;
    nid.hWnd = g_main;
    nid.uID = TRAY_ID;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_tray_added = 0;
}

/* ---- flyout layout ------------------------------------------------------ */
/* All values in 96-DPI pixels; S() scales them. */
#define FLY_W      340
#define PAD        16
#define TITLE_H    22
#define TITLE_GAP  8
#define NAME_H     20
#define SLIDER_H   32
#define ROW_H      (NAME_H + SLIDER_H)
#define ROW_GAP    6
#define EMPTY_H    44
#define PCT_W      48
#define FOOT_H     44
#define SWITCH_W   40
#define SWITCH_H   20
#define EDIT_W     96

static int body_height(void)
{
    return g_nview > 0 ? g_nview * ROW_H + (g_nview - 1) * ROW_GAP : EMPTY_H;
}

static int fly_height(void) { return S(PAD + TITLE_H + TITLE_GAP + body_height() + 6 + FOOT_H); }
static int foot_top(void) { return S(PAD + TITLE_H + TITLE_GAP + body_height() + 6); }
static int row_top(int i) { return S(PAD + TITLE_H + TITLE_GAP) + i * S(ROW_H + ROW_GAP); }
static int track_x0(void) { return S(PAD + 10); }
static int track_x1(void) { return S(FLY_W - PAD - 10); }
static int track_cy(int i) { return row_top(i) + S(NAME_H) + S(SLIDER_H) / 2; }

static int row_at(int y)
{
    for (int i = 0; i < g_nview; i++)
        if (y >= row_top(i) && y < row_top(i) + S(ROW_H)) return i;
    return -1;
}

/* Row, or HOVER_SWITCH / HOVER_EDIT in the footer, or -1. */
static int hit(int x, int y)
{
    if (y >= foot_top()) {
        if (x >= S(FLY_W - PAD - EDIT_W)) return HOVER_EDIT;
        return HOVER_SWITCH;
    }
    return row_at(y);
}

static int pct_at(int x)
{
    int x0 = track_x0(), x1 = track_x1();
    return clampi((int)lround((double)(x - x0) * 100.0 / (double)(x1 - x0)), 0, 100);
}

static void make_fonts(void)
{
    if (g_font && g_font_dpi == g_dpi) return;
    if (g_font) DeleteObject(g_font);
    if (g_font_title) DeleteObject(g_font_title);
    g_font = font_make(S(14), FW_NORMAL);
    g_font_title = font_make(S(14), FW_SEMIBOLD);
    g_font_dpi = g_dpi;
}

/* ---- painting ----------------------------------------------------------- */

static void paint(HWND hwnd, HDC target)
{
    const Theme *t = &g_theme;
    Paint p;
    if (!paint_begin(&p, hwnd, target)) return;
    Canvas *cv = &p.cv;
    int w = p.w;
    cv_fill(cv, t->bg);

    /* Slider shapes first, text afterwards with GDI. */
    float x0 = (float)track_x0(), x1 = (float)track_x1();
    float tr = (float)S(2);
    for (int i = 0; i < g_nview; i++) {
        float cy = (float)track_cy(i);
        float x = x0 + (x1 - x0) * (float)g_view[i].percent / 100.0f;
        cv_capsule(cv, x0, cy, x1, cy, tr, 0.0f, t->track, 1.0f);
        cv_capsule(cv, x0, cy, x, cy, tr, 0.0f, t->accent, 1.0f);
        float ro = (float)S(10);
        cv_circle(cv, x, cy, ro + 0.6f, t->thumb_edge);
        cv_circle(cv, x, cy, ro, t->thumb);
        float ri = (float)S(g_drag == i ? 5 : (g_hover == i ? 7 : 6));
        cv_circle(cv, x, cy, ri, t->accent);
        if (g_show_focus && g_focus == i && GetForegroundWindow() == hwnd)
            cv_capsule(cv, x, cy, x, cy, ro + (float)S(3), (float)S(2) > 1.5f ? (float)S(2) : 1.5f, t->text, 1.0f);
    }

    /* Footer: a line, the schedule switch and "Edit schedule". */
    int ft = foot_top();
    for (int x = 0; x < w; x++) cv_blend(cv, x, ft, t->line, 1.0f);
    float sy = (float)ft + (float)(S(FOOT_H) - S(SWITCH_H)) / 2.0f;
    draw_switch(cv, t, (float)S(PAD), sy, (float)S(SWITCH_W), (float)S(SWITCH_H), g_sched_on, g_hover == HOVER_SWITCH);

    make_fonts();
    HGDIOBJ old_font = SelectObject(p.dc, g_font_title);
    SetTextColor(p.dc, t->text);
    RECT tr_rc = { S(PAD), S(PAD), w - S(PAD), S(PAD + TITLE_H) };
    DrawTextW(p.dc, L"Brightness", -1, &tr_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    SelectObject(p.dc, g_font);
    if (g_nview == 0) {
        RECT r = { S(PAD), row_top(0), w - S(PAD), row_top(0) + S(EMPTY_H) };
        SetTextColor(p.dc, t->sub);
        DrawTextW(p.dc, disp_ready() ? L"No adjustable display found. Turn on DDC/CI in the monitor's own menu, then choose Rescan."
                                     : L"Looking for displays...",
                  -1, &r, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    }
    for (int i = 0; i < g_nview; i++) {
        int top = row_top(i);
        RECT name = { S(PAD), top, w - S(PAD) - S(PCT_W), top + S(NAME_H) };
        RECT pct = { w - S(PAD) - S(PCT_W), top, w - S(PAD), top + S(NAME_H) };
        wchar_t buf[16];
        swprintf(buf, 16, L"%d%%", g_view[i].percent);
        SetTextColor(p.dc, t->text);
        DrawTextW(p.dc, g_view[i].name, -1, &name, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SetTextColor(p.dc, t->sub);
        DrawTextW(p.dc, buf, -1, &pct, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    wchar_t status[96];
    sched_status(status, 96);
    RECT st = { S(PAD + SWITCH_W + 10), ft, w - S(PAD + EDIT_W), ft + S(FOOT_H) };
    SetTextColor(p.dc, g_sched_on ? t->text : t->sub);
    DrawTextW(p.dc, status, -1, &st, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    RECT ed = { w - S(PAD + EDIT_W), ft, w - S(PAD), ft + S(FOOT_H) };
    SetTextColor(p.dc, t->accent);
    DrawTextW(p.dc, L"Edit schedule", -1, &ed, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(p.dc, old_font);

    paint_end(&p, target);
}

/* ---- values ------------------------------------------------------------- */

static void reload_view(void)
{
    int n = disp_snapshot(g_view, MAX_DISPLAYS, &g_gen);
    if (g_drag >= n) g_drag = -1;
    g_nview = n;
    if (g_focus >= n) g_focus = n > 0 ? n - 1 : 0;
    if (g_hover >= n) g_hover = -1;
}

static void put_value(int i, int pct)
{
    if (i < 0 || i >= g_nview) return;
    pct = clampi(pct, 0, 100);
    if (g_view[i].percent == pct) return;
    g_view[i].percent = pct;
    disp_set(g_gen, i, pct);
    if (g_fly) InvalidateRect(g_fly, NULL, FALSE);
    tray_update(NIM_MODIFY);
}

/* A change by hand: the schedule waits a few minutes before it takes over. */
static void set_value(int i, int pct)
{
    if (g_sched_on) {
        g_hold = 1;
        g_hold_tick = GetTickCount();
    }
    put_value(i, pct);
}

static void step_all(int delta)
{
    for (int i = 0; i < g_nview; i++) set_value(i, g_view[i].percent + delta);
}

static void set_all(int pct)
{
    for (int i = 0; i < g_nview; i++) set_value(i, pct);
}

/* ---- schedule ----------------------------------------------------------- */

/* Sets every display to the schedule's value for this minute, unless a
 * change by hand is still being respected (force ends that). */
static void sched_apply(int force)
{
    if (!g_sched_on || g_previewing) return;
    if (g_hold && !force && hold_minutes_left() > 0) return;
    g_hold = 0;
    int v = sched_value_at(&g_sched, sched_now_minute());
    for (int i = 0; i < g_nview; i++) put_value(i, v);
}

Schedule *app_schedule(void) { return &g_sched; }
int app_schedule_on(void) { return g_sched_on; }

void app_schedule_set_on(int on)
{
    g_sched_on = on != 0;
    g_hold = 0;
    sched_save(&g_sched, g_sched_on);
    sched_apply(1);
    if (g_fly) InvalidateRect(g_fly, NULL, FALSE);
    tray_update(NIM_MODIFY);
    schedwin_refresh();
}

void app_schedule_changed(void)
{
    sched_save(&g_sched, g_sched_on);
    sched_apply(1);
    if (g_fly) InvalidateRect(g_fly, NULL, FALSE);
}

void app_preview(int pct)
{
    if (pct >= 0) {
        if (!g_previewing) {
            g_nsaved = g_nview;
            for (int i = 0; i < g_nview; i++) g_saved[i] = g_view[i].percent;
            g_previewing = 1;
        }
        for (int i = 0; i < g_nview; i++) put_value(i, pct);
        return;
    }
    if (!g_previewing) return;
    g_previewing = 0;
    if (g_sched_on) {
        sched_apply(1);
    } else {
        for (int i = 0; i < g_nview && i < g_nsaved; i++) put_value(i, g_saved[i]);
    }
}

/* ---- flyout window ------------------------------------------------------ */

static int fly_visible(void) { return g_fly && IsWindowVisible(g_fly); }

static void fly_hide(void)
{
    if (!fly_visible()) return;
    KillTimer(g_fly, TIMER_OSD);
    if (g_drag >= 0) { g_drag = -1; ReleaseCapture(); }
    ShowWindow(g_fly, SW_HIDE);
    g_closed_tick = GetTickCount();
    g_osd = 0;
}

/* Where the tray icon is, or the cursor if Windows does not say. */
static POINT tray_anchor(void)
{
    NOTIFYICONIDENTIFIER id;
    RECT r;
    POINT pt;
    ZeroMemory(&id, sizeof id);
    id.cbSize = sizeof id;
    id.hWnd = g_main;
    id.uID = TRAY_ID;
    if (SUCCEEDED(Shell_NotifyIconGetRect(&id, &r)) && r.right > r.left) {
        pt.x = (r.left + r.right) / 2;
        pt.y = (r.top + r.bottom) / 2;
    } else {
        GetCursorPos(&pt);
    }
    return pt;
}

static void fly_place(void)
{
    POINT a = tray_anchor();
    HMONITOR mon = MonitorFromPoint(a, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    UINT dx = 96, dy = 96;
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(mon, &mi);
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy))) g_dpi = (int)dx;

    RECT wa = mi.rcWork;
    int w = S(FLY_W), h = fly_height(), m = S(12);
    int x, y;
    if (a.y >= wa.bottom) {                 /* taskbar at the bottom */
        x = a.x - w / 2;
        y = wa.bottom - h - m;
    } else if (a.y < wa.top) {              /* at the top */
        x = a.x - w / 2;
        y = wa.top + m;
    } else if (a.x >= wa.right) {           /* on the right */
        x = wa.right - w - m;
        y = a.y - h / 2;
    } else if (a.x < wa.left) {             /* on the left */
        x = wa.left + m;
        y = a.y - h / 2;
    } else {                                /* overflow area or unknown */
        x = a.x - w / 2;
        y = a.y - h - S(20);
    }
    x = clampi(x, wa.left + m, wa.right - w - m);
    y = clampi(y, wa.top + m, wa.bottom - h - m);
    SetWindowPos(g_fly, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

static void fly_style(void)
{
    DWORD corner = 2; /* DWMWCP_ROUND */
    DwmSetWindowAttribute(g_fly, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof corner);
    COLORREF border = g_theme.line;
    DwmSetWindowAttribute(g_fly, DWMWA_BORDER_COLOR, &border, sizeof border);
}

static void fly_show(int osd)
{
    theme_read(&g_theme);
    reload_view();
    fly_style();
    fly_place();
    g_hover = -1;
    InvalidateRect(g_fly, NULL, FALSE);
    if (osd) {
        if (!fly_visible()) {
            g_osd = 1;
            ShowWindow(g_fly, SW_SHOWNOACTIVATE);
        }
        if (g_osd) SetTimer(g_fly, TIMER_OSD, 1600, NULL);
    } else {
        g_osd = 0;
        g_show_focus = 0;
        KillTimer(g_fly, TIMER_OSD);
        ShowWindow(g_fly, SW_SHOW);
        SetForegroundWindow(g_fly);
        SetFocus(g_fly);
        disp_refresh(); /* the monitor's own buttons may have changed it */
    }
}

static void drag_to(int x)
{
    if (g_drag >= 0) set_value(g_drag, pct_at(x));
}

static LRESULT CALLBACK fly_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        paint(hwnd, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            fly_hide();
        } else if (g_osd) { /* clicked into the hotkey popup: keep it open */
            g_osd = 0;
            KillTimer(hwnd, TIMER_OSD);
        }
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_ACTIVATE;
    case WM_TIMER:
        if (wp == TIMER_OSD) {
            if (g_drag < 0) fly_hide();
            return 0;
        }
        break;
    case WM_DPICHANGED:
        return 0; /* fly_place() already sized the window for its monitor */
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        int h = hit(x, y);
        if (h == HOVER_SWITCH) {
            app_schedule_set_on(!g_sched_on);
            return 0;
        }
        if (h == HOVER_EDIT) {
            fly_hide();
            schedwin_show(g_inst);
            return 0;
        }
        if (h >= 0 && y >= track_cy(h) - S(14) && y <= track_cy(h) + S(14)) {
            g_drag = h;
            g_focus = h;
            SetCapture(hwnd);
            drag_to(x);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (g_drag >= 0) {
            drag_to(x);
        } else {
            int h = hit(x, y);
            if (h != g_hover) {
                g_hover = h;
                SetCursor(LoadCursorW(NULL, h == HOVER_SWITCH || h == HOVER_EDIT ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd, NULL, FALSE);
            }
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
        }
        if (g_osd) SetTimer(hwnd, TIMER_OSD, 1600, NULL);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursorW(NULL, g_hover == HOVER_SWITCH || g_hover == HOVER_EDIT ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSELEAVE:
        if (g_hover != -1) {
            g_hover = -1;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        if (g_drag >= 0) {
            g_drag = -1;
            if (msg == WM_LBUTTONUP) ReleaseCapture();
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_MOUSEWHEEL: {
        if (g_nview == 0) return 0;
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &pt);
        int row = row_at(pt.y);
        if (row < 0) row = g_nview == 1 ? 0 : g_focus;
        g_wheel_acc += GET_WHEEL_DELTA_WPARAM(wp);
        while (g_wheel_acc >= WHEEL_DELTA) { set_value(row, g_view[row].percent + WHEEL_STEP); g_wheel_acc -= WHEEL_DELTA; }
        while (g_wheel_acc <= -WHEEL_DELTA) { set_value(row, g_view[row].percent - WHEEL_STEP); g_wheel_acc += WHEEL_DELTA; }
        if (g_osd) SetTimer(hwnd, TIMER_OSD, 1600, NULL);
        return 0;
    }
    case WM_KEYDOWN: {
        int step = 0;
        switch (wp) {
        case VK_ESCAPE: fly_hide(); return 0;
        case VK_UP:
        case VK_DOWN:
        case VK_TAB:
            if (g_nview > 0) {
                int back = wp == VK_UP || (wp == VK_TAB && GetKeyState(VK_SHIFT) < 0);
                g_focus = (g_focus + (back ? g_nview - 1 : 1)) % g_nview;
            }
            g_show_focus = 1;
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        case VK_LEFT:  step = -1; break;
        case VK_RIGHT: step = 1; break;
        case VK_PRIOR: step = 10; break;
        case VK_NEXT:  step = -10; break;
        case VK_HOME:  g_show_focus = 1; set_value(g_focus, 0); InvalidateRect(hwnd, NULL, FALSE); return 0;
        case VK_END:   g_show_focus = 1; set_value(g_focus, 100); InvalidateRect(hwnd, NULL, FALSE); return 0;
        default: break;
        }
        if (step && g_nview > 0) {
            g_show_focus = 1;
            set_value(g_focus, g_view[g_focus].percent + step);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        break;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---- tray menu ---------------------------------------------------------- */

static void show_about(void)
{
    wchar_t text[512];
    swprintf(text, 512,
             L"Dolumen %ls\n\nDisplay brightness control from the tray.\n\n"
             L"Ctrl+Alt+Page Up / Page Down: all displays brighter / darker.\n\n"
             L"%ls\nLicensed under the GNU General Public License v3.0 only.\n%ls",
             DOLUMEN_VERSION_WSTR, DOLUMEN_COPYRIGHT_WSTR, DOLUMEN_URL_WSTR);
    MSGBOXPARAMSW mb;
    ZeroMemory(&mb, sizeof mb);
    mb.cbSize = sizeof mb;
    mb.hwndOwner = g_main;
    mb.hInstance = g_inst;
    mb.lpszText = text;
    mb.lpszCaption = L"About Dolumen";
    mb.dwStyle = MB_OK | MB_USERICON;
    mb.lpszIcon = MAKEINTRESOURCEW(IDI_APP);
    MessageBoxIndirectW(&mb);
}

/* Installs, then hands over to the installed copy. */
static void install_from_menu(void)
{
    if (!inst_interactive_install(g_main)) return;
    tray_remove();
    if (g_mutex) { CloseHandle(g_mutex); g_mutex = NULL; }
    if (!inst_launch_installed())
        MessageBoxW(g_main, L"Dolumen is installed. Start it from the Start menu.", L"Dolumen Setup",
                    MB_ICONINFORMATION | MB_OK);
    DestroyWindow(g_main);
}

static void show_menu(int x, int y)
{
    HMENU all = CreatePopupMenu();
    static const int pcts[5] = { 0, 25, 50, 75, 100 };
    for (int i = 0; i < 5; i++) {
        wchar_t label[16];
        swprintf(label, 16, L"%d%%", pcts[i]);
        AppendMenuW(all, MF_STRING | (g_nview ? 0 : MF_GRAYED), (UINT_PTR)(IDM_ALL_0 + i), label);
    }
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_POPUP | (g_nview ? 0 : MF_GRAYED), (UINT_PTR)all, L"Set all displays to");
    AppendMenuW(menu, MF_STRING, IDM_RESCAN, L"Rescan displays");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING | (g_sched_on ? MF_CHECKED : 0), IDM_SCHED_ON, L"Follow the schedule");
    AppendMenuW(menu, MF_STRING, IDM_SCHED_EDIT, L"Edit schedule...");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING | (startup_enabled() ? MF_CHECKED : 0), IDM_STARTUP, L"Start with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    wchar_t ver[64];
    if (!inst_running_installed())
        AppendMenuW(menu, MF_STRING, IDM_INSTALL, inst_installed_version(ver, 64) ? L"Update the installed copy"
                                                                               : L"Install Dolumen on this PC");
    if (inst_installed_version(ver, 64))
        AppendMenuW(menu, MF_STRING, IDM_UNINSTALL, L"Uninstall Dolumen");
    AppendMenuW(menu, MF_STRING, IDM_UPDATE, L"Check for updates on GitHub");
    AppendMenuW(menu, MF_STRING, IDM_ABOUT, L"About Dolumen");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Exit");

    SetForegroundWindow(g_main);
    UINT flags = TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY |
                 (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN);
    int cmd = TrackPopupMenu(menu, flags | TPM_BOTTOMALIGN, x, y, 0, g_main, NULL);
    PostMessageW(g_main, WM_NULL, 0, 0);
    DestroyMenu(menu); /* also destroys the submenu */

    if (cmd >= IDM_ALL_0 && cmd < IDM_ALL_0 + 5) set_all(pcts[cmd - IDM_ALL_0]);
    else if (cmd == IDM_RESCAN) disp_rescan();
    else if (cmd == IDM_SCHED_ON) app_schedule_set_on(!g_sched_on);
    else if (cmd == IDM_SCHED_EDIT) schedwin_show(g_inst);
    else if (cmd == IDM_STARTUP) startup_set(!startup_enabled());
    else if (cmd == IDM_INSTALL) install_from_menu();
    else if (cmd == IDM_UNINSTALL) inst_interactive_uninstall(g_main);
    else if (cmd == IDM_UPDATE) upd_check_async(g_main);
    else if (cmd == IDM_ABOUT) show_about();
    else if (cmd == IDM_EXIT) DestroyWindow(g_main);
}

/* ---- main window (hidden) ----------------------------------------------- */

static LRESULT CALLBACK main_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g_msg_taskbar && g_msg_taskbar) { /* Explorer restarted */
        tray_make_icon();
        tray_update(NIM_ADD);
        return 0;
    }
    switch (msg) {
    case WM_APP_TRAY:
        switch (LOWORD(lp)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:
            if (fly_visible() && !g_osd) fly_hide();
            else if (GetTickCount() - g_closed_tick > 250) fly_show(0);
            return 0;
        case WM_CONTEXTMENU:
            fly_hide();
            show_menu(GET_X_LPARAM(wp), GET_Y_LPARAM(wp));
            return 0;
        }
        return 0;
    case WM_APP_SHOW: /* a second copy was started */
        fly_show(0);
        return 0;
    case WM_APP_DISPLAYS:
        if (g_drag < 0) {
            int was = g_nview;
            reload_view();
            if (fly_visible()) {
                if (was != g_nview) fly_place();
                InvalidateRect(g_fly, NULL, FALSE);
            }
            sched_apply(0); /* a display that came back follows the schedule */
        }
        tray_update(NIM_MODIFY);
        return 0;
    case WM_APP_UPDATE:
        upd_show_result(hwnd, (UpdateResult *)lp);
        return 0;
    case WM_HOTKEY:
        if (wp == HK_UP || wp == HK_DOWN) {
            step_all(wp == HK_UP ? HOTKEY_STEP : -HOTKEY_STEP);
            fly_show(1);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        /* Monitors need a moment before they answer DDC/CI again. */
        SetTimer(hwnd, TIMER_RESCAN, 2000, NULL);
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC) SetTimer(hwnd, TIMER_RESCAN, 3000, NULL);
        return TRUE;
    case WM_TIMECHANGE:
        sched_apply(0);
        schedwin_refresh();
        return 0;
    case WM_TIMER:
        if (wp == TIMER_RESCAN) {
            KillTimer(hwnd, TIMER_RESCAN);
            disp_rescan();
        } else if (wp == TIMER_SCHED) {
            sched_apply(0);
            if (fly_visible()) InvalidateRect(g_fly, NULL, FALSE);
            schedwin_refresh();
        }
        return 0;
    case WM_SETTINGCHANGE:
        if (lp && wcscmp((const wchar_t *)lp, L"ImmersiveColorSet") == 0) {
            tray_make_icon();
            tray_update(NIM_MODIFY);
            theme_read(&g_theme);
            if (fly_visible()) { fly_style(); InvalidateRect(g_fly, NULL, FALSE); }
            schedwin_refresh();
        }
        return 0;
    case WM_DESTROY:
        UnregisterHotKey(hwnd, HK_UP);
        UnregisterHotKey(hwnd, HK_DOWN);
        tray_remove();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static int has_arg(int argc, wchar_t **argv, const wchar_t *flag)
{
    for (int i = 1; i < argc; i++)
        if (CompareStringOrdinal(argv[i], -1, flag, -1, TRUE) == CSTR_EQUAL) return 1;
    return 0;
}

/* Opens the flyout of the copy that is already running. */
static void wake_other(HWND other)
{
    AllowSetForegroundWindow(ASFW_ANY);
    PostMessageW(other, WM_APP_SHOW, 0, 0);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
    (void)prev; (void)cmdline; (void)show;
    g_inst = inst;

    int argc = 0, exit_code = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && inst_handle_command_line(argc, argv, &exit_code)) {
        LocalFree(argv);
        return exit_code;
    }
    int portable = argv && has_arg(argc, argv, L"--portable");
    int open_schedule = argv && has_arg(argc, argv, L"--schedule");
    if (argv) LocalFree(argv);

    HWND other = FindWindowW(MAIN_CLASS, NULL);
    if (other) {
        /* A newer download started while the installed copy runs: offer the
         * update (the installer closes the old copy). Otherwise just open the
         * running copy's flyout. */
        wchar_t ver[64];
        if (!portable && !inst_running_installed() && inst_installed_version(ver, 64) &&
            wcscmp(ver, DOLUMEN_VERSION_WSTR) != 0 && inst_startup_offer())
            return 0;
        if ((other = FindWindowW(MAIN_CLASS, NULL)) != NULL) wake_other(other);
        return 0;
    }
    if (!portable && inst_startup_offer()) return 0;

    g_mutex = CreateMutexW(NULL, TRUE, L"Local\\Dolumen.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if ((other = FindWindowW(MAIN_CLASS, NULL)) != NULL) wake_other(other);
        return 0;
    }
    if (inst_running_installed()) startup_follow_self();

    g_msg_taskbar = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = main_proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    wc.lpszClassName = MAIN_CLASS;
    RegisterClassExW(&wc);

    wc.lpfnWndProc = fly_proc;
    wc.style = CS_DROPSHADOW;
    wc.hCursor = NULL; /* set in WM_SETCURSOR */
    wc.lpszClassName = FLY_CLASS;
    RegisterClassExW(&wc);

    /* A hidden top-level window (not message-only) so that it receives the
     * TaskbarCreated broadcast. */
    g_main = CreateWindowExW(0, MAIN_CLASS, L"Dolumen", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    g_fly = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, FLY_CLASS, L"Dolumen", WS_POPUP,
                            0, 0, 1, 1, g_main, NULL, inst, NULL);
    if (!g_main || !g_fly) return 1;

    theme_read(&g_theme);
    sched_load(&g_sched, &g_sched_on);
    tray_make_icon();
    tray_update(NIM_ADD);
    RegisterHotKey(g_main, HK_UP, MOD_CONTROL | MOD_ALT, VK_PRIOR);
    RegisterHotKey(g_main, HK_DOWN, MOD_CONTROL | MOD_ALT, VK_NEXT);
    SetTimer(g_main, TIMER_SCHED, SCHED_TICK_MS, NULL);
    disp_start(g_main);
    if (open_schedule) schedwin_show(inst);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    disp_stop();
    if (g_tray_icon) DestroyIcon(g_tray_icon);
    if (g_font) DeleteObject(g_font);
    if (g_font_title) DeleteObject(g_font_title);
    if (g_mutex) CloseHandle(g_mutex);
    return 0;
}
