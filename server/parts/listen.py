# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Come2Listen: Bluetooth headphones."""

import json
import re
import time

from .common import Problem

# command from the phone -> address in Come2Listen (apps/listen/listen.c, dispatch)
HEADPHONES = {
    "connect": r"/api/connect",
    "disconnect": r"/api/stop",
    "search": r"/api/scan",
    "saved": r"/api/profile/select/{address}",
    "select": r"/api/select/{address}",
    "forget": r"/api/profile/forget/{address}",
    "volume": r"/api/volume/{count}",
    "tv": r"/api/tv-{yes}",
    "bass": r"/api/eq/bass-boost/{count}",
    "night": r"/api/eq/night/{count}",
    "silence": r"/api/silence/{count}",
}


class Listen:
    """Come2Listen: Bluetooth headphones. We talk to it through Come2Rescue, because the PS4 refuses connections from outside.

    BTAudio4, which it was made from, has the same addresses, so it works this way just the same."""

    def __init__(self, rescue):
        self.rescue = rescue

    def http(self, method, path, timeout=8):
        """Returns (code, content). Code 0: nothing listens on this port on the PS4."""
        if not self.rescue.online():
            raise Problem("Come2Rescue is not running on the PS4. Restart the console with GoldHEN.", 409)
        try:
            answer = self.rescue.ask(
                "H%s %s HTTP/1.1\r\nHost: 127.0.0.1:8097\r\nX-BTA-Control: 1\r\nContent-Length: 0\r\n\r\n"
                % (method, path),
                timeout,
            )
        except OSError:
            raise Problem("The PS4 did not answer. Try again.", 504)
        head, _n, body = answer.partition("\r\n\r\n")
        m = re.match(r"HTTP/1\.\d (\d{3})", head)
        return (int(m.group(1)), body) if m else (0, answer)

    def version(self):
        code, body = self.http("GET", "/api/version")
        m = re.search(r'"version":"([^"]*)"', body)
        return m.group(1) if code == 200 and m else ""

    def start(self):
        now = self.version()
        if now.startswith("come2listen"):
            return
        if now:  # BTAudio4 is running: it holds the same port and the headphones
            self.http("POST", "/api/quit")
            for _ in range(12):
                time.sleep(0.5)
                if not self.version():
                    break
            else:
                raise Problem("BTAudio4 won't turn off. Restart the PS4 and try again.", 409)
        try:
            answer = self.rescue.ask("S", 10).split()
        except OSError:
            raise Problem("The PS4 did not answer. Try again.", 504)
        print("Come2Listen:", " ".join(answer))
        if answer[-1:] == ["-2"]:
            raise Problem("Come2Listen is not on the PS4 yet. Open Come2Store 1.32 or newer there once.", 409)
        for _ in range(10):
            if self.version():
                return
            time.sleep(0.4)
        raise Problem("Come2Listen did not start (%s)." % " ".join(answer), 502)

    def view(self):
        code, body = self.http("GET", "/api/status")
        if not code:
            return {"works": False}
        try:
            s = json.loads(body)
            name = lambda x: str(x.get("name") or "No name")[:80]
            return {
                "works": True,
                "ours": str(s.get("version", "")).startswith("come2listen"),
                "text": str(s.get("message") or ""),
                "state": s.get("link", 2 if s.get("streaming") else 0),
                "name": str(s.get("name") or ""),
                "address": s.get("selected", ""),
                "volume": s.get("volume", 0),
                "tv": bool(s.get("tv_enabled")),
                "bass": bool(s.get("bass_boost")),
                "night": bool(s.get("night_mode")),
                "silence": s.get("silence_min", 0),
                "searching": bool(s.get("scanning")),
                "saved": [{"address": p["address"], "name": name(p)} for p in s.get("profiles", [])],
                "beside": [{"address": p["address"], "name": name(p)} for p in s.get("devices", [])],
            }
        except (ValueError, KeyError, TypeError, AttributeError):
            raise Problem("The headphones gave an unexpected answer.", 502)

    def order(self, d):
        address, count = str(d.get("address", "")), d.get("count", 0)
        if d.get("what") == "enable":
            self.start()
            return {"ok": True}
        if (
            d.get("what") not in HEADPHONES
            or type(count) is not int
            or not 0 <= count <= 100
            or ("{address}" in HEADPHONES[d["what"]]) != bool(re.fullmatch(r"[0-9A-Fa-f]{12}", address))
        ):
            raise Problem("Unknown command")
        code, body = self.http(
            "POST", HEADPHONES[d["what"]].format(address=address, count=count, yes="on" if count else "off")
        )
        if code == 409:
            raise Problem("Disconnect the headphones first.", 409)
        if code != 200:
            raise Problem("Come2Listen refused (%d)." % code if code else "Come2Listen is not running.", 409)
        return {"ok": True}
