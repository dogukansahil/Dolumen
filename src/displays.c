/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Display discovery and brightness access.
 *
 * External monitors are driven over DDC/CI (VCP code 0x10, dxva2.dll), the
 * built-in panel of a laptop through WMI (WmiMonitorBrightness in root\WMI).
 * DDC/CI is slow (tens of milliseconds per command), so every hardware call
 * runs on one worker thread. The user interface only stores the value it wants
 * (target); the worker writes the newest target and skips the ones in between,
 * so dragging a slider never queues up hundreds of commands.
 */
#define COBJMACROS
#include "dolumen.h"
#include <physicalmonitorenumerationapi.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <wbemidl.h>
#include <wchar.h>
#include <stdlib.h>
#include <limits.h>

#define VCP_BRIGHTNESS 0x10

typedef struct Disp {
    wchar_t name[96];
    int     kind;
    HANDLE  phys;          /* DDC: physical monitor handle */
    DWORD   max;           /* DDC: the monitor's own maximum */
    LONG    left;          /* desktop x, for ordering left to right */
    wchar_t inst[256];     /* WMI: InstanceName */
    int     percent;       /* last read or last asked for */
    int     target;        /* what the user wants */
    int     applied;       /* what was last written or read */
} Disp;

static CRITICAL_SECTION g_cs;
static Disp     g_d[MAX_DISPLAYS];
static int      g_n;
static unsigned g_gen;
static volatile LONG g_ready;
static volatile LONG g_req_rescan, g_req_refresh, g_quit;
static HANDLE   g_event, g_thread;
static HWND     g_notify;
static IWbemServices *g_wmi;
static int      g_wmi_tried;

static int clamp_pct(int p) { return p < 0 ? 0 : p > 100 ? 100 : p; }

/* A monitor has its own scale (0..max, often 0..100, sometimes 0..50). */
int disp_raw_to_pct(unsigned long cur, unsigned long max)
{
    if (max == 0) return 0;
    if (cur > max) cur = max;
    return (int)((cur * 100UL + max / 2UL) / max);
}

unsigned long disp_pct_to_raw(int pct, unsigned long max)
{
    pct = clamp_pct(pct);
    return ((unsigned long)pct * max + 50UL) / 100UL;
}

static void notify_ui(void)
{
    if (g_notify) PostMessageW(g_notify, WM_APP_DISPLAYS, 0, 0);
}

/* ---- DDC/CI ------------------------------------------------------------ */

static int ddc_read(HANDLE h, DWORD *cur, DWORD *max)
{
    for (int attempt = 0; attempt < 3; attempt++) {
        MC_VCP_CODE_TYPE type;
        *cur = 0; *max = 0;
        if (GetVCPFeatureAndVCPFeatureReply(h, VCP_BRIGHTNESS, &type, cur, max) && *max > 0)
            return 1;
        Sleep(40); /* DDC/CI asks for a pause before a retry */
    }
    return 0;
}

static int ddc_write(HANDLE h, DWORD max, int percent)
{
    DWORD value = (DWORD)disp_pct_to_raw(percent, max);
    for (int attempt = 0; attempt < 2; attempt++) {
        if (SetVCPFeature(h, VCP_BRIGHTNESS, value)) return 1;
        Sleep(40);
    }
    return 0;
}

/* Friendly name ("DELL U2723QE") of the monitor shown on a GDI device
 * (\\.\DISPLAY1). The physical monitor description is often only
 * "Generic PnP Monitor". */
static int friendly_name(const wchar_t *gdi, wchar_t *out, size_t cap)
{
    UINT32 np = 0, nm = 0;
    int found = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS || !np)
        return 0;
    DISPLAYCONFIG_PATH_INFO *paths = (DISPLAYCONFIG_PATH_INFO *)calloc(np, sizeof *paths);
    DISPLAYCONFIG_MODE_INFO *modes = (DISPLAYCONFIG_MODE_INFO *)calloc(nm ? nm : 1, sizeof *modes);
    if (paths && modes &&
        QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths, &nm, modes, NULL) == ERROR_SUCCESS) {
        for (UINT32 i = 0; i < np && !found; i++) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME src;
            ZeroMemory(&src, sizeof src);
            src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            src.header.size = sizeof src;
            src.header.adapterId = paths[i].sourceInfo.adapterId;
            src.header.id = paths[i].sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS) continue;
            if (_wcsicmp(src.viewGdiDeviceName, gdi) != 0) continue;

            DISPLAYCONFIG_TARGET_DEVICE_NAME tgt;
            ZeroMemory(&tgt, sizeof tgt);
            tgt.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
            tgt.header.size = sizeof tgt;
            tgt.header.adapterId = paths[i].targetInfo.adapterId;
            tgt.header.id = paths[i].targetInfo.id;
            if (DisplayConfigGetDeviceInfo(&tgt.header) == ERROR_SUCCESS &&
                tgt.monitorFriendlyDeviceName[0]) {
                wcsncpy_s(out, cap, tgt.monitorFriendlyDeviceName, _TRUNCATE);
                found = 1;
            }
        }
    }
    free(paths);
    free(modes);
    return found;
}

typedef struct ScanCtx { Disp *list; int n; } ScanCtx;

static BOOL CALLBACK scan_monitor(HMONITOR hmon, HDC hdc, LPRECT rc, LPARAM lp)
{
    ScanCtx *ctx = (ScanCtx *)lp;
    MONITORINFOEXW mi;
    DWORD count = 0;
    (void)hdc; (void)rc;

    ZeroMemory(&mi, sizeof mi);
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(hmon, (MONITORINFO *)&mi)) return TRUE;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(hmon, &count) || !count) return TRUE;
    if (count > 4) count = 4;

    PHYSICAL_MONITOR pm[4];
    if (!GetPhysicalMonitorsFromHMONITOR(hmon, count, pm)) return TRUE;

    wchar_t fname[64] = L"";
    int have_fname = friendly_name(mi.szDevice, fname, 64);

    for (DWORD i = 0; i < count; i++) {
        DWORD cur, max;
        if (ctx->n >= MAX_DISPLAYS || !ddc_read(pm[i].hPhysicalMonitor, &cur, &max)) {
            DestroyPhysicalMonitor(pm[i].hPhysicalMonitor);
            continue;
        }
        if (cur > max) cur = max;
        Disp *d = &ctx->list[ctx->n++];
        ZeroMemory(d, sizeof *d);
        d->kind = DISP_DDC;
        d->phys = pm[i].hPhysicalMonitor;
        d->max = max;
        d->left = mi.rcMonitor.left;
        d->percent = d->target = d->applied = disp_raw_to_pct(cur, max);
        const wchar_t *base = have_fname ? fname :
            (pm[i].szPhysicalMonitorDescription[0] ? pm[i].szPhysicalMonitorDescription : L"Display");
        if (count > 1)
            swprintf(d->name, 96, L"%ls (%lu)", base, (unsigned long)(i + 1));
        else
            wcsncpy_s(d->name, 96, base, _TRUNCATE);
    }
    return TRUE;
}

/* ---- WMI (built-in laptop panels) -------------------------------------- */

static int wmi_connect(void)
{
    if (g_wmi) return 1;
    if (g_wmi_tried) return 0;
    g_wmi_tried = 1;

    IWbemLocator *loc = NULL;
    if (FAILED(CoCreateInstance(&CLSID_WbemLocator, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWbemLocator, (void **)&loc)))
        return 0;
    BSTR ns = SysAllocString(L"ROOT\\WMI");
    HRESULT hr = IWbemLocator_ConnectServer(loc, ns, NULL, NULL, NULL, 0, NULL, NULL, &g_wmi);
    SysFreeString(ns);
    IWbemLocator_Release(loc);
    if (FAILED(hr)) { g_wmi = NULL; return 0; }
    CoSetProxyBlanket((IUnknown *)g_wmi, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                      RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
    return 1;
}

static IEnumWbemClassObject *wmi_query(const wchar_t *wql)
{
    IEnumWbemClassObject *en = NULL;
    BSTR lang = SysAllocString(L"WQL"), q = SysAllocString(wql);
    HRESULT hr = IWbemServices_ExecQuery(g_wmi, lang, q,
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &en);
    SysFreeString(lang);
    SysFreeString(q);
    return SUCCEEDED(hr) ? en : NULL;
}

static int variant_int(const VARIANT *v)
{
    switch (v->vt) {
    case VT_UI1: return v->bVal;
    case VT_I2:  return v->iVal;
    case VT_I4:  return (int)v->lVal;
    case VT_UI4: return (int)v->ulVal;
    default:     return -1;
    }
}

/* Reads every active panel. When inst is given, returns only that panel's
 * value (or -1); otherwise appends the panels to list. */
static int wmi_read(Disp *list, int *n, const wchar_t *inst)
{
    int result = -1;
    if (!wmi_connect()) return -1;
    IEnumWbemClassObject *en = wmi_query(L"SELECT InstanceName, CurrentBrightness, Active FROM WmiMonitorBrightness");
    if (!en) return -1;
    for (;;) {
        IWbemClassObject *obj = NULL;
        ULONG got = 0;
        if (IEnumWbemClassObject_Next(en, 2000, 1, &obj, &got) != S_OK || !got) break;
        VARIANT vname, vcur, vact;
        VariantInit(&vname); VariantInit(&vcur); VariantInit(&vact);
        IWbemClassObject_Get(obj, L"InstanceName", 0, &vname, NULL, NULL);
        IWbemClassObject_Get(obj, L"CurrentBrightness", 0, &vcur, NULL, NULL);
        IWbemClassObject_Get(obj, L"Active", 0, &vact, NULL, NULL);
        int active = vact.vt != VT_BOOL || vact.boolVal != VARIANT_FALSE;
        int cur = variant_int(&vcur);
        if (active && cur >= 0 && vname.vt == VT_BSTR && vname.bstrVal) {
            if (inst) {
                if (_wcsicmp(inst, vname.bstrVal) == 0) result = clamp_pct(cur);
            } else if (*n < MAX_DISPLAYS) {
                Disp *d = &list[(*n)++];
                ZeroMemory(d, sizeof *d);
                d->kind = DISP_WMI;
                d->left = LONG_MIN; /* built-in panel first */
                wcsncpy_s(d->inst, 256, vname.bstrVal, _TRUNCATE);
                wcscpy_s(d->name, 96, L"Built-in display");
                d->percent = d->target = d->applied = clamp_pct(cur);
                result = 0;
            }
        }
        VariantClear(&vname); VariantClear(&vcur); VariantClear(&vact);
        IWbemClassObject_Release(obj);
    }
    IEnumWbemClassObject_Release(en);
    return result;
}

static int wmi_write(const wchar_t *inst, int percent)
{
    int ok = 0;
    BSTR path = NULL;
    if (!wmi_connect()) return 0;

    /* Find the object path of the panel's methods instance. */
    IEnumWbemClassObject *en = wmi_query(L"SELECT InstanceName FROM WmiMonitorBrightnessMethods");
    if (!en) return 0;
    for (;;) {
        IWbemClassObject *obj = NULL;
        ULONG got = 0;
        if (IEnumWbemClassObject_Next(en, 2000, 1, &obj, &got) != S_OK || !got) break;
        VARIANT vname, vpath;
        VariantInit(&vname); VariantInit(&vpath);
        IWbemClassObject_Get(obj, L"InstanceName", 0, &vname, NULL, NULL);
        IWbemClassObject_Get(obj, L"__PATH", 0, &vpath, NULL, NULL);
        if (!path && vname.vt == VT_BSTR && vpath.vt == VT_BSTR &&
            vname.bstrVal && vpath.bstrVal && _wcsicmp(vname.bstrVal, inst) == 0)
            path = SysAllocString(vpath.bstrVal);
        VariantClear(&vname); VariantClear(&vpath);
        IWbemClassObject_Release(obj);
    }
    IEnumWbemClassObject_Release(en);
    if (!path) return 0;

    BSTR cls_name = SysAllocString(L"WmiMonitorBrightnessMethods");
    BSTR method = SysAllocString(L"WmiSetBrightness");
    IWbemClassObject *cls = NULL, *in_def = NULL, *in = NULL;
    if (SUCCEEDED(IWbemServices_GetObject(g_wmi, cls_name, 0, NULL, &cls, NULL)) &&
        SUCCEEDED(IWbemClassObject_GetMethod(cls, method, 0, &in_def, NULL)) && in_def &&
        SUCCEEDED(IWbemClassObject_SpawnInstance(in_def, 0, &in))) {
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_I4;
        v.lVal = 0; /* Timeout: 0 = keep the value */
        IWbemClassObject_Put(in, L"Timeout", 0, &v, 0);
        v.vt = VT_UI1;
        v.bVal = (BYTE)clamp_pct(percent);
        IWbemClassObject_Put(in, L"Brightness", 0, &v, 0);
        ok = SUCCEEDED(IWbemServices_ExecMethod(g_wmi, path, method, 0, NULL, in, NULL, NULL));
    }
    if (in) IWbemClassObject_Release(in);
    if (in_def) IWbemClassObject_Release(in_def);
    if (cls) IWbemClassObject_Release(cls);
    SysFreeString(cls_name);
    SysFreeString(method);
    SysFreeString(path);
    return ok;
}

/* ---- worker ------------------------------------------------------------ */

static void release_list(Disp *list, int n)
{
    for (int i = 0; i < n; i++)
        if (list[i].kind == DISP_DDC && list[i].phys) DestroyPhysicalMonitor(list[i].phys);
}

static int cmp_left(const void *a, const void *b)
{
    LONG la = ((const Disp *)a)->left, lb = ((const Disp *)b)->left;
    return la < lb ? -1 : la > lb ? 1 : 0;
}

static void do_rescan(void)
{
    static Disp fresh[MAX_DISPLAYS], old[MAX_DISPLAYS];
    int n_old;
    ScanCtx ctx = { fresh, 0 };

    wmi_read(fresh, &ctx.n, NULL);
    EnumDisplayMonitors(NULL, NULL, scan_monitor, (LPARAM)&ctx);
    qsort(fresh, (size_t)ctx.n, sizeof *fresh, cmp_left);

    EnterCriticalSection(&g_cs);
    memcpy(old, g_d, sizeof old);
    n_old = g_n;
    memcpy(g_d, fresh, sizeof fresh);
    g_n = ctx.n;
    g_gen++;
    LeaveCriticalSection(&g_cs);

    release_list(old, n_old);
    InterlockedExchange(&g_ready, 1);
}

static void do_refresh(void)
{
    int changed = 0;
    for (int i = 0;; i++) {
        Disp d;
        unsigned gen;
        EnterCriticalSection(&g_cs);
        if (i >= g_n) { LeaveCriticalSection(&g_cs); break; }
        d = g_d[i];
        gen = g_gen;
        LeaveCriticalSection(&g_cs);
        if (d.target != d.applied) continue; /* a write is pending: keep it */

        int value = -1;
        if (d.kind == DISP_DDC) {
            DWORD cur, max;
            if (ddc_read(d.phys, &cur, &max)) {
                if (cur > max) cur = max;
                value = disp_raw_to_pct(cur, max);
            }
        } else {
            value = wmi_read(NULL, NULL, d.inst);
        }
        if (value < 0) continue;

        EnterCriticalSection(&g_cs);
        if (gen == g_gen && g_d[i].target == d.target && g_d[i].applied == d.applied &&
            g_d[i].percent != value) {
            g_d[i].percent = g_d[i].target = g_d[i].applied = value;
            changed = 1;
        }
        LeaveCriticalSection(&g_cs);
    }
    if (changed) notify_ui();
}

/* Writes the newest target of every display until none is pending. */
static void do_apply(void)
{
    for (;;) {
        int idx = -1, target = 0;
        Disp d = { 0 };
        unsigned gen;
        EnterCriticalSection(&g_cs);
        for (int i = 0; i < g_n; i++)
            if (g_d[i].target != g_d[i].applied) { idx = i; break; }
        if (idx >= 0) { d = g_d[idx]; target = d.target; }
        gen = g_gen;
        LeaveCriticalSection(&g_cs);
        if (idx < 0) return;

        if (d.kind == DISP_DDC) ddc_write(d.phys, d.max, target);
        else wmi_write(d.inst, target);

        /* Marked as applied even on failure, so a monitor that stopped
         * answering does not keep the thread busy forever. */
        EnterCriticalSection(&g_cs);
        if (gen == g_gen && idx < g_n) g_d[idx].applied = target;
        LeaveCriticalSection(&g_cs);
        if (InterlockedCompareExchange(&g_quit, 0, 0)) return;
    }
}

static DWORD WINAPI worker(LPVOID arg)
{
    (void)arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
                         RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);
    for (;;) {
        WaitForSingleObject(g_event, INFINITE);
        if (InterlockedCompareExchange(&g_quit, 0, 0)) break;
        if (InterlockedExchange(&g_req_rescan, 0)) {
            do_rescan();
            notify_ui();
        }
        do_apply();
        if (InterlockedExchange(&g_req_refresh, 0)) do_refresh();
        do_apply();
    }
    EnterCriticalSection(&g_cs);
    release_list(g_d, g_n);
    g_n = 0;
    LeaveCriticalSection(&g_cs);
    if (g_wmi) { IWbemServices_Release(g_wmi); g_wmi = NULL; }
    CoUninitialize();
    return 0;
}

/* ---- public ------------------------------------------------------------ */

void disp_start(HWND notify)
{
    InitializeCriticalSection(&g_cs);
    g_notify = notify;
    g_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_req_rescan = 1;
    g_thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    SetEvent(g_event);
}

void disp_stop(void)
{
    if (!g_thread) return;
    InterlockedExchange(&g_quit, 1);
    SetEvent(g_event);
    /* A hung DDC/CI call must not keep the process alive on exit. */
    WaitForSingleObject(g_thread, 3000);
    CloseHandle(g_thread);
    g_thread = NULL;
    g_notify = NULL;
}

void disp_rescan(void)
{
    InterlockedExchange(&g_req_rescan, 1);
    SetEvent(g_event);
}

void disp_refresh(void)
{
    InterlockedExchange(&g_req_refresh, 1);
    SetEvent(g_event);
}

int disp_ready(void)
{
    return (int)InterlockedCompareExchange(&g_ready, 0, 0);
}

int disp_snapshot(DispView *out, int max, unsigned *gen)
{
    int n;
    EnterCriticalSection(&g_cs);
    n = g_n < max ? g_n : max;
    for (int i = 0; i < n; i++) {
        wcscpy_s(out[i].name, 96, g_d[i].name);
        out[i].kind = g_d[i].kind;
        out[i].percent = g_d[i].percent;
    }
    if (gen) *gen = g_gen;
    LeaveCriticalSection(&g_cs);
    return n;
}

void disp_set(unsigned gen, int index, int percent)
{
    percent = clamp_pct(percent);
    EnterCriticalSection(&g_cs);
    if (gen == g_gen && index >= 0 && index < g_n) {
        g_d[index].percent = percent;
        g_d[index].target = percent;
    }
    LeaveCriticalSection(&g_cs);
    SetEvent(g_event);
}
