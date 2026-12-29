# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Come2Control and Come2Rescue: the remote on the phone and closing a hung app."""

import re
import socket
import threading
import time

from .common import OWN_ID, Problem


class Control:
    """A mailbox between the phone and the console. The phone drops commands in, and the app on the PS4 comes for them by itself."""

    APPS = {"store": OWN_ID, "watch": "KINO00001"}
    # everything that may be sent to the console
    ALLOWED = re.compile(
        r"k (U|D|L|R|X|O|S|T|L1|R1|OPT)|pause|stop|audio|subs|next|previous|size|shift -?\d{1,3}|delay -?\d{1,4}|seek -?\d{1,5}|goto \d{1,6}|volume \d{1,3}|play f[0-9a-f]{1,20}|open [A-Z]{4}\d{5}"
    )
    ALIVE = 4  # this many seconds without a question and we take the app as switched off
    HOLD = 1.5  # we wait this long for a command before answering "nothing new"
    HOLD_SEEN = 0.3  # and this long when someone is looking at the remote and wants a fresh state
    KEEP = 25  # a movie chosen while Come2Watch is only starting waits this long

    def __init__(self):
        self.cond = threading.Condition()
        self.seen = {}  # app -> (when, state)
        self.box = {a: [] for a in self.APPS}
        self.looked = 0  # when the phone last asked for the state

    def active(self):
        """The app running on the PS4 now, or None."""
        fresh = [(t, a) for a, (t, _s) in self.seen.items() if time.time() - t < self.ALIVE]
        return max(fresh)[1] if fresh else None

    def collect(self, app, body):
        """Called by the console: it leaves its state and takes the commands. Waits a moment so that a button works right away."""
        if app not in self.APPS:
            raise Problem("Unknown app", 404)
        state = {}
        for row in body.decode("utf-8", "replace").splitlines():
            key, tab, value = row.partition("\t")
            if tab and len(state) < 20:
                state[key] = value
        until = time.time() + (self.HOLD_SEEN if time.time() - self.looked < 3 else self.HOLD)
        with self.cond:
            self.seen[app] = (time.time(), state)
            while not self.box[app] and time.time() < until:
                self.cond.wait(until - time.time())
            self.seen[app] = (time.time(), self.seen[app][1])
            now, out = time.time(), self.box[app]
            self.box[app] = []
        return "".join(c + "\n" for t, c in out if now - t < self.KEEP)

    def send(self, command):
        """Called by the phone."""
        if not self.ALLOWED.fullmatch(command):
            raise Problem("Unknown command")
        with self.cond:
            app = self.active()
            if not app:
                raise Problem(
                    "Neither Come2Store nor Come2Watch is running on the PS4. Open one of them.", 409
                )
            if command.startswith("play ") and app != "watch":
                self.put("watch", command)  # it will take it once it starts
                command = "open " + self.APPS["watch"]
            self.put(app, command)
            self.cond.notify_all()

    def put(self, app, command):
        if len(self.box[app]) < 16:
            self.box[app].append((time.time(), command))

    def order(self, app, command):
        """A command from the server itself (Come2Files)."""
        with self.cond:
            self.put(app, command)
            self.cond.notify_all()

    def view(self):
        self.looked = time.time()
        app = self.active()
        return {"app": app, "state": self.seen[app][1] if app else {}}


class Rescue:
    """Come2Rescue: the guard on the PS4 (apps/rescue) asks by itself whether there is anything to do. We hold its question for up to HOLD seconds.

    Commands: L list of apps, K close them, S start Come2Listen, H and an HTTP request: pass it to Come2Listen.
    The result comes together with the next question."""

    HOLD = 20
    ALIVE = 8  # for this many seconds after the last question we take it as still running

    def __init__(self):
        self.cond = threading.Condition()
        self.one = threading.Lock()  # one command at a time
        self.turn = 0  # number of the newest question; older ones may be left from broken connections
        self.waiting = False
        self.at = 0
        self.order, self.answer = "", None

    def online(self):
        with self.cond:
            return self.waiting or self.one.locked() or time.time() - self.at < self.ALIVE

    def poll(self, body):
        """Called by the console."""
        with self.cond:
            self.turn += 1
            me, self.waiting, until = self.turn, True, time.time() + self.HOLD
            if body:
                self.answer = body
            self.cond.notify_all()
            while me == self.turn and not self.order and time.time() < until:
                self.cond.wait(until - time.time())
            if me != self.turn:
                return ""
            self.waiting, self.at = False, time.time()
            order, self.order = self.order, ""
            return order

    def ask(self, order, timeout):
        with self.one, self.cond:
            self.order, self.answer, until = order, None, time.time() + timeout
            self.cond.notify_all()
            while self.answer is None and time.time() < until:
                self.cond.wait(until - time.time())
            self.order = ""
            if self.answer is None:
                raise socket.timeout()
            return self.answer
