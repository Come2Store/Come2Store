#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Come2Store: your own store on the PS4. A panel in the browser + a catalog for the console.

This file answers the browser and the console; what stands behind the answers is in the folder "parts".
Python standard library only (3.8+).
"""

import argparse
import hashlib
import http.server
import io
import ipaddress
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tarfile
import threading
import time
import urllib.parse
import webbrowser
import zipfile

from parts.common import (
    BACK_DIR,
    BASE,
    CATEGORIES,
    CHUNK,
    COVER_DIR,
    DATA,
    FILM_DIR,
    LOG_DIR,
    OWN_ID,
    OWN_PKG,
    PANEL_DIR,
    PHONE,
    PKG_DIR,
    Problem,
    RETRO,
    RETRO_DIR,
    TMP_DIR,
    keep_awake,
)
from parts.packages import read_pkg
from parts.movies import subtitles
from parts.store import Store
from parts.control import Control
from parts.start import Start
from parts.files import Files, tar_to_zip
from parts.retro import Retro
from parts.qr import qr_code

# address -> page in the folder "panel"; every page has its own .css (look) and .js (code)
PAGES = {
    "/": "index",
    "/index.html": "index",
    "/control": "control",
    "/files": "files",
    "/retro": "retro",
    "/start": "start",
}
PAGE_PARTS = {"/lang.js": "text/javascript", "/crew.svg": "image/svg+xml"}
for page in set(PAGES.values()) | {"shared"}:
    PAGE_PARTS["/%s.css" % page] = "text/css"
    PAGE_PARTS["/%s.js" % page] = "text/javascript"

# what Come2Files can show without downloading
PREVIEW = {
    "png": "image/png",
    "jpg": "image/jpeg",
    "jpeg": "image/jpeg",
    "gif": "image/gif",
    "webp": "image/webp",
    "bmp": "image/bmp",
}
PREVIEW.update(
    {e: "text/plain; charset=utf-8" for e in ("txt", "log", "ini", "cfg", "json", "xml", "md", "csv", "srt")}
)


class Handler(http.server.BaseHTTPRequestHandler):
    store = None
    control = Control()
    files = Files(control)
    start = None
    retro = None
    timeout = 120

    def log_message(self, fmt, *args):
        if (
            "/api/list" not in self.path
            and "db_check_hash" not in self.path
            and "/film/" not in self.path
            and not self.path.startswith(
                (
                    "/api/control",
                    "/api/listen",
                    "/api/ps4/",
                    "/api/jobs",
                    "/api/files",
                    "/api/retro",
                    "/api/start",
                    "/start.txt",
                    "/file/",
                )
            )
        ):
            print("[%s] %s %s" % (time.strftime("%H:%M:%S"), self.client_address[0], fmt % args))

    def do_GET(self):
        self.guard(self.on_get)

    def do_HEAD(self):
        self.guard(self.on_get)

    def do_POST(self):
        self.guard(self.on_post)

    def guard(self, fn):
        try:
            host = self.headers.get("Host", "")
            name = host.rsplit(":", 1)[0].strip("[]")
            try:
                known = name == "localhost" or ipaddress.ip_address(name).is_private
            except ValueError:
                known = False
            # only the home network and only a numeric address, so that a foreign page in the browser cannot pretend to be us
            if not known or not ipaddress.ip_address(self.client_address[0]).is_private:
                return self.reply(403, {"error": "Only available on your home network"})
            self.host = host
            fn()
        except Problem as e:
            self.reply(e.code, dict(e.extra, error=str(e)))
        except (BrokenPipeError, ConnectionError, socket.timeout):
            self.close_connection = True
        except OSError as e:
            self.reply(500, {"error": "Disk error: %s" % e})

    def on_get(self):
        url = urllib.parse.urlsplit(self.path)
        path, query = urllib.parse.unquote(url.path), urllib.parse.parse_qs(url.query)
        s = self.store
        agent = self.headers.get("User-Agent", "")
        if agent.startswith("StoreHAX/GL"):
            m = re.search(r"0x0?([0-9a-f]+)$", agent)
            fw = int(m.group(1), 16) if m else 0
            s.seen_console(
                self.client_address[0], "%x.%02x" % (fw >> 24, fw >> 16 & 0xFF) if fw >> 24 else ""
            )

        if path in PAGES:
            return self.send_disk(os.path.join(PANEL_DIR, PAGES[path] + ".html"), "text/html; charset=utf-8")
        if path in PAGE_PARTS:
            return self.send_disk(os.path.join(PANEL_DIR, path[1:]), PAGE_PARTS[path] + "; charset=utf-8")
        if path == "/api/start":
            return self.reply(200, self.start.view())
        if path == "/start.txt":
            return self.send_data(
                self.start.table(query.get("l", ["pl"])[0]).encode(), "text/plain; charset=utf-8"
            )
        if path == "/phone.sh":  # a server on a phone: the script and the package straight from this computer
            with open(os.path.join(BASE, "phone.sh"), encoding="utf-8", newline="") as f:
                here = "http://%s:%d/phone.zip" % (self.host.rsplit(":", 1)[0], self.server.server_address[1])
                return self.send_data(
                    re.sub(r'(?m)^SOURCE=.*$', 'SOURCE="%s"' % here, f.read().replace("\r", "")).encode(),
                    "text/plain; charset=utf-8",
                )
        if path == "/phone.zip":
            return self.send_data(phone_zip(), "application/zip")
        if path == "/api/files":
            return self.reply(200, {"entries": self.files.listing(query.get("where", [""])[0])})
        if path == "/api/jobs":
            return self.reply(200, {"ps4": self.control.active() == "store", "jobs": self.files.view()})
        if path == "/api/retro":
            return self.reply(200, self.retro.view())
        if path.startswith("/file/") and path[6:] in self.files.links:
            return self.send_disk(self.files.links[path[6:]][1], "application/octet-stream")
        if path.startswith("/from-ps4/") and os.path.isdir(BACK_DIR) and path[10:] in os.listdir(BACK_DIR):
            name = "attachment; filename*=UTF-8''" + urllib.parse.quote(path[10:])
            return self.send_disk(
                os.path.join(BACK_DIR, path[10:]),
                "application/octet-stream",
                extra=[("Content-Disposition", name)],
            )
        if path == "/qr.txt":
            rows = qr_code("http://%s/control" % self.host)
            return self.send_data("".join("".join(map(str, r)) + "\n" for r in rows).encode(), "text/plain")
        if path == "/api/qr":
            name = lan_ip() if self.host.startswith(("127.", "localhost")) else self.host.rsplit(":", 1)[0]
            address = "http://%s:%d/control" % (name, self.server.server_address[1])
            return self.reply(
                200, {"address": address, "code": ["".join(map(str, r)) for r in qr_code(address)]}
            )
        if path.startswith("/preview/"):
            return self.preview(path[9:])
        if path == "/api/control":
            seen = s.seen()
            films = [
                {
                    "id": i,
                    "title": f["title"],
                    "seconds": round(f["secs"]),
                    "why": f["why"],
                    "serial": f["series"],
                    "part": f["part"],
                    "at": seen.get(i, 0),
                    "last": seen.get(">" + i) is not None,
                }
                for i, f in s.films().items()
            ]
            return self.reply(200, dict(self.control.view(), movies=films, rescue=s.rescue.online()))
        if path == "/api/listen":
            return self.reply(200, s.listen.view())
        if path == "/outfit.woff2":
            return self.send_disk(os.path.join(PANEL_DIR, "outfit.woff2"), "font/woff2", 86400)
        if path == "/api/list":
            self.start.look()
            return self.reply(
                200,
                dict(
                    s.listing(),
                    newer=len(self.start.news()),
                    address="http://%s:%d" % (lan_ip(), self.server.server_address[1]),
                ),
            )
        if path == "/store.db":
            return self.send_data(s.db(self.host), "application/octet-stream")
        if path == "/api.php" and "db_check_hash" in query:
            return self.reply(200, {"hash": hashlib.md5(s.db(self.host)).hexdigest()})
        if path == "/movies.txt":
            rows = [
                "\t".join(
                    (i, "%.0f" % f["secs"], str(f["bytes"]), f["why"])
                    + ((f["series"], f["part"]) if "v" in query else ())
                    + (f["title"],)
                )
                for i, f in s.films().items()
            ]
            return self.send_data(
                "".join(r + "\n" for r in rows).encode("utf-8", "replace"), "text/plain; charset=utf-8"
            )
        if path.startswith("/film/"):
            film = s.film_open.get(
                path[6:]
            )  # one movie means thousands of requests: do not go through the folder every time
            if not film or not os.path.exists(film["path"]):
                s.film_open = s.films()
                film = s.film_open.get(path[6:])
            if film and not film["why"]:
                return self.send_disk(film["path"], "video/mp4")
        if path.startswith("/subs/"):
            film = s.film_open.get(path[6:]) or s.films().get(path[6:])
            text = subtitles(film["path"]) if film else None
            if text:
                return self.send_data(text, "text/plain; charset=utf-8")
        path = {"/wrzutnia.txt": "/update.txt", "/wrzutnia.pkg": "/update.pkg"}.get(
            path, path
        )  # Come2Store up to 1.40 asks under these names
        if path == "/update.txt":
            o = s.own()
            if o:
                return self.send_data(("%(version)s %(size)d %(md5)s\n" % o).encode(), "text/plain")
        if path == "/update.pkg" and s.own():
            return self.send_disk(OWN_PKG, "application/octet-stream")
        if path.startswith("/logs/") and path[6:] in [e["name"] for e in s.logs()]:
            return self.send_disk(os.path.join(LOG_DIR, path[6:]), "text/plain; charset=utf-8")
        if path.startswith("/icons/"):
            s.refresh()
            app = s.apps.get(path[7:])
            if app and app["icon"]:
                return self.send_data(app["icon"], app["itype"], 86400)
        if path.startswith("/pkg/"):
            s.refresh()
            app = next((a for a in s.apps.values() if a["rel"] == path[5:]), None)
            if app:
                return self.send_disk(app["path"], "application/octet-stream")
        raise Problem("No such page", 404)

    def on_post(self):
        url = urllib.parse.urlsplit(self.path)
        q = {k: v[0] for k, v in urllib.parse.parse_qs(url.query).items()}
        length = int(self.headers.get("Content-Length") or 0)
        # a header that a foreign page cannot send without the browser's consent
        if self.headers.get("X-Come2Store") != "1":
            self.close_connection = True
            raise Problem("Not allowed", 403)
        s = self.store
        if url.path == "/api/add":
            return self.upload(q, length)
        if url.path == "/api/files/upload":
            return self.upload_console(q, length)
        if url.path == "/api/retro/add":
            return self.upload_retro(q, length)
        if url.path == "/api/ps4/accept":
            return self.take_from_console(q.get("id", ""), length)
        if length > 8 << 20:
            self.close_connection = True
            raise Problem("The file is too large", 413)
        body = self.rfile.read(length)
        if url.path == "/api/cover":
            s.set_cover(q.get("id", ""), body)
            return self.reply(200, {"ok": True})
        if url.path == "/api/control/poll":
            return self.send_data(
                self.control.collect(q.get("app", ""), body[:4096]).encode(), "text/plain; charset=utf-8"
            )
        if url.path == "/api/ps4/rescue":
            return self.send_data(
                s.rescue.poll(body[:65536].decode("utf-8", "replace")).encode(), "text/plain; charset=utf-8"
            )
        if url.path.startswith(
            "/api/ps4/"
        ):  # the talk with Come2Store: description of the task, progress, result
            fn = {
                "task": lambda n, b: self.files.task(n),
                "progress": self.files.progress,
                "result": self.files.result,
            }.get(url.path[9:])
            if fn:
                return self.send_data(
                    (fn(q.get("id", ""), body.decode("utf-8", "replace")) or "").encode(),
                    "text/plain; charset=utf-8",
                )
        if url.path == "/api/start/console":
            return self.send_data(
                self.start.console(body[:65536].decode("utf-8", "replace")).encode(),
                "text/plain; charset=utf-8",
            )
        if url.path == "/api/watched":
            s.seen(body.decode("utf-8", "replace"))
            return self.reply(200, {"ok": True})
        if url.path == "/api/log":
            s.save_log(q.get("n", ""), body)
            return self.reply(200, {"ok": True})
        try:
            d = json.loads(body.decode("utf-8") or "{}")
            assert isinstance(d, dict)
        except (ValueError, AssertionError):
            raise Problem("Bad format")
        if url.path == "/api/rename":
            s.change(d)
        elif url.path == "/api/delete":
            s.remove_skipped(str(d["file"])) if "file" in d else s.remove(str(d.get("id", "")))
        elif url.path == "/api/files":
            try:
                return self.reply(200, self.change_files(d))
            except Problem as e:
                self.files.note((d.get("what"), d.get("where", "")), "refusal", str(e))
                raise
        elif url.path == "/api/jobs":
            self.files.stop(str(d.get("stop", "")))
        elif url.path == "/api/retro":
            if d.get("what") == "saves":
                return self.reply(200, {"found": self.retro.backup()})
            return self.reply(200, {"id": self.retro.send(str(d.get("console", "")), str(d.get("file", "")))})
        elif url.path == "/api/start":
            what, keys = d.get("what"), d.get("keys")
            if what == "download" and isinstance(keys, list):
                self.start.choose(keys[:24])
            elif what == "cancel":
                self.start.cancel(str(d.get("key", "")))
            elif what == "works":
                self.start.result(str(d.get("key", "")), d.get("result"))
            elif what == "check":
                self.start.look(now=True)
            else:
                raise Problem("Bad format")
        elif url.path == "/api/control":
            self.control.send(str(d.get("command", "")))
        elif url.path == "/api/listen":
            return self.reply(200, s.listen.order(d))
        elif url.path == "/api/hung":
            return self.reply(200, {"text": s.guard(d.get("what") == "close")})
        elif url.path == "/api/send-update":
            return self.reply(200, {"text": s.send_own()})
        elif url.path == "/api/link":
            s.add_link(str(d.get("url", "")), d.get("category"), str(d.get("desc", ""))[:2000])
        else:
            raise Problem("No such page", 404)
        self.reply(200, {"ok": True})

    def change_files(self, d):
        """A command from Come2Files: what to do with a thing lying on the PS4."""
        f, what = self.files, d.get("what")
        path = f.place(d.get("where", ""))
        name = path.rsplit("/", 1)[1]
        if what == "folder":
            f.ask("folder", f.child(path, d.get("name", "")))
        elif what == "rename":
            f.ask("rename", path, f.child(path.rsplit("/", 1)[0], d.get("name", "")))
        elif what == "delete":
            return {"id": f.work("Usuwam: " + name, "delete", path)}
        elif what == "copy":
            return {"id": f.work("Copying: " + name, "copy", path, f.child(d.get("target", ""), name))}
        elif what == "move":
            return {"id": f.work("Moving: " + name, "move", path, f.child(d.get("target", ""), name))}
        elif what == "send":
            return {"id": f.work("Downloading: " + name, "package" if d.get("folder") else "send", path)}
        elif what == "preview":
            if os.path.splitext(name)[1][1:].lower() not in PREVIEW:
                raise Problem("Can't preview this file. You can download it.")
            key = os.urandom(8).hex() + os.path.splitext(name)[1].lower()
            f.ask(
                "send", path, into=os.path.join(TMP_DIR, key)
            )  # outside the queue, so it does not wait for a long copy
            return {"preview": key}
        else:
            raise Problem("Unknown command")
        return {"ok": True}

    def receive(self, length, path):
        """The body of the request straight to a file."""
        if shutil.disk_usage(os.path.dirname(path)).free < length + (200 << 20):
            self.close_connection = True
            raise Problem("Not enough space on the PC", 507)
        left = length
        with open(path, "wb") as f:
            while left > 0:
                chunk = self.rfile.read(min(CHUNK, left))
                if not chunk:
                    raise ConnectionError("stopped")
                f.write(chunk)
                left -= len(chunk)
                keep_awake()

    def upload_console(self, q, length):
        """A file from the browser to the PS4: first here, then the console downloads it by itself."""
        try:
            target = self.files.child(q.get("where", ""), q.get("name", ""))
            self.files.need_store()
        except Problem:
            self.close_connection = True
            raise
        tmp, taken = os.path.join(TMP_DIR, os.urandom(6).hex() + ".file"), False
        try:
            self.receive(length, tmp)
            number = self.files.send(
                tmp, target, target.rsplit("/", 1)[1], q.get("replace") == "1", clean=tmp
            )
            taken = True
            self.reply(200, {"id": number})
        finally:
            if not taken and os.path.exists(tmp):
                os.remove(tmp)

    def upload_retro(self, q, length):
        try:
            target = self.retro.path(q.get("console", ""), q.get("name", ""))
        except Problem:
            self.close_connection = True
            raise
        tmp = os.path.join(TMP_DIR, os.urandom(6).hex() + ".file")
        try:
            self.receive(length, tmp)
            os.replace(tmp, target)
        finally:
            if os.path.exists(tmp):
                os.remove(tmp)
        self.reply(200, {"name": os.path.basename(target)})

    def preview(self, key):
        """A picture or a text from the console, for a moment. We choose the type, so a file cannot pretend to be a page."""
        if not re.fullmatch(r"[0-9a-f]{16}\.\w{1,5}", key) or not os.path.exists(os.path.join(TMP_DIR, key)):
            raise Problem("No such page", 404)
        self.send_disk(
            os.path.join(TMP_DIR, key),
            PREVIEW.get(key.rsplit(".", 1)[1], "text/plain; charset=utf-8"),
            extra=[("Content-Security-Policy", "sandbox")],
        )

    def take_from_console(self, number, length):
        try:
            job, target = self.files.incoming(number)
        except Problem:
            self.close_connection = True
            raise
        tmp = os.path.join(os.path.dirname(target), ".%s.part" % number)
        try:
            self.receive(length, tmp)
            if job["args"][0] == "package":
                try:
                    tar_to_zip(tmp, tmp + ".zip")
                    os.replace(tmp + ".zip", target)
                except (tarfile.TarError, zipfile.BadZipFile, EOFError) as e:
                    raise Problem("The archive from the console is damaged: %s" % e, 500)
                finally:
                    if os.path.exists(tmp + ".zip"):
                        os.remove(tmp + ".zip")
            else:
                os.replace(tmp, target)
            job["file"] = os.path.basename(target) if os.path.dirname(target) == BACK_DIR else ""
        finally:
            if os.path.exists(tmp):
                os.remove(tmp)
        self.reply(200, {"ok": True})

    def upload(self, q, length):
        tmp = os.path.join(TMP_DIR, os.urandom(6).hex() + ".pkg")
        try:
            self.receive(length, tmp)
            if read_pkg(tmp)[0].get("TITLE_ID") == OWN_ID:
                self.store.take_own(tmp)
                return self.reply(200, {"id": OWN_ID, "own": True})
            tid = self.store.ingest(tmp, q.get("name", "package.pkg"), q.get("cat"), q.get("replace") == "1")
            self.reply(200, {"id": tid})
        finally:
            if os.path.exists(tmp):
                os.remove(tmp)

    # -------------------------------------------- answers

    def reply(self, code, obj):
        self.send_data(
            json.dumps(obj, ensure_ascii=False).encode("utf-8"), "application/json; charset=utf-8", code=code
        )

    def head(self, code, ctype, length, cache=0, extra=()):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(length))
        self.send_header("Cache-Control", "max-age=%d" % cache if cache else "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("X-Frame-Options", "DENY")
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()

    def send_data(self, data, ctype, cache=0, code=200):
        self.head(code, ctype, len(data), cache)
        if self.command != "HEAD":
            self.wfile.write(data)

    def send_disk(self, path, ctype, cache=0, extra=()):
        with open(path, "rb") as f:
            st = os.fstat(f.fileno())
            size, tag = st.st_size, '"%x-%x"' % (
                st.st_size,
                st.st_mtime_ns,
            )  # version mark of the file: the console knows by it whether it may continue
            extra = [("ETag", tag), *extra]
            start, end = 0, size - 1
            m = re.fullmatch(r"bytes=(\d+)-(\d*)", self.headers.get("Range", "").strip())
            if m and self.headers.get("If-Range", tag) == tag:
                start = int(m.group(1))
                end = min(int(m.group(2)), end) if m.group(2) else end
                if start > end:
                    return self.head(416, ctype, 0, 0, [("Content-Range", "bytes */%d" % size)])
                self.head(
                    206,
                    ctype,
                    end - start + 1,
                    cache,
                    [("Content-Range", "bytes %d-%d/%d" % (start, end, size)), *extra],
                )
            else:
                self.head(200, ctype, size, cache, [("Accept-Ranges", "bytes"), *extra])
            if self.command == "HEAD":
                return
            f.seek(start)
            left = end - start + 1
            while left > 0:
                chunk = f.read(min(CHUNK, left))
                if not chunk:
                    break
                self.wfile.write(chunk)
                left -= len(chunk)
                keep_awake()


class Server(http.server.ThreadingHTTPServer):
    # on Windows "reuse" would silently let us take a port used by another program
    allow_reuse_address = os.name != "nt"
    daemon_threads = True


def lan_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("8.8.8.8", 80))  # sends nothing, only chooses the network card
        return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        s.close()


def phone_zip():
    """The program itself, without games and movies: the server's code and our two PS4 apps."""
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_STORED) as z:
        parts = [
            "parts/" + name
            for name in sorted(os.listdir(os.path.join(BASE, "parts")))
            if name.endswith(".py")
        ]
        for name in ["server.py", "start.json", "phone.sh", "rescue.bin", "listen.bin"] + parts:
            z.write(os.path.join(BASE, name), "Come2Store/server/" + name)
        for name in sorted(os.listdir(PANEL_DIR)):
            z.write(os.path.join(PANEL_DIR, name), "Come2Store/server/panel/" + name)
        for name in ("Come2Store.pkg", "pkg/Media/Come2Watch.pkg"):
            if os.path.isfile(os.path.join(DATA, name)):
                z.write(os.path.join(DATA, name), "Come2Store/data/" + name)
    return out.getvalue()


def main():
    ap = argparse.ArgumentParser(description="Come2Store: your own PS4 store")
    ap.add_argument("--port", type=int, default=8787)
    ap.add_argument("--no-browser", action="store_true", help="do not open the browser")
    ap.add_argument(
        "--bez-przegladarki", dest="no_browser", action="store_true", help=argparse.SUPPRESS
    )  # autostart shortcuts made up to 1.40
    args = ap.parse_args()
    for folder in (
        [TMP_DIR, COVER_DIR, FILM_DIR]
        + [os.path.join(RETRO_DIR, row[0]) for row in RETRO]
        + [os.path.join(PKG_DIR, c) for c in CATEGORIES]
    ):
        os.makedirs(folder, exist_ok=True)
    try:
        server = Server(("0.0.0.0", args.port), Handler)
    except OSError as e:
        sys.exit("Port %d is in use (%s).\nClose the old server window and start again." % (args.port, e))
    for name in os.listdir(TMP_DIR):  # leftovers of interrupted uploads
        os.remove(os.path.join(TMP_DIR, name))
    before = os.path.join(DATA, "Come2PS4.pkg")  # the name before version 1.26
    if os.path.exists(before) and not os.path.exists(OWN_PKG):
        os.replace(before, OWN_PKG)
    Handler.store = Store()
    Handler.store.refresh()
    Handler.retro = Retro(Handler.files, Handler.store)
    Handler.start = Start(Handler.store, Handler.control)
    address = "http://%s:%d" % (lan_ip(), args.port)
    line = "=" * 58
    print(
        "\n%s\n  COME2STORE is running\n\n  Control page (phone, PC) and the address for your PS4:\n\n      %s\n\n  Come2Control, the phone remote:\n\n      %s\n\n  Keep this window open. Stop: Ctrl+C\n%s\n"
        % (line, address, address + "/control", line)
    )
    if not args.no_browser:
        look = (
            (lambda url: subprocess.call(["termux-open-url", url.replace(lan_ip(), "127.0.0.1")]))
            if PHONE
            else webbrowser.open
        )
        threading.Timer(0.5, look, [address]).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("Stopped.")


if __name__ == "__main__":
    sys.stdout.reconfigure(line_buffering=True, errors="replace")
    main()
