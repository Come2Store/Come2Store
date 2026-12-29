/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
"use strict";
/* Shared by Come2Control, Come2Files and Come2Retro */
const $ = id => document.getElementById(id),
  all = q => document.querySelectorAll(q);
let toastT;
function el(tag, props = {}, ...kids) {
  const e = Object.assign(document.createElement(tag), props);
  e.append(...kids.filter(k => k != null));
  return e;
}
async function api(path, body) {
  const r = await fetch(
    path,
    body === undefined ? {} : { method: "POST", headers: { "X-Come2Store": "1" }, body: JSON.stringify(body) },
  ).catch(() => {
    throw Error("The PC is not responding. Check that the server window is open.");
  });
  const j = await r.json().catch(() => ({}));
  if (!r.ok) throw Object.assign(Error(j.error || "Something went wrong."), { closed: !!j.closed, code: r.status });
  return j;
}
function toast(t, calm) {
  $("toast").textContent = t;
  $("toast").classList.toggle("calm", !!calm);
  $("toast").hidden = false;
  clearTimeout(toastT);
  toastT = setTimeout(() => ($("toast").hidden = true), 4000);
}
const size = b => {
  for (const [n, u] of [
    [2 ** 30, " GB"],
    [2 ** 20, " MB"],
    [1024, " KB"],
  ])
    if (b >= n) return (b / n).toFixed(b / n < 10 && u !== " KB" ? 1 : 0) + u;
  return b + " B";
};
/* a file to the server, with progress. fetch does not show it, so XMLHttpRequest */
function upload(path, file, onStep, job = {}) {
  return new Promise((ok, no) => {
    const x = new XMLHttpRequest();
    job.stop = () => x.abort();
    x.open("POST", path);
    x.setRequestHeader("X-Come2Store", "1");
    x.upload.onprogress = e => onStep(e.loaded, e.total);
    x.onload = () => {
      let j = {};
      try {
        j = JSON.parse(x.responseText);
      } catch {}
      if (x.status === 200) ok(j);
      else no(Object.assign(Error(j.error || "Something went wrong."), { code: x.status }));
    };
    x.onerror = () => no(Error("The PC is not responding. Check that the server window is open."));
    x.onabort = () => no(Object.assign(Error("Stopped"), { stopped: true }));
    x.send(file);
  });
}

/* Panel of jobs on the PS4 and of uploads from the browser. watchJobs(whenSomethingEnds) returns a function that refreshes right away. */
const sending = []; /* what the browser is sending to the computer now */
function watchJobs(done) {
  let ready = false,
    timer,
    busy = false;
  const gone = new Set(),
    ended = new Set();
  const row = (title, state, part, stop, extra) =>
    el(
      "li",
      {},
      el(
        "div",
        {},
        el("b", { textContent: title }),
        el("span", { textContent: state }),
        part == null ? null : bar(part),
      ),
      extra,
      stop ? el("button", { className: "ghost", textContent: "Stop", onclick: stop }) : null,
    );
  const bar = p => {
    const i = el("i");
    i.style.width = Math.round(p * 100) + "%";
    return el("div", { className: "bar" }, i);
  };
  const say = (j, on, jobs) =>
    j.state === "waiting"
      ? on
        ? jobs.some(k => k.pause && k.state === "running")
          ? "Waiting for you to return to Come2Store on the PS4"
          : "Waiting for its turn"
        : "Waiting for you to open Come2Store on the PS4"
      : j.state === "running"
        ? j.pause
          ? "Paused because the PS4 menu is open. Return to Come2Store to continue."
          : j.total > 1000
            ? `${size(j.finished)} of ${size(j.total)}`
            : "Working"
        : j.state === "done"
          ? j.file
            ? "Saved on the PC in the data\\from-ps4 folder"
            : "Done"
          : j.text || "Stopped";
  async function tick() {
    clearTimeout(timer);
    if (busy) return;
    busy = true;
    let on = null,
      jobs = [];
    try {
      const r = await api("/api/jobs");
      on = r.ps4;
      jobs = r.jobs;
    } catch (x) {
      on = undefined;
    }
    busy = false;
    const live = j => j.state === "waiting" || j.state === "running",
      show = jobs.filter(
        j => live(j) || (!gone.has(j.id) && j.ago < (j.state !== "error" && !j.file ? 6 : 900)),
      ); /* finished ones disappear by themselves, errors and downloaded files wait */
    const list = [
      ...sending.map(u => row(u.name, `From the browser to the PC: ${Math.round(u.part * 100)}%`, u.part, u.stop)),
      ...show.reverse().map(j =>
        row(
          j.title,
          say(j, on, jobs),
          live(j) ? (j.total ? Math.min(1, j.finished / j.total) : 0) : null,
          live(j) ? () => api("/api/jobs", { stop: j.id }).then(tick) : null,
          j.file
            ? el("a", {
                className: "ghost",
                href: "/from-ps4/" + encodeURIComponent(j.file),
                textContent: "Save here",
              })
            : null,
        ),
      ),
    ];
    $("jobs").replaceChildren(...list);
    $("jobsBox").hidden = !list.length;
    $("jobsClear").hidden = !show.some(j => !live(j));
    $("jobsClear").onclick = () => {
      jobs.forEach(j => live(j) || gone.add(j.id));
      tick();
    };
    show.forEach((j, i) => {
      if (j.state === "error") $("jobs").children[sending.length + i].classList.add("bad");
    });
    const fresh = jobs.filter(j => !live(j) && !ended.has(j.id));
    fresh.forEach(j => ended.add(j.id));
    done(on, ready && fresh.length > 0);
    ready = true;
    if (!document.hidden) timer = setTimeout(tick, jobs.some(live) || sending.length ? 700 : 2000);
  }
  document.addEventListener("visibilitychange", () => {
    if (!document.hidden) tick();
  });
  tick();
  return tick;
}
/* sends files one after another; path(file) gives the address. refresh tells the panel to show progress */
async function sendFiles(files, path, refresh, again) {
  const wait = [...files].map(f => ({
    name: f.name,
    part: 0,
    file: f,
    stop() {
      this.off = true;
      refresh();
    },
  }));
  sending.push(...wait);
  refresh();
  for (const u of wait) {
    const job = {};
    try {
      if (!u.off) {
        u.stop = () => job.stop();
        await upload(path(u.file), u.file, (a, b) => (u.part = b ? a / b : 0), job);
      }
    } catch (x) {
      if (!x.stopped) toast(u.name + ": " + x.message);
    }
    sending.splice(sending.indexOf(u), 1);
    refresh();
  }
  again && again();
}
/* a guard: closing the tab while sending would interrupt it */
addEventListener("beforeunload", e => {
  if (sending.length) e.preventDefault();
});
