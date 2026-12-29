/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include "solo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "catalog.h"
#include "lang.h"
#include "applist.h"
#include "log.h"
#include "net.h"
#include "plat.h"

#ifndef GITHUB_WEB
#define GITHUB_WEB "https://github.com"
#define GITHUB_API "https://api.github.com"
#endif

/* in the preview on a computer your own server can stand in for GitHub */
static const char* site(bool api) {
#ifndef __ORBIS__
    const char* e = getenv("STORE_GITHUB");
    if (e) return e;
#endif
    return api ? GITHUB_API : GITHUB_WEB;
}

/* ---------------------------------------------------------------- list */

/* "9.60" -> 960 */
static int fw_of(const char* t) {
    int a = 0, b = 0;
    return sscanf(t, "%d.%d", &a, &b) == 2 ? a * 100 + b : 0;
}

/* the highest firmware on the list that is not newer than ours (0: none); exact: whether exactly ours is
 * there */
static int newest(const char* list, int mine, bool* exact) {
    int best = 0;
    *exact = false;
    for (const char* p = list; *p; p += strcspn(p, ","), p += strspn(p, ", ")) {
        int f = fw_of(p);
        if (f == mine) *exact = true;
        if (f <= mine && f > best) best = f;
    }
    return best;
}

/* The same as Start.mark in server/parts/start.py: we only say what someone has checked */
static void judge(start_app_t* a, const char* yes, const char* maybe, const char* no) {
    int mine = plat_firmware();
    bool here, author;
    int on = newest(yes, mine, &here), by = newest(a->author, mine, &author);
    if (here)
        snprintf(a->mark, sizeof a->mark, "yes");
    else if (newest(maybe, mine, &here), here)
        snprintf(a->mark, sizeof a->mark, "likely");
    else if (newest(no, mine, &here), here)
        snprintf(a->mark, sizeof a->mark, "no");
    else if (a->author[0] == '*' || author)
        snprintf(a->mark, sizeof a->mark, "author");
    else if (on || by) {
        int best = on > by ? on : by;
        snprintf(a->mark, sizeof a->mark, "since");
        snprintf(a->author, sizeof a->author, "%d.%02d", best / 100, best % 100);
    } else
        snprintf(a->mark, sizeof a->mark, "%s", a->author[0] ? "other" : "none");
}

static char* copy_list(void) { return strdup(lang_en() ? APPLIST_EN : APPLIST_PL); }

/* field number k of the line; "-" means empty */
static int split(char* line, char** f, int max) {
    int n = 0;
    for (char* p = line; p && n < max;) {
        f[n] = strsep(&p, "\t");
        if (!strcmp(f[n], "-")) f[n] = (char*)"";
        n++;
    }
    return n;
}

enum {
    F_KEY = 1,
    F_TID,
    F_GOALS,
    F_MARK,
    F_AUTHOR,
    F_STATE,
    F_PART,
    F_NAME,
    F_DESC,
    F_NOTE,
    F_ERROR,
    F_REPO,
    F_KIND,
    F_YES,
    F_MAYBE,
    F_NO,
    F_COUNT
};

void solo_view(start_view_t* v) {
    char *t = copy_list(), *at = t, *f[F_COUNT];
    memset(v, 0, sizeof *v);
    if (!t) return;
    v->ready = true;
    snprintf(v->fw, sizeof v->fw, "%d.%02d", plat_firmware() / 100, plat_firmware() % 100);
    for (char* line; (line = strsep(&at, "\n"));) {
        int n = split(line, f, F_COUNT);
        if (*f[0] == 'C' && n >= 4 && v->ngoals < START_GOALS) {
            start_goal_t* g = &v->goal[v->ngoals++];
            snprintf(g->key, sizeof g->key, "%s", f[1]);
            snprintf(g->name, sizeof g->name, "%s", f[2]);
            snprintf(g->desc, sizeof g->desc, "%s", f[3]);
        } else if (*f[0] == 'A' && n == F_COUNT && v->napps < START_APPS) {
            start_app_t* a = &v->app[v->napps++];
            snprintf(a->key, sizeof a->key, "%s", f[F_KEY]);
            snprintf(a->tid, sizeof a->tid, "%s", f[F_TID]);
            snprintf(a->goals, sizeof a->goals, "%s", f[F_GOALS]);
            snprintf(a->author, sizeof a->author, "%s", f[F_AUTHOR]);
            snprintf(a->state, sizeof a->state, "%s", f[F_STATE]);
            snprintf(a->name, sizeof a->name, "%s", f[F_NAME]);
            snprintf(a->desc, sizeof a->desc, "%s", f[F_DESC]);
            snprintf(a->note, sizeof a->note, "%s", f[F_NOTE]);
            judge(a, f[F_YES], f[F_MAYBE], f[F_NO]);
        }
    }
    free(t);
}

const char* solo_folders(void) {
    static char out[2048];
    size_t n = 0;
    for (const char* p = APPLIST_EN; *p; p += strcspn(p, "\n"), p += *p == '\n')
        if (p[0] == 'F' && n + 200 < sizeof out)
            n += (size_t)snprintf(out + n, sizeof out - n, "%.*s\n", (int)strcspn(p + 2, "\n"), p + 2);
    return out;
}

int solo_catalog(void) {
    char *t = copy_list(), *at = t, *f[F_COUNT], url[200];
    if (!t) return catalog.count;
    for (char* line; (line = strsep(&at, "\n"));) {
        if (line[0] != 'A' || split(line, f, F_COUNT) != F_COUNT) continue;
        snprintf(url, sizeof url, SOLO_URL "%s", f[F_REPO]);
        catalog_put(f[F_TID], f[F_NAME], f[F_REPO], f[F_DESC], f[F_NOTE], f[F_KIND], url);
    }
    free(t);
    return catalog.count;
}

/* ---------------------------------------------------------------- GitHub */

/* the value of "key":"..." right after p (no special characters: addresses and numbers have none) */
static bool json_text(const char* p, const char* key, char* out, size_t n) {
    char k[40];
    snprintf(k, sizeof k, "\"%s\"", key);
    if (!(p = strstr(p, k))) return false;
    p += strlen(k);
    p += strspn(p, " :");
    if (*p++ != '"') return false;
    size_t len = strcspn(p, "\"\\");
    if (p[len] != '"' || len >= n) return false;
    memcpy(out, p, len);
    out[len] = 0;
    return true;
}

/* Out of several packages we take the one we ask for, then those with "ps4" in the name, then the first */
static int rank(const char* url, const char* file) {
    const char* name = strrchr(url, '/');
    size_t n = name ? strlen(name) : 0;
    if (n < 5 || strcasecmp(name + n - 4, ".pkg")) return 0;
    if (file) return strcasecmp(name + 1, file) ? 0 : 3;
    for (const char* p = name; *p; p++)
        if (!strncasecmp(p, "ps4", 3)) return 2;
    return 1;
}

/* First the API. It has a limit of 60 questions per hour per address, and in a mobile network many people
   share one address, so when it refuses, we read the same from the ordinary release page. */
int solo_find(const char* from, const char* file, char* url, size_t n, char* tag, size_t tn,
              volatile int* cancel) {
    char q[400], one[500], page[500], repo[120];
    snprintf(repo, sizeof repo, "%s", from);
    char* hash = strchr(repo, '#');
    if (hash) {
        *hash = 0;
        file = from + (hash - repo) + 1;
    } /* "project#file" */
    int best = 0, rc = 0;
    tag[0] = 0;
    snprintf(q, sizeof q, "%s/repos/%s/releases/latest", site(true), repo);
    char* t = net_get_text_or_stop(q, 1 << 20, cancel);
    if (t && json_text(t, "tag_name", tag, tn))
        for (const char* p = t; (p = strstr(p, "\"browser_download_url\"")); p++)
            if (json_text(p, "browser_download_url", one, sizeof one) && rank(one, file) > best) {
                best = rank(one, file);
                snprintf(url, n, "%s", one);
            }
    free(t);
    if (!best) {
        snprintf(q, sizeof q, "%s/%s/releases/latest", site(false), repo);
        rc = net_follow(q, page, sizeof page, cancel);
        const char* at = rc ? NULL : strstr(page, "/releases/tag/");
        if (at) {
            snprintf(tag, tn, "%s", at + 14);
            snprintf(q, sizeof q, "%s/%s/releases/expanded_assets/%s", site(false), repo, at + 14);
            t = net_get_text_or_stop(q, 1 << 20, cancel);
            for (const char* p = t; p && (p = strstr(p, "href=\"/")); p++) {
                snprintf(one, sizeof one, "%.*s", (int)strcspn(p + 6, "\""), p + 6);
                if (strstr(one, "/releases/download/") && rank(one, file) > best) {
                    best = rank(one, file);
                    snprintf(url, n, "%s%s", site(false), one);
                }
            }
            free(t);
        }
    }
    log_info("[solo] %s: %s %s (%d)", repo, tag[0] ? tag : "?", best ? strrchr(url, '/') + 1 : "no package",
             rc);
    /* GitHub sends us to its file storage; that address works only for a while */
    if (best) return net_follow(url, url, n, cancel);
    return rc ? rc : 404;
}
