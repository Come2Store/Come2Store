/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* The main screen: the crew, the tabs and the grid of covers. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "boot.h"
#include "covers.h"
#include "lang.h"

float cell_x(int i) { return M + (i % COLS) * (CW + GAP); }

float cell_y(int i) { return GRID_Y + (i / COLS) * ROW; }

float scroll_target(void) {
    if (!ui.nlist || ui.hero) return 0;
    int row = ui.sel / COLS;
    float t = row == 0 ? 0 : GRID_Y + row * ROW - (VH - FOOT - ROW) / 2 - 10;
    return t < 0 ? 0 : t;
}

static bool can_resume(void) { return ui.last_app >= 0 && tasks_installed(ui.last_app); }

static void card(int i, float a_all) {
    int app = ui.list[i];
    const app_t* p = &catalog.apps[app];
    float x = cell_x(i), y = cell_y(i) - ui.scroll;
    if (y > VH + 40 || y + ROW < -40) {
        if (y < VH + ROW && y + ROW > -ROW) covers_want(app, 1000 + i);
        return;
    }
    float in = rise(ui.now, ui.list_t0, 0.025f * (i % COLS), 0.3f), a = a_all * in;
    y += (1 - in) * 12;
    bool sel = i == ui.sel && !ui.hero;
    /* the cover is flying to the game page right now */
    if (ui.detail_open && app == ui.det_app) a = 0;
    float ty = y;
    if (sel) y -= 5;
    cover(x, y, CW, CH, app, a, fabsf((float)(i - ui.sel)));

    task_view_t t = tasks_get(app);
    char b[40];
    bool mine = tasks_installed(app);
    const char* flag = t.state == T_FAILED   ? "Error"
                       : t.state == T_QUEUED ? "Waiting"
                       : mine                ? "Installed"
                       : p->fresh            ? "New"
                                             : NULL;
    if (t.state == T_DOWNLOADING || t.state == T_INSTALLING) {
        flag = NULL;
        snprintf(b, sizeof b, t.state == T_INSTALLING ? "Installing" : "%d%%", (int)(t.progress * 100));
        gfx_rrect(x + 14, y + CH - 26, CW - 28, 11, 5.5f, with_alpha(LINE2, a));
        float pw = (CW - 28) * t.progress;
        if (pw > 11) gfx_rrect(x + 14, y + CH - 26, pw, 11, 5.5f, with_alpha(LIME, a));
    } else {
        snprintf(b, sizeof b, "%s", p->size);
        /* the character says how it runs: the rating from the panel, or a lost one when the package wants a
         * newer system */
        int rate = p->rate ? p->rate : fw_too_new(p) ? 1 : 0;
        if (rate) {
            gfx_rrect(x + 11, y + CH - 47, 44, 36, 8, with_alpha(RGBA(0x0d0d10, 0.6f), a));
            art_draw(rate == 3 ? A_SUPER : rate == 2 ? A_OKAY : A_WEAK, x + 14.5f, y + CH - 41, 30, a);
        }
    }
    if (b[0]) badge(x + CW - 11 - badge_w(b), y + 11, b, TEXT, a);
    if (flag)
        badge(x + 11, y + 11, flag,
              t.state == T_FAILED            ? ORANGE
              : !mine && t.state != T_QUEUED ? LIME
                                             : TEXT,
              a);

    gfx_text_fit(T_CARD, x, ty + CH + 37, CW, p->name, with_alpha(TEXT, a));
    float fx = x, fy = ty + CH + 68;
    if (p->players[0]) {
        fx += art_draw(A_PEOPLE, fx, fy - 18, 22, a) + 8;
        fx += gfx_text(T_FACT, fx, fy, p->players, with_alpha(TEXT, a)) + 16;
    }
    gfx_text_fit(T_SMALL, fx, fy, x + CW - fx, p->category_label, with_alpha(DIM, a));
}

/* a big number, "Back to..." and the crew on the line */
static void draw_head(float y, float a) {
    topbar(y, a);
    char n[12];
    snprintf(n, sizeof n, "%d", ui.nlist);
    float w = gfx_text(T_HUGE, M - 6, y + 246, n, with_alpha(TEXT, a));
    char what[200];
    if (ui.query[0])
        snprintf(what, sizeof what, tr("for \xE2\x80\x9E%s\xE2\x80\x9D"), ui.query);
    else
        snprintf(what, sizeof what, ui.nlist == 1 ? "item" : "items");
    gfx_text_fit(T_UNIT, M, y + 292, 420, what, with_alpha(DIM2, a));

    if (can_resume()) {
        char label[160];
        snprintf(label, sizeof label, tr("Back to: %s"), catalog.apps[ui.last_app].name);
        float bx = fmaxf(M + w + 50, 330), room = 880 - bx;
        while (gfx_text_w(T_BTN, label) > room - 60 && strlen(label) > 14) {
            /* shorten from the end without cutting a letter in half */
            size_t k = strlen(label) - 4;
            while (k && ((unsigned char)label[k] & 0xC0) == 0x80) k--;
            snprintf(label + k, sizeof label - k, "\xE2\x80\xA6");
        }
        float bw = cta(bx, y + 176, 0, 76, label, A_DOWNLOAD, false, 0, a);
        if (ui.hero) focus_ring(bx, y + 176, bw, 76, 13, a);
    }

    static const art_t crew[] = {A_WAVE, A_COFFEE, A_HOORAY, A_STANDING, A_ADD};
    const float x0 = 930, step = (VW - M - x0) / 5, line = y + LINE_Y;
    /* with an empty result only the character in the middle speaks */
    for (int i = ui.nlist ? 0 : 4; i < 5; i++) {
        if (y > -40)
            figure(crew[i], x0 + step * (i + 0.5f), line, 162, ui.boot_t0, 0.07f * i, a);
        else
            art_draw(crew[i], x0 + step * (i + 0.5f) - art_width(crew[i], 162) / 2, line - 162, 162, a);
    }
    hline(x0, line, VW - M - x0, a);
    const char* host = strstr(settings.cdn, "://");
    gfx_text_right(T_SMALL, VW - M, line + 31,
                   boot_alone() ? "GitHub"
                   : host       ? host + 3
                                : settings.cdn,
                   with_alpha(DIM2, a));

    float x = M;
    bool many = ui.nfilters > 1;
    if (many) x += glyph(x, y + TABS_Y + 27, BTN_L1, with_alpha(LINE2, a), with_alpha(DIM, a)) + 12;
    for (int i = 0; i < ui.nfilters; i++)
        x += tab(x, y + TABS_Y, ui.filters[i].label, ui.filters[i].count, i == ui.filter, a) + 8;
    if (many) glyph(x + 4, y + TABS_Y + 27, BTN_R1, with_alpha(LINE2, a), with_alpha(DIM, a));
}

void draw_home(float a) {
    if (a <= 0.01f) return;
    if (!ui.ready) {
        topbar(0, a);
        if (boot_state() == BOOT_FAILED) {
            if (boot_reached())
                say(A_THINKING, "The list did not load",
                    "The PC answers, but the PS4 can't save the list.\nI sent it the log. Still trying.",
                    NULL, a);
            else
                say(A_THINKING, "Can't find your PC",
                    "Run start.bat and allow Python in Windows Firewall.\nStill looking. You can also type the address from the server window. Now:",
                    settings.cdn, a);
            static const hint_t h[] = {
                {BTN_CROSS, "Try again"}, {BTN_SQUARE, "Change address"}, {BTN_OPTIONS, "Settings"}};
            footer(h, 3, a);
        } else if (ui.now - ui.boot_t0 > 0.8)
            say(A_COFFEE, "Looking for your PC",
                boot_searching() ? "Checking your whole home network. This takes up to a minute."
                                 : "One moment.",
                NULL, a);
        return;
    }
    if (!catalog.count) {
        topbar(0, a);
        say(A_WAVE, "Nothing here yet",
            "Open this address on your phone or PC and add your first item.\nOr press X and I'll find apps for what you want to do.",
            settings.cdn, a);
        static const hint_t h[] = {{BTN_CROSS, "Come2Start"}, {BTN_OPTIONS, "Settings"}};
        footer(h, 2, a);
        return;
    }

    for (int i = 0; i < ui.nlist; i++) card(i, a);
    if (ui.nlist && !ui.hero && !ui.detail_open)
        focus_ring(ui.focus_x, ui.focus_y - ui.scroll - 5, CW, CH, 10,
                   a * rise(ui.now, ui.list_t0, 0.05f, 0.25f));
    if (ui.scroll < GRID_Y) draw_head(-ui.scroll, a);

    if (!ui.nlist) {
        const float cx = VW / 2.f, line = 660;
        figure(A_THINKING, cx, line, 180, ui.list_t0, 0, a);
        gfx_rect(cx - 140, line, 280, 2, with_alpha(LINE2, a));
        gfx_text_center(T_H2, cx, line + 70, "No matches", with_alpha(TEXT, a));
        gfx_text_center(T_LEAD, cx, line + 114, "Check the spelling, or add it to the store.",
                        with_alpha(DIM, a));
    }

    hint_t h[6];
    int k = 0, app = ui.hero ? ui.last_app : sel_app();
    if (ui.hero)
        h[k++] = (hint_t){BTN_CROSS, "Play"};
    else if (app >= 0) {
        h[k++] = (hint_t){BTN_CROSS, "Open"};
        if (tasks_installed(app))
            h[k++] = (hint_t){BTN_SQUARE, catalog.apps[app].category == CAT_GAME ? "Play" : "Launch"};
        else if (!busy(tasks_get(app).state))
            h[k++] = (hint_t){BTN_SQUARE, "Install"};
    }
    h[k++] = (hint_t){BTN_TRIANGLE, "Search"};
    static const char* const ORDER[] = {"Newest", "A to Z", "Largest"};
    if (ui.query[0])
        h[k++] = (hint_t){BTN_CIRCLE, "Show all"};
    else
        h[k++] = (hint_t){BTN_R3, ORDER[ui.sort]};
    h[k++] = (hint_t){BTN_OPTIONS, "Settings"};
    footer(h, k, a);
}

void home_input(const input_t* in) {
    if (in->pressed & BTN_TRIANGLE) {
        if (plat_text_begin("What are you looking for?", ui.query)) ui.typing = TYPE_SEARCH;
        return;
    }
    if ((in->pressed & BTN_R3) && !ui.query[0]) { /* right stick pressed: another order */
        ui.sort = (ui.sort + 1) % 3;
        rebuild_list(NULL);
        return;
    }
    if ((in->pressed & BTN_CIRCLE) && ui.query[0]) {
        ui.query[0] = 0;
        rebuild_list(NULL);
        return;
    }
    if (ui.nfilters > 1 && (in->pressed & (BTN_L1 | BTN_R1))) {
        ui.filter = (ui.filter + (in->pressed & BTN_R1 ? 1 : ui.nfilters - 1)) % ui.nfilters;
        rebuild_list(NULL);
        return;
    }
    if (ui.hero) {
        if (in->fire & BTN_DOWN)
            ui.hero = false;
        else if ((in->pressed & BTN_CROSS) && can_resume())
            launch(ui.last_app);
        return;
    }
    if ((in->pressed & BTN_UP) && ui.sel < COLS && can_resume()) {
        ui.hero = true;
        return;
    }
    if (!catalog.count && (in->pressed & BTN_CROSS)) start_show(true);
    if (!ui.nlist) return;
    if (in->fire & BTN_LEFT) select_to(ui.sel - 1);
    if (in->fire & BTN_RIGHT) select_to(ui.sel + 1);
    if ((in->fire & BTN_UP) && ui.sel >= COLS) ui.sel -= COLS;
    if ((in->fire & BTN_DOWN) && ui.sel / COLS < (ui.nlist - 1) / COLS) select_to(ui.sel + COLS);
    if (in->pressed & BTN_CROSS) open_detail();
    if (in->pressed & BTN_SQUARE) {
        int app = sel_app();
        if (!busy(tasks_get(app).state)) primary(app);
    }
}
