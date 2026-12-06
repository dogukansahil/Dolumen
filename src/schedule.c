/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The brightness schedule: a few points over the day (time, percent). The
 * brightness between two points follows a straight line, so it changes
 * gently, minute by minute; after the last point of the day the line runs on
 * to the first point of the next morning.
 *
 * Stored in HKCU\Software\Dolumen as Schedule = "HHMM=P;HHMM=P;..." and
 * ScheduleOn = 0/1.
 */
#include "dolumen.h"
#include <stdlib.h>
#include <wchar.h>

void sched_defaults(Schedule *s)
{
    static const SchedPoint def[] = {
        { 0 * 60 + 0, 10 },   /* midnight: dim */
        { 6 * 60 + 30, 15 },  /* still dark */
        { 8 * 60 + 30, 80 },  /* morning */
        { 17 * 60 + 30, 80 }, /* end of the afternoon */
        { 20 * 60 + 30, 45 }, /* evening */
        { 22 * 60 + 30, 15 }, /* late */
    };
    s->n = (int)(sizeof def / sizeof def[0]);
    for (int i = 0; i < s->n; i++) s->p[i] = def[i];
}

static int cmp_point(const void *a, const void *b)
{
    return ((const SchedPoint *)a)->minute - ((const SchedPoint *)b)->minute;
}

void sched_sort(Schedule *s)
{
    qsort(s->p, (size_t)s->n, sizeof s->p[0], cmp_point);
}

int sched_parse(const wchar_t *text, Schedule *s)
{
    Schedule out;
    out.n = 0;
    if (!text) return 0;
    const wchar_t *c = text;
    while (*c && out.n < SCHED_MAX) {
        int hh, mm, pct;
        /* HHMM=P */
        if (c[0] < L'0' || c[0] > L'9' || c[1] < L'0' || c[1] > L'9' ||
            c[2] < L'0' || c[2] > L'9' || c[3] < L'0' || c[3] > L'9' || c[4] != L'=')
            return 0;
        hh = (c[0] - L'0') * 10 + (c[1] - L'0');
        mm = (c[2] - L'0') * 10 + (c[3] - L'0');
        c += 5;
        if (*c < L'0' || *c > L'9') return 0;
        pct = 0;
        while (*c >= L'0' && *c <= L'9') {
            pct = pct * 10 + (*c - L'0');
            if (pct > 1000) return 0;
            c++;
        }
        if (hh > 23 || mm > 59 || pct > 100) return 0;
        int minute = hh * 60 + mm, dup = 0;
        for (int i = 0; i < out.n; i++)
            if (out.p[i].minute == minute) dup = 1;
        if (!dup) {
            out.p[out.n].minute = minute;
            out.p[out.n].pct = pct;
            out.n++;
        }
        if (*c == L';') c++;
        else if (*c) return 0;
    }
    if (out.n < 2) return 0;
    sched_sort(&out);
    *s = out;
    return 1;
}

void sched_format(const Schedule *s, wchar_t *out, size_t cap)
{
    size_t len = 0;
    if (!cap) return;
    out[0] = 0;
    for (int i = 0; i < s->n; i++) {
        wchar_t item[16];
        int n = swprintf(item, 16, L"%s%02d%02d=%d", i ? L";" : L"", s->p[i].minute / 60, s->p[i].minute % 60,
                         s->p[i].pct);
        if (n < 0 || len + (size_t)n + 1 > cap) break;
        wcscpy_s(out + len, cap - len, item);
        len += (size_t)n;
    }
}

int sched_value_at(const Schedule *s, double minute)
{
    if (s->n <= 0) return 50;
    if (s->n == 1) return s->p[0].pct;
    while (minute < 0.0) minute += 1440.0;
    while (minute >= 1440.0) minute -= 1440.0;

    /* The segment that contains the moment; the last one wraps to tomorrow. */
    const SchedPoint *a = &s->p[s->n - 1], *b = &s->p[0];
    double am = a->minute - 1440.0, bm = b->minute;
    for (int i = 0; i + 1 < s->n; i++) {
        if (minute >= s->p[i].minute && minute < s->p[i + 1].minute) {
            a = &s->p[i];
            b = &s->p[i + 1];
            am = a->minute;
            bm = b->minute;
            break;
        }
    }
    if (minute >= s->p[s->n - 1].minute) { /* after the last point */
        a = &s->p[s->n - 1];
        b = &s->p[0];
        am = a->minute;
        bm = b->minute + 1440.0;
    }
    double t = bm > am ? (minute - am) / (bm - am) : 0.0;
    double v = a->pct + (b->pct - a->pct) * t;
    int r = (int)(v + 0.5);
    return r < 0 ? 0 : r > 100 ? 100 : r;
}

void sched_load(Schedule *s, int *on)
{
    wchar_t text[512];
    DWORD size = sizeof text;
    if (RegGetValueW(HKEY_CURRENT_USER, SETTINGS_KEY, L"Schedule", RRF_RT_REG_SZ, NULL, text, &size) != ERROR_SUCCESS ||
        !sched_parse(text, s))
        sched_defaults(s);
    if (on) *on = settings_get(L"ScheduleOn", 0) != 0;
}

void sched_save(const Schedule *s, int on)
{
    wchar_t text[512];
    HKEY k;
    sched_format(s, text, 512);
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SETTINGS_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        RegSetValueExW(k, L"Schedule", 0, REG_SZ, (const BYTE *)text, (DWORD)((wcslen(text) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
    settings_set(L"ScheduleOn", on ? 1 : 0);
}

double sched_now_minute(void)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    return st.wHour * 60.0 + st.wMinute + st.wSecond / 60.0;
}
