/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Draws docs\images\cover.png (1280 x 640, the GitHub social preview): the
 * sun from src\icon.c, the name, and a drawing of the flyout. Shapes are
 * anti-aliased with signed distances, text is GDI, and the PNG is written
 * by GDI+ (part of Windows).
 *
 * Usage: mkcover.exe <out.png>
 */
#include "../src/dolumen.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* The few flat GDI+ functions needed to save a PNG. */
typedef struct { UINT32 GdiplusVersion; void *DebugEventCallback; BOOL SuppressBackgroundThread; BOOL SuppressExternalCodecs; } GpStartupInput;
typedef void GpBitmap;
__declspec(dllimport) int WINAPI GdiplusStartup(ULONG_PTR *token, const GpStartupInput *in, void *out);
__declspec(dllimport) void WINAPI GdiplusShutdown(ULONG_PTR token);
__declspec(dllimport) int WINAPI GdipCreateBitmapFromScan0(INT w, INT h, INT stride, INT format, BYTE *scan0, GpBitmap **bmp);
__declspec(dllimport) int WINAPI GdipSaveImageToFile(GpBitmap *img, const WCHAR *file, const CLSID *encoder, const void *params);
__declspec(dllimport) int WINAPI GdipDisposeImage(GpBitmap *img);
#define PIXEL_FORMAT_32BPP_RGB 0x00022009
static const CLSID PNG_ENCODER = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };

#define W 1280
#define H 640

static DWORD *g_px;

static void blend(int x, int y, COLORREF c, float a)
{
    if (x < 0 || y < 0 || x >= W || y >= H || a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    DWORD *p = &g_px[y * W + x];
    float br = (float)((*p >> 16) & 0xFF), bg = (float)((*p >> 8) & 0xFF), bb = (float)(*p & 0xFF);
    int r = (int)(br + ((float)GetRValue(c) - br) * a + 0.5f);
    int g = (int)(bg + ((float)GetGValue(c) - bg) * a + 0.5f);
    int b = (int)(bb + ((float)GetBValue(c) - bb) * a + 0.5f);
    *p = ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b;
}

/* Rounded rectangle (x, y, w, h, radius). */
static void rrect(float x, float y, float w, float h, float rad, COLORREF c, float alpha)
{
    float cx = x + w / 2, cy = y + h / 2, hx = w / 2 - rad, hy = h / 2 - rad;
    for (int py = (int)y - 1; py <= (int)(y + h) + 1; py++)
        for (int px = (int)x - 1; px <= (int)(x + w) + 1; px++) {
            float qx = fabsf((float)px + 0.5f - cx) - hx, qy = fabsf((float)py + 0.5f - cy) - hy;
            float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
            float d = sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0.0f) - rad;
            blend(px, py, c, (0.5f - d) * alpha);
        }
}

static void capsule(float ax, float ay, float bx, float by, float r, COLORREF c)
{
    float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    for (int y = (int)(fminf(ay, by) - r - 2); y <= (int)(fmaxf(ay, by) + r + 2); y++)
        for (int x = (int)(fminf(ax, bx) - r - 2); x <= (int)(fmaxf(ax, bx) + r + 2); x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float t = len2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float qx = ax + t * dx - px, qy = ay + t * dy - py;
            blend(x, y, c, 0.5f - (sqrtf(qx * qx + qy * qy) - r));
        }
}

static void slider(float x0, float x1, float cy, float pct, COLORREF accent)
{
    float x = x0 + (x1 - x0) * pct;
    capsule(x0, cy, x1, cy, 3, RGB(140, 140, 140));
    capsule(x0, cy, x, cy, 3, accent);
    capsule(x, cy, x, cy, 15.6f, RGB(80, 80, 80));
    capsule(x, cy, x, cy, 15, RGB(69, 69, 69));
    capsule(x, cy, x, cy, 9, accent);
}

static void text(HDC dc, const wchar_t *s, int x, int y, int px, int weight, COLORREF c, UINT align)
{
    HFONT f = CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, f);
    SetTextColor(dc, c);
    SetTextAlign(dc, align);
    TextOutW(dc, x, y, s, (int)wcslen(s));
    SelectObject(dc, old);
    DeleteObject(f);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: mkcover <out.png>\n"); return 2; }
    wchar_t out[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, out, MAX_PATH);

    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    HDC dc = CreateCompatibleDC(NULL);
    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bmp) return 1;
    SelectObject(dc, bmp);
    g_px = (DWORD *)bits;

    /* Night background with a warm glow behind the sun. */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float t = (float)y / H;
            int r = (int)(16 + 6 * t), g = (int)(18 + 6 * t), b = (int)(30 + 10 * t);
            float dx = (float)x - 300, dy = (float)y - 320;
            float glow = expf(-(dx * dx + dy * dy) / (2 * 210.0f * 210.0f));
            r += (int)(70 * glow); g += (int)(46 * glow); b += (int)(6 * glow);
            g_px[y * W + x] = ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b;
        }

    /* The sun, from the same code as the icon. */
    const int S = 330;
    DWORD *sun = (DWORD *)malloc((size_t)S * S * sizeof(DWORD));
    if (!sun) return 1;
    icon_render(sun, S, RGB(255, 184, 28));
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            DWORD p = sun[y * S + x];
            blend(135 + x, 155 + y, RGB((p >> 16) & 0xFF, (p >> 8) & 0xFF, p & 0xFF), (float)(p >> 24) / 255.0f);
        }
    free(sun);

    /* A drawing of the flyout. */
    const COLORREF accent = RGB(255, 196, 70);
    rrect(600, 330, 560, 230, 16, RGB(0, 0, 0), 0.35f);   /* shadow */
    rrect(596, 322, 560, 230, 16, RGB(44, 44, 44), 1.0f);
    slider(634, 1116, 432, 0.70f, accent);
    slider(634, 1116, 516, 0.35f, accent);

    SetBkMode(dc, TRANSPARENT);
    text(dc, L"Dolumen", 596, 118, 104, FW_SEMIBOLD, RGB(255, 255, 255), TA_LEFT | TA_TOP);
    text(dc, L"Display brightness from the tray", 600, 244, 34, FW_NORMAL, RGB(205, 210, 225), TA_LEFT | TA_TOP);
    text(dc, L"Brightness", 620, 340, 22, FW_SEMIBOLD, RGB(255, 255, 255), TA_LEFT | TA_TOP);
    text(dc, L"Left monitor", 620, 384, 21, FW_NORMAL, RGB(255, 255, 255), TA_LEFT | TA_TOP);
    text(dc, L"70%", 1132, 384, 21, FW_NORMAL, RGB(200, 200, 200), TA_RIGHT | TA_TOP);
    text(dc, L"Right monitor", 620, 468, 21, FW_NORMAL, RGB(255, 255, 255), TA_LEFT | TA_TOP);
    text(dc, L"35%", 1132, 468, 21, FW_NORMAL, RGB(200, 200, 200), TA_RIGHT | TA_TOP);
    text(dc, L"Plain C  \x00B7  no dependencies  \x00B7  DDC/CI and laptop panels  \x00B7  Windows 10 and 11",
         640, 592, 22, FW_NORMAL, RGB(150, 158, 180), TA_CENTER | TA_TOP);
    GdiFlush();

    ULONG_PTR token = 0;
    GpStartupInput in = { 1, NULL, FALSE, FALSE };
    GpBitmap *img = NULL;
    int rc = 1;
    if (GdiplusStartup(&token, &in, NULL) == 0 &&
        GdipCreateBitmapFromScan0(W, H, W * 4, PIXEL_FORMAT_32BPP_RGB, (BYTE *)bits, &img) == 0) {
        rc = GdipSaveImageToFile(img, out, &PNG_ENCODER, NULL) == 0 ? 0 : 1;
        GdipDisposeImage(img);
    }
    if (token) GdiplusShutdown(token);
    DeleteObject(bmp);
    DeleteDC(dc);
    return rc;
}
