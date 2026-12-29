# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Server tests. Run from the main folder: py -3 -m unittest discover -s server/tests -v

Every test gets an empty data folder and a real server on a free port, so it does not touch your games.
"""

import io
import json
import os
import shutil
import struct
import subprocess
import tarfile
import sys
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
import zipfile

DATA = tempfile.mkdtemp(prefix="come2store-test-")
os.environ["COME2STORE_DATA"] = DATA  # must come before importing the server
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import server  # noqa: E402
from parts import common, github  # noqa: E402
from parts.control import Rescue  # noqa: E402
from parts.movies import episode  # noqa: E402

Rescue.HOLD = 0.5  # normally 20 s; no reason for tests to wait that long


def make_sfo(fields):
    """param.sfo: a name -> value table from which the PS4 reads the title and the version."""
    keys, data, entries = b"", b"", b""
    for name, value in sorted(fields.items()):
        text = value.encode() + b"\0"
        entries += struct.pack("<HHIII", len(keys), 0x0204, len(text), len(text), len(data))
        keys += name.encode() + b"\0"
        data += text
    start = 20 + len(entries)
    return (
        b"\0PSF" + struct.pack("<IIII", 0x101, start, start + len(keys), len(fields)) + entries + keys + data
    )


def make_pkg(title="Test game", tid="TEST00001", version="01.00"):
    """The smallest package the server takes as real: a header, one entry in the table and param.sfo."""
    sfo = make_sfo(
        {
            "TITLE": title,
            "TITLE_ID": tid,
            "APP_VER": version,
            "CATEGORY": "gde",
            "CONTENT_ID": "IV0000-%s_00-TEST000000000000" % tid,
        }
    )
    pkg = bytearray(0x4000)
    pkg[0:4] = b"\x7fCNT"
    struct.pack_into(">I", pkg, 0x10, 1)  # how many entries
    struct.pack_into(">I", pkg, 0x18, 0x2A80)  # where the table is
    struct.pack_into(">IIIIII", pkg, 0x2A80, 0x1000, 0, 0, 0, 0x3000, len(sfo))
    struct.pack_into(">Q", pkg, 0x430, len(pkg))  # size of the whole package
    pkg[0x40:0x64] = ("IV0000-%s_00-TEST000000000000" % tid).encode()
    pkg[0x3000 : 0x3000 + len(sfo)] = sfo
    return bytes(pkg)


class Tests(unittest.TestCase):
    def setUp(self):
        for f in os.listdir(DATA):
            p = os.path.join(DATA, f)
            shutil.rmtree(p) if os.path.isdir(p) else os.remove(p)
        for f in [common.TMP_DIR, common.COVER_DIR, common.FILM_DIR] + [
            os.path.join(common.PKG_DIR, k) for k in common.CATEGORIES
        ]:
            os.makedirs(f)
        self.s = server.Server(("127.0.0.1", 0), server.Handler)
        server.Handler.store = server.Store()
        server.Handler.control = server.Control()
        server.Handler.files = server.Files(server.Handler.control)
        server.Handler.retro = server.Retro(server.Handler.files, server.Handler.store)
        server.Start.NET = False  # tests do not ask the real GitHub
        server.Handler.start = server.Start(server.Handler.store, server.Handler.control)
        self.url = "http://127.0.0.1:%d" % self.s.server_address[1]
        threading.Thread(target=self.s.serve_forever, daemon=True).start()

    def tearDown(self):
        self.works = False
        if getattr(self, "background", None):
            self.background.join(5)
        self.s.shutdown()
        self.s.server_close()

    def download(self, path, data=None, headers=None):
        h = {"X-Come2Store": "1"} if data is not None else {}
        h.update(headers or {})
        r = urllib.request.Request(self.url + path, data=data, headers=h)
        try:
            with urllib.request.urlopen(r, timeout=10) as o:
                return o.status, o.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()

    def listing(self):
        return json.loads(self.download("/api/list")[1])["apps"]

    def add(self, pkg, name="game.pkg", rest="&cat=Game"):
        return self.download("/api/add?name=%s%s" % (name, rest), pkg)

    # ---------------------------------------------------------------- store

    def test_empty_store(self):
        self.assertEqual(self.listing(), [])

    def test_added_package_reaches_list_and_disk(self):
        code, _ = self.add(make_pkg("My game"))
        self.assertEqual(code, 200)
        game = self.listing()[0]
        self.assertEqual(
            (game["id"], game["name"], game["version"], game["category"]),
            ("TEST00001", "My game", "01.00", "Game"),
        )
        self.assertTrue(os.path.exists(os.path.join(common.PKG_DIR, *game["file"].split("/"))))

    def test_same_game_twice_asks_to_replace(self):
        self.add(make_pkg())
        code, body = self.add(make_pkg(version="02.00"))
        self.assertEqual(code, 409)
        self.assertIn("already in the store", json.loads(body)["error"])
        self.assertEqual(self.add(make_pkg(version="02.00"), rest="&cat=Game&replace=1")[0], 200)
        self.assertEqual([a["version"] for a in self.listing()], ["02.00"])

    def test_junk_does_not_enter_store(self):
        self.assertEqual(self.add(b"this is not a package" * 1000)[0], 400)
        self.assertEqual(self.add(make_pkg()[:0x3800])[0], 400)  # a cut file
        self.assertEqual(self.listing(), [])

    def test_changes_need_header(self):
        """Without this a foreign page open in the browser could delete your games."""
        code, _ = self.download("/api/delete", b'{"id":"TEST00001"}', {"X-Come2Store": "0"})
        self.assertEqual(code, 403)

    def test_console_gets_sqlite_database(self):
        self.add(make_pkg())
        self.assertTrue(self.download("/store.db")[1].startswith(b"SQLite format 3"))

    def test_console_can_download_part_of_package(self):
        """Resuming a download: the Range header and answer 206."""
        self.add(make_pkg())
        code, body = self.download("/pkg/" + self.listing()[0]["file"], headers={"Range": "bytes=0-3"})
        self.assertEqual((code, body), (206, b"\x7fCNT"))

    # ---------------------------------------------------------------- movies

    def file(self, name, body):
        with open(os.path.join(common.FILM_DIR, name), "wb") as f:
            f.write(body)
        os.utime(f.name, (1700000000, 1700000000))  # not "still being copied"

    def film_id(self):
        return self.download("/movies.txt")[1].decode().split("\t")[0]

    def test_movie_and_subtitles_in_windows_encoding(self):
        self.file("Zażółć.avi", b"RIFF" + b"\0" * 100)
        self.file("Zażółć.srt", "1\n00:00:01,000 --> 00:00:02,000\nŻółw\n".encode("cp1250"))
        self.assertIn("Zażółć", self.download("/movies.txt")[1].decode())
        self.assertIn("Żółw", self.download("/subs/" + self.film_id())[1].decode("utf-8"))

    def test_movie_without_subtitles_gives_404(self):
        self.file("film.avi", b"RIFF" + b"\0" * 100)
        self.assertEqual(self.download("/subs/" + self.film_id())[0], 404)

    # ---------------------------------------------------------------- remote

    def console(self, app="watch", state="film\tf1\n"):
        """Pretends to be the PS4 app: leaves its state and takes the commands."""
        return self.download("/api/control/poll?app=" + app, state.encode())[1].decode().split("\n")[:-1]

    def phone(self, command):
        return self.download("/api/control", json.dumps({"command": command}).encode())[0]

    def test_control_without_console_says_nobody_listens(self):
        self.assertEqual(self.phone("pause"), 409)

    def test_control_gives_commands_once_and_in_order(self):
        self.console()
        self.assertEqual([self.phone("seek -10"), self.phone("pause")], [200, 200])
        self.assertEqual(self.console(), ["seek -10", "pause"])
        self.assertEqual(self.console(), [])

    def test_control_wakes_waiting_console_at_once(self):
        self.console()
        result = []
        w = threading.Thread(target=lambda: result.append((self.console(), time.time())))
        w.start()
        time.sleep(0.3)
        start = time.time()
        self.phone("pause")
        w.join()
        self.assertEqual(result[0][0], ["pause"])
        self.assertLess(result[0][1] - start, 0.3)

    def test_control_rejects_unknown_commands(self):
        self.console()
        for bad in ("rm -rf", "open ../x", "k X\npause", "volume 1000", "", "play <b>"):
            self.assertEqual(self.phone(bad), 400, bad)

    def test_movie_chosen_in_store_starts_come2watch(self):
        self.console("store", "")
        self.phone("play f12ab")
        self.assertEqual(self.console("store", ""), ["open KINO00001"])
        self.assertEqual(self.console("watch", ""), ["play f12ab"])

    # ---------------------------------------------------------------- Come2Rescue

    def rescuer(self, times, enabled=("CUSA00001",)):
        """Pretends to be the guard on the PS4: asks, does the job and returns the result with the next question."""
        received, enabled = [], list(enabled)

        def job():
            result = ""
            while len(received) < times:
                order = self.download("/api/ps4/rescue", result.encode())[1].decode()
                result = ""
                if not order:
                    continue
                received.append(order)
                result = (
                    "rescue 2\nuid 0\n"
                    + "".join("app 7%d %s\n" % (i, t) for i, t in enumerate(enabled))
                    + "processes 50\n"
                )
                if order == "K":
                    result += "".join("kill 7%d 0 closed\n" % i for i in range(len(enabled)))
                    enabled.clear()
                result += "ok\n"
            self.download("/api/ps4/rescue", result.encode())

        self.download("/api/ps4/rescue", b"")
        threading.Thread(target=job, daemon=True).start()
        self.hold(lambda: self.json("/api/control")[1]["rescue"])
        return received

    def test_rescue_closes_game_when_console_calls(self):
        received = self.rescuer(2)
        code, j = self.json("/api/hung", {"what": "close"})
        self.assertEqual((code, j["text"], received), (200, "Closed: CUSA00001.", ["L", "K"]))

    def test_rescue_without_running_game_closes_nothing(self):
        received = self.rescuer(1, ())
        self.assertIn("Nothing to close", self.json("/api/hung", {"what": "close"})[1]["text"])
        self.assertEqual(received, ["L"])

    def listen(self, works):
        """Pretends to be Come2Rescue with Come2Listen or with BTAudio4 (works: a version or ""). Returns the list of commands."""
        received, state = [], {"version": works}

        def answer(order):
            if order == "S":
                state["version"] = "come2listen 1.0"
                return "start 0\n"
            if not state["version"]:
                return "missing -61\n"
            if "/api/quit" in order:
                state["version"] = ""
            body = json.dumps(
                {
                    "version": state["version"] or works,
                    "link": 2,
                    "name": "Mine",
                    "selected": "AABBCC001122",
                    "volume": 60,
                    "devices": [],
                    "profiles": [],
                },
                separators=(",", ":"),
            )
            return "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" + body

        def job():
            result = ""
            while not received or received[-1] != "end":
                try:
                    order = self.download("/api/ps4/rescue", result.encode())[1].decode()
                except OSError:
                    return
                result = ""
                if order:
                    received.append(order if len(order) == 1 else " ".join(order.split()[:2]))
                    result = answer(order)

        self.download("/api/ps4/rescue", b"")
        threading.Thread(target=job, daemon=True).start()
        self.addCleanup(received.append, "end")
        return received

    def test_headphones_without_come2rescue_say_what_to_do(self):
        code, j = self.json("/api/listen")
        self.assertEqual(code, 409)
        self.assertIn("Come2Rescue", j["error"])

    def test_headphones_go_through_come2rescue(self):
        received = self.listen("come2listen 1.0")
        j = self.json("/api/listen")[1]
        self.assertEqual((j["works"], j["ours"], j["name"], j["volume"]), (True, True, "Mine", 60))
        self.assertEqual(self.json("/api/listen", {"what": "volume", "count": 40})[0], 200)
        self.assertEqual(received[-1], "HPOST /api/volume/40")

    def test_starting_replaces_btaudio4_with_ours(self):
        received = self.listen("3.1.0")
        self.assertFalse(self.json("/api/listen")[1]["ours"])
        self.assertEqual(self.json("/api/listen", {"what": "enable"})[0], 200)
        self.assertLess(received.index("HPOST /api/quit"), received.index("S"))
        self.assertTrue(self.json("/api/listen")[1]["ours"])

    def test_headphones_reject_unknown_commands(self):
        received = self.listen("come2listen 1.0")
        for bad in (
            {"what": "quit"},
            {"what": "select", "address": "x/../quit"},
            {"what": "volume", "count": 101},
            {"what": "volume", "count": "1"},
            {"what": "connect", "address": "AABBCC001122"},
        ):
            self.assertEqual(self.json("/api/listen", bad)[0], 400, bad)
        self.assertEqual(received, [])

    def test_failed_delete_stays_in_log(self):
        self.ps4({"delete": "error\tRead-only\n"})
        self.json("/api/files", {"what": "delete", "where": "/usb0/film.mkv"})
        self.hold(lambda: self.jobs()[-1]["state"] == "error")
        with open(os.path.join(common.LOG_DIR, "Come2Files.log"), encoding="utf-8") as f:
            self.assertIn("delete /usb0/film.mkv: error (Read-only)", f.read())

    # ---------------------------------------------------------------- Come2Files and Come2Retro

    def ps4(self, answers=None):
        """Pretends to be Come2Store: takes tasks in the background and answers. Returns the list of what it got."""
        received, self.works = [], True

        def job():
            while self.works:
                for command in self.console("store", ""):
                    number = command.split()[1]
                    task = self.download("/api/ps4/task?id=" + number, b"")[1].decode().split("\n")[:-1]
                    received.append(task)
                    if task[0] == "upload":
                        received.append(self.download(task[3])[1])
                    if task[0] == "send":
                        self.download(task[2], b"from the console")
                    result = (answers or {}).get(task[0], "ok\n")
                    self.download("/api/ps4/result?id=" + number, result.encode())

        self.console("store", "")
        self.background = threading.Thread(target=job, daemon=True)
        self.background.start()
        return received

    def json(self, path, data=None):
        code, body = self.download(path, None if data is None else json.dumps(data).encode())
        return code, json.loads(body)

    def hold(self, condition):
        end = time.time() + 5
        while not condition() and time.time() < end:
            time.sleep(0.05)
        self.assertTrue(condition())

    def jobs(self):
        return self.json("/api/jobs")[1]["jobs"]

    def test_files_without_store_ask_to_open_it(self):
        code, j = self.json("/api/files?where=/data")
        self.assertEqual((code, j["closed"]), (409, True))

    def test_file_list_has_folders_first(self):
        self.ps4({"list": "ok\nf\t5\t100\tb.txt\nd\t0\t0\tZ\nf\t7\t0\tA.txt\n"})
        entries = self.json("/api/files?where=/data")[1]["entries"]
        self.assertEqual([w["name"] for w in entries], ["Z", "A.txt", "b.txt"])
        self.assertEqual(entries[2]["size"], 5)

    def test_error_from_console_reaches_browser(self):
        self.ps4({"folder": "error\tNo space left on the drive\n"})
        self.assertEqual(
            self.json("/api/files", {"what": "folder", "where": "/data", "name": "x"}),
            (409, {"error": "No space left on the drive"}),
        )

    def test_files_stay_in_allowed_places(self):
        received = self.ps4()
        for bad in ("/data/../system", "/system", "/data/./x", "/usb9", "/data//x", "/data/a\nb", "data", ""):
            self.assertEqual(self.json("/api/files", {"what": "delete", "where": bad})[0], 400, bad)
        for bad in ("../x", "a/b", "a\\b", "..", " ", ""):
            self.assertEqual(
                self.json("/api/files", {"what": "folder", "where": "/data", "name": bad})[0], 400, bad
            )
        self.assertEqual(received, [])

    def test_upload_to_ps4_and_cleanup(self):
        received = self.ps4()
        self.assertEqual(self.download("/api/files/upload?where=/data/x&name=a%20b.bin", b"hello")[0], 200)
        self.hold(lambda: len(received) == 2 and self.jobs()[0]["state"] == "done")
        self.assertEqual(received[0][:3], ["upload", "/data/x/a b.bin", "5"])
        self.assertEqual(received[1], b"hello")
        self.assertEqual(os.listdir(common.TMP_DIR), [])
        self.assertEqual(self.download(received[0][3])[0], 404)  # the key works only once

    def test_file_from_ps4_gets_safe_name(self):
        self.ps4()
        self.json("/api/files", {"what": "send", "where": "/data/a?.txt"})
        self.hold(lambda: self.jobs()[0]["state"] == "done")
        self.assertEqual(self.jobs()[0]["file"], "a_.txt")
        self.assertEqual(self.download("/from-ps4/a_.txt"), (200, b"from the console"))
        self.assertEqual(self.download("/from-ps4/../console.json")[0], 404)

    def test_long_jobs_run_in_order(self):
        self.console("store", "")
        a, b = [self.json("/api/files", {"what": "delete", "where": "/data/" + n})[1]["id"] for n in "ab"]
        self.assertEqual(self.console("store", ""), ["job " + a])
        self.assertEqual(self.console("store", ""), [])
        self.json("/api/jobs", {"stop": a})
        self.assertEqual(self.download("/api/ps4/progress?id=" + a, b"1 2 pause")[1], b"stop")
        self.assertEqual([j["pause"] for j in self.jobs()][:1], [True])
        self.download("/api/ps4/progress?id=" + a, b"1 2")
        self.assertEqual([j["pause"] for j in self.jobs()][:1], [False])
        self.download("/api/ps4/result?id=" + a, "error\tStopped\n".encode())
        self.assertEqual(self.console("store", ""), ["job " + b])
        self.assertEqual([p["state"] for p in self.jobs()], ["stopped", "running"])

    def test_retro_sends_to_right_emulator(self):
        received = self.ps4({"list": "ok\nf\t3\t0\tb.nes\n"})
        self.assertEqual(self.download("/api/retro/add?console=NES&name=a.nes", b"game")[0], 200)
        self.assertEqual(self.download("/api/retro/add?console=NES&name=b.nes", b"rom")[0], 200)
        self.assertEqual(self.download("/api/retro/add?console=NES&name=virus.exe", b"game")[0], 400)
        nes = next(k for k in self.json("/api/retro")[1]["consoles"] if k["name"] == "NES")
        self.assertEqual(
            [(g["name"], g["present"]) for g in nes["games"]], [("a.nes", False), ("b.nes", True)]
        )
        self.json("/api/retro", {"console": "NES", "file": "a.nes"})
        self.hold(lambda: b"game" in received)
        self.assertIn("/data/retroarch/roms/NES/a.nes", [d[1] for d in received if d[0] == "upload"])
        self.assertEqual(self.json("/api/retro", {"console": "NES", "file": "../../console.json"})[0], 404)

    def test_folder_from_ps4_arrives_as_zip(self):
        package = io.BytesIO()
        with tarfile.open(fileobj=package, mode="w", format=tarfile.GNU_FORMAT) as t:
            i = tarfile.TarInfo("Saves/" + "x" * 150 + ".sav")
            i.size = 3
            t.addfile(i, io.BytesIO(b"abc"))
        self.console("store", "")
        number = self.json("/api/files", {"what": "send", "where": "/data/Saves", "folder": True})[1]["id"]
        self.download("/api/ps4/task?id=" + number, b"")
        self.assertEqual(self.download("/api/ps4/accept?id=" + number, package.getvalue())[0], 200)
        with zipfile.ZipFile(os.path.join(common.BACK_DIR, "Saves.zip")) as z:
            self.assertEqual(z.read("Saves/" + "x" * 150 + ".sav"), b"abc")

    def test_preview_only_safe_types(self):
        self.ps4()
        self.assertEqual(self.json("/api/files", {"what": "preview", "where": "/data/page.html"})[0], 400)
        key = self.json("/api/files", {"what": "preview", "where": "/data/a.txt"})[1]["preview"]
        self.assertEqual(self.download("/preview/" + key), (200, b"from the console"))
        self.assertEqual(self.download("/preview/../../console.json")[0], 404)

    # ---------------------------------------------------------------- series, resuming, QR

    def test_episodes_from_names(self):
        e = episode
        self.assertEqual(e("Dark S01E02 Lies", []), ("Dark", 1, 2))
        self.assertEqual(e("Breaking Bad 1x03", []), ("Breaking Bad", 1, 3))
        self.assertEqual(e("05 Control", ["Ranch", "Season 2"]), ("Ranch", 2, 5))
        for film in ("Blade Runner 2049", "300", "12 Angry Men", "Film 1920x1080"):
            self.assertIsNone(e(film, []), film)

    def test_episodes_in_order_and_old_app_still_reads_list(self):
        for n in ("Show S01E10.avi", "Show S01E2.avi", "Other film.avi", "Lonely S01E01.avi"):
            self.file(n, b"RIFF" + b"\0" * 100)
        newer = [r.split("\t") for r in self.download("/movies.txt?v=2")[1].decode().splitlines()]
        self.assertEqual(
            [r[6] for r in newer], ["Lonely S01E01", "Other film", "Show, episode 2", "Show, episode 10"]
        )
        self.assertEqual([r[4] for r in newer], ["", "", "Show", "Show"])
        self.assertTrue(
            all(len(r.split("\t")) == 5 for r in self.download("/movies.txt")[1].decode().splitlines())
        )

    def test_watch_progress_accepts_only_its_own_lines(self):
        self.download("/api/watched", b">f12ab 0\nf12ab 600\nf99 -1\n../x 5\n<b> 1\n")
        self.assertEqual(server.Handler.store.seen(), {">f12ab": 0, "f12ab": 600, "f99": -1})

    def test_resumes_only_same_file(self):
        self.download("/api/add?name=a.pkg", make_pkg())
        address = "/pkg/" + self.json("/api/list")[1]["apps"][0]["file"]
        with urllib.request.urlopen(self.url + address, timeout=10) as o:
            mark, whole = o.headers["ETag"], o.read()
        self.assertEqual(
            self.download(address, headers={"Range": "bytes=100-", "If-Range": mark}), (206, whole[100:])
        )
        self.assertEqual(
            self.download(address, headers={"Range": "bytes=100-", "If-Range": '"other"'}), (200, whole)
        )

    def test_qr_code_has_right_size_and_eyes(self):
        code = self.download("/qr.txt")[1].decode().split()
        self.assertEqual({len(w) for w in code}, {len(code)})
        self.assertIn(len(code), (21, 25, 29, 33))
        for w in (code[0][:7], code[0][-7:], code[-1][:7]):
            self.assertEqual(w, "1111111")

    # ---------------------------------------------------------------- small things

    def test_cannot_leave_folder(self):
        for bad in ("/pkg/../../server/server.py", "/logs/../details.json", "/film/../../LICENSE"):
            self.assertEqual(self.download(bad)[0], 404)

    def test_every_text_has_translation(self):
        script = os.path.join(os.path.dirname(common.BASE), "tools", "check-lang.py")
        result = subprocess.run(
            [sys.executable, script],
            capture_output=True,
            encoding="utf-8",
            env=dict(os.environ, PYTHONIOENCODING="utf-8"),
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_pages_load_dictionary(self):
        for page in ("/", "/control", "/files", "/retro"):
            self.assertIn(b'<script src="lang.js">', self.download(page)[1])
        self.assertEqual(self.download("/lang.js")[0], 200)

    def test_phone_server_gets_program_without_games(self):
        with open(os.path.join(DATA, "pkg", "Game", "mine.pkg"), "wb") as f:
            f.write(make_pkg())
        script = self.download("/phone.sh")[1].decode()
        self.assertRegex(script, r'(?m)^SOURCE="http://127\.0\.0\.1:\d+/phone\.zip"$')
        self.assertNotIn("\r", script)
        names = zipfile.ZipFile(io.BytesIO(self.download("/phone.zip")[1])).namelist()
        self.assertIn("Come2Store/server/server.py", names)
        self.assertIn("Come2Store/server/panel/lang.js", names)
        self.assertFalse([n for n in names if "mine" in n])

    def test_release_description_says_what_is_new(self):
        sys.path.insert(0, os.path.join(os.path.dirname(common.BASE), "tools"))
        import release

        version = release.make_version("store")
        desc = release.notes(version, "someone/project")
        self.assertIn(release.news(version), desc)
        self.assertNotRegex(desc, r"\{[A-Z]+\}")
        self.assertLess(len(release.discord(version, "someone/project")), 2000)
        for bad in ("## 1.0\n\nnothing\n", "## 1.01\n- a\n"):
            self.assertRaises(release.Stop, release.news, "1.0", bad)
        self.assertEqual(release.news("1.0", "## 1.1\n- x\n\n## 1.0\n- a\n"), "- a")

    def test_comparing_versions(self):
        self.assertGreater(common.version_key("1.10"), common.version_key("1.9"))

    # ---------------------------------------------------------------- Come2Start

    def github(self, pkg, release="1.0", when="2026-12-01T10:00:00Z"):
        """Pretends to be GitHub: every project has one release with this package."""

        def open(url):
            self.questions.append(url)
            if url.endswith(".pkg"):
                r = io.BytesIO(pkg)
            elif "api.github.com" in url:
                r = io.BytesIO(
                    json.dumps(
                        [
                            {
                                "tag_name": release,
                                "published_at": when,
                                "assets": [
                                    {
                                        "name": "a.pkg",
                                        "size": len(pkg),
                                        "browser_download_url": "https://github.com/a/b/a.pkg",
                                    }
                                ],
                            }
                        ]
                    ).encode()
                )
            else:
                raise OSError("no network")
            r.total = len(pkg)
            return r

        self.questions = []
        old = github.open_url
        self.addCleanup(setattr, github, "open_url", old)
        github.open_url = open

    def start(self, key=None):
        d = json.loads(self.download("/api/start")[1])
        return d if key is None else next(a for a in d["apps"] if a["key"] == key)

    def begin(self, **d):
        return self.download("/api/start", json.dumps(d).encode())

    def until(self, key, *states):
        for _ in range(100):
            if self.start(key)["state"] in states:
                return self.start(key)
            time.sleep(0.05)
        self.fail("%s: %s" % (key, self.start(key)))

    def test_start_from_choice_to_installation(self):
        self.github(make_pkg("Playtube", "PLTB00000"))
        self.assertEqual(self.start("playtube")["state"], "missing")
        self.assertEqual(self.begin(what="download", keys=["playtube"])[0], 200)
        self.until("playtube", "waiting")  # it is on the computer and waits for the PS4
        orders = (
            self.download("/api/start/console", b"free\t5\ntotal\t10\nfolder\tPlaytube\t0\n")[1]
            .decode()
            .splitlines()
        )
        self.assertIn("F\tPlaytube", orders)
        self.assertLess(
            orders.index("F\tWisp"), orders.index("F\tWisp/logs")
        )  # first the folder, then what is inside
        self.assertEqual([r for r in orders if r[0] == "W"], ["W\tPLTB00000\t0"])
        orders = self.download("/api/start/console", b"have\tPLTB00000\nfinished\tPLTB00000\n")[1].decode()
        self.assertNotIn("W\t", orders)
        app = self.start("playtube")
        self.assertEqual((app["state"], app["on_ps4"]), ("present", True))

    def test_start_remembers_choice_after_restart(self):
        self.add(make_pkg("Playtube", "PLTB00000"))
        self.begin(what="download", keys=["playtube"])
        server.Handler.start = server.Start(server.Handler.store, server.Handler.control)
        self.assertEqual(self.start("playtube")["state"], "waiting")
        self.begin(what="cancel", key="playtube")
        self.assertEqual(self.start("playtube")["state"], "present")

    def test_start_error_from_ps4_does_not_loop(self):
        self.add(make_pkg("Playtube", "PLTB00000"))
        self.begin(what="download", keys=["playtube"])
        self.assertNotIn(
            "W\t", self.download("/api/start/console", "error\tPLTB00000\tNo space".encode())[1].decode()
        )
        app = self.start("playtube")
        self.assertEqual((app["state"], app["error"]), ("error", "No space"))

    def test_start_sees_newer_release(self):
        self.github(make_pkg("Playtube", "PLTB00000"), "1.0")
        self.begin(what="download", keys=["playtube"])
        self.until("playtube", "waiting")
        self.download("/api/start/console", b"finished\tPLTB00000")
        server.Handler.start.look_job()
        self.assertEqual(self.start("playtube")["state"], "present")  # the same release
        self.github(make_pkg("Playtube", "PLTB00000", "02.00"), "2.0")
        server.Handler.start.look_job()
        self.assertEqual(
            (self.start("playtube")["state"], self.start()["newer"][0]["latest"]), ("latest", "2.0")
        )
        self.begin(what="download", keys=["playtube"])
        self.assertEqual(self.until("playtube", "waiting")["version"], "02.00")
        self.assertIn(
            "W\tPLTB00000\t1", self.download("/api/start/console", b"have\tPLTB00000")[1].decode()
        )  # 1: install although it is there

    def test_start_package_added_by_hand(self):
        """We do not know which release it is. A newer one has a different size and came out after the day the file was added."""
        self.add(make_pkg("Playtube", "PLTB00000"))
        for size, when, state in (
            (0, "2099-01-01T00:00:00Z", "present"),
            (9, "2020-01-01T00:00:00Z", "present"),
            (9, "2099-01-01T00:00:00Z", "latest"),
        ):
            self.github(make_pkg("Playtube", "PLTB00000") + b"x" * size, "release-9", when)
            server.Handler.start.look_job()
            self.assertEqual(self.start("playtube")["state"], state)

    def test_start_old_version_added_after_new_release(self):
        """This happened with Dolphin: 04.19 reached the disk after v04.20 had been released, so the date alone is not enough."""
        self.add(make_pkg("Dolphin", "DLPH00010", "04.19"))
        for release, state in (("v04.20", "latest"), ("v04.18", "present"), ("ps4-build-9", "present")):
            self.github(make_pkg("Dolphin", "DLPH00010", "04.20") + b"x", release, "2020-01-01T00:00:00Z")
            server.Handler.start.look_job()
            self.assertEqual(self.start("dolphin")["state"], state)

    def test_start_says_only_what_someone_checked(self):
        self.assertEqual(
            [self.start(k)["mark"] for k in ("playtube", "jtplay")], ["since", "none"]
        )  # we do not know the console's system yet
        server.Handler.store.seen_console("127.0.0.1", "9.60")
        self.assertEqual(
            [self.start(k)["mark"] for k in ("playtube", "retroarch", "jtplay", "apollo")],
            ["yes", "likely", "none", "author"],
        )
        self.begin(what="works", key="playtube", result="no")
        self.assertEqual(self.start("playtube")["mark"], "yours-no")
        server.Handler.store.seen_console("127.0.0.1", "14.00")
        self.assertEqual(
            [self.start(k)["mark"] for k in ("playtube", "retroarch", "orbisweb", "dolphin")],
            ["since", "since", "author", "none"],
        )
        self.assertEqual([self.start(k)["since"] for k in ("playtube", "retroarch")], ["9.60", "11.00"])
        server.Handler.store.seen_console("127.0.0.1", "9.00")  # it does not work downwards
        self.assertEqual([self.start(k)["mark"] for k in ("playtube", "orbisweb")], ["none", "other"])

    def test_start_table_for_ps4(self):
        lines = [w.split("\t") for w in self.download("/start.txt?l=en")[1].decode().splitlines()]
        self.assertEqual({(w[0], len(w)) for w in lines}, {("S", 2), ("C", 4), ("A", 12)})
        self.assertTrue(
            all(all(w) for w in lines if w[0] == "A")
        )  # an empty field would confuse the C program
        self.assertIn(["C", "movies", "Movies and series", "From your PC, phone or USB drive"], lines)

    def test_start_rejects_bad_list(self):
        """The list may come from the internet, so it must not point to a folder outside /data or to a strange address."""
        good = server.Start.read(server.Start.FILE)
        for field, bad in (
            ("folders", ["../system"]),
            ("folders", ["/system"]),
            ("source", "a/b/../../c"),
            ("id", "x"),
            ("desc", {"pl": "a\tb", "en": "c"}),
            ("key", "A B"),
        ):
            broken = json.loads(json.dumps(good))
            server.Start.valid(broken)
            broken["apps"][0][field] = bad
            with self.assertRaises(ValueError):
                server.Start.valid(broken)

    def test_list_built_into_app(self):
        """solo.c reads 17 fields from it in an app line and a folder in every F line."""
        store = os.path.join(os.path.dirname(common.BASE), "apps", "store")
        c = subprocess.run(
            [sys.executable, os.path.join(store, "applist.py"), server.Start.FILE],
            capture_output=True,
            check=True,
            env=dict(os.environ, PYTHONIOENCODING="utf-8"),
        ).stdout.decode("utf-8")
        lines = [
            json.loads(w.strip().rstrip(";")).rstrip("\n").split("\t")
            for w in c.splitlines()
            if w.startswith("    ")
        ]
        self.assertEqual({(w[0], len(w)) for w in lines}, {("C", 4), ("F", 2), ("A", 17)})
        self.assertNotIn("", [x for w in lines for x in w])

    def test_start_checkup(self):
        self.assertEqual([p["ok"] for p in self.start()["checkup"]], [None, False, None])
        os.makedirs(common.LOG_DIR, exist_ok=True)
        with open(os.path.join(common.LOG_DIR, "GoldHEN-payloads.ini.txt"), "w") as f:
            f.write("[AutoRun]\n/user/data/payloads/come2rescue.bin = 1\n")
        self.download("/api/start/console", b"free\t5\ntotal\t10\nfolder\tPlaytube\t0\n")
        self.assertEqual(
            [(p["title"], p["ok"]) for p in self.start()["checkup"]][1:4],
            [("Come2Rescue", None), ("App folders", False), ("Disk space", False)],
        )


if __name__ == "__main__":
    unittest.main()
