/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The few settings live in HKCU\Software\Dolumen; "Start with Windows" is
 * the usual value in the per-user Run key.
 */
#include "dolumen.h"
#include <wchar.h>

int settings_get(const wchar_t *name, int fallback)
{
    DWORD v = 0, size = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, SETTINGS_KEY, name, RRF_RT_REG_DWORD, NULL, &v, &size) == ERROR_SUCCESS)
        return (int)v;
    return fallback;
}

void settings_set(const wchar_t *name, int value)
{
    HKEY k;
    DWORD v = (DWORD)value;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SETTINGS_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;
    RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof v);
    RegCloseKey(k);
}

void settings_remove_all(void)
{
    RegDeleteTreeW(HKEY_CURRENT_USER, SETTINGS_KEY);
    RegDeleteKeyW(HKEY_CURRENT_USER, SETTINGS_KEY);
    startup_set(0);
}

int startup_enabled(void)
{
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE, RRF_RT_REG_SZ, NULL, NULL, NULL) == ERROR_SUCCESS;
}

void startup_set(int on)
{
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t exe[MAX_PATH], cmd[MAX_PATH + 4];
        DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
        if (n && n < MAX_PATH) {
            swprintf(cmd, MAX_PATH + 4, L"\"%ls\"", exe);
            RegSetValueExW(key, RUN_VALUE, 0, REG_SZ, (const BYTE *)cmd,
                           (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
        }
    } else {
        RegDeleteValueW(key, RUN_VALUE);
    }
    RegCloseKey(key);
}

void startup_follow_self(void)
{
    if (startup_enabled()) startup_set(1);
}
