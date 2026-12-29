/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* Come2Start: what you want to do, what it suggests, installing.
   The data comes from the server (start.c), and the ordinary queue installs (tasks.c). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "boot.h"
#include "lang.h"
#include "net.h"

wizard_t wiz = {.sent = -1};

static int app_by_tid(const char* tid) {
    if (ui.ready && tid[0])
        for (int i = 0; i < catalog.count; i++)
            if (!strcmp(catalog.apps[i].tid, tid)) return i;
    return -1;
}

void start_show(bool on) {
    if (on) {
        wiz.step = ST_GOALS;
        wiz.goal = wiz.row = 0;
        wiz.t0 = wiz.open_at = ui.now;
        memset(wiz.goals, 0, sizeof wiz.goals);
        memset(wiz.pick, 0, sizeof wiz.pick);
    }
    start_watch(on);
    tween_to(&wiz.in, on ? 1 : 0, 0.28f, ui.now);
    if (!on) wiz.step = ST_OFF;
}

/* new people see Come2Start right away, but only once */
void start_first_time(void) {
    char p[600];
    snprintf(p, sizeof p, "%s/start-seen.txt", plat_data_dir());
    FILE* f = fopen(p, "r");
    if (f) {
        fclose(f);
        return;
    }
    if ((f = fopen(p, "w"))) fclose(f);
    if (f && (catalog.count < 4 || boot_alone())) start_show(true);
}

static void start_log(const char* what, const char* tid, const char* text) {
    size_t n = strlen(wiz.log);
    snprintf(wiz.log + n, sizeof wiz.log - n, "%s\t%s\t%s\n", what, tid, text);
    wiz.need = true;
}

/* a task has finished: if Come2Start ordered it, the server must know */
void start_ended(int app, tstate_t s) {
    const char* tid = catalog.apps[app].tid;
    for (int i = 0; i < wiz.nmine; i++) {
        if (strcmp(wiz.mine[i], tid)) continue;
        memmove(wiz.mine[i], wiz.mine[i + 1], sizeof wiz.mine[0] * (size_t)(--wiz.nmine - i));
        if (s == T_DONE)
            start_log("finished", tid, "");
        else
            start_log("error", tid, s == T_FAILED ? tr(tasks_get(app).error) : tr("Cancelled on the PS4"));
        return;
    }
}

static void start_report(void) {
    size_t size = 4096 + (size_t)catalog.count * 16, n = 0;
    uint64_t room, all;
    char* r = malloc(size);
    if (!r) return;
    r[0] = 0;
    if (plat_space(plat_temp_dir(), &room, &all))
        n += (size_t)snprintf(r, size, "free\t%llu\ntotal\t%llu\n", (unsigned long long)room,
                              (unsigned long long)all);
    for (int i = 0; i < catalog.count; i++)
        if (tasks_installed(i)) n += (size_t)snprintf(r + n, size - n, "have\t%.9s\n", catalog.apps[i].tid);
    snprintf(r + n, size - n, "%s", wiz.log);
    wiz.sent = (int)strlen(wiz.log);
    wiz.need = false;
    start_sync(r);
}

/* the task of this app, when something can be done with it on the installing screen */
static tstate_t start_task(const start_app_t* a) {
    int i = app_by_tid(a->tid);
    return i >= 0 ? tasks_get(i).state : T_IDLE;
}

static void start_install(int app) {
    if (wiz.nmine >= START_APPS) return;
    snprintf(wiz.mine[wiz.nmine++], sizeof wiz.mine[0], "%s", catalog.apps[app].tid);
    tasks_start(app);
}

void start_tick(void) {
    char tid[12];
    bool again;
    if (wiz.sent >= 0 && !start_syncing()) {
        if (start_failed()) {
            wiz.need = true;
            wiz.again_at = ui.now + 10;
        } else
            memmove(wiz.log, wiz.log + wiz.sent, strlen(wiz.log + wiz.sent) + 1);
        wiz.sent = -1;
    }
    static start_view_t fresh;
    if (start_get(&fresh)) {
        bool same = fresh.napps == wiz.v.napps && fresh.ngoals == wiz.v.ngoals;
        for (int i = 0; same && i < fresh.napps; i++) same = !strcmp(fresh.app[i].key, wiz.v.app[i].key);
        /* a different list has come: choose again */
        if (!same) {
            memset(wiz.pick, 0, sizeof wiz.pick);
            wiz.step = wiz.step ? ST_GOALS : ST_OFF;
        }
        wiz.v = fresh;
    }
    if (!ui.ready || (boot_offline() && !boot_solo()) || tasks_unchecked() || net_paused || wiz.sent >= 0)
        return;
    if (boot_solo()) wiz.need = false; /* there is nobody to report to */
    if (wiz.need) {
        if (ui.now >= wiz.again_at) start_report();
        return;
    }
    while (!wiz.need && start_want(tid, &again)) {
        int app = app_by_tid(tid);
        if (app < 0) continue; /* not on the list yet; we ask again after a refresh */
        if (tasks_installed(app) && !again)
            start_log("finished", tid, "");
        else
            start_install(app);
    }
}

static bool start_has(const start_app_t* a) {
    int i = app_by_tid(a->tid);
    return i >= 0 && tasks_installed(i);
}

static bool start_news(const start_app_t* a) { return !strcmp(a->state, "latest"); }

static bool start_fits(const start_app_t* a) { /* fits the selected goals */
    char list[104];
    snprintf(list, sizeof list, ",%s,", a->goals);
    for (int g = 0; g < wiz.v.ngoals; g++) {
        char k[20];
        snprintf(k, sizeof k, ",%s,", wiz.v.goal[g].key);
        if (wiz.goals[g] && strstr(list, k)) return true;
    }
    return false;
}

static int start_rows(int* out) {
    int n = 0;
    for (int i = 0; i < wiz.v.napps; i++)
        if (wiz.step == ST_GO ? wiz.pick[i] : start_fits(&wiz.v.app[i])) out[n++] = i;
    return n;
}

static rgba start_mark(const start_app_t* a, char* out, size_t n) {
    const char *m = a->mark, *fw = wiz.v.fw;
    if (!strcmp(m, "yours-yes")) {
        snprintf(out, n, "%s", tr("Works for you"));
        return LIME;
    }
    if (!strcmp(m, "yours-no")) {
        snprintf(out, n, "%s", tr("Doesn't work for you"));
        return ORANGE;
    }
    if (!strcmp(m, "yes")) {
        snprintf(out, n, tr("Works on %s"), fw);
        return LIME;
    }
    if (!strcmp(m, "likely")) {
        snprintf(out, n, tr("Seems to work on %s"), fw);
        return TEXT;
    }
    if (!strcmp(m, "no")) {
        snprintf(out, n, tr("Doesn't work on %s"), fw);
        return ORANGE;
    }
    if (!strcmp(m, "author") && a->author[0] == '*') {
        snprintf(out, n, "%s", tr("The author says it works on any firmware"));
        return TEXT;
    }
    if (!strcmp(m, "author")) {
        snprintf(out, n, tr("The author says it works on %s"), fw);
        return TEXT;
    }
    if (!strcmp(m, "since")) {
        snprintf(out, n, tr("Works on %s, newer should too"), a->author);
        return TEXT;
    }
    if (!strcmp(m, "other")) {
        snprintf(out, n, tr("The author tested it on %s"), a->author);
        return DIM;
    }
    snprintf(out, n, fw[0] ? tr("Nobody has tested it on %s") : tr("Nobody has tested it on your firmware"),
             fw);
    return DIM;
}

/* we select by ourselves only what someone has said works */
static bool start_sure(const start_app_t* a) {
    return !strcmp(a->mark, "yes") || !strcmp(a->mark, "likely") || !strcmp(a->mark, "author") ||
           !strcmp(a->mark, "since") || !strcmp(a->mark, "yours-yes");
}

/* installation state: text, color, progress (-1: no bar); true when something is still going on */
static bool start_state(const start_app_t* a, char* out, size_t n, rgba* c, float* part) {
    int i = app_by_tid(a->tid);
    task_view_t t = tasks_get(i);
    *c = DIM;
    *part = -1;
    out[0] = 0;
    if (i >= 0 && t.state == T_DOWNLOADING && !t.total) {
        snprintf(out, n, "%s", tr("Connecting"));
        *c = TEXT;
        return true;
    }
    if (i >= 0 && t.state == T_DOWNLOADING) {
        snprintf(out, n, tr("Copying to PS4 %d%%"), (int)(t.progress * 100));
        *part = t.progress;
        *c = TEXT;
        return true;
    }
    if (i >= 0 && t.state == T_INSTALLING) {
        snprintf(out, n, tr("Installing %d%%"), (int)(t.progress * 100));
        *part = t.progress;
        *c = TEXT;
        return true;
    }
    if (!strcmp(a->state, "downloading")) {
        snprintf(out, n, tr("PC is downloading %d%%"), a->part);
        *part = a->part / 100.f;
        *c = TEXT;
        return true;
    }
    if (!strcmp(a->state, "queue") || (i >= 0 && t.state == T_QUEUED)) {
        snprintf(out, n, "%s", tr("In the queue"));
        return true;
    }
    if (!strcmp(a->state, "error")) {
        snprintf(out, n, "%s", tr(a->error));
        *c = ORANGE;
        return false;
    }
    if (i >= 0 && t.state == T_FAILED) {
        snprintf(out, n, "%s", tr(t.error));
        *c = ORANGE;
        return false;
    }
    if (i >= 0 && t.state == T_CANCELLED) {
        snprintf(out, n, "%s", tr("Cancelled on the PS4"));
        *c = ORANGE;
        return false;
    }
    if (!strcmp(a->state, "waiting")) {
        snprintf(out, n, "%s", tr("Starting soon"));
        return true;
    }
    if (start_has(a)) {
        snprintf(out, n, "%s", tr("Done"));
        *c = LIME;
        return false;
    }
    snprintf(out, n, "%s", tr("Waiting"));
    return true;
}

static void draw_goals(float a) {
    static const art_t who[START_GOALS] = {A_COFFEE, A_HOORAY, A_WAVE, A_THINKING, A_STANDING, A_ADD};
    const float w = (VW - 2 * M - 2 * 32) / 3, h = 296;
    gfx_text(T_H1, M - 2, 204, "What do you want to do on your PS4?", with_alpha(TEXT, a));
    gfx_text(T_LEAD, M, 254, "Pick what you like. I'll take care of the apps, folders and setup.",
             with_alpha(DIM, a));
    for (int i = 0; i < wiz.v.ngoals; i++) {
        float x = M + (i % 3) * (w + 32), y = 306 + (i / 3) * (h + 40),
              in = a * rise(ui.now, wiz.t0, 0.04f * i, 0.3f);
        bool on = wiz.goals[i];
        gfx_rrect(x, y, w, h, 22, with_alpha(on ? mix_rgba(RAISED, LIME, 0.09f) : RAISED, in));
        outline(x, y, w, h, 22, 2, with_alpha(on ? mix_rgba(LINE, LIME, 0.5f) : LINE, in));
        gfx_text_fit(T_H2, x + 30, y + 66, w - 110, wiz.v.goal[i].name, with_alpha(TEXT, in));
        gfx_text_wrap(T_GHOST, x + 30, y + 110, w - 60, 32, 2, wiz.v.goal[i].desc, with_alpha(DIM, in));
        if (on) art_draw(A_DONE, x + w - 68, y + 34, 38, in);
        figure(who[i], x + w - 100, y + h - 2, 140, wiz.t0, 0.05f * i, in);
        if (i == wiz.goal) focus_ring(x, y, w, h, 22, in);
    }
    hint_t f[] = {{BTN_CROSS, "Select"}, {BTN_SQUARE, "See suggestions"}, {BTN_CIRCLE, "Close"}};
    footer(f, 3, a);
}

static void draw_picks(float a) {
    int rows[START_APPS], n = start_rows(rows), left = 0, ready = 0;
    const float lw = 1090, px = M + lw + 48, pw = VW - M - px, top = 300;
    float h = fminf(104, (VH - FOOT - 24 - top) / (n ? n : 1));
    char t[260];
    bool go = wiz.step == ST_GO;
    for (int k = 0; k < n; k++) {
        const start_app_t* p = &wiz.v.app[rows[k]];
        float y = top + k * h, part, in = a * rise(ui.now, wiz.t0, 0.03f * k, 0.25f);
        rgba c;
        bool have = start_has(p) && !start_news(p), on = wiz.pick[rows[k]];
        float cy = y + h / 2 - 5, x = M + 24;
        gfx_rrect(M, y, lw, h - 10, 16, with_alpha(RAISED, in));
        if (go) {
            left += start_state(p, t, sizeof t, &c, &part);
            ready += c.r == LIME.r && c.g == LIME.g;
        } else {
            if (have)
                art_draw(A_DONE, x + 1, cy - 17, 34, in);
            else {
                outline(x, cy - 17, 34, 34, 9, 3, with_alpha(on ? LIME : LINE2, in));
                if (on) gfx_rrect(x + 8, cy - 9, 18, 18, 5, with_alpha(LIME, in));
            }
            x += 58;
            if (have) {
                snprintf(t, sizeof t, "%s", tr("On your PS4"));
                c = DIM;
            } else if (start_has(p)) {
                snprintf(t, sizeof t, "%s", tr("Newer version available"));
                c = LIME;
            } else
                c = start_mark(p, t, sizeof t);
            part = -1;
        }
        float sw = fminf(gfx_text_w(T_GHOST, t), 560);
        gfx_text_fit(T_BTN, x, cy + 10, lw - 80 - sw - (x - M), p->name, with_alpha(TEXT, in));
        gfx_text_fit(T_GHOST, M + lw - 28 - sw, cy + 9, 561, t, with_alpha(c, in));
        if (part >= 0) {
            gfx_rrect(M + 24, y + h - 22, lw - 48, 5, 2.5f, with_alpha(LINE2, in));
            if (part > 0.01f) gfx_rrect(M + 24, y + h - 22, (lw - 48) * part, 5, 2.5f, with_alpha(LIME, in));
        }
        if (k == wiz.row) focus_ring(M, y, lw, h - 10, 16, in);
    }

    bool done = go && n && !left;
    gfx_text(T_H1, M - 2, 204,
             !go          ? "My suggestions"
             : !done      ? "Installing"
             : ready == n ? "Done"
                          : "Almost done",
             with_alpha(TEXT, a));
    gfx_text_fit(
        T_LEAD, M, 254, VW - 2 * M,
        !go ? "I selected the apps someone has reported as working. Pick the others if you want to try them."
        : !done      ? "You can close this, I'll finish in the background. Keep Come2Store open."
        : ready == n ? "Select an app and press X to open it."
                     : "Some of them failed. Select one to see why.",
        with_alpha(DIM, a));
    if (n) { /* on the right: the description and what to know before launching */
        const start_app_t* p = &wiz.v.app[rows[wiz.row < n ? wiz.row : n - 1]];
        gfx_text_fit(T_H2, px, top + 36, pw, p->name, with_alpha(TEXT, a));
        float y = top + 84 + 36 * gfx_text_wrap(T_LEAD, px, top + 84, pw, 36, 6, p->desc, with_alpha(DIM, a));
        rgba c;
        float part;
        /* on an error the whole reason, because it does not fit in the line */
        if (go) start_state(p, t, sizeof t, &c, &part);
        if (!go || c.r != ORANGE.r) c = start_mark(p, t, sizeof t);
        y += 14 + 34 * gfx_text_wrap(T_GHOST, px, y + 14, pw, 34, 4, t, with_alpha(c, a));
        if (p->note[0]) {
            hline(px, y + 8, pw, a);
            gfx_text(T_BTN, px, y + 56, "Before you start", with_alpha(ORANGE, a));
            gfx_text_wrap(T_GHOST, px, y + 96, pw, 34, 8, p->note, with_alpha(TEXT, a));
        }
        if (go) figure(done ? A_HOORAY : A_COFFEE, VW - M - 90, VH - FOOT - 2, 150, wiz.t0, 0, a);
    }
    int marked = 0;
    for (int k = 0; k < n; k++) marked += wiz.pick[rows[k]];
    char all[60];
    snprintf(all, sizeof all, tr("Install (%d)"), marked);
    hint_t f[4];
    int k = 0;
    tstate_t now = go && n ? start_task(&wiz.v.app[rows[wiz.row < n ? wiz.row : 0]]) : T_IDLE;
    if (now == T_QUEUED || now == T_DOWNLOADING)
        f[k++] = (hint_t){BTN_SQUARE, "Stop"};
    else if (now == T_FAILED || now == T_CANCELLED)
        f[k++] = (hint_t){BTN_SQUARE, "Try again"};
    if (!go)
        f[k++] = (hint_t){BTN_CROSS, "Select"};
    else if (n && start_has(&wiz.v.app[rows[wiz.row < n ? wiz.row : 0]]))
        f[k++] = (hint_t){BTN_CROSS, "Launch"};
    if (!go && marked) f[k++] = (hint_t){BTN_SQUARE, all};
    f[k++] = (hint_t){BTN_CIRCLE, go ? "Close" : "Back"};
    footer(f, k, a);
}

void draw_start(float a) {
    if (a <= 0.01f) return;
    gfx_rect(0, 0, VW, VH, with_alpha(BG, a));
    float x = M + gfx_text(T_LOGO, M, 57, "COME2", with_alpha(TEXT, a));
    gfx_text(T_LOGO, x, 57, "START", with_alpha(LIME, a));
    hline(0, BAR, VW, a);
    if (!wiz.v.ready) {
        if (ui.now - wiz.open_at > 4)
            say(A_THINKING, "Your PC doesn't know Come2Start",
                "Close the server window on your PC and run start.bat again.\nIf that doesn't help, download the new Come2Store.",
                NULL, a);
        else
            say(A_COFFEE, "Asking your PC", "One moment.", NULL, a);
        static const hint_t f[] = {{BTN_CIRCLE, "Close"}};
        footer(f, 1, a);
    } else if (wiz.step == ST_PICK || wiz.step == ST_GO)
        draw_picks(a);
    else
        draw_goals(a);
}

void start_input(const input_t* in) {
    int rows[START_APPS], n = wiz.step > ST_GOALS ? start_rows(rows) : 0;
    if (in->pressed & BTN_CIRCLE) {
        if (wiz.step == ST_PICK) {
            wiz.step = ST_GOALS;
            wiz.t0 = ui.now;
        } else
            start_show(false);
        return;
    }
    if (!wiz.v.ready) return;
    if (wiz.step == ST_GOALS) {
        int g = wiz.goal;
        if ((in->fire & BTN_LEFT) && g % 3) g--;
        if ((in->fire & BTN_RIGHT) && g % 3 < 2) g++;
        if ((in->fire & BTN_UP) && g >= 3) g -= 3;
        if ((in->fire & BTN_DOWN) && g < 3) g += 3;
        if (g < wiz.v.ngoals) wiz.goal = g;
        if (in->pressed & BTN_CROSS) wiz.goals[wiz.goal] = !wiz.goals[wiz.goal];
        if (in->pressed & BTN_SQUARE) {
            bool any = false;
            for (int i = 0; i < wiz.v.ngoals; i++) any |= wiz.goals[i];
            if (!any) {
                toast(ORANGE, "Select something with X first");
                return;
            }
            for (int i = 0; i < wiz.v.napps; i++) {
                const start_app_t* p = &wiz.v.app[i];
                wiz.pick[i] = start_fits(p) && start_sure(p) && (!start_has(p) || start_news(p));
            }
            wiz.step = ST_PICK;
            wiz.row = 0;
            wiz.t0 = ui.now;
        }
        return;
    }
    if (!n) return;
    if (wiz.row >= n) wiz.row = n - 1;
    if (in->fire & BTN_UP) wiz.row = (wiz.row + n - 1) % n;
    if (in->fire & BTN_DOWN) wiz.row = (wiz.row + 1) % n;
    const start_app_t* p = &wiz.v.app[rows[wiz.row]];
    if (wiz.step == ST_GO) {
        tstate_t s = start_task(p);
        if ((in->pressed & BTN_CROSS) && start_has(p))
            launch(app_by_tid(p->tid));
        else if (!(in->pressed & BTN_SQUARE))
            return;
        else if (s == T_QUEUED || s == T_DOWNLOADING)
            tasks_cancel(app_by_tid(p->tid));
        else if (s == T_FAILED || s == T_CANCELLED)
            start_install(app_by_tid(p->tid));
        return;
    }
    if (in->pressed & BTN_CROSS) {
        if (start_has(p) && !start_news(p))
            toast(LIME, "%s is already on your PS4", p->name);
        else
            wiz.pick[rows[wiz.row]] = !wiz.pick[rows[wiz.row]];
    }
    if (in->pressed & BTN_SQUARE) {
        char keys[400] = "";
        size_t len = 0;
        for (int i = 0; i < wiz.v.napps; i++) {
            wiz.pick[i] = wiz.pick[i] && start_fits(&wiz.v.app[i]);
            if (wiz.pick[i] && len + 26 < sizeof keys)
                len +=
                    (size_t)snprintf(keys + len, sizeof keys - len, "%s%s", len ? "," : "", wiz.v.app[i].key);
        }
        if (!len) return;
        start_choose(keys);
        wiz.step = ST_GO;
        wiz.row = 0;
        wiz.t0 = ui.now;
    }
}
