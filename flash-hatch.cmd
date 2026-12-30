@echo off
setlocal
title Hatch installer - close this window to stop it
rem Where this file is, read once and before anything else: after a change of folder, cmd.exe works a file's own
rem folder out anew, against the new folder, when the file was started by a quoted path that is not a full one.
set "HERE=%~dp0"
cd /d "%HERE%"
rem Started from inside the ZIP (Windows then copies only this file to a temporary folder): nothing else is here.
if not exist "%HERE%flasher\server.py" (
  echo This was started from inside the ZIP. Unpack it first: right-click the ZIP, Extract All, Extract.
  echo Then open the unpacked folder and double-click flash-hatch.cmd there.
  pause
  exit /b 1
)

rem The installer download carries its own Python (python\python.exe). A copy of the repository has none: the
rem first run then makes a Python environment with the Python on this PC.
set "PY=%HERE%python\python.exe"
if not exist "%HERE%python\python.exe" set "PY=%HERE%.venv-flasher\Scripts\python.exe"
if not exist "%PY%" (
  echo Setting up Python for the installer, first run only...
  py -3 -m venv "%HERE%.venv-flasher" 2>nul || python -m venv "%HERE%.venv-flasher"
  if not exist "%HERE%.venv-flasher\Scripts\python.exe" (
    echo Python was not found. Download hatch-installer-windows.zip from the project's releases page instead:
    echo it needs no Python. Or install Python 3.12 or newer from python.org and run this again.
    pause
    exit /b 1
  )
  "%HERE%.venv-flasher\Scripts\python.exe" -m pip install -q --disable-pip-version-check -r "%HERE%flasher\requirements.txt"
  if errorlevel 1 (
    echo The Bluetooth library could not be installed. Check the internet connection and run this again.
    rmdir /s /q "%HERE%.venv-flasher"
    pause
    exit /b 1
  )
)

rem The installer finds this PC's address, fetches the firmware and opens its page by itself. To fetch from
rem another address of this PC (the Mobile Hotspot's, say) give it here: flash-hatch.cmd 192.168.137.1
rem Anything that starts with a dash goes to the installer as it is.
set "FIRST=%~1"
set "ARGS=%*"
rem A substring of a variable is worked out while the line is read, not when it runs: with FIRST unset
rem (a plain double-click, no address given) "%FIRST:~0,1%" eats across the line and cmd answers
rem "The syntax of the command is incorrect". Reach the substring test only once FIRST is known set.
if not defined FIRST goto :have-args
if "%FIRST:~0,1%"=="-" goto :have-args
set "ARGS=--advertise %*"
:have-args
echo Closing this window stops the installer.
echo.
"%PY%" -u "%HERE%flasher\server.py" %ARGS%
set "CODE=%ERRORLEVEL%"
echo.
echo The installer stopped.
rem A run that is watched by nobody (the bundle's own check) ends here.
if /i "%HATCH_INSTALLER_NO_PAUSE%"=="1" exit /b %CODE%
pause
exit /b %CODE%
