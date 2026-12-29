/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include "usb.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "log.h"
#include "plat.h"

#define MAX_FILMS 1000
#define MAX_LOOKS 20000 /* look at this many entries at most, so a huge disk is not searched forever */
#define DEEP 6

typedef struct {
    local_t* f;
    int n, cap, looks;
    bool usb;
} scan_t;

unsigned local_drives(void) {
    unsigned mask = 0;
    for (int i = 0; i < 8; i++) {
        char p[300];
        DIR* d = plat_usb_dir(i, p, sizeof p) ? opendir(p) : NULL;
        if (!d) continue;
        for (struct dirent* e; (e = readdir(d));) /* an empty slot is an empty folder */
            if (e->d_name[0] != '.') {
                mask |= 1u << i;
                break;
            }
        closedir(d);
    }
    return mask;
}

static bool is_film(const char* name) {
    static const char* const EXT[] = {".mp4", ".m4v",  ".mov", ".mkv",  ".avi", ".webm",
                                      ".ts",  ".m2ts", ".mpg", ".mpeg", ".flv", ".wmv"};
    const char* e = strrchr(name, '.');
    for (size_t i = 0; e && i < sizeof EXT / sizeof *EXT; i++)
        if (!strcasecmp(e, EXT[i])) return true;
    return false;
}

/* ------------------------------------------------------------------ title, series, episode */

static void strip(char* s) {
    size_t n = strlen(s), k = strspn(s, " -._[(");
    memmove(s, s + k, n - k + 1);
    for (n = strlen(s); n && strchr(" -._[(", s[n - 1]);) s[--n] = 0;
}

/* "My.Movie.2020" -> "My Movie 2020" */
static void nice_title(const char* name, char* o, size_t n) {
    size_t k = 0, len = (size_t)(strrchr(name, '.') - name);
    bool dots = !memchr(name, ' ', len);
    for (size_t i = 0; i < len && k + 1 < n; i++) {
        char c = name[i] == '_' || name[i] == '\t' || (dots && name[i] == '.') ? ' ' : name[i];
        if (c != ' ' || (k && o[k - 1] != ' ')) o[k++] = c;
    }
    /* a space or a cut UTF-8 character */
    while (k && (o[k - 1] == ' ' || ((unsigned char)o[k - 1] >= 0xC0))) k--;
    o[k] = 0;
}

/* 1 to max digits not followed by another digit; -1: none */
static int digits(const char** p, int min, int max) {
    int n = 0, v = 0;
    for (; isdigit((unsigned char)(*p)[n]); n++) v = v * 10 + (*p)[n] - '0';
    if (n < min || n > max) return -1;
    *p += n;
    return v;
}

static const char* skip(const char* p, const char* set) { return p + strspn(p, set); }

/* S01E02, 1x02, odc. 2 or "05 Title" in a series folder. A "Season 2" folder only tells the season. */
static bool episode(local_t* f, const char* folder, int season) {
    /* also the Polish words, because that is how people name files */
    static const char* const WORD[] = {"episode", "ep", "odcinek", "odc"};
    const char* t = f->title;
    for (int kind = 0; kind < 3; kind++)
        for (const char* at = t; *at; at++) {
            char before = at > t ? at[-1] : ' ';
            const char* p = at;
            int s = season, e = -1;
            if (kind == 0) {
                if (isalnum((unsigned char)before) || tolower((unsigned char)*p) != 's') continue;
                p++;
                if ((s = digits(&p, 1, 2)) < 0) continue;
                p = skip(p, " ._-");
                if (!*p || !strchr("eEoO", *p)) continue;
                p++;
                e = digits(&p, 1, 3);
            } else if (kind == 1) {
                if (isdigit((unsigned char)before) || (s = digits(&p, 1, 2)) < 0 || *p != 'x') continue;
                p++;
                e = digits(&p, 2, 3);
            } else {
                if (isalnum((unsigned char)before)) continue;
                for (int w = 0; w < 4 && e < 0; w++)
                    if (!strncasecmp(at, WORD[w], strlen(WORD[w]))) {
                        p = skip(at + strlen(WORD[w]), " ._");
                        e = digits(&p, 1, 3);
                    }
            }
            if (e < 0) continue;
            snprintf(f->series, sizeof f->series, "%.*s", (int)(at - t), t);
            strip(f->series);
            if (!f->series[0]) snprintf(f->series, sizeof f->series, "%s", folder);
            f->season = s;
            f->number = e;
            return f->series[0] != 0;
        }
    const char* p = t;
    int e = digits(&p, 1, 3);
    if (e < 0 || !folder[0] || (*p && !strchr(" ._-", *p))) return false;
    snprintf(f->series, sizeof f->series, "%s", folder);
    f->season = season;
    f->number = e;
    return true;
}

static int season_folder(const char* name) {
    static const char* const WORD[] = {"season", "sezon", "s"};
    for (int i = 0; i < 3; i++) {
        size_t n = strlen(WORD[i]);
        if (strncasecmp(name, WORD[i], n)) continue;
        const char* p = skip(name + n, " ._-");
        int v = digits(&p, 1, 2);
        if (v >= 0 && !*p) return v;
    }
    return -1;
}

/* an ordinary folder for movies, not the name of a series */
static bool plain_folder(const char* name) {
    static const char* const NAME[] = {"movies", "movie", "film",   "films",   "filmy", "video",
                                       "videos", "wideo", "series", "seriale", "tv"};
    for (size_t i = 0; i < sizeof NAME / sizeof *NAME; i++)
        if (!strcasecmp(name, NAME[i])) return true;
    return false;
}

/* ------------------------------------------------------------------ searching */

static void walk(scan_t* s, const char* dir, size_t root, const char* folder, int season, int deep) {
    DIR* d = opendir(dir);
    for (struct dirent* e; d && (e = readdir(d)) && s->n < MAX_FILMS && s->looks < MAX_LOOKS;) {
        char p[600];
        struct stat st;
        const char* name = e->d_name;
        s->looks++;
        if (name[0] == '.' || name[0] == '$' || !strcasecmp(name, "System Volume Information")) continue;
        if (snprintf(p, sizeof p, "%s/%s", dir, name) >= (int)sizeof p) continue;
        bool film = is_film(name);
        if ((!film && strchr(name, '.') && e->d_type == DT_REG) || stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) {
            int sn = season_folder(name);
            if (deep < DEEP)
                walk(s, p, root,
                     sn >= 0              ? folder
                     : plain_folder(name) ? ""
                                          : name,
                     sn >= 0 ? sn : season, deep + 1);
            continue;
        }
        if (!film || st.st_size < 1) continue;
        if (s->n == s->cap) {
            local_t* more = realloc(s->f, (size_t)(s->cap = s->cap ? s->cap * 2 : 64) * sizeof *more);
            if (!more) break;
            s->f = more;
        }
        local_t* f = &s->f[s->n];
        memset(f, 0, sizeof *f);
        snprintf(f->path, sizeof f->path, "%s", p);
        nice_title(name, f->title, sizeof f->title);
        f->bytes = (uint64_t)st.st_size;
        f->usb = s->usb;
        /* a number made of the name and size, without the slot: a drive moved to another slot remembers where
         * you stopped */
        uint64_t h = 14695981039346656037ull ^ f->bytes;
        for (const char* c = p + root; *c; c++) h = (h ^ (uint8_t)*c) * 1099511628211ull;
        snprintf(f->id, sizeof f->id, "u%016llx", (unsigned long long)h);
        if (!episode(f, folder, season)) f->series[0] = 0;
        s->n++;
    }
    if (d) closedir(d);
}

static int by_name(const void* a, const void* b) {
    const local_t *x = a, *y = b;
    int c = strcasecmp(x->series[0] ? x->series : x->title, y->series[0] ? y->series : y->title);
    if (!c) c = (x->series[0] != 0) - (y->series[0] != 0);
    if (!c) c = x->season - y->season;
    if (!c) c = x->number - y->number;
    return c ? c : strcasecmp(x->title, y->title);
}

int local_scan(local_t** out) {
    scan_t s = {0};
    double t0 = plat_now();
    for (int i = 0; i < 9; i++) { /* the USB drives 0 to 7, then the PS4 disk */
        char p[600];
        s.usb = i < 8;
        if (s.usb && !plat_usb_dir(i, p, sizeof p)) continue;
        if (!s.usb) snprintf(p, sizeof p, "%s/movies", plat_apps_data_dir());
        walk(&s, p, strlen(p), "", 1, 0);
    }
    if (s.n) qsort(s.f, (size_t)s.n, sizeof *s.f, by_name);
    for (int a = 0, b; a < s.n; a = b) { /* one episode is not a series yet */
        bool seasons = false, many = false;
        for (b = a + 1; b < s.n && s.f[a].series[0] && !strcasecmp(s.f[a].series, s.f[b].series); b++)
            many |= s.f[b].season != s.f[a].season || s.f[b].number != s.f[a].number;
        for (int i = a; i < b; i++) seasons |= s.f[i].season != 1;
        for (int i = a; i < b; i++) {
            local_t* f = &s.f[i];
            if (!many)
                f->series[0] = 0;
            else if (seasons)
                snprintf(f->part, sizeof f->part, "season %d, episode %d", f->season, f->number);
            else
                snprintf(f->part, sizeof f->part, "episode %d", f->number);
        }
    }
    log_info("[usb] movies: %d, entries: %d, %.1f s", s.n, s.looks, plat_now() - t0);
    *out = s.f;
    return s.n;
}

/* ------------------------------------------------------------------ subtitles next to the movie */

static size_t put(char* o, unsigned c) {
    if (c < 0x80) {
        o[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        o[0] = (char)(0xC0 | c >> 6);
        o[1] = (char)(0x80 | (c & 63));
        return 2;
    }
    if (c < 0x10000) {
        o[0] = (char)(0xE0 | c >> 12);
        o[1] = (char)(0x80 | (c >> 6 & 63));
        o[2] = (char)(0x80 | (c & 63));
        return 3;
    }
    o[0] = (char)(0xF0 | c >> 18);
    o[1] = (char)(0x80 | (c >> 12 & 63));
    o[2] = (char)(0x80 | (c >> 6 & 63));
    o[3] = (char)(0x80 | (c & 63));
    return 4;
}

static bool is_utf8(const uint8_t* s) {
    while (*s) {
        int n = *s < 0x80             ? 0
                : (*s & 0xE0) == 0xC0 ? 1
                : (*s & 0xF0) == 0xE0 ? 2
                : (*s & 0xF8) == 0xF0 ? 3
                                      : -1;
        if (n < 0) return false;
        for (s++; n > 0; n--, s++)
            if ((*s & 0xC0) != 0x80) return false;
    }
    return true;
}

/* text from a file in UTF-16, UTF-8 or old Windows-1250 -> UTF-8 */
static char* to_utf8(uint8_t* b, size_t n) {
    static const uint16_t CP1250[128] = {
        0x20AC, 0xFFFD, 0x201A, 0xFFFD, 0x201E, 0x2026, 0x2020, 0x2021, 0xFFFD, 0x2030, 0x0160, 0x2039,
        0x015A, 0x0164, 0x017D, 0x0179, 0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0xFFFD, 0x2122, 0x0161, 0x203A, 0x015B, 0x0165, 0x017E, 0x017A, 0x00A0, 0x02C7, 0x02D8, 0x0141,
        0x00A4, 0x0104, 0x00A6, 0x00A7, 0x00A8, 0x00A9, 0x015E, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x017B,
        0x00B0, 0x00B1, 0x02DB, 0x0142, 0x00B4, 0x00B5, 0x00B6, 0x00B7, 0x00B8, 0x0105, 0x015F, 0x00BB,
        0x013D, 0x02DD, 0x013E, 0x017C, 0x0154, 0x00C1, 0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7,
        0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E, 0x0110, 0x0143, 0x0147, 0x00D3,
        0x00D4, 0x0150, 0x00D6, 0x00D7, 0x0158, 0x016E, 0x00DA, 0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF,
        0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7, 0x010D, 0x00E9, 0x0119, 0x00EB,
        0x011B, 0x00ED, 0x00EE, 0x010F, 0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4, 0x0151, 0x00F6, 0x00F7,
        0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9};
    char* o = malloc(n * 3 + 4);
    size_t k = 0;
    if (!o) return NULL;
    if (n >= 2 && ((b[0] == 0xFF && b[1] == 0xFE) || (b[0] == 0xFE && b[1] == 0xFF))) {
        int lo = b[0] == 0xFF ? 0 : 1;
        for (size_t i = 2; i + 1 < n; i += 2) {
            unsigned c = b[i + lo] | (unsigned)b[i + 1 - lo] << 8;
            if (c >= 0xD800 && c < 0xDC00 && i + 3 < n) {
                unsigned d = b[i + 2 + lo] | (unsigned)b[i + 3 - lo] << 8;
                c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
                i += 2;
            }
            if (c) k += put(o + k, c);
        }
    } else {
        size_t from = n >= 3 && !memcmp(b, "\xEF\xBB\xBF", 3) ? 3 : 0;
        bool ready = is_utf8(b + from);
        for (size_t i = from; i < n; i++)
            if (b[i]) k += ready || b[i] < 0x80 ? (o[k] = (char)b[i], 1) : put(o + k, CP1250[b[i] - 0x80]);
    }
    o[k] = 0;
    return o;
}

char* local_subs(const char* film) {
    static const char* const EXT[] = {".srt", ".pl.srt", ".pol.srt", ".en.srt", ".eng.srt", ".txt", ".sub"};
    const char* dot = strrchr(film, '.');
    for (size_t i = 0; dot && i < sizeof EXT / sizeof *EXT; i++) {
        char p[640];
        snprintf(p, sizeof p, "%.*s%s", (int)(dot - film), film, EXT[i]);
        FILE* f = fopen(p, "rb");
        if (!f) continue;
        size_t cap = 4u << 20;
        uint8_t* b = malloc(cap + 1);
        size_t n = b ? fread(b, 1, cap, f) : 0;
        fclose(f);
        char* t = NULL;
        int x, y;
        if (n && n < cap) {
            b[n] = 0;
            t = to_utf8(b, n);
        }
        free(b);
        if (t && (strstr(t, "-->") || sscanf(t, " {%d}{%d}", &x, &y) == 2)) return t;
        free(t);
    }
    return NULL;
}
