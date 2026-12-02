# Builds dist\LCDStats-v<ver>.zip: the self-contained LCDStats.exe and an Install.cmd.
# Run build.cmd first.
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

$ver = (Select-String -Path "$here\version.h" -Pattern '#define VER_STR "([^"]+)"').Matches[0].Groups[1].Value
$out = Join-Path $here "dist\LCDStats-v$ver"
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force $out | Out-Null
Copy-Item "$here\LCDStats.exe" $out

@'
@echo off
rem Copies Stats into LCD Manager's Applets folder. Right-click > Run as administrator.
set "DEST=C:\Program Files\Logitech\GamePanel Software\LCD Manager\Applets"
taskkill /f /im LCDStats.exe >nul 2>&1
timeout /t 3 /nobreak >nul
copy /y "%~dp0LCDStats.exe" "%DEST%\" || goto :fail
echo Installed. Restart LCD Manager (or start "%DEST%\LCDStats.exe").
pause
exit /b 0
:fail
echo Copy failed - run this as administrator.
pause
exit /b 1
'@ | Set-Content -Encoding ascii (Join-Path $out 'Install.cmd')

$zip = "$out.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path $out -DestinationPath $zip
"{0:N0} KB zip -> {1}" -f ((Get-Item $zip).Length / 1KB), $zip
