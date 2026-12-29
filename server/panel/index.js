/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
"use strict";
const $ = id => document.getElementById(id),
  CATS = { Game: "Games", Media: "Media", Utility: "Tools", Emulator: "Emulators", Plugin: "Plugins" },
  ONE = { Game: "Game", Media: "Media", Utility: "Tool", Emulator: "Emulator", Plugin: "Plugin" };
const PAIRS = [
  ["#D6506B", "#14060A"],
  ["#1B3A2D", "#B8F26B"],
  ["#10243F", "#7CC4FF"],
  ["#E8E4D8", "#15151A"],
  ["#F2B632", "#1A1405"],
  ["#2B1B4A", "#C7A6FF"],
  ["#47200F", "#FFB07A"],
  ["#20222B", "#E9E9EE"],
];
let data = { own: null, logs: [], apps: [], skipped: [], jobs: [], console: null },
  filter = "all",
  query = "",
  cur = null,
  seen = "",
  up = [],
  loaded = false;

function el(tag, props = {}, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props)) k in e ? (e[k] = v) : e.setAttribute(k, v);
  e.append(...kids.filter(k => k != null));
  return e;
}
function svg(id, w, h = w) {
  const s = document.createElementNS("http://www.w3.org/2000/svg", "svg"),
    u = document.createElementNS("http://www.w3.org/2000/svg", "use");
  s.setAttribute("width", w);
  s.setAttribute("height", h);
  s.setAttribute("aria-hidden", "true");
  u.setAttribute("href", "#" + id);
  s.append(u);
  return s;
}
async function api(path, body, headers = {}) {
  const r = await fetch(path, {
    method: body === undefined ? "GET" : "POST",
    body: body instanceof Blob || body === undefined ? body : JSON.stringify(body),
    headers: body === undefined ? {} : { "X-Come2Store": "1", ...headers },
  });
  const j = await r.json().catch(() => ({}));
  if (!r.ok) throw Object.assign(Error(j.error || "Something went wrong. Try again."), { code: r.status });
  return j;
}
const mb = b => (b >= 2 ** 30 ? (b / 2 ** 30).toFixed(1) + " GB" : Math.max(1, Math.round(b / 2 ** 20)) + " MB");
const ver = v => v.replace(/^0+(?=\d)/, "");
const bare = t =>
  t
    .toLowerCase()
    .replace(/ł/g, "l")
    .normalize("NFD")
    .replace(/[\u0300-\u036f]/g, "");
function pair(name) {
  let h = 7;
  for (const b of new TextEncoder().encode(name)) h = (Math.imul(h, 31) + b) >>> 0;
  return PAIRS[(h >>> 3) % 8];
}
/* the package wants a newer system than the console the server has already seen */
const num = v => {
  const m = /^(\d+)\.(\d+)/.exec(v || "");
  return m ? +m[1] * 100 + +m[2] : 0;
};
const tooNew = a => data.console && num(data.console.fw) && num(a.fw) > num(data.console.fw);

function art(a, marks = true) {
  const [bg, fg] = pair(a.name),
    c = el("span", { className: "tile-art" });
  c.style.background = bg;
  c.style.color = fg;
  c.append(
    el("span", { className: "kind", textContent: ONE[a.category] }),
    el("b", { className: "name", translate: false, textContent: a.name }),
  );
  if (a.ihash) {
    c.replaceChildren();
    c.style.background = "var(--bg-raised)";
    const src = `/icons/${a.id}?v=${a.ihash}`,
      img = k => el("img", { className: k, src, alt: "", loading: "lazy" });
    c.append(...(a.custom ? [img("full")] : [img("back"), img("icon")]));
  }
  if (marks) {
    if (a.hidden || a.fresh)
      c.append(el("span", { className: "flag" + (a.hidden ? "" : " new"), textContent: a.hidden ? "Hidden" : "New" }));
    c.append(el("span", { className: "tag", textContent: a.size }));
    const g = a.rate || (tooNew(a) ? 1 : 0);
    if (g)
      c.append(
        el(
          "span",
          {
            className: "badge",
            title: a.rate ? ["", "Poor", "OK", "Great"][g] : "Made for newer firmware than yours",
          },
          svg("g" + g, 22, 18),
        ),
      );
  }
  return c;
}

/* hung app: the server talks to a small program on the PS4 */
let conT;
async function guard(what) {
  const s = $("conSay"),
    b = [$("conTry"), $("conKill")];
  b.forEach(x => (x.disabled = true));
  s.hidden = false;
  s.className = "con-say";
  s.textContent = what === "close" ? "Closing. This can take up to a minute." : "Checking if the PS4 responds.";
  try {
    s.textContent = (await api("/api/hung", { what })).text;
  } catch (x) {
    s.className = "con-say bad";
    s.textContent = x.message;
  }
  b.forEach(x => (x.disabled = false));
}
const calm = () => {
  clearTimeout(conT);
  $("conKill").classList.remove("sure");
  $("conKill").textContent = "Close the frozen app";
};
$("conTry").onclick = () => {
  calm();
  guard("check");
};
$("conKill").onclick = () => {
  if (!$("conKill").classList.contains("sure")) {
    $("conKill").classList.add("sure");
    $("conKill").textContent = "Sure? Unsaved progress will be lost";
    conT = setTimeout(calm, 5000);
    return;
  }
  calm();
  guard("close");
};
$("ownSend").onclick = async () => {
  const s = $("ownSay"),
    b = $("ownSend");
  b.disabled = true;
  s.hidden = false;
  s.className = "con-say";
  s.textContent = "Sending. This can take up to a minute.";
  try {
    s.textContent = (await api("/api/send-update", {})).text;
  } catch (x) {
    s.className = "con-say bad";
    s.textContent = x.message;
  }
  b.disabled = false;
};
/* without https copying works only the old way: select and copy */
$("phoneCopy").onclick = () => {
  getSelection().selectAllChildren($("phoneCmd"));
  const ok = document.execCommand("copy");
  $("phoneCopy").textContent = ok ? "Copied" : "Selected, copy it by hand";
  setTimeout(() => ($("phoneCopy").textContent = "Copy the line"), 3000);
};
$("goCon").onclick = () => $("con").scrollIntoView({ behavior: "smooth" });
const since = s =>
  s < 90
    ? "just now"
    : s < 5400
      ? Math.round(s / 60) + " min ago"
      : s < 129600
        ? Math.round(s / 3600) + " h ago"
        : Math.round(s / 86400) + " days ago";

/* removing takes two clicks; after 4 seconds without the second one the button goes back to "Remove" */
function del(name, what) {
  let t;
  const b = el("button", {
    className: "ghost",
    textContent: "Delete",
    ariaLabel: "Delete " + name,
    async onclick() {
      if (!b.classList.contains("sure")) {
        b.classList.add("sure");
        b.textContent = "Sure?";
        t = setTimeout(() => {
          b.classList.remove("sure");
          b.textContent = "Delete";
        }, 4000);
        return;
      }
      clearTimeout(t);
      b.disabled = true;
      try {
        await api("/api/delete", what);
        await load();
      } catch (x) {
        b.disabled = false;
        b.classList.remove("sure");
        b.textContent = "Delete";
        b.closest("li").querySelector("span").textContent = x.message;
      }
    },
  });
  return b;
}

function draw() {
  $("con").hidden = $("goCon").hidden = !data.console && !data.own;
  $("own").hidden = !data.own;
  $("ownSend").textContent = `Send Come2Store ${ver(data.own || "")} to the PS4`;
  $("logs").hidden = !data.logs.length;
  $("logList").replaceChildren(
    ...data.logs.map(l =>
      el(
        "li",
        {},
        el("div", {}, el("b", { translate: false, textContent: l.name }), el("span", { textContent: since(l.ago) })),
        el("a", {
          className: "ghost",
          href: "/logs/" + l.name,
          target: "_blank",
          rel: "noopener",
          textContent: "Open",
          ariaLabel: "Open " + l.name,
        }),
      ),
    ),
  );
  $("diskNote").textContent =
    `Free space: ${data.free}. The file is deleted from this PC for good, not moved to the Recycle Bin. The app stays on the PS4.`;
  $("phone").hidden = !!data.phone || !data.address;
  if (data.address && $("phoneCmd").textContent !== `curl -sL ${data.address}/phone.sh | bash`)
    $("phoneCmd").textContent = `curl -sL ${data.address}/phone.sh | bash`;
  const vis = data.apps.filter(a => !a.hidden),
    on = data.console && data.console.ago < 25;
  $("title").replaceChildren(
    ...(data.apps.length
      ? [`${vis.length} ${vis.length === 1 ? "item" : "items"} `, el("i", { textContent: "in" }), " store"]
      : ["Your store"]),
  );
  const say = on
    ? data.console.fw
      ? `PS4 ${data.console.fw} connected`
      : "PS4 connected"
    : data.console
      ? "PS4 is asleep"
      : "PS4 is not responding";
  $("ps4").className = "round " + (on ? "on" : "off");
  $("ps4").title = say;
  $("ps4").setAttribute("aria-label", say);
  const key = JSON.stringify([
    data.apps,
    data.skipped,
    filter,
    query,
    data.console && data.console.fw,
    data.logs.map(l => l.name + l.at),
    data.own,
  ]);
  if (key === seen) return;
  const first = seen === "";
  seen = key;
  const pairs = a => Math.max(0, ...(a.players.match(/\d+/g) || [])) > 1;
  const tabs = [
    ["all", "All", () => true],
    ...Object.entries(CATS).map(([k, l]) => [k, l, a => a.category === k]),
    ["pair", "For two", pairs],
    ["hidden", "Hidden", a => a.hidden],
  ]
    .map(t => [...t, data.apps.filter(t[2]).length])
    .filter(t => t[0] === "all" || t[3]);
  if (!tabs.some(t => t[0] === filter)) filter = "all";
  $("tabs").hidden = tabs.length < 3;
  $("tabs").replaceChildren(
    ...tabs.map(([k, l, , n]) => {
      const b = el(
        "button",
        {
          className: "tab" + (k === filter ? " on" : ""),
          onclick() {
            filter = k;
            draw();
            $("tabs").querySelector(".on").focus();
          },
        },
        l,
        el("b", { textContent: n }),
      );
      b.setAttribute("aria-pressed", k === filter);
      return b;
    }),
  );
  const words = bare(query).split(/\s+/).filter(Boolean),
    is = tabs.find(t => t[0] === filter)[2],
    list = data.apps.filter(
      a =>
        is(a) && words.every(w => bare(`${a.name} ${a.title} ${a.author} ${L(ONE[a.category])} ${a.id}`).includes(w)),
    );
  $("grid").replaceChildren(
    ...list.map((a, i) => {
      const t = el(
        "button",
        {
          className: "tile" + (a.hidden ? " off" : ""),
          onclick() {
            open(a);
          },
        },
        art(a),
        el("b", { className: "tile-title", translate: false, textContent: a.name }),
        el(
          "span",
          { className: "tile-facts" },
          a.players ? el("span", {}, svg("people", 16), a.players) : null,
          el("em", { textContent: ONE[a.category] }),
        ),
      );
      t.style.animationDelay = first ? Math.min(i, 8) * 25 + "ms" : "0s";
      if (!first) t.style.animation = "none";
      return t;
    }),
  );
  $("grid").hidden = !list.length;
  $("say").hidden = !!list.length;
  if (!list.length)
    $("say").replaceChildren(
      ...(data.apps.length
        ? [
            el("div", {}, svg("thinking", 92, 81)),
            el(
              "section",
              {},
              el("b", { textContent: "Nothing found" }),
              el("p", { textContent: "Check the spelling or add it to the store." }),
            ),
            el("button", {
              className: "ghost",
              textContent: "Show everything",
              onclick() {
                query = $("q").value = "";
                filter = "all";
                draw();
              },
            }),
          ]
        : [
            el("div", {}, svg("thinking", 92, 81)),
            el(
              "section",
              {},
              el("b", { textContent: "Nothing here yet" }),
              el("p", { textContent: "Add your first package or begin with Come2Start below." }),
            ),
          ]),
    );
  $("skip").hidden = !data.skipped.length;
  $("skipList").replaceChildren(
    ...data.skipped.map(s =>
      el(
        "li",
        {},
        el("div", {}, el("b", { translate: false, textContent: s.file }), el("span", { textContent: s.why })),
        del(s.file, { file: s.file }),
      ),
    ),
  );
  $("disk").hidden = !data.apps.length;
  $("diskList").replaceChildren(
    ...[...data.apps]
      .sort((a, b) => b.bytes - a.bytes)
      .map(a =>
        el(
          "li",
          {},
          el(
            "div",
            {},
            el("b", { translate: false, textContent: a.name }),
            el("span", { textContent: a.size + " · " + a.file.split("/").pop() }),
          ),
          del(a.name, { id: a.id }),
        ),
      ),
  );
  tips();
}

function tips() {
  const n = data.newer || 0;
  $("tips").hidden = $("goTips").hidden = false;
  $("tipList").replaceChildren(
    el(
      "li",
      {},
      el(
        "div",
        {},
        el("b", { translate: false, textContent: "Come2Start" }),
        el("span", {
          textContent: n
            ? `Newer app versions: ${n}`
            : "Tell me what you want to do on your PS4 and I'll find the apps and install them for you.",
        }),
      ),
      el("a", { className: "ghost", href: "/start", textContent: n ? "See" : "Begin" }),
    ),
  );
}

/* downloading and uploading: the panel from the style, the character drinks coffee during the first one */
const live = new Map();
function jobs() {
  const all = [...up, ...data.jobs],
    keys = new Set(all.map(j => j.id));
  for (const [k, v] of live)
    if (!keys.has(k)) {
      v.remove();
      live.delete(k);
    }
  $("jobs").hidden = !all.length;
  let man = false;
  for (const j of all) {
    const stamp = [j.state, j.ask ? 1 : 0, j.wait ? 1 : 0, !man && j.state === "run" ? 1 : 0].join();
    let p = live.get(j.id);
    if (!p || p.stamp !== stamp) {
      const q = p;
      p = el("section", { className: "panel " + j.state });
      p.stamp = stamp;
      const acts = el("div", { className: "acts" });
      if (j.ask) acts.append(el("button", { className: "ghost", textContent: "Replace", onclick: () => j.ask() }));
      if (j.close && j.state !== "ok")
        acts.append(
          el("button", {
            className: "ghost",
            textContent: j.state === "run" ? "Stop" : "Close",
            onclick: () => j.close(),
          }),
        );
      p.h = el("h2");
      p.t = el("p");
      p.i = el("i");
      p.b = el(
        "div",
        { className: "bar", role: "progressbar", ariaLabel: "Progress", ariaValueMin: "0", ariaValueMax: "100" },
        p.i,
      );
      p.append(el("div", {}, p.h, p.t, j.state === "run" ? p.b : null, acts.childNodes.length ? acts : null));
      if (j.state === "ok" || (j.state === "run" && !man))
        p.append(
          el("div", { className: "man", ariaHidden: "true" }, svg(j.state === "ok" ? "hooray" : "coffee", 92, 81)),
        );
      q ? q.replaceWith(p) : $("jobs").append(p);
      live.set(j.id, p);
    }
    if (j.state === "run") man = true;
    const pct = j.total ? j.done / j.total : 0;
    p.h.textContent =
      (j.state === "ok" ? "Done: " : j.state === "bad" ? "" : j.up ? "Adding " : "Downloading ") + j.name;
    p.t.textContent =
      j.state === "ok"
        ? "It will show up on the PS4 in a moment."
        : j.text || (j.total ? `${mb(j.done)} of ${mb(j.total)}` : j.done ? mb(j.done) : "Starting");
    p.i.style.width = pct * 100 + "%";
    p.b.ariaValueNow = String(Math.round(pct * 100));
  }
}

async function load() {
  try {
    data = await api("/api/list");
    loaded = true;
    $("lead").textContent = "Drop a package here and it will be on your PS4 in a moment.";
    draw();
    jobs();
  } catch {
    $("lead").textContent = "The server is not responding. Run start.bat on the PC.";
    $("ps4").className = "round off";
  }
}
let nr = 0;
async function link(url, cat, desc) {
  try {
    await api("/api/link", { url, category: cat, desc });
    await load();
    return true;
  } catch (e) {
    const u = { id: "u" + ++nr, name: "Can't add this link", state: "bad", text: e.message };
    u.close = () => {
      up = up.filter(x => x !== u);
      jobs();
    };
    up.push(u);
    jobs();
    return false;
  }
}
$("link").onsubmit = async e => {
  e.preventDefault();
  const v = $("url").value.trim();
  if (v && (await link(v))) $("url").value = "";
};

/* the first bytes first, so that gigabytes are not sent for nothing */
let queue = Promise.resolve();
async function add(file) {
  const u = {
    id: "u" + ++nr,
    up: true,
    name: file.name.replace(/\.pkg$/i, ""),
    state: "run",
    text: "Waiting for its turn",
    done: 0,
    total: file.size,
  };
  up.push(u);
  const end = () => {
    up = up.filter(x => x !== u);
    jobs();
  };
  u.close = () => {
    u.stop = true;
    u.xhr && u.xhr.abort();
    end();
  };
  const bad = t => {
    u.state = "bad";
    u.text = t;
    u.ask = null;
    jobs();
  };
  jobs();
  const h = new Uint8Array(
    await file
      .slice(0, 128)
      .arrayBuffer()
      .catch(() => new ArrayBuffer(0)),
  );
  if (h.length < 128 || h[0] !== 0x7f || h[1] !== 0x43 || h[2] !== 0x4e || h[3] !== 0x54)
    return bad("This is not a PS4 package. Choose a .pkg file.");
  const tid = String.fromCharCode(...h.slice(0x47, 0x50)),
    old = data.apps.find(a => a.id === tid);
  const send = replace => {
    u.ask = null;
    u.state = "run";
    u.text = "Waiting for its turn";
    jobs();
    queue = queue.then(() =>
      u.stop
        ? 0
        : new Promise(done => {
            const x = (u.xhr = new XMLHttpRequest());
            u.text = "";
            x.open(
              "POST",
              "/api/add?" +
                new URLSearchParams({
                  name: file.name,
                  cat: CATS[filter] ? filter : "",
                  replace: replace ? "1" : "0",
                }),
            );
            x.setRequestHeader("X-Come2Store", "1");
            x.upload.onprogress = e => {
              u.done = e.loaded;
              if (e.loaded === e.total) u.text = "Checking the file";
              jobs();
            };
            x.onload = () => {
              let j = {};
              try {
                j = JSON.parse(x.responseText);
              } catch {}
              if (x.status === 200) {
                u.state = "ok";
                u.text = j.own ? "The PS4 will download it when you open Come2Store" : "";
                setTimeout(end, 5000);
                load().then(() => {
                  const a = data.apps.find(a => a.id === j.id);
                  if (a) u.name = a.name;
                  jobs();
                });
              } else bad(j.error || "It didn't work. Try again.");
              done();
            };
            x.onerror = () => {
              bad("Lost connection to the PC. Add it again.");
              done();
            };
            x.onabort = done;
            x.send(file);
          }),
    );
  };
  if (old) {
    u.state = "bad";
    u.text = `You already have ${old.name}, version ${ver(old.version)}.`;
    u.ask = () => send(true);
    jobs();
  } else send(false);
}
$("pick").onclick = $("goPick").onclick = () => $("file").click();
$("file").onchange = e => {
  [...e.target.files].forEach(add);
  e.target.value = "";
  scrollTo({ top: 0, behavior: "smooth" });
};
let depth = 0;
const files = e => e.dataTransfer && [...e.dataTransfer.types].includes("Files");
addEventListener("dragenter", e => {
  if (files(e)) {
    depth++;
    $("drop").hidden = false;
  }
});
addEventListener("dragleave", e => {
  if (files(e) && --depth <= 0) {
    depth = 0;
    $("drop").hidden = true;
  }
});
addEventListener("dragover", e => {
  if (files(e)) e.preventDefault();
});
addEventListener("drop", e => {
  if (files(e)) {
    e.preventDefault();
    depth = 0;
    $("drop").hidden = true;
    [...e.dataTransfer.files].forEach(add);
  }
});
addEventListener("beforeunload", e => {
  if (up.some(u => u.state === "run")) e.preventDefault();
});

$("findBtn").onclick = () => {
  const o = $("find").classList.toggle("open");
  $("q").tabIndex = o ? 0 : -1;
  if (o) $("q").focus();
  else {
    query = $("q").value = "";
    draw();
  }
};
$("q").oninput = () => {
  query = $("q").value;
  draw();
};
$("q").onkeydown = e => {
  if (e.key === "Escape") $("findBtn").click();
};
$("qrBtn").onclick = async () => {
  try {
    const q = await api("/api/qr"),
      n = q.code.length;
    $("qrArt").innerHTML =
      `<svg viewBox="0 0 ${n} ${n}" shape-rendering="crispEdges" role="img" aria-label="QR code with the remote's address"><path fill="#0d0d10" d="${q.code.flatMap((r, y) => [...r].map((c, x) => (c === "1" ? `M${x} ${y}h1v1h-1z` : ""))).join("")}"/></svg>`;
    $("qrUrl").textContent = q.address;
    $("qrBox").showModal();
  } catch (x) {
    alert(L(x.message));
  }
};
$("qrEnd").onclick = () => $("qrBox").close();
$("qrBox").onclick = e => {
  if (e.target === $("qrBox")) $("qrBox").close();
};
$("goShop").onclick = () => scrollTo({ top: 0, behavior: "smooth" });
$("goTips").onclick = () => $("tips").scrollIntoView({ behavior: "smooth" });
new IntersectionObserver(
  ([e]) => {
    $("goTips").classList.toggle("on", e.isIntersecting);
    $("goShop").classList.toggle("on", !e.isIntersecting);
  },
  { rootMargin: "-45% 0px -45% 0px" },
).observe($("tips"));

/* edit drawer */
let form = {},
  sure = 0;
function seg(id, key, opts) {
  $(id).replaceChildren(
    ...opts.map(([v, l, g]) => {
      const b = el(
        "button",
        {
          type: "button",
          onclick() {
            form[key] = key === "rate" && form.rate === v ? 0 : v;
            seg(id, key, opts);
            $(id).children[opts.findIndex(o => o[0] === v)].focus();
          },
        },
        g ? el("span", {}, svg(g, 30, 25)) : null,
        l,
      );
      b.setAttribute("aria-pressed", form[key] === v);
      return b;
    }),
  );
}
function head(a) {
  const c = art(a, false);
  c.id = "eCover";
  $("eCover").replaceWith(c);
  $("eCoverOld").hidden = !a.custom;
}
function open(a) {
  cur = a;
  sure = 0;
  form = { hidden: a.hidden, category: a.category, rate: a.rate };
  head(a);
  seg("eShow", "hidden", [
    [false, "Visible"],
    [true, "Hidden"],
  ]);
  seg("eCats", "category", Object.entries(CATS));
  seg("eRate", "rate", [
    [3, "Great", "g3"],
    [2, "OK", "g2"],
    [1, "Poor", "g1"],
  ]);
  $("eTitle").textContent = a.name;
  $("eInfo").textContent = [a.size, "version " + ver(a.version), a.fw && "system from " + a.fw.replace("+", "")]
    .filter(Boolean)
    .join(" · ");
  $("eName").value = a.name;
  $("eDesc").value = a.desc;
  $("ePlayers").value = a.players;
  $("eErr").hidden = true;
  $("eDel").textContent = "Delete from disk";
  $("edit").showModal();
  $("edit").scrollTop = 0;
}
const fail = e => {
  $("eErr").textContent = e.message;
  $("eErr").hidden = false;
  $("eErr").scrollIntoView({ block: "nearest" });
};
$("editForm").onsubmit = async e => {
  e.preventDefault();
  try {
    await api("/api/rename", {
      id: cur.id,
      name: $("eName").value,
      desc: $("eDesc").value,
      players: $("ePlayers").value,
      ...form,
    });
    $("edit").close();
    load();
  } catch (x) {
    fail(x);
  }
};
$("eClose").onclick = () => $("edit").close();
$("edit").onclick = e => {
  if (e.target === $("edit")) $("edit").close();
};
$("eDel").onclick = async () => {
  if (!sure) {
    sure = 1;
    $("eDel").textContent = "Really delete?";
    return;
  }
  try {
    await api("/api/delete", { id: cur.id });
    $("edit").close();
    load();
  } catch (x) {
    fail(x);
  }
};
async function setCover(blob) {
  try {
    await api("/api/cover?id=" + encodeURIComponent(cur.id), blob);
    await load();
    cur = data.apps.find(a => a.id === cur.id) || cur;
    head(cur);
  } catch (x) {
    fail(x);
  }
}
$("eCoverNew").onclick = () => $("coverFile").click();
$("eCoverOld").onclick = () => setCover(new Blob([]));
$("coverFile").onchange = async e => {
  const f = e.target.files[0];
  e.target.value = "";
  if (!f) return;
  try {
    const src = URL.createObjectURL(f),
      im = new Image();
    im.src = src;
    await im.decode();
    const W = 600,
      H = 900,
      c = el("canvas", { width: W, height: H }),
      x = c.getContext("2d"),
      iw = im.naturalWidth,
      ih = im.naturalHeight,
      put = k => x.drawImage(im, (W - iw * k) / 2, (H - ih * k) / 2, iw * k, ih * k);
    /* a portrait one fills the cover, any other stands whole on its own blurred copy */
    if (iw / ih < 0.85) put(Math.max(W / iw, H / ih));
    else {
      x.filter = "blur(40px) brightness(.5)";
      put(Math.max(W / iw, H / ih) * 1.25);
      x.filter = "none";
      put(Math.min(W / iw, H / ih));
    }
    URL.revokeObjectURL(src);
    c.toBlob(b => setCover(b), "image/jpeg", 0.9);
  } catch {
    fail(Error("Can't open this image. Try JPG or PNG."));
  }
};

load();
setInterval(() => document.hidden || load(), 2000);
