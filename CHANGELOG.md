# Changelog

All notable changes to Dolumen are documented in this file. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## Versioning

Dolumen uses [Semantic Versioning](https://semver.org/) in the form `MAJOR.MINOR.PATCH`:

- **PATCH** (`1.0.0` to `1.0.1`): bug fixes only, no new behaviour.
- **MINOR** (`1.0.1` to `1.1.0`): new features that keep existing settings and shortcuts working.
- **MAJOR** (`1.4.2` to `2.0.0`): changes that break something users rely on.

Every change that reaches `main` is listed under *Unreleased* first. A release moves those entries under a new version heading, bumps the number in `src/version.h` (and the manifest in `src/dolumen.manifest` and the version in `docs/images/badge-release.svg`, the release badge of the README), and is tagged `vMAJOR.MINOR.PATCH`; the CI then publishes `Dolumen.exe` and its SHA-256 checksum for that tag, with this file's section for that version as the release notes.

## [Unreleased]

### Changed

- README: the size of `Dolumen.exe` and the memory it uses in the tray, measured.

## [1.0.0] - 2026-12-06

First release.

### Added

- Tray icon: a sun drawn in code that follows the light or dark taskbar.
- Windows 11 style flyout with one slider per display, named with the monitor's real name and showing the percentage. It follows the light or dark app theme and the Windows accent color, has rounded corners and is per-monitor DPI aware.
- Mouse and keyboard control: drag, mouse wheel (5% steps), arrow keys (1%), Page Up and Page Down (10%), Home and End, Up, Down and Tab to move between displays, Esc to close.
- External monitors through DDC/CI (VCP code 0x10) with `dxva2.dll`, and built-in laptop panels through WMI (`WmiMonitorBrightness`). The WMI path has not been tested on real hardware yet.
- A worker thread for all hardware access; while you drag, only the newest value is sent, so the monitor never queues up commands.
- Global hotkeys `Ctrl+Alt+Page Up` and `Ctrl+Alt+Page Down`: all displays +10% and -10%, showing the flyout briefly without taking focus.
- Brightness schedule: a 24-hour curve that all displays follow, changing gently minute by minute. The schedule window shows night and day, the current time and the curve; drag a point to change it (the displays preview that brightness while you drag), press on the line and drag to add one (up to 24), click a point (or right-click, or Delete) to remove it, arrow keys and the mouse wheel for fine steps, Reset for the starting curve. A switch and an *Edit schedule* link at the bottom of the flyout, *Follow the schedule* and *Edit schedule...* in the tray menu, `--schedule` on the command line. A change by hand wins for 3 minutes, then the schedule takes over again.
- Right-click menu: set all displays to 0, 25, 50, 75 or 100%, rescan displays, follow or edit the schedule, start with Windows, install or uninstall Dolumen, check for updates on GitHub, about, exit.
- Automatic rescan after display changes and after resume from sleep.
- Single instance: starting Dolumen again opens the flyout of the running copy.
- Self-installer: on the first run outside Program Files it offers *Install Dolumen* or *Run without installing* (with *Don't ask me again*). Install copies it to `C:\Program Files\Dolumen`, adds a Start menu shortcut and registers it in *Installed apps*, with uninstall. A newer downloaded copy offers *Update the installed copy*. Command line switches `--portable`, `--install`, `--uninstall` and `--quiet`.
- Manual update check against the latest GitHub release; nothing is downloaded or run.
- Unit tests for the update-version helpers, the value mapping and the schedule (`build.bat test`).

[Unreleased]: https://github.com/dogukansahil/Dolumen/compare/v1.0.0...HEAD
[1.0.0]: https://github.com/dogukansahil/Dolumen/releases/tag/v1.0.0
