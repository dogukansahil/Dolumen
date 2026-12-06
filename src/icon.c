/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The sun symbol, drawn in code at any size (no image files). Used for the
 * tray icon at run time and by tools\makeicon.c for assets\dolumen.ico.
 */
#include "dolumen.h"
#include <math.h>

/* Distance from p to the segment a-b. */
static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay;
    float len2 = dx * dx + dy * dy;
    float t = len2 > 0.0f ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    float qx = ax + t * dx - px, qy = ay + t * dy - py;
    return sqrtf(qx * qx + qy * qy);
}

/* Signed distance to the sun: a disc and eight round-ended rays. */
static float sun_dist(float x, float y, float s)
{
    float c = s * 0.5f;
    float dx = x - c, dy = y - c;
    float d = sqrtf(dx * dx + dy * dy) - s * 0.21f;
    float r0 = s * 0.355f, r1 = s * 0.445f, w = s * 0.045f;
    if (w < 0.6f) w = 0.6f;
    for (int i = 0; i < 8; i++) {
        float a = (float)i * 0.78539816f;
        float ca = cosf(a), sa = sinf(a);
        float e = seg_dist(x, y, c + ca * r0, c + sa * r0, c + ca * r1, c + sa * r1) - w;
        if (e < d) d = e;
    }
    return d;
}

void icon_render(DWORD *bgra, int size, COLORREF color)
{
    const int ss = 4; /* 4x4 samples per pixel */
    DWORD rgb = ((DWORD)GetRValue(color) << 16) | ((DWORD)GetGValue(color) << 8) | GetBValue(color);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int hit = 0;
            for (int sy = 0; sy < ss; sy++)
                for (int sx = 0; sx < ss; sx++) {
                    float px = (float)x + ((float)sx + 0.5f) / (float)ss;
                    float py = (float)y + ((float)sy + 0.5f) / (float)ss;
                    if (sun_dist(px, py, (float)size) <= 0.0f) hit++;
                }
            DWORD a = (DWORD)(hit * 255 / (ss * ss));
            bgra[y * size + x] = a ? (a << 24) | rgb : 0;
        }
    }
}

HICON icon_create(int size, COLORREF color)
{
    BITMAPV5HEADER bi;
    void *bits = NULL;
    HICON icon = NULL;

    ZeroMemory(&bi, sizeof bi);
    bi.bV5Size = sizeof bi;
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    HDC dc = GetDC(NULL);
    HBITMAP color_bmp = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, dc);
    if (!color_bmp) return NULL;
    icon_render((DWORD *)bits, size, color);

    HBITMAP mask = CreateBitmap(size, size, 1, 1, NULL);
    ICONINFO ii;
    ZeroMemory(&ii, sizeof ii);
    ii.fIcon = TRUE;
    ii.hbmColor = color_bmp;
    ii.hbmMask = mask;
    icon = CreateIconIndirect(&ii);
    DeleteObject(color_bmp);
    DeleteObject(mask);
    return icon;
}
