/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Self-installer. Dolumen.exe installs itself: it copies itself to
 * %ProgramFiles%\Dolumen, adds a Start menu shortcut and registers in
 * "Installed apps". No external installer technology is used.
 */
#define COBJMACROS
#include "dolumen.h"
#include "resource.h"
#include "version.h"

#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define PATH_CAP      1024
#define UNINSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Dolumen"
#define APPPATH_KEY   L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\Dolumen.exe"
#define TITLE_SETUP   L"Dolumen Setup"

/* ---- paths -------------------------------------------------------------- */

void inst_install_dir(wchar_t *out, size_t cap)
{
    PWSTR pf = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_ProgramFiles, 0, NULL, &pf)) && pf) {
        swprintf(out, cap, L"%ls\\Dolumen", pf);
        CoTaskMemFree(pf);
    } else {
        swprintf(out, cap, L"C:\\Program Files\\Dolumen");
    }
}

void inst_installed_exe(wchar_t *out, size_t cap)
{
    wchar_t dir[MAX_PATH];
    inst_install_dir(dir, MAX_PATH);
    swprintf(out, cap, L"%ls\\Dolumen.exe", dir);
}

static void self_path(wchar_t *out, DWORD cap)
{
    DWORD n = GetModuleFileNameW(NULL, out, cap);
    if (n == 0 || n >= cap) out[0] = 0;
}

static int file_exists(const wchar_t *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int same_path(const wchar_t *a, const wchar_t *b)
{
    wchar_t fa[PATH_CAP], fb[PATH_CAP];
    if (!GetFullPathNameW(a, PATH_CAP, fa, NULL)) return 0;
    if (!GetFullPathNameW(b, PATH_CAP, fb, NULL)) return 0;
    return CompareStringOrdinal(fa, -1, fb, -1, TRUE) == CSTR_EQUAL;
}

int inst_running_installed(void)
{
    wchar_t self[PATH_CAP], target[PATH_CAP];
    self_path(self, PATH_CAP);
    inst_installed_exe(target, PATH_CAP);
    return self[0] && same_path(self, target);
}

int inst_installed_version(wchar_t *version, size_t cap)
{
    HKEY k;
    if (cap) version[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD type = 0, bytes = (DWORD)((cap - 1) * sizeof(wchar_t));
        if (RegQueryValueExW(k, L"DisplayVersion", NULL, &type, (BYTE *)version, &bytes) == ERROR_SUCCESS &&
            type == REG_SZ)
            version[bytes / sizeof(wchar_t)] = 0;
        else if (cap)
            version[0] = 0;
        RegCloseKey(k);
    }
    wchar_t exe[PATH_CAP];
    inst_installed_exe(exe, PATH_CAP);
    return file_exists(exe);
}

static int is_elevated(void)
{
    HANDLE token;
    TOKEN_ELEVATION e;
    DWORD size = 0;
    int elevated = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        if (GetTokenInformation(token, TokenElevation, &e, sizeof e, &size)) elevated = e.TokenIsElevated != 0;
        CloseHandle(token);
    }
    return elevated;
}

/* Runs this executable elevated with args and waits, keeping the caller's
 * windows responsive. Returns 1 when the elevated process ran. */
static int run_elevated(HWND owner, const wchar_t *args, DWORD *exit_code)
{
    wchar_t self[PATH_CAP];
    int quit = 0;
    WPARAM quit_code = 0;
    self_path(self, PATH_CAP);
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof sei);
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.hwnd = owner;
    sei.lpVerb = L"runas";
    sei.lpFile = self;
    sei.lpParameters = args;
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) return 0;
    while (!quit) {
        DWORD r = MsgWaitForMultipleObjects(1, &sei.hProcess, FALSE, INFINITE, QS_ALLINPUT);
        if (r == WAIT_OBJECT_0) break;
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { /* the uninstaller closed us */
                quit = 1;
                quit_code = msg.wParam;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    DWORD code = 1;
    if (!quit) GetExitCodeProcess(sei.hProcess, &code);
    CloseHandle(sei.hProcess);
    if (exit_code) *exit_code = code;
    if (quit) PostQuitMessage((int)quit_code);
    return 1;
}

/* ---- registry helpers --------------------------------------------------- */

static int reg_sz(HKEY root, const wchar_t *key, const wchar_t *name, const wchar_t *value)
{
    HKEY k;
    if (RegCreateKeyExW(root, key, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS) return 0;
    LONG r = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)value, (DWORD)((wcslen(value) + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

static int reg_set_dword(HKEY root, const wchar_t *key, const wchar_t *name, DWORD value)
{
    HKEY k;
    if (RegCreateKeyExW(root, key, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS) return 0;
    LONG r = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&value, sizeof value);
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

/* ---- running copies ------------------------------------------------------ */

/* Closes the copies that run from Program Files (the one about to be
 * replaced or removed). A portable copy, such as the one that asked for the
 * installation, is left alone. */
void inst_close_running(void)
{
    wchar_t target[PATH_CAP];
    HWND w = NULL;
    int closed = 0;
    inst_installed_exe(target, PATH_CAP);
    while (closed < 4 && (w = FindWindowExW(NULL, w, MAIN_CLASS, NULL)) != NULL) {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (pid == GetCurrentProcessId()) continue;
        HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!p) continue;
        wchar_t image[PATH_CAP];
        DWORD n = PATH_CAP;
        if (QueryFullProcessImageNameW(p, 0, image, &n) && same_path(image, target)) {
            PostMessageW(w, WM_CLOSE, 0, 0);
            WaitForSingleObject(p, 3000);
            closed++;
            w = NULL; /* the window list changed: start again */
        }
        CloseHandle(p);
    }
}

/* ---- install / uninstall ------------------------------------------------- */

static int shortcut_path(wchar_t *out, size_t cap)
{
    PWSTR dir = NULL;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_CommonPrograms, 0, NULL, &dir)) || !dir) return 0;
    swprintf(out, cap, L"%ls\\Dolumen.lnk", dir);
    CoTaskMemFree(dir);
    return 1;
}

static int create_shortcut(const wchar_t *lnk, const wchar_t *target, const wchar_t *workdir)
{
    IShellLinkW *sl = NULL;
    IPersistFile *pf = NULL;
    int ok = 0;
    HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) {
        IShellLinkW_SetPath(sl, target);
        IShellLinkW_SetWorkingDirectory(sl, workdir);
        IShellLinkW_SetDescription(sl, L"Set the brightness of your displays");
        IShellLinkW_SetIconLocation(sl, target, 0);
        if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
            ok = SUCCEEDED(IPersistFile_Save(pf, lnk, TRUE));
            IPersistFile_Release(pf);
        }
        IShellLinkW_Release(sl);
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return ok;
}

static void write_license(const wchar_t *dir)
{
    HRSRC res = FindResourceW(NULL, MAKEINTRESOURCEW(IDR_LICENSE), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    HGLOBAL h = res ? LoadResource(NULL, res) : NULL;
    const void *data = h ? LockResource(h) : NULL;
    DWORD len = res ? SizeofResource(NULL, res) : 0;
    if (!data || !len) return;
    wchar_t path[PATH_CAP];
    swprintf(path, PATH_CAP, L"%ls\\LICENSE.txt", dir);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(f, data, len, &written, NULL);
    CloseHandle(f);
}

static void fail(int quiet, const wchar_t *what)
{
    if (quiet) return;
    wchar_t msg[512];
    DWORD err = GetLastError();
    swprintf(msg, 512, L"%ls\n\nWindows error code: %lu", what, err);
    MessageBoxW(NULL, msg, TITLE_SETUP, MB_ICONERROR | MB_OK);
}

static int do_install(int quiet)
{
    wchar_t dir[MAX_PATH], self[PATH_CAP], target[PATH_CAP], old[PATH_CAP];
    inst_install_dir(dir, MAX_PATH);
    inst_installed_exe(target, PATH_CAP);
    self_path(self, PATH_CAP);
    if (!self[0]) return 1;

    if (!CreateDirectoryW(dir, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) {
        fail(quiet, L"Could not create the installation folder.");
        return 2;
    }
    if (!same_path(self, target)) {
        inst_close_running(); /* an older installed copy may be in the tray */
        swprintf(old, PATH_CAP, L"%ls\\Dolumen.old.exe", dir);
        DeleteFileW(old);
        if (file_exists(target)) {
            /* A running executable can be renamed but not overwritten. */
            if (!MoveFileExW(target, old, MOVEFILE_REPLACE_EXISTING)) {
                fail(quiet, L"Could not replace the installed Dolumen.exe. Exit Dolumen from its tray menu and try again.");
                return 3;
            }
        }
        if (!CopyFileW(self, target, FALSE)) {
            fail(quiet, L"Could not copy Dolumen.exe to Program Files.");
            if (file_exists(old)) MoveFileExW(old, target, MOVEFILE_REPLACE_EXISTING);
            return 4;
        }
        if (file_exists(old) && !DeleteFileW(old)) MoveFileExW(old, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    write_license(dir);

    wchar_t lnk[PATH_CAP];
    if (shortcut_path(lnk, PATH_CAP)) create_shortcut(lnk, target, dir);

    /* "Installed apps" entry */
    wchar_t quoted[PATH_CAP + 4], value[PATH_CAP + 64];
    swprintf(quoted, PATH_CAP + 4, L"\"%ls\"", target);
    reg_sz(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"DisplayName", L"Dolumen");
    reg_sz(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"DisplayVersion", DOLUMEN_VERSION_WSTR);
    reg_sz(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"Publisher", L"Dolumen contributors");
    reg_sz(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"DisplayIcon", target);
    reg_sz(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"InstallLocation", dir);
    reg_sz(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"URLInfoAbout", DOLUMEN_URL_WSTR);
    reg_sz(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"HelpLink", DOLUMEN_URL_WSTR);
    swprintf(value, PATH_CAP + 64, L"%ls --uninstall", quoted);
    reg_sz(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"UninstallString", value);
    swprintf(value, PATH_CAP + 64, L"%ls --uninstall --quiet", quoted);
    reg_sz(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"QuietUninstallString", value);
    reg_set_dword(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"NoModify", 1);
    reg_set_dword(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"NoRepair", 1);
    {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(target, GetFileExInfoStandard, &fa))
            reg_set_dword(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"EstimatedSize", (fa.nFileSizeLow + 1023) / 1024 + 40);
        SYSTEMTIME st;
        GetLocalTime(&st);
        wchar_t date[16];
        swprintf(date, 16, L"%04u%02u%02u", st.wYear, st.wMonth, st.wDay);
        reg_sz(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, L"InstallDate", date);
    }

    /* Run dialog: "dolumen" */
    reg_sz(HKEY_LOCAL_MACHINE, APPPATH_KEY, NULL, target);
    reg_sz(HKEY_LOCAL_MACHINE, APPPATH_KEY, L"Path", dir);
    return 0;
}

static int do_uninstall(int quiet)
{
    wchar_t dir[MAX_PATH], target[PATH_CAP], path[PATH_CAP], self[PATH_CAP];
    inst_install_dir(dir, MAX_PATH);
    inst_installed_exe(target, PATH_CAP);

    if (!quiet && MessageBoxW(NULL, L"Remove Dolumen from this computer?\n\nThe brightness of your displays stays as it is.",
                              L"Uninstall Dolumen", MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES)
        return 10;

    inst_close_running();
    if (shortcut_path(path, PATH_CAP)) DeleteFileW(path);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, UNINSTALL_KEY);
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, UNINSTALL_KEY);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, APPPATH_KEY);
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, APPPATH_KEY);
    settings_remove_all(); /* also "Start with Windows" */

    self_path(self, PATH_CAP);
    swprintf(path, PATH_CAP, L"%ls\\LICENSE.txt", dir);
    DeleteFileW(path);
    swprintf(path, PATH_CAP, L"%ls\\Dolumen.old.exe", dir);
    DeleteFileW(path);
    if (same_path(self, target)) {
        /* An executable cannot delete itself while it runs: let a hidden
         * command interpreter remove the folder once this process exits. */
        wchar_t sys[MAX_PATH], cmd[PATH_CAP * 2];
        GetSystemDirectoryW(sys, MAX_PATH);
        swprintf(cmd, PATH_CAP * 2,
                 L"\"%ls\\cmd.exe\" /d /c \"ping -n 4 127.0.0.1 >nul & del /f /q \"%ls\" & rmdir \"%ls\"\"", sys, target,
                 dir);
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, sys, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else {
            MoveFileExW(target, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
            MoveFileExW(dir, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
    } else {
        DeleteFileW(target);
        RemoveDirectoryW(dir);
    }
    if (!quiet) MessageBoxW(NULL, L"Dolumen has been removed from this computer.", L"Uninstall Dolumen",
                            MB_ICONINFORMATION | MB_OK);
    return 0;
}

/* ---- command line and prompts ------------------------------------------- */

static int has_arg(int argc, wchar_t **argv, const wchar_t *flag)
{
    for (int i = 1; i < argc; i++)
        if (CompareStringOrdinal(argv[i], -1, flag, -1, TRUE) == CSTR_EQUAL) return 1;
    return 0;
}

int inst_handle_command_line(int argc, wchar_t **argv, int *exit_code)
{
    int install = has_arg(argc, argv, L"--install");
    int uninstall = has_arg(argc, argv, L"--uninstall");
    if (!install && !uninstall) return 0;
    int quiet = has_arg(argc, argv, L"--quiet");
    if (!is_elevated()) {
        wchar_t args[64];
        swprintf(args, 64, L"%ls%ls", install ? L"--install" : L"--uninstall", quiet ? L" --quiet" : L"");
        DWORD code = 1;
        if (!run_elevated(NULL, args, &code)) code = ERROR_CANCELLED;
        *exit_code = (int)code;
        return 1;
    }
    if (install) {
        int r = do_install(quiet);
        if (r == 0 && !quiet)
            MessageBoxW(NULL, L"Dolumen is installed. You can start it from the Start menu.", TITLE_SETUP,
                        MB_ICONINFORMATION | MB_OK);
        *exit_code = r;
    } else {
        *exit_code = do_uninstall(quiet);
    }
    return 1;
}

int inst_launch_installed(void)
{
    wchar_t exe[PATH_CAP], dir[MAX_PATH], cmd[PATH_CAP + 8];
    inst_installed_exe(exe, PATH_CAP);
    inst_install_dir(dir, MAX_PATH);
    swprintf(cmd, PATH_CAP + 8, L"\"%ls\"", exe);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi)) return 0;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

static int elevated_install(HWND owner)
{
    DWORD code = 1;
    if (!run_elevated(owner, L"--install --quiet", &code)) return 0;
    if (code != 0) {
        MessageBoxW(owner, L"Dolumen could not be installed. You can keep using this copy.", TITLE_SETUP,
                    MB_ICONWARNING | MB_OK);
        return 0;
    }
    return 1;
}

int inst_offer_wanted(void)
{
    if (settings_get(L"NoInstallPrompt", 0) || inst_running_installed()) return 0;
    wchar_t ver[64];
    int installed = inst_installed_version(ver, 64);
    return !(installed && wcscmp(ver, DOLUMEN_VERSION_WSTR) == 0);
}

static HRESULT CALLBACK offer_cb(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LONG_PTR data)
{
    (void)wp; (void)lp; (void)data;
    if (msg == TDN_CREATED) SendMessageW(hwnd, TDM_SET_BUTTON_ELEVATION_REQUIRED_STATE, 100, TRUE);
    return S_OK;
}

int inst_startup_offer(void)
{
    if (!inst_offer_wanted()) return 0;
    wchar_t ver[64];
    int installed = inst_installed_version(ver, 64);

    TASKDIALOG_BUTTON buttons[2];
    buttons[0].nButtonID = 100;
    buttons[0].pszButtonText = installed
        ? L"Update the installed copy\nReplaces the version in Program Files with this one."
        : L"Install Dolumen\nCopies Dolumen to Program Files and adds it to the Start menu.";
    buttons[1].nButtonID = 101;
    buttons[1].pszButtonText = L"Run without installing\nUse this copy as a portable app.";

    TASKDIALOGCONFIG tc;
    memset(&tc, 0, sizeof tc);
    tc.cbSize = sizeof tc;
    tc.hInstance = GetModuleHandleW(NULL);
    tc.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    tc.pszWindowTitle = L"Dolumen";
    tc.pszMainIcon = MAKEINTRESOURCEW(IDI_APP);
    tc.pszMainInstruction = installed ? L"Update Dolumen on this PC?" : L"Install Dolumen on this PC?";
    tc.pszContent = L"Dolumen is a single program file. Installing it takes a second and needs administrator "
                    L"approval. You can uninstall it any time from Settings \x2192 Apps.";
    tc.cButtons = 2;
    tc.pButtons = buttons;
    tc.nDefaultButton = 100;
    tc.pszVerificationText = L"Don't ask me again";
    tc.pfCallback = offer_cb;

    int button = 0;
    BOOL never = FALSE;
    if (FAILED(TaskDialogIndirect(&tc, &button, NULL, &never))) return 0;
    if (never) settings_set(L"NoInstallPrompt", 1);
    if (button != 100) return 0;
    return elevated_install(NULL) && inst_launch_installed();
}

int inst_interactive_install(HWND owner)
{
    if (inst_running_installed()) {
        MessageBoxW(owner, L"This copy of Dolumen is already the installed one.", L"Dolumen", MB_ICONINFORMATION | MB_OK);
        return 0;
    }
    return elevated_install(owner);
}

void inst_interactive_uninstall(HWND owner)
{
    wchar_t ver[64];
    if (!inst_installed_version(ver, 64)) {
        MessageBoxW(owner, L"Dolumen is not installed on this computer. A portable copy can simply be deleted.",
                    L"Dolumen", MB_ICONINFORMATION | MB_OK);
        return;
    }
    DWORD code = 1;
    run_elevated(owner, L"--uninstall", &code);
}
