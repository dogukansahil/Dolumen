@echo off
rem Dolumen build script for Windows (MSVC).
rem Usage: build.bat [release ^| debug ^| test ^| icon ^| cover ^| clean]
rem   release  build\Dolumen.exe (default; hardened with /GS and Control Flow Guard)
rem   debug    build\Dolumen.exe with debug information
rem   test     release build, then the unit tests in build\test\
rem   icon     redraw assets\dolumen.ico with tools\makeicon.c, then build
rem   cover    draw docs\images\cover.png with tools\mkcover.c
rem   clean    delete build\
rem Requires Visual Studio 2019+ or the free "Build Tools for Visual Studio"
rem with the "Desktop development with C++" workload. No other dependencies.
rem Output: build\Dolumen.exe (static C runtime, nothing else to install)

setlocal EnableExtensions
cd /d "%~dp0"

set "MODE=%~1"
if "%MODE%"=="" set "MODE=release"

if /i "%MODE%"=="clean" (
    if exist build rmdir /s /q build
    echo Cleaned.
    exit /b 0
)

rem --- Locate the compiler -------------------------------------------------
where cl >nul 2>nul
if not errorlevel 1 goto have_cl

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_vs
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR goto no_vs
call "%VSDIR%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul
if errorlevel 1 goto no_vs
where cl >nul 2>nul
if errorlevel 1 goto no_vs

:have_cl
if not exist build\obj mkdir build\obj

set "COMMON=/nologo /std:c11 /utf-8 /W4 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 /D_CRT_SECURE_NO_WARNINGS"
rem Only libraries of Windows itself and the Windows SDK.
set "LIBS=user32.lib gdi32.lib shell32.lib advapi32.lib comctl32.lib dxva2.lib dwmapi.lib shcore.lib ole32.lib oleaut32.lib wbemuuid.lib winhttp.lib"
set "SRCS=src\app.c src\schedwin.c src\displays.c src\draw.c src\icon.c src\install.c src\schedule.c src\settings.c src\update.c"
rem What the unit tests link against: everything but the entry point.
set "SHARED=src\displays.c src\draw.c src\icon.c src\install.c src\schedule.c src\settings.c src\update.c"

rem --- Cover image (tools\mkcover.c) -----------------------------------------
if /i not "%MODE%"=="cover" goto not_cover
if not exist docs\images mkdir docs\images
echo [cover] Building tools\mkcover.c...
cl %COMMON% /O2 /MT tools\mkcover.c src\icon.c /Fobuild\obj\ /Febuild\mkcover.exe /link user32.lib gdi32.lib gdiplus.lib || goto failed
build\mkcover.exe docs\images\cover.png || goto failed
echo.
echo Done: %CD%\docs\images\cover.png
exit /b 0
:not_cover

rem --- The target must not be in use -----------------------------------------
if exist build\Dolumen.exe (
    2>nul (>>"build\Dolumen.exe" (call )) || (
        echo [ERROR] build\Dolumen.exe is running. Right-click its tray icon, choose Exit, then build again.
        exit /b 1
    )
)

set "CFLAGS=%COMMON% /O2 /GL /MT /GS /guard:cf /DNDEBUG"
set "LFLAGS=/LTCG /OPT:REF /OPT:ICF /GUARD:CF"
if /i "%MODE%"=="debug" (
    set "CFLAGS=%COMMON% /Od /Zi /MTd"
    set "LFLAGS=/DEBUG"
)

rem --- Icon (drawn by tools\makeicon.c) -------------------------------------
if /i "%MODE%"=="icon" if exist assets\dolumen.ico del /q assets\dolumen.ico
if exist assets\dolumen.ico (
    echo [1/3] Icon present: assets\dolumen.ico
    goto resources
)
echo [1/3] Drawing the icon...
if not exist assets mkdir assets
cl %COMMON% /O2 /MT tools\makeicon.c src\icon.c /Fobuild\obj\ /Febuild\makeicon.exe /link user32.lib gdi32.lib || goto failed
build\makeicon.exe assets\dolumen.ico || goto failed

:resources
echo [2/3] Resources...
rc /nologo /fo build\obj\dolumen.res src\dolumen.rc || goto failed

echo [3/3] Dolumen.exe...
cl %CFLAGS% %SRCS% ^
   build\obj\dolumen.res /Fobuild\obj\ /Fdbuild\obj\ /Febuild\Dolumen.exe ^
   /link %LFLAGS% /SUBSYSTEM:WINDOWS /MANIFEST:NO %LIBS% || goto failed

if /i not "%MODE%"=="test" goto done
echo [test] Unit tests...
if not exist build\test mkdir build\test
cl %COMMON% /Od /Zi /MTd tests\test_core.c %SHARED% ^
   build\obj\dolumen.res /Fobuild\test\ /Fdbuild\test\ /Febuild\test\test_core.exe ^
   /link /SUBSYSTEM:CONSOLE /MANIFEST:NO %LIBS% || goto failed
build\test\test_core.exe || goto failed

:done
echo.
echo Done: %CD%\build\Dolumen.exe
exit /b 0

:no_vs
echo [ERROR] MSVC was not found. Install Visual Studio or "Build Tools for Visual Studio"
echo         with the "Desktop development with C++" workload, or run this script
echo         from a "Developer Command Prompt".
exit /b 1

:failed
echo.
echo [ERROR] Build failed.
exit /b 1
