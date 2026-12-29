/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* Come2Watch: the list of movies and the player. Looks like Come2Store. */
#include "app.h"
#include "lang.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "art.h"
#include "boot.h"
#include "gfx.h"
#include "ini.h"
#include "log.h"
#include "net.h"
#include "usb.h"
#include "control.h"
#include "plat.h"
#include "thread.h"
#include "video.h"

#define WATCH_VERSION "0.9"
#define M 80.f
#define FOOT 74.f
#define ROW 116.f
#define TOP 236.f
#define SHOW ((int)((VH - FOOT - TOP) / ROW))

settings_t settings;
static rgba BG, RAISED, LINE, LINE2, TEXT, DIM, DIM2, LIME, ORANGE;
static const tstyle T_LOGO = {F_DISPLAY, 31.f, -0.01f, false}, T_H1 = {F_DISPLAY, 62.f, -0.03f, false},
                    T_H2 = {F_DISPLAY, 40.f, -0.02f, false}, T_LEAD = {F_BODY, 27.f, 0.f, false},
                    T_NAME = {F_BOLD, 30.f, 0.f, false}, T_SUB = {F_MEDIUM, 23.f, 0.f, false},
                    T_TIME = {F_DISPLAY, 28.f, 0.f, false}, T_GLYPH = {F_BOLD, 20.f, 0.f, false},
                    T_SMALL = {F_MEDIUM, 21.f, 0.f, false};

typedef struct {
    char id[24], title[200], why[120];
    uint64_t bytes;
    double secs, at;            /* length; where watching stopped */
    char series[120], part[40]; /* series and "season 1, episode 5"; empty: an ordinary movie */
    bool seen;
    char path[600]; /* a movie from a USB drive or the PS4 disk; empty: from the computer */
    bool usb;
} film_t;

static film_t* films;
static int nfilms, sel, playing = -1;
static float scroll;
static volatile int loading; /* 1 running, 2 ready, 3 error */
static char* loaded_text;    /* fresh list from the computer */
static char* pc_text;        /* last list from the computer; NULL: we have not talked to it */
static local_t* loc;         /* movies from the USB drive, the ones on the screen */
static int nloc;
static local_t* new_loc; /* and the ones just found */
static int new_nloc;
static volatile bool loc_ready, loc_again = true;
/* someone has already pressed a button; the USB drives have been checked */
static bool touched, loc_known;
static bool fill; /* picture fills the screen */
static char note[200];
static double note_until;
static double born, now, dt, osd_until, seek_to = -1, seek_at, next_save, spin;
static bool away_paused, log_due;
static char want_film[24]; /* from the phone, while the list is still loading */
static int volume = 100;
static int subs_size = 1;          /* 0 small, 1 normal, 2 large */
static double subs_shift, sync_by; /* seconds */
/* next episode: which one and when it starts by itself; next_at = 0: waits for X, because nobody has pressed
 * anything for long */
#define NEXT_WAIT 12
#define ALONE \
    3 /* after this many episodes in a row with no button pressed we ask whether anyone is still watching */
static int next_up = -1, alone;
static double next_at;
static char last_id[24]; /* the movie played last */

/* ------------------------------------------------------------------ settings, logs, progress */

static int on_ini(void* u, const char* s, const char* k, const char* v, int l) {
    (void)s, (void)l;
    if (!strcasecmp(k, "LANG")) snprintf(settings.lang, sizeof settings.lang, "%.2s", v);
    if (!strcasecmp(k, "CDN") && !strncasecmp(v, "http", 4)) snprintf(u, sizeof settings.cdn, "%s", v);
    return 1;
}

static void find_server(void) {
    /* the same address Come2Store already knows */
    snprintf(settings.cdn, sizeof settings.cdn, "%s", DEFAULT_SERVER);
    char p[600];
    snprintf(p, sizeof p, "%s/../WRZT00001/settings.ini", plat_data_dir());
    if (access(p, R_OK) == 0) ini_parse(p, on_ini, settings.cdn);
    if (getenv("STORE_CDN")) snprintf(settings.cdn, sizeof settings.cdn, "%s", getenv("STORE_CDN"));
    size_t n = strlen(settings.cdn);
    while (n && settings.cdn[n - 1] == '/') settings.cdn[--n] = 0;
    lang_set(settings.lang); /* also shared with Come2Store */
    log_info("[watch] version " WATCH_VERSION ", server %s, language %s", settings.cdn, lang_code());
}

static void send_log(const char* file, const char* as) {
    char p[600], url[400];
    snprintf(p, sizeof p, "%s/logs/%s", plat_data_dir(), file);
    FILE* f = fopen(p, "rb");
    if (!f) return;
    char* b = malloc(200000);
    size_t n = 0;
    if (b) {
        fseek(f, 0, SEEK_END);
        long z = ftell(f);
        fseek(f, z > 200000 ? z - 200000 : 0, SEEK_SET);
        n = fread(b, 1, 200000, f);
    }
    fclose(f);
    snprintf(url, sizeof url, "%s/api/log?n=%s", settings.cdn, as);
    if (n) net_post(url, b, n);
    free(b);
}

static void* log_job(void* first) {
    if (first) {
        send_log("crash.txt", "Come2Watch-crash.txt");
        send_log("store.prev.log", "Come2Watch-previous.log");
    }
    send_log("store.log", "Come2Watch-now.log");
    return NULL;
}

static void post_logs(bool first) {
    pthread_t th;
    if (thread_start(&th, log_job, first ? &films : NULL) == 0) pthread_detach(th);
}

static void progress_path(char* p, size_t n) { snprintf(p, n, "%s/progress.txt", plat_data_dir()); }

/* the phone also wants to know what was watched and how far */
static void* progress_job(void* text) {
    char url[320];
    snprintf(url, sizeof url, "%s/api/watched", settings.cdn);
    net_post(url, text, strlen(text));
    free(text);
    return NULL;
}

/* lines "id seconds"; -1 means watched to the end, and the line with > is the one played last */
static void save_progress(void) {
    char p[600], id[24];
    double at;
    size_t cap = (size_t)nfilms * 40 + 65536, n = 0;
    char* t = malloc(cap);
    if (!t) return;
    progress_path(p, sizeof p);
    n += (size_t)snprintf(t, cap, ">%s 0\n", last_id[0] ? last_id : "-");
    for (int i = 0; i < nfilms; i++)
        if (films[i].at > 5 || films[i].seen)
            n += (size_t)snprintf(t + n, cap - n, "%s %.0f\n", films[i].id,
                                  films[i].at > 5 ? films[i].at : -1);
    /* movies that are not visible now (unplugged drive, sleeping computer) must remember their place too */
    FILE* f = fopen(p, "r");
    while (f && n + 40 < cap && fscanf(f, "%23s %lf", id, &at) == 2) {
        bool here = id[0] == '>';
        for (int i = 0; i < nfilms && !here; i++) here = !strcmp(films[i].id, id);
        if (!here) n += (size_t)snprintf(t + n, cap - n, "%s %.0f\n", id, at);
    }
    if (f) fclose(f);
    f = fopen(p, "w");
    if (f) {
        fputs(t, f);
        fclose(f);
    }
    pthread_t th;
    if (thread_start(&th, progress_job, t) == 0)
        pthread_detach(th);
    else
        free(t);
}

static void prefs_path(char* p, size_t n) { snprintf(p, n, "%s/settings.txt", plat_data_dir()); }

static void save_prefs(void) {
    char p[600];
    prefs_path(p, sizeof p);
    FILE* f = fopen(p, "w");
    if (f) {
        fprintf(f, "%d %d %.0f %d\n", volume, subs_size, sync_by * 1000, fill);
        fclose(f);
    }
}

static void load_prefs(void) {
    char p[600];
    int v, s, z = 0;
    double ms;
    prefs_path(p, sizeof p);
    FILE* f = fopen(p, "r");
    if (f && fscanf(f, "%d %d %lf %d", &v, &s, &ms, &z) >= 3 && v >= 0 && v <= 200 && s >= 0 && s <= 2 &&
        ms >= -300 && ms <= 1000) {
        volume = v;
        subs_size = s;
        sync_by = ms / 1000;
        fill = z == 1;
    }
    if (f) fclose(f);
    video_volume(volume);
    video_sync(sync_by);
    video_fill(fill);
}

static void load_progress(void) {
    char p[600], id[24];
    double at;
    progress_path(p, sizeof p);
    FILE* f = fopen(p, "r");
    while (f && fscanf(f, "%23s %lf", id, &at) == 2)
        for (int i = 0; i < nfilms; i++)
            if (!strcmp(films[i].id, id)) {
                films[i].at = at > 0 ? at : 0;
                films[i].seen = at < 0;
            } else if (id[0] == '>' && !strcmp(films[i].id, id + 1))
                snprintf(last_id, sizeof last_id, "%s", id + 1);
    if (f) fclose(f);
}

/* the episode after this one, or -1. The server sends episodes in order, so looking next door is enough */
static int episode_by(int i, int step) {
    int n = i + step;
    return i >= 0 && n >= 0 && n < nfilms && films[i].series[0] &&
                   !strcmp(films[i].series, films[n].series) && !films[n].why[0] &&
                   !films[i].path[0] == !films[n].path[0]
               ? n
               : -1;
}

/* a line of the list: id \t seconds \t bytes \t why it will not play (empty: it will) \t series \t season and
 * episode \t title */
static void* list_job(void* a) {
    (void)a;
    char url[320];
    snprintf(url, sizeof url, "%s/movies.txt?v=2", settings.cdn);
    loaded_text = net_get_text(url, 1 << 20);
    static int silent;
    if (loaded_text)
        silent = 0;
    else if (silent++ % 6 == 0 &&
             net_find(
                 settings.cdn,
                 sizeof settings.cdn)) { /* not there under this address: we look for it on the network */
        snprintf(url, sizeof url, "%s/movies.txt?v=2", settings.cdn);
        loaded_text = net_get_text(url, 1 << 20);
    }
    loading = loaded_text ? 2 : 3;
    return NULL;
}

static void load_list(void) {
    pthread_t th;
    if (loading == 1) return;
    loading = 1;
    if (thread_start(&th, list_job, NULL) == 0)
        pthread_detach(th);
    else
        loading = 3;
}

/* USB drives: a separate thread, because a disk can take long to wake up. A new or unplugged one: search from
 * scratch. */
static void* drive_job(void* a) {
    (void)a;
    unsigned had = 0;
    for (;; usleep(2000 * 1000)) {
        unsigned have = local_drives();
        if (loc_ready || (have == had && !loc_again)) continue;
        loc_again = false;
        had = have;
        new_nloc = local_scan(&new_loc);
        loc_ready = true; /* app_frame does the rest once nobody is watching */
    }
    return NULL;
}

/* "season 2, episode 5" from the server */
static const char* part_text(const film_t* f) {
    static char t[64];
    int s, e;
    if (sscanf(f->part, "season %d, episode %d", &s, &e) == 2)
        snprintf(t, sizeof t, tr("season %d, episode %d"), s, e);
    else if (sscanf(f->part, "episode %d", &e) == 1)
        snprintf(t, sizeof t, tr("episode %d"), e);
    else
        return f->part;
    return t;
}

/* one list: first the movies from the USB drive and the PS4 disk, then the ones from the computer */
static void parse_list(void) {
    char keep[24] = "", *text = strdup(pc_text ? pc_text : "");
    if (touched && sel < nfilms) snprintf(keep, sizeof keep, "%s", films[sel].id);
    if (!text) return;
    int cap = 1 + nloc;
    for (char* c = text; *c; c++) cap += *c == '\n';
    film_t* f = calloc((size_t)cap, sizeof *f);
    int n = 0;
    for (; f && n < nloc; n++) {
        const local_t* l = &loc[n];
        snprintf(f[n].id, sizeof f[n].id, "%s", l->id);
        snprintf(f[n].path, sizeof f[n].path, "%s", l->path);
        snprintf(f[n].series, sizeof f[n].series, "%s", l->series);
        snprintf(f[n].part, sizeof f[n].part, "%s", l->part);
        f[n].bytes = l->bytes;
        f[n].usb = l->usb;
        if (l->part[0])
            snprintf(f[n].title, sizeof f[n].title, "%s, %s", l->series, part_text(&f[n]));
        else
            snprintf(f[n].title, sizeof f[n].title, "%s", l->title);
    }
    for (char *line = text, *end; f && line && *line && n < cap; line = end) {
        end = strchr(line, '\n');
        if (end) *end++ = 0;
        char* v[7] = {line};
        int k = 1;
        for (char* c = line; *c && k < 7; c++)
            if (*c == '\t') {
                *c = 0;
                v[k++] = c + 1;
            }
        if (k < 5 || strncmp(v[0], "f", 1)) continue;
        if (k < 7) {
            v[6] = v[4];
            v[4] = v[5] = "";
        } /* an older server does not know series */
        snprintf(f[n].id, sizeof f[n].id, "%s", v[0]);
        f[n].secs = atof(v[1]);
        f[n].bytes = strtoull(v[2], NULL, 10);
        snprintf(f[n].why, sizeof f[n].why, "%s", v[3]);
        snprintf(f[n].series, sizeof f[n].series, "%s", v[4]);
        snprintf(f[n].part, sizeof f[n].part, "%s", v[5]);
        if (f[n].series[0] && f[n].part[0])
            snprintf(f[n].title, sizeof f[n].title, "%s, %s", f[n].series, part_text(&f[n]));
        else
            snprintf(f[n].title, sizeof f[n].title, "%s", v[6]);
        n++;
    }
    free(text);
    if (!f) return;
    free(films);
    films = f;
    nfilms = n;
    sel = 0;
    load_progress();
    for (int i = 0; i < n; i++)
        if (!strcmp(films[i].id, keep[0] ? keep : last_id)) sel = i;
    /* at the start: where you stopped */
    if (!keep[0] && n && films[sel].seen && episode_by(sel, 1) >= 0) sel++;
    log_info("[watch] movies: %d", n);
}

/* ------------------------------------------------------------------ drawing */

static void clock_text(double s, char* o, size_t n) {
    int t = s > 0 ? (int)s : 0;
    if (t >= 3600)
        snprintf(o, n, "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
    else
        snprintf(o, n, "%d:%02d", t / 60, t % 60);
}

static float glyph(float x, float cy, uint32_t b) {
    const float r = 18;
    if (b == BTN_TRIANGLE) { /* a triangle out of three lines */
        gfx_ring(x + r, cy, r, 2, LINE2);
        gfx_text_center((tstyle){F_BODY, 20, 0, false}, x + r, cy + 6, "\xE2\x96\xB3", TEXT);
        return 2 * r;
    }
    if (b == BTN_L1 || b == BTN_OPTIONS || b == BTN_LEFT || b == BTN_R3) {
        const char* s = b == BTN_R3     ? "R3"
                        : b == BTN_L1   ? "L1  R1"
                        : b == BTN_LEFT ? "\xE2\x86\x90  \xE2\x86\x92"
                                        : "OPTIONS";
        float w = gfx_text_w(T_GLYPH, s) + 24;
        gfx_rrect_line(x, cy - r, w, 2 * r, r, 2, LINE2);
        gfx_text(T_GLYPH, x + 12, cy + 7, s, TEXT);
        return w;
    }
    gfx_ring(x + r, cy, r, 2, LINE2);
    if (b == BTN_CROSS)
        gfx_text_center((tstyle){F_MEDIUM, 34, 0, false}, x + r, cy + 11, "\xC3\x97", TEXT);
    else if (b == BTN_CIRCLE)
        gfx_ring(x + r, cy, 8, 2.6f, TEXT);
    else
        gfx_rrect_line(x + r - 7.5f, cy - 7.5f, 15, 15, 2, 2.6f, TEXT);
    return 2 * r;
}

static float hint(float x, float cy, uint32_t b, const char* t) {
    x += glyph(x, cy, b) + 11;
    return x + gfx_text(T_SUB, x, cy + 8, t, DIM) + 34;
}

static void spinner(float x, float y) {
    for (int i = 0; i < 3; i++)
        gfx_circle(x + (i - 1) * 34, y, 9,
                   with_alpha(LIME, 0.25f + 0.75f * fabsf(sinf((float)spin * 3 - i * 0.7f))));
}

static void message(art_t a, const char* t, const char* sub) {
    float w = art_width(a, 210);
    art_draw(a, VW / 2 - w / 2, 330, 210, 1);
    gfx_text_center(T_H2, VW / 2, 630, t, TEXT);
    gfx_text_center(T_LEAD, VW / 2, 682, sub, DIM);
}

static void draw_list(void) {
    gfx_rect(0, 0, VW, VH, BG);
    float x = gfx_text(T_LOGO, M, 58, "COME2", TEXT);
    gfx_text(T_LOGO, M + x, 58, "WATCH", LIME);
    const char* host = strstr(settings.cdn, "://");
    gfx_text_right(T_SMALL, VW - M, 56, !pc_text ? "No PC" : host ? host + 3 : settings.cdn, DIM2);
    gfx_rect(0, 94, VW, 2, LINE);
    gfx_text(T_H1, M, 182, "Movies", TEXT);
    float cy = VH - FOOT / 2 + 1;
    if (!nfilms) {
        if (!loc_known || (loading == 1 && !pc_text && now < born + 5))
            spinner(VW / 2, VH / 2);
        else if (!pc_text)
            message(A_THINKING, "I can't see any movies",
                    "Plug in a USB drive with movies or start the server on your PC. I'll keep looking.");
        else
            message(A_THINKING, "No movies yet",
                    "Put them on a USB drive or in the movies folder next to Come2Store on your PC.");
    }
    int first = sel - SHOW / 2;
    if (first > nfilms - SHOW) first = nfilms - SHOW;
    if (first < 0) first = 0;
    scroll += (first * ROW - scroll) * (1 - expf(-14 * (float)dt));
    gfx_clip(0, TOP - 16, VW, VH - FOOT - TOP + 16);
    for (int i = 0; i < nfilms; i++) {
        float y = TOP + i * ROW - scroll, w = VW - 2 * M;
        if (y < TOP - ROW || y > VH) continue;
        film_t* f = &films[i];
        bool on = i == sel, bad = f->why[0];
        gfx_rrect(M, y, w, ROW - 16, 14, on ? RAISED : with_alpha(RAISED, 0.45f));
        gfx_rrect_line(M, y, w, ROW - 16, 14, on ? 4 : 2, on ? LIME : LINE);
        char t[32], len[32], sub[180];
        clock_text(f->secs, len, sizeof len);
        gfx_text_fit(T_NAME, M + 34, y + 45, w - 260, f->title, bad ? DIM : TEXT);
        if (bad)
            gfx_text_fit(T_SUB, M + 34, y + 79, w - 260, f->why, ORANGE);
        else {
            clock_text(f->at, t, sizeof t);
            if (f->bytes >= 1ull << 30)
                snprintf(sub, sizeof sub, "%.1f GB", f->bytes / 1073741824.0);
            else
                snprintf(sub, sizeof sub, "%u MB", (unsigned)(f->bytes >> 20) + 1);
            lang_num(sub);
            if (f->path[0]) {
                char size[40];
                snprintf(size, sizeof size, "%s", sub);
                snprintf(sub, sizeof sub, "%s \xC2\xB7 %s", tr(f->usb ? "USB" : "PS4 drive"), size);
            }
            if (f->at > 5)
                snprintf(sub + strlen(sub), sizeof sub - strlen(sub), tr(" \xC2\xB7 watched to %s"), t);
            float sx = M + 34 + gfx_text(T_SUB, M + 34, y + 79, sub, DIM);
            if (f->seen && f->at <= 5) gfx_text(T_SUB, sx + 18, y + 79, "watched", LIME);
        }
        if (f->secs > 0) gfx_text_right(T_TIME, VW - M - 34, y + 60, len, bad ? DIM2 : TEXT);
        if (f->at > 5 && f->secs > 0)
            gfx_rrect(M + 34, y + ROW - 22, (w - 68) * fminf((float)(f->at / f->secs), 1), 5, 2.5f, LIME);
    }
    gfx_unclip();
    gfx_rect(0, VH - FOOT, VW, FOOT, BG);
    gfx_rect(0, VH - FOOT, VW, 2, LINE);
    float hx = M;
    if (nfilms) {
        hx = hint(hx, cy, BTN_CROSS, films[sel].at > 5 ? "Continue watching" : "Watch");
        if (films[sel].at > 5) hx = hint(hx, cy, BTN_SQUARE, "From the start");
        hx = hint(hx, cy, BTN_TRIANGLE, films[sel].seen ? "Mark unwatched" : "Mark watched");
        if (nfilms > SHOW) hx = hint(hx, cy, BTN_L1, "Jump");
    }
    hx = hint(hx, cy, BTN_OPTIONS, "Refresh");
    hint(hx, cy, BTN_CIRCLE, "Exit");
    gfx_text_right(T_SMALL, VW - M, cy + 8, "Come2Watch " WATCH_VERSION, DIM2);
}

/* subtitles: white with a black outline, above the bottom edge (higher while the bar is visible) */
static void draw_subs(float lift) {
    char t[900], *line[8];
    int n = 0;
    if (!video_subs(t, sizeof t)) return;
    for (char* c = t; c && *c && n < 8;) {
        line[n++] = c;
        if ((c = strchr(c, '\n'))) *c++ = 0;
    }
    static const float SIZE[] = {42, 52, 68};
    lang_raw = true;
    const tstyle T = {F_BOLD, SIZE[subs_size], 0.f, false};
    for (int i = 0; i < n; i++) {
        tstyle s = T;
        float w = gfx_text_w(s, line[i]), y = VH - 70 - lift - (n - 1 - i) * T.size * 1.27f;
        if (w > VW - 160) s.size *= (VW - 160) / w;
        for (int k = 0; k < 8; k++)
            gfx_text_center(s, VW / 2 + 3.2f * cosf(k * 0.7854f), y + 3.2f * sinf(k * 0.7854f), line[i],
                            RGBA(0x000000, 0.8f));
        gfx_text_center(s, VW / 2, y, line[i], TEXT);
    }
    lang_raw = false;
}

static double film_secs(const film_t* f) {
    double d = video_duration();
    return d > 0 ? d : f->secs;
}

static void draw_player(void) {
    film_t* f = &films[playing];
    vstate_t s = video_state();
    if (s == V_ERROR) {
        gfx_rect(0, 0, VW, VH, BG);
        message(A_THINKING, "Couldn't play the movie", video_error());
        if (pc_text)
            gfx_text_center(T_SUB, VW / 2, 740, "The log is on your PC, in the Come2Store panel.", DIM2);
        hint(M, VH - FOOT / 2 + 1, BTN_CIRCLE, "Back to the list");
        return;
    }
    if (s == V_OPENING) {
        spinner(VW / 2, VH / 2);
        gfx_text_center(T_LEAD, VW / 2, VH / 2 + 70, "Opening the movie", DIM);
    }
    float a = video_paused() || s == V_OPENING ? 1 : (float)fmin(1, fmax(0, (osd_until - now) * 3));
    draw_subs(a > 0 && s == V_PLAYING ? 190 * a : 0);
    if (now < note_until) {
        float w = gfx_text_w(T_LEAD, note) + 60;
        gfx_rrect(VW / 2 - w / 2, 140, w, 68, 34, RGBA(0x0d0d10, 0.85f));
        gfx_text_center(T_LEAD, VW / 2, 183, note, TEXT);
    }
    if (a <= 0) return;
    double len = film_secs(f);
    gfx_set_alpha(a);
    gfx_rect_vgrad(0, 0, VW, 190, RGBA(0x000000, 0.75f), RGBA(0x000000, 0));
    gfx_rect_vgrad(0, VH - 300, VW, 300, RGBA(0x000000, 0), RGBA(0x000000, 0.88f));
    gfx_text_fit(T_H2, M, 96, VW - 2 * M, f->title, TEXT);
    double t = seek_to >= 0 ? seek_to : video_time();
    char l[32], r[32];
    clock_text(t, l, sizeof l);
    clock_text(len, r, sizeof r);
    float y = VH - 150, w = VW - 2 * M, p = len > 0 ? (float)fmin(1, t / len) : 0;
    gfx_text(T_TIME, M, y - 26, l, TEXT);
    if (len > 0) gfx_text_right(T_TIME, VW - M, y - 26, r, DIM);
    gfx_rrect(M, y, w, 10, 5, RGBA(0xffffff, 0.22f));
    if (p > 0.003f) gfx_rrect(M, y, w * p, 10, 5, LIME);
    gfx_circle(M + w * p, y + 5, 13, LIME);
    if (video_paused()) {
        gfx_rrect(VW / 2 - 40, VH / 2 - 52, 26, 104, 6, TEXT);
        gfx_rrect(VW / 2 + 14, VH / 2 - 52, 26, 104, 6, TEXT);
    }
    float cy = VH - 74, hx = hint(M, cy, BTN_CROSS, video_paused() ? "Resume" : "Pause");
    hx = hint(hx, cy, BTN_LEFT, "10 seconds");
    hx = hint(hx, cy, BTN_L1, "5 minutes");
    hx = hint(hx, cy, BTN_SQUARE, "Audio");
    hx = hint(hx, cy, BTN_TRIANGLE, "Subtitles");
    hx = hint(hx, cy, BTN_R3, "Picture");
    if (episode_by(playing, 1) >= 0) hx = hint(hx, cy, BTN_OPTIONS, "Next episode");
    hint(hx, cy, BTN_CIRCLE, "Stop");
    gfx_set_alpha(1);
}

/* end of an episode: countdown to the next one */
static void draw_next(void) {
    const film_t* f = &films[next_up];
    char t[60];
    gfx_rect(0, 0, VW, VH, BG);
    if (next_at > 0)
        snprintf(t, sizeof t, tr("Next episode in %d"), (int)ceil(next_at - now));
    else
        snprintf(t, sizeof t, "Still watching?");
    gfx_text_center(T_LEAD, VW / 2, 420, t, DIM);
    float w = gfx_text_w(T_H1, f->title);
    tstyle s = T_H1;
    if (w > VW - 2 * M) s.size *= (VW - 2 * M) / w;
    gfx_text_center(s, VW / 2, 510, f->title, TEXT);
    if (next_at > 0) {
        float p = 1 - (float)((next_at - now) / NEXT_WAIT);
        gfx_rrect(VW / 2 - 260, 566, 520, 8, 4, LINE2);
        if (p > 0.01f) gfx_rrect(VW / 2 - 260, 566, 520 * fminf(p, 1), 8, 4, LIME);
    }
    float x = hint(M, VH - FOOT / 2 + 1, BTN_CROSS, next_at > 0 ? "Play now" : "Keep watching");
    hint(x, VH - FOOT / 2 + 1, BTN_CIRCLE, "Back to the list");
}

/* ------------------------------------------------------------------ controls */

static void play(double from) {
    char url[600], subs[600];
    film_t* f = &films[sel];
    if (f->why[0]) return;
    next_up = -1;
    snprintf(last_id, sizeof last_id, "%s", f->id);
    playing = sel;
    seek_to = -1;
    away_paused = false;
    log_due = true;
    osd_until = now + 5;
    note_until = 0;
    next_save = now + 20;
    if (f->path[0]) {
        snprintf(url, sizeof url, "%s", f->path);
        snprintf(subs, sizeof subs, "%s", f->path);
    } else {
        snprintf(url, sizeof url, "%s/film/%s", settings.cdn, f->id);
        snprintf(subs, sizeof subs, "%s/subs/%s", settings.cdn, f->id);
    }
    video_subs_shift(subs_shift);
    video_open(url, subs, f->bytes, from);
}

/* the subtitle shift stays for the next episode; another movie starts from zero (input and remote) */
static void play_episode(int i) {
    sel = i;
    play(films[i].at);
}

static void stop(void) {
    film_t* f = &films[playing];
    if (video_state() == V_PLAYING) f->at = video_time();
    double len = film_secs(f);
    if (len > 0) f->secs = len;
    if (video_state() == V_ENDED || (len > 0 && f->at > len * 0.96)) {
        f->at = 0;
        f->seen = true;
    } else if (f->at > 5)
        f->seen = false;
    video_close();
    save_progress();
    playing = -1;
    post_logs(false);
}

static void say_note(double secs, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(note, sizeof note, tr(fmt), ap);
    va_end(ap);
    note_until = now + secs;
}

static void seconds_text(double s, char* o, size_t n) { /* 0.5 -> "0,5" */
    snprintf(o, n, "%.1f", fabs(s));
    lang_num(o);
}

static void shift_subs(double by) {
    char t[24];
    subs_shift += by;
    if (fabs(subs_shift) < 0.05) subs_shift = 0;
    if (fabs(subs_shift) > 60) subs_shift = subs_shift > 0 ? 60 : -60;
    video_subs_shift(subs_shift);
    seconds_text(subs_shift, t, sizeof t);
    if (subs_shift == 0)
        say_note(2, "Subtitles: no shift");
    else
        say_note(2, "Subtitles %s by %s s", tr(subs_shift > 0 ? "later" : "earlier"), t);
}

/* switching to another episode while watching */
static void go_episode(int step) {
    int n = episode_by(playing, step);
    if (n < 0) {
        say_note(2, step > 0 ? "This is the last episode" : "This is the first episode");
        return;
    }
    stop();
    play_episode(n);
}

static void player_input(uint32_t pressed, uint32_t fire) {
    film_t* f = &films[playing];
    vstate_t s = video_state();
    if (pressed) {
        osd_until = now + 4;
        alone = 0;
    }
    if (pressed & BTN_CIRCLE) {
        stop();
        return;
    }
    if ((pressed & BTN_OPTIONS) && (episode_by(playing, 1) >= 0)) {
        go_episode(1);
        return;
    }
    if (s != V_PLAYING) return;
    if (pressed & BTN_CROSS) video_pause(!video_paused());
    if (pressed & (BTN_SQUARE | BTN_TRIANGLE)) {
        if (pressed & BTN_SQUARE)
            video_next_audio(note, sizeof note);
        else
            video_next_subs(note, sizeof note);
        note_until = now + 3;
    }
    if (pressed & BTN_R3) {
        fill = !fill;
        video_fill(fill);
        save_prefs();
        say_note(2, fill ? "Full screen, edges cut off" : "Whole picture");
    }
    if (pressed & (BTN_UP | BTN_DOWN)) shift_subs(pressed & BTN_UP ? 0.5 : -0.5);
    double by = fire & BTN_LEFT    ? -10
                : fire & BTN_RIGHT ? 10
                : pressed & BTN_L1 ? -300
                : pressed & BTN_R1 ? 300
                                   : 0;
    if (by != 0) { /* several presses in a row are one jump */
        if (seek_to < 0) seek_to = video_time();
        seek_to += by;
        if (seek_to < 0) seek_to = 0;
        double len = film_secs(f);
        if (len > 0 && seek_to > len - 5) seek_to = fmax(0, len - 5);
        seek_at = now + 0.45;
        osd_until = now + 4;
    }
}

/* ------------------------------------------------------------------ remote on the phone (commands:
 * docs/1-how-it-works.md) */

static void seek_by(double by, double to) {
    double len = film_secs(&films[playing]), at = by != 0 ? (seek_to >= 0 ? seek_to : video_time()) + by : to;
    if (len > 0 && at > len - 5) at = len - 5;
    seek_to = at < 0 ? 0 : at;
    seek_at = now + 0.15;
    osd_until = now + 4;
}

static void remote_command(const char* c) {
    bool on = playing >= 0 && video_state() == V_PLAYING;
    alone = 0;
    if (next_up >= 0 && playing < 0) { /* the screen between episodes */
        if (!strcmp(c, "next") || !strcmp(c, "pause")) {
            play_episode(next_up);
            return;
        }
        if (!strcmp(c, "stop")) {
            next_up = -1;
            return;
        }
    }
    if (!strncmp(c, "play ", 5))
        snprintf(want_film, sizeof want_film, "%s", c + 5);
    else if (!strncmp(c, "volume ", 7)) {
        volume = atoi(c + 7);
        if (volume > 200) volume = 200;
        video_volume(volume);
        save_prefs();
        say_note(1.5, "Volume %d%%", volume);
    } else if (!strncmp(c, "delay ", 6)) { /* milliseconds */
        sync_by = fmax(-300, fmin(1000, atof(c + 6))) / 1000;
        video_sync(sync_by);
        save_prefs();
        say_note(2, "Headphone delay: %.0f ms", sync_by * 1000);
    } else if (!strcmp(c, "size")) {
        subs_size = (subs_size + 1) % 3;
        save_prefs();
        say_note(2, "Subtitles: %s", tr(subs_size == 0 ? "small" : subs_size == 1 ? "normal" : "large"));
    } else if (!strncmp(c, "open ", 5)) {
        if (playing >= 0) stop();
        int r = plat_launch(c + 5);
        if (r) log_warn("[control] not playing %s: 0x%08X", c + 5, (unsigned)r);
    } else if (!strcmp(c, "stop") && playing >= 0)
        stop();
    else if (playing >= 0 && !strcmp(c, "next"))
        go_episode(1);
    else if (playing >= 0 && !strcmp(c, "previous"))
        go_episode(-1);
    else if (!on)
        return;
    else if (!strncmp(c, "shift ", 6))
        shift_subs(atof(c + 6) / 10); /* tenths of a second */
    else if (!strcmp(c, "pause")) {
        video_pause(!video_paused());
        osd_until = now + 3;
    } else if (!strncmp(c, "seek ", 5))
        seek_by(atof(c + 5), 0);
    else if (!strncmp(c, "goto ", 5))
        seek_by(0, atof(c + 5));
    else if (!strcmp(c, "audio") || !strcmp(c, "subs")) {
        if (*c == 'd')
            video_next_audio(note, sizeof note);
        else
            video_next_subs(note, sizeof note);
        note_until = now + 3;
    }
}

static void remote(void) {
    char c[64], s[1400];
    while (control_next(c, sizeof c)) remote_command(c);
    if (want_film[0] && nfilms && loading != 1) {
        for (int i = 0; i < nfilms; i++)
            if (!strcmp(films[i].id, want_film)) {
                if (playing >= 0) stop();
                if (sel != i) subs_shift = 0;
                sel = i;
                play(films[i].at);
                break;
            }
        want_film[0] = 0;
    }
    static double next;
    if (now < next) return;
    next = now + 0.05;
    int up = playing >= 0 ? episode_by(playing, 1) : next_up;
    int k = snprintf(s, sizeof s, "volume\t%d\ndelay\t%.0f\nshift\t%.0f\n", volume, sync_by * 1000,
                     subs_shift * 10);
    if (up >= 0) k += snprintf(s + k, sizeof s - (size_t)k, "following\t%s\n", films[up].title);
    if (playing < 0 && next_up >= 0)
        snprintf(s + k, sizeof s - (size_t)k, "countdown\t%.0f\n", next_at > 0 ? fmax(0, next_at - now) : -1);
    else if (playing >= 0) {
        const film_t* f = &films[playing];
        vstate_t v = video_state();
        snprintf(s + k, sizeof s - (size_t)k,
                 "film\t%s\ntitle\t%s\ntime\t%.0f\nlength\t%.0f\npause\t%d\nstate\t%s\n%s%s%s", f->id,
                 f->title, seek_to >= 0 ? seek_to : video_time(), film_secs(f), video_paused(),
                 v == V_OPENING ? "opening"
                 : v == V_ERROR ? "error"
                                : "playing",
                 v == V_ERROR || now < note_until ? "caption\t" : "",
                 v == V_ERROR       ? video_error()
                 : now < note_until ? note
                                    : "",
                 v == V_ERROR || now < note_until ? "\n" : "");
    }
    control_state(s);
}

static void input(const pad_state_t* pad) {
    static uint32_t prev;
    static double next_at[4];
    uint32_t h = pad->held;
    if (pad->lx < -0.55f) h |= BTN_LEFT;
    if (pad->lx > 0.55f) h |= BTN_RIGHT;
    if (pad->ly < -0.55f) h |= BTN_UP;
    if (pad->ly > 0.55f) h |= BTN_DOWN;
    uint32_t pressed = h & ~prev, fire = pressed;
    for (int b = 0; b < 4; b++) {
        if (pressed & (1u << b))
            next_at[b] = now + 0.36;
        else if ((h & (1u << b)) && now >= next_at[b]) {
            fire |= 1u << b;
            next_at[b] = now + 0.1;
        }
    }
    prev = h;
    if (playing >= 0) {
        player_input(pressed, fire);
        return;
    }
    if (next_up >= 0) {
        if (pressed & BTN_CROSS) {
            alone = 0;
            play_episode(next_up);
        } else if (pressed & BTN_CIRCLE)
            next_up = -1;
        return;
    }
    if (pressed & BTN_CIRCLE) plat_quit();
    if (pressed) touched = true;
    if (pressed & BTN_OPTIONS) {
        loc_again = true;
        load_list();
    }
    if (!nfilms) return;
    if ((fire & BTN_DOWN) && sel < nfilms - 1) sel++;
    if ((fire & BTN_UP) && sel > 0) sel--;
    if (pressed & (BTN_L1 | BTN_R1)) { /* to the neighbouring series or movie */
        int step = pressed & BTN_R1 ? 1 : -1, i = sel + step;
        while (i >= 0 && i < nfilms && films[sel].series[0] && !strcmp(films[i].series, films[sel].series))
            i += step;
        /* to the first episode */
        while (step < 0 && i > 0 && films[i].series[0] && !strcmp(films[i - 1].series, films[i].series)) i--;
        sel = i < 0 ? 0 : i >= nfilms ? nfilms - 1 : i;
    }
    if (pressed & BTN_TRIANGLE) {
        films[sel].seen = !films[sel].seen;
        films[sel].at = 0;
        save_progress();
    }
    if (pressed & (BTN_CROSS | BTN_SQUARE)) {
        subs_shift = 0;
        alone = 0;
    }
    if (pressed & BTN_CROSS)
        play(films[sel].at);
    else if (pressed & BTN_SQUARE)
        play(0);
}

void app_init(void) {
    BG = RGB(0x0d0d10);
    RAISED = RGB(0x15151a);
    LINE = RGB(0x23232b);
    LINE2 = RGB(0x4a4a58);
    TEXT = RGB(0xf4f4f1);
    DIM = RGB(0xa1a1ac);
    DIM2 = RGB(0x8a8a96);
    LIME = RGB(0xa2ff3c);
    ORANGE = RGB(0xffa51f);
    find_server();
    load_prefs();
    control_start("watch");
    post_logs(true);
    load_list();
    pthread_t th;
    if (thread_start(&th, drive_job, NULL) == 0)
        pthread_detach(th);
    else
        loc_known = true;
}

void app_frame(const pad_state_t* pad, double t, double d) {
    static double retry;
    now = t;
    dt = d > 0.1 ? 0.1 : d;
    spin += dt;
    if (!born) born = now;
    if (playing < 0 && next_up < 0 && (loading == 2 || loc_ready)) {
        if (loading == 2) {
            free(pc_text);
            pc_text = loaded_text;
            loaded_text = NULL;
            loading = 0;
        }
        if (loc_ready) {
            free(loc);
            loc = new_loc;
            nloc = new_nloc;
            new_loc = NULL;
            loc_known = true;
            loc_ready = false;
        }
        parse_list();
    }
    /* there is something to watch: look for the computer less often */
    if (loading == 3 && !pc_text && now > retry) {
        retry = now + (nfilms ? 60 : 5);
        load_list();
    }
    input(pad);
    remote();
    if (playing < 0 && next_up >= 0) {
        /* the countdown stops while in the PS4 menu */
        if (plat_away() && next_at > 0) next_at += dt;
        if (next_at > 0) plat_keep_awake();
        if (next_at > 0 && now >= next_at) {
            alone++;
            play_episode(next_up);
        } else {
            draw_next();
            return;
        }
    }
    if (playing < 0) {
        draw_list();
        return;
    }
    /* leaving to the PS4 menu pauses the movie */
    bool away = plat_away();
    if (away && !video_paused() && video_state() == V_PLAYING) {
        video_pause(true);
        away_paused = true;
    }
    if (!away && away_paused) {
        away_paused = false;
        osd_until = now + 4;
    }
    if (seek_to >= 0 && now > seek_at) {
        video_seek(seek_to);
        seek_to = -1;
    }
    video_update(now);
    /* a movie is longer than the time to sleep */
    if (video_state() == V_PLAYING && !video_paused()) plat_keep_awake();
    vstate_t s = video_state();
    if (s == V_ENDED) {
        int n = episode_by(playing, 1);
        stop();
        if (n >= 0) {
            sel = next_up = n;
            next_at = alone >= ALONE ? 0 : now + NEXT_WAIT;
        } else
            draw_list();
        return;
    }
    /* the log gets through even if something hangs right after */
    if (log_due && (s == V_PLAYING || s == V_ERROR)) {
        log_due = false;
        post_logs(false);
    }
    if (s == V_PLAYING && now > next_save) {
        next_save = now + 20;
        films[playing].at = video_time();
        save_progress();
    }
    gfx_flush();
    gfx_rect(0, 0, VW, VH, RGB(0x000000));
    video_draw();
    draw_player();
}

void app_shutdown(void) {
    if (playing >= 0) stop();
}
