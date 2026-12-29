# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Come2Retro: your own old games and backups of saves."""

import os
import re
import threading
import time
import unicodedata

from .common import Problem, RETRO, RETRO_DIR, SAVES, SAVE_DIR
from .files import Files


class Retro:
    """Come2Retro: copies of your own games from data/retro/<console> go to the folder of the right emulator."""

    def __init__(self, files, store):
        self.files, self.store = files, store
        self.there, self.asked = {}, 0  # what lies on the PS4: folder -> {name: size}
        self.lock = threading.Lock()

    @staticmethod
    def system(name):
        for row in RETRO:
            if row[0] == name:
                return row
        raise Problem("Unknown console")

    @staticmethod
    def local(name, ext):
        folder, out = os.path.join(RETRO_DIR, name), []
        try:
            for e in os.scandir(folder):
                if (
                    e.is_file()
                    and os.path.splitext(e.name)[1][1:].lower() in ext.split()
                    and not e.name.startswith(".")
                ):
                    out.append((e.name, e.stat().st_size))
        except OSError:
            pass
        return sorted(out, key=lambda e: e[0].lower())

    def look(self):
        """Asks the console what it already has. A folder that does not exist simply means: empty."""

        def one(folder):
            try:
                found[folder] = {e["name"]: e["size"] for e in self.files.listing(folder) if not e["folder"]}
            except Problem as e:
                found[folder] = {} if e.code == 409 and not e.extra else None

        with self.lock:
            start = time.time()
            if start - self.asked < 4 and self.files.changed < self.asked:
                return
            found = {}
            threads = [threading.Thread(target=one, args=(row[1],), daemon=True) for row in RETRO]
            for t in threads:
                t.start()
            for t in threads:
                t.join()
            self.there, self.asked = found, start

    def view(self):
        on = self.files.control.active() == "store"
        if on:
            self.look()
        out = []
        for name, target, emulator, ext in RETRO:
            there = self.there.get(target) if on else None
            app = next(
                (a["id"] for a in self.store.apps.values() if emulator.lower() in a["name"].lower()), ""
            )
            out.append(
                {
                    "name": name,
                    "where": target,
                    "emulator": emulator,
                    "app": app,
                    "ext": ext.split(),
                    "games": [
                        {"name": n, "size": size, "present": None if there is None else there.get(n) == size}
                        for n, size in self.local(name, ext)
                    ],
                }
            )
        return {"ps4": on, "consoles": out, "backup": self.last_backup()}

    def send(self, system, name):
        row = self.system(system)
        if name not in [n for n, _size in self.local(row[0], row[3])]:
            raise Problem("This file is gone", 404)
        return self.files.send(
            os.path.join(RETRO_DIR, row[0], name), Files.child(row[1], name), name, replace=True
        )

    def backup(self):
        """Game saves from the emulators to data/saves/<day and time>. Returns what it found."""
        found, names = [], time.strftime("%Y-%m-%d %H.%M")
        for name, folder in SAVES:
            try:
                if not self.files.listing(folder):
                    continue
            except Problem as e:
                if e.extra or e.code != 409:  # the console does not answer; a missing folder is not an error
                    raise
                continue
            os.makedirs(os.path.join(SAVE_DIR, names), exist_ok=True)
            self.files.work(
                "Save backup: " + name, "package", folder, into=os.path.join(SAVE_DIR, names, name + ".zip")
            )
            found.append(name)
        if not found:
            raise Problem("No saves found. Play something in Dolphin or RetroArch and try again.", 404)
        return found

    @staticmethod
    def last_backup():
        try:
            return max((d for d in os.listdir(SAVE_DIR) if os.listdir(os.path.join(SAVE_DIR, d))), default="")
        except OSError:
            return ""

    def path(self, system, name):
        """Where to save a game added from the phone."""
        row = self.system(system)
        name = re.sub(
            r'[<>:"/\\|?*\x00-\x1f]',
            "_",
            unicodedata.normalize("NFC", os.path.basename(name.replace("\\", "/"))),
        ).strip(" .")
        if os.path.splitext(name)[1][1:].lower() not in row[3].split():
            raise Problem("%s accepts: %s" % (row[0], ", ".join(row[3].split())))
        folder = os.path.join(RETRO_DIR, row[0])
        os.makedirs(folder, exist_ok=True)
        return os.path.join(folder, name)
