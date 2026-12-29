/* Started from the file of the same name in PS4-Store by LightningMods
   (https://github.com/LightningMods/PS4-Store), GPL v3; most of it is new. */
#include "boot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "catalog.h"
#include "ini.h"
#include "lang.h"
#include "log.h"
#include "md5.h"
#include "net.h"
#include "plat.h"
#include "prefs.h"
#include "solo.h"
#include "thread.h"

#define POLL_SECONDS 6

settings_t settings;

static volatile boot_state_t state = BOOT_RUNNING;
/* reached: the server answers, and still there is no list */
static volatile bool offline, changed, reached;
/* seek: look for the server now; looked: we have already searched */
static volatile bool searching, seek, looked;
static volatile bool solo, alone;
static char found[256];
/* grows with every boot_start: an old result of checking does not count */
static volatile unsigned generation;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static char shown_hash[33]; /* the list visible on the screen now */

static int on_ini(void* user, const char* section, const char* name, const char* value, int lineno) {
    (void)section, (void)lineno;
    if (!strcasecmp(name, "LANG")) snprintf(settings.lang, sizeof settings.lang, "%.2s", value);
    if (!strcasecmp(name, "MUSIC")) settings.quiet = value[0] == '0';
    if (!strcasecmp(name, "CDN") && value[0]) snprintf(user, 256, "%s", value);
    return 1;
}

static void load_settings(void) {
    char path[600], url[256] = "";
    snprintf(settings.cdn, sizeof settings.cdn, "%s", DEFAULT_SERVER);
    snprintf(path, sizeof path, "%s/settings.ini", plat_data_dir());
    if (access(path, R_OK) == 0) ini_parse(path, on_ini, url);
    if (url[0] && !server_check(url, sizeof url)) snprintf(settings.cdn, sizeof settings.cdn, "%s", url);
    /* come2store.ini on a USB drive changes the address for good (in case it cannot be typed with the pad) */
    for (int u = 0; u < 8; u++) {
        snprintf(path, sizeof path, "/mnt/usb%d/come2store.ini", u);
        url[0] = 0;
        if (access(path, R_OK) != 0) continue;
        ini_parse(path, on_ini, url);
        if (url[0] && !server_check(url, sizeof url)) {
            snprintf(settings.cdn, sizeof settings.cdn, "%s", url);
            prefs_save();
            break;
        }
    }
    const char* env = getenv("STORE_CDN");
    if (env) snprintf(settings.cdn, sizeof settings.cdn, "%s", env);
    lang_set(settings.lang);
    log_info("[boot] server %s, language %s", settings.cdn, lang_code());
}

bool md5_file_hex(const char* path, char out[33]) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    MD5_CTX ctx;
    MD5_Init(&ctx);
    unsigned char buf[16384], dig[16];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) MD5_Update(&ctx, buf, n);
    fclose(f);
    MD5_Final(dig, &ctx);
    for (int i = 0; i < 16; i++) sprintf(out + i * 2, "%02x", dig[i]);
    return true;
}

/* {"hash":"<md5>"} */
static bool remote_hash(const char* base, char out[33]) {
    char url[400];
    snprintf(url, sizeof url, "%s/api.php?db_check_hash=true", base);
    char* body = net_get_text(url, 4096);
    if (!body) return false;
    char* h = strstr(body, "\"hash\"");
    bool ok = false;
    if (h && (h = strchr(h + 6, ':')) && (h = strchr(h, '"'))) {
        h++;
        int i = 0;
        while (h[i] && h[i] != '"' && i < 32) {
            out[i] = h[i];
            i++;
        }
        out[i] = 0;
        ok = i == 32;
    }
    free(body);
    return ok;
}

/* The router may have given the computer another address, or we do not know it yet: we search the whole
 * network */
static bool find_server(void) {
    char url[256];
    searching = true;
    bool ok = net_find(url, sizeof url);
    searching = false;
    if (!ok || !strcmp(url, settings.cdn)) return false;
    pthread_mutex_lock(&mu);
    snprintf(settings.cdn, sizeof settings.cdn, "%s", url);
    snprintf(found, sizeof found, "%s", url);
    pthread_mutex_unlock(&mu);
    prefs_save();
    return true;
}

const char* boot_found(void) {
    static char out[256];
    pthread_mutex_lock(&mu);
    snprintf(out, sizeof out, "%s", found);
    found[0] = 0;
    pthread_mutex_unlock(&mu);
    return out[0] ? out : NULL;
}

bool boot_solo(void) { return solo; }

bool boot_alone(void) { return solo && alone; }

bool boot_looked(void) { return looked; }

bool boot_searching(void) { return searching; }

static void* run(void* arg) {
    (void)arg;
    char base[256], db[600], url[400], remote[33] = "", local[33] = "";
    snprintf(base, sizeof base, "%s", settings.cdn);
    snprintf(db, sizeof db, "%s/store.db", plat_data_dir());
    bool have = md5_file_hex(db, local), fresh = false, answer = remote_hash(base, remote);
    int rc = 0;
    /* nobody has to wait: we show the GitHub list right away and look for the server in the background
     * (watch_server) */
    bool no_pc = !answer;
    if (answer) {
        fresh = have && !strcasecmp(remote, local);
        if (!fresh) {
            snprintf(url, sizeof url, "%s/store.db", base);
            if ((rc = net_get_file(url, db, NULL, NULL, NULL)) == 0) fresh = have = md5_file_hex(db, local);
        }
    }
    catalog_begin();
    int n = have ? catalog_add(db, 0) : -1;
    alone = n < 0;
    if (no_pc) n = solo_catalog();
    solo = no_pc;
    if (n < 0) {
        log_warn("[boot] no list: server %s, download %d, file %s", answer ? "answers" : "silent", rc,
                 have ? "damaged" : "not saved");
        if (have) unlink(db);
        reached = answer;
        state = BOOT_FAILED;
        return NULL;
    }
    pthread_mutex_lock(&mu);
    memcpy(shown_hash, local, sizeof shown_hash);
    pthread_mutex_unlock(&mu);
    offline = !fresh;
    state = BOOT_READY;
    seek = no_pc;
    return NULL;
}

static void* watch_server(void* arg) {
    (void)arg;
    for (;;) {
        for (int i = 0; i < POLL_SECONDS * 10 && !seek; i++) usleep(100000);
        if (state == BOOT_RUNNING) continue;
        unsigned gen = generation;
        char base[256], h[33] = "", mine[33];
        snprintf(base, sizeof base, "%s", settings.cdn);
        bool up = remote_hash(base, h);
        /* silence this many times in a row; every minute we check whether the computer has another address */
        static int silent;
        silent = up ? 0 : silent + 1;
        /* without a computer we ask less often, every 10 minutes */
        bool look = !up && !net_paused && (seek || silent % (alone ? 100 : 10) == 5);
        seek = false;
        bool hit = look && find_server();
        if (look) looked = true;
        if (up) looked = true;
        if (hit) {
            snprintf(base, sizeof base, "%s", settings.cdn);
            up = remote_hash(base, h);
        }
        pthread_mutex_lock(&mu);
        memcpy(mine, shown_hash, sizeof mine);
        if (gen == generation) {
            if (state == BOOT_READY) offline = !up;
            if (up && (state == BOOT_FAILED || solo || strcasecmp(h, mine))) changed = true;
        }
        pthread_mutex_unlock(&mu);
    }
    return NULL;
}

void boot_start(void) {
    static bool polling;
    pthread_t th;
    pthread_mutex_lock(&mu);
    generation++;
    state = BOOT_RUNNING;
    changed = false;
    load_settings();
    pthread_mutex_unlock(&mu);
    if (thread_start(&th, run, NULL) == 0)
        pthread_detach(th);
    else
        state = BOOT_FAILED;
    if (!polling && thread_start(&th, watch_server, NULL) == 0) {
        pthread_detach(th);
        polling = true;
    }
}

boot_state_t boot_state(void) { return state; }

bool boot_offline(void) { return offline; }

bool boot_reached(void) { return reached; }

bool boot_changed(void) { return changed; }
