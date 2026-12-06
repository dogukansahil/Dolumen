/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Drawing shared by the flyout and the schedule window: theme colours from
 * the Windows settings, a double buffer, and anti-aliased shapes computed
 * from signed distances (GDI itself has no anti-aliasing).
 */
#include "dolumen.h"
#include <dwmapi.h>
#include <math.h>

DWORD reg_dword(HKEY root, const wchar_t *key, const wchar_t *name, DWORD fallback)
{
    DWORD v = 0, size = sizeof v;
    if (RegGetValueW(root, key, name, RRF_RT_REG_DWORD, NULL, &v, &size) == ERROR_SUCCESS) return v;
    return fallback;
}

void theme_read(Theme *t)
{
    const wchar_t *pers = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    t->dark = reg_dword(HKEY_CURRENT_USER, pers, L"AppsUseLightTheme", 1) == 0;

    /* AccentPalette holds 8 RGBA shades, light to dark. Windows 11 controls
     * use the second (light) shade on dark and the fifth (dark) on light. */
    BYTE pal[32];
    DWORD size = sizeof pal;
    DWORD argb = 0;
    BOOL opaque;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     L"AccentPalette", RRF_RT_REG_BINARY, NULL, pal, &size) == ERROR_SUCCESS && size >= 32) {
        int i = t->dark ? 1 : 4;
        t->accent = RGB(pal[i * 4], pal[i * 4 + 1], pal[i * 4 + 2]);
    } else if (SUCCEEDED(DwmGetColorizationColor(&argb, &opaque))) {
        t->accent = RGB((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF);
    } else {
        t->accent = t->dark ? RGB(96, 205, 255) : RGB(0, 95, 184);
    }
    t->bg         = t->dark ? RGB(44, 44, 44)    : RGB(243, 243, 243);
    t->panel      = t->dark ? RGB(32, 32, 32)    : RGB(251, 251, 251);
    t->text       = t->dark ? RGB(255, 255, 255) : RGB(26, 26, 26);
    t->sub        = t->dark ? RGB(200, 200, 200) : RGB(96, 96, 96);
    t->track      = t->dark ? RGB(140, 140, 140) : RGB(134, 134, 134);
    t->thumb      = t->dark ? RGB(69, 69, 69)    : RGB(255, 255, 255);
    t->thumb_edge = t->dark ? RGB(80, 80, 80)    : RGB(215, 215, 215);
    t->line       = t->dark ? RGB(64, 64, 64)    : RGB(224, 224, 224);
}

COLORREF mix(COLORREF a, COLORREF b, float t)
{
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return RGB((int)((float)GetRValue(a) + ((float)GetRValue(b) - (float)GetRValue(a)) * t + 0.5f),
               (int)((float)GetGValue(a) + ((float)GetGValue(b) - (float)GetGValue(a)) * t + 0.5f),
               (int)((float)GetBValue(a) + ((float)GetBValue(b) - (float)GetBValue(a)) * t + 0.5f));
}

static DWORD px_of(COLORREF c)
{
    return ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | GetBValue(c);
}

void cv_fill(Canvas *c, COLORREF col)
{
    DWORD v = px_of(col);
    for (int i = 0; i < c->w * c->h; i++) c->px[i] = v;
}

void cv_blend(Canvas *c, int x, int y, COLORREF col, float a)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h || a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    DWORD *p = &c->px[y * c->w + x];
    int br = (int)((*p >> 16) & 0xFF), bg = (int)((*p >> 8) & 0xFF), bb = (int)(*p & 0xFF);
    int r = br + (int)lroundf(((float)GetRValue(col) - (float)br) * a);
    int g = bg + (int)lroundf(((float)GetGValue(col) - (float)bg) * a);
    int b = bb + (int)lroundf(((float)GetBValue(col) - (float)bb) * a);
    *p = ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b;
}

void cv_capsule(Canvas *c, float ax, float ay, float bx, float by, float r, float ring, COLORREF col, float alpha)
{
    int x0 = (int)floorf(fminf(ax, bx) - r - 1), x1 = (int)ceilf(fmaxf(ax, bx) + r + 1);
    int y0 = (int)floorf(fminf(ay, by) - r - 1), y1 = (int)ceilf(fmaxf(ay, by) + r + 1);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= c->w) x1 = c->w - 1;
    if (y1 >= c->h) y1 = c->h - 1;
    float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float t = len2 > 0.0f ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0f;
            t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
            float qx = ax + t * dx - px, qy = ay + t * dy - py;
            float d = sqrtf(qx * qx + qy * qy) - r;
            if (ring > 0.0f) d = fabsf(d + ring * 0.5f) - ring * 0.5f;
            cv_blend(c, x, y, col, (0.5f - d) * alpha);
        }
}

void cv_circle(Canvas *c, float cx, float cy, float r, COLORREF col)
{
    cv_capsule(c, cx, cy, cx, cy, r, 0.0f, col, 1.0f);
}

void cv_rrect(Canvas *c, float x, float y, float w, float h, float rad, COLORREF col, float alpha)
{
    float cx = x + w / 2, cy = y + h / 2, hx = w / 2 - rad, hy = h / 2 - rad;
    int x0 = (int)floorf(x) - 1, x1 = (int)ceilf(x + w) + 1, y0 = (int)floorf(y) - 1, y1 = (int)ceilf(y + h) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= c->w) x1 = c->w - 1;
    if (y1 >= c->h) y1 = c->h - 1;
    for (int py = y0; py <= y1; py++)
        for (int px = x0; px <= x1; px++) {
            float qx = fabsf((float)px + 0.5f - cx) - hx, qy = fabsf((float)py + 0.5f - cy) - hy;
            float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
            float d = sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0.0f) - rad;
            cv_blend(c, px, py, col, (0.5f - d) * alpha);
        }
}

int paint_begin(Paint *p, HWND hwnd, HDC target)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    ZeroMemory(p, sizeof *p);
    p->w = rc.right;
    p->h = rc.bottom;
    if (p->w <= 0 || p->h <= 0) return 0;

    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = p->w;
    bi.bmiHeader.biHeight = -p->h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void *bits = NULL;
    p->dc = CreateCompatibleDC(target);
    p->bmp = CreateDIBSection(target, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!p->dc || !p->bmp) {
        if (p->bmp) DeleteObject(p->bmp);
        if (p->dc) DeleteDC(p->dc);
        return 0;
    }
    p->old = SelectObject(p->dc, p->bmp);
    p->cv.px = (DWORD *)bits;
    p->cv.w = p->w;
    p->cv.h = p->h;
    SetBkMode(p->dc, TRANSPARENT);
    return 1;
}

void paint_end(Paint *p, HDC target)
{
    BitBlt(target, 0, 0, p->w, p->h, p->dc, 0, 0, SRCCOPY);
    SelectObject(p->dc, p->old);
    DeleteObject(p->bmp);
    DeleteDC(p->dc);
}

HFONT font_make(int px, int weight)
{
    return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}

void draw_switch(Canvas *c, const Theme *t, float x, float y, float w, float h, int on, int hover)
{
    float r = h / 2, cy = y + r;
    float knob = h * (hover ? 0.36f : 0.30f);
    if (on) {
        cv_capsule(c, x + r, cy, x + w - r, cy, r, 0.0f, t->accent, 1.0f);
        cv_circle(c, x + w - r, cy, knob, t->dark ? RGB(0, 0, 0) : RGB(255, 255, 255));
    } else {
        cv_capsule(c, x + r, cy, x + w - r, cy, r - 0.5f, 1.2f, t->sub, 1.0f);
        cv_circle(c, x + r, cy, knob, t->sub);
    }
}
