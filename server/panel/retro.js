/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
let data = null,
  pick = null,
  ps4 = null,
  key = "",
  busy = false,
  moving = false;
const HOW = {
  Dolphin: () => "The games show up in Dolphin by themselves.",
  RetroArch: k =>
    k.name === "BIOS"
      ? "System files from your own console. Some PlayStation 1 games won't start without them."
      : "In RetroArch: Load Content, " + k.where.slice(1).split("/").join(", ") + ".",
};
async function load() {
  if (busy) return;
  busy = true;
  try {
    data = await api("/api/retro");
  } catch (x) {
    if (!data) toast(x.message);
  }
  busy = false;
  draw();
}
function send(k, g) {
  api("/api/retro", { console: k.name, file: g.name })
    .then(() => jobs())
    .catch(x => toast(x.message));
}
const add = k =>
  el("button", {
    className: "ghost",
    textContent: k.games.length ? "Add" : k.name,
    onclick() {
      pick = k;
      $("file").accept = k.ext.map(e => "." + e).join(",");
      $("file").click();
    },
  });
function draw() {
  $("link").textContent =
    ps4 === undefined
      ? "Server not responding"
      : ps4
        ? "PS4 connected"
        : ps4 === null
          ? "Looking for PS4"
          : "PS4 is not listening";
  $("link").className = "link" + (ps4 ? " on" : "");
  if (!data) return;
  const now = JSON.stringify([data, ps4, moving]);
  if (now === key) return;
  key = now;
  const has = data.consoles.filter(k => k.games.length),
    not = data.consoles.filter(k => !k.games.length);
  $("full").replaceChildren(
    ...has.map(k => {
      const wait = k.games.filter(g => g.present === false);
      return el(
        "section",
        { className: "sys" },
        el("h2", {}, el("div", {}, k.name, el("span", { textContent: k.games.length })), add(k)),
        el(
          "ul",
          { className: "games" },
          ...k.games.map(g =>
            el(
              "li",
              {},
              el(
                "div",
                {},
                el("b", { translate: false, textContent: g.name.replace(/\.[^.]+$/, "") }),
                el("small", { textContent: size(g.size) + ", " + g.name.split(".").pop().toUpperCase() }),
              ),
              g.present
                ? el("span", { className: "here", textContent: "On PS4" })
                : el("button", {
                    className: "ghost",
                    textContent: "Send to PS4",
                    disabled: !ps4,
                    onclick(e) {
                      e.target.disabled = true;
                      send(k, g);
                    },
                  }),
            ),
          ),
        ),
        el(
          "p",
          { className: "how" },
          el("span", { textContent: HOW[k.emulator](k) }),
          k.app && k.name !== "BIOS"
            ? el("button", {
                className: "plain",
                textContent: "Open " + k.emulator,
                disabled: !ps4 || moving,
                onclick() {
                  api("/api/control", { command: "open " + k.app })
                    .then(() => toast("Starting " + k.emulator + " on the PS4", true))
                    .catch(x => toast(x.message));
                },
              })
            : null,
          wait.length > 1 && ps4
            ? el("button", {
                className: "plain",
                textContent: "Send all missing",
                onclick(e) {
                  e.target.disabled = true;
                  wait.forEach(g => send(k, g));
                },
              })
            : null,
        ),
      );
    }),
  );
  $("savesGo").disabled = !ps4;
  if (data.backup)
    $("savesT").textContent =
      "Last backup: " +
      data.backup.replace(".", " : ").replace(" : ", ":") +
      ". It's on the PC in the data/saves folder.";
  $("rest").hidden = !not.length;
  $("rest").firstElementChild.textContent = has.length ? "Add another console" : "Add your first game";
  $("none").replaceChildren(...not.map(add));
}
$("file").onchange = () => {
  const k = pick,
    f = [...$("file").files],
    good = f.filter(x => k.ext.includes(x.name.split(".").pop().toLowerCase()));
  $("file").value = "";
  if (good.length < f.length) toast(k.name + " accepts: " + k.ext.join(", "));
  if (good.length)
    sendFiles(
      good,
      x => `/api/retro/add?console=${encodeURIComponent(k.name)}&name=${encodeURIComponent(x.name)}`,
      () => jobs(),
      load,
    );
};
$("savesGo").onclick = async () => {
  $("savesGo").disabled = true;
  try {
    const r = await api("/api/retro", { what: "saves" });
    toast("Copying: " + r.found.map(L).join(", "), true);
  } catch (x) {
    toast(x.message);
  }
  $("savesGo").disabled = !ps4;
  jobs();
};
const jobs = watchJobs((on, ended) => {
  const m = [...all("#jobs .bar")].length > 0,
    was = ps4;
  ps4 = on;
  if (m !== moving || on !== was || ended) {
    moving = m;
    if (on !== was || ended) load();
    else draw();
  }
});
setInterval(() => {
  if (!document.hidden) load();
}, 20000);
load();
