/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The schedule window: the day as a graph, with the brightness curve on it.
 * Drag a point to change its time and brightness (the displays show that
 * brightness while you drag), double-click to add a point, right-click to
 * remove one. Every change is saved at once.
 */
#include "dolumen.h"
#include "resource.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <math.h>
#include <stdlib.h>
#include <wchar.h>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

static const wchar_t SCHED_CLASS[] = L"DolumenSchedule";

/* Client size and layout in 96-DPI pixels. */
#define WIN_W   720
#define WIN_H   470
#define PAD     24
#define G_LEFT  (PAD + 40)
#define G_TOP   108
#define G_BOT   (WIN_H - 128)
#define BTN_W   96
#define BTN_H   32
#define SW_W    44
#define SW_H    22
#define SNAP    5           /* minutes */

enum { HIT_NONE = -1, HIT_SWITCH = -2, HIT_RESET = -3, HIT_DONE = -4, HIT_GRAPH = -5, HIT_LINE = -6 };

static HWND  g_win;
static int   g_dpi = 96;
static Theme g_t;
static HFONT g_ftitle, g_fbody, g_fsmall;
static int   g_fdpi;
static int   g_hover = HIT_NONE;   /* point index or HIT_* */
static int   g_sel = -1;           /* selected point */
static int   g_drag = -1;          /* point being dragged */
static int   g_moved;              /* the drag really moved the point */
static int   g_created;            /* the dragged point was made from the line */
static POINT g_down;               /* where the button went down */
static int   g_ghost = -1;         /* minute of the point a line click would add */

static int S(int v) { return MulDiv(v, g_dpi, 96); }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ---- geometry ----------------------------------------------------------- */

static int client_w(void) { return S(WIN_W); }
static int gx0(void) { return S(G_LEFT); }
static int gx1(void) { return client_w() - S(PAD); }
static int gy0(void) { return S(G_TOP); }
static int gy1(void) { return S(G_BOT); }

static float x_of(double minute) { return (float)gx0() + (float)(gx1() - gx0()) * (float)(minute / 1440.0); }
static float y_of(int pct) { return (float)gy1() - (float)(gy1() - gy0()) * (float)pct / 100.0f; }

static int minute_at(int x)
{
    double m = (double)(x - gx0()) * 1440.0 / (double)(gx1() - gx0());
    int v = (int)lround(m / SNAP) * SNAP;
    return clampi(v, 0, 1440 - SNAP);
}

static int pct_at(int y)
{
    return clampi((int)lround((double)(gy1() - y) * 100.0 / (double)(gy1() - gy0())), 0, 100);
}

static RECT switch_rect(void)
{
    RECT r = { client_w() - S(PAD + SW_W), S(26), client_w() - S(PAD), S(26 + SW_H) };
    return r;
}

static RECT button_rect(int which) /* 0 = Reset, 1 = Done */
{
    int right = client_w() - S(PAD) - (which == 0 ? S(BTN_W + 10) : 0);
    int top = S(WIN_H - PAD - BTN_H);
    RECT r = { right - S(BTN_W), top, right, top + S(BTN_H) };
    return r;
}

static int in_rect(RECT r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    float t = len2 > 0.0f ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0f;
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    float qx = ax + t * dx - px, qy = ay + t * dy - py;
    return sqrtf(qx * qx + qy * qy);
}

/* Distance from (x, y) to the drawn curve, in pixels. */
static float line_dist(int x, int y)
{
    Schedule *s = app_schedule();
    float best = 1e9f;
    float px = (float)gx0(), py = y_of(sched_value_at(s, 0.0));
    for (int i = 0; i <= s->n; i++) {
        float qx = i < s->n ? x_of(s->p[i].minute) : (float)gx1();
        float qy = i < s->n ? y_of(s->p[i].pct) : y_of(sched_value_at(s, 0.0));
        float d = seg_dist((float)x, (float)y, px, py, qx, qy);
        if (d < best) best = d;
        px = qx;
        py = qy;
    }
    return best;
}

static int hit(int x, int y)
{
    Schedule *s = app_schedule();
    int best = HIT_NONE;
    float best_d = (float)S(13);
    for (int i = 0; i < s->n; i++) {
        float dx = x_of(s->p[i].minute) - (float)x, dy = y_of(s->p[i].pct) - (float)y;
        float d = sqrtf(dx * dx + dy * dy);
        if (d < best_d) { best_d = d; best = i; }
    }
    if (best >= 0) return best;
    if (x >= gx0() && x <= gx1() && line_dist(x, y) <= (float)S(8)) return HIT_LINE;
    RECT sw = switch_rect();
    InflateRect(&sw, S(4), S(6));
    sw.left -= S(40); /* the "On" / "Off" label too */
    if (in_rect(sw, x, y)) return HIT_SWITCH;
    if (in_rect(button_rect(0), x, y)) return HIT_RESET;
    if (in_rect(button_rect(1), x, y)) return HIT_DONE;
    if (x >= gx0() && x <= gx1() && y >= gy0() - S(8) && y <= gy1() + S(8)) return HIT_GRAPH;
    return HIT_NONE;
}

/* ---- painting ----------------------------------------------------------- */

static void make_fonts(void)
{
    if (g_fbody && g_fdpi == g_dpi) return;
    if (g_ftitle) DeleteObject(g_ftitle);
    if (g_fbody) DeleteObject(g_fbody);
    if (g_fsmall) DeleteObject(g_fsmall);
    g_ftitle = font_make(S(20), FW_SEMIBOLD);
    g_fbody = font_make(S(14), FW_NORMAL);
    g_fsmall = font_make(S(12), FW_NORMAL);
    g_fdpi = g_dpi;
}

static void text(HDC dc, HFONT f, COLORREF c, const wchar_t *s, int l, int t, int r, int b, UINT flags)
{
    RECT rc = { l, t, r, b };
    SelectObject(dc, f);
    SetTextColor(dc, c);
    DrawTextW(dc, s, -1, &rc, flags | DT_NOPREFIX | DT_SINGLELINE);
}

/* 0 at night, 1 in daylight, soft at dawn and dusk (only for the shading). */
static float daylight(double m)
{
    double a = (m - 330.0) / 150.0, b = (1230.0 - m) / 150.0;
    double v = a < b ? a : b;
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    return (float)(v * v * (3 - 2 * v));
}

static void fmt_time(wchar_t *out, size_t cap, int minute)
{
    swprintf(out, cap, L"%02d:%02d", minute / 60, minute % 60);
}

static void paint(HWND hwnd, HDC target)
{
    Schedule *s = app_schedule();
    Paint p;
    if (!paint_begin(&p, hwnd, target)) return;
    Canvas *cv = &p.cv;
    const Theme *t = &g_t;
    int on = app_schedule_on();
    cv_fill(cv, t->bg);

    int x0 = gx0(), x1 = gx1(), y0 = gy0(), y1 = gy1();
    COLORREF night = t->dark ? RGB(27, 30, 46) : RGB(224, 229, 242);
    COLORREF day = t->dark ? RGB(48, 46, 38) : RGB(255, 249, 232);

    /* Night and day behind the curve, then the area under the curve. */
    for (int x = x0; x < x1; x++) {
        double m = (double)(x - x0) * 1440.0 / (double)(x1 - x0);
        COLORREF col = mix(night, day, daylight(m));
        float cy = y_of(sched_value_at(s, m));
        for (int y = y0; y < y1; y++) {
            cv_blend(cv, x, y, col, 1.0f);
            float under = (float)y + 0.5f - cy;
            if (under > -0.5f) cv_blend(cv, x, y, t->accent, (on ? 0.22f : 0.10f) * (under > 0.5f ? 1.0f : under + 0.5f));
        }
    }
    /* Grid: every three hours and every quarter. */
    for (int h = 3; h < 24; h += 3) {
        float x = x_of(h * 60.0);
        cv_capsule(cv, x, (float)y0, x, (float)y1, 0.5f, 0.0f, t->text, 0.10f);
    }
    for (int q = 25; q < 100; q += 25) {
        float y = y_of(q);
        cv_capsule(cv, (float)x0, y, (float)x1, y, 0.5f, 0.0f, t->text, q == 50 ? 0.14f : 0.08f);
    }

    /* The curve: straight lines between the points, round midnight. */
    float lw = (float)S(2) * 0.85f;
    COLORREF curve = on ? t->accent : t->sub;
    float px = (float)x0, py = y_of(sched_value_at(s, 0.0));
    for (int i = 0; i <= s->n; i++) {
        float qx = i < s->n ? x_of(s->p[i].minute) : (float)x1;
        float qy = i < s->n ? y_of(s->p[i].pct) : y_of(sched_value_at(s, 0.0));
        cv_capsule(cv, px, py, qx, qy, lw, 0.0f, curve, 1.0f);
        px = qx;
        py = qy;
    }

    /* Now. */
    double now = sched_now_minute();
    int now_pct = sched_value_at(s, now);
    float nx = x_of(now), ny = y_of(now_pct);
    cv_capsule(cv, nx, (float)y0, nx, (float)y1, 0.75f, 0.0f, t->text, 0.45f);
    cv_circle(cv, nx, ny, (float)S(5), t->bg);
    cv_circle(cv, nx, ny, (float)S(4), t->text);

    /* Points. */
    for (int i = 0; i < s->n; i++) {
        float x = x_of(s->p[i].minute), y = y_of(s->p[i].pct);
        int big = i == g_hover || i == g_drag || i == g_sel;
        cv_circle(cv, x, y, (float)S(big ? 10 : 8), t->bg);
        cv_circle(cv, x, y, (float)S(big ? 8 : 6), curve);
        if (i == g_sel && GetForegroundWindow() == hwnd)
            cv_capsule(cv, x, y, x, y, (float)S(12), 1.5f, t->text, 0.7f);
    }

    /* Where a press on the line would add a point. */
    if (g_hover == HIT_LINE && g_drag < 0 && g_ghost >= 0) {
        float x = x_of(g_ghost), y = y_of(sched_value_at(s, g_ghost));
        cv_circle(cv, x, y, (float)S(7), t->bg);
        cv_capsule(cv, x, y, x, y, (float)S(6), 1.5f, curve, 1.0f);
    }

    /* Switch and buttons. */
    RECT sw = switch_rect();
    draw_switch(cv, t, (float)sw.left, (float)sw.top, (float)S(SW_W), (float)S(SW_H), on, g_hover == HIT_SWITCH);
    for (int b = 0; b < 2; b++) {
        RECT r = button_rect(b);
        int hov = g_hover == (b ? HIT_DONE : HIT_RESET);
        COLORREF fill = b ? t->accent : (t->dark ? RGB(60, 60, 60) : RGB(253, 253, 253));
        if (hov) fill = mix(fill, b ? t->bg : t->text, 0.10f);
        cv_rrect(cv, (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top),
                 (float)S(5), t->line, 1.0f);
        cv_rrect(cv, (float)r.left + 1, (float)r.top + 1, (float)(r.right - r.left) - 2, (float)(r.bottom - r.top) - 2,
                 (float)S(5) - 1, fill, 1.0f);
    }

    /* The bubble over the point being dragged (or the selected one). */
    int bubble = g_drag >= 0 ? g_drag : (g_hover >= 0 ? g_hover : -1);
    RECT brc = { 0, 0, 0, 0 };
    if (bubble >= 0) {
        float x = x_of(s->p[bubble].minute), y = y_of(s->p[bubble].pct);
        int bw = S(96), bh = S(26);
        int bx = clampi((int)x - bw / 2, x0, x1 - bw);
        int by = (int)y - S(16) - bh;
        if (by < S(4)) by = (int)y + S(16);
        cv_rrect(cv, (float)bx, (float)by, (float)bw, (float)bh, (float)S(6), t->text, 0.92f);
        SetRect(&brc, bx, by, bx + bw, by + bh);
    }

    /* Text. */
    make_fonts();
    HGDIOBJ old = SelectObject(p.dc, g_fbody);
    int w = p.w;
    text(p.dc, g_ftitle, t->text, L"Brightness schedule", S(PAD), S(18), w - S(200), S(50), DT_LEFT | DT_VCENTER);
    text(p.dc, g_fbody, on ? t->text : t->sub, on ? L"On" : L"Off", sw.left - S(48), sw.top - S(4), sw.left - S(10),
         sw.bottom + S(4), DT_RIGHT | DT_VCENTER);
    text(p.dc, g_fbody, t->sub,
         on ? L"All displays follow this curve through the day. A change by hand wins for 3 minutes."
            : L"The schedule is off. Turn it on to let all displays follow this curve.",
         S(PAD), S(58), w - S(PAD), S(80), DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);

    for (int q = 0; q <= 100; q += 50) {
        wchar_t lbl[8];
        swprintf(lbl, 8, L"%d%%", q);
        int y = (int)y_of(q);
        text(p.dc, g_fsmall, t->sub, lbl, S(PAD - 4), y - S(9), x0 - S(8), y + S(9), DT_RIGHT | DT_VCENTER);
    }
    for (int h = 0; h <= 24; h += 3) {
        wchar_t lbl[8];
        swprintf(lbl, 8, L"%02d:00", h);
        int x = (int)x_of(h * 60.0);
        UINT al = h == 0 ? DT_LEFT : h == 24 ? DT_RIGHT : DT_CENTER;
        int l = h == 0 ? x : h == 24 ? x - S(60) : x - S(30);
        text(p.dc, g_fsmall, t->sub, lbl, l, y1 + S(6), l + S(60), y1 + S(24), al | DT_TOP);
    }

    /* "Now" label at the top of the now line, on the side with room. */
    {
        wchar_t lbl[48];
        SYSTEMTIME st;
        GetLocalTime(&st);
        swprintf(lbl, 48, L"Now %02d:%02d \x00B7 %d%%", st.wHour, st.wMinute, now_pct);
        int right_side = nx < (float)(x1 - S(140));
        int l = right_side ? (int)nx + S(6) : (int)nx - S(146);
        text(p.dc, g_fsmall, t->text, lbl, l, y0 + S(4), l + S(140), y0 + S(22),
             (right_side ? DT_LEFT : DT_RIGHT) | DT_VCENTER);
    }

    if (bubble >= 0) {
        wchar_t lbl[32], tm[8];
        fmt_time(tm, 8, s->p[bubble].minute);
        swprintf(lbl, 32, L"%ls  \x00B7  %d%%", tm, s->p[bubble].pct);
        text(p.dc, g_fbody, t->bg, lbl, brc.left, brc.top, brc.right, brc.bottom, DT_CENTER | DT_VCENTER);
    }

    text(p.dc, g_fsmall, t->sub, L"Drag a point to move it, click it to remove it. Press on the line and drag to add a point.",
         S(PAD), y1 + S(34), w - S(PAD), y1 + S(52), DT_LEFT | DT_VCENTER);
    text(p.dc, g_fsmall, t->sub, L"Tab selects a point, the arrow keys move it, Delete removes it. Up to 24 points.",
         S(PAD), y1 + S(52), w - S(PAD), y1 + S(70), DT_LEFT | DT_VCENTER);

    RECT r0 = button_rect(0), r1 = button_rect(1);
    text(p.dc, g_fbody, t->text, L"Reset", r0.left, r0.top, r0.right, r0.bottom, DT_CENTER | DT_VCENTER);
    text(p.dc, g_fbody, t->dark ? RGB(0, 0, 0) : RGB(255, 255, 255), L"Done", r1.left, r1.top, r1.right, r1.bottom,
         DT_CENTER | DT_VCENTER);

    SelectObject(p.dc, old);
    paint_end(&p, target);
}

/* ---- editing ------------------------------------------------------------ */

/* Keeps point i between its neighbours. */
static void place_point(int i, int minute, int pct)
{
    Schedule *s = app_schedule();
    int lo = i > 0 ? s->p[i - 1].minute + SCHED_MIN_GAP : 0;
    int hi = i + 1 < s->n ? s->p[i + 1].minute - SCHED_MIN_GAP : 1440 - SNAP;
    if (hi < lo) hi = lo;
    s->p[i].minute = clampi(minute, lo, hi);
    s->p[i].pct = clampi(pct, 0, 100);
}

static void changed(void)
{
    app_schedule_changed();
    InvalidateRect(g_win, NULL, FALSE);
}

/* Adds a point; returns its index, or -1 when there is no room for it. */
static int add_point(int minute, int pct)
{
    Schedule *s = app_schedule();
    if (s->n >= SCHED_MAX) { MessageBeep(MB_ICONWARNING); return -1; }
    for (int i = 0; i < s->n; i++) {
        int d = abs(s->p[i].minute - minute);
        if (d > 720) d = 1440 - d;
        if (d < SCHED_MIN_GAP) { MessageBeep(MB_ICONWARNING); return -1; }
    }
    s->p[s->n].minute = minute;
    s->p[s->n].pct = clampi(pct, 0, 100);
    s->n++;
    sched_sort(s);
    for (int i = 0; i < s->n; i++)
        if (s->p[i].minute == minute) g_sel = i;
    changed();
    return g_sel;
}

/* Starts dragging point i; created = it was just made from the line. */
static void begin_drag(HWND hwnd, int i, int created, int x, int y)
{
    g_drag = g_sel = i;
    g_moved = 0;
    g_created = created;
    g_down.x = x;
    g_down.y = y;
    SetCapture(hwnd);
    InvalidateRect(hwnd, NULL, FALSE);
}

/* A click that removed a point; its double-click must not add one back. */
static DWORD g_removed_at;
static POINT g_removed_pt;

static void remove_point(int i)
{
    Schedule *s = app_schedule();
    if (i < 0 || i >= s->n) return;
    if (s->n <= 2) { MessageBeep(MB_ICONWARNING); return; }
    for (int k = i; k + 1 < s->n; k++) s->p[k] = s->p[k + 1];
    s->n--;
    g_sel = -1;
    g_hover = HIT_NONE;
    changed();
}

static void set_dpi(HWND hwnd, int dpi)
{
    g_dpi = dpi;
    RECT r = { 0, 0, S(WIN_W), S(WIN_H) };
    DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE);
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, (UINT)dpi);
    SetWindowPos(hwnd, NULL, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void apply_theme(HWND hwnd)
{
    theme_read(&g_t);
    BOOL dark = g_t.dark;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
}

static LRESULT CALLBACK sched_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Schedule *s = app_schedule();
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
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        g_dpi = HIWORD(wp);
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_ACTIVATE:
        InvalidateRect(hwnd, NULL, FALSE);
        break;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            LPCWSTR c = IDC_ARROW;
            if (g_drag >= 0 || g_hover >= 0) c = IDC_SIZEALL;
            else if (g_hover == HIT_SWITCH || g_hover == HIT_RESET || g_hover == HIT_DONE || g_hover == HIT_LINE)
                c = IDC_HAND;
            else if (g_hover == HIT_GRAPH) c = IDC_CROSS;
            SetCursor(LoadCursorW(NULL, c));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (g_drag >= 0) {
            /* A press that has not moved yet is still a click. */
            if (!g_moved && abs(x - g_down.x) < GetSystemMetrics(SM_CXDRAG) &&
                abs(y - g_down.y) < GetSystemMetrics(SM_CYDRAG))
                return 0;
            g_moved = 1;
            place_point(g_drag, minute_at(x), pct_at(y));
            app_preview(s->p[g_drag].pct);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        int h = hit(x, y);
        int ghost = h == HIT_LINE ? minute_at(x) : -1;
        if (h != g_hover || ghost != g_ghost) {
            g_hover = h;
            g_ghost = ghost;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_hover != HIT_NONE && g_drag < 0) {
            g_hover = HIT_NONE;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        int h = hit(x, y);
        SetFocus(hwnd);
        if (h >= 0) {
            begin_drag(hwnd, h, 0, x, y);
        } else if (h == HIT_LINE) {
            int m = minute_at(x);
            int i = add_point(m, sched_value_at(s, m));
            if (i >= 0) begin_drag(hwnd, i, 1, x, y);
        } else if (h == HIT_SWITCH) {
            app_schedule_set_on(!app_schedule_on());
        } else if (h == HIT_RESET) {
            sched_defaults(s);
            g_sel = -1;
            changed();
        } else if (h == HIT_DONE) {
            DestroyWindow(hwnd);
        } else {
            g_sel = -1;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        if (g_drag >= 0) {
            int i = g_drag, click = !g_moved && !g_created;
            g_drag = -1;
            if (msg == WM_LBUTTONUP) ReleaseCapture();
            if (click && msg == WM_LBUTTONUP) {
                /* A click on a point without moving it removes it. */
                g_removed_at = GetTickCount();
                g_removed_pt.x = GET_X_LPARAM(lp);
                g_removed_pt.y = GET_Y_LPARAM(lp);
                remove_point(i);
            } else {
                app_schedule_changed();
            }
            if (g_moved) app_preview(-1);
            g_moved = 0;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDBLCLK: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        /* The second click of a click that just removed a point. */
        if (GetTickCount() - g_removed_at < GetDoubleClickTime() &&
            abs(x - g_removed_pt.x) < GetSystemMetrics(SM_CXDOUBLECLK) &&
            abs(y - g_removed_pt.y) < GetSystemMetrics(SM_CYDOUBLECLK))
            return 0;
        int h = hit(x, y);
        if (h == HIT_GRAPH) add_point(minute_at(x), pct_at(y));
        else return sched_proc(hwnd, WM_LBUTTONDOWN, wp, lp); /* acts as a press */
        return 0;
    }
    case WM_RBUTTONUP: {
        int h = hit(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (h >= 0) remove_point(h);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &pt);
        int h = hit(pt.x, pt.y);
        if (h < 0) h = g_sel;
        if (h >= 0) {
            int step = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 5 : -5;
            place_point(h, s->p[h].minute, s->p[h].pct + step);
            g_sel = h;
            changed();
        }
        return 0;
    }
    case WM_KEYDOWN: {
        if (wp == VK_ESCAPE || wp == VK_RETURN) { DestroyWindow(hwnd); return 0; }
        if (wp == VK_TAB && s->n > 0) {
            int back = GetKeyState(VK_SHIFT) < 0;
            g_sel = g_sel < 0 ? 0 : (g_sel + (back ? s->n - 1 : 1)) % s->n;
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        if (g_sel < 0 || g_sel >= s->n) break;
        int big = GetKeyState(VK_SHIFT) < 0;
        int dm = 0, dp = 0;
        switch (wp) {
        case VK_LEFT:  dm = big ? -60 : -SNAP; break;
        case VK_RIGHT: dm = big ? 60 : SNAP; break;
        case VK_UP:    dp = big ? 10 : 1; break;
        case VK_DOWN:  dp = big ? -10 : -1; break;
        case VK_DELETE:
        case VK_BACK:  remove_point(g_sel); return 0;
        default: break;
        }
        if (dm || dp) {
            place_point(g_sel, s->p[g_sel].minute + dm, s->p[g_sel].pct + dp);
            changed();
            return 0;
        }
        break;
    }
    case WM_DESTROY:
        if (g_drag >= 0) {
            g_drag = -1;
            app_preview(-1);
        }
        g_win = NULL;
        g_hover = HIT_NONE;
        g_sel = -1;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void schedwin_show(HINSTANCE inst)
{
    if (g_win) {
        if (IsIconic(g_win)) ShowWindow(g_win, SW_RESTORE);
        SetForegroundWindow(g_win);
        return;
    }
    static int registered;
    if (!registered) {
        WNDCLASSEXW wc;
        ZeroMemory(&wc, sizeof wc);
        wc.cbSize = sizeof wc;
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = sched_proc;
        wc.hInstance = inst;
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
        wc.lpszClassName = SCHED_CLASS;
        RegisterClassExW(&wc);
        registered = 1;
    }

    /* Centre on the monitor under the mouse, sized for its DPI. */
    POINT pt;
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi;
    UINT dx = 96, dy = 96;
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(mon, &mi);
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy))) g_dpi = (int)dx;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = { 0, 0, S(WIN_W), S(WIN_H) };
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, (UINT)g_dpi);
    int w = r.right - r.left, h = r.bottom - r.top;
    int x = (mi.rcWork.left + mi.rcWork.right - w) / 2, y = (mi.rcWork.top + mi.rcWork.bottom - h) / 2;

    g_win = CreateWindowExW(0, SCHED_CLASS, L"Dolumen schedule", style, x, y, w, h, NULL, NULL, inst, NULL);
    if (!g_win) return;
    int real = (int)GetDpiForWindow(g_win);
    if (real && real != g_dpi) set_dpi(g_win, real);
    apply_theme(g_win);
    ShowWindow(g_win, SW_SHOW);
    SetForegroundWindow(g_win);
}

void schedwin_refresh(void)
{
    if (!g_win) return;
    apply_theme(g_win);
    InvalidateRect(g_win, NULL, FALSE);
}
