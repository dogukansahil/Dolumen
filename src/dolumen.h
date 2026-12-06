/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Shared declarations.
 */
#ifndef DOLUMEN_H
#define DOLUMEN_H

#include <windows.h>

#define MAX_DISPLAYS 16

/* Posted to the window given to disp_start() whenever the display list or a
 * brightness value read from the hardware changed. */
#define WM_APP_DISPLAYS (WM_APP + 2)

enum { DISP_DDC = 0, DISP_WMI = 1 };

/* What the user interface sees of one display. */
typedef struct DispView {
    wchar_t name[96];
    int kind;    /* DISP_DDC or DISP_WMI */
    int percent; /* 0..100, the value last read or last asked for */
} DispView;

/* --- displays.c: all hardware access runs on one worker thread --------- */
void disp_start(HWND notify);
void disp_stop(void);
void disp_rescan(void);  /* find displays again (after plug, resume) */
void disp_refresh(void); /* read the current values again */
/* Copies the list; returns the count and its generation in *gen. */
int  disp_snapshot(DispView *out, int max, unsigned *gen);
/* Asks for a new value. Ignored if gen is not the current generation. */
void disp_set(unsigned gen, int index, int percent);
/* 1 after the first scan has finished. */
int  disp_ready(void);

/* --- icon.c ------------------------------------------------------------- */
/* Draws the sun symbol into a size x size top-down BGRA buffer
 * (straight alpha). */
void icon_render(DWORD *bgra, int size, COLORREF color);
HICON icon_create(int size, COLORREF color);

/* --- settings.c: HKCU\Software\Dolumen and the Run key ---------------- */
#define SETTINGS_KEY L"Software\\Dolumen"
#define RUN_KEY      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_VALUE    L"Dolumen"
int  settings_get(const wchar_t *name, int fallback);
void settings_set(const wchar_t *name, int value);
void settings_remove_all(void);
int  startup_enabled(void);
void startup_set(int on);
/* If "Start with Windows" is on, points it at this executable. */
void startup_follow_self(void);

/* --- install.c: the program installs itself (no installer technology) -- */
#define MAIN_CLASS L"DolumenMain"
void inst_install_dir(wchar_t *out, size_t cap);
void inst_installed_exe(wchar_t *out, size_t cap);
int  inst_running_installed(void);
/* 1 when an installation is registered; copies its version. */
int  inst_installed_version(wchar_t *version, size_t cap);
/* Handles --install / --uninstall. Returns 1 when the process should exit
 * with *exit_code. */
int  inst_handle_command_line(int argc, wchar_t **argv, int *exit_code);
/* 1 when the first-run offer would be shown (not installed here, or the
 * installed copy has another version, and not switched off). */
int  inst_offer_wanted(void);
/* Asks "Install / Run without installing". Returns 1 when the installed copy
 * was installed and started, so this process should exit. */
int  inst_startup_offer(void);
/* From the menu. Return 1 on success. */
int  inst_interactive_install(HWND owner);
void inst_interactive_uninstall(HWND owner);
int  inst_launch_installed(void);
/* Asks a running Dolumen to exit and waits a little for it. */
void inst_close_running(void);

/* --- update.c: "Check for updates on GitHub", only when asked ---------- */
#define WM_APP_UPDATE (WM_APP + 4)
typedef struct UpdateResult {
    int  status;    /* HTTP status, 0 when GitHub could not be reached */
    char tag[64];   /* tag_name of the latest release */
    char url[512];  /* html_url of the latest release */
} UpdateResult;
int  upd_parse_version(const char *s, int v[3]);
int  upd_compare(const int a[3], const int b[3]);
int  upd_json_string(const char *json, const char *key, char *out, size_t cap);
int  upd_release_url_ok(const char *url);
int  upd_check_async(HWND notify);      /* posts WM_APP_UPDATE, lParam = UpdateResult* */
void upd_show_result(HWND owner, UpdateResult *r); /* frees r */

/* --- displays.c helpers (pure, unit tested) ----------------------------- */
int  disp_raw_to_pct(unsigned long cur, unsigned long max);
unsigned long disp_pct_to_raw(int pct, unsigned long max);

/* --- draw.c: anti-aliased shapes in a 32-bit bitmap, theme colours ------- */
typedef struct Canvas { DWORD *px; int w, h; } Canvas;
typedef struct Theme {
    int dark;
    COLORREF accent, bg, text, sub, track, thumb, thumb_edge, panel, line;
} Theme;
void  theme_read(Theme *t);
DWORD reg_dword(HKEY root, const wchar_t *key, const wchar_t *name, DWORD fallback);
void  cv_fill(Canvas *c, COLORREF col);
void  cv_blend(Canvas *c, int x, int y, COLORREF col, float a);
/* Capsule (segment a-b, radius r); ring > 0 draws only an outline that wide. */
void  cv_capsule(Canvas *c, float ax, float ay, float bx, float by, float r, float ring, COLORREF col, float alpha);
void  cv_circle(Canvas *c, float cx, float cy, float r, COLORREF col);
void  cv_rrect(Canvas *c, float x, float y, float w, float h, float rad, COLORREF col, float alpha);
COLORREF mix(COLORREF a, COLORREF b, float t);
/* Double buffer: paint into p->cv and p->dc, then paint_end copies it. */
typedef struct Paint { HDC dc; HBITMAP bmp; HGDIOBJ old; Canvas cv; int w, h; } Paint;
int   paint_begin(Paint *p, HWND hwnd, HDC target);
void  paint_end(Paint *p, HDC target);
HFONT font_make(int px, int weight);
/* Windows 11 style switch; x, y = top-left, sizes in pixels. */
void  draw_switch(Canvas *c, const Theme *t, float x, float y, float w, float h, int on, int hover);

/* --- schedule.c: brightness along the day -------------------------------- */
#define SCHED_MAX      24
#define SCHED_MIN_GAP  10   /* minutes between two points */
#define SCHED_HOLD_MS  (3 * 60 * 1000) /* a change by hand wins this long */
typedef struct SchedPoint { int minute; int pct; } SchedPoint; /* minute 0..1439 */
typedef struct Schedule { int n; SchedPoint p[SCHED_MAX]; } Schedule;
void sched_defaults(Schedule *s);
void sched_sort(Schedule *s);
/* "0630=40;0830=80;..." Returns 0 (and leaves *s alone) if fewer than two
 * valid points. */
int  sched_parse(const wchar_t *text, Schedule *s);
void sched_format(const Schedule *s, wchar_t *out, size_t cap);
/* Brightness at a moment of the day (minutes, fractions allowed): straight
 * lines between the points, wrapping round midnight. */
int  sched_value_at(const Schedule *s, double minute);
void sched_load(Schedule *s, int *on);
void sched_save(const Schedule *s, int on);
double sched_now_minute(void);

/* --- app.c: services for the schedule window ----------------------------- */
Schedule *app_schedule(void);
int  app_schedule_on(void);
void app_schedule_set_on(int on);
void app_schedule_changed(void);   /* save and follow it again now */
void app_preview(int pct);         /* show a value on all displays; -1 ends */

/* --- schedwin.c ---------------------------------------------------------- */
void schedwin_show(HINSTANCE inst);
void schedwin_refresh(void);       /* the schedule or the clock changed */

#endif
