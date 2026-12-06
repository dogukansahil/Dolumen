/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Unit tests of the pure helpers: brightness value mapping and the parsing
 * used by "Check for updates on GitHub". No window, no hardware, no network.
 */
#include "../src/dolumen.h"
#include <stdio.h>
#include <string.h>

static int g_run, g_failed;

#define CHECK(cond)                                                       \
    do {                                                                  \
        g_run++;                                                          \
        if (!(cond)) {                                                    \
            g_failed++;                                                   \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                 \
    } while (0)

static void test_mapping(void)
{
    /* 0..100 monitors map one to one. */
    for (int p = 0; p <= 100; p++) {
        CHECK(disp_pct_to_raw(p, 100) == (unsigned long)p);
        CHECK(disp_raw_to_pct((unsigned long)p, 100) == p);
    }
    /* 0..50 (Samsung Odyssey style): every raw step survives a round trip. */
    for (unsigned long r = 0; r <= 50; r++)
        CHECK(disp_pct_to_raw(disp_raw_to_pct(r, 50), 50) == r);
    CHECK(disp_raw_to_pct(5, 50) == 10);
    CHECK(disp_pct_to_raw(10, 50) == 5);
    CHECK(disp_pct_to_raw(100, 50) == 50);
    /* Clamping and odd answers from a monitor. */
    CHECK(disp_pct_to_raw(-5, 100) == 0);
    CHECK(disp_pct_to_raw(150, 100) == 100);
    CHECK(disp_raw_to_pct(80, 50) == 100);
    CHECK(disp_raw_to_pct(3, 0) == 0);
    /* Large scales do not overflow. */
    CHECK(disp_pct_to_raw(100, 65535) == 65535);
    CHECK(disp_raw_to_pct(65535, 65535) == 100);
}

static void test_versions(void)
{
    int v[3], a[3] = { 1, 0, 0 }, b[3] = { 1, 0, 1 }, c[3] = { 0, 9, 9 };
    CHECK(upd_parse_version("v1.2.3", v) && v[0] == 1 && v[1] == 2 && v[2] == 3);
    CHECK(upd_parse_version("1.2", v) && v[0] == 1 && v[1] == 2 && v[2] == 0);
    CHECK(upd_parse_version("V10.0.7-beta", v) && v[0] == 10 && v[2] == 7);
    CHECK(!upd_parse_version("latest", v));
    CHECK(!upd_parse_version(NULL, v));
    CHECK(!upd_parse_version("v99999999.0.0", v));
    CHECK(upd_compare(a, b) < 0);
    CHECK(upd_compare(b, a) > 0);
    CHECK(upd_compare(a, a) == 0);
    CHECK(upd_compare(c, a) < 0);
}

static void test_json(void)
{
    char out[64];
    const char *j = "{\"url\":\"x\",\"tag_name\": \"v1.4.0\",\n \"html_url\" : \"https://github.com/dogukansahil/Dolumen/releases/tag/v1.4.0\"}";
    CHECK(upd_json_string(j, "tag_name", out, sizeof out) && strcmp(out, "v1.4.0") == 0);
    CHECK(!upd_json_string(j, "missing", out, sizeof out));
    /* The key text appearing as a value is skipped. */
    CHECK(upd_json_string("{\"a\":\"tag_name\",\"tag_name\":\"v2\"}", "tag_name", out, sizeof out) &&
          strcmp(out, "v2") == 0);
    CHECK(!upd_json_string("{\"tag_name\":\"v\\u0031\"}", "tag_name", out, sizeof out));
    CHECK(!upd_json_string("{\"tag_name\":\"0123456789\"}", "tag_name", out, 4));
    CHECK(!upd_json_string("{\"tag_name\":12}", "tag_name", out, sizeof out));
}

static void test_urls(void)
{
    CHECK(upd_release_url_ok("https://github.com/dogukansahil/Dolumen/releases/tag/v1.0.0"));
    CHECK(!upd_release_url_ok("https://github.com/dogukansahil/Dolumenx/releases"));
    CHECK(!upd_release_url_ok("https://example.com/dogukansahil/Dolumen/"));
    CHECK(!upd_release_url_ok("https://github.com/dogukansahil/Dolumen/a b"));
    CHECK(!upd_release_url_ok("https://github.com/dogukansahil/Dolumen/\"x"));
    CHECK(!upd_release_url_ok(NULL));
}

static void test_schedule(void)
{
    Schedule s, d;
    wchar_t text[256];

    /* Defaults survive a round trip through the stored text. */
    sched_defaults(&d);
    CHECK(d.n >= 2);
    sched_format(&d, text, 256);
    CHECK(sched_parse(text, &s) && s.n == d.n);
    for (int i = 0; i < d.n && i < s.n; i++)
        CHECK(s.p[i].minute == d.p[i].minute && s.p[i].pct == d.p[i].pct);

    /* Parsing sorts, drops duplicates and rejects bad text without touching s. */
    CHECK(sched_parse(L"2200=10;0700=70;0700=50", &s) && s.n == 2);
    CHECK(s.p[0].minute == 7 * 60 && s.p[0].pct == 70 && s.p[1].minute == 22 * 60 && s.p[1].pct == 10);
    Schedule keep = s;
    CHECK(!sched_parse(L"0700=70", &s));            /* one point is not a schedule */
    CHECK(!sched_parse(L"2500=10;0700=70", &s));    /* no such hour */
    CHECK(!sched_parse(L"0760=10;0700=70", &s));    /* no such minute */
    CHECK(!sched_parse(L"0700=101;0800=70", &s));   /* above 100 % */
    CHECK(!sched_parse(L"0700=;0800=70", &s));
    CHECK(!sched_parse(L"7:00=10;0800=70", &s));
    CHECK(!sched_parse(L"", &s));
    CHECK(!sched_parse(NULL, &s));
    CHECK(s.n == keep.n && s.p[0].pct == keep.p[0].pct);

    /* 07:00 70 %, 22:00 10 %: straight lines, round midnight. */
    CHECK(sched_parse(L"0700=70;2200=10", &s));
    CHECK(sched_value_at(&s, 7 * 60) == 70);
    CHECK(sched_value_at(&s, 22 * 60) == 10);
    CHECK(sched_value_at(&s, 14.5 * 60) == 40);      /* halfway down */
    /* Night: 22:00 10 % to 07:00 70 % over 9 hours, so +20 % every 3 hours. */
    CHECK(sched_value_at(&s, 1 * 60) == 30);
    CHECK(sched_value_at(&s, 4 * 60) == 50);
    CHECK(sched_value_at(&s, 0) == 23);
    CHECK(sched_value_at(&s, 1440) == sched_value_at(&s, 0));
    CHECK(sched_value_at(&s, -60) == sched_value_at(&s, 23 * 60));
    /* A flat night between two equal points stays flat. */
    CHECK(sched_parse(L"0000=10;0630=10;0900=80", &s));
    CHECK(sched_value_at(&s, 3 * 60) == 10);
    CHECK(sched_value_at(&s, 23 * 60 + 59) >= 10 && sched_value_at(&s, 23 * 60 + 59) <= 11);
    /* Every minute of the defaults stays in 0..100. */
    for (int m = 0; m < 1440; m++) {
        int v = sched_value_at(&d, m);
        CHECK(v >= 0 && v <= 100);
    }
    /* A full schedule (one point an hour) fits the stored text. */
    {
        Schedule full, back;
        wchar_t big[512];
        full.n = SCHED_MAX;
        for (int i = 0; i < SCHED_MAX; i++) {
            full.p[i].minute = i * 60;
            full.p[i].pct = (i * 37) % 101;
        }
        sched_format(&full, big, 512);
        CHECK(sched_parse(big, &back) && back.n == SCHED_MAX);
        CHECK(back.p[SCHED_MAX - 1].minute == (SCHED_MAX - 1) * 60);
    }
    /* Formatting stops cleanly when the buffer is small. */
    sched_format(&d, text, 12);
    CHECK(wcslen(text) < 12);
}

int main(void)
{
    test_mapping();
    test_versions();
    test_json();
    test_urls();
    test_schedule();
    printf("%d checks, %d failed\n", g_run, g_failed);
    return g_failed ? 1 : 0;
}
