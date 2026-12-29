/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include "control.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "boot.h"
#include "log.h"
#include "net.h"
#include "plat.h"
#include "thread.h"

#define QUEUE 16
#define DOWN 3 /* frames for which a button is pressed, and the gap after it */
#define UP 2

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static char app_name[16], state[1500];
static char cmds[QUEUE][64];
static int cmd_at, cmd_n;
static uint32_t keys[QUEUE];
static int key_at, key_n;

static uint32_t key_of(const char* s) {
    static const struct {
        const char* n;
        uint32_t b;
    } map[] = {{"U", BTN_UP},    {"D", BTN_DOWN},   {"L", BTN_LEFT},     {"R", BTN_RIGHT},
               {"X", BTN_CROSS}, {"O", BTN_CIRCLE}, {"T", BTN_TRIANGLE}, {"S", BTN_SQUARE},
               {"L1", BTN_L1},   {"R1", BTN_R1},    {"OPT", BTN_OPTIONS}};

    for (size_t i = 0; i < sizeof map / sizeof *map; i++)
        if (!strcmp(s, map[i].n)) return map[i].b;
    return 0;
}

static void take(char* line) {
    line[strcspn(line, "\r")] = 0;
    if (!*line) return;
    pthread_mutex_lock(&mu);
    if (!strncmp(line, "k ", 2)) {
        uint32_t b = key_of(line + 2);
        if (b && key_n < QUEUE) keys[(key_at + key_n++) % QUEUE] = b;
    } else if (cmd_n < QUEUE)
        snprintf(cmds[(cmd_at + cmd_n++) % QUEUE], sizeof cmds[0], "%s", line);
    pthread_mutex_unlock(&mu);
    if (strncmp(line, "k ", 2)) log_info("[control] %s", line);
}

/* The server holds the answer for up to a second and gives it back as soon as someone presses something. That
   is why the remote has no delay, although the console asks only once a second. */
static void* job(void* a) {
    (void)a;
    char url[320], body[1600];
    int ok = -1; /* the first result always goes to the log */
    for (;;) {
        snprintf(url, sizeof url, "%s/api/control/poll?app=%s", settings.cdn, app_name);
        pthread_mutex_lock(&mu);
        size_t n = (size_t)snprintf(body, sizeof body, "%s", state);
        pthread_mutex_unlock(&mu);
        char* t = net_ask(url, body, n, 4096);
        if (ok != (t != NULL)) {
            ok = t != NULL;
            log_info("[control] %s", ok ? "connected" : "the server does not answer");
        }
        if (!t) {
            sleep(3);
            continue;
        }
        bool any = *t != 0;
        for (char *l = t, *e; l && *l; l = e) {
            if ((e = strchr(l, '\n'))) *e++ = 0;
            take(l);
        }
        free(t);
        /* the app carries out the command and the phone sees the new state right away */
        if (any) usleep(120 * 1000);
    }
    return NULL;
}

void control_start(const char* app) {
    pthread_t th;
    snprintf(app_name, sizeof app_name, "%s", app);
    if (thread_start(&th, job, NULL) == 0) pthread_detach(th);
}

void control_state(const char* rows) {
    pthread_mutex_lock(&mu);
    snprintf(state, sizeof state, "%s", rows);
    pthread_mutex_unlock(&mu);
}

bool control_next(char* cmd, size_t n) {
    pthread_mutex_lock(&mu);
    bool any = cmd_n > 0;
    if (any) {
        snprintf(cmd, n, "%s", cmds[cmd_at]);
        cmd_at = (cmd_at + 1) % QUEUE;
        cmd_n--;
    }
    pthread_mutex_unlock(&mu);
    return any;
}

uint32_t control_buttons(void) {
    static int frame;
    uint32_t b = 0;
    pthread_mutex_lock(&mu);
    if (key_n) {
        if (frame < DOWN) b = keys[key_at];
        if (++frame >= DOWN + UP) {
            frame = 0;
            key_at = (key_at + 1) % QUEUE;
            key_n--;
        }
    }
    pthread_mutex_unlock(&mu);
    return plat_away() ? 0 : b; /* in the PS4 menu the app must not react to buttons */
}
