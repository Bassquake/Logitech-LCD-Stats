#!/bin/sh
# Installs Stats for the current user (no root needed):
#   ./install.sh            copy to ~/.local/bin and start it
#   ./install.sh --remove   stop it and delete the program
# Starting it once registers it with 3dxlinux-lcdmgr, which then starts it automatically.
set -e
here=$(cd "$(dirname "$0")" && pwd)
bin="$HOME/.local/bin"

stop() {
    pkill -x -u "$(id -u)" lcdstats 2>/dev/null || true
    sleep 1
}

if [ "$1" = "--remove" ]; then
    stop
    rm -f "$bin/lcdstats"
    echo "Removed. If \"Stats\" is still listed in the LCD Manager, remove it on the Programs page."
    exit 0
fi

"$here/lcdstats" --version >/dev/null || { echo "This build does not run on this machine ($(uname -m))."; exit 1; }
stop
mkdir -p "$bin"
install -m 755 "$here/lcdstats" "$bin/lcdstats"
nohup "$bin/lcdstats" >/dev/null 2>&1 &
echo "Installed to $bin/lcdstats and started."
if ! pgrep -x -u "$(id -u)" 3dxlinux-lcdmgr >/dev/null 2>&1; then
    echo "The 3DxLinux LCD Manager is not running yet. Start it with:"
    echo "    systemctl --user enable --now 3dxlinux-lcdmgr"
    echo "Stats connects as soon as it is up."
fi
