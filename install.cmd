@echo off
rem Installs Pillow and writes %APPDATA%\Stats\Stats.ini, which tells Stats.exe
rem (wherever it is copied, e.g. LCD Manager's Applets folder) where Python and the script are.
setlocal
cd /d "%~dp0"
for /f "usebackq delims=" %%h in (`python -c "import sys; print(sys.base_prefix)"`) do set "PYHOME=%%h"
if not defined PYHOME (echo python not found on PATH & exit /b 1)
python -m pip install -U --target "%~dp0lib" pillow || exit /b 1
if not exist "%APPDATA%\Stats" mkdir "%APPDATA%\Stats"
(echo [python]& echo home=%PYHOME%& echo script=%~dp0stats.pyw)> "%APPDATA%\Stats\Stats.ini"
type "%APPDATA%\Stats\Stats.ini"
