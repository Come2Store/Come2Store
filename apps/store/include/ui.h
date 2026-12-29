/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/*
 * What the screens of Come2Store share: sizes, colors, text styles, the state and the small drawing pieces.
 * ui.c holds the pieces, list.c the list of apps, screen_*.c one screen each, and app.c puts it all together.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "anim.h"
#include "art.h"
#include "catalog.h"
#include "gfx.h"
#include "plat.h"
#include "start.h"
#include "tasks.h"

/* Rules from the Come2play style: almost black background, one green, flat, no gradients.
   Sizes from the website enlarged by about 35%, because this is watched from bed. */

#define M 80.f /* side margin */
#define BAR 92.f
#define COLS 6
#define GAP 26.f
#define CW ((VW - 2 * M - (COLS - 1) * GAP) / COLS)
#define CH (CW * 1.5f)
#define ROW (CH + 104.f)
#define LINE_Y 300.f /* the line the crew stands on */
#define TABS_Y 354.f
#define GRID_Y 440.f
#define FOOT 74.f
#define DOT " \xC2\xB7 "

extern rgba BG, RAISED, LINE, LINE2, TEXT, DIM, DIM2, LIME, ORANGE;

static const tstyle T_LOGO = {F_DISPLAY, 31.f, -0.01f, false};
static const tstyle T_HUGE = {F_DISPLAY, 150.f, -0.04f, false};
static const tstyle T_BIG = {F_DISPLAY, 104.f, -0.04f, false};
static const tstyle T_H1 = {F_DISPLAY, 62.f, -0.03f, false};
static const tstyle T_H2 = {F_DISPLAY, 40.f, -0.02f, false};
static const tstyle T_PANEL = {F_DISPLAY, 34.f, -0.01f, false};
static const tstyle T_LEAD = {F_BODY, 27.f, 0.f, false};
static const tstyle T_UNIT = {F_BOLD, 29.f, 0.f, false};
static const tstyle T_BTN = {F_DISPLAY, 27.f, 0.f, false};
static const tstyle T_GHOST = {F_MEDIUM, 24.f, 0.f, false};
static const tstyle T_TAB = {F_MEDIUM, 23.f, 0.f, false};
static const tstyle T_TABN = {F_DISPLAY, 23.f, 0.f, false};
static const tstyle T_CARD = {F_BOLD, 25.f, 0.f, false};
static const tstyle T_FACT = {F_BOLD, 21.f, 0.f, false};
static const tstyle T_SMALL = {F_MEDIUM, 21.f, 0.f, false};
static const tstyle T_BADGE = {F_BOLD, 20.f, 0.f, false};
static const tstyle T_GLYPH = {F_BOLD, 20.f, 0.f, false};
static const tstyle T_FACTV = {F_DISPLAY, 32.f, -0.01f, false};

typedef struct {
    uint32_t held, pressed, fire; /* fire = pressed, or repeated while held */
} input_t;

typedef struct {
    category_t cat;

    enum { F_ALL, F_HAVE, F_CAT, F_PAIR } kind;

    int count;
    const char* label;
} filter_t;

typedef struct {
    uint32_t btn;
    const char* label;
} hint_t;

/* everything the screens remember */
typedef struct {
    double now, dt;
    bool ready;
    int* list;
    int nlist, sel;
    double list_t0;
    float scroll, focus_x, focus_y;
    double boot_t0;
    bool hero; /* the "Back to..." button is selected */
    char last_tid[32];
    int last_app;
    filter_t filters[8];
    int nfilters, filter;
    char query[128];
    /* app page */
    bool detail_open;
    int det_app;
    tween_t detail;
    double det_t0, confirm_until, remove_until;
    float from_x, from_y;
    /* settings */
    bool settings_open;
    int sort; /* 0 newest, 1 from A to Z, 2 largest */
    int set_row;
    bool ears_open;    /* the drawer shows headphones instead of settings */
    bool credits_open; /* or the people whose work is inside */
    int ear_row;
    tween_t settings;

    /* system keyboard */
    enum { TYPE_NONE, TYPE_SEARCH, TYPE_SERVER } typing;

    bool input_lock;
    char keep_tid[32];
    int old_count;
    tstate_t* last_state;

    struct {
        char text[160];
        rgba c;
        double t0;
    } toast[4];

    int ntoast;
} ui_t;

extern ui_t ui;

/* Three steps: what you want to do, what it suggests, installing. The data comes from the server (start.c),
 * and the ordinary queue installs (tasks.c). */

enum { ST_OFF, ST_GOALS, ST_PICK, ST_GO };

/* everything Come2Start remembers */
typedef struct {
    int step, goal, row;
    double t0, open_at;
    tween_t in;
    bool goals[START_GOALS], pick[START_APPS];
    start_view_t v;
    /* talking to the server */
    bool need;       /* send a report */
    double again_at; /* but not earlier */
    char log[2048];  /* what has finished; disappears once the server accepts it */
    /* this many characters of log are in the report that was sent, -1: nothing sent */
    int sent;
    char mine[START_APPS][12]; /* installations ordered by Come2Start */
    int nmine;
} wizard_t;

extern wizard_t wiz;

/* ui.c */
void palette_init(void);
void toast(rgba c, const char* fmt, ...);
void draw_toasts(void);
void bytes_text(double b, char* out, size_t n);
const char* ver(const char* v);
void outline(float x, float y, float w, float h, float r, float t, rgba c);
void hline(float x, float y, float w, float a);
float glyph(float x, float cy, uint32_t btn, rgba line, rgba ink);
void music_hint(float a);
void footer(const hint_t* h, int n, float a);
void topbar(float y, float a);
void figure(art_t who, float cx, float line, float h, double t0, float delay, float a);
float cta(float x, float y, float w, float h, const char* label, art_t icon, bool with_icon, uint32_t btn,
          float a);
float ghost(float x, float y, float w, float h, const char* label, uint32_t btn, float a);
void focus_ring(float x, float y, float w, float h, float r, float a);
float badge_w(const char* t);
void badge(float x, float y, const char* text, rgba c, float a);
void cover(float x, float y, float w, float h, int app, float a, float prio);
float tab(float x, float y, const char* label, int count, bool on, float a);
void say(art_t who, const char* big, const char* text, const char* strong, float a);

/* list.c */
void build_filters(void);
void rebuild_list(const char* keep);
int sel_app(void);
int fw_num(const char* s);
bool fw_too_new(const app_t* a);
bool busy(tstate_t s);
void select_to(int i);

/* screen_home.c */
float cell_x(int i);
float cell_y(int i);
float scroll_target(void);
void draw_home(float a);
void home_input(const input_t* in);

/* screen_app.c */
void draw_detail(float v);
void open_detail(void);
void last_path(char* out, size_t n);
void launch(int app);
void primary(int app);
void detail_input(const input_t* in);

/* the drawer under OPTIONS: eight lines and the QR code just fit above the version number */
#define SET_STEP 56.f
#define SET_H 47.f

enum { EAR_GO, EAR_VOL, EAR_TV, EAR_LIST };

/* screen_settings.c */
void qr_load(void);
void set_line(float x, float y, float bw, const char* label, const char* value, rgba c, bool on, float v);
void draw_settings(float v);
void music_switch(void);
void settings_show(bool on);
void ask_server(void);
void settings_input(const input_t* in);

/* screen_headphones.c */
void draw_ears(float x, float w, float v);
void ears_input(const input_t* in);

/* screen_start.c */
void start_show(bool on);
void start_first_time(void);
void start_ended(int app, tstate_t s);
void start_tick(void);
void draw_start(float a);
void start_input(const input_t* in);

/* app.c */
void reload(void);
