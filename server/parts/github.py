# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Downloading from the internet and finding the newest package of a project on GitHub."""

import datetime
import json
import os
import re
import shutil
import ssl
import subprocess
import tempfile
import urllib.error
import urllib.request


def pick_asset(releases):
    """The newest stable release with a PS4 package or, when there is none, a test one."""
    for pre in (False, True):
        for rel in releases:
            if rel.get("draft") or bool(rel.get("prerelease")) != pre:
                continue
            pkgs = [
                a
                for a in rel.get("assets", [])
                if a["name"].lower().endswith(".pkg") and "ps5" not in a["name"].lower()
            ]
            if pkgs:
                return sorted(pkgs, key=lambda a: "ps4" not in a["name"].lower())[0]
    return None


def newest_asset(repo):
    """The newest package of a GitHub project. We note which release it is and when it came out."""
    with open_url("https://api.github.com/repos/%s/releases?per_page=10" % repo) as r:
        releases = json.loads(r.read().decode("utf-8"))
    asset = pick_asset(releases)
    if asset:
        rel = next(rel for rel in releases if any(a is asset for a in rel.get("assets", [])))
        day = (
            datetime.datetime.strptime(rel["published_at"], "%Y-%m-%dT%H:%M:%SZ")
            if rel.get("published_at")
            else datetime.datetime(1970, 1, 1)
        )
        asset.update(
            release=str(rel.get("tag_name", ""))[:60],
            when=day.replace(tzinfo=datetime.timezone.utc).timestamp(),
        )
    return asset


class CurlStream:
    """Downloading through curl from Windows. It checks certificates the way Windows does, so it also works when Python has old ones."""

    def __init__(self, url):
        system = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "curl.exe")
        exe = system if os.path.isfile(system) else shutil.which("curl")
        if not exe:
            raise OSError("Python has outdated certificates and curl is missing. Install a newer Python.")
        self.err = tempfile.TemporaryFile()
        self.p = subprocess.Popen(
            [
                exe,
                "--fail",
                "--location",
                "--silent",
                "--show-error",
                "--proto",
                "=https",
                "--proto-redir",
                "=https",
                "--connect-timeout",
                "20",
                "--speed-limit",
                "1000",
                "--speed-time",
                "40",
                "-A",
                "come2store",
                "--",
                url,
            ],
            stdout=subprocess.PIPE,
            stderr=self.err,
            stdin=subprocess.DEVNULL,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )

    def read(self, n=-1):
        data = self.p.stdout.read(n)
        if (n < 0 or not data) and self.p.wait() != 0:
            self.err.seek(0)
            text = self.err.read().decode("utf-8", "replace").strip()
            m = re.search(r"error: (\d{3})", text)
            if m:
                raise urllib.error.HTTPError("", int(m.group(1)), text, None, None)
            raise OSError(text or "curl: error %d" % self.p.returncode)
        return data

    def __enter__(self):
        return self

    def __exit__(self, *_a):
        if self.p.poll() is None:
            self.p.kill()
        self.p.stdout.close()
        self.p.wait()
        self.err.close()


def open_url(url):
    req = urllib.request.Request(url, headers={"User-Agent": "come2store"})
    try:
        r = urllib.request.urlopen(req, timeout=40)
        r.total = int(r.headers.get("Content-Length") or 0)
        return r
    except urllib.error.HTTPError:
        raise
    except urllib.error.URLError as e:
        if isinstance(e.reason, ssl.SSLError):
            return CurlStream(url)
        raise
