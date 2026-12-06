# Security policy

Dolumen runs in your user session and talks to your displays, so unsafe handling of anything it reads or runs is treated as a security issue.

## What Dolumen does to stay safe

- It does not go online on its own. The only network access is the manual *Check for updates on GitHub* command: one HTTPS request to `api.github.com` for the latest release. It downloads and runs nothing; a newer version only offers to open the release page.
- It has no telemetry and sends no data about you or your displays.
- It needs administrator approval only for installing, updating or uninstalling the copy in Program Files. Normal use runs without elevation.
- Its settings live under `HKCU\Software\Dolumen` and the optional *Start with Windows* entry in the current user's `Run` key; uninstalling removes both.
- It uses only Windows itself and the C standard library, so there is no third-party code to keep patched.

## Reporting a vulnerability

Please do not open a public issue. Use GitHub's private vulnerability reporting on this repository (*Security > Report a vulnerability*) and describe how to reproduce the problem. You can expect a first answer within a week.
