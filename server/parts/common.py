# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Paths, constants and small helpers used by all the other parts."""

import ctypes
import datetime
import hashlib
import os
import re
import time

BASE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # code: this folder, in git
# Data (games, movies, covers, logs) lies separately and never goes to git.
DATA = os.environ.get("COME2STORE_DATA") or os.path.join(os.path.dirname(BASE), "data")
PKG_DIR = os.path.join(DATA, "pkg")
TMP_DIR = os.path.join(PKG_DIR, ".adding")
COVER_DIR = os.path.join(DATA, "covers")
META_FILE = os.path.join(DATA, "details.json")
PANEL_DIR = os.path.join(BASE, "panel")
CATEGORIES = ("Game", "Media", "Utility", "Emulator", "Plugin")
OWN_ID = "WRZT00001"
FILM_DIR = os.path.join(DATA, "movies")  # movies for the Come2Watch app
LOG_DIR = os.path.join(DATA, "logs")  # logs sent by the console
CONSOLE_FILE = os.path.join(DATA, "console.json")
RETRO_DIR = os.path.join(DATA, "retro")  # copies of your own games for emulators (Come2Retro)
BACK_DIR = os.path.join(DATA, "from-ps4")  # files downloaded from the console (Come2Files)
SAVE_DIR = os.path.join(DATA, "saves")  # copies of saves from emulators (Come2Retro)
SEEN_FILE = os.path.join(DATA, "watched.txt")  # what was watched in Come2Watch and how far
OWN_PKG = os.path.join(DATA, "Come2Store.pkg")  # a new version of the app that the PS4 downloads by itself
GUARD_PORT, FTP_PORT = 8798, 2121
PHONE = "com.termux" in os.environ.get("PREFIX", "")  # the server runs on a phone, in the Termux app
CHUNK = 1 << 20
# Come2Retro: folder on the computer, folder on the PS4, emulator, extensions
RETRO = (
    (
        "GameCube and Wii",
        "/data/DolphinPS4/games",
        "Dolphin",
        "rvz iso gcm gcz ciso wia wbfs tgc wad dol elf",
    ),
    ("NES", "/data/retroarch/roms/NES", "RetroArch", "nes fds unf zip 7z"),
    ("SNES", "/data/retroarch/roms/SNES", "RetroArch", "sfc smc zip 7z"),
    ("Nintendo 64", "/data/retroarch/roms/N64", "RetroArch", "z64 n64 v64 zip 7z"),
    ("Game Boy", "/data/retroarch/roms/GameBoy", "RetroArch", "gb gbc gba zip 7z"),
    ("Mega Drive", "/data/retroarch/roms/MegaDrive", "RetroArch", "md gen smd bin zip 7z"),
    ("PlayStation 1", "/data/retroarch/roms/PS1", "RetroArch", "chd cue bin pbp iso img m3u"),
    ("BIOS", "/data/retroarch/system", "RetroArch", "bin rom zip"),
)
# where the emulators keep game saves
SAVES = (
    ("Dolphin GameCube", "/data/DolphinPS4/User/GC"),
    ("Dolphin Wii", "/data/DolphinPS4/User/Wii"),
    ("Dolphin states", "/data/DolphinPS4/User/StateSaves"),
    ("RetroArch saves", "/data/retroarch/savefiles"),
    ("RetroArch states", "/data/retroarch/savestates"),
)


class Problem(Exception):
    """An error we show in the panel."""

    def __init__(self, text, code=400, **extra):
        super().__init__(text)
        self.code, self.extra = code, extra


def human_size(n):
    if n >= 1 << 30:
        return "%.1f GB" % (n / (1 << 30))
    return "%.0f MB" % max(1, n / (1 << 20))


def is_fresh(app):
    return (datetime.date.today() - datetime.date.fromtimestamp(app["mtime"])).days < 3


def version_key(v):
    return tuple(int(x) for x in re.findall(r"\d+", v))


def short_hash(b):
    return hashlib.md5(b).hexdigest()[:10]


def keep_awake(last=[0]):
    """Postpones Windows sleep while the PS4 downloads something from us."""
    if os.name == "nt" and time.time() - last[0] > 20:
        last[0] = time.time()
        ctypes.windll.kernel32.SetThreadExecutionState(1)  # ES_SYSTEM_REQUIRED
