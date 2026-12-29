/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include "logs.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "boot.h"
#include "log.h"
#include "net.h"
#include "plat.h"
#include "thread.h"

#define TAIL (256 * 1024) /* the end of the file is enough: it shows where things stopped */
#define MAX_FILES 30

static int sent;
static char base[256];

/* the server's rc; negative: no network, so there is no point in trying further */
static int send_file(const char* path, const char* app, const char* file) {
    FILE* fp = sent < MAX_FILES ? fopen(path, "rb") : NULL;
    if (!fp) return 0;
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp), from = size > TAIL ? size - TAIL : 0;
    char* buf = size > 0 ? malloc((size_t)(size - from)) : NULL;
    size_t n = 0;
    if (buf && !fseek(fp, from, SEEK_SET)) n = fread(buf, 1, (size_t)(size - from), fp);
    fclose(fp);
    int rc = 0;
    if (n) {
        char name[72], url[400];
        snprintf(name, sizeof name, "%.30s-%.36s", app, file);
        for (char* p = name; *p; p++)
            if (!isalnum((unsigned char)*p) && *p != '.' && *p != '-') *p = '_';
        if (name[0] == '.') name[0] = '_';
        snprintf(url, sizeof url, "%s/api/log?n=%s", base, name);
        rc = net_post(url, buf, n);
        sent++;
        log_info("[logs] %s, %u B -> %d", path, (unsigned)n, rc);
    }
    free(buf);
    return rc;
}

/* crash.txt, crash.log, crash_123.txt and similar */
static bool is_crash(const char* f) {
    const char* dot = strrchr(f, '.');
    if (!dot || (strcasecmp(dot, ".txt") && strcasecmp(dot, ".log")) || strlen(f) > 36) return false;
    for (; *f; f++)
        if (!strncasecmp(f, "crash", 5)) return true;
    return false;
}

static int scan(const char* dir, const char* app) {
    DIR* d = opendir(dir);
    int rc = 0;
    for (struct dirent* e; d && rc >= 0 && (e = readdir(d));) {
        char p[512];
        if (!is_crash(e->d_name)) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        rc = send_file(p, app, e->d_name);
    }
    if (d) closedir(d);
    return rc;
}

static void* run(void* arg) {
    (void)arg;
    static const char* const KNOWN[][2] = {{"Playtube", "playtube.log"}, {"Playtube", "boot.txt"},
                                           {"Playtube", "boot.1.txt"},   {"Wisp", "logs/ui.log"},
                                           {"Wisp", "logs/web.log"},     {"Wisp", "logs/web.hang.log"},
                                           {"bta_audio", "worker.log"}};
    const char* root = plat_apps_data_dir();
    char p[600];
    snprintf(p, sizeof p, "%s/logs/crash.txt", plat_data_dir());
    if (send_file(p, "Come2Store", "crash.txt") < 0) return NULL;
    snprintf(p, sizeof p, "%s/logs/store.prev.log", plat_data_dir());
    if (send_file(p, "Come2Store", "store.prev.log") < 0) return NULL;
    for (size_t i = 0; i < sizeof KNOWN / sizeof *KNOWN; i++) {
        const char* f = strrchr(KNOWN[i][1], '/');
        snprintf(p, sizeof p, "%s/%s/%s", root, KNOWN[i][0], KNOWN[i][1]);
        if (send_file(p, KNOWN[i][0], f ? f + 1 : KNOWN[i][1]) < 0) return NULL;
    }
    /* GoldHEN settings: they show whether AutoRun and the servers are on */
    static const char* const INI[] = {"payloads.ini", "config.ini"};
    for (int i = 0; i < 2; i++) {
        char name[32];
        snprintf(p, sizeof p, "%s/GoldHEN/%s", root, INI[i]);
        snprintf(name, sizeof name, "%s.txt", INI[i]);
        if (!send_file(p, "GoldHEN", name)) log_info("[logs] cannot see %s", p);
    }
    DIR* d = opendir(root);
    for (struct dirent* e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 60) continue;
        log_info("[logs] folder %s", e->d_name);
        snprintf(p, sizeof p, "%s/%s", root, e->d_name);
        if (scan(p, e->d_name) < 0) break;
        snprintf(p, sizeof p, "%s/%s/logs", root, e->d_name);
        if (scan(p, e->d_name) < 0) break;
    }
    if (d) closedir(d);
    /* at the end our own log of this moment: it shows what was found */
    snprintf(p, sizeof p, "%s/logs/store.log", plat_data_dir());
    send_file(p, "Come2Store", "store.log");
    return NULL;
}

void logs_send(void) {
    static bool done;
    pthread_t th;
    if (done) return;
    done = true;
    snprintf(base, sizeof base, "%s", settings.cdn);
    if (thread_start(&th, run, NULL) == 0) pthread_detach(th);
}
