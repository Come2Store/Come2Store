/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include "update.h"
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "boot.h"
#include "lang.h"
#include "log.h"
#include "net.h"
#include "plat.h"
#include "solo.h"
#include "listen_bin.h"
#include "rescue_bin.h"
#include "thread.h"

static char base[256], version[16];
static volatile bool ready;

static int number(const char* v) {
    int a = 0, b = 0;
    return sscanf(v, "%d.%d", &a, &b) == 2 && a >= 0 && a < 100 && b >= 0 && b < 100 ? a * 100 + b : -1;
}

static bool same(const char* path, long size, const char* md5) {
    struct stat st;
    char have[33];
    return !stat(path, &st) && st.st_size == size && md5_file_hex(path, have) && !strcmp(have, md5);
}

/* The guard with the computer's address written in: we look for the characters C2R-ADR= in it, followed by 4
 * bytes of IP and 2 bytes of port */
static unsigned char guard_bin[sizeof RESCUE_BIN];

static void guard_fill(void) {
    unsigned a[4], port;
    memcpy(guard_bin, RESCUE_BIN, sizeof guard_bin);
    if (sscanf(base, "http://%3u.%3u.%3u.%3u:%5u", a, a + 1, a + 2, a + 3, &port) != 5) return;
    for (size_t i = 0; i + 14 <= sizeof guard_bin; i++) {
        if (memcmp(guard_bin + i, "C2R-ADR=", 8)) continue;
        for (int k = 0; k < 4; k++) guard_bin[i + 8 + k] = (unsigned char)a[k];
        guard_bin[i + 12] = (unsigned char)(port >> 8);
        guard_bin[i + 13] = (unsigned char)port;
        return;
    }
}

/* The guard (closes a hung app from the panel) and Come2Listen (headphones) go where GoldHEN launches
   programs from: Payloads, Launchpad. We do not start it ourselves: the person does it in the GoldHEN menu.
 */
static bool write_one(const char* dir, const char* p, const void* data, size_t size) {
    char tmp[760];
    mkdir(dir, 0777);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE* f = fopen(tmp, "wb");
    int err = errno;
    bool ok = f && fwrite(data, 1, size, f) == size;
    if (f && fclose(f)) ok = false;
    if (ok) {
        chmod(tmp, 0777);
        unlink(p);
        ok = !rename(tmp, p);
        err = errno;
    }
    if (!ok) unlink(tmp);
    log_info("[guard] %s %s (%s)", ok ? "copied to" : "cannot save", p, ok ? "ok" : strerror(err));
    return ok;
}

static bool there_one(const char* p, const void* data, size_t size) {
    FILE* f = fopen(p, "rb");
    char* have = f ? malloc(size + 1) : NULL;
    size_t n = have ? fread(have, 1, size + 1, f) : 0;
    if (f) fclose(f);
    bool ok = have && n == size && !memcmp(have, data, size);
    free(have);
    return ok;
}

/* p is the guard's file; Come2Listen lies next to it */
static const char* listen_file(const char* p, char* out, size_t n) {
    snprintf(out, n, "%.*s/come2listen.bin", (int)(strrchr(p, '/') - p), p);
    return out;
}

static bool write_guard(const char* dir, const char* p) {
    char l[740];
    listen_file(p, l, sizeof l);
    bool a = there_one(p, guard_bin, sizeof guard_bin) || write_one(dir, p, guard_bin, sizeof guard_bin);
    bool b = there_one(l, LISTEN_BIN, sizeof LISTEN_BIN) || write_one(dir, l, LISTEN_BIN, sizeof LISTEN_BIN);
    return a && b;
}

static bool guard_there(const char* p) {
    char l[740];
    return there_one(p, guard_bin, sizeof guard_bin) &&
           there_one(listen_file(p, l, sizeof l), LISTEN_BIN, sizeof LISTEN_BIN);
}

static void look(const char* p) {
    struct stat st;
    if (stat(p, &st))
        log_info("[perm] %s: %s", p, strerror(errno));
    else
        log_info("[perm] %s: %o, owner %u:%u", p, (unsigned)st.st_mode & 07777, (unsigned)st.st_uid,
                 (unsigned)st.st_gid);
}

/* Folders in /data that some apps do not create by themselves and hang on a black screen without.
   The server sends the full list (server/start.json). The ones below we always create, also when the computer
   sleeps. */
static char wanted[4096] =
    "Playtube\nDolphinPS4\nDolphinPS4/games\n"
    "Wisp\nWisp/logs\nWisp/run\nWisp/tmp\nWisp/cache\nWisp/profile\nWisp/profile/data\nWisp/profile/cache\nWisp/Downloads\n"
    "retroarch\nretroarch/roms\nretroarch/system\n";
static pthread_mutex_t folders_mu = PTHREAD_MUTEX_INITIALIZER;

/* only names of letters, digits, hyphens and underscores, separated by "/": nothing gets outside /data */
static bool plain_path(const char* p) {
    bool start = true;
    for (; *p; p++) {
        bool letter = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9');
        if (*p == '/' ? start : !letter && (start || (*p != '-' && *p != '_'))) return false;
        start = *p == '/';
    }
    return !start;
}

static bool homes(const char* root, bool make) {
    bool all = true;
    for (const char *l = wanted, *e; (e = strchr(l, '\n')); l = e + 1) {
        char name[160], p[800];
        snprintf(name, sizeof name, "%.*s", (int)(e - l), l);
        if (e - l >= (long)sizeof name || !plain_path(name)) continue;
        snprintf(p, sizeof p, "%s/%s", root, name);
        if (access(p, W_OK) == 0) continue;
        int rc = make ? mkdir(p, 0777) : -1, err = errno;
        if (make) {
            chmod(p, 0777);
            log_info("[perm] creating %s: %s", p, rc ? strerror(err) : "ok");
        }
        if (rc) all = false;
    }
    return all;
}

static void homes_job(void* root) { homes(root, true); }

void folders_make(const char* list) {
    static char root[600];
    pthread_mutex_lock(&folders_mu);
    if (*list) snprintf(wanted, sizeof wanted, "%s", list);
    snprintf(root, sizeof root, "%s", plat_apps_data_dir());
    if (!homes(root, false) && !homes(root, true) && !plat_as_root(homes_job, root))
        log_warn("[perm] did not create all folders");
    pthread_mutex_unlock(&folders_mu);
}

/* lines "folder<TAB>name<TAB>0 or 1" for the report to the server */
size_t folders_report(char* out, size_t n) {
    size_t k = 0;
    pthread_mutex_lock(&folders_mu);
    for (const char *l = wanted, *e; (e = strchr(l, '\n')); l = e + 1) {
        char p[800];
        snprintf(p, sizeof p, "%s/%.*s", plat_apps_data_dir(), (int)(e - l), l);
        if (k + (size_t)(e - l) + 16 > n) break;
        k += (size_t)snprintf(out + k, n - k, "folder\t%.*s\t%d\n", (int)(e - l), l, access(p, W_OK) == 0);
    }
    pthread_mutex_unlock(&folders_mu);
    return k;
}

static bool copy_same(const char* from, const char* to, off_t size) {
    static char a[65536], b[65536];
    FILE *f = fopen(from, "rb"), *g = f ? fopen(to, "wb") : NULL;
    size_t n;
    off_t done = 0;
    bool ok = g != NULL;
    while (ok && (n = fread(a, 1, sizeof a, f)) > 0) {
        ok = fwrite(a, 1, n, g) == n;
        done += (off_t)n;
    }
    if (g && fclose(g)) ok = false;
    if (ok) { /* compare with the original */
        rewind(f);
        ok = done == size && (g = fopen(to, "rb"));
        while (ok && (n = fread(a, 1, sizeof a, f)) > 0) ok = fread(b, 1, n, g) == n && !memcmp(a, b, n);
        if (g) fclose(g);
    }
    if (f) fclose(f);
    chmod(to, 0777);
    return ok;
}

/* The payloads folder belongs to someone else, but it lies in /data, where everyone may do anything: we make
   a full copy next to it with the guard inside and swap the names. The old one stays as payloads.old. If
   anything cannot be copied, nothing changes. */
static bool swap_folder(const char* dir) {
    char fresh[720], old[720], from[1100], to[1100];
    snprintf(fresh, sizeof fresh, "%s.new", dir);
    snprintf(old, sizeof old, "%s.old", dir);
    if (access(old, F_OK) == 0) {
        log_info("[guard] %s already exists, not swapping twice", old);
        return false;
    }
    mkdir(fresh, 0777);
    chmod(fresh, 0777);
    DIR* d = opendir(dir);
    bool ok = d != NULL;
    int n = 0;
    for (struct dirent* e; ok && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        struct stat st;
        snprintf(from, sizeof from, "%s/%s", dir, e->d_name);
        snprintf(to, sizeof to, "%s/%s", fresh, e->d_name);
        ok = !stat(from, &st) && S_ISREG(st.st_mode) && st.st_size < 64 << 20 &&
             copy_same(from, to, st.st_size);
        log_info("[guard] copy %s: %s", e->d_name, ok ? "ok" : strerror(errno));
        n += ok;
    }
    if (d) closedir(d);
    snprintf(to, sizeof to, "%s/come2rescue.bin", fresh);
    ok = ok && write_guard(fresh, to);
    if (ok && rename(dir, old)) {
        ok = false;
        log_info("[guard] name swap: %s", strerror(errno));
    } else if (ok && rename(fresh, dir)) {
        log_info("[guard] name swap 2: %s", strerror(errno));
        ok = false;
        rename(old, dir);
    }
    if (ok) log_info("[guard] new payloads folder, files %d + guard; the old one: %s", n, old);
    return ok;
}

typedef struct {
    char root[600], dir[700], file[740];
} place_t;

static void root_job(void* arg) {
    place_t* p = arg;
    if (!guard_there(p->file)) write_guard(p->dir, p->file);
    homes(p->root, true);
}

static void owner_job(void* arg) {
    place_t* p = arg;
    if (!guard_there(p->file)) write_guard(p->dir, p->file);
}

static void put_guard_now(void) {
    static place_t p;
    struct stat st;
    snprintf(p.root, sizeof p.root, "%s", plat_apps_data_dir());
    snprintf(p.dir, sizeof p.dir, "%s/payloads", p.root);
    snprintf(p.file, sizeof p.file, "%s/come2rescue.bin", p.dir);
    look(p.root);
    look(p.dir);
    bool there = guard_there(p.file) || write_guard(p.dir, p.file);
    if (!there && !stat(p.dir, &st) && st.st_uid) {
        plat_as_user(st.st_uid, owner_job, &p);
        there = guard_there(p.file);
    }
    if (!homes(p.root, false) || !there) {
        if (!plat_as_root(root_job, &p)) {
            log_warn("[perm] GoldHEN gave no permissions");
            homes(p.root, true);
        }
        there = guard_there(p.file);
    }
    if (!there) there = swap_folder(p.dir);
    char was[760]; /* its name up to 1.40, which may still be in the person's AutoRun list */
    snprintf(was, sizeof was, "%s/come2ps4-straznik.bin", p.dir);
    if (there && !access(was, F_OK) && !there_one(was, guard_bin, sizeof guard_bin))
        write_one(p.dir, was, guard_bin, sizeof guard_bin);
    look(p.dir);
    look(p.file);
    log_info("[guard] %s", there ? "is in payloads" : "NOT in payloads");
}

static void put_guard(void) {
    pthread_mutex_lock(&folders_mu); /* the Come2Start thread creates folders too */
    put_guard_now();
    pthread_mutex_unlock(&folders_mu);
}

static volatile int guard;
static volatile bool guard_busy;

int guard_state(void) { return guard; }

/* An ordinary HTTP question to the guard's port. It does not understand it and hangs up (e.g. -52), and when
 * it is not there, the PS4 refuses (-7). */
static void* guard_job(void* arg) {
    (void)arg;
    int rc = net_post("http://127.0.0.1:8798/", "?", 1);
    int bta = net_post("http://127.0.0.1:8097/", "?", 1);
    guard = rc == -7 ? -1 : 1;
    log_info("[guard] %s (%d); Come2Listen: %s (%d)", guard > 0 ? "running" : "not running", rc,
             bta == -7 ? "not running" : "running", bta);
    guard_busy = false;
    return NULL;
}

void guard_check(void) {
    pthread_t th;
    if (guard_busy) return;
    guard_busy = true;
    if (thread_start(&th, guard_job, NULL) == 0)
        pthread_detach(th);
    else
        guard_busy = false;
}

static volatile bool checked, looking; /* the server has answered; we are asking right now */
static double next_look;

/* Without a computer: the new version straight from GitHub. The encrypted connection makes sure it is our
 * file. */
static void look_github(void) {
    char url[2048], tag[32], dir[600], pkg[700];
    volatile int stop = 0;
    if (solo_find(OUR_REPO, "Come2Store.pkg", url, sizeof url, tag, sizeof tag, NULL)) return;
    const char* v = tag[0] == 'v' ? tag + 1 : tag;
    if (number(v) <= number(STORE_VERSION) || strlen(v) >= sizeof version) return;
    snprintf(dir, sizeof dir, "%s/pkg", plat_apps_data_dir());
    snprintf(pkg, sizeof pkg, "%s/Come2Store.pkg", dir);
    mkdir(dir, 0777);
    int rc = net_get_file(url, pkg, NULL, NULL, &stop);
    log_info("[version] %s from GitHub to %s: %d", v, pkg, rc);
    if (rc) return;
    chmod(pkg, 0777);
    snprintf(version, sizeof version, "%s", v);
    ready = true;
}

static void* look_job(void* arg) {
    (void)arg;
    static char placed[256] = "?"; /* another address of the computer: the guard must get it too */
    if (strcmp(placed, base)) {
        snprintf(placed, sizeof placed, "%s", base);
        guard_fill();
        put_guard();
    }
    char url[320], dir[600], pkg[700], tmp[720], v[16] = "", md5[33] = "";
    long size = 0;
    snprintf(url, sizeof url, "%s/update.txt", base);
    char* t = net_get_text(url, 256);
    bool ok = t && sscanf(t, "%15s %ld %32s", v, &size, md5) == 3 && number(v) > 0 && size > 0 &&
              size < 200000000 && strlen(md5) == 32;
    free(t);
    checked = false;
    /* there is no computer here and never was: once per launch we ask GitHub */
    if (!ok && boot_alone() && boot_looked()) {
        static bool asked;
        if (!asked) {
            asked = true;
            look_github();
        }
        checked = true;
        return NULL;
    }
    if (!ok) return NULL; /* no network, or the computer sleeps: update_check will try again soon */
    checked = true;
    snprintf(dir, sizeof dir, "%s/pkg", plat_apps_data_dir());
    snprintf(pkg, sizeof pkg, "%s/Come2Store.pkg", dir);
    if (number(v) <= number(STORE_VERSION)) {
        /* already installed; the last two are old names: up to 1.25 and up to 1.21 */
        static const char* const NAMES[] = {"Come2Store", "Come2PS4", "Wrzutnia"};
        for (int i = 0; i < 3; i++) {
            snprintf(pkg, sizeof pkg, "%s/%s.pkg", dir, NAMES[i]);
            if (same(pkg, size, md5) && !unlink(pkg)) log_info("[version] cleaned up: %s", pkg);
        }
        return NULL;
    }
    if (!same(pkg, size, md5)) {
        mkdir(dir, 0777);
        snprintf(url, sizeof url, "%s/update.pkg", base);
        snprintf(tmp, sizeof tmp, "%s.new", pkg);
        unlink(tmp);
        int rc = net_get_file(url, tmp, NULL, NULL, NULL);
        if (rc || !same(tmp, size, md5) || rename(tmp, pkg)) {
            log_info("[version] could not download %s to %s (%d)", v, dir, rc);
            unlink(tmp);
            checked = false; /* broken network: once more */
            return NULL;
        }
        chmod(pkg, 0777);
    }
    if (ready && !strcmp(version, v)) return NULL;
    log_info("[version] %s waits in %s", v, pkg);
    snprintf(version, sizeof version, "%s", v);
    ready = true;
    return NULL;
}

static void* run(void* arg) {
    look_job(arg);
    if (checked) next_look = plat_now() + 120;
    looking = false;
    return NULL;
}

/* call every frame: asks every 20 seconds until the server answers, then every 2 minutes and right after
   coming back from the PS4 menu. The store can run all day, so one question at the start is not enough. */
void update_check(void) {
    pthread_t th;
    double t = plat_now();
    static bool was_away;
    if (was_away && !net_paused) next_look = next_look > 0 ? 0.001 : 0;
    was_away = net_paused;
    if (looking || net_paused || t < next_look) return;
    if (next_look == 0) guard_check();
    next_look = t + 20;
    looking = true;
    snprintf(base, sizeof base, "%s", settings.cdn);
    if (thread_start(&th, run, NULL) == 0)
        pthread_detach(th);
    else
        looking = false;
}

const char* update_ready(void) { return ready ? version : NULL; }
