@echo off
rem Builds the launcher from this clone (seconds when nothing changed) and starts it.
rem   start-windows.bat           build the launcher, start it
rem   start-windows.bat pull      git pull first (fast-forward only; a git clone only), then build and start
rem The launcher then builds the game from your own disc; nothing from the game is in this folder.
rem Nothing needs installing: Python is the one in python\ (a release zip carries it; otherwise tools\get_python.cmd
rem downloads python.org's build into python\ once, unless this computer has Python 3.8+ already), and the build
rem downloads the compiler, CMake, Ninja and the libraries into this folder. No git (only for "pull" in a git clone).
setlocal
if /i "%~1"=="--help" goto help
if /i "%~1"=="-h" goto help
if /i "%~1"=="/?" goto help
rem A double-clicked window closes the moment this script ends, taking any message with it. So the work runs in a child
rem cmd (/d: without the computer's AutoRun commands) and this window stays open whenever it ends in an error, even one
rem cmd itself stops on. Only a started launcher closes it.
if defined SA_START_CHILD goto main
set "SA_START_CHILD=1"
cmd /d /c call "%~f0" %*
set "RC=%errorlevel%"
if "%RC%"=="0" exit /b 0
echo.
echo Setup stopped (exit code %RC%). The lines above say why.
echo If you report it, include a screenshot or a copy of this window: github.com/Gradipoo/gta-sa-ps2-recompiled-multiplayer/issues
pause
exit /b %RC%

:main
cd /d "%~dp0" || exit /b 1

rem Python: the one in python\, else this computer's Python 3.8+, else python.org's build downloaded into python\
set "PY="
if exist "%~dp0python\python.exe" set "PY=%~dp0python\python.exe"
if not defined PY python -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul && set "PY=python"
if not defined PY (
  call "%~dp0tools\get_python.cmd" || exit /b 1
  set "PY=%~dp0python\python.exe"
)

set "HERE=%~dp0"
if not "%HERE:~100,1%"=="" echo [!] This folder's path is long: move the clone to something like C:\sa (Windows stops at 260 characters when it builds).
if /i "%~1"=="pull" (
  if not exist "%~dp0.git" (echo This folder is not a git clone, so there is nothing to pull: update it from the launcher ^(Settings ^> Updates^). & exit /b 1)
  git pull --ff-only || (echo git pull failed: fix that first. & exit /b 1)
)
rem a person starting the game never waits in the dev build queue (tools/slots.py)
set SA_NO_SLOT=1
echo --- checking this computer (nothing is changed) ---
"%PY%" tools\doctor.py
echo --- building the launcher ---
"%PY%" tools\build.py --launcher || (echo The launcher did not build: see the output above and build\build_launcher.log. & exit /b 1)
if not exist "%~dp0GTASALauncher.exe" (echo The launcher was built but GTASALauncher.exe is not in this folder. & exit /b 1)
start "" "%~dp0GTASALauncher.exe"
exit /b 0
:help
echo Usage: start-windows.bat [pull]
echo Checks this computer, builds the launcher from this clone and starts it.
echo   pull   git pull first (fast-forward only; a git clone only)
exit /b 0
