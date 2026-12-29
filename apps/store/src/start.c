/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include "start.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "boot.h"
#include "lang.h"
#include "log.h"
#include "net.h"
#include "plat.h"
#include "solo.h"
#include "thread.h"
#include "update.h"

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static start_view_t V;
static bool fresh; /* V has changed since the last start_get */
static volatile bool watching, busy, failed;
static char* report;     /* waits to be sent */
static char choice[400]; /* the choice waits to be sent */

static struct {
    char tid[12];
    bool again;
} want[START_APPS];

static int nwant;

/* the next field of the line; "-" means empty */
static void field(char** at, char* out, size_t n) {
    char* f = strsep(at, "\t");
    snprintf(out, n, "%s", !f || !strcmp(f, "-") ? "" : f);
}

static void put_view(const start_view_t* v) {
    pthread_mutex_lock(&mu);
    if (memcmp(v, &V, sizeof V)) {
        V = *v;
        fresh = true;
    }
    pthread_mutex_unlock(&mu);
}

static void read_list(char* t) {
    static start_view_t v; /* too big for the thread's stack */
    char num[12];
    memset(&v, 0, sizeof v);
    for (char* line; (line = strsep(&t, "\n"));) {
        char* p = line;
        char* kind = strsep(&p, "\t");
        if (!p) continue;
        if (*kind == 'S') {
            field(&p, v.fw, sizeof v.fw);
            v.ready = true;
        } else if (*kind == 'C' && v.ngoals < START_GOALS) {
            start_goal_t* g = &v.goal[v.ngoals++];
            field(&p, g->key, sizeof g->key);
            field(&p, g->name, sizeof g->name);
            field(&p, g->desc, sizeof g->desc);
        } else if (*kind == 'A' && v.napps < START_APPS) {
            start_app_t* a = &v.app[v.napps++];
            field(&p, a->key, sizeof a->key);
            field(&p, a->tid, sizeof a->tid);
            field(&p, a->goals, sizeof a->goals);
            field(&p, a->mark, sizeof a->mark);
            field(&p, a->author, sizeof a->author);
            field(&p, a->state, sizeof a->state);
            field(&p, num, sizeof num);
            a->part = atoi(num);
            field(&p, a->name, sizeof a->name);
            field(&p, a->desc, sizeof a->desc);
            field(&p, a->note, sizeof a->note);
            field(&p, a->error, sizeof a->error);
        }
    }
    if (v.ready) put_view(&v);
}

static void read_orders(char* t) {
    static char folders[4096];
    size_t n = 0;
    int k = 0;
    folders[0] = 0;
    pthread_mutex_lock(&mu);
    for (char* line; (line = strsep(&t, "\n"));) {
        char tid[12] = "";
        int again = 0;
        if (line[0] == 'F' && line[1] == '\t' && n + strlen(line) < sizeof folders)
            n += (size_t)snprintf(folders + n, sizeof folders - n, "%s\n", line + 2);
        else if (sscanf(line, "W\t%9s\t%d", tid, &again) == 2 && k < START_APPS) {
            snprintf(want[k].tid, sizeof want[k].tid, "%s", tid);
            want[k++].again = again != 0;
        }
    }
    pthread_mutex_unlock(&mu);
    folders_make(folders); /* folders first: without them a fresh app hangs on a black screen */
    pthread_mutex_lock(&mu);
    nwant = k;
    pthread_mutex_unlock(&mu);
}

/* no server: the chosen keys turn into things to install right away */
static void choose_here(char* keys) {
    static start_view_t v;
    solo_view(&v);
    folders_make(solo_folders());
    for (char* k; (k = strsep(&keys, ","));)
        for (int i = 0; i < v.napps; i++) {
            if (strcmp(v.app[i].key, k)) continue;
            pthread_mutex_lock(&mu);
            if (nwant < START_APPS) {
                snprintf(want[nwant].tid, sizeof want[0].tid, "%s", v.app[i].tid);
                want[nwant++].again = false;
            }
            pthread_mutex_unlock(&mu);
        }
}

static void send_choice(char* keys) {
    if (boot_solo()) {
        choose_here(keys);
        return;
    }
    char url[320], body[700] = "{\"what\":\"download\",\"keys\":[";
    size_t n = strlen(body);
    for (char* k; (k = strsep(&keys, ","));)
        if (*k)
            n += (size_t)snprintf(body + n, sizeof body - n, "%s\"%.20s\"", body[n - 1] == '[' ? "" : ",", k);
    n += (size_t)snprintf(body + n, sizeof body - n, "]}");
    snprintf(url, sizeof url, "%s/api/start", settings.cdn);
    log_info("[start] chosen: %d", net_post(url, body, n));
}

static void* job(void* arg) {
    (void)arg;
    double next = 0;
    for (;; usleep(100 * 1000)) {
        char url[320], keys[400];
        pthread_mutex_lock(&mu);
        char* r = report;
        report = NULL;
        snprintf(keys, sizeof keys, "%s", choice);
        choice[0] = 0;
        pthread_mutex_unlock(&mu);
        if (r) {
            size_t n = strlen(r);
            char* more = realloc(r, n + 6000);
            /* here and not in the drawing loop, because it reads the disk */
            if (more) {
                r = more;
                folders_report(r + n, 6000);
            }
            snprintf(url, sizeof url, "%s/api/start/console", settings.cdn);
            char* t = net_ask(url, r, strlen(r), 16384);
            if (t)
                read_orders(t);
            else
                failed = true;
            free(t);
            free(r);
            pthread_mutex_lock(&mu);
            busy = report != NULL;
            pthread_mutex_unlock(&mu);
        }
        if (keys[0]) {
            send_choice(keys);
            next = 0;
        }
        if (watching && plat_now() >= next && boot_solo()) {
            static start_view_t v;
            next = plat_now() + 1;
            solo_view(&v);
            put_view(&v);
        } else if (watching && plat_now() >= next) {
            next = plat_now() + 1;
            snprintf(url, sizeof url, "%s/start.txt?l=%s", settings.cdn, lang_code());
            char* t = net_get_text(url, 65536);
            if (t) read_list(t);
            free(t);
        }
    }
    return NULL;
}

void start_init(void) {
    pthread_t th;
    if (thread_start(&th, job, NULL) == 0) pthread_detach(th);
}

void start_watch(bool on) { watching = on; }

bool start_get(start_view_t* out) {
    pthread_mutex_lock(&mu);
    bool any = fresh;
    if (any) {
        *out = V;
        fresh = false;
    }
    pthread_mutex_unlock(&mu);
    return any;
}

void start_choose(const char* keys) {
    pthread_mutex_lock(&mu);
    snprintf(choice, sizeof choice, "%s", keys);
    pthread_mutex_unlock(&mu);
}

void start_sync(char* text) {
    pthread_mutex_lock(&mu);
    free(report);
    report = text;
    busy = true;
    nwant = 0; /* the old orders are no longer valid, new ones are coming */
    pthread_mutex_unlock(&mu);
}

bool start_syncing(void) { return busy; }

bool start_failed(void) {
    bool f = failed;
    failed = false;
    return f;
}

bool start_want(char tid[12], bool* again) {
    pthread_mutex_lock(&mu);
    bool any = !busy && nwant > 0;
    if (any) {
        memcpy(tid, want[0].tid, 12);
        *again = want[0].again;
        memmove(want, want + 1, sizeof want[0] * (size_t)--nwant);
    }
    pthread_mutex_unlock(&mu);
    return any;
}
