# Contributing to Dolumen

Thanks for your interest in Dolumen! Bug reports, ideas and pull requests are all welcome.

## Before you start

- For anything larger than a small fix, please open an issue first so we can agree on the approach.
- Read [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). The most important rules are:
  - **No third-party code or libraries.** Only what Windows provides and the C standard library. Do not copy code from other projects, even small snippets, and do not add assets (icons, fonts, images) you did not create yourself.
  - **All hardware access stays on the worker thread** in `src/displays.c`. The user interface thread never waits for a monitor.
- The user interface is in English.

## Building and testing

Run `build.bat test`. It builds Dolumen and runs `build\test\test_core.exe`. Changes to the update-version helpers or the value mapping should come with a test case in `tests/test_core.c`. If you can, try your change with a real monitor and say which model and connection you used.

## Code style

- C11, 4 spaces, no tabs, braces on the same line except for function bodies.
- Keep functions small and names descriptive; comment *why*, not *what*.
- Every source file starts with the same license header as the existing ones (`SPDX-License-Identifier: GPL-3.0-only`).
- The build must stay warning-free (`/W4` on MSVC).

## Pull requests

- One topic per pull request, with a clear description of what changes for the user.
- Include screenshots for visual changes, in both the light and the dark theme.
- Update `CHANGELOG.md` under *Unreleased*.

## Versions and releases

Dolumen follows Semantic Versioning; the rules are at the top of [CHANGELOG.md](CHANGELOG.md). In short: fixes bump the patch number, new features the minor number, breaking changes the major number. To release:

1. Move the *Unreleased* entries in `CHANGELOG.md` under the new version and date.
2. Update the number in `src/version.h` (the single source of truth), the version in `src/dolumen.manifest` by hand, and the text in `docs/images/badge-release.svg`.
3. Commit, then tag `vX.Y.Z` and push the tag. The CI builds `Dolumen.exe` and attaches it, with its SHA-256 checksum, to the GitHub release.

The repository cover (`docs/images/cover.png`) is drawn by `tools/mkcover.c`; run `build.bat cover` after changing it. The icon `assets\dolumen.ico` is drawn by `tools/makeicon.c`; run `build.bat icon` after changing `src/icon.c`.

## License of contributions

By submitting a contribution you agree that it is your own original work and that it is licensed under the [GNU GPL version 3](LICENSE) (`GPL-3.0-only`), the same license as the rest of the project.
