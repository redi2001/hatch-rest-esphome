@echo off
setlocal
title Hatch flasher - close this window to stop it
cd /d "%~dp0"
rem Started from inside the ZIP (Windows then copies only this file to a temporary folder): nothing else is here.
if not exist "%~dp0flasher\server.py" (
  echo This was started from inside the ZIP. Unpack it first: right-click the ZIP, Extract All, Extract.
  echo Then open the unpacked folder and double-click flash-hatch.cmd there.
  pause
  exit /b 1
)

rem The address the Hatch fetches the image from: this PC's address on the network the Hatch is on. Found by itself
rem (the network with the internet gateway); give it as the first argument to choose another, e.g. the Mobile
rem Hotspot's: flash-hatch.cmd 192.168.137.1
set "ADV=%~1"
if not defined ADV (
  for /f "usebackq delims=" %%A in (`powershell -NoProfile -Command "$c = @(Get-NetIPConfiguration).Where({ $_.IPv4DefaultGateway -and $_.NetAdapter.Status -eq 'Up' }); if ($c.Count) { $c[0].IPv4Address[0].IPAddress }"`) do set "ADV=%%A"
)
if not defined ADV (
  echo This PC's address on your Wi-Fi was not found. Run ipconfig, take the "IPv4 Address" of your Wi-Fi or
  echo Ethernet adapter, and give it here, for example: %~nx0 192.168.1.20
  pause
  exit /b 1
)
echo This PC's address: %ADV%  ^(if that is not your Wi-Fi's, close this and run: %~nx0 ^<your address^>^)

rem First run: make the Python environment the flasher needs.
if not exist "%~dp0.venv-flasher\Scripts\python.exe" (
  echo Setting up Python for the flasher ^(first run only^)...
  py -3 -m venv "%~dp0.venv-flasher" || python -m venv "%~dp0.venv-flasher"
  if not exist "%~dp0.venv-flasher\Scripts\python.exe" (
    echo Python was not found. Install Python 3.12 or newer from python.org and run this again.
    pause
    exit /b 1
  )
  "%~dp0.venv-flasher\Scripts\python.exe" -m pip install -q --disable-pip-version-check -r "%~dp0flasher\requirements.txt"
)

rem The firmware: the newest hatch-release-*.ota.bin in release\, or the published one, fetched now.
if not exist "%~dp0release" mkdir "%~dp0release"
set "IMG="
for /f "usebackq delims=" %%F in (`powershell -NoProfile -Command "$f = Get-ChildItem -LiteralPath '%~dp0release' -Filter 'hatch-release-*.ota.bin' | Sort-Object LastWriteTime -Descending | Select-Object -First 1; if ($f) { $f.FullName }"`) do set "IMG=%%F"
if not defined IMG (
  echo Fetching the firmware...
  curl -fsSL -o "%~dp0release\hatch-rest.ota.bin" https://raw.githubusercontent.com/redi2001/hatch-rest-esphome/firmware/hatch-rest.ota.bin
  if exist "%~dp0release\hatch-rest.ota.bin" set "IMG=%~dp0release\hatch-rest.ota.bin"
)
if not defined IMG (
  echo The firmware could not be fetched. Check the internet connection and run this again.
  pause
  exit /b 1
)

echo Image: %IMG%
echo Hatch fetches it from: %ADV%:8000
echo.
echo 1. Put the Hatch in pairing mode, then pick it on the page that opens (Scan, then select it).
echo 2. The page reads its model and firmware and picks the install route. Older than 7.1.503: update it in Hatch's app first.
echo.
echo Closing this window stops the flasher.
echo.

rem Open the page once the dashboard answers (gives up after 60 s).
start "" /b powershell -NoProfile -WindowStyle Hidden -Command "for ($i = 0; $i -lt 60; $i++) { try { Invoke-RestMethod -Uri 'http://127.0.0.1:8000/api/status' -TimeoutSec 2 | Out-Null; Start-Process 'http://127.0.0.1:8000/'; break } catch { Start-Sleep 1 } }"

rem The release image is set up on its own Wi-Fi network afterwards: no Wi-Fi is sent from here.
"%~dp0.venv-flasher\Scripts\python.exe" -u "%~dp0flasher\server.py" --advertise %ADV% --esphome "%IMG%"
echo.
echo The flasher stopped.
pause
