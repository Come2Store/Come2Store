#!/data/data/com.termux/files/usr/bin/bash
# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
# The Come2Store server on an Android phone, in the Termux app.
#
#   curl -sL ADDRESS/phone.sh | bash
#
# Running it again installs a newer version, and games, movies and settings stay.
# When the script comes from your own server, server.py writes its address into SOURCE.
SOURCE="https://github.com/Come2Store/Come2Store/releases/latest/download/Come2Store.zip"

stop() { echo; echo "$1"; exit 1; }

# a folder visible in the Files app; when Android does not allow it, it stays hidden inside Termux
choose_folder() {
    if [ ! -e "$HOME/storage/shared" ]; then
        echo "Your phone will ask for access to files. Allow it to see the Come2Store folder in your Files app."
        termux-setup-storage || true
        for _ in $(seq 45); do [ -e "$HOME/storage/shared" ] && break; sleep 1; done
    fi
    data="$HOME/storage/shared/Come2Store"
    if mkdir -p "$data" 2>/dev/null && touch "$data/.probe" 2>/dev/null; then rm -f "$data/.probe"; data=$(realpath "$data"); return; fi
    data="$HOME/come2store-data"
    mkdir -p "$data"
    echo "No access to files. Your data will be in $data"
}

main() {
    case "${PREFIX:-}" in *com.termux*) ;; *) stop "This command only works in the Termux app on Android." ;; esac
    set -e
    if ! command -v python >/dev/null; then
        echo "Installing Python. This takes a few minutes."
        export DEBIAN_FRONTEND=noninteractive
        # without the "recommended" extras, because that is a compiler and over 500 MB
        pkg install -y --no-install-recommends python || { pkg upgrade -y -o Dpkg::Options::=--force-confnew && pkg install -y --no-install-recommends python; } ||
            stop "Python did not install. Check your internet and try again."
    fi
    choose_folder
    echo "Downloading Come2Store."
    package="$HOME/come2store.zip"
    curl -fsSL "$SOURCE" -o "$package" || stop "Can't download Come2Store. Check that the phone is on the same network as the PC."
    python - "$package" "$HOME/come2store" "$data" <<'P'
import os, shutil, sys, zipfile
package, code, data = sys.argv[1:]
with zipfile.ZipFile(package) as z:
    for n in z.namelist():
        name = n.split("/", 1)[-1]                         # without the Come2Store/ folder at the front
        if not name or n.endswith("/") or ".." in name.split("/"):
            continue
        if name.startswith("data/"):
            goal = os.path.join(data, name[5:])
        elif name.startswith("server/"):
            goal = os.path.join(code, name)
        else:
            continue
        os.makedirs(os.path.dirname(goal), exist_ok=True)
        with z.open(n) as source, open(goal + ".new", "wb") as f:
            shutil.copyfileobj(source, f)
        os.replace(goal + ".new", goal)
P
    rm -f "$package"
    # wake-lock: without it Android puts Wi-Fi and the program to sleep when the screen goes off
    cat > "$PREFIX/bin/come2store" <<K
#!$PREFIX/bin/bash
export COME2STORE_DATA="$data"
termux-wake-lock 2>/dev/null
trap 'termux-wake-unlock 2>/dev/null' EXIT
python "$HOME/come2store/server/server.py" "\$@"
K
    chmod +x "$PREFIX/bin/come2store"
    echo
    echo "Done. Next time, open Termux and type: come2store"
    [ "${COME2STORE_INSTALL_ONLY:-}" ] || exec "$PREFIX/bin/come2store"
}

# </dev/null: pkg must not read this script from curl | bash
main </dev/null
