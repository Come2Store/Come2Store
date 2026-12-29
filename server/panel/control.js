/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
let tab = "film",
  st = { app: null, state: {}, movies: [] },
  seenAt = 0,
  busy = 0,
  hp = null,
  drag = null,
  waiting = null;
/* commands go one after another, so that fast tapping does not change their order */
let line = Promise.resolve();
function send(c) {
  if (navigator.vibrate) navigator.vibrate(8);
  line = line
    .then(() => api("/api/control", { command: c }))
    .then(() => {
      setTimeout(poll, 220);
      setTimeout(poll, 600);
    })
    .catch(x => toast(x.message));
  return line;
}
const hms = s => {
  s = Math.max(0, Math.round(s));
  const h = Math.floor(s / 3600),
    m = Math.floor(s / 60) % 60;
  return (h ? h + ":" + String(m).padStart(2, "0") : m) + ":" + String(s % 60).padStart(2, "0");
};
const raw = t => el("bdi", { translate: false, textContent: t }); /* a name we do not translate */
const named = f => (f.serial ? [raw(f.serial + ", "), el("bdi", { textContent: f.part })] : [raw(f.title)]);
const fill = r => r.style.setProperty("--p", (r.max > 0 ? (r.value / r.max) * 100 : 0) + "%");

async function poll() {
  if (busy) return;
  busy = 1;
  try {
    st = await api("/api/control");
    seenAt = performance.now();
    if (Date.now() < volTill) st.state.volume = $("vol").value;
  } catch (x) {
    st = { app: null, state: {}, movies: st.movies, err: x.message };
  }
  busy = 0;
  draw();
}
const position = () => {
  const s = st.state;
  let t = +s.time || 0;
  if (s.state === "playing" && s.pause !== "1") t += (performance.now() - seenAt) / 1000;
  return Math.min(t, +s.length || t);
};
function draw() {
  const s = st.state,
    on = !!st.app,
    playing = on && !!s.film,
    between = on && !playing && s.countdown != null;
  if (waiting && (s.film === waiting.id || Date.now() > waiting.till)) waiting = null;
  $("link").textContent = st.err
    ? "Server not responding"
    : on
      ? st.app === "watch"
        ? "Come2Watch"
        : "Come2Store"
      : st.rescue
        ? "PS4 on standby"
        : "PS4 is not listening";
  $("link").className = "link" + (on || st.rescue ? " on" : "");
  $("off").hidden = on || tab === "ears" || (tab === "film" && !!waiting);
  for (const t of ["film", "pad", "ears", "app"]) $("t-" + t).hidden = t !== tab || (t !== "ears" && !$("off").hidden);
  for (const b of all("[data-t]")) b.setAttribute("aria-selected", b.dataset.t === tab);
  document.querySelector("main").classList.toggle("flat", tab === "pad" || (tab === "film" && playing));
  $("resc").textContent = st.rescue
    ? "Running in the background on the PS4."
    : "Not responding. Restart the PS4 with GoldHEN to bring it back.";
  $("now").hidden = !playing;
  $("pick").hidden = playing || between;
  $("next").hidden = !between;
  if (between) {
    $("nextT").textContent = +s.countdown < 0 ? "Still watching?" : `Next episode in ${s.countdown} s`;
    $("nextN").textContent = s.following || "";
  }
  if (playing) {
    const f0 = st.movies.find(x => x.id === s.film);
    $("title").replaceChildren(...(f0 ? named(f0) : [raw(s.title)]));
    $("note").textContent = s.caption || (s.state === "opening" ? "Opening the movie" : "");
    const p = s.pause === "1";
    if ($("pp").dataset.p !== String(p)) {
      $("pp").dataset.p = p;
      $("pp").innerHTML = `<svg width="46" height="46"><use href="#${p ? "play" : "stop"}"/></svg>`;
      $("pp").setAttribute("aria-label", p ? "Play" : "Pause");
    }
    for (const b of all("#now button:not([data-any]), #time, #more [data-c]:not([data-any]), #more .tune button"))
      b.disabled = s.state !== "playing";
    const f = st.movies.find(x => x.id === s.film),
      serial = !!(f && f.serial);
    $("now").dataset.serial = +serial;
    $("epNext").hidden = $("epPrev").hidden = !serial;
    $("epNext").disabled = !s.following;
    const p10 = +s.shift || 0,
      ms = +s.delay || 0;
    $("subsN").textContent = p10 ? `${Math.abs(p10 / 10)} s ${p10 > 0 ? "later" : "earlier"}` : "No shift";
    $("syncN").textContent = ms + " ms";
    if (drag !== "vol") {
      $("vol").value = s.volume || 100;
      fill($("vol"));
    }
    loudness();
    tick();
  } else {
    films();
    if ($("more").open) $("more").close();
  }
}
function loudness() {
  $("volN").textContent = $("vol").value + "%";
  $("loud").textContent = $("vol").value + "%";
}
function tick() {
  if (!st.state.film) return;
  const len = +st.state.length || 0;
  $("time").max = Math.max(1, len);
  if (drag !== "time") $("time").value = position();
  fill($("time"));
  $("at").textContent = hms(drag === "time" ? +$("time").value : position());
  $("len").textContent = len ? hms(len) : "";
}
let filmsKey = "";
function films() {
  const key = JSON.stringify([st.movies, waiting]);
  if (key === filmsKey) return;
  filmsKey = key;
  const open = new Set([...all("#films details[open]")].map(d => d.dataset.s)),
    seen = f => f.at < 0,
    half = f => f.at > 5;
  const row = (f, name) => {
    const w = waiting && waiting.id === f.id;
    return el(
      "li",
      {},
      el(
        "button",
        {
          disabled: !!f.why,
          className: w ? "on" : "",
          onclick() {
            waiting = { id: f.id, till: Date.now() + 20000 };
            send("play " + f.id);
            draw();
          },
        },
        el(
          "div",
          {},
          ...(name ? [name] : named(f)),
          f.why
            ? el("small", { textContent: f.why })
            : half(f)
              ? el("small", { textContent: hms(f.seconds - f.at) + " left" })
              : null,
        ),
        el("span", { textContent: w ? "Starting" : seen(f) ? "Watched" : f.seconds ? hms(f.seconds) : "" }),
        half(f) && f.seconds
          ? el("i", { className: "part", style: `width:${Math.min(100, (f.at / f.seconds) * 100)}%` })
          : null,
      ),
    );
  };
  const list = (...l) => el("ul", { className: "rows" }, ...l),
    out = [],
    shows = new Map();
  for (const f of st.movies) if (f.serial) shows.set(f.serial, [...(shows.get(f.serial) || []), f]);
  /* to finish: interrupted movies, and from every series the episode after the last watched one */
  const go = st.movies.filter(f => half(f) && !f.why);
  for (const l of shows.values()) {
    const i = l.map(seen).lastIndexOf(true),
      n = l[i + 1];
    if (i >= 0 && n && !seen(n) && !n.why && !l.some(half)) go.push(n);
  }
  go.sort((a, b) => b.last - a.last);
  if (go.length) out.push(el("h2", { textContent: "Continue watching" }), list(...go.slice(0, 5).map(f => row(f))));
  if (shows.size) {
    out.push(el("h2", { textContent: "Series" }));
    for (const [n, l] of shows) {
      const d = el(
        "details",
        { open: open.has(n) },
        el(
          "summary",
          {},
          raw(n),
          el("small", {
            textContent: l.filter(seen).length ? `${l.filter(seen).length} of ${l.length}` : l.length + " odc.",
          }),
        ),
        list(...l.map(f => row(f, f.part[0].toUpperCase() + f.part.slice(1)))),
      );
      d.dataset.s = n;
      out.push(d);
    }
  }
  const solo = st.movies.filter(f => !f.serial);
  if (solo.length) {
    if (out.length) out.push(el("h2", { textContent: "Movies" }));
    out.push(list(...solo.map(f => row(f))));
  }
  $("films").replaceChildren(...out);
  if (!st.movies.length)
    $("films").replaceChildren(
      el("p", {
        className: "sub",
        textContent: "Put movies in the data\\movies folder on your PC. They will show up here.",
      }),
    );
}

for (const b of all("[data-c]")) b.onclick = () => send(b.dataset.c);
/* volume on the dial: a tap is 5%, holding goes on (but above 100% only by tapping) */
let volTill = 0;
function louder(d, held) {
  const v = Math.max(0, Math.min(held && d > 0 ? Math.max(100, +$("vol").value) : 200, +$("vol").value + d));
  if (v === +$("vol").value) return;
  $("vol").value = st.state.volume = v;
  volTill = Date.now() + 1500;
  fill($("vol"));
  loudness();
  send("volume " + v);
}
for (const b of all("[data-v]")) {
  let t,
    held = false;
  const up = () => {
    clearTimeout(t);
    clearInterval(t);
  };
  b.onpointerdown = () => {
    held = false;
    up();
    t = setTimeout(() => {
      held = true;
      t = setInterval(() => louder(+b.dataset.v, true), 160);
    }, 400);
  };
  b.onpointerup = b.onpointercancel = b.onpointerleave = up;
  b.oncontextmenu = e => e.preventDefault();
  b.onclick = () => {
    if (!held) louder(+b.dataset.v);
    held = false;
  };
}
$("moreGo").onclick = () => $("more").showModal();
$("moreEnd").onclick = () => $("more").close();
$("more").onclick = e => {
  if (e.target === $("more")) $("more").close();
};
/* Rotate: full screen on its side, also with rotation locked. iPhone does not allow it, so there is no button there */
if (
  document.documentElement.requestFullscreen &&
  screen.orientation &&
  screen.orientation.lock &&
  matchMedia("(pointer: coarse)").matches
) {
  $("turn").hidden = false;
  $("turn").onclick = async () => {
    if (document.fullscreenElement) {
      document.exitFullscreen();
      return;
    }
    try {
      await document.documentElement.requestFullscreen();
      await screen.orientation.lock("landscape");
    } catch {
      toast("Turn the phone by hand. If nothing changes, turn on auto-rotate.", true);
    }
  };
}
const sync = d => {
  st.state.delay = Math.max(-300, Math.min(1000, (+st.state.delay || 0) + d));
  send("delay " + st.state.delay);
  draw();
};
$("syncL").onclick = () => sync(-50);
$("syncM").onclick = () => sync(50);
/* two taps: the first one asks */
for (const b of all("[data-rescue]")) {
  const name = b.textContent;
  let t;
  const calm = () => {
    clearTimeout(t);
    b.classList.remove("sure");
    b.textContent = name;
  };
  b.onclick = async () => {
    if (!b.classList.contains("sure")) {
      b.classList.add("sure");
      b.textContent = "Sure? Unsaved progress will be lost";
      t = setTimeout(calm, 4000);
      return;
    }
    calm();
    b.disabled = true;
    b.textContent = "Closing";
    try {
      toast((await api("/api/hung", { what: "close" })).text, true);
    } catch (x) {
      toast(x.message);
    }
    b.disabled = false;
    b.textContent = name;
  };
}
$("time").oninput = () => {
  drag = "time";
  tick();
};
$("time").onchange = () => {
  const v = Math.round($("time").value);
  st.state.time = v;
  seenAt = performance.now();
  drag = null;
  send("goto " + v);
};
$("vol").oninput = () => {
  drag = "vol";
  fill($("vol"));
  loudness();
};
$("vol").onchange = () => {
  st.state.volume = $("vol").value;
  send("volume " + $("vol").value).then(() => (drag = null));
};
/* buttons: right on touch; arrows repeat while held */
for (const b of all("[data-k]")) {
  let t;
  const up = () => {
      clearInterval(t);
      clearTimeout(t);
      b.classList.remove("down");
    },
    go = () => send("k " + b.dataset.k);
  b.onpointerdown = e => {
    e.preventDefault();
    b.setPointerCapture(e.pointerId);
    b.classList.add("down");
    go();
    if ("UDLR".includes(b.dataset.k)) t = setTimeout(() => (t = setInterval(go, 170)), 380);
  };
  b.onpointerup = b.onpointercancel = b.onlostpointercapture = up;
  b.oncontextmenu = e => e.preventDefault();
  b.onkeydown = e => {
    if (e.key === "Enter" || e.key === " ") {
      e.preventDefault();
      go();
    }
  };
}

/* headphones: Come2Listen on the PS4 */
let hpBusy = false;
async function ears() {
  if (tab !== "ears" || document.hidden || hpBusy) return;
  let err = "";
  try {
    hp = await api("/api/listen");
  } catch (x) {
    hp = null;
    err = x.message;
  }
  const ok = !!(hp && hp.works);
  $("hp").hidden = !ok;
  $("hpSay").hidden = ok;
  if (!ok) {
    $("hpOn").hidden = !hp;
    $("hpSayT").textContent = hp ? "Headphones are ready" : "Can't see your headphones";
    $("hpErr").textContent = hp
      ? "Come2Listen plays PS4 sound on Bluetooth headphones. Turn it on once after starting the console."
      : err;
    return;
  }
  const live = hp.state === 1 || hp.state === 2 || hp.state === 3,
    has = /[1-9A-F]/i.test(hp.address);
  $("hpName").translate = !hp.name;
  $("hpName").textContent = hp.name || "Choose headphones";
  $("hpState").textContent =
    hp.ours && !live && hp.text
      ? hp.text
      : [
          "Disconnected",
          "Connecting",
          "Sound is playing on your headphones",
          "Connection lost, still trying",
          "Can't connect",
          "Searching",
        ][hp.state] || "";
  $("hpGo").textContent = live ? "Disconnect" : "Connect";
  $("hpGo").disabled = !has;
  $("hpGo").onclick = () => phone({ what: live ? "disconnect" : "connect" });
  if (drag !== "hp") {
    $("hpVol").value = hp.volume;
    $("hpVolN").textContent = hp.volume + "%";
    fill($("hpVol"));
  }
  for (const [b, k] of [
    ["hpBass", "bass"],
    ["hpNight", "night"],
    ["hpTv", "tv"],
  ]) {
    $(b).setAttribute("aria-pressed", hp[k]);
    $(b).onclick = () => phone({ what: k, count: hp[k] ? 0 : 1 });
  }
  const T = [0, 15, 30, 60],
    q = T.includes(hp.silence) ? hp.silence : 0;
  $("hpQuiet").textContent = q ? `Disconnects after ${q} min of silence` : "Never disconnects by itself";
  $("hpQuiet").onclick = () => phone({ what: "silence", count: T[(T.indexOf(q) + 1) % 4] });
  const known = new Set(hp.saved.map(d => d.address)),
    row = (d, what) =>
      el(
        "li",
        {},
        el(
          "button",
          {
            className: d.address === hp.address ? "on" : "",
            onclick() {
              phone({ what, address: d.address });
            },
          },
          raw(d.name),
          el("span", {
            textContent: d.address === hp.address ? "Selected" : what === "select" ? "New" : "Connect",
          }),
        ),
      );
  $("hpList").replaceChildren(
    ...hp.saved.map(d => row(d, "saved")),
    ...hp.beside.filter(d => !known.has(d.address)).map(d => row(d, "select")),
  );
  if (!$("hpList").children.length)
    $("hpList").append(
      el(
        "li",
        {},
        el("p", {
          className: "sub",
          textContent: "None yet. Put your headphones in pairing mode and tap Search.",
        }),
      ),
    );
  $("hpScan").textContent = hp.searching ? "Searching" : "Search for new ones";
  $("hpScan").disabled = hp.searching;
  $("hpScan").onclick = () => phone({ what: "search" });
  $("hpSwap").hidden = hp.ours;
}
const phone = d =>
  api("/api/listen", d)
    .then(ears)
    .catch(x => toast(x.message));
for (const id of ["hpOn", "hpSwap"])
  $(id).onclick = async () => {
    const b = $(id),
      t = b.textContent;
    hpBusy = true;
    b.disabled = true;
    b.textContent = "Starting";
    try {
      await api("/api/listen", { what: "enable" });
    } catch (x) {
      toast(x.message);
    }
    hpBusy = false;
    b.disabled = false;
    b.textContent = t;
    ears();
  };
$("hpVol").oninput = () => {
  drag = "hp";
  fill($("hpVol"));
  $("hpVolN").textContent = $("hpVol").value + "%";
};
$("hpVol").onchange = () => phone({ what: "volume", count: +$("hpVol").value }).then(() => (drag = null));

/* apps */
async function apps() {
  try {
    const l = (await api("/api/list")).apps.filter(a => !a.hidden);
    $("apps").replaceChildren(
      ...l.map(a =>
        el(
          "li",
          {},
          el(
            "button",
            {
              onclick() {
                send("open " + a.id);
              },
            },
            raw(a.name),
            el("span", { textContent: "Open" }),
          ),
        ),
      ),
    );
  } catch (x) {
    toast(x.message);
  }
}

function go(t) {
  tab = t;
  try {
    sessionStorage.setItem("tab", t);
  } catch {}
  draw();
  if (t === "ears") ears();
  if (t === "app") apps();
  scrollTo(0, 0);
}
for (const b of all("[data-t]")) b.onclick = () => go(b.dataset.t);
setInterval(() => {
  if (!document.hidden) poll();
}, 1000);
setInterval(ears, 3000);
setInterval(() => {
  if (!document.hidden) tick();
}, 250);
document.onvisibilitychange = () => {
  if (!document.hidden) poll();
};
let first = "film";
try {
  first = sessionStorage.getItem("tab") || first;
} catch {}
go(first);
poll();
