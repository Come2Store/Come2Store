/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
let here = decodeURIComponent(location.hash.slice(1)),
  rows = null,
  carry = null,
  asked = 0,
  on = null,
  marks = null,
  look = null; /* carry: {what (what), source (from): [paths]}, marks: selected names or null */
const SORT = [
  ["A to Z", () => 0],
  ["Largest", (a, b) => b.size - a.size],
  ["Newest", (a, b) => b.when - a.when],
];
let sort = 0;
try {
  sort = +localStorage.getItem("sort") || 0;
} catch {}
const SHOWS = /\.(png|jpe?g|gif|webp|bmp|txt|log|ini|cfg|json|xml|md|csv|srt)$/i,
  PICTURE = /\.(png|jpe?g|gif|webp|bmp)$/i;
const ico = (n, s = 24) => {
  const t = document.createElement("template");
  t.innerHTML = `<svg width="${s}" height="${s}" aria-hidden="true"><use href="#${n}"/></svg>`;
  return t.content.firstChild;
};
const label = p => (p === "/data" ? "PS4 drive" : p.replace(/^\/usb(\d)$/, (m, n) => "USB drive " + (+n + 1))),
  leaf = p => (p.split("/").length < 3 ? label(p) : p.slice(p.lastIndexOf("/") + 1));
const when = t =>
  t
    ? new Date(t * 1000).toLocaleDateString(LANG === "pl" ? "pl-PL" : "en-GB", {
        day: "numeric",
        month: "short",
        year: "numeric",
      })
    : "";
const LOCKED = ["/data/goldhen", "/data/payloads"];

async function load(quiet) {
  const n = ++asked,
    want = here;
  if (!quiet) {
    rows = null;
    draw();
  }
  try {
    const r = (await api("/api/files?where=" + encodeURIComponent(want))).entries;
    if (n !== asked) return;
    rows = r;
    on = true;
  } catch (x) {
    if (n !== asked) return;
    if (x.closed) {
      on = false;
    } else {
      toast(x.message);
      if (want && x.code === 409 && !quiet) {
        open(want.slice(0, want.lastIndexOf("/")));
        return;
      }
      rows = rows || [];
    }
  }
  draw();
}
function open(p) {
  here = p;
  marks = null;
  $("find").value = "";
  const h = p ? "#" + encodeURIComponent(p) : "#";
  if (location.hash !== h && (p || location.hash)) history.pushState(null, "", p ? h : location.pathname);
  load();
  scrollTo(0, 0);
}
addEventListener("popstate", () => {
  here = decodeURIComponent(location.hash.slice(1));
  marks = null;
  $("find").value = "";
  load();
});

function draw() {
  $("link").textContent =
    on === undefined
      ? "Server not responding"
      : on
        ? "PS4 connected"
        : on === null
          ? "Looking for PS4"
          : "PS4 is not listening";
  $("link").className = "link" + (on ? " on" : "");
  $("off").hidden = on !== false;
  $("browse").hidden = !on;
  if (!on) return;
  const parts = here.split("/").slice(1);
  $("path").hidden = !here;
  $("path").replaceChildren(
    el("button", {
      textContent: "PS4",
      onclick() {
        open("");
      },
    }),
    ...parts.slice(0, -1).flatMap((n, i) => {
      const p = "/" + parts.slice(0, i + 1).join("/");
      return [
        ico("further", 16),
        el("button", {
          translate: !i,
          textContent: leaf(p),
          onclick() {
            open(p);
          },
        }),
      ];
    }),
  );
  $("title").translate = parts.length < 2;
  $("title").textContent = here ? leaf(here) : "Files on your PS4";
  $("start").hidden = !here;
  $("paste").hidden = $("drop1").hidden = !carry;
  if (carry) $("paste").textContent = (carry.what === "copy" ? "Copy here: " : "Move here: ") + many(carry.source);
  const note = t => {
    $("hint").textContent = t;
    $("hint").hidden = !t;
  };
  $("tools").hidden = !here || !rows || !rows.length;
  $("sort").textContent = SORT[sort][0];
  $("multi").hidden = !!marks;
  $("picked").hidden = !marks;
  if (marks) $("pickedN").textContent = "Selected: " + marks.size;
  for (const i of ["pCopy", "pMove", "pGet", "pDel"]) $(i).disabled = !marks || !marks.size;
  if (!rows) {
    $("list").replaceChildren();
    $("list").hidden = true;
    note("Asking the PS4");
    return;
  }
  const q = $("find").value.trim().toLowerCase(),
    view = here
      ? [...rows]
          .filter(e => e.name.toLowerCase().includes(q))
          .sort((a, b) => b.folder - a.folder || SORT[sort][1](a, b))
      : rows;
  $("list").hidden = !view.length;
  note(
    !rows.length
      ? "This folder is empty."
      : !view.length
        ? "Nothing found."
        : !here
          ? "You only see the data drive and USB drives. System folders can't be touched from here."
          : "",
  );
  $("list").replaceChildren(
    ...view.map(e => {
      const p = here ? here + "/" + e.name : e.name,
        name = here ? e.name : label(e.name),
        mark = marks && marks.has(e.name);
      if (marks)
        return el(
          "li",
          { className: mark ? "on" : "" },
          el(
            "button",
            {
              className: "name" + (e.folder ? " dir" : ""),
              ariaPressed: String(mark),
              onclick() {
                mark ? marks.delete(e.name) : marks.add(e.name);
                draw();
              },
            },
            el("i", { className: "tick" }),
            ico(e.folder ? "folder" : "file"),
            el(
              "span",
              {},
              el("b", { translate: !here, textContent: name }),
              e.folder ? null : el("small", { textContent: size(e.size) }),
            ),
          ),
        );
      if (!here)
        return el(
          "li",
          {},
          el(
            "button",
            {
              className: "name dir",
              onclick() {
                open(p);
              },
            },
            ico(p === "/data" ? "folder" : "usb"),
            el(
              "span",
              {},
              el("b", { translate: !here, textContent: name }),
              e.when ? el("small", { textContent: `${size(e.size)} free of ${size(e.when)}` }) : null,
              e.when
                ? el("div", { className: "room" }, el("i", { style: `width:${100 - (e.size / e.when) * 100}%` }))
                : null,
            ),
          ),
        );
      return el(
        "li",
        {},
        el(
          "button",
          {
            className: "name" + (e.folder ? " dir" : ""),
            onclick() {
              e.folder ? open(p) : menu(p, e);
            },
          },
          ico(e.folder ? "folder" : "file"),
          el(
            "span",
            {},
            el("b", { translate: !here, textContent: name }),
            e.folder ? null : el("small", { textContent: [size(e.size), when(e.when)].filter(Boolean).join(", ") }),
          ),
        ),
        el(
          "button",
          {
            className: "more",
            ariaLabel: "Actions for " + name,
            onclick() {
              menu(p, e);
            },
          },
          ico("more"),
        ),
      );
    }),
  );
}
const many = l => (l.length === 1 ? leaf(l[0]) : l.length + " items");
function take(what, l) {
  carry = { what, source: l };
  marks = null;
  draw();
  toast("Now open the folder where it should go", true);
}

/* dialog: buttons are [text, class, what to do]. Closes by itself unless the function returns true */
function ask(title, text, buttons, value) {
  $("boxT").textContent = title;
  $("boxP").textContent = text || "";
  $("boxP").hidden = !text;
  $("boxI").hidden = value == null;
  $("boxI").value = value || "";
  $("boxA").replaceChildren(
    ...buttons.map(([t, c, f], i) =>
      el("button", {
        textContent: t,
        className: c,
        type: i || value == null ? "button" : "submit",
        onclick(e) {
          e.preventDefault();
          if (!f || !f()) $("box").close();
        },
      }),
    ),
  );
  if (!$("box").open) $("box").showModal();
  if (value != null) {
    $("boxI").focus();
    const d = value.lastIndexOf(".");
    $("boxI").setSelectionRange(0, d > 0 ? d : value.length);
  }
  return true;
}
$("box").onclick = e => {
  if (e.target === $("box")) $("box").close();
};
const run = d =>
  api("/api/files", d)
    .then(() => {
      load(true);
      jobs();
    })
    .catch(x => toast(x.message));

function menu(p, e) {
  const fixed = LOCKED.includes(p.toLowerCase()),
    b = [];
  if (!e.folder && SHOWS.test(e.name) && e.size <= (PICTURE.test(e.name) ? 25 : 1) * 2 ** 20)
    b.push([
      "Preview",
      "cta",
      () => {
        peek(p, e);
      },
    ]);
  b.push([
    e.folder ? "Download as ZIP" : "Download",
    b.length ? "ghost" : "cta",
    () => {
      run({ what: "send", where: p, folder: e.folder });
    },
  ]);
  b.push(["Copy somewhere else", "ghost", () => take("copy", [p])]);
  if (!fixed) b.push(["Move somewhere else", "ghost", () => take("move", [p])]);
  if (!fixed)
    b.push(
      [
        "Rename",
        "ghost",
        () =>
          ask(
            "Rename",
            e.name,
            [
              [
                "Save",
                "cta",
                () => {
                  const n = $("boxI").value.trim();
                  if (n && n !== e.name) run({ what: "rename", where: p, name: n });
                },
              ],
              ["Cancel", "ghost"],
            ],
            e.name,
          ),
      ],
      [
        "Delete",
        "ghost",
        () =>
          ask(
            "Delete from the PS4?",
            e.name + (e.folder ? ", with everything inside." : ".") + " This can't be undone.",
            [
              [
                "Delete for good",
                "ghost sure",
                () => {
                  run({ what: "delete", where: p });
                },
              ],
              ["Keep", "ghost"],
            ],
          ),
      ],
    );
  b.push(["Close", "ghost"]);
  ask(
    e.name,
    fixed ? "GoldHEN needs this folder, so it can't be deleted or renamed." : e.folder ? "Folder" : size(e.size),
    b,
  );
}

$("mk").onclick = () =>
  ask(
    "New folder",
    "",
    [
      [
        "Create",
        "cta",
        () => {
          const n = $("boxI").value.trim();
          if (n) run({ what: "folder", where: here, name: n });
        },
      ],
      ["Cancel", "ghost"],
    ],
    "",
  );
/* several things at once: jobs go in order, so we send them one after another */
async function each(l, f) {
  for (const p of l)
    try {
      await api("/api/files", f(p));
    } catch (x) {
      toast(leaf(p) + ": " + x.message);
    }
  jobs();
}
$("paste").onclick = () => {
  const c = carry,
    to = here;
  carry = null;
  draw();
  each(c.source, p => ({ what: c.what, where: p, target: to }));
};
$("find").oninput = draw;
$("sort").onclick = () => {
  sort = (sort + 1) % SORT.length;
  try {
    localStorage.setItem("sort", sort);
  } catch {}
  draw();
};
$("multi").onclick = () => {
  marks = new Set();
  draw();
};
$("pEnd").onclick = () => {
  marks = null;
  draw();
};
const chosen = () => rows.filter(e => marks.has(e.name)),
  paths = l => l.map(e => here + "/" + e.name),
  free = l => {
    const ok = l.filter(e => !LOCKED.includes((here + "/" + e.name).toLowerCase()));
    if (ok.length < l.length) toast("Skipping folders that GoldHEN needs");
    return ok;
  };
$("pAll").onclick = () => {
  const q = $("find").value.trim().toLowerCase(),
    v = rows.filter(e => e.name.toLowerCase().includes(q));
  v.every(e => marks.has(e.name)) ? marks.clear() : v.forEach(e => marks.add(e.name));
  draw();
};
$("pCopy").onclick = () => take("copy", paths(chosen()));
$("pMove").onclick = () => {
  const l = free(chosen());
  if (l.length) take("move", paths(l));
};
$("pGet").onclick = () => {
  const l = chosen(),
    h = here;
  marks = null;
  draw();
  each(l, e => ({ what: "send", where: h + "/" + e.name, folder: e.folder }));
};
$("pDel").onclick = () => {
  const l = paths(free(chosen()));
  if (l.length)
    ask(
      "Delete from the PS4?",
      l.slice(0, 6).map(leaf).join(", ") +
        (l.length > 6 ? ` and ${l.length - 6} more` : "") +
        ". Folders are deleted with everything inside. This can't be undone.",
      [
        [
          "Delete for good",
          "ghost sure",
          () => {
            marks = null;
            draw();
            each(l, p => ({ what: "delete", where: p }));
          },
        ],
        ["Keep", "ghost"],
      ],
    );
};
/* preview: the console hands the file over for a moment, without leaving it in the downloads folder */
async function peek(p, e) {
  const me = (look = {});
  $("lookT").translate = false;
  $("lookT").textContent = e.name;
  $("lookB").replaceChildren(el("p", { textContent: "Downloading from the PS4" }));
  $("look").showModal();
  try {
    const u = "/preview/" + (await api("/api/files", { what: "preview", where: p })).preview,
      body = PICTURE.test(e.name)
        ? el("img", { src: u, alt: e.name })
        : el("pre", { textContent: await (await fetch(u)).text() });
    if (look === me) $("lookB").replaceChildren(body);
  } catch (x) {
    if (look === me) $("look").close();
    toast(x.message);
  }
}
$("lookEnd").onclick = () => $("look").close();
$("look").onclose = () => (look = null);
$("look").onclick = e => {
  if (e.target === $("look")) $("look").close();
};
$("drop1").onclick = () => {
  carry = null;
  draw();
};
function send(files) {
  /* a whole folder arrives as paths: Folder/sub/file.txt */
  const to = here,
    sub = f => {
      const r = f.webkitRelativePath || "",
        i = r.lastIndexOf("/");
      return i > 0 ? "/" + r.slice(0, i) : "";
    };
  const have = new Set((rows || []).map(e => e.name)),
    twice = files.filter(f => have.has((f.webkitRelativePath || f.name).split("/")[0].normalize("NFC")));
  const go = over =>
    sendFiles(
      files.filter(f => over || !twice.includes(f)),
      f =>
        `/api/files/upload?where=${encodeURIComponent(to + sub(f))}&name=${encodeURIComponent(f.name)}${over ? "&replace=1" : ""}`,
      () => jobs(),
    );
  if (twice.length)
    ask(
      "Already there",
      twice
        .map(f => f.name)
        .slice(0, 4)
        .join(", ") + (twice.length > 4 ? ` i ${twice.length - 4} other` : ""),
      [
        [
          "Replace",
          "cta",
          () => {
            go(true);
          },
        ],
        [
          "Skip these",
          "ghost",
          () => {
            go(false);
          },
        ],
        ["Cancel", "ghost"],
      ],
    );
  else go(false);
}
$("pickDir").onclick = () => $("dir").click();
$("dir").onchange = () => {
  const f = [...$("dir").files];
  $("dir").value = "";
  if (f.length > 300) toast("Too many files at once. Upload this folder in parts (up to 300 files).");
  else if (f.length) send(f);
};
if (!("webkitdirectory" in $("dir")) || matchMedia("(pointer: coarse)").matches) $("pickDir").hidden = true;
$("pick").onclick = () => $("file").click();
$("file").onchange = () => {
  send([...$("file").files]);
  $("file").value = "";
};
let over = 0;
addEventListener("dragenter", e => {
  if (here && on && e.dataTransfer.types.includes("Files")) {
    over++;
    $("drop").hidden = false;
  }
});
addEventListener("dragleave", () => {
  if (over && !--over) $("drop").hidden = true;
});
addEventListener("dragover", e => e.preventDefault());
addEventListener("drop", e => {
  e.preventDefault();
  over = 0;
  $("drop").hidden = true;
  if (here && on) {
    const f = [...e.dataTransfer.items]
      .map(i => i.webkitGetAsEntry && i.webkitGetAsEntry())
      .some(x => x && x.isDirectory);
    if (f) toast("You can't drop a whole folder. Select the files inside it.");
    else send([...e.dataTransfer.files]);
  }
});

const jobs = watchJobs((ps4, ended) => {
  const was = on;
  if (ps4 === on && !ended) return;
  if (ps4 && was !== true) load();
  else if (ended && ps4) load(true);
  else {
    on = ps4;
    draw();
  }
});
