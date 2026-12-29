# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Come2Store: the list of apps and movies, covers, and the store.db the console downloads."""

import datetime
import ftplib
import hashlib
import ipaddress
import json
import os
import re
import shutil
import socket
import sqlite3
import struct
import tempfile
import threading
import time
import unicodedata
import urllib.error
import urllib.parse

from . import github
from .common import (
    CATEGORIES,
    CHUNK,
    CONSOLE_FILE,
    COVER_DIR,
    FILM_DIR,
    FTP_PORT,
    GUARD_PORT,
    LOG_DIR,
    META_FILE,
    OWN_ID,
    OWN_PKG,
    PHONE,
    PKG_DIR,
    Problem,
    SEEN_FILE,
    TMP_DIR,
    human_size,
    is_fresh,
    short_hash,
    version_key,
)
from .packages import describe, read_pkg
from .movies import episode, read_mkv, read_mp4
from .github import newest_asset
from .control import Rescue
from .start import Start
from .listen import Listen


class Store:
    def __init__(self):
        self.lock = threading.RLock()
        self.apps, self.skipped = {}, []
        self.signature = None
        self.dbs = {}  # address the console asks under -> store.db
        self.cache = {}  # (path, size, date) -> description of the package
        self.jobs = []
        self.guard_lock = threading.Lock()
        self.rescue = Rescue()
        self.listen = Listen(self.rescue)
        self.own_seen = (None, None)
        self.film_cache, self.film_open = {}, {}
        self.console = None  # the console seen last: ip, fw, at
        try:
            with open(CONSOLE_FILE, encoding="utf-8") as f:
                d = json.load(f)
            self.console = {
                "ip": str(ipaddress.ip_address(d["ip"])),
                "fw": str(d["fw"]),
                "at": float(d["at"]),
            }
        except (OSError, ValueError, KeyError, TypeError):
            pass
        try:
            with open(META_FILE, encoding="utf-8") as f:
                self.meta = json.load(f)
        except (OSError, ValueError):
            self.meta = {}

    def console_ip(self):
        if not self.console:
            raise Problem("I don't know the PS4's address yet. Open Come2Store on it once.", 409)
        return self.console["ip"]

    def seen_console(self, ip, fw):
        old, self.console = self.console, {"ip": ip, "fw": fw, "at": time.time()}
        if not old or (old["ip"], old["fw"]) != (ip, fw) or time.time() - old["at"] > 600:
            try:
                with open(CONSOLE_FILE, "w", encoding="utf-8") as f:
                    json.dump(self.console, f)
            except OSError:
                pass

    # ------------------------------------------------ hung app and logs

    @staticmethod
    def guard_rows(text):
        rows = [r.split() for r in text.splitlines()]
        if not rows or rows[0][:1] != ["rescue"] or rows[-1] != ["ok"]:
            raise Problem("The PS4 gave an unexpected answer. Restart the console and try again.", 502)
        return rows

    def guard_talk(self, ip, cmd, timeout):
        """The spare way: we connect to the guard. Not every PS4 lets such connections in."""
        with socket.create_connection((ip, GUARD_PORT), 2.5) as c:
            c.settimeout(timeout)
            c.sendall(b"C2R1" + cmd)
            data = b""
            while len(data) < 65536:
                part = c.recv(4096)
                if not part:
                    break
                data += part
        return self.guard_rows(data.decode("utf-8", "replace"))

    def guard(self, kill):
        """The list of running apps, or closing them. First the guard that calls us by itself (class Rescue)."""
        if not self.guard_lock.acquire(False):
            raise Problem("One moment, the previous command is still running.", 409)
        try:
            if self.rescue.online():
                talk = lambda cmd, wait: self.guard_rows(self.rescue.ask(cmd, wait))
            else:
                ip = self.console_ip()
                talk = lambda cmd, wait: self.guard_talk(ip, cmd.encode(), wait)
            rows = talk("L", 8)
            if kill and any(r[0] == "app" for r in rows):
                rows = talk("K", 60)
        except OSError:
            raise Problem(
                "Come2Rescue is not responding. Restart the PS4 with GoldHEN. If the whole console is frozen, hold the power "
                "button for about 7 seconds, until the second beep.",
                504,
            )
        finally:
            self.guard_lock.release()
        print("Come2Rescue:", "; ".join(" ".join(r) for r in rows))
        name = lambda tid: (
            "Come2Store" if tid == OWN_ID else self.apps[tid]["name"] if tid in self.apps else tid
        )
        running = {r[1]: name(r[2]) for r in rows if r[0] == "app" and len(r) > 2}
        if any(r[0] == "error" for r in rows):
            raise Problem(
                "Come2Rescue is running, but the PS4 did not give it the app list. See the server window for details.",
                502,
            )
        if not running and any(r[0] == "unknown" for r in rows):
            raise Problem("Some app is running, but I can't tell which one, so I left it alone.", 502)
        if not kill:
            return (
                "It works. Running now: %s." % ", ".join(running.values())
                if running
                else "It works. No app is running now."
            )
        if not running:
            return "Nothing to close: no app is running."
        closed = [running.get(r[1], "?") for r in rows if r[0] == "kill" and r[-1] == "closed"]
        left = [n for n in running.values() if n not in closed]
        if any(r[0] == "kill" and r[2].startswith("-") for r in rows):
            raise Problem(
                "The PS4 did not let Come2Rescue close: %s. Use the power button: hold it for about 7 seconds, until the second beep."
                % ", ".join(left),
                502,
            )
        if left:
            raise Problem(
                "Could not close: %s. Use the power button: hold it for about 7 seconds, until the second beep."
                % ", ".join(left),
                502,
            )
        return "Closed: %s." % ", ".join(closed)

    def films(self):
        """Movies from the movies folder: id, seconds, bytes, reason of refusal, title. In alphabetical order."""
        out = {}
        try:
            for root, dirs, names in os.walk(FILM_DIR):
                dirs[:] = [d for d in dirs if not d.startswith(".")]
                for name in names:
                    base, ext = os.path.splitext(name)
                    if name.startswith(".") or ext.lower() not in (
                        ".mp4",
                        ".m4v",
                        ".mov",
                        ".mkv",
                        ".avi",
                        ".webm",
                        ".ts",
                        ".m2ts",
                        ".mpg",
                        ".mpeg",
                        ".flv",
                        ".wmv",
                    ):
                        continue
                    path = os.path.join(root, name)
                    st = os.stat(path)
                    key = (path, st.st_size, st.st_mtime)
                    if key not in self.film_cache:
                        read = {
                            ".mp4": read_mp4,
                            ".m4v": read_mp4,
                            ".mov": read_mp4,
                            ".mkv": read_mkv,
                            ".webm": read_mkv,
                        }.get(ext.lower())
                        try:
                            self.film_cache[key] = read(path) if read else (0, "")
                        except (OSError, ValueError, struct.error, IndexError):
                            self.film_cache[key] = (0, "")  # let the player try
                    secs, why = self.film_cache[key]
                    title = re.sub(
                        r"[\s_]+", " ", base.replace(".", " ") if " " not in base else base
                    ).strip()
                    fid = "f" + short_hash(os.path.relpath(path, FILM_DIR).encode("utf-8", "replace"))
                    rel = os.path.relpath(root, FILM_DIR)
                    out[fid] = {
                        "path": path,
                        "secs": secs,
                        "bytes": st.st_size,
                        "why": why,
                        "title": title,
                        "series": "",
                        "part": "",
                        "sort": (title.lower(), 0, 0),
                        "ep": episode(title, [] if rel == "." else rel.split(os.sep)),
                    }
        except OSError:
            pass
        many = {}
        for f in out.values():
            if f["ep"]:
                many.setdefault(f["ep"][0].lower(), []).append(f)
        for group in many.values():
            seasons = {f["ep"][1] for f in group}
            for f in group:
                if len({g["ep"][1:] for g in group}) > 1:  # one episode is not a series yet
                    name, season, number = group[0]["ep"][0], f["ep"][1], f["ep"][2]
                    f["series"], f["sort"] = name, (name.lower(), season, number)
                    f["part"] = ("season %d, " % season if seasons != {1} else "") + "episode %d" % number
                    f["title"] = "%s, %s" % (name, f["part"])
        return dict(sorted(out.items(), key=lambda e: (e[1]["sort"], e[1]["title"])))

    def seen(self, text=None):
        """Watching progress: id -> seconds or -1 (watched). The console sends all of it, we only keep it."""
        if text is not None:
            rows = [r for r in text.splitlines() if re.fullmatch(r"[>f][0-9a-zA-Z-]{1,24} -?\d{1,7}", r)]
            with open(SEEN_FILE, "w", encoding="utf-8") as f:
                f.write("\n".join(rows))
        try:
            with open(SEEN_FILE, encoding="utf-8") as f:
                return {r.split()[0]: int(r.split()[1]) for r in f.read().splitlines()}
        except (OSError, ValueError, IndexError):
            return {}

    # ------------------------------------------------ new version of Come2Store itself

    def own(self):
        """Come2Store.pkg next to the server: version, size and checksum. None when there is no such file."""
        try:
            st = os.stat(OWN_PKG)
            key = (st.st_size, st.st_mtime)
            if self.own_seen[0] != key:
                meta = read_pkg(OWN_PKG)[0]
                h = hashlib.md5()
                with open(OWN_PKG, "rb") as f:
                    for part in iter(lambda: f.read(CHUNK), b""):
                        h.update(part)
                good = meta.get("TITLE_ID") == OWN_ID
                self.own_seen = (
                    key,
                    good
                    and {
                        "version": "%d.%02d" % (version_key(str(meta["APP_VER"])) + (0, 0))[:2],
                        "size": st.st_size,
                        "md5": h.hexdigest(),
                    }
                    or None,
                )
            return self.own_seen[1]
        except (OSError, Problem, KeyError, ValueError, struct.error):
            return None

    def take_own(self, tmp):
        """A Come2Store package dropped on the panel: put it next to the server so that the PS4 downloads it."""
        with self.lock:
            new, old = version_key(str(read_pkg(tmp)[0].get("APP_VER", ""))), self.own()
            if old and new < version_key(old["version"]):
                raise Problem("This Come2Store is older than the one you have (%s)." % old["version"], 409)
            os.replace(tmp, OWN_PKG)

    def send_own(self):
        """Sends Come2Store.pkg to the console's disk through GoldHEN's FTP."""
        con, own = self.console, self.own()
        if not own:
            raise Problem("There is no new Come2Store.pkg on the PC. Drop one on this page.", 404)
        if not con:
            raise Problem("I don't know the PS4's address yet. Open Come2Store on it once.", 409)
        if not self.guard_lock.acquire(False):
            raise Problem("One moment, the previous command is still running.", 409)
        try:
            with ftplib.FTP(timeout=20) as ftp:
                ftp.connect(con["ip"], FTP_PORT, timeout=5)
                ftp.login()
                ftp.voidcmd("TYPE I")
                try:
                    ftp.mkd("/data/pkg")
                except ftplib.Error:
                    pass  # the folder is already there
                with open(OWN_PKG, "rb") as f:
                    ftp.storbinary("STOR /data/pkg/Come2Store.pkg", f, CHUNK)
                try:
                    size = ftp.size("/data/pkg/Come2Store.pkg")
                except ftplib.Error:
                    size = None  # this FTP server does not know SIZE
                if size is not None and size != own["size"]:
                    raise Problem("The file did not arrive complete. Try again.", 502)
        except ConnectionRefusedError:
            raise Problem("The PS4 is on, but FTP is off. Turn on FTP Server in the GoldHEN settings.", 409)
        except ftplib.Error as e:
            raise Problem("The PS4 rejected the file: %s" % str(e)[:200], 502)
        except (OSError, EOFError):
            raise Problem(
                "The PS4 (%s) is not responding or stopped the transfer. Check that it is on." % con["ip"],
                504,
            )
        finally:
            self.guard_lock.release()
        return (
            "Come2Store %s is on the PS4. Go to GoldHEN, Package Installer and install Come2Store.pkg."
            % own["version"]
        )

    def save_log(self, name, body):
        if not re.fullmatch(r"[A-Za-z0-9_-][A-Za-z0-9._-]{0,80}\.(txt|log)", name) or len(body) > 1 << 20:
            raise Problem("Bad log")
        os.makedirs(LOG_DIR, exist_ok=True)
        path = os.path.join(LOG_DIR, name)
        with self.lock:
            try:
                with open(path, "rb") as f:
                    if f.read() == body:
                        return
            except OSError:
                if len(os.listdir(LOG_DIR)) >= 60:
                    raise Problem("Too many logs", 507)
            with open(path, "wb") as f:
                f.write(body)

    def logs(self):
        try:
            found = [(e.name, e.stat()) for e in os.scandir(LOG_DIR) if e.is_file()]
        except OSError:
            return []
        found.sort(key=lambda e: -e[1].st_mtime)
        return [
            {
                "name": n,
                "at": int(st.st_mtime),
                "ago": int(time.time() - st.st_mtime),
                "size": human_size(st.st_size),
            }
            for n, st in found
        ]

    def save_meta(self):
        with open(META_FILE + ".new", "w", encoding="utf-8") as f:
            json.dump(self.meta, f, ensure_ascii=False, indent=1)
        os.replace(META_FILE + ".new", META_FILE)
        self.signature = None

    def refresh(self):
        with self.lock:
            found = []
            for root, dirs, names in os.walk(PKG_DIR):
                dirs[:] = [d for d in dirs if not d.startswith(".")]
                for name in names:
                    if name.lower().endswith(".pkg"):
                        path = os.path.join(root, name)
                        try:
                            st = os.stat(path)
                        except OSError:
                            continue
                        found.append((path, st.st_size, st.st_mtime_ns))
            signature = tuple(sorted(found))
            if signature == self.signature:
                return
            self.build(found)
            self.signature = signature

    def build(self, found):
        apps, skipped, cache = {}, [], {}
        for key in sorted(found, key=lambda k: k[2]):
            path, size, mtime = key
            rel = os.path.relpath(path, PKG_DIR).replace(os.sep, "/")
            try:
                info = self.cache.get(key) or describe(path)
                cache[key] = info
            except (Problem, OSError, struct.error) as e:
                skipped.append({"file": rel, "why": str(e)})
                continue
            tid = info["id"]
            if tid in apps:
                older = version_key(info["version"]) < version_key(apps[tid]["version"])
                skipped.append(
                    {"file": rel if older else apps[tid]["rel"], "why": "Older copy of the same app"}
                )
                if older:
                    continue
            folder = rel.split("/")[0].lower() if "/" in rel else ""
            m = self.meta.get(tid, {})
            icon, itype = info["icon"], "image/png"
            cover = os.path.join(COVER_DIR, tid + ".jpg")
            custom = os.path.isfile(cover)
            if custom:
                with open(cover, "rb") as f:
                    icon, itype = f.read(), "image/jpeg"
            apps[tid] = {
                "id": tid,
                "rel": rel,
                "path": path,
                "bytes": size,
                "mtime": mtime / 1e9,
                "name": m.get("name") or info["title"],
                "title": info["title"],
                "desc": m.get("desc", ""),
                "author": m.get("author", ""),
                "players": m.get("players", ""),
                "rate": m.get("rate", 0),
                "hidden": bool(m.get("hidden")),
                "version": info["version"],
                "fw": info["fw"],
                "category": next((c for c in CATEGORIES if c.lower() == folder), "Utility"),
                "icon": icon,
                "itype": itype,
                "custom": custom,
                "ihash": short_hash(icon) if icon else "",
            }
        self.apps, self.skipped, self.cache, self.dbs = apps, skipped, cache, {}
        print(
            "Store: %d visible, %d hidden"
            % (sum(not a["hidden"] for a in apps.values()), sum(a["hidden"] for a in apps.values()))
        )

    def db(self, host):
        """store.db in the Homebrew Store format; package addresses are the ones under which the console sees us."""
        with self.lock:
            self.refresh()
            key = (
                host,
                datetime.date.today(),
            )  # "New" disappears with time, so the list changes with the date too
            if key in self.dbs:
                return self.dbs[key]
            base = "http://" + host
            fd, tmp = tempfile.mkstemp(suffix=".db")
            os.close(fd)
            try:
                con = sqlite3.connect(tmp)
                con.execute(
                    'CREATE TABLE homebrews (pid INTEGER PRIMARY KEY, id TEXT, name TEXT, "desc" TEXT, desc_1 TEXT, desc_2 TEXT,'
                    ' image TEXT, package TEXT, version TEXT, picpath TEXT, "Size" TEXT, Author TEXT, apptype TEXT, pv TEXT,'
                    ' releaseddate TEXT, number_downloads INTEGER, players TEXT, rate INTEGER, fresh INTEGER)'
                )
                visible = sorted((a for a in self.apps.values() if not a["hidden"]), key=lambda a: a["mtime"])
                for pid, a in enumerate(visible, 1):
                    con.execute(
                        "INSERT INTO homebrews VALUES (?,?,?,?,'','',?,?,?,?,?,?,?,?,?,-1,?,?,?)",
                        (
                            pid,
                            a["id"],
                            a["name"],
                            a["desc"],
                            "%s/icons/%s?v=%s" % (base, a["id"], a["ihash"]) if a["icon"] else "",
                            "%s/pkg/%s" % (base, urllib.parse.quote(a["rel"])),
                            a["version"],
                            "%s_%s.img" % (a["id"], a["ihash"]) if a["icon"] else "",
                            human_size(a["bytes"]),
                            a["author"],
                            a["category"],
                            a["fw"],
                            datetime.date.fromtimestamp(a["mtime"]).isoformat(),
                            a["players"],
                            a["rate"],
                            int(is_fresh(a)),
                        ),
                    )
                con.commit()
                con.close()
                with open(tmp, "rb") as f:
                    data = f.read()
            finally:
                os.remove(tmp)
            if len(self.dbs) > 8:
                self.dbs.clear()
            self.dbs[key] = data
            return data

    def get(self, tid):
        self.refresh()
        app = self.apps.get(tid)
        if not app:
            raise Problem("This app is gone", 404)
        return app

    def ingest(self, tmp, filename, category, replace, extra=None):
        """Checks a dropped file and moves it to the store."""
        info = describe(tmp)
        with self.lock:
            self.refresh()
            old = self.apps.get(info["id"])
            if old and not replace:
                raise Problem(
                    "%s is already in the store (version %s). The new file is version %s."
                    % (old["name"], old["version"], info["version"]),
                    409,
                )
            if category not in CATEGORIES:
                category = (
                    old["category"] if old else "Game" if os.path.getsize(tmp) > 400 << 20 else "Utility"
                )
            name = os.path.splitext(os.path.basename(filename.replace("\\", "/")))[0]
            name = re.sub(r"[^\w. -]", "_", unicodedata.normalize("NFC", name)).strip(" .")[:80] or info["id"]
            folder = os.path.join(PKG_DIR, category)
            os.makedirs(folder, exist_ok=True)
            dest, n = os.path.join(folder, name + ".pkg"), 2
            while os.path.exists(dest) and not (old and os.path.samefile(dest, old["path"])):
                dest, n = os.path.join(folder, "%s (%d).pkg" % (name, n)), n + 1
            os.replace(tmp, dest)
            if old and os.path.exists(old["path"]) and not os.path.samefile(dest, old["path"]):
                os.remove(old["path"])
            os.utime(dest)
            self.meta.get(info["id"], {}).pop(
                "release", None
            )  # a different file: we no longer know which release it is
            for k, v in (extra or {}).items():
                if v:
                    self.meta.setdefault(info["id"], {}).setdefault(k, v)
            self.save_meta()
            self.refresh()
            return info["id"]

    def change(self, d):
        with self.lock:
            app = self.get(str(d.get("id", "")))
            m = self.meta.setdefault(app["id"], {})
            for key, limit in (("name", 120), ("desc", 2000)):
                if key in d:
                    m[key] = str(d[key]).strip()[:limit]
            if "players" in d:
                text = re.sub(r"\s*[-–—]\s*", "–", str(d["players"]).strip())[:7]
                if text and not re.fullmatch(r"\d{1,2}(–\d{1,2})?\+?", text):
                    raise Problem("Enter the number of players as 1, 2 or 1–4")
                m["players"] = text
            if d.get("rate") in (0, 1, 2, 3):
                m["rate"] = d["rate"]
            if "hidden" in d:
                m["hidden"] = bool(d["hidden"])
            cat = d.get("category")
            if cat in CATEGORIES and cat != app["category"]:
                folder = os.path.join(PKG_DIR, cat)
                os.makedirs(folder, exist_ok=True)
                dest = os.path.join(folder, os.path.basename(app["path"]))
                if os.path.exists(dest):
                    dest = os.path.join(folder, app["id"] + ".pkg")
                try:
                    os.rename(app["path"], dest)
                except OSError:
                    raise Problem("Can't move the file now. The console is probably downloading it.", 409)
            self.save_meta()
            self.refresh()

    def remove(self, tid):
        with self.lock:
            app = self.get(tid)
            try:
                os.remove(app["path"])
            except OSError:
                raise Problem("Can't delete the file now. The console is probably downloading it.", 409)
            cover = os.path.join(COVER_DIR, tid + ".jpg")
            if os.path.isfile(cover):
                os.remove(cover)
            self.meta.pop(tid, None)
            self.save_meta()
            self.refresh()

    def remove_skipped(self, rel):
        """A file from the pkg folder that did not get into the store. Only from this list, so that nothing else can be pointed at."""
        with self.lock:
            self.refresh()
            if rel not in [s["file"] for s in self.skipped]:
                raise Problem("This file is gone", 404)
            try:
                os.remove(os.path.join(PKG_DIR, *rel.split("/")))
            except OSError:
                raise Problem("Can't delete the file now. It's probably open in another program.", 409)
            self.refresh()

    def set_cover(self, tid, data):
        with self.lock:
            app = self.get(tid)
            cover = os.path.join(COVER_DIR, app["id"] + ".jpg")
            if data:
                if data[:3] != b"\xff\xd8\xff":
                    raise Problem("The cover must be a JPG image")
                with open(cover, "wb") as f:
                    f.write(data)
            elif os.path.isfile(cover):
                os.remove(cover)
            self.signature = None
            self.refresh()

    def listing(self):
        with self.lock:
            self.refresh()
            keys = (
                "id",
                "name",
                "title",
                "desc",
                "author",
                "hidden",
                "version",
                "fw",
                "category",
                "custom",
                "ihash",
                "players",
                "rate",
            )
            apps = [
                dict(
                    {k: a[k] for k in keys},
                    size=human_size(a["bytes"]),
                    bytes=a["bytes"],
                    file=a["rel"],
                    fresh=is_fresh(a),
                )
                for a in sorted(self.apps.values(), key=lambda a: -a["mtime"])
            ]
            self.jobs = [j for j in self.jobs if not j.get("until") or j["until"] > time.time()]
            con = self.console
            return {
                "apps": apps,
                "skipped": self.skipped,
                "jobs": [{k: v for k, v in j.items() if k != "until"} for j in self.jobs],
                "console": con and {"fw": con["fw"], "ago": int(time.time() - con["at"])},
                "logs": self.logs(),
                "own": (self.own() or {}).get("version"),
                "free": human_size(shutil.disk_usage(PKG_DIR).free),
                "phone": PHONE,
            }

    # ------------------------------------------------ adding from a link

    def add_link(self, url, category, desc):
        url = url.strip()
        if re.fullmatch(r"[\w.-]+/[\w.-]+", url):
            url = "https://github.com/" + url
        p = urllib.parse.urlsplit(url)
        if p.scheme != "https" or not p.hostname:
            raise Problem("The link must start with https://")
        with self.lock:
            if sum(j["state"] == "run" for j in self.jobs) >= 4:
                raise Problem("Only four downloads at a time. Wait a moment.")
            job = self.new_job(p.path.strip("/").split("/")[-1] or p.hostname)
        threading.Thread(target=self.run_link, args=(job, p, url, category, desc), daemon=True).start()

    def new_job(self, name):
        job = {"id": os.urandom(4).hex(), "name": name, "done": 0, "total": 0, "state": "run", "text": ""}
        with self.lock:
            self.jobs.append(job)
        return job

    def run_link(self, job, p, url, category, desc):
        tmp = os.path.join(TMP_DIR, job["id"] + ".pkg")
        try:
            parts, author, sha, total, origin = p.path.strip("/").split("/"), "", "", 0, None
            name = urllib.parse.unquote(parts[-1])
            if p.hostname in ("github.com", "www.github.com") and len(parts) >= 2:
                author = (
                    "Come2play" if "/".join(parts[:2]) == Start.REPO else parts[0]
                )  # our own apps are signed with the project name
                if not p.path.lower().endswith(".pkg"):
                    job["name"] = parts[1]
                    asset = newest_asset(parts[0] + "/" + parts[1])
                    if not asset:
                        raise Problem(
                            "There is no .pkg file in the GitHub releases. Download it yourself and drop it here."
                        )
                    url, name, total = asset["browser_download_url"], asset["name"], asset["size"]
                    digest = asset.get("digest") or ""
                    sha = digest[7:] if digest.startswith("sha256:") else ""
                    origin = {"source": parts[0] + "/" + parts[1], "release": asset["release"]}
            elif not p.path.lower().endswith(".pkg"):
                raise Problem("The link must lead to a .pkg file or a GitHub project")
            job["total"] = total
            h = hashlib.sha256()
            with github.open_url(url) as r, open(tmp, "wb") as f:
                job["total"] = total or getattr(r, "total", 0)
                while True:
                    chunk = r.read(CHUNK)
                    if not chunk:
                        break
                    if not job["done"] and chunk[:4] != b"\x7fCNT":
                        raise Problem("There is no PKG file under this link")
                    f.write(chunk)
                    h.update(chunk)
                    job["done"] += len(chunk)
            if (total and job["done"] != total) or (sha and sha != h.hexdigest()):
                raise Problem("The downloaded file is damaged. Try again.")
            tid = self.ingest(tmp, name, category, True, {"author": author, "desc": desc})
            if origin:  # this is how Come2Start knows that the author has released something newer
                with self.lock:
                    self.meta.setdefault(tid, {}).update(origin)
                    self.save_meta()
                    self.refresh()
            job.update(state="ok", text="Added", name=self.apps[tid]["name"], tid=tid, until=time.time() + 6)
        except urllib.error.HTTPError as e:
            text = (
                "GitHub is refusing for now. Try again in an hour or download the file yourself."
                if e.code in (403, 429)
                else "The website returned error %d" % e.code
            )
            job.update(state="bad", text=text, until=time.time() + 30)
        except (OSError, ValueError, KeyError, struct.error, Problem) as e:
            text = str(e) if isinstance(e, Problem) else "Download failed: %s" % e
            job.update(state="bad", text=text, until=time.time() + 30)
        finally:
            if os.path.exists(tmp):
                try:
                    os.remove(tmp)
                except OSError:
                    pass
