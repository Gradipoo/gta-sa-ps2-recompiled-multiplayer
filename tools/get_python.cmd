@echo off
rem Puts Python into python\ in the source folder (this script's parent) when it is not there: python.org's own Windows
rem build of CPython, from the "python" package the Python Software Foundation publishes on nuget.org (no installer,
rem nothing outside this folder, nothing for the player to click). Pinned by version and SHA-256: the same package as
rem tools/bundle_python.py (VERSION, SHA256), which a release zip carries already. start-windows.bat and
rem recomplauncher.cmd call it when no python\ and no Python 3.8+ is on this computer. Exit 0: python\python.exe is there.
setlocal
set "PYVER=3.13.17"
set "PYSHA=dce409744b088f94c6e37ba41f8100c384c27e029e843237364c602d30d475e5"
set "DEST=%~dp0..\python"
if exist "%DEST%\python.exe" exit /b 0
echo Python is not on this computer: downloading Python %PYVER% (about 15 MB, python.org's build from nuget.org) into python\ here.
rem a cmd started from PowerShell 7 hands down its module path, where Windows PowerShell 5.1 finds no Get-FileHash or
rem Expand-Archive: cleared, 5.1 uses its own
set "PSModulePath="
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$ErrorActionPreference = 'Stop'; $ProgressPreference = 'SilentlyContinue';" ^
  "[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12;" ^
  "$dest = [IO.Path]::GetFullPath($env:DEST); $tmp = $dest + '.download'; $zip = $tmp + '.zip';" ^
  "if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp };" ^
  "Invoke-WebRequest -UseBasicParsing -Uri ('https://api.nuget.org/v3-flatcontainer/python/' + $env:PYVER + '/python.' + $env:PYVER + '.nupkg') -OutFile $zip;" ^
  "if ((Get-FileHash -Algorithm SHA256 $zip).Hash -ne $env:PYSHA) { Remove-Item $zip; throw 'the download does not match its SHA-256' };" ^
  "Expand-Archive -Path $zip -DestinationPath $tmp; Remove-Item $zip;" ^
  "Move-Item (Join-Path $tmp 'tools') $dest; Remove-Item -Recurse -Force $tmp"
if errorlevel 1 goto failed
if not exist "%DEST%\python.exe" goto failed
"%DEST%\python.exe" -I -c "import sys; print('Python', sys.version.split()[0], 'is ready in python\\')"
exit /b 0
:failed
echo Python could not be downloaded (the lines above say why). Check the internet connection and run this again, or install Python 3.8+ from
echo https://www.python.org/downloads/ with "Add python.exe to PATH" ticked.
exit /b 1
