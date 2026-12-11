@echo off
rem ===========================================================================
rem  Build + upload for examples\esp8266-rc522-field-on
rem  (RC522 as a continuous 13.56 MHz field source)
rem
rem  Usage:  tools\flash.cmd COM4 [sketch-folder]
rem          (find the port with:  arduino-cli board list)
rem          sketch-folder defaults to esp8266-rc522-field-on;
rem          use esp8266-rc522-modes for the OLED multi-mode build.
rem          Not sure which COMx? Bluetooth virtual ports look just like a board:
rem            powershell -ExecutionPolicy Bypass -File tools\find_port.ps1 -Watch
rem
rem  Board : ESP-12E / ESP-12F module  ==  FQBN esp8266:esp8266:nodemcuv2
rem  Needs : arduino-cli on PATH, esp8266 core 3.1.2, library MFRC522 1.4.12
rem ===========================================================================
setlocal
set FQBN=esp8266:esp8266:nodemcuv2
rem 2nd arg = sketch folder name (default = esp8266-rc522-field-on)
if "%~2"=="" (set SKETCHNAME=esp8266-rc522-field-on) else (set SKETCHNAME=%~2)
set SKETCH=%~dp0..\examples\%SKETCHNAME%
set LOG=%TEMP%\arduino_upload.log
set PORT=%~1

rem Old shells may not have arduino-cli on PATH yet -> add the usual install dir.
where arduino-cli >nul 2>&1
if errorlevel 1 if exist "%USERPROFILE%\bin\arduino-cli\arduino-cli.exe" set "PATH=%USERPROFILE%\bin\arduino-cli;%PATH%"
where arduino-cli >nul 2>&1
if errorlevel 1 (
  echo [FAIL] arduino-cli not found on PATH.
  exit /b 1
)

if "%PORT%"=="" (
  echo Usage: %~nx0 COMx
  echo.
  echo   list ports first:  arduino-cli board list
  exit /b 1
)

echo [1/2] compile
arduino-cli compile --fqbn %FQBN% "%SKETCH%"
if errorlevel 1 goto :fail

echo.
echo [2/2] upload to %PORT%
arduino-cli upload -p %PORT% --fqbn %FQBN% "%SKETCH%" > "%LOG%" 2>&1
type "%LOG%"
findstr /i /c:"fatal" /c:"error" /c:"failed" /c:"cannot open" "%LOG%" >nul && goto :fail

echo.
echo OK. Then watch the serial port with:
if /i "%SKETCHNAME%"=="esp8266-rc522-modes" (
  echo     arduino-cli monitor -p %PORT% -c baudrate=115200
  echo Expect: RC522 banner, "EEPROM: fn=...", "MFRC522 version: 0x92", "carrier ON (CW)"
) else (
  echo     arduino-cli monitor -p %PORT% -c baudrate=9600
  echo Expect: "MFRC522 version: 0x92" and "Field ON (13.56 MHz CW)".
)
del "%LOG%" 2>nul
exit /b 0

:fail
echo.
echo [FAIL] See the message above. Usual causes:
echo   - wrong COM port  (arduino-cli board list)
echo   - board not in download mode  (bare module: tie GPIO0 to GND, then reset)
echo   - 3.3 V supply too weak  (needs ~300 mA peak)
exit /b 1
