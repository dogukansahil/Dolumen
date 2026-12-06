/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Writes assets\dolumen.ico (the program icon) from the sun drawn in
 * src\icon.c. Every size is a 32-bit BMP entry, so no image encoder is needed.
 *
 * Usage: makeicon.exe <out.ico>
 */
#include "../src/dolumen.h"
#include <stdio.h>
#include <stdlib.h>

static const int SIZES[] = { 16, 20, 24, 32, 40, 48, 64, 256 };
#define NSIZES ((int)(sizeof SIZES / sizeof SIZES[0]))

static void put16(FILE *f, unsigned v) { fputc((int)(v & 0xFF), f); fputc((int)((v >> 8) & 0xFF), f); }
static void put32(FILE *f, unsigned long v) { put16(f, (unsigned)(v & 0xFFFF)); put16(f, (unsigned)(v >> 16)); }

static unsigned long entry_bytes(int s)
{
    unsigned long mask_row = (unsigned long)(((s + 31) / 32) * 4);
    return 40UL + (unsigned long)s * (unsigned long)s * 4UL + mask_row * (unsigned long)s;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: makeicon <out.ico>\n"); return 2; }
    FILE *f = fopen(argv[1], "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", argv[1]); return 1; }

    const COLORREF amber = RGB(255, 184, 28);

    put16(f, 0); put16(f, 1); put16(f, (unsigned)NSIZES);
    unsigned long offset = 6UL + 16UL * (unsigned long)NSIZES;
    for (int i = 0; i < NSIZES; i++) {
        int s = SIZES[i];
        fputc(s >= 256 ? 0 : s, f);
        fputc(s >= 256 ? 0 : s, f);
        fputc(0, f); fputc(0, f);
        put16(f, 1); put16(f, 32);
        put32(f, entry_bytes(s));
        put32(f, offset);
        offset += entry_bytes(s);
    }

    for (int i = 0; i < NSIZES; i++) {
        int s = SIZES[i];
        DWORD *px = (DWORD *)malloc((size_t)s * (size_t)s * sizeof(DWORD));
        if (!px) { fclose(f); return 1; }
        icon_render(px, s, amber);

        put32(f, 40); put32(f, (unsigned long)s); put32(f, (unsigned long)s * 2UL);
        put16(f, 1); put16(f, 32);
        put32(f, 0); put32(f, (unsigned long)s * (unsigned long)s * 4UL);
        put32(f, 0); put32(f, 0); put32(f, 0); put32(f, 0);
        for (int y = s - 1; y >= 0; y--)          /* BMP rows are bottom-up */
            for (int x = 0; x < s; x++) put32(f, px[y * s + x]);
        int mask_row = ((s + 31) / 32) * 4;      /* AND mask: all zero, alpha decides */
        for (int y = 0; y < s; y++)
            for (int b = 0; b < mask_row; b++) fputc(0, f);
        free(px);
    }
    fclose(f);
    return 0;
}
