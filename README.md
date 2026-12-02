# LCDStats

A "Stats" applet for the 320x240 colour LCD on SpacePilot Pro / G19 (Logitech GamePanel LCD Manager).
It is a single self-contained `LCDStats.exe` written in C++: nothing else to install apart from Logitech LCD
Manager. Statistics come straight from Windows and are refreshed every second.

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
`%APPDATA%\Stats\config.json`; the applet reloads it automatically. Temperature is NVIDIA only (read through
`nvml.dll`, which is installed with the NVIDIA driver); the memory chart for an integrated GPU counts shared
system memory.

## Install
Unzip a release and run `Install.cmd` as administrator, or copy `LCDStats.exe` (as admin) into
`C:\Program Files\Logitech\GamePanel Software\LCD Manager\Applets\`. LCD Manager lists it as "Stats" and starts
it at login.

LCD Manager records the path of the exe that first registered the applet. If it lists the wrong one, stop the
applet, right-click it in LCD Manager > Remove, then start the copy in the Applets folder.

Log: `%LOCALAPPDATA%\Stats\stats.log` (`LCDStats.exe --debug` also logs buttons).

## Build
Needs Visual Studio Build Tools, and LCD Manager installed (the build unpacks the LCD SDK that ships with it
into `cpp\sdk\`). The source is in `cpp\`.

1. `cpp\build.cmd` – builds `cpp\LCDStats.exe`.
2. `powershell -ExecutionPolicy Bypass -File cpp\package.ps1` – builds the release `cpp\dist\LCDStats-v<ver>.zip`.

The version number is set in `cpp\version.h`.

Preview a screen without an LCD: `LCDStats.exe --preview C:\path\out.png [0-4|settings|picker] [chart]`.

| File in `cpp\` | Contents |
|---|---|
| `main.cpp` | LCD SDK connection, main loop, command line |
| `ui.cpp` | Screens, buttons and drawing (GDI+) |
| `stats.cpp` | CPU, memory, network, disk and GPU statistics |
| `settings.cpp` | Settings file and Configure dialog |
| `app.rc` | Icon, dialog and version information |

## Linux (x86_64 and arm64)
The Linux version is in `linux/`. It is one statically linked program, `lcdstats`, shown through the LCD Manager
of [3DxLinux](https://github.com/Bassquake/3DxLinux) (`3dxlinux-lcdmgr`), which must be installed and running.
It has the same pages and settings as the Windows version.

### Install
Unpack the archive for your machine and run the installer as your normal user (no root):

```sh
tar -xzf lcdstats-1.0-linux-x86_64.tar.gz     # or ...-arm64.tar.gz
lcdstats-1.0-linux-x86_64/install.sh          # --remove to uninstall
```

It copies `lcdstats` to `~/.local/bin/` and starts it; the LCD Manager then lists it as "Stats" and starts it
automatically.

### Configure
Use Menu > GPU chart on the LCD, **Configure...** in the LCD Manager or `lcdstats --configure` (both need
`kdialog` or `zenity`), or `lcdstats --set-chart 3d|copy|video|encode|decode|mem|temp`.
Settings: `~/.config/lcdstats/config.json`. Log: `~/.local/state/lcdstats/stats.log`.

### Differences from Windows
- CPU temperature is shown when the kernel provides a sensor.
- Disks are listed by mount point (the first five).
- What a GPU can report depends on its driver; anything missing shows as "n/a" or "Not available".

| GPU | Source | Notes |
|---|---|---|
| NVIDIA | `nvidia-smi` (proprietary driver) | load, memory, temperature, encode, decode; no copy chart |
| AMD | `amdgpu` sysfs and DRM fdinfo | load, memory, temperature; per-engine charts need kernel 5.19+ |
| Intel | DRM fdinfo (kernel 5.19+) | counts your own user's programs; no temperature; video encode is included in decode |
| arm64 boards (V3D, Panfrost, ...) | DRM fdinfo | only what the driver reports |

### Build
Needs `g++` and `make`; to build arm64 on an x86_64 machine also `g++-aarch64-linux-gnu`.

```sh
cd linux
make                  # build/<this machine's arch>/lcdstats
make ARCH=arm64       # build/arm64/lcdstats
make dist             # release archives for both in dist/
```

Preview a screen without an LCD: `lcdstats --preview out.png [0-4|settings|picker] [chart]`.

`linux/lcdapi/` is a copy of the LCD client library from 3DxLinux. `linux/font_data.h` holds pre-rendered glyphs
of the DejaVu fonts (see `linux/FONT-LICENSE.txt`).
