# Dolumen architecture

Dolumen is a single Windows program in plain C (C11). It uses only Windows itself (user32, gdi32, shell32, advapi32, dxva2, dwmapi, shcore, ole32, oleaut32, comctl32, winhttp) and the C standard library.

```text
 tray icon, flyout, menu, hotkeys          (app.c, UI thread)
        |  set target %             ^  displays changed / values read
        v                           |
 +-----------------------------------------+
 | displays.c   worker thread              |
 |   DDC/CI via dxva2.dll  (external)      |
 |   WMI  root\WMI         (laptop panel)  |
 +-----------------------------------------+
```

## Files

| File | Purpose |
| --- | --- |
| `src/app.c` | Entry point, tray icon, flyout painting and input, right-click menu, global hotkeys, single instance, following the schedule. |
| `src/schedwin.c` | The schedule window: the 24-hour graph and its editing. |
| `src/schedule.c` | The schedule model: points, the value at a moment of the day, storing it. |
| `src/draw.c` | Theme colours, the double buffer, anti-aliased shapes and the switch, shared by both windows. |
| `src/displays.c` | Display discovery, DDC/CI, WMI and the worker thread. |
| `src/icon.c` | The sun icon, drawn with signed distance functions. Used at run time and by `tools/makeicon.c`. |
| `src/install.c` | The self-installer. |
| `src/update.c` | The manual GitHub update check and the version comparison helpers. |
| `src/settings.c` | Settings in `HKCU\Software\Dolumen`. |
| `src/dolumen.h` | Shared declarations. |
| `src/version.h` | The version number, the single source of truth. |
| `src/dolumen.rc`, `src/dolumen.manifest` | Resources and manifest (per-monitor DPI awareness, version). |
| `tests/test_core.c` | Unit tests of the update-version helpers, the value mapping and the schedule. |
| `tools/makeicon.c`, `tools/mkcover.c` | Draw `assets\dolumen.ico` and `docs\images\cover.png`. |

## Threads and the target/applied model

DDC/CI is slow: one command takes tens of milliseconds, and a monitor can be busy for longer. The user interface must never wait for it, so all hardware access runs on one worker thread.

Each display keeps two values: the **target** (what the user asked for, written by the UI thread) and the **applied** value (what the worker last sent). The worker loops over the displays and, when target and applied differ, sends the current target and stores it as applied. While you drag a slider the target changes many times per second, but the worker only ever reads the newest one, so intermediate values are dropped and commands never queue up. When the worker has nothing to do it sleeps until the UI thread wakes it.

## DDC/CI and WMI

External monitors are driven through `dxva2.dll`: the physical monitor handles are found for each display, and brightness is read and written with VCP code `0x10`. A monitor reports its own range (for example 0 to 50); the code maps it to 0 to 100% and back. Built-in laptop panels do not speak DDC/CI, so they are driven through WMI: `WmiMonitorBrightness` to read and its methods in `root\WMI` to set. The WMI path has not been tested on real hardware yet.

The display list is rebuilt at start, on *Rescan displays*, after a display change message and after resume from sleep. The monitor's name is the friendly name Windows reads from its EDID (through the display configuration API), so the flyout shows the real model name instead of "Generic PnP Monitor".

## The flyout

The flyout is a plain popup window; Windows 11 rounds its corners and draws its border and shadow (DWM attributes). Every frame is drawn into a 32-bit DIB: the slider track, thumb and focus ring are drawn with anti-aliased coverage computed in code, and the text is drawn on top with GDI. Colors come from the app theme (light or dark) and the Windows accent color, and sizes are scaled by the DPI of the monitor the window is on. Mouse, wheel and keyboard input is translated into a new target for one display.

## The schedule

A schedule is 2 to 24 points (minute of the day, percent), sorted by time. `sched_value_at` draws straight lines between neighbouring points and from the last point of the day to the first one of the next, so the value changes a little every few minutes instead of jumping. It is stored as text, `Schedule = "0000=10;0630=15;..."`, with `ScheduleOn` beside it.

`app.c` checks the schedule every 20 seconds (and after a display comes back, after resume and when the clock changes) and sets every display to the value of the moment; the worker only sends a command when the value really changed. Any change by hand starts a 3 minute hold during which the schedule waits. While a point is dragged in the schedule window, `app_preview` shows its brightness on all displays and the schedule pauses; on release the schedule takes over again (or, when it is off, the earlier values come back).

## Installer and settings

`src/install.c` copies `Dolumen.exe` to `C:\Program Files\Dolumen`, creates the Start menu shortcut and the *Installed apps* registration with an uninstall command. It needs administrator approval, so it relaunches itself elevated with `--install`. A newer downloaded copy offers to update the installed one. `--portable` skips the offer. Uninstalling removes the files, the shortcut, the *Start with Windows* entry and `HKCU\Software\Dolumen`.

`HKCU\Software\Dolumen` holds the "Don't ask me again" flag of the install offer and the schedule. *Start with Windows* is the usual `Dolumen` value in `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`; the installed copy points it at itself when it starts. Both live in `src/settings.c`.

## Ground rules

1. **No third-party code.** Every line is original; only Windows and the C standard library are used.
2. **The UI thread never touches a monitor.** All DDC/CI and WMI calls go through the worker thread.
3. **No network access** except the manual update check.
