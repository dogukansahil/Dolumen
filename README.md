<p align="center">
  <img src="docs/images/cover.png" width="100%" alt="Dolumen: a tray app that sets display brightness, written in plain C">
</p>

<p align="center">
  A small Windows tray app that sets the brightness of every display, written in plain C with no bundled libraries.
</p>

<p align="center">
  <a href="LICENSE"><img alt="License: GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-blue.svg"></a>
  <a href="https://github.com/dogukansahil/Dolumen/releases/latest"><img alt="Latest release" src="docs/images/badge-release.svg"></a>
  <a href="https://github.com/dogukansahil/Dolumen/actions/workflows/build.yml"><img alt="Build status" src="https://github.com/dogukansahil/Dolumen/actions/workflows/build.yml/badge.svg?branch=main"></a>
  <img alt="Platform: Windows 10 and 11" src="https://img.shields.io/badge/Windows-10%20%7C%2011-0a7bbb">
  <img alt="Language: C" src="https://img.shields.io/badge/language-C11-555555">
  <img alt="Dependencies: none" src="https://img.shields.io/badge/dependencies-none-brightgreen">
  <img alt="Size: 563 KB" src="https://img.shields.io/badge/size-563%20KB-informational">
  <img alt="Memory: about 3 MB" src="https://img.shields.io/badge/memory-~3%20MB-informational">
</p>

<p align="center">
  <img src="docs/images/screenshot.png" alt="The Dolumen flyout: a brightness slider for the display, with the monitor's name and the percentage" width="420">
</p>

## Why Dolumen

- **One slider per display.** Click the sun in the tray and a flyout shows every display by its real name, with its own slider. No hunting for the buttons on a monitor.
- **Small and light.** `Dolumen.exe` is a single 563 KB file, and waiting in the tray it uses about 3 MB of memory. There is no runtime, framework or browser engine to install.
- **Written from scratch.** The flyout, the icon and the installer are original code in this repository. Dolumen uses only Windows itself and the C standard library.
- **Quick.** Monitors answer slowly, so Dolumen talks to them from a background thread and sends only the newest value while you drag. The slider never lags behind your hand.
- **Private by design.** No telemetry. The only time it goes online is when you pick *Check for updates on GitHub*.

*Sizes are the release files; memory is the "Commit size" column of Task Manager's Details tab, measured on Windows 11 (x64) with version 1.0.0.*

## Features

- **Tray icon.** A sun drawn in code that follows the light or dark taskbar. Left click opens the flyout, right click opens the menu.
- **Windows 11 style flyout.** One slider per display, named after the monitor (for example "Odyssey G5") with the percentage shown. It follows the light or dark app theme and the Windows accent color, has rounded corners and is per-monitor DPI aware.
- **Mouse and keyboard.** Drag the slider, use the mouse wheel (5% steps) or the keyboard, see [Usage](#usage).
- **Brightness that follows the clock.** Draw your day as a curve: bright in the afternoon, dimmer in the evening, low at night. The brightness glides along the curve minute by minute, so the change is never sudden. See [Schedule](#schedule).
- **External monitors** through DDC/CI (VCP code `0x10`) using `dxva2.dll`.
- **Built-in laptop panels** through WMI (`WmiMonitorBrightness` in `root\WMI`).
- **Global hotkeys.** <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>Page Up</kbd> and <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>Page Down</kbd> change all displays by 10% and show the flyout briefly without taking focus.
- **Right-click menu.** Set all displays to 0, 25, 50, 75 or 100%, rescan displays, follow the schedule, edit the schedule, start with Windows, install or uninstall Dolumen, check for updates on GitHub, about, exit.
- **Rescans on its own** after a display is plugged in or removed and after Windows resumes from sleep.
- **Single instance.** Starting Dolumen again opens the flyout of the copy that is already running.
- **Installs itself.** See [Install](#install).

## Install

1. Download `Dolumen.exe` from the [latest release](https://github.com/dogukansahil/Dolumen/releases/latest).
2. Run it. The first time it runs outside Program Files, Dolumen asks what to do:
   - **Install Dolumen** copies it to `C:\Program Files\Dolumen`, adds a Start menu shortcut and registers it in *Settings > Apps > Installed apps*, with an uninstall entry. Windows asks for administrator approval once.
   - **Run without installing** keeps using the downloaded file as a portable app.
   - Tick *Don't ask me again* to stop the question.

You can install later from the tray menu with **Install Dolumen on this PC**. If you run a newer downloaded `Dolumen.exe` while an older copy is installed, Dolumen offers **Update the installed copy**.

To remove it, use *Settings > Apps > Installed apps* or the tray menu entry **Uninstall Dolumen**. Uninstalling removes the files, the Start menu shortcut, the *Start with Windows* entry and the settings in `HKCU\Software\Dolumen`.

### Command line

```text
Dolumen.exe --portable    run without the install offer
Dolumen.exe --schedule    open the schedule window at start
Dolumen.exe --install     install for all users (asks for elevation)
Dolumen.exe --uninstall   remove an installation
Dolumen.exe --quiet       together with --install or --uninstall: no questions asked
```

## Usage

Left click the sun in the tray to open the flyout. Click anywhere else or press <kbd>Esc</kbd> to close it.

| Action | How |
| --- | --- |
| Set brightness | Drag the slider |
| Change by 5% | Mouse wheel over the flyout |
| Change by 1% | <kbd>Left</kbd> / <kbd>Right</kbd> arrows |
| Change by 10% | <kbd>Page Up</kbd> / <kbd>Page Down</kbd> |
| Minimum / maximum | <kbd>Home</kbd> / <kbd>End</kbd> |
| Next / previous display | <kbd>Down</kbd> / <kbd>Up</kbd> or <kbd>Tab</kbd> |
| Close the flyout | <kbd>Esc</kbd> |
| All displays +10% / -10% | <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>Page Up</kbd> / <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>Page Down</kbd> (works anywhere) |

Right click the tray icon for the menu: *Set all displays to* 0, 25, 50, 75 or 100%, *Rescan displays*, *Follow the schedule*, *Edit schedule...*, *Start with Windows* (a per-user entry in the `Run` key), *Install Dolumen on this PC* or *Uninstall Dolumen*, *Check for updates on GitHub*, *About Dolumen* and *Exit*.

## Schedule

<p align="center">
  <img src="docs/images/schedule.png" alt="The schedule window: a 24-hour graph with night and day shading and a brightness curve through six points" width="620">
</p>

The switch at the bottom of the flyout turns the schedule on and off; *Edit schedule* opens the window above (also in the tray menu). The day runs from left to right, brightness from bottom to top, and the line marks the current time.

- **Drag a point** to change its time (in 5 minute steps) and its brightness. While you drag, your displays show that brightness, so you can see what 22:30 will look like.
- **Press on the line and drag** to add a point there (up to 24). **Click a point** without moving it to remove it; right-click works too (at least 2 stay). Double-click an empty spot to add a point right there.
- **Keyboard:** <kbd>Tab</kbd> selects a point, the arrow keys move it by 5 minutes or 1% (with <kbd>Shift</kbd>: an hour or 10%), <kbd>Delete</kbd> removes it. The mouse wheel over a point changes it by 5%.
- **Reset** brings back the starting curve. Every change is saved at once.

Between two points the brightness follows a straight line, minute by minute; after the last point of the day it heads for the first point of the next morning. All displays get the same value. If you change the brightness by hand (the flyout, the hotkeys or the menu), your change wins for 3 minutes; the flyout shows when the schedule takes over again.

## Troubleshooting and known limitations

- **No slider for my monitor, or it does nothing.** Turn on *DDC/CI* in the monitor's own on-screen menu (it is sometimes called "DDC/CI Communication" and may be off by default), then choose *Rescan displays* from the tray menu.
- **Adapters, docks and switches.** Some monitors, HDMI adapters, docks and KVM switches do not pass DDC/CI through. If a monitor works on a direct cable but not through a dock, the dock is the likely cause.
- **Each monitor has its own scale.** Monitors report their own range (for example 0 to 50). Dolumen maps it to 0 to 100%, so 50% on one monitor is not necessarily the same light as 50% on another.
- **Laptop panels.** The built-in panel path uses WMI and should work, but it has not been tested on real hardware yet. Reports are welcome, please use the bug report form and name the laptop model.
- **Windows only.** Dolumen is written for Windows 10 and 11. Other systems are not planned for now.

## Build from source

Requirements: Windows 10 or 11 and the free [Build Tools for Visual Studio](https://visualstudio.microsoft.com/downloads/) with the *Desktop development with C++* workload. Nothing else.

```bat
git clone https://github.com/dogukansahil/Dolumen.git
cd Dolumen
build.bat
```

The result is `build\Dolumen.exe`, linked with the static C runtime so it runs on a clean Windows installation. Other targets:

```text
build.bat release   optimized build (the default)
build.bat debug     debug build
build.bat test      build, then run build\test\test_core.exe
build.bat icon      redraw assets\dolumen.ico from tools\makeicon.c
build.bat cover     draw docs\images\cover.png with tools\mkcover.c
build.bat clean     remove the build folder
```

The tests cover the update-version helpers and the value mapping between a monitor's own scale and percent. See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for how the code is organized.

## Privacy

Dolumen has no telemetry and does not go online on its own. The only network access is the tray menu entry *Check for updates on GitHub*: one request to `api.github.com` for the latest release. Nothing is downloaded or run; if a newer version exists, Dolumen only offers to open the release page in your browser. Settings and the schedule are kept in `HKCU\Software\Dolumen` on your PC.

## Security

See [SECURITY.md](SECURITY.md) for how to report a vulnerability.

## Contributing

Bug reports, ideas and pull requests are welcome. Please read [CONTRIBUTING.md](CONTRIBUTING.md) first. The version history is in [CHANGELOG.md](CHANGELOG.md).

## License

Dolumen is free software, released under the [GNU General Public License version 3](LICENSE) (`GPL-3.0-only`).

Copyright (C) 2026 Dogukan Sahil and Dolumen contributors.
