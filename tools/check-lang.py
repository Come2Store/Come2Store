#!/usr/bin/env python3
# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Looks for texts on the screen that have no Polish translation.

    python3 tools/check-lang.py

apps/store/src/lang.c translates the PS4 apps, and server/panel/lang.js the pages and the server's messages.
We cannot be sure that a text reaches the screen, so we check the ones that look like it: at least two words.
"""

import ast
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOLE = re.compile(r"%[-+0-9.]*l*[a-zA-Z]|\{t?\}|\$\{(?:[^{}]|\{[^{}]*\})*\}")
TWO_WORDS = re.compile(r"[A-Za-z]{2,}[^A-Za-z]* +[A-Za-z]{2,}")
# two words, but not for people: SQL, addresses, commands, parts of HTML and CSS
CODE = re.compile(r"[<>=/_;#]|^(SELECT|PRAGMA|X-|App: |use strict|\(pointer)|\\t|\bpx\b|^[a-z-]+( [a-z-]+)?$|^blur\(")
SKIP = {  # not for translating: names and texts that only go to the log
    "Utilities, Payloader LaunchPad,",
    "System Volume Information",
    "Elevator Music 2, Alex McCulloch",
    "OpenOrbis, bucanero, bigboss",
    "GoldHEN did not give them",
}


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as f:
        return f.read()


def shape(text):
    """'Free %s of %s', 'Free ${a} of ${b}' and 'Free {} of {}' are the same text."""
    return " ".join(HOLE.sub("{}", text).split())


def c_strings(text):
    """Texts from the C code. Ones glued next to each other ("a" "b") count separately."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group().count("\n"), text, flags=re.S)
    for n, line in enumerate(text.split("\n"), 1):
        if re.match(r"\s*#", line) or "log_" in line:
            continue
        for m in re.finditer(r"'(?:[^'\\]|\\.)*'|\"((?:[^\"\\]|\\.)*)\"", line):
            if m.group(1):
                yield n, m.group(1).replace(r"\xC2\xB7", "·")


def missing_c():
    known = {
        a
        for a, _ in re.findall(
            r'^\s*\{"((?:[^"\\]|\\.)*)",\s*"((?:[^"\\]|\\.)*)"\}', read("apps/store/src/lang.c"), re.M
        )
    }
    for folder in ("apps/store/src", "apps/watch/src"):
        for name in sorted(os.listdir(os.path.join(ROOT, folder))):
            # files.c talks only to the page, so we check it with the pages
            if name.endswith(".c") and name not in (
                "lang.c",
                "fonts_embed.c",
                "files.c",
                "platform_ps4.c",
                "platform_sdl.c",
            ):
                for n, t in c_strings(read(folder + "/" + name)):
                    if (
                        TWO_WORDS.search(HOLE.sub("", t))
                        and not CODE.search(t)
                        and t not in known
                        and t not in SKIP
                        and " · " not in t
                    ):  # with a dot: "project · author" in the credits
                        yield "%s/%s:%d" % (folder, name, n), t


def web_words():
    return {
        shape(a): b
        for a, b in re.findall(
            r'^"((?:[^"\\]|\\.)*)":"((?:[^"\\]|\\.)*)",?$', read("server/panel/lang.js"), re.M
        )
    }


def missing_web():
    known = web_words()
    everything = "\n".join(known)

    def bad(t):
        t = shape(t)
        # for a piece of a sentence glued in the code it is enough to be inside some translation
        return (
            t not in SKIP
            and TWO_WORDS.search(HOLE.sub("", t).replace("{}", ""))
            and not CODE.search(t)
            and t not in known
            and t.strip("{} .:%") not in everything
        )

    for name in sorted(os.listdir(os.path.join(ROOT, "server/panel"))):
        if not name.endswith((".html", ".js")) or name == "lang.js":
            continue
        # without comments, but with the same line numbers
        text = re.sub(
            r"<!--.*?-->|/\*.*?\*/",
            lambda m: "\n" * m.group().count("\n"),
            read("server/panel/" + name),
            flags=re.S,
        )
        if name.endswith(".html"):
            pattern = r'(?:aria-label|placeholder|title)="([^"]*)"|>([^<>]+)<'
        else:
            pattern = r'"((?:[^"\\\n]|\\.)*)"|`((?:[^`\\]|\\.)*)`'
        found = [
            (m.start(), " ".join((m.group(1) or m.group(2)).split()))
            for m in re.finditer(pattern, text)
            if m.group(1) or m.group(2)
        ]
        for at, t in found:
            if "<svg" not in t and bad(t):
                yield "server/panel/%s:%d" % (name, text.count("\n", 0, at) + 1), t
    for n, t in c_strings(read("apps/store/src/files.c")):
        if bad(t):
            yield "apps/store/src/files.c:%d" % n, t
    for path in ["server/server.py"] + [
        "server/parts/" + n
        for n in sorted(os.listdir(os.path.join(ROOT, "server/parts")))
        if n.endswith(".py")
    ]:
        for n in ast.walk(ast.parse(read(path))):
            if isinstance(n, ast.Call) and getattr(n.func, "id", "") in (
                "Problem",
                "add",
            ):  # add: the console checkup in Come2Start
                parts = [c for a in (n.args if n.func.id == "add" else n.args[:1]) for c in ast.walk(a)]
                keys = {id(k.slice) for k in parts if isinstance(k, ast.Subscript)}
                for c in parts:
                    if (
                        id(c) not in keys
                        and isinstance(c, ast.Constant)
                        and isinstance(c.value, str)
                        and TWO_WORDS.search(HOLE.sub("", c.value))
                        and shape(c.value) not in known
                    ):
                        yield "%s:%d" % (path, c.lineno), c.value


def main():
    lack = list(missing_c()) + list(missing_web())
    for where, text in lack:
        print("%s\n    %s" % (where, text))
    print("Not translated: %d" % len(lack) if lack else "Everything is translated.")
    return bool(lack)


if __name__ == "__main__":
    sys.exit(main())
