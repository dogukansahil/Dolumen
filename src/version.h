/* Dolumen - display brightness control for Windows
 * Copyright (C) 2026 Dogukan Sahil and Dolumen contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Single source of truth for the version. The resource compiler includes this
 * file too, so keep it to plain #defines.
 *
 * On a release, also update the version attribute in src\dolumen.manifest by
 * hand (it cannot use these macros).
 */
#ifndef DOLUMEN_VERSION_H
#define DOLUMEN_VERSION_H

#define DOLUMEN_VERSION_MAJOR 1
#define DOLUMEN_VERSION_MINOR 0
#define DOLUMEN_VERSION_PATCH 0

#define DOLUMEN_VERSION_STR   "1.0.0"
#define DOLUMEN_VERSION_WSTR  L"1.0.0"
#define DOLUMEN_NAME_WSTR     L"Dolumen"
#define DOLUMEN_URL_STR       "https://github.com/dogukansahil/Dolumen"
#define DOLUMEN_URL_WSTR      L"https://github.com/dogukansahil/Dolumen"
#define DOLUMEN_PUBLISHER     "Dogukan Sahil and Dolumen contributors"
#define DOLUMEN_COPYRIGHT     "Copyright (C) 2026 Dogukan Sahil and Dolumen contributors"
#define DOLUMEN_COPYRIGHT_WSTR L"Copyright \x00A9 2026 Dogukan Sahil and Dolumen contributors"

/* GitHub API path of the latest release (used by "Check for updates"). */
#define DOLUMEN_API_HOST_WSTR    L"api.github.com"
#define DOLUMEN_API_LATEST_WSTR  L"/repos/dogukansahil/Dolumen/releases/latest"

#endif
