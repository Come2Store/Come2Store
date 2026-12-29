#!/bin/bash
# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
# Builds the PS4 apps and puts them where the server sees them.
#   tools/build.sh            both apps
#   tools/build.sh store      only Come2Store       (also: watch)
#   tools/build.sh background        Come2Rescue and Come2Listen, then Come2Store, because it carries them inside
#   SERVER=http://192.168.0.5:8787 tools/build.sh    another address of the computer
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
where=${COME2STORE_TOOLS:-$HOME/.local/share/come2store}
package=$repo/tools/local/tools-ps4.tar.xz
what=${1:-all}
case $what in all|store|watch|background) ;; *) sed -n '2,6p' "$0"; exit 1 ;; esac

missing=()
for p in clang ld.lld-15 llvm-objcopy make python3 readelf xz; do command -v "$p" >/dev/null || missing+=("$p"); done
if [ ${#missing[@]} -gt 0 ]; then
    echo "Missing: ${missing[*]}. Install once (Ubuntu 24.04):"
    echo "  sudo apt update && sudo apt install -y clang lld-15 llvm make python3 binutils xz-utils"
    exit 1
fi

export OO_PS4_TOOLCHAIN=$where/tools-ps4/PS4Toolchain DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1
if [ ! -x "$OO_PS4_TOOLCHAIN/bin/linux/create-fself" ]; then
    [ -f "$package" ] || { echo "$package is missing. Where to get it: docs/3-building.md"; exit 1; }
    echo "Unpacking the tools to $where (only the first time)..."
    mkdir -p "$where/tools-ps4" && tar xJf "$package" -C "$where/tools-ps4" --strip-components=1
fi

# We build on a copy inside Linux: it is faster and leaves no rubbish in the repository.
work=$where/build
mkdir -p "$work/server" "$work/apps"
if [ "$(cat "$work/address" 2>/dev/null)" != "${SERVER:-}" ]; then rm -rf "$work"/apps/*/build-ps4; fi
echo "${SERVER:-}" >"$work/address"
find "$work/apps" -mindepth 2 -maxdepth 2 ! -name build-ps4 -exec rm -rf {} +
cp -rp "$repo/apps" "$work/"
cp -p "$repo"/server/*.bin "$repo/server/start.json" "$work/server/"
cd "$work/apps"

build() { # folder, output file
    make -C "$1" ${SERVER:+SERVER="$SERVER"} >"$work/$1.log" 2>&1 || { tail -25 "$work/$1.log"; echo "ERROR while building: $1 (full log: $work/$1.log)"; exit 1; }
    local pkg; pkg=$(ls "$1"/*.pkg)
    if "$OO_PS4_TOOLCHAIN/bin/linux/PkgTool.Core" pkg_validate "$pkg" | grep -qv '\[OK\]'; then echo "ERROR: package $1 did not pass validation"; exit 1; fi
    mkdir -p "$(dirname "$2")" && cp "$pkg" "$2.new" && mv -f "$2.new" "$2"
    echo "Done: ${2#"$repo"/}  ($(sed -n 's/^VERSION *:= *//p' "$1/Makefile"))"
}
if [ "$what" = background ]; then
    for n in rescue listen; do sh $n/build.sh && cp "$work/server/$n.bin" "$repo/server/$n.bin" && echo "Done: server/$n.bin"; done
fi
[ "$what" = watch ] || build store "$repo/data/Come2Store.pkg"
[ "$what" = store ] || [ "$what" = background ] || build watch "$repo/data/pkg/Media/Come2Watch.pkg"
