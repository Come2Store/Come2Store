#!/bin/bash
# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
# Runs a PS4 app in a window on the computer (Linux, or WSL in Windows 11). The server must be running.
#   tools/preview.sh store|watch [server address]
# Keys: arrows, Enter = X, Esc = circle; full list: apps/store/src/platform_sdl.c
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
what=${1:-store}
where=${COME2STORE_TOOLS:-$HOME/.local/share/come2store}/preview
command -v sdl2-config >/dev/null && pkg-config --exists libavformat || {
    echo "Install once: sudo apt install -y build-essential pkg-config libsdl2-dev libcurl4-openssl-dev libsqlite3-dev libgl-dev libavformat-dev libavcodec-dev libswscale-dev libswresample-dev"; exit 1; }
mkdir -p "$where/server" "$where/data"
cp -ru "$repo/apps" "$where/"; cp -u "$repo"/server/*.bin "$repo/server/start.json" "$where/server/"
cd "$where/apps/$what" && make -f Makefile.desktop
# in WSL the Windows computer has the same address the server window shows
STORE_DATA=$where/data STORE_CDN=${2:-http://127.0.0.1:8787} exec ${COME2STORE_WINDOW:-} ./build-desktop/"$what"
