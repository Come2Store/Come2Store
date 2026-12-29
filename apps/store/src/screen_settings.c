/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* The drawer under OPTIONS: settings, the QR code for the phone, credits. */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "boot.h"
#include "ears.h"
#include "files.h"
#include "lang.h"
#include "music.h"
#include "net.h"
#include "prefs.h"
#include "thread.h"
#include "update.h"

enum { SET_EARS, SET_MUSIC, SET_START, SET_SERVER, SET_RELOAD, SET_LANG, SET_CREDITS, SET_EXIT, SET_COUNT };

/* QR code for the remote. The server draws it (/qr.txt: ones and zeros), we only put the squares */
static char* volatile qr;

static volatile bool qr_busy;

static void* qr_job(void* a) {
    (void)a;
    char url[320];
    snprintf(url, sizeof url, "%s/qr.txt", settings.cdn);
    char* t = net_get_text(url, 8192);
    /* the old one stays in memory: the drawing code may be reading it right now */
    if (t && strspn(t, "01\n") == strlen(t) && strlen(t) > 400)
        qr = t;
    else
        free(t);
    qr_busy = false;
    return NULL;
}

void qr_load(void) {
    static char from[256];
    pthread_t th;
    if (qr_busy || (qr && !strcmp(from, settings.cdn))) return;
    snprintf(from, sizeof from, "%s", settings.cdn);
    qr = NULL;
    qr_busy = true;
    if (thread_start(&th, qr_job, NULL) == 0)
        pthread_detach(th);
    else
        qr_busy = false;
}

static void draw_phone(float x, float y, bool narrow) {
    const char* q = qr;
    uint64_t room, all;
    static double next;
    static char space[80];
    static bool en;
    /* free space once every few seconds and after a language change */
    if (ui.now >= next || en != lang_en()) {
        char a[24], b[24];
        next = ui.now + 5;
        space[0] = 0;
        en = lang_en();
        if (plat_space(plat_temp_dir(), &room, &all)) {
            bytes_text((double)room, a, sizeof a);
            bytes_text((double)all, b, sizeof b);
            snprintf(space, sizeof space, tr("Free on PS4: %s of %s"), a, b);
        }
    }
    if (!narrow && !q && boot_alone()) {
        gfx_text(T_BTN, x, y + 40, "Works without a PC", TEXT);
        gfx_text_wrap(
            T_GHOST, x, y + 78, 620, 32, 4,
            "Apps come straight from the internet. Movies and the phone remote need the server. An Android phone can run it, see Come2Store on GitHub.",
            DIM);
        gfx_text(T_GHOST, x, y + 222, space, DIM);
        return;
    }
    if (narrow || !q) {
        gfx_text(T_GHOST, x, narrow ? y + 214 : y + 40, space, DIM);
        return;
    }
    int n = (int)strcspn(q, "\n");
    float s = floorf(208.f / n), side = s * n;
    gfx_rrect(x, y, side + 24, side + 24, 14, TEXT);
    for (int r = 0; r < n; r++)
        for (int c = 0, len; c < n; c += len) { /* neighbouring black fields as one rectangle */
            const char* row = q + r * (n + 1);
            for (len = 1; c + len < n && row[c + len] == row[c]; len++) {
            }
            if (row[c] == '1') gfx_rect(x + 12 + c * s, y + 12 + r * s, len * s, s, BG);
        }
    gfx_text(T_BTN, x + side + 52, y + 70, "Use your phone as a remote", TEXT);
    gfx_text_wrap(T_GHOST, x + side + 52, y + 108, 340, 34, 3, "Scan it with your camera on the same Wi-Fi.",
                  DIM);
    gfx_text_fit(T_GHOST, x + side + 52, y + 204, 400, space, DIM);
}

/* one line of the drawer: the text on the left, the value on the right */
void set_line(float x, float y, float bw, const char* label, const char* value, rgba c, bool on, float v) {
    outline(x + 56, y, bw, SET_H, 13, 2, on ? TEXT : LINE2);
    float vw = fminf(gfx_text_w(T_GHOST, value), bw * 0.5f), room = bw - 56 - (value[0] ? vw + 24 : 0);
    gfx_text_fit(T_BTN, x + 84, y + SET_H / 2 + 9, room, label, TEXT);
    if (value[0]) gfx_text_fit(T_GHOST, x + 56 + bw - 28 - vw, y + SET_H / 2 + 8, vw + 1, value, c);
    if (on) focus_ring(x + 56, y, bw, SET_H, 13, v);
}

static void draw_keys(float x, float w, bool sides) {
    gfx_rect(x + 2, VH - FOOT, w, FOOT, BG);
    hline(x + 2, VH - FOOT, w, 1);
    float gx = x + 56, cy = VH - FOOT / 2 + 1;
    if (sides)
        gx += gfx_text(T_TAB, gx, cy + 8, "Left and right: quieter, louder", DIM) + 36;
    else if (!ui.credits_open) {
        gx += glyph(gx, cy, BTN_CROSS, LINE2, TEXT) + 11;
        gx += gfx_text(T_TAB, gx, cy + 8, "Select", DIM) + 36;
    }
    gx += glyph(gx, cy, BTN_CIRCLE, LINE2, TEXT) + 11;
    gfx_text(T_TAB, gx, cy + 8, ui.ears_open || ui.credits_open ? "Back" : "Close", DIM);
    /* the volume line needs the whole width; while sliding in, it waits */
    if (!sides && x + w <= VW + 1) music_hint(1);
}

/* Whose work is inside. The same people are in README.md and NOTICE.txt: a change here needs a change there
 */
static void draw_credits(float x, float w) {
    static const struct {
        const char *who, *what;
    } C[] = {
        {"PS4-Store \xC2\xB7 LightningMods", "This app started from its code"},
        {"BTAudio4 \xC2\xB7 Alexutzu, XB-01", "Most of the headphones part"},
        {"OrbisMozi \xC2\xB7 goph-R", "How the movie player is built"},
        {"Itemzflow \xC2\xB7 LightningMods, FPKGi+ \xC2\xB7 jw-notes", "Opening other apps"},
        {"GoldHEN SDK, libjbc \xC2\xB7 sleirsgoevy", "Working with the PS4 system"},
        {"OpenOrbis, bucanero, bigboss", "Tools that make PS4 apps possible"},
        {"FFmpeg, curl, SQLite, stb, minimp3 \xC2\xB7 lieff", "Movies, network, pictures and sound"},
        {"ezRemote \xC2\xB7 cy33hc", "The idea for the file manager"},
        {"Elevator Music 2 \xC2\xB7 Alex McCulloch", "The music you hear"},
    };

    gfx_text(T_H2, x + 56, 112, "Credits", TEXT);
    float y =
        152 +
        34 *
            gfx_text_wrap(
                T_GHOST, x + 56, 152, w - 112, 32, 2,
                "Made by Come2play with the help of Claude (AI), on top of the work of these people. Thank you!",
                DIM);
    for (size_t i = 0; i < sizeof C / sizeof C[0]; i++, y += 80) {
        gfx_text_fit(T_BTN, x + 56, y + 38, w - 112, C[i].who, TEXT);
        gfx_text_fit(T_SMALL, x + 56, y + 66, w - 112, C[i].what, DIM);
    }
    gfx_text(T_SMALL, x + 56, y + 36, "The full list is in NOTICE.txt on GitHub.", DIM2);
}

/* the grey text on the right side of a line in the settings */
static const char* setting_value(int line, rgba* color) {
    static ears_t e; /* it holds the name we return */
    const char* host = strstr(settings.cdn, "://");
    switch (line) {
        case SET_EARS:
            ears_get(&e);
            if (!e.known) return "";
            if (!e.running || e.link != 2) return "Disconnected";
            *color = LIME;
            return e.name;
        case SET_MUSIC:
            if (!music_have()) return "No song";
            return settings.quiet ? "Off" : "On";
        case SET_START:
            return "Find apps";
        case SET_SERVER:
            if (boot_searching()) return "Searching";
            if (boot_alone()) return "No PC";
            return host ? host + 3 : settings.cdn;
        case SET_LANG:
            return lang_en() ? "English" : "Polish";
        default:
            return "";
    }
}

/* the drawer from the right, like the filters on the website */
void draw_settings(float v) {
    if (v <= 0.01f) return;
    const float w = 760, x = VW - w * v;
    gfx_rect(0, 0, VW, VH, with_alpha(BG, 0.72f * v));
    gfx_rect(x, 0, w, VH, BG);
    gfx_rect(x, 0, 2, VH, LINE2);
    if (ui.ears_open) {
        draw_ears(x, w, v);
        draw_keys(x, w, ui.ear_row == EAR_VOL);
        return;
    }
    if (ui.credits_open) {
        draw_credits(x, w);
        draw_keys(x, w, false);
        return;
    }
    gfx_text(T_H2, x + 56, 112, "Settings", TEXT);
    static const char* const label[SET_COUNT] = {"Headphones",      "Music",    "Come2Start", "PC address",
                                                 "Reload the list", "Language", "Credits",    "Exit"};
    for (int i = 0; i < SET_COUNT; i++) {
        rgba color = DIM;
        const char* value = setting_value(i, &color);
        set_line(x, 164 + i * SET_STEP, w - 112, label[i], value, color, i == ui.set_row, v);
    }
    char t[80];
    if (update_ready()) {
        float y = 164 + SET_COUNT * SET_STEP + 12, bw = w - 112;
        gfx_rrect(x + 56, y, bw, 178, 13, with_alpha(LIME, 0.10f));
        snprintf(t, sizeof t, tr("New Come2Store %s is ready"), update_ready());
        gfx_text(T_BTN, x + 84, y + 50, t, LIME);
        gfx_text(T_GHOST, x + 84, y + 92, "It's already on the console. Install it here:", TEXT);
        gfx_text(T_GHOST, x + 84, y + 124, "PS4 Settings, GoldHEN, Package Installer,", DIM);
        gfx_text(T_GHOST, x + 84, y + 152, "Come2Store.pkg", DIM);
    }
    draw_phone(x + 56, 164 + SET_COUNT * SET_STEP, update_ready() != NULL);
    int guard = guard_state();
    if (guard > 0)
        gfx_text(T_GHOST, x + 56, VH - FOOT - 74, "Come2Rescue is running", LIME);
    else if (guard < 0) {
        gfx_text(T_GHOST, x + 56, VH - FOOT - 130, "Come2Rescue is off. Turn it on in GoldHEN:", ORANGE);
        gfx_text(T_GHOST, x + 56, VH - FOOT - 102, "Utilities, Payloader LaunchPad,", DIM);
        gfx_text(T_GHOST, x + 56, VH - FOOT - 74, "come2rescue.bin", DIM);
    }
    snprintf(t, sizeof t, "Come2Store " STORE_VERSION DOT "%s", plat_build_id());
    gfx_text(T_SMALL, x + 56, VH - FOOT - 34, t, DIM2);
    draw_keys(x, w, false);
}

/* the touchpad anywhere, or the line in the settings */
void music_switch(void) {
    if (!music_have()) {
        toast(ORANGE, "Put a song in /data/Come2Store/music.mp3 and open Come2Store again.");
        return;
    }
    settings.quiet = !settings.quiet;
    prefs_save();
    if (!settings.quiet && music_name()[0])
        toast(LIME, "Music on: %s", music_name());
    else
        toast(LIME, settings.quiet ? "Music off" : "Music on");
}

void settings_show(bool on) {
    ui.settings_open = on;
    if (on) {
        ui.set_row = 0;
        ui.ears_open = ui.credits_open = false;
        guard_check();
        qr_load();
    }
    ears_open(on);
    tween_to(&ui.settings, on ? 1 : 0, 0.28f, ui.now);
}

void ask_server(void) {
    if (ui.ready && tasks_active())
        toast(ORANGE, "Wait for the download to finish");
    else if (ui.ready && tasks_ending())
        toast(ORANGE, "The last download is still stopping. Try again in a moment.");
    else if (plat_text_begin("Address from the server window", settings.cdn))
        ui.typing = TYPE_SERVER;
    else
        toast(ORANGE, "The keyboard did not open");
}

/* X on the selected line */
static void settings_press(void) {
    switch (ui.set_row) {
        case SET_EARS:
            ui.ears_open = true;
            ui.ear_row = 0;
            break;
        case SET_MUSIC:
            music_switch();
            break;
        case SET_START:
            settings_show(false);
            start_show(true);
            break;
        case SET_SERVER:
            ask_server();
            break;
        case SET_RELOAD:
            if (ui.ready && tasks_active())
                toast(ORANGE, "Wait for the download to finish");
            else if (ui.ready && tasks_ending())
                toast(ORANGE, "The last download is still stopping. Try again in a moment.");
            else if (boot_state() != BOOT_RUNNING) {
                reload();
                settings_show(false);
            }
            break;
        case SET_LANG:
            snprintf(settings.lang, sizeof settings.lang, "%s", lang_en() ? "pl" : "en");
            lang_set(settings.lang);
            prefs_save();
            break;
        case SET_CREDITS:
            ui.credits_open = true;
            break;
        case SET_EXIT:
            if ((ui.ready && tasks_active()) || files_busy())
                toast(ORANGE, "A download is running. Wait for it or stop it.");
            else
                plat_quit();
            break;
    }
}

void settings_input(const input_t* in) {
    if (ui.ears_open) {
        ears_input(in);
        return;
    }
    if (ui.credits_open) {
        if (in->pressed & (BTN_CIRCLE | BTN_OPTIONS)) ui.credits_open = false;
        return;
    }
    if (in->pressed & (BTN_CIRCLE | BTN_OPTIONS))
        settings_show(false);
    else if (in->fire & BTN_UP)
        ui.set_row = (ui.set_row + SET_COUNT - 1) % SET_COUNT;
    else if (in->fire & BTN_DOWN)
        ui.set_row = (ui.set_row + 1) % SET_COUNT;
    else if (in->pressed & BTN_CROSS)
        settings_press();
}
