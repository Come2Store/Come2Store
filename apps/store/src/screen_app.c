/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* The page of one app: description, download, install, launch, remove. */
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "files.h"
#include "lang.h"

#define TOP 238.f

#define MX 620.f /* middle column */

#define PX 1236.f /* status panel */

#define PW (VW - M - PX)

static void fact(float x, float y, float w, art_t icon, const char* value, const char* label, rgba c,
                 float a) {
    art_draw(icon, x + 24, y + 24, 30, a);
    gfx_text_fit(T_FACTV, x + 68, y + 50, w - 84, value, with_alpha(c, a));
    gfx_text(T_SMALL, x + 24, y + 88, label, with_alpha(DIM, a));
}

/* status panel: says right away what can be done; returns the height */
static float status_panel(int app, float y, float a) {
    const app_t* p = &catalog.apps[app];
    task_view_t t = tasks_get(app);
    bool mine = tasks_installed(app), game = p->category == CAT_GAME,
         warn = fw_too_new(p) || t.state == T_FAILED;
    rgba tint = warn && !busy(t.state) && !(mine && t.state != T_FAILED) ? ORANGE : LIME;
    bool plain = !mine && !warn && !busy(t.state);
    char title[80], text[200] = "";
    float h = 216;
    art_t man = A_COUNT;

    bool going = tasks_removing() == app;
    if (going) {
        tint = LIME;
        plain = false;
    }
    if (going) {
        snprintf(title, sizeof title, "Removing");
        snprintf(text, sizeof text, "This takes a moment. Don't leave the app.");
        man = A_COFFEE;
        h = 190;
    } else if (t.state == T_QUEUED) {
        snprintf(title, sizeof title, "In the queue");
        snprintf(text, sizeof text, "Starts when the previous one is done.");
        man = A_COFFEE;
    } else if (t.state == T_DOWNLOADING) {
        if (t.total)
            snprintf(title, sizeof title, tr("Downloading %d%%"), (int)(t.progress * 100));
        else
            snprintf(title, sizeof title,
                     "Connecting"); /* the size is not known until the file starts to come */
        man = A_COFFEE;
        h = 262;
        char d[24], all[24];
        bytes_text((double)t.done, d, sizeof d);
        bytes_text((double)t.total, all, sizeof all);
        if (t.total) {
            int n = snprintf(text, sizeof text, tr("%s of %s"), d, all);
            double left = t.speed > 1000 ? (double)(t.total - t.done) / t.speed : -1;
            if (left >= 0 && left < 60)
                snprintf(text + n, sizeof text - n, tr(", almost done"));
            else if (left >= 0 && left < 90)
                snprintf(text + n, sizeof text - n, tr(", about a minute left"));
            else if (left >= 0)
                snprintf(text + n, sizeof text - n, tr(", %d min left"), (int)(left / 60 + 0.5));
        }
    } else if (t.state == T_INSTALLING) {
        snprintf(title, sizeof title, tr("Installing %d%%"), (int)(t.progress * 100));
        snprintf(text, sizeof text, "Don't leave the app or turn off the console.");
        man = A_COFFEE;
        h = 190;
    } else if (t.state == T_FAILED) {
        snprintf(title, sizeof title, "It didn't work");
        snprintf(text, sizeof text, "%s", t.error);
        h = 262;
    } else if (mine) {
        snprintf(title, sizeof title, game ? "Ready to play" : "Done");
        h = 376;
        if (t.state == T_DONE) man = A_HOORAY;
    } else if (warn) {
        snprintf(title, sizeof title, "One catch");
        snprintf(text, sizeof text, tr("Made for system %d.%02d, you have %d.%02d. It may not start."),
                 fw_num(p->fw) / 100, fw_num(p->fw) % 100, plat_firmware() / 100, plat_firmware() % 100);
        h = 296;
    } else {
        snprintf(title, sizeof title, "To download");
        h = 190;
    }
    bool half = !mine && t.kept && !busy(t.state) && !going;
    if (half) { /* an interrupted download waits on the disk */
        char d[24];
        bytes_text((double)t.kept, d, sizeof d);
        if (t.state != T_FAILED) {
            snprintf(title, sizeof title, "Unfinished");
            snprintf(text, sizeof text, tr("%s is already on the PS4. It will continue from there."), d);
        }
        h = 372;
    }

    gfx_rrect(PX, y, PW, h, 22, with_alpha(plain ? RAISED : mix_rgba(RAISED, tint, 0.09f), a));
    outline(PX, y, PW, h, 22, 2, with_alpha(plain ? LINE : mix_rgba(LINE, tint, 0.3f), a));
    const float x = PX + 30, w = PW - 60;
    float cy = y + 56, tx = x;
    if (!plain && !busy(t.state) && !going)
        tx += art_draw(tint.r == LIME.r ? A_DONE : A_KEY, x, cy - 27, 34, a) + 14;
    gfx_text(T_PANEL, tx, cy, title, with_alpha(plain ? TEXT : tint, a));
    if (man != A_COUNT)
        figure(man, PX + PW - 104, y + h - 2, 150, man == A_HOORAY ? t.finished_at : ui.det_t0, 0, a);
    float tw = man != A_COUNT ? w - 170 : w;
    cy += 40;
    if (text[0])
        cy += 34 * gfx_text_wrap(T_GHOST, x, cy, busy(t.state) ? w : tw, 34, 2, text, with_alpha(TEXT, a));
    else
        cy -= 10;

    if (t.state == T_DOWNLOADING || t.state == T_INSTALLING) {
        float bw = tw;
        gfx_rrect(x, cy - 6, bw, 11, 5.5f, with_alpha(LINE2, a));
        if (bw * t.progress > 11) gfx_rrect(x, cy - 6, bw * t.progress, 11, 5.5f, with_alpha(LIME, a));
        cy += 26;
    }
    if (going) return h;
    if (t.state == T_QUEUED || t.state == T_DOWNLOADING)
        ghost(x, y + h - 90, 0, 62, "Stop", BTN_CROSS, a);
    else if (t.state == T_INSTALLING)
        return h;
    else if (mine && t.state != T_FAILED) {
        cta(x, y + h - 272, man != A_COUNT ? tw : w, 76, game ? "Play" : "Launch", A_DOWNLOAD, false,
            BTN_CROSS, a);
        ghost(x, y + h - 168, man != A_COUNT ? tw : w, 62,
              ui.confirm_until > ui.now ? "Really replace?" : "Reinstall", BTN_SQUARE, a);
        ghost(x, y + h - 92, man != A_COUNT ? tw : w, 62,
              ui.remove_until > ui.now ? "Really delete?" : "Delete from PS4", BTN_TRIANGLE, a);
    } else if (half) {
        cta(x, y + h - 182, w, 76, "Finish download", A_DOWNLOAD, false, BTN_CROSS, a);
        ghost(x, y + h - 92, w, 62, ui.remove_until > ui.now ? "Really delete?" : "Delete partial download",
              BTN_TRIANGLE, a);
    } else
        cta(x, y + h - 106, w, 76, t.state == T_FAILED ? "Try again" : "Install", A_DOWNLOAD,
            t.state != T_FAILED, BTN_CROSS, a);
    return h;
}

void draw_detail(float v) {
    if (v <= 0.002f || ui.det_app < 0) return;
    int app = ui.det_app;
    const app_t* p = &catalog.apps[app];
    const float w1 = 476;
    cover(lerpf(ui.from_x, M, v), lerpf(ui.from_y, TOP, v), lerpf(CW, w1, v), lerpf(CH, w1 * 1.5f, v), app, 1,
          -1);

    float a = clampf(v * 2 - 1, 0, 1), dy = (1 - v) * 12;
    if (a <= 0.01f) return;
    topbar(0, a);
    gfx_text_fit(T_H1, M - 2, 190 + dy, VW - 2 * M, p->name, with_alpha(TEXT, a));

    /* middle: the description */
    float y = TOP + dy + 24;
    char by[160];
    snprintf(by, sizeof by, "%s%s%s", p->category_label, p->author[0] ? DOT : "", p->author);
    gfx_text_fit(T_TAB, MX, y, PX - MX - 56, by, with_alpha(DIM2, a));
    gfx_text_wrap(T_LEAD, MX, y + 54, PX - MX - 56, 40, 15,
                  p->desc[0] ? p->desc : "No description. You can add one in the web panel.",
                  with_alpha(p->desc[0] ? TEXT : DIM2, a));

    /* right column: panel, players, facts */
    y = TOP + dy;
    y += status_panel(app, y, a) + 34;
    if (p->players[0]) {
        float pw = gfx_text(T_BIG, PX - 4, y + 78, p->players, with_alpha(TEXT, a));
        gfx_text(T_UNIT, PX + pw + 14, y + 78, p->max_players == 1 ? "player" : "players",
                 with_alpha(DIM2, a));
        int n = p->max_players > 8 ? 8 : p->max_players;
        float gw = art_width(A_PLAYER, 44) + 9, gx = PX + PW - n * gw + 9;
        for (int i = 0; i < n; i++) art_draw(A_PLAYER, gx + i * gw, y + 34, 44, a);
        y += 118;
    }
    const float hw = PW / 2, fh = 112;
    bool new_fw = fw_too_new(p);
    outline(PX, y, PW, 2 * fh, 18, 2, with_alpha(LINE, a));
    gfx_rect(PX + hw, y, 2, 2 * fh, with_alpha(LINE, a));
    gfx_rect(PX, y + fh, PW, 2, with_alpha(LINE, a));
    char size[32];
    snprintf(size, sizeof size, "%s", p->size[0] ? p->size : "?");
    fact(PX, y, hw, A_DISK, lang_num(size), "size", TEXT, a);
    fact(PX + hw, y, hw, A_TAG, ver(p->version), "version", TEXT, a);
    char fw[24];
    snprintf(fw, sizeof fw, "%s", p->fw[0] ? ver(p->fw) : "Any");
    fw[strcspn(fw, "+")] = 0;
    fact(PX, y + fh, hw, new_fw ? A_CHIP_BAD : A_CHIP, fw, p->fw[0] ? "system from" : "system",
         new_fw ? ORANGE : TEXT, a);
    static const char* const word[] = {"None", "Poor", "Okay", "Great"};
    static const uint32_t col[] = {0x8a8a96, 0xff7b7b, 0xffd93d, 0xa2ff3c};
    int rate = p->rate < 0 || p->rate > 3 ? 0 : p->rate;
    if (rate) {
        art_draw(rate == 3 ? A_SUPER : rate == 2 ? A_OKAY : A_WEAK, PX + hw + 21, y + fh + 22, 34, a);
        gfx_text(T_FACTV, PX + hw + 74, y + fh + 50, word[rate], with_alpha(RGB(col[rate]), a));
        gfx_text(T_SMALL, PX + hw + 24, y + fh + 88, "your rating", with_alpha(DIM, a));
    } else
        fact(PX + hw, y + fh, hw, A_TYPE, p->category_label, "type", TEXT, a);

    hint_t f[3];
    int k = 0;
    f[k++] = (hint_t){BTN_CIRCLE, "Back"};
    if (ui.nlist > 1) {
        f[k++] = (hint_t){BTN_L1, "Previous"};
        f[k++] = (hint_t){BTN_R1, "Next"};
    }
    footer(f, k, a);
}

void open_detail(void) {
    int app = sel_app();
    if (app < 0) return;
    ui.detail_open = true;
    ui.det_app = app;
    ui.det_t0 = ui.now;
    ui.confirm_until = 0;
    ui.from_x = cell_x(ui.sel);
    ui.from_y = cell_y(ui.sel) - ui.scroll;
    tween_to(&ui.detail, 1, 0.36f, ui.now);
}

static void close_detail(void) {
    ui.detail_open = false;
    ui.from_x = cell_x(ui.sel);
    ui.from_y = cell_y(ui.sel) - scroll_target();
    tween_to(&ui.detail, 0, 0.3f, ui.now);
}

void last_path(char* out, size_t n) { snprintf(out, n, "%s/last.txt", plat_data_dir()); }

void launch(int app) {
    const app_t* p = &catalog.apps[app];
    if (tasks_active() || files_busy()) {
        toast(ORANGE,
              tasks_active() ? "Wait for the download to finish" : "Wait for the file copy to finish");
        return;
    }
    char path[600];
    last_path(path, sizeof path);
    snprintf(ui.last_tid, sizeof ui.last_tid, "%s", p->tid);
    ui.last_app = app;
    FILE* f = fopen(path, "w");
    if (f) {
        fprintf(f, "%s\n", p->tid);
        fclose(f);
    }
    int r = plat_launch(p->tid);
    if (r)
        toast(ORANGE, "The console won't start this (0x%08X). Try from the PS4 menu.", (unsigned)r);
    else
        toast(LIME, "Starting: %s", p->name);
}

/* X on the game page */
void primary(int app) {
    if (tasks_removing() == app) return;
    task_view_t t = tasks_get(app);
    if (t.state == T_DOWNLOADING || t.state == T_QUEUED)
        tasks_cancel(app);
    else if (t.state == T_INSTALLING)
        return;
    else if (!tasks_known(app))
        toast(ORANGE, "The PS4 is still installing something. Try again in a moment.");
    else if (tasks_installed(app) && t.state != T_FAILED)
        launch(app);
    else
        tasks_start(app);
}

/* square: install again, with a confirmation, because the old version is removed first */
static void reinstall(int app) {
    task_view_t t = tasks_get(app);
    if (busy(t.state) || !tasks_installed(app)) return;
    ui.remove_until = 0;
    if (ui.confirm_until <= ui.now)
        ui.confirm_until = ui.now + 4;
    else {
        ui.confirm_until = 0;
        tasks_start(app);
    }
}

/* triangle: remove from the console, also with a confirmation. The package stays in the store */
static void uninstall(int app) {
    if (tasks_removing() >= 0 || busy(tasks_get(app).state)) return;
    if (!tasks_installed(app)) { /* only leftovers of an interrupted download */
        if (!tasks_get(app).kept) return;
        if (ui.remove_until <= ui.now)
            ui.remove_until = ui.now + 4;
        else {
            ui.remove_until = 0;
            tasks_forget(app);
        }
        return;
    }
    if (tasks_active()) {
        toast(ORANGE, "Wait for the download to finish");
        return;
    }
    ui.confirm_until = 0;
    if (ui.remove_until <= ui.now)
        ui.remove_until = ui.now + 4;
    else {
        ui.remove_until = 0;
        tasks_remove(app);
    }
}

void detail_input(const input_t* in) {
    if (in->pressed & BTN_CIRCLE)
        close_detail();
    else if (in->pressed & BTN_CROSS)
        primary(ui.det_app);
    else if (in->pressed & BTN_SQUARE)
        reinstall(ui.det_app);
    else if (in->pressed & BTN_TRIANGLE)
        uninstall(ui.det_app);
    else if ((in->pressed & (BTN_L1 | BTN_R1)) && ui.nlist > 1) {
        ui.sel = (ui.sel + (in->pressed & BTN_R1 ? 1 : ui.nlist - 1)) % ui.nlist;
        ui.det_app = sel_app();
        ui.confirm_until = ui.remove_until = 0;
        ui.det_t0 = ui.now;
    }
}
