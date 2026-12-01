# LCDStats

A "Stats" applet for the 320x240 colour LCD on SpacePilot Pro / G19 (Logitech GamePanel LCD Manager).
`LCDStats.exe` is a small launcher hosting Python and running `stats.pyw`;
`lglcd_bridge.dll` wraps the LCD SDK. Statistics are read with plain `ctypes` (no psutil), refreshed every second.

![Stats Overall!](https://github.com/Bassquake/Logitech-LCD-Stats/blob/main/assets/stats-01.jpg)

## Pages
Left/Right (or Up/Down, OK/Cancel) switch page:

1. **Stats** – CPU, RAM and GPU meters, network up/down rate, uptime.
2. **CPU** – load plus a 60 s history graph.
3. **GPU** – a 60 s chart per GPU (see Configure below).
4. **Network** – download (green) / upload (red) over the last 60 s.
5. **Disks** – used % and free space for each fixed drive.

## Configure
The GPU page chart can be changed in LCD Manager (select Stats, click **Configure...**, or run
`LCDStats.exe --configure`), or on the LCD with Menu > GPU chart. Choices: 3D, Copy, Video Encode + Decode
(two charts side by side), Video Encode, Video Decode, GPU Memory, Temperature. Saved to
`%APPDATA%\Stats\config.json`; the applet reloads it automatically. Temperature is NVIDIA only; the memory chart
for an integrated GPU counts shared system memory.

GPU temperature comes from `nvidia-smi` if present (NVIDIA only); otherwise the GPU row says none was found.

## Build / install
1. `install.cmd` – installs Pillow into `lib\`, writes `%APPDATA%\Stats\Stats.ini` (Python home + script path).
2. `bridge\build.cmd` – builds `lglcd_bridge.dll` and `LCDStats.exe` (needs Visual Studio Build Tools).
3. Copy `LCDStats.exe` (as admin) to `C:\Program Files\Logitech\GamePanel Software\LCD Manager\Applets\`.
   LCD Manager lists it as "Stats" and starts it at login.

Log: `%LOCALAPPDATA%\Stats\stats.log` (`LCDStats.exe --debug` logs buttons).
Preview without an LCD: `python stats.pyw --preview out.png 0` (page 0-3).

See LCDWeather's README for the note on the path LCD Manager records for an applet.

## Portable release

`bridge\build.cmd`, then `powershell -File package.ps1` builds `dist\LCDStats-v<ver>.zip`: the launcher plus a
`LCDStats\` folder holding the scripts, `lglcd_bridge.dll`, Pillow and a trimmed Python runtime. If
`LCDStats\python\` sits next to the exe, the launcher uses it and ignores `Stats.ini`, so nothing else
needs installing (only Logitech LCD Manager). On the target PC, unzip and run `Install.cmd` as administrator;
it copies the exe and folder into LCD Manager's Applets folder.
The version comes from `VERSION` in `settings.py`.
