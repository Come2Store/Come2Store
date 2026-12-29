/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
let data = null,
  key = "",
  picked = new Set(),
  goals = new Set();
const T = t => t[LANG] || t.pl,
  ACTIVE = ["downloading", "queue", "waiting", "error"],
  post = b =>
    api("/api/start", b)
      .then(load)
      .catch(x => toast(x.message));
const sure = a => ["yes", "likely", "author", "since", "yours-yes"].includes(a.mark);
function mark(a) {
  const fw = data.fw,
    [t, c] = {
      "yours-yes": ["Works for you", "good"],
      "yours-no": ["Doesn't work for you", "bad"],
      yes: [`Works on ${fw}`, "good"],
      likely: [`Seems to work on ${fw}`, ""],
      no: [`Doesn't work on ${fw}`, "bad"],
      author: [
        a.author.includes("*") ? "The author says it works on any firmware" : `The author says it works on ${fw}`,
        "",
      ],
      since: [`Works on ${a.since}, newer should too`, ""],
      other: [`The author tested it on ${a.author.join(", ")}`, ""],
      none: [fw ? `Nobody has tested it on ${fw}` : "Nobody has tested it on your firmware", ""],
    }[a.mark];
  return el("span", { className: "mark " + c, textContent: t });
}
const name = a => el("b", { translate: false, textContent: a.name }),
  words = a => el("p", { translate: false, textContent: T(a.desc) }),
  note = a => (T(a.note) ? el("p", { className: "note", translate: false, textContent: T(a.note) }) : null);
const fits = a => a.goals.some(c => goals.has(c)),
  idle = a => !ACTIVE.includes(a.state),
  has = a => a.on_ps4 && a.state === "present";
function working(a) {
  const text =
      a.state === "downloading"
        ? `PC is downloading ${a.percent}%`
        : a.state === "queue"
          ? "In the queue"
          : a.state === "waiting"
            ? data.ps4
              ? "PS4 is installing it"
              : "Waiting for you to open Come2Store on the PS4"
            : a.error,
    i = el("i");
  i.style.width = a.percent + "%";
  return el(
    "li",
    {},
    el(
      "div",
      { className: "t" },
      name(a),
      el("span", { className: "mark" + (a.state === "error" ? " bad" : ""), textContent: text }),
      a.state === "downloading" ? el("div", { className: "bar" }, i) : null,
      a.state === "waiting" ? note(a) : null,
    ),
    a.state === "error" && a.source
      ? el("button", {
          className: "ghost side",
          textContent: "Try again",
          onclick() {
            post({ what: "download", keys: [a.key] });
          },
        })
      : null,
    a.state === "downloading"
      ? null
      : el("button", {
          className: "ghost side",
          textContent: a.state === "error" ? "Hide" : "Stop",
          onclick() {
            post({ what: "cancel", key: a.key });
          },
        }),
  );
}
const offer = a =>
  el(
    "li",
    {},
    el(
      "label",
      {},
      el("input", {
        type: "checkbox",
        checked: picked.has(a.key),
        disabled: has(a),
        onchange(e) {
          picked[e.target.checked ? "add" : "delete"](a.key);
          button();
        },
      }),
      el(
        "div",
        { className: "t" },
        name(a),
        has(a) ? el("span", { className: "mark good", textContent: "On your PS4" }) : mark(a),
        words(a),
        note(a),
      ),
    ),
  );
function report(a) {
  const q = new URLSearchParams({
    title: `${a.name} ${a.version}: ${a.mine === "yes" ? "works" : "does not work"} on ${data.fw || "?"}`,
    body: `App: ${a.name} ${a.version}\nFirmware: ${data.fw || "?"}\nResult: ${a.mine === "yes" ? "works" : "does not work"}\nGoldHEN version, PS4 model and notes: `,
  });
  return data.report + "?" + q;
}
function have(a) {
  const say = (v, t) => {
    const b = el("button", {
      className: "ghost",
      textContent: t,
      onclick() {
        post({ what: "works", key: a.key, result: a.mine === v ? "" : v });
      },
    });
    b.setAttribute("aria-pressed", a.mine === v);
    return b;
  };
  return el(
    "li",
    { className: "stack" },
    el(
      "div",
      { className: "t" },
      name(a),
      a.mine === "no"
        ? el(
            "ul",
            { className: "help" },
            el("li", {
              textContent:
                "Black screen: open Come2Store on the PS4 once, it creates the missing folders, then try again.",
            }),
            el("li", { textContent: "Frozen: close the app from the store page, under Frozen." }),
            el("li", { textContent: "PS4 shuts down: close other apps first, above all the browser." }),
          )
        : note(a),
      a.mine
        ? el(
            "p",
            {},
            el("a", {
              href: report(a),
              target: "_blank",
              rel: "noopener",
              style: "color:var(--accent)",
              textContent: "Share the result on GitHub",
            }),
          )
        : null,
    ),
    el("div", { className: "works" }, say("yes", "Works"), say("no", "Doesn't work")),
  );
}
const news = n => {
  const a = data.apps.find(x => x.id === n.id);
  return el(
    "li",
    {},
    el(
      "div",
      { className: "t" },
      el("b", { translate: false, textContent: n.name }),
      el("span", { className: "mark", textContent: `You have ${n.version}, the author released ${n.latest}` }),
    ),
    a && idle(a)
      ? el("button", {
          className: "ghost side",
          textContent: "Update",
          onclick() {
            post({ what: "download", keys: [a.key] });
          },
        })
      : null,
  );
};
function button() {
  const n = [...picked].filter(k => data.apps.some(a => a.key === k && fits(a) && idle(a) && !has(a)));
  $("go").disabled = !n.length;
  $("go").textContent = n.length ? `Install on PS4 (${n.length})` : "Install on PS4";
  $("go").onclick = () => {
    goals.clear();
    picked.clear();
    post({ what: "download", keys: n }).then(() => scrollTo({ top: 0, behavior: "smooth" }));
  };
  $("goNote").textContent = data.ps4
    ? "Installation starts right away. Keep Come2Store open on the PS4."
    : "I'll download them now. They install when you open Come2Store on the PS4.";
}
function draw() {
  const now = JSON.stringify([data, [...goals]]);
  if (now === key) return;
  key = now;
  $("link").textContent = data.ps4 ? "PS4 connected" : "PS4 is not listening";
  $("link").className = "link" + (data.ps4 ? " on" : "");
  const apps = data.apps,
    busy = apps.filter(a => !idle(a)),
    show = apps.filter(a => fits(a) && idle(a)),
    mine = apps.filter(a => a.on_ps4 && idle(a));
  $("work").hidden = !busy.length;
  $("workList").replaceChildren(...busy.map(working));
  $("goals").replaceChildren(
    ...data.goals.map(g => {
      const on = goals.has(g.key),
        b = el(
          "button",
          {
            type: "button",
            onclick() {
              goals[on ? "delete" : "add"](g.key);
              if (!on) apps.filter(a => a.goals.includes(g.key) && sure(a) && !has(a)).forEach(a => picked.add(a.key));
              draw();
            },
          },
          el("b", { translate: false, textContent: T(g.name) }),
          el("small", { translate: false, textContent: T(g.desc) }),
        );
      b.setAttribute("aria-pressed", on);
      return b;
    }),
  );
  $("offer").hidden = !show.length;
  $("offerList").replaceChildren(...show.map(offer));
  button();
  $("newBox").hidden = !data.newer.length;
  $("newList").replaceChildren(...data.newer.map(news));
  $("haveBox").hidden = !mine.length;
  $("haveList").replaceChildren(...mine.map(have));
  $("checkBox").hidden = false;
  $("again").disabled = data.looking;
  $("check").replaceChildren(
    ...data.checkup.map(c =>
      el(
        "li",
        { className: c.ok === null ? "" : c.ok ? "good" : "bad" },
        el("i"),
        el("div", {}, el("b", { textContent: c.title }), el("span", { textContent: c.text })),
      ),
    ),
  );
}
async function load() {
  try {
    data = await api("/api/start");
    draw();
  } catch (x) {
    $("link").textContent = "Server not responding";
    $("link").className = "link";
    if (!data) toast(x.message);
  }
}
$("again").onclick = () => post({ what: "check" }).then(() => toast("Asking the authors for newer versions", true));
setInterval(() => {
  if (!document.hidden) load();
}, 2000);
load();
