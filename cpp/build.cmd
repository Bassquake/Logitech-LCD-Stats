@echo off
rem Builds a self-contained LCDStats.exe (x64, static C runtime) with the LCD SDK that ships with LCD Manager.
rem Needs Visual Studio Build Tools.
setlocal
set "HERE=%~dp0"
set "SDKZIP=C:\Program Files\Logitech\GamePanel Software\LCD Manager\SDK\LCDSDK_3.06.109.zip"
set "SDK=%HERE%sdk\LCDSDK"

if not exist "%SDK%\Src\lglcd.h" (
    powershell -NoProfile -Command "Expand-Archive -Force '%SDKZIP%' '%HERE%sdk'" || exit /b 1
)

set "INSTALLER=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
set "PATH=%PATH%;%INSTALLER%"
for /f "usebackq delims=" %%i in (`vswhere.exe -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul || exit /b 1

pushd "%HERE%"
if not exist obj mkdir obj
rc /nologo /fo obj\app.res app.rc || (popd & exit /b 1)
cl /nologo /std:c++17 /O2 /W3 /EHsc /MT /utf-8 /DUNICODE /D_UNICODE /I"%SDK%\Src" /Foobj\ ^
   main.cpp stats.cpp ui.cpp settings.cpp obj\app.res /Fe:LCDStats.exe ^
   /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED ^
   "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'" ^
   "%SDK%\Lib\x64\lglcd.lib" user32.lib gdi32.lib advapi32.lib shell32.lib ole32.lib gdiplus.lib iphlpapi.lib pdh.lib dxgi.lib || (popd & exit /b 1)
popd
echo Built %HERE%LCDStats.exe
