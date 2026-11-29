@echo off
rem Starts the game on Windows: double-click it (or run it from any folder), with the disc image the setup was
rem given (assets\iso-path.txt), or the one dropped on it. It is started from the repository's root.
rem Before that, it checks that the setup is up to date (tools\setup.py --check: a new version downloaded over this
rem one, or a setup that did not finish) and offers to run it again; never set up, the setup runs first.
setlocal
cd /d "%~dp0"
if not exist "build\rac2-native.exe" goto setup
if not exist "assets\iso-path.txt" goto setup
set "PY=%~dp0.toolchain\msys64\clang64\bin\python.exe"
set "DUE=%TEMP%\rac2-native-setup-check.txt"
rem (without the setup's own Python, e.g. set up from an MSYS2 shell, the game just starts)
if exist "%PY%" (
    "%PY%" tools\setup.py --check > "%DUE%" 2>nul
    if errorlevel 10 if not errorlevel 11 goto ask
)
goto play

:ask
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\windows\ask_setup.ps1" "%DUE%"
set "CHOICE=%errorlevel%"
del "%DUE%" >nul 2>nul
rem (blocks read whole before they run: the setup may update this file meanwhile)
if "%CHOICE%"=="0" (
    call "%~dp0setup.cmd"
    exit /b
)
if "%CHOICE%"=="2" exit /b 0

:play
if not "%~1"=="" (
    "build\rac2-native.exe" %*
    exit /b %errorlevel%
)
rem (the setup writes the path in UTF-8: read in that code page, a name like José stays one)
chcp 65001 >nul
set /p ISO=<"assets\iso-path.txt"
"build\rac2-native.exe" "%ISO%"
exit /b %errorlevel%

:setup
(
    call "%~dp0setup.cmd"
    exit /b
)
