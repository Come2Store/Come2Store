# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Come2Files: files on the PS4 from the phone and the computer."""

import os
import re
import shutil
import tarfile
import threading
import time
import unicodedata
import zipfile

from .common import BACK_DIR, CHUNK, LOG_DIR, Problem


class Files:
    """Come2Files: files on the PS4. The Come2Store app moves them (apps/store/src/files.c), we give it the tasks.

    Short ones (list, folder, rename): the browser waits for the result.
    Long ones (upload, download, copy, delete): go in order, one at a time, and have a progress bar."""

    PLACE = re.compile(r"/(data|usb[0-7])((/[^/\x00-\x1f\x7f]{1,240})*)")
    WAIT = 12  # we wait this long for a short task
    SILENCE = 25  # this much silence during a long one and we take Come2Store as closed

    def __init__(self, control):
        self.control = control
        self.cond = threading.Condition()
        self.jobs = {}  # number -> task
        self.order = []  # numbers of long jobs, from the oldest
        self.changed = 0  # when a long job last finished
        self.links = {}  # random key -> a file on the computer that the console may download

    # ---------------------------------------- the browser's side

    @classmethod
    def place(cls, path):
        """A path on the PS4 from the browser. The console checks it once more in its own way."""
        path = str(path)
        m = cls.PLACE.fullmatch(path)
        if (
            not m
            or any(part in (".", "..") for part in path.split("/"))
            or len(path.encode("utf-8", "replace")) > 700
        ):
            raise Problem("Bad path or name")
        return path

    @classmethod
    def child(cls, folder, name):
        name = unicodedata.normalize("NFC", str(name)).strip()
        if not name or "/" in name or "\\" in name:
            raise Problem("Enter a name without slashes")
        return cls.place(cls.place(folder) + "/" + name)

    def need_store(self):
        if self.control.active() != "store":
            raise Problem("Open Come2Store on the PS4.", 409, closed=True)

    def new(self, args, title=""):
        job = {
            "id": os.urandom(5).hex(),
            "args": args,
            "title": title,
            "state": "waiting",
            "finished": 0,
            "total": 0,
            "text": "",
            "rows": [],
            "at": time.time(),
            "stop": False,
            "pause": False,
            "clean": None,
            "file": "",
            "target": None,
        }
        self.jobs[job["id"]] = job
        return job

    def ask(self, *args, into=None):
        """A short task. Returns the lines of the answer."""
        self.need_store()
        with self.cond:
            job = self.new(args)
            job["target"] = into
        self.control.order("store", "file " + job["id"])
        until = time.time() + (self.WAIT if not into else 60)
        with self.cond:
            while job["state"] in ("waiting", "running") and time.time() < until:
                self.cond.wait(until - time.time())
            self.jobs.pop(job["id"], None)
        if job["state"] == "done":
            return job["rows"]
        raise Problem(
            job["text"] or "The PS4 did not answer. Check that it has Come2Store 1.27 or newer.",
            409 if job["text"] else 504,
        )

    def listing(self, folder):
        rows = self.ask("list", self.place(folder)) if folder else self.ask("disks")
        out = []
        for row in rows:
            part = row.split("\t", 3)
            if len(part) == 4 and part[0] in "df":
                out.append(
                    {"name": part[3], "folder": part[0] == "d", "size": int(part[1]), "when": int(part[2])}
                )
        out.sort(key=lambda e: (not e["folder"], e["name"].lower()))
        return out

    def work(self, title, *args, clean=None, into=None):
        """A long job: joins the queue."""
        self.need_store()
        with self.cond:
            if sum(self.jobs[i]["state"] in ("waiting", "running") for i in self.order) >= 400:
                raise Problem("Too many things at once. Wait for something to finish.", 429)
            job = self.new(args, title)
            job["clean"], job["target"] = clean, into
            self.order.append(job["id"])
        self.pump()
        return job["id"]

    def pump(self):
        """Watches the queue: ends a job that went silent and sends the next one to the console."""
        start = None
        with self.cond:
            now, running = time.time(), [
                self.jobs[i] for i in self.order if self.jobs[i]["state"] == "running"
            ]
            for job in running:
                if now - job["at"] > self.SILENCE:
                    self.finish(job, "error", "Come2Store stopped responding. It was probably closed.")
            if not any(j["state"] == "running" for j in running):
                start = next((self.jobs[i] for i in self.order if self.jobs[i]["state"] == "waiting"), None)
                if start and self.control.active() != "store":
                    start = None  # it waits until someone opens the store
                if start:
                    start["state"], start["at"] = "running", now
            for old in [i for i in self.order if self.jobs[i]["state"] not in ("waiting", "running")][:-12]:
                self.order.remove(old)
                del self.jobs[old]
        if start:
            self.control.order("store", "job " + start["id"])

    def finish(self, job, state, text=""):
        job["state"], job["text"], job["at"] = state, text, time.time()
        self.changed = time.time()
        if job["id"] in self.order:  # on_post notes short jobs, only when they fail
            self.note(job["args"], state, text)
        for key in [k for k, v in self.links.items() if v[0] == job["id"]]:
            del self.links[key]
        if job["clean"]:
            try:
                os.remove(job["clean"])
            except OSError:
                pass
        self.cond.notify_all()

    @staticmethod
    def note(args, state, text=""):
        """The log: data/logs/Come2Files.log. It shows why something failed, also the next day."""
        path = os.path.join(LOG_DIR, "Come2Files.log")
        try:
            os.makedirs(LOG_DIR, exist_ok=True)
            if os.path.exists(path) and os.path.getsize(path) > 300_000:
                os.replace(path, path[:-4] + "-previous.log")
            what = " ".join(str(a) for a in args[:3] if not str(a).startswith("/file/"))
            with open(path, "a", encoding="utf-8") as f:
                f.write(
                    "%s %s: %s%s\n"
                    % (time.strftime("%Y-%m-%d %H:%M:%S"), what, state, " (%s)" % text if text else "")
                )
        except OSError:
            pass

    def view(self):
        self.pump()
        with self.cond:
            return [
                dict(
                    {k: j[k] for k in ("id", "title", "state", "pause", "finished", "total", "text", "file")},
                    ago=int(time.time() - j["at"]),
                )
                for j in (self.jobs[i] for i in self.order)
            ]

    def stop(self, number):
        with self.cond:
            job = self.jobs.get(number)
            if job and job["state"] == "waiting":
                self.finish(job, "stopped")
            elif job and job["state"] == "running":
                job["stop"] = True
        self.pump()

    def send(self, local, target, title, replace=False, clean=None):
        """A file from the computer to the console."""
        key, size = os.urandom(12).hex(), os.path.getsize(local)
        number = self.work(
            title, "upload", target, str(size), "/file/" + key, "1" if replace else "0", clean=clean
        )
        with self.cond:
            job = self.jobs.get(number)
            if job and job["state"] in ("waiting", "running"):
                self.links[key] = (number, local)
                job["total"] = size
        return number

    # ---------------------------------------- the console's side

    def job(self, number):
        job = self.jobs.get(number)
        if not job or job["state"] not in ("waiting", "running"):
            raise Problem("No such task", 404)
        job["at"] = time.time()
        return job

    def task(self, number):
        with self.cond:
            job = self.job(number)
            job["state"] = "running"
            args = job["args"]
        if args[0] == "upload":  # send() adds the key of the file a moment after it joins the queue
            for _ in range(50):
                if args[3][6:] in self.links:
                    break
                time.sleep(0.02)
        if args[0] in ("send", "package"):
            args = args + ("/api/ps4/accept?id=" + number,)
        return "\n".join(args) + "\n"

    def progress(self, number, body):
        with self.cond:
            job = self.job(number)
            job["pause"] = body.endswith(" pause")  # the PS4 menu is open, so writing stands still
            m = re.match(r"(\d{1,18}) (\d{1,18})", body)
            if m:
                job["finished"], job["total"] = int(m.group(1)), max(int(m.group(2)), job["total"])
            return "stop" if job["stop"] else ""

    def result(self, number, body):
        head, _nl, rest = body.partition("\n")
        with self.cond:
            job = self.job(number)
            job["rows"] = rest.split("\n")[:-1]
            if head == "ok":
                job["finished"] = job["total"]
                self.finish(job, "done")
            else:
                self.finish(
                    job,
                    "stopped" if job["stop"] else "error",
                    head.partition("\t")[2][:200] or "It didn't work",
                )
        self.pump()

    def incoming(self, number):
        """A file from the console: the name it gets on the computer."""
        with self.cond:
            job = self.job(number)
            if job["args"][0] not in ("send", "package"):
                raise Problem("No such task", 404)
        if job["target"]:
            return job, job["target"]
        name = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", job["args"][1].rsplit("/", 1)[1]).rstrip(" .") or "file"
        if re.fullmatch(r"(?i)(con|prn|aux|nul|com\d|lpt\d)(\..*)?", name):
            name = "_" + name
        base, ext = os.path.splitext(name)
        if job["args"][0] == "package":
            base, ext, name = name, ".zip", name + ".zip"
        os.makedirs(BACK_DIR, exist_ok=True)
        for n in range(1, 1000):
            if not os.path.exists(os.path.join(BACK_DIR, name)):
                break
            name = "%s (%d)%s" % (base, n + 1, ext)
        return job, os.path.join(BACK_DIR, name)


def tar_to_zip(tar, target):
    """A folder from the console comes as .tar, but every Windows opens a .zip."""
    with tarfile.open(tar) as src, zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as out:
        for m in src:
            if m.isdir():
                out.writestr(zipfile.ZipInfo(m.name.rstrip("/") + "/"), b"")
            elif m.isreg():
                info = zipfile.ZipInfo(m.name)
                info.compress_type = zipfile.ZIP_DEFLATED
                with src.extractfile(m) as f, out.open(info, "w", force_zip64=m.size >= 1 << 31) as t:
                    shutil.copyfileobj(f, t, CHUNK)
