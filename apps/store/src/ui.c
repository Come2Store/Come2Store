/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* Colors, buttons, labels and the other small pieces every screen is made of. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "boot.h"
#include "covers.h"
#include "files.h"
#include "lang.h"
#include "music.h"

rgba BG, RAISED, LINE, LINE2, TEXT, DIM, DIM2, LIME, ORANGE;

void palette_init(void) {
    BG = RGB(0x0d0d10);
    RAISED = RGB(0x15151a);
    LINE = RGB(0x23232b);
    LINE2 = RGB(0x34343f);
    TEXT = RGB(0xf4f4f1);
    DIM = RGB(0xa1a1ac);
    DIM2 = RGB(0x8a8a96);
    LIME = RGB(0xa2ff3c);
    ORANGE = RGB(0xffa51f);
}

/* a cover without a picture: the same background and text colors every time for the same name (the panel
 * counts it the same way) */
static void plain_colors(const char* name, rgba* back, rgba* text) {
    static const uint32_t pairs[8][2] = {{0xD6506B, 0x14060A}, {0x1B3A2D, 0xB8F26B}, {0x10243F, 0x7CC4FF},
                                         {0xE8E4D8, 0x15151A}, {0xF2B632, 0x1A1405}, {0x2B1B4A, 0xC7A6FF},
                                         {0x47200F, 0xFFB07A}, {0x20222B, 0xE9E9EE}};
    uint32_t h = 7;
    for (const unsigned char* p = (const unsigned char*)name; *p; p++) h = h * 31 + *p;
    *back = RGB(pairs[(h >> 3) % 8][0]);
    *text = RGB(pairs[(h >> 3) % 8][1]);
}

void toast(rgba c, const char* fmt, ...) {
    if (ui.ntoast == 4) {
        memmove(&ui.toast[0], &ui.toast[1], sizeof ui.toast[0] * 3);
        ui.ntoast--;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ui.toast[ui.ntoast].text, sizeof ui.toast[0].text, tr(fmt), ap);
    va_end(ap);
    ui.toast[ui.ntoast].c = c;
    ui.toast[ui.ntoast++].t0 = ui.now;
}

void draw_toasts(void) {
    float y = VH - FOOT - 92;
    for (int i = ui.ntoast - 1; i >= 0; i--) {
        float age = (float)(ui.now - ui.toast[i].t0);
        if (age > 5) {
            memmove(&ui.toast[i], &ui.toast[i + 1], sizeof ui.toast[0] * (size_t)(ui.ntoast - i - 1));
            ui.ntoast--;
            continue;
        }
        float a = rise(ui.now, ui.toast[i].t0, 0, 0.3f) * (age > 4.7f ? (5 - age) / 0.3f : 1);
        rgba c = ui.toast[i].c;
        float w = fminf(gfx_text_w(T_GHOST, ui.toast[i].text), 1000) + 56, x = VW - M - w,
              ty = y + (1 - a) * 12;
        gfx_rrect(x, ty, w, 66, 16, with_alpha(mix_rgba(RAISED, c, 0.09f), a));
        outline(x, ty, w, 66, 16, 2, with_alpha(mix_rgba(LINE, c, 0.3f), a));
        gfx_text_fit(T_GHOST, x + 28, ty + 42, 1001, ui.toast[i].text, with_alpha(TEXT, a));
        y -= 78;
    }
}

void bytes_text(double b, char* out, size_t n) {
    if (b >= 1e9 * 1.073741824)
        snprintf(out, n, "%.1f GB", b / 1073741824.0);
    else
        snprintf(out, n, "%.0f MB", b / 1048576.0);
    lang_num(out);
}

/* "v01.08" / "01.08" -> "1.08" */
const char* ver(const char* v) {
    while (*v == 'v' || *v == 'V') v++;
    while (v[0] == '0' && v[1] >= '0' && v[1] <= '9') v++;
    return v;
}

void outline(float x, float y, float w, float h, float r, float t, rgba c) {
    gfx_rrect_line(x, y, w, h, r, t, c);
}

void hline(float x, float y, float w, float a) { gfx_rect(x, y, w, 2, with_alpha(LINE, a)); }

/* symbol of a pad button */
float glyph(float x, float cy, uint32_t btn, rgba line, rgba ink) {
    const float r = 18;
    if (btn == BTN_L1 || btn == BTN_R1 || btn == BTN_R3 || btn == BTN_OPTIONS || btn == BTN_TOUCHPAD) {
        const char* s = btn == BTN_TOUCHPAD ? "TOUCHPAD"
                        : btn == BTN_L1     ? "L1"
                        : btn == BTN_R1     ? "R1"
                        : btn == BTN_R3     ? "R3"
                                            : "OPTIONS";
        float w = gfx_text_w(T_GLYPH, s) + 22;
        outline(x, cy - r, w, 2 * r, r, 2, line);
        gfx_text(T_GLYPH, x + 11, cy + 7, s, ink);
        return w;
    }
    gfx_ring(x + r, cy, r, 2, line);
    if (btn == BTN_CROSS)
        gfx_text_center((tstyle){F_MEDIUM, 34, 0, false}, x + r, cy + 11, "\xC3\x97", ink);
    else if (btn == BTN_CIRCLE)
        gfx_ring(x + r, cy, 8, 2.6f, ink);
    else if (btn == BTN_SQUARE)
        outline(x + r - 7.5f, cy - 7.5f, 15, 15, 2, 2.6f, ink);
    else
        gfx_text_center((tstyle){F_BODY, 20, 0, false}, x + r, cy + 6, "\xE2\x96\xB3", ink);
    return 2 * r;
}

/* always in the same corner, on every screen: nobody should have to look for how to switch the music off */
void music_hint(float a) {
    if (!music_have()) return;
    const char* s = settings.quiet ? "Play music" : "Mute music";
    float x = VW - M - gfx_text_w(T_TAB, s) - 11 - gfx_text_w(T_GLYPH, "TOUCHPAD") - 22,
          cy = VH - FOOT / 2 + 1;
    x += glyph(x, cy, BTN_TOUCHPAD, with_alpha(LINE2, a), with_alpha(TEXT, a)) + 11;
    gfx_text(T_TAB, x, cy + 8, s, with_alpha(DIM, a));
}

/* bottom bar with a line, like in a phone app */
void footer(const hint_t* h, int n, float a) {
    if (a <= 0.01f) return;
    gfx_rect(0, VH - FOOT, VW, FOOT, with_alpha(BG, a));
    hline(0, VH - FOOT, VW, a);
    float x = M, cy = VH - FOOT / 2 + 1;
    for (int i = 0; i < n; i++) {
        x += glyph(x, cy, h[i].btn, with_alpha(LINE2, a), with_alpha(TEXT, a)) + 11;
        x += gfx_text(T_TAB, x, cy + 8, h[i].label, with_alpha(DIM, a)) + 36;
    }
    music_hint(a);
}

void topbar(float y, float a) {
    float x = M + gfx_text(T_LOGO, M, y + 57, "COME2", with_alpha(TEXT, a));
    gfx_text(T_LOGO, x, y + 57, "STORE", with_alpha(LIME, a));
    hline(0, y + BAR, VW, a);
    /* computer: a green icon when it answers */
    bool off = ui.ready ? boot_offline() : boot_state() == BOOT_FAILED;
    const float s = 54, cx = VW - M - s, cy = y + (BAR - s) / 2;
    outline(cx, cy, s, s, s / 2, 2, with_alpha(LINE2, a));
    art_draw(off ? A_COMPUTER_OFF : A_COMPUTER, cx + 14, cy + 14, 26, a);
    char files[40];
    if (off && boot_alone())
        gfx_text_right(T_TAB, cx - 16, cy + 35, "No PC", with_alpha(DIM, a));
    else if (off && ui.ready)
        gfx_text_right(T_TAB, cx - 16, cy + 35, "PC is asleep", with_alpha(ORANGE, a));
    else if (files_status(files, sizeof files))
        gfx_text_right(T_TAB, cx - 16, cy + 35, files, with_alpha(LIME, a));
}

/* the character stands on the line: grows from behind it and sways a little */
void figure(art_t who, float cx, float line, float h, double t0, float delay, float a) {
    float in = clampf((float)((ui.now - t0 - delay) / 0.4), 0, 1);
    if (in <= 0) return;
    float up = bezier(0.25f, 0.85f, 0.35f, 1.05f, in);
    float sway = (0.5f + 0.5f * sinf((float)ui.now * 1.4f + delay * 9)) * 3;
    float w = art_width(who, h);
    gfx_clip(cx - w / 2 - 4, line - h - 20, w + 8, h + 20);
    art_draw(who, cx - w / 2, line - h * up + sway, h, a);
    gfx_unclip();
}

float cta(float x, float y, float w, float h, const char* label, art_t icon, bool with_icon, uint32_t btn,
          float a) {
    float tw = gfx_text_w(T_BTN, label), iw = with_icon ? 38 : 0, gw = btn ? 48 : 0;
    if (w <= 0) w = tw + iw + gw + 56;
    gfx_rrect(x, y, w, h, 13, with_alpha(LIME, a));
    float cx = x + (w - tw - iw - gw) / 2, cy = y + h / 2;
    if (with_icon) art_draw(icon, cx, cy - 14, 28, a);
    gfx_text(T_BTN, cx + iw, cy + 9.5f, label, with_alpha(BG, a));
    if (btn) glyph(cx + iw + tw + 12, cy, btn, with_alpha(BG, 0.45f * a), with_alpha(BG, a));
    return w;
}

float ghost(float x, float y, float w, float h, const char* label, uint32_t btn, float a) {
    float tw = gfx_text_w(T_GHOST, label), gw = btn ? 48 : 0;
    if (w <= 0) w = tw + gw + 48;
    outline(x, y, w, h, 13, 2, with_alpha(LINE2, a));
    float cx = x + (w - tw - gw) / 2, cy = y + h / 2;
    gfx_text(T_GHOST, cx, cy + 8.5f, label, with_alpha(TEXT, a));
    if (btn) glyph(cx + tw + 12, cy, btn, with_alpha(LINE2, a), with_alpha(TEXT, a));
    return w;
}

void focus_ring(float x, float y, float w, float h, float r, float a) {
    outline(x - 8, y - 8, w + 16, h + 16, r + 8, 4, with_alpha(LIME, a));
}

float badge_w(const char* t) { return gfx_text_w(T_BADGE, t) + 22; }

void badge(float x, float y, const char* text, rgba c, float a) {
    gfx_rrect(x, y, badge_w(text), 34, 8, with_alpha(RGBA(0x0d0d10, 0.72f), a));
    gfx_text(T_BADGE, x + 11, y + 24.5f, text, with_alpha(c, a));
}

void cover(float x, float y, float w, float h, int app, float a, float prio) {
    float fade = 0;
    covers_want(app, prio);
    const image_t* img = covers_get(app, ui.now, &fade);
    const app_t* p = &catalog.apps[app];
    if (fade < 1) {
        float k = w / CW;
        rgba back, text;
        plain_colors(p->name, &back, &text);
        gfx_rrect(x, y, w, h, 10 * k, with_alpha(back, a));
        float ta = a * (1 - fade);
        gfx_text((tstyle){F_BOLD, 18 * k, 0, false}, x + 16 * k, y + 76 * k, p->category_label,
                 with_alpha(text, ta));
        gfx_text_wrap((tstyle){F_DISPLAY, 38 * k, -0.02f, false}, x + 15 * k, y + 114 * k, w - 30 * k, 38 * k,
                      6, p->name, with_alpha(text, ta));
    }
    if (img) gfx_image(img, x, y, w, h, a * fade);
}

float tab(float x, float y, const char* label, int count, bool on, float a) {
    char n[12];
    snprintf(n, sizeof n, "%d", count);
    float lw = gfx_text_w(T_TAB, label), w = lw + gfx_text_w(T_TABN, n) + 48;
    gfx_rrect(x, y, w, 54, 27, with_alpha(on ? TEXT : RAISED, a));
    if (!on) outline(x, y, w, 54, 27, 2, with_alpha(LINE, a));
    gfx_text(T_TAB, x + 20, y + 35, label, with_alpha(on ? BG : TEXT, a));
    gfx_text(T_TABN, x + 28 + lw, y + 35, n, with_alpha(on ? BG : TEXT, a));
    return w;
}

/* empty screen: a character on the line, one sentence and a button */
void say(art_t who, const char* big, const char* text, const char* strong, float a) {
    const float cx = VW / 2.f, line = 470;
    figure(who, cx, line, 200, ui.boot_t0, 0, a);
    gfx_rect(cx - 150, line, 300, 2, with_alpha(LINE2, a));
    gfx_text_center(T_H2, cx, line + 74, big, with_alpha(TEXT, a));
    char buf[400];
    snprintf(buf, sizeof buf, "%s", tr(text)); /* the whole sentence before splitting into lines */
    float y = line + 122;
    for (char* l = strtok(buf, "\n"); l; l = strtok(NULL, "\n"), y += 38)
        gfx_text_center(T_LEAD, cx, y, l, with_alpha(DIM, a));
    if (strong) gfx_text_center(T_PANEL, cx, y + 22, strong, with_alpha(LIME, a));
}
