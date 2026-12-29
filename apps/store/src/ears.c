/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include "ears.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "boot.h"
#include "log.h"
#include "net.h"
#include "thread.h"

#define LISTEN "http://127.0.0.1:8097/api/"

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static ears_t S;
static volatile bool want, alive;
static ears_do_t todo; /* at most one waits: a newer one replaces an older one */
static char todo_mac[13];
static int todo_vol = -1;

/* ------------------------------------------------------------------ reading the answer (JSON) */

static int number_at(const char* t, const char* key, int none) {
    char k[40];
    snprintf(k, sizeof k, "\"%s\":", key);
    const char* p = strstr(t, k);
    return p ? atoi(p + strlen(k)) : none;
}

static void text_at(const char* t, const char* key, char* out, size_t n) {
    char k[40];
    snprintf(k, sizeof k, "\"%s\":\"", key);
    const char* p = strstr(t, k);
    size_t i = 0;
    for (p = p ? p + strlen(k) : ""; *p && *p != '"' && i + 1 < n; p++) {
        if (*p == '\\' && p[1]) p++;
        out[i++] = *p;
    }
    out[i] = 0;
}

static void add(ears_t* s, const char* item, bool saved, const char* selected) {
    ear_t e = {.saved = saved};
    text_at(item, "address", e.mac, sizeof e.mac);
    text_at(item, "name", e.name, sizeof e.name);
    /* without a name nobody knows what it is anyway */
    if (strlen(e.mac) != 12 || !e.name[0] || s->n == EARS_MAX) return;
    for (int i = 0; i < s->n; i++)
        if (!strcmp(s->list[i].mac, e.mac)) return;
    e.on = !strcmp(e.mac, selected);
    s->list[s->n++] = e;
}

static void read_status(char* t, ears_t* s) {
    char mac[13];
    /* the lists are at the end: first the ones visible now, then the saved ones */
    char *near = strstr(t, "\"devices\":["), *saved = near ? strstr(near, "\"profiles\":[") : NULL;
    if (!saved) return;
    near[-1] = 0;
    saved[-1] = 0;
    s->running = true;
    s->link = number_at(t, "link", 0);
    s->volume = number_at(t, "volume", 0);
    s->scanning = number_at(t, "scanning", 0) > 0;
    s->tv = number_at(t, "tv_enabled", 0) > 0;
    text_at(t, "name", s->name, sizeof s->name);
    text_at(t, "selected", mac, sizeof mac);
    for (int k = 0; k < 2; k++)
        for (char* p = k ? near : saved; (p = strstr(p, "{\"address\":")); p++) add(s, p, !k, mac);
}

/* ------------------------------------------------------------------ work in the background */

static void poll(void) {
    ears_t s;
    int code;
    char* t = net_ctl(LISTEN "status", NULL, &code);
    memset(&s, 0, sizeof s);
    s.known = true;
    if (t) read_status(t, &s);
    free(t);
    pthread_mutex_lock(&mu);
    s.busy = S.busy;
    memcpy(s.note, S.note, sizeof s.note);
    if (todo_vol >= 0) s.volume = todo_vol; /* we are changing it right now */
    S = s;
    pthread_mutex_unlock(&mu);
}

static void note(const char* t) {
    pthread_mutex_lock(&mu);
    snprintf(S.note, sizeof S.note, "%s", t);
    pthread_mutex_unlock(&mu);
}

static int post(const char* path) {
    char url[96];
    int code;
    snprintf(url, sizeof url, LISTEN "%s", path);
    free(net_ctl(url, "POST", &code));
    log_info("[ears] %s -> %d", path, code);
    return code;
}

static bool up(int tries) {
    for (; tries > 0; tries--) {
        int code;
        char* t = net_ctl(LISTEN "version", NULL, &code);
        free(t);
        if (t) return true;
        usleep(300000);
    }
    return false;
}

/* Come2Rescue starts Come2Listen from the disk. It listens for 5-letter commands, and "C2R1S" is the
   beginning of such a request. An older Come2Rescue does not know it: then we ask through the computer. */
static bool start(void) {
    int code;
    char url[320];
    if (up(1)) return true;
    free(net_ctl("http://127.0.0.1:8798/", "C2R1S", &code));
    bool alone = up(5);
    if (!alone) {
        static const char ask[] = "{\"what\":\"enable\"}";
        snprintf(url, sizeof url, "%s/api/listen", settings.cdn);
        free(net_ask(url, ask, sizeof ask - 1, 4096));
    }
    bool ok = alone || up(6);
    log_info("[ears] start: %s", alone ? "Come2Rescue" : ok ? "through the computer" : "failed");
    if (!ok) note("Can't start Come2Listen. Restart the PS4, turn on GoldHEN and try again.");
    return ok;
}

static void perform(ears_do_t what, const char* mac) {
    char path[64];
    ears_t s;
    note("");
    if (what != EARS_STOP && what != EARS_TV && !start()) return;
    poll();
    ears_get(&s);
    if (what == EARS_GO) {
        if (strspn(s.name, " ") == strlen(s.name))
            note("First pick your headphones from the list, or press: Search for new ones.");
        else
            post("connect");
    } else if (what == EARS_STOP)
        post("stop");
    else if (what == EARS_TV)
        post(s.tv ? "tv-off" : "tv-on");
    else if (what == EARS_SCAN) {
        if (s.link == 1 || s.link == 2 || s.link == 3) post("stop");
        if (post("scan") != 200) note("The search didn't start. Try again.");
    } else {
        /* the ones the PS4 sees now are connected directly; the rest from the saved ones */
        snprintf(path, sizeof path, "select/%s", mac);
        if (post(path) == 200) return;
        snprintf(path, sizeof path, "profile/select/%s", mac);
        if (post(path) != 200)
            note("Can't see these headphones. Put them in pairing mode and press: Search for new ones.");
    }
}

static void* run(void* arg) {
    (void)arg;
    for (int i = 0;; i++) {
        pthread_mutex_lock(&mu);
        ears_do_t what = todo;
        int vol = todo_vol;
        char mac[13];
        memcpy(mac, todo_mac, sizeof mac);
        todo = EARS_NONE;
        S.busy = what != EARS_NONE;
        bool end = !want && !what && vol < 0;
        if (end) alive = false;
        pthread_mutex_unlock(&mu);
        if (end) return NULL;
        if (what) {
            perform(what, mac);
            i = 0;
        } else if (vol >= 0) {
            char path[32];
            snprintf(path, sizeof path, "volume/%d", vol);
            post(path);
            pthread_mutex_lock(&mu);
            if (todo_vol == vol) todo_vol = -1; /* nobody has pressed further in the meantime */
            pthread_mutex_unlock(&mu);
            continue;
        }
        if (what) {
            pthread_mutex_lock(&mu);
            S.busy = false;
            pthread_mutex_unlock(&mu);
        }
        if (what || i % 10 == 0) poll();
        usleep(100000);
    }
}

static void wake(void) { /* called with mu locked */
    pthread_t th;
    if (alive) return;
    alive = true;
    if (thread_start(&th, run, NULL) == 0)
        pthread_detach(th);
    else
        alive = false;
}

void ears_open(bool on) {
    pthread_mutex_lock(&mu);
    want = on;
    if (on) {
        S.note[0] = 0;
        wake();
    }
    pthread_mutex_unlock(&mu);
}

void ears_get(ears_t* out) {
    pthread_mutex_lock(&mu);
    *out = S;
    pthread_mutex_unlock(&mu);
}

void ears_do(ears_do_t what, const char* mac) {
    pthread_mutex_lock(&mu);
    todo = what;
    S.busy = true;
    snprintf(todo_mac, sizeof todo_mac, "%s", mac ? mac : "");
    wake();
    pthread_mutex_unlock(&mu);
}

void ears_volume(int v) {
    pthread_mutex_lock(&mu);
    todo_vol = S.volume = v < 0 ? 0 : v > 100 ? 100 : v;
    wake();
    pthread_mutex_unlock(&mu);
}
