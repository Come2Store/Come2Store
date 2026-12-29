# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Come2Start: picks apps for what you want to do and installs them."""

import json
import os
import re
import threading
import time
import urllib.error
import urllib.parse

from . import github
from .common import BASE, CATEGORIES, DATA, LOG_DIR, Problem, human_size, version_key
from .github import newest_asset


class Start:
    """Come2Start: a person says what they want to do, and we choose the apps, download them from their authors and tell the PS4 to install them.

    The list of apps is in start.json next to this file. A newer one comes from GitHub, so fixing the list needs no new release.
    The PS4 comes by itself for what it has to do (console), because nothing can connect to the console from outside.
    """

    FILE = os.path.join(BASE, "start.json")
    NEW_FILE = os.path.join(DATA, "start-list.json")  # a newer list from GitHub
    SAVE = os.path.join(DATA, "start.json")  # what was chosen, what works, the authors' versions
    REPO = "Come2Store/Come2Store"
    LIST_URL = "https://raw.githubusercontent.com/" + REPO + "/main/server/start.json"
    ISSUES = "https://github.com/" + REPO + "/issues/new"
    NET = True  # the tests switch off asking GitHub
    EVERY = 6 * 3600  # GitHub allows 60 questions an hour, so we ask rarely
    FOLDER = re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]{0,31}(/[A-Za-z0-9][A-Za-z0-9_-]{0,31}){0,3}")
    LOW = 20 << 30  # below this many bytes we say the PS4 is running out of space

    def __init__(self, store, control):
        self.store, self.control = store, control
        self.cond = threading.Condition(threading.RLock())
        self.queue = []  # keys to download, one after another
        self.now = None  # what is being downloaded: (key, job)
        self.errors = {}  # key -> why it failed
        self.ps4 = None  # the console's last report
        self.looking = False
        self.data = {"wants": {}, "tid": {}, "results": {}, "versions": {}, "when": 0.0}
        try:
            with open(self.SAVE, encoding="utf-8") as f:
                old = json.load(f)
            self.data.update({k: old[k] for k in self.data if type(old.get(k)) is type(self.data[k])})
        except (OSError, ValueError, AttributeError):
            pass
        self.list = self.read(self.FILE)
        newer = self.read(self.NEW_FILE)
        if newer and newer["version"] > self.list["version"]:
            self.list = newer
        threading.Thread(target=self.work, daemon=True).start()

    # ------------------------------------------------ list of apps

    @classmethod
    def read(cls, path):
        try:
            with open(path, encoding="utf-8") as f:
                return cls.valid(json.load(f))
        except (OSError, ValueError):
            return None

    @classmethod
    def valid(cls, d):
        """The list may come from the network, so we let through only what we know. A bad entry means ValueError for the whole list."""

        def text(v):
            if not isinstance(v, dict) or not all(
                isinstance(v.get(k), str) and len(v[k]) <= 200 and not re.search(r"[\t\r\n]", v[k])
                for k in ("en", "pl")
            ):
                raise ValueError("text")
            return {"en": v["en"], "pl": v["pl"]}

        def match(pattern, v):
            if not isinstance(v, str) or not re.fullmatch(pattern, v):
                raise ValueError("field %r" % (v,))
            return v

        try:
            goals = [
                {"key": match(r"[a-z0-9]{1,15}", g["key"]), "name": text(g["name"]), "desc": text(g["desc"])}
                for g in d["goals"]
            ]
            apps = [
                {
                    "key": match(r"[a-z0-9]{1,20}", a["key"]),
                    "id": match(r"([A-Z]{4}\d{5})?", a["id"]),
                    "name": match(r"[\w .+-]{1,40}", a["name"]),
                    "source": match(r"([\w-][\w.-]*/[\w-][\w.-]*)?", a["source"]),
                    "kind": match("|".join(CATEGORIES), a["kind"]),
                    "goals": [match("|".join(g["key"] for g in goals), c) for c in a["goals"]],
                    "folders": [match(cls.FOLDER.pattern, f) for f in a["folders"]],
                    "works": {
                        match(r"\d{1,2}\.\d\d", k): match("yes|likely|no", v) for k, v in a["works"].items()
                    },
                    "author": [match(r"\*|\d{1,2}\.\d\d", v) for v in a["author"]],
                    "desc": text(a["desc"]),
                    "note": text(a["note"]),
                }
                for a in d["apps"]
            ]
            if (
                not isinstance(d["version"], int)
                or not 0 < len(goals) <= 6
                or not 0 < len(apps) <= 24
                or len({a["key"] for a in apps}) < len(apps)
            ):
                raise ValueError("list")
            return {"version": d["version"], "goals": goals, "apps": apps}
        except (KeyError, TypeError, AttributeError) as e:
            raise ValueError("list: %r" % e)

    def entry(self, key):
        for e in self.list["apps"]:
            if e["key"] == key:
                return e
        raise Problem("This app is not on the list", 404)

    def app(self, e):
        """The package of this app in our store, or None."""
        return self.store.apps.get(e["id"] or self.data["tid"].get(e["key"], ""))

    def save(self):
        with open(self.SAVE + ".new", "w", encoding="utf-8") as f:
            json.dump(self.data, f, ensure_ascii=False, indent=1)
        os.replace(self.SAVE + ".new", self.SAVE)

    # ------------------------------------------------ newer versions from the authors

    def repo(self, app):
        """The GitHub project this package comes from."""
        m = self.store.meta.get(app["id"], {})
        return m.get("source") or next((e["source"] for e in self.list["apps"] if e["id"] == app["id"]), "")

    def newer(self, app):
        """The label of a newer release from the author, or None. Numbers in packages can differ from those on GitHub, so numbers alone are not enough."""
        v = self.data["versions"].get(self.repo(app))
        if not v:
            return None
        mine = self.store.meta.get(app["id"], {}).get("release")
        if mine:
            return v["release"] if mine != v["release"] else None
        # a package added by hand: the same size means the same file
        if v["bytes"] == app["bytes"]:
            return None
        # newer means a higher number (v04.20 is more than 4.19), or released when we already had ours
        higher = re.fullmatch(r"v?\d+(\.\d+)+", v["release"]) and version_key(v["release"]) > version_key(
            app["version"]
        )
        return v["release"] if higher or v["when"] > app["mtime"] else None

    def news(self):
        with self.store.lock:
            self.store.refresh()
            apps = list(self.store.apps.values())
        return [
            {"id": a["id"], "name": a["name"], "version": a["version"], "latest": n}
            for a in apps
            for n in [self.newer(a)]
            if n
        ]

    def look(self, now=False):
        """Asks GitHub for newer releases and a newer list. In the background, at most once per EVERY."""
        with self.cond:
            if not self.NET or self.looking or time.time() - self.data["when"] < (600 if now else self.EVERY):
                return
            self.looking, self.data["when"] = True, time.time()
        threading.Thread(target=self.look_job, daemon=True).start()

    def look_job(self):
        try:
            try:
                with github.open_url(self.LIST_URL) as r:
                    fresh = self.valid(json.loads(r.read(1 << 20).decode("utf-8")))
                if fresh["version"] > self.list["version"]:
                    with open(self.NEW_FILE, "w", encoding="utf-8") as f:
                        json.dump(fresh, f, ensure_ascii=False)
                    self.list = fresh
            except (OSError, ValueError):
                pass  # the list we have stays
            with self.store.lock:
                self.store.refresh()
                repos = {r for r in map(self.repo, self.store.apps.values()) if r}
            for repo in sorted(repos):
                try:
                    a = newest_asset(repo)
                except urllib.error.HTTPError as e:
                    if e.code in (403, 429):
                        break  # the limit is used up: the rest next time
                    continue
                except (OSError, ValueError, KeyError, TypeError):
                    continue
                if a:
                    self.data["versions"][repo] = {
                        "release": a["release"],
                        "bytes": a["size"],
                        "when": a["when"],
                    }
        finally:
            with self.cond:
                self.looking = False
                self.save()

    # ------------------------------------------------ downloading and the queue for the PS4

    def choose(self, keys):
        picked = [self.entry(str(k)) for k in keys]
        with self.store.lock:
            self.store.refresh()
            for app in filter(None, map(self.app, picked)):
                if app["hidden"]:  # the PS4 would not see a hidden one
                    self.store.change({"id": app["id"], "hidden": False})
        with self.cond:
            for e in picked:
                key, app = e["key"], self.app(e)
                self.errors.pop(key, None)
                if app and not self.newer(app):
                    self.data["wants"].setdefault(app["id"], 0)
                elif not e["source"]:
                    self.errors[key] = (
                        "It isn't in your store. Add %s.pkg, it comes in the Come2Store zip." % e["name"]
                    )
                elif key not in self.queue and (self.now or ("",))[0] != key:
                    self.queue.append(key)
            self.save()
            self.cond.notify_all()
        self.poke()

    def cancel(self, key):
        e = self.entry(key)
        with self.cond:
            if key in self.queue:
                self.queue.remove(key)
            app = self.app(e)
            if app:
                self.data["wants"].pop(app["id"], None)
            self.errors.pop(key, None)
            self.save()

    def poke(self):
        """Come2Store is running on the PS4: let it ask right away what to do. When it is not, it will ask by itself after starting."""
        if self.control.active() == "store":
            self.control.order("store", "waiting")

    def work(self):
        while True:
            with self.cond:
                while not self.queue:
                    self.cond.wait()
                key = self.queue.pop(0)
                try:
                    e = self.entry(key)
                except Problem:
                    continue
                job = self.store.new_job(e["name"])
                self.now = (key, job)
            again = self.app(e) is not None
            url = "https://github.com/" + e["source"]
            self.store.run_link(job, urllib.parse.urlsplit(url), url, e["kind"], "")
            with self.cond:
                self.now = None
                if job["state"] == "ok":
                    self.data["tid"][key] = job["tid"]
                    self.data["wants"][job["tid"]] = int(again)
                else:
                    self.errors[key] = job["text"]
                self.save()
            self.poke()

    def console(self, text):
        """The talk with the PS4. It says what it has and what it has finished, and we say which folders to create and what to install."""
        seen = {"at": time.time(), "free": 0, "total": 0, "have": set(), "folders": {}}
        with self.cond:
            before = dict(self.data["wants"])
            for row in text.splitlines():
                p = row.split("\t")
                if p[0] in ("free", "total") and len(p) == 2 and p[1].isdigit():
                    seen[p[0]] = int(p[1])
                elif p[0] == "have" and len(p) == 2:
                    seen["have"].add(p[1])
                elif p[0] == "folder" and len(p) == 3:
                    seen["folders"][p[1]] = p[2] == "1"
                elif p[0] in ("finished", "error") and len(p) >= 2:
                    self.data["wants"].pop(p[1], None)
                    key = next(
                        (e["key"] for e in self.list["apps"] if (self.app(e) or {}).get("id") == p[1]), None
                    )
                    if p[0] == "error" and key:
                        self.errors[key] = p[2][:200] if len(p) > 2 else ""
            self.ps4 = seen
            if before != self.data["wants"]:
                self.save()
            rows = ["F\t" + f for f in self.folders()] + ["W\t%s\t%d" % w for w in self.data["wants"].items()]
        return "".join(r + "\n" for r in rows)

    def folders(self):
        return sorted(
            {f for e in self.list["apps"] for f in e["folders"]}
        )  # in order: first the folder, then its subfolders

    # ------------------------------------------------ view for the phone and for the PS4

    def mark(self, e, fw):
        """What we know about this app on this firmware. Only what someone has really checked."""
        mine = self.data["results"].get(e["key"], {})
        if fw and mine.get("fw") == fw:
            return "yours-" + mine["result"]
        if fw in e["works"]:
            return e["works"][fw]
        if "*" in e["author"] or fw in e["author"]:
            return "author"
        if self.since(e, fw):
            return "since"
        return "other" if e["author"] else "none"

    @staticmethod
    def since(e, fw):
        """The firmware it was checked on, not newer than the one on the console. The PS4 runs programs made for an older system,
        so it should work on a newer one too. That is an assumption, so we do not write "works on" that newer one.
        """
        tested = [v for v in e["author"] if v != "*"] + [v for v, how in e["works"].items() if how == "yes"]
        if not fw:
            return min(tested, key=version_key, default="")
        return max((v for v in tested if version_key(v) <= version_key(fw)), key=version_key, default="")

    def rows(self):
        fw = (self.store.console or {}).get("fw", "")
        with self.store.lock:
            self.store.refresh()
        out = []
        with self.cond:
            for e in self.list["apps"]:
                key, app, part = e["key"], self.app(e), 0
                newer = self.newer(app) if app else None
                if self.now and self.now[0] == key:
                    job = self.now[1]
                    state, part = "downloading", int(100 * job["done"] / job["total"]) if job["total"] else 0
                elif key in self.queue:
                    state = "queue"
                elif key in self.errors:
                    state = "error"
                elif app and app["id"] in self.data["wants"]:
                    state = "waiting"
                else:
                    state = "latest" if newer else "present" if app else "missing"
                out.append(
                    dict(
                        e,
                        id=app["id"] if app else e["id"],
                        state=state,
                        percent=part,
                        latest=newer or "",
                        error=self.errors.get(key, ""),
                        mark=self.mark(e, fw),
                        since=self.since(e, fw),
                        mine=self.data["results"].get(key, {}).get("result", ""),
                        version=app["version"] if app else "",
                        on_ps4=bool(self.ps4) and (app["id"] if app else e["id"]) in self.ps4["have"],
                    )
                )
        return fw, out

    def view(self):
        self.look()
        fw, rows = self.rows()
        return {
            "fw": fw,
            "ps4": self.control.active() == "store",
            "goals": self.list["goals"],
            "apps": rows,
            "newer": self.news(),
            "checkup": self.checkup(),
            "looking": self.looking,
            "report": self.ISSUES,
        }

    def table(self, lang):
        """The same for the PS4 screen: lines with tabs, because C reads them without a JSON library."""
        fw, rows = self.rows()
        lang = "en" if lang == "en" else "pl"
        out = ["S\t%s" % fw] + [
            "C\t%s\t%s\t%s" % (g["key"], g["name"][lang], g["desc"][lang]) for g in self.list["goals"]
        ]
        for e in rows:
            out.append(
                "\t".join(
                    (
                        "A",
                        e["key"],
                        e["id"] or "-",
                        ",".join(e["goals"]) or "-",
                        e["mark"],
                        (e["since"] if e["mark"] == "since" else ", ".join(e["author"])) or "-",
                        e["state"],
                        str(e["percent"]),
                        e["name"],
                        e["desc"][lang],
                        e["note"][lang] or "-",
                        re.sub(r"\s+", " ", e["error"]) or "-",
                    )
                )
            )
        return "".join(r + "\n" for r in out)

    def result(self, key, value):
        """A person says whether the app works for them."""
        e = self.entry(key)
        if value not in ("yes", "no", ""):
            raise Problem("Bad format")
        with self.cond:
            self.data["results"].pop(key, None)
            if value:
                app = self.app(e)
                self.data["results"][key] = {
                    "result": value,
                    "fw": (self.store.console or {}).get("fw", ""),
                    "version": app["version"] if app else "",
                }
            self.save()

    def checkup(self):
        """A checkup of the console. ok: True fine, False something to do, None unknown or only a reminder."""
        out, ps4 = [], self.ps4

        def add(ok, title, text):
            out.append({"ok": ok, "title": title, "text": text})

        on = self.control.active() == "store"
        add(
            True if on else None,
            "PS4 connection",
            (
                "Come2Store is running on the console."
                if on
                else "Open Come2Store on the PS4 to check the rest."
            ),
        )
        if self.store.rescue.online():
            add(True, "Come2Rescue", "Running in the background, so you can close a frozen app from here.")
        else:
            try:
                with open(
                    os.path.join(LOG_DIR, "GoldHEN-payloads.ini.txt"), encoding="utf-8", errors="replace"
                ) as f:
                    auto = re.search(r"(?m)^\S*come2(?:rescue|ps4-straznik)\.bin\s*=\s*1\s*$", f.read())
            except OSError:
                auto = None
            add(
                None if auto else False,
                "Come2Rescue",
                (
                    "It is in AutoRun but not answering now. Restart the PS4 and load GoldHEN."
                    if auto
                    else "Not running. Turn it on on the PS4: GoldHEN, Utilities, Payloader LaunchPad, come2rescue.bin. Square adds it to AutoRun."
                ),
            )
        if ps4 and ps4["folders"]:
            bad = [f for f, there in ps4["folders"].items() if not there]
            add(
                not bad,
                "App folders",
                (
                    "Missing: %s. Open Come2Store again and I'll try to create them." % ", ".join(bad)
                    if bad
                    else "All there. Without them some apps stay on a black screen."
                ),
            )
        if ps4 and ps4["total"]:
            low = ps4["free"] < self.LOW
            add(
                not low,
                "Disk space",
                (
                    "Low: %s of %s. Delete something before you install a big game."
                    if low
                    else "%s free of %s."
                )
                % (human_size(ps4["free"]), human_size(ps4["total"])),
            )
        add(
            None,
            "System updates",
            "I can't check this one. Turn off automatic update downloads in the PS4 settings, because a new firmware can take GoldHEN away.",
        )
        return out
