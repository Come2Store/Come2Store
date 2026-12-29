/* Started from the file of the same name in PS4-Store by LightningMods
   (https://github.com/LightningMods/PS4-Store), GPL v3; the screens are new.
   Up to 1.45 one file together with ui.c, list.c and screen_*.c. */
/*
 * The Come2Store interface: a grid of 2:3 covers, category pills, the app page and the settings.
 * Everything is drawn anew in every frame from a few numbers that move smoothly to their targets.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "boot.h"
#include "control.h"
#include "covers.h"
#include "files.h"
#include "lang.h"
#include "logs.h"
#include "music.h"
#include "net.h"
#include "prefs.h"
#include "update.h"

ui_t ui;

static void read_input(const pad_state_t* p, double now, input_t* in) {
    static uint32_t prev;
    static double next_at[16], down_at[16];
    uint32_t held = p->held;
    /* the left stick works like the d-pad */
    if (p->lx < -0.55f) held |= BTN_LEFT;
    if (p->lx > 0.55f) held |= BTN_RIGHT;
    if (p->ly < -0.55f) held |= BTN_UP;
    if (p->ly > 0.55f) held |= BTN_DOWN;
    in->held = held;
    in->pressed = held & ~prev;
    in->fire = in->pressed;
    for (int b = 0; b < 4; b++) {
        uint32_t m = 1u << b;
        if (in->pressed & m) {
            down_at[b] = now;
            next_at[b] = now + 0.34;
        } else if ((held & m) && now >= next_at[b]) {
            in->fire |= m;
            next_at[b] = now + (now - down_at[b] > 1.4 ? 0.06 : 0.1);
        }
    }
    prev = held;
}

void reload(void) {
    int app = sel_app();
    snprintf(ui.keep_tid, sizeof ui.keep_tid, "%s", ui.ready && app >= 0 ? catalog.apps[app].tid : "");
    ui.old_count = ui.ready ? catalog.count : -1;
    if (ui.ready) {
        ui.ready = false;
        ui.nlist = 0;
        ui.det_app = -1;
        tasks_shutdown();
        covers_shutdown();
    }
    boot_start();
}

static void on_ready(void) {
    ui.ready = true;
    covers_init(catalog.count);
    tasks_init(catalog.count);
    free(ui.list);
    free(ui.last_state);
    ui.list = calloc((size_t)catalog.count + 1, sizeof *ui.list);
    ui.last_state = calloc((size_t)catalog.count + 1, sizeof *ui.last_state);
    if (!ui.list || !ui.last_state) plat_fatal("Out of memory");
    ui.last_app = -1;
    for (int i = 0; i < catalog.count; i++)
        if (ui.last_tid[0] && !strcmp(catalog.apps[i].tid, ui.last_tid)) ui.last_app = i;
    ui.hero = false;
    build_filters();
    rebuild_list(ui.keep_tid[0] ? ui.keep_tid : NULL);
    if (ui.old_count >= 0 && catalog.count > ui.old_count) {
        int d = catalog.count - ui.old_count;
        if (d == 1)
            toast(LIME, "New item: %s", catalog.apps[0].name);
        else
            toast(LIME, "New items: %d", d);
    }
    static bool told_kept;
    int kept = tasks_kept();
    if (kept >= 0 && !told_kept) {
        told_kept = true;
        toast(LIME, "Unfinished download: %s", catalog.apps[kept].name);
    }
    wiz.need = true; /* ask the server whether anything waits to be installed */
    ui.old_count = catalog.count;
    ui.focus_x = cell_x(ui.sel);
    ui.focus_y = cell_y(ui.sel);
    ui.scroll = scroll_target();
}

static void watch_tasks(void) {
    static int left;
    int now_left = tasks_unchecked();
    if (now_left != left) {
        left = now_left;
        build_filters();
    }
    int gone, rc;
    if (tasks_removed(&gone, &rc)) {
        build_filters();
        rebuild_list(catalog.apps[gone].tid); /* it may have dropped out of "Installed" */
        wiz.need = true;
        if (rc)
            toast(ORANGE, "Couldn't delete it (0x%08X). Try from the PS4 menu.", (unsigned)rc);
        else
            toast(LIME, "Deleted from PS4: %s", catalog.apps[gone].name);
    }
    for (int i = 0; i < catalog.count; i++) {
        tstate_t s = tasks_get(i).state;
        if (s == ui.last_state[i]) continue;
        ui.last_state[i] = s;
        if (s == T_DONE || s == T_FAILED || s == T_CANCELLED) start_ended(i, s);
        /* a new tab has come, or the number next to "Installed" */
        if (s == T_DONE) build_filters();
        if (s == T_INSTALLING && tasks_get(i).tight)
            toast(ORANGE, "Low space on the PS4. The install may fail.");
        /* the button shows the same */
        if ((ui.detail_open && ui.det_app == i) || wiz.step == ST_GO) continue;
        if (s == T_DONE)
            toast(LIME, "%s: done", catalog.apps[i].name);
        else if (s == T_FAILED)
            toast(ORANGE, "%s: %s", catalog.apps[i].name, tasks_get(i).error);
    }
}

/* there is no list: the computer does not answer */
static void failed_input(const input_t* in) {
    if (boot_state() != BOOT_FAILED) return;
    if (in->pressed & BTN_CROSS) {
        ui.boot_t0 = ui.now;
        reload();
    } else if (in->pressed & BTN_SQUARE)
        ask_server();
}

/* one screen at a time gets the buttons */
static void handle_input(const input_t* in) {
    if (ui.typing) return;
    if (ui.input_lock) { /* after the keyboard closes wait until the button is released */
        if (!in->held) ui.input_lock = false;
        return;
    }
    if ((in->pressed & BTN_TOUCHPAD) && music_have())
        music_switch();
    else if (ui.settings_open)
        settings_input(in);
    else if (wiz.step)
        start_input(in);
    else if (!ui.detail_open && (in->pressed & BTN_OPTIONS))
        settings_show(true);
    else if (!ui.ready)
        failed_input(in);
    else if (ui.detail_open)
        detail_input(in);
    else
        home_input(in);
}

static void poll_typing(void) {
    char typed[256];
    int r = plat_text_poll(typed, sizeof typed);
    if (r == 0) return;
    int what = ui.typing;
    ui.typing = TYPE_NONE;
    ui.input_lock = true;
    if (r < 0) return;
    if (what == TYPE_SEARCH) {
        if (!ui.ready) return;
        snprintf(ui.query, sizeof ui.query, "%.120s", typed);
        ui.filter = 0;
        rebuild_list(NULL);
        return;
    }
    const char* bad = server_check(typed, sizeof typed);
    if (bad)
        toast(ORANGE, "%s", bad);
    else {
        snprintf(settings.cdn, sizeof settings.cdn, "%s", typed);
        if (!prefs_save()) {
            toast(ORANGE, "Couldn't save the address");
            return;
        }
        if (ui.settings_open) settings_show(false);
        reload();
    }
}

void app_init(void) {
    palette_init();
    ui.det_app = ui.last_app = -1;
    ui.old_count = -1;
    ui.boot_t0 = plat_now();
    char path[600];
    last_path(path, sizeof path);
    FILE* f = fopen(path, "r");
    if (f) {
        if (fgets(ui.last_tid, sizeof ui.last_tid, f)) ui.last_tid[strcspn(ui.last_tid, "\r\n")] = 0;
        fclose(f);
    }
    boot_start();
    control_start("store");
    files_start();
    start_init();
    music_init();
}

/* remote on the phone: main.c adds the buttons, here only launching apps */
static void remote(void) {
    char c[64];
    while (control_next(c, sizeof c)) {
        if (!strcmp(c, "waiting")) { /* something was chosen in Come2Start on the phone */
            wiz.need = true;
            continue;
        }
        if (files_command(c) || strncmp(c, "open ", 5) || !ui.ready) continue;
        int app = -1;
        for (int i = 0; i < catalog.count; i++)
            if (!strcmp(catalog.apps[i].tid, c + 5)) app = i;
        if (app < 0)
            toast(ORANGE, "This app is not on the list");
        else if (!tasks_installed(app))
            toast(ORANGE, "Install it first: %s", catalog.apps[app].name);
        else
            launch(app);
    }
}

/* Leaving to the PS4 menu: launching something else closes Come2Store, so by then nothing may be writing to
 * the disk. The download stops and waits for the return. An installation the system is already doing cannot
 * be stopped: warn about it. */
static void follow_away(void) {
    static double since;
    static bool told;
    static int inst = -1;
    char m[256];
    bool away = plat_away();
    net_paused = away;
    if (!away) {
        since = 0;
        told = false;
        inst = -1;
        return;
    }
    if (!since) since = ui.now;
    if (!ui.ready || ui.now - since < 0.7) return;
    if (!told) {
        told = true;
        inst = tasks_find(T_INSTALLING);
        if (inst >= 0) {
            snprintf(m, sizeof m, tr("Still installing: %s. Wait before you start anything else."),
                     catalog.apps[inst].name);
            plat_notify(m);
        } else if ((tasks_active() && tasks_removing() < 0) || files_busy())
            plat_notify("The download is paused. Go back to Come2Store to finish it.");
    } else if (inst >= 0 && tasks_get(inst).state != T_INSTALLING) {
        bool ok = tasks_get(inst).state == T_DONE;
        snprintf(m, sizeof m, tr(ok ? "Done: %s. You can start anything now." : "Couldn't install: %s"),
                 catalog.apps[inst].name);
        plat_notify(m);
        inst = -1;
    }
}

void app_frame(const pad_state_t* pad, double now, double dt) {
    ui.now = now;
    ui.dt = dt > 0.1 ? 0.1 : dt;
    if (!ui.ready && boot_state() == BOOT_READY) on_ready();
    static bool greeted;
    /* only when we know whether there is a computer */
    if (ui.ready && !greeted && (!boot_offline() || boot_looked() || now - ui.boot_t0 > 15) &&
        !boot_changed()) {
        greeted = true;
        start_first_time();
    }
    follow_away();
    static bool known; /* the first list has come, so the settings are read too */
    known |= boot_state() != BOOT_RUNNING;
    /* net_paused: the person is in the PS4 menu */
    music_want(known && !settings.quiet && !net_paused);
    remote();
    start_tick();
    if (!net_paused && wiz.step == ST_GO)
        for (int i = 0; i < wiz.v.napps; i++)
            if (!strcmp(wiz.v.app[i].state, "downloading") || !strcmp(wiz.v.app[i].state, "queue"))
                plat_keep_awake();
    if (!net_paused && ((ui.ready && tasks_active()) || files_busy())) plat_keep_awake();

    input_t in;
    read_input(pad, now, &in);
    if (ui.typing) poll_typing();
    handle_input(&in);

    /* something new has appeared on the computer: refresh when it bothers nobody */
    const char* pc = boot_found();
    if (pc) {
        toast(LIME, "Found your PC: %s", strstr(pc, "://") + 3);
        qr_load();
    }
    if (boot_changed() && boot_state() != BOOT_RUNNING && !ui.detail_open && tween_done(&ui.detail, now) &&
        !ui.settings_open && !ui.typing && (!ui.ready || (!tasks_active() && !tasks_ending())))
        reload();

    /* logs and the new version do not wait for the list: when the list fails, they help to fix it */
    if (boot_state() == BOOT_READY ? !boot_offline() : boot_reached()) logs_send();
    if (boot_state() != BOOT_RUNNING) update_check();

    static char told_new[16];
    if (update_ready() && strcmp(told_new, update_ready())) {
        char m[200];
        snprintf(told_new, sizeof told_new, "%s", update_ready());
        toast(LIME, "New Come2Store %s is ready. How to install: OPTIONS", update_ready());
        snprintf(
            m, sizeof m,
            tr("New Come2Store %s is on the console. Install it: GoldHEN, Package Installer, Come2Store.pkg"),
            update_ready());
        plat_notify(m);
    }

    if (ui.ready) {
        tasks_update(now);
        watch_tasks();
        covers_update(now);
        float d = (float)ui.dt;
        ui.scroll = approach(ui.scroll, scroll_target(), 12, d);
        ui.focus_x = approach(ui.focus_x, cell_x(ui.sel), 20, d);
        ui.focus_y = approach(ui.focus_y, cell_y(ui.sel), 20, d);
    }

    gfx_rect(0, 0, VW, VH, BG);
    float dv = tween_get(&ui.detail, now), sv = tween_get(&ui.settings, now);
    draw_home(1 - clampf(dv * 1.6f, 0, 1));
    draw_detail(dv);
    draw_start(tween_get(&wiz.in, now));
    draw_settings(sv);
    draw_toasts();
    const char* typing = plat_text_preview(); /* only in the preview on a computer */
    if (typing) gfx_text(T_LEAD, M, 130, typing, LIME);
}

void app_shutdown(void) {
    music_stop();
    /* the process is about to end anyway */
    if (!ui.ready || tasks_active() || tasks_ending() || files_busy()) return;
    tasks_shutdown();
    covers_shutdown();
}
