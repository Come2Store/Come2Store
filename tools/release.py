#!/usr/bin/env python3
# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""A release for people. The simplest way: click RELEASE.bat.

    py tools/release.py             checks everything, asks and sends. GitHub publishes the release by itself.
    py tools/release.py --desc      shows the release description with "what's new" and sends nothing
    py tools/release.py --package   makes the release files in tools/local/release

"What's new" comes from CHANGELOG.md, and the rest of the description from .github/release.md.
The PS4 packages (.pkg) are too big for the ordinary git history, so they go to a separate branch "packages", always only the latest ones.
Then a tag, e.g. v1.35, starts .github/workflows/release.yml.
"""

import glob
import os
import re
import shutil
import subprocess
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "tools", "local", "release")
PKG = {"Come2Store.pkg": "data/Come2Store.pkg", "Come2Watch.pkg": "data/pkg/Media/Come2Watch.pkg"}
# only these files go to the zip, so your games and movies from data/ never do
FILES = [
    "start.bat",
    "AUTOSTART.bat",
    "README.md",
    "CHANGELOG.md",
    "LICENSE",
    "NOTICE.txt",
    "THIRD-PARTY-LICENSES.txt",
    "server/server.py",
    "server/start.json",
    "server/autostart.ps1",
    "server/phone.sh",
    "server/rescue.bin",
    "server/listen.bin",
    "data/README.txt",
]


class Stop(Exception):
    pass


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as f:
        return f.read()


def git(*args, **kw):
    # bytes, not text: Windows would change line ends and break the file names in "mktree"
    r = subprocess.run(
        ["git", "-C", ROOT] + list(args),
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        input=kw.get("input", "").encode() or None,
    )
    if r.returncode:
        raise Stop("git %s: %s" % (args[0], (r.stderr or r.stdout).decode("utf-8", "replace").strip()))
    return r.stdout.decode("utf-8", "replace").strip()


def make_version(app):
    """'01.34' from the Makefile is 1.34 for people."""
    return re.sub(
        r"^0", "", re.search(r"^VERSION\s*:=\s*(\S+)", read("apps/%s/Makefile" % app), re.M).group(1)
    )


def news(version, text=None):
    """The list from CHANGELOG.md. If it is missing, the release stops."""
    part = re.search(
        r"^## %s\s*$(.*?)(?=^## |\Z)" % re.escape(version),
        read("CHANGELOG.md") if text is None else text,
        re.M | re.S,
    )
    if not part or "- " not in part.group(1):
        raise Stop('CHANGELOG.md has no list under "## %s". Write what is new.' % version)
    return part.group(1).strip()


def repo():
    if os.environ.get("GITHUB_REPOSITORY"):
        return os.environ["GITHUB_REPOSITORY"]
    m = re.search(r"github\.com[:/]([^/]+/[^/\s]+?)(?:\.git)?$", git("remote", "get-url", "origin"))
    if not m:
        raise Stop("I do not know the address of the repository on GitHub.")
    return m.group(1)


def notes(version, where):
    return read(".github/release.md").replace("{NEWS}", news(version)).replace("{REPO}", where)


def discord(version, where):
    """A ready text for Discord. A message is limited to 2000 characters."""
    t = (
        "**Come2Store %s is out**\nRun your PS4 from your phone: movies, remote, pkg store, files and Bluetooth headphones. Free, for GoldHEN.\n\n%s\n\n"
        % (version, news(version))
    )
    return (
        t[:1700]
        + "Tell me your firmware if you try it, also when it just works!\n<https://github.com/%s/releases/latest>\n"
        % where
    )


def check_packages():
    """The packages must have the same version as the code, because it is easy to forget to build."""
    sys.dont_write_bytecode = True
    sys.path.insert(0, os.path.join(ROOT, "server"))
    import server

    for (name, path), app in zip(PKG.items(), ("store", "watch")):
        if not os.path.isfile(os.path.join(ROOT, path)):
            raise Stop("%s is missing. First build the apps: BUILD.bat" % path)
        have = re.sub(r"^0", "", server.read_pkg(os.path.join(ROOT, path))[0].get("APP_VER", "?"))
        if have != make_version(app):
            raise Stop(
                "%s is version %s, but the code says %s. Build again: BUILD.bat"
                % (name, have, make_version(app))
            )


def pack():
    check_packages()
    os.makedirs(OUT, exist_ok=True)
    os.chdir(ROOT)
    files = (
        FILES
        + sorted(PKG.values())
        + sorted(glob.glob("server/parts/*.py"))
        + sorted(glob.glob("server/panel/*"))
        + sorted(p for p in glob.glob("docs/images/*.png") if "social" not in p)
    )
    with zipfile.ZipFile(os.path.join(OUT, "Come2Store.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        for p in files:
            z.write(p, "Come2Store/" + p.replace("\\", "/"))
        z.write(
            PKG["Come2Store.pkg"], "Come2Store/Come2Store.pkg"
        )  # the one for a USB drive, so that nobody has to look for it
    # names without a version number: the links .../releases/latest/download/... depend on them
    for (
        path
    ) in (
        PKG.values()
    ):  # Come2Watch separately: a PS4 without a computer downloads it straight from the release
        shutil.copy(path, OUT)
    shutil.copy("server/phone.sh", OUT)


def release():
    version = make_version("store")
    tag = "v" + version
    text = notes(version, repo())
    check_packages()
    if git("status", "--porcelain"):
        raise Stop("You have unsaved changes. First: git add -A, git commit, git push.")
    git("fetch", "-q", "origin", "main")
    if git("rev-parse", "HEAD") != git("rev-parse", "origin/main"):
        raise Stop("Your folder and GitHub differ. Run git push or git pull.")
    if git("ls-remote", "--tags", "origin", "refs/tags/" + tag):
        raise Stop("Release %s already exists. Raise the version number (docs/2-everyday-work.md)." % tag)
    print(text)
    print("=" * 70)
    print("Come2Store %s, Come2Watch %s, repository %s" % (version, make_version("watch"), repo()))
    if input("Does this version work on your PS4? Type YES to release: ").strip().lower() != "yes":
        raise Stop("Nothing was sent.")
    print("Sending the packages. This takes a moment.")
    rows = "".join(
        "100644 blob %s\t%s\n" % (git("hash-object", "-w", "--no-filters", path), name)
        for name, path in PKG.items()
    )
    tree = git("mktree", input=rows)
    git(
        "push",
        "-q",
        "--force",
        "origin",
        "%s:refs/heads/packages" % git("commit-tree", tree, "-m", "Packages %s" % tag),
    )
    if git("tag", "-l", tag):
        git("tag", "-d", tag)
    git("tag", "-a", tag, "-m", "Come2Store " + version)
    git("push", "-q", "origin", "refs/tags/" + tag)
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, "discord.txt"), "w", encoding="utf-8") as f:
        f.write(discord(version, repo()))
    print(
        "\nDone. In 2 to 3 minutes the release will be here:\n  https://github.com/%s/releases\nProgress: https://github.com/%s/actions\n"
        "Text for Discord: tools\\local\\release\\discord.txt" % (repo(), repo())
    )


def main(args):
    if args == ["--desc"]:
        print(notes(make_version("store"), repo()))
    elif args == ["--package"]:
        pack()
        print("Done: tools/local/release")
    elif not args:
        release()
    else:
        raise Stop(__doc__)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    try:
        main(sys.argv[1:])
    except Stop as e:
        sys.exit("\n" + str(e))
