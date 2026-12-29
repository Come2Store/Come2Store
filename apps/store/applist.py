#!/usr/bin/env python3
# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Turns server/start.json into include/applist.h: the app on the PS4 carries the same Come2Start list for the case with no server.

The lines are the same as in /start.txt from the server (Start.table in server/parts/start.py), and at the end they also have: the GitHub project,
the kind, and the firmware on which it works, probably works and does not work. solo.c builds the "works on" label from it.
"""

import json
import sys

with open(sys.argv[1], encoding="utf-8") as f:
    d = json.load(f)
print("/* Made by applist.py from server/start.json. Do not change by hand. */")
for lang in ("pl", "en"):
    rows = ["C\t%s\t%s\t%s" % (g["key"], g["name"][lang], g["desc"][lang]) for g in d["goals"]]
    rows += ["F\t" + f for f in sorted({f for a in d["apps"] for f in a["folders"]})]
    for a in d["apps"]:
        source = (
            a.get("package") or a["source"]
        )  # package: "project#file" when one release has several packages
        if not source or not a["id"]:
            continue  # without a server there is nowhere to take it from, or we do not know how to recognise it later
        works = [
            ",".join(v for v, how in a["works"].items() if how == h) or "-" for h in ("yes", "likely", "no")
        ]
        rows.append(
            "\t".join(
                [
                    "A",
                    a["key"],
                    a["id"],
                    ",".join(a["goals"]),
                    "-",
                    ", ".join(a["author"]) or "-",
                    "missing",
                    "0",
                    a["name"],
                    a["desc"][lang],
                    a["note"][lang] or "-",
                    "-",
                    source,
                    a["kind"],
                ]
                + works
            )
        )
    print("static const char APPLIST_%s[] =" % lang.upper())
    print("\n".join("    " + json.dumps(r + "\n", ensure_ascii=False) for r in rows) + ";")
