/* From PS4-Store by LightningMods (https://github.com/LightningMods/PS4-Store), GPL v3. Changed for
 * Come2Store. */
#include "thread.h"
#include "tasks.h"
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "boot.h"
#include "catalog.h"
#include "lang.h"
#include "log.h"
#include "net.h"
#include "plat.h"
#include "solo.h"

/* A package straight from GitHub. The file address expires after a few minutes, so after a broken network we
 * ask for a new one and go on. */
static int from_github(const char* repo, const char* dst, progress_fn cb, void* user, volatile int* cancel) {
    char url[2048], tag[64];
    int r = 0;
    for (int i = 0; i < 6 && !*cancel; i++) {
        uint64_t had = net_kept(dst);
        if (!(r = solo_find(repo, NULL, url, sizeof url, tag, sizeof tag, cancel)))
            r = net_get_big(url, dst, cb, user, cancel);
        if (r == 0 || r == 404 || r == -23) break; /* -23: cannot be written */
        if (net_kept(dst) > had) i = 0;            /* moving forward */
        for (int s = 0; s < 30 && !*cancel; s++) usleep(100000);
    }
    return r;
}

/* removing from the console: the app's number or -1, the result and a sign that the thread has finished */
static volatile int rm_app = -1, rm_rc;
static volatile bool rm_done;

#define MAX_PARALLEL \
    1 /* one after another: several at once only get in each other's way on the console's disk */

typedef struct {
    volatile tstate_t state;
    volatile float progress;
    volatile uint64_t done, total;
    volatile float speed;
    volatile int cancel;
    double finished_at;
    double last_t;
    uint64_t last_bytes;
    char error[96];
    uint64_t kept;
    bool space_checked, tight;
    int installed; /* -1 unknown, 0, 1 */
    pthread_t th;
    bool joinable;
    /* the thread still works. After Stop the screen does not wait for it: a question to a silent network can
     * take a while to give up */
    volatile bool alive;
} task_t;

static task_t* tasks;
static int ntasks;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

/* "Is it installed?" is answered by the system installer. While it installs something it can stay silent for
 * very long, so we ask in our own thread: the screen never waits for it. The thread has its own copies of the
 * title ids, because it may outlive the list. */
typedef struct {
    int n;
    unsigned gen;
    char (*tid)[16];
} check_t;

static volatile unsigned check_gen;
static volatile int check_left;

static void* check_installed(void* arg) {
    check_t* c = arg;
    double t0 = plat_now();
    for (int i = 0; i < c->n && c->gen == check_gen; i++) {
        int have = plat_app_installed(c->tid[i]) ? 1 : 0;
        pthread_mutex_lock(&mu);
        if (c->gen == check_gen) {
            if (tasks[i].installed < 0) tasks[i].installed = have;
            check_left--;
        }
        pthread_mutex_unlock(&mu);
    }
    log_info("[task] checked what is installed: %.1f s", plat_now() - t0);
    free(c->tid);
    free(c);
    return NULL;
}

static void check_start(int n) {
    pthread_t th;
    check_t* c = calloc(1, sizeof *c);
    char(*tid)[16] = calloc((size_t)n + 1, sizeof *tid);
    if (!c || !tid) {
        free(c);
        free(tid);
        return;
    }
    for (int i = 0; i < n; i++) snprintf(tid[i], sizeof tid[i], "%s", catalog.apps[i].tid);
    c->n = n;
    c->tid = tid;
    c->gen = check_gen;
    check_left = n;
    if (thread_start(&th, check_installed, c) == 0)
        pthread_detach(th);
    else {
        free(tid);
        free(c);
        check_left = 0;
    }
}

int tasks_unchecked(void) { return check_left; }

static void dst_path(int i, char* out, size_t n) {
    snprintf(out, n, "%s/%s.pkg", plat_temp_dir(), catalog.apps[i].tid);
}

/* what is left of an interrupted download. Nobody would finish leftovers of things no longer in the store:
 * delete */
static void find_kept(void) {
    char p[700];
    for (int i = 0; i < ntasks; i++) {
        dst_path(i, p, sizeof p);
        tasks[i].kept = net_kept(p);
        if (tasks[i].kept)
            log_info("[task] %s: unfinished, have %.0f MB", catalog.apps[i].tid, tasks[i].kept / 1048576.0);
    }
    /* the list is incomplete: it may be a game we will finish downloading from the computer */
    if (boot_solo()) return;
    DIR* d = opendir(plat_temp_dir());
    for (struct dirent* e; d && (e = readdir(d));) {
        char* end = strstr(e->d_name, ".pkg.part");
        bool known = false;
        if (!end) continue;
        for (int i = 0; i < ntasks && !known; i++)
            known = strlen(catalog.apps[i].tid) == (size_t)(end - e->d_name) &&
                    !strncmp(catalog.apps[i].tid, e->d_name, (size_t)(end - e->d_name));
        if (known) continue;
        snprintf(p, sizeof p, "%s/%s", plat_temp_dir(), e->d_name);
        unlink(p);
        log_info("[task] cleaning up %s", e->d_name);
    }
    if (d) closedir(d);
}

void tasks_forget(int i) {
    char p[700];
    if (i < 0 || i >= ntasks || tasks[i].state == T_DOWNLOADING || tasks[i].state == T_QUEUED) return;
    dst_path(i, p, sizeof p);
    net_forget(p);
    tasks[i].kept = 0;
}

int tasks_kept(void) {
    for (int i = 0; i < ntasks; i++)
        if (tasks[i].kept && tasks[i].state == T_IDLE) return i;
    return -1;
}

void tasks_init(int n) {
    tasks = calloc(n, sizeof(task_t));
    ntasks = n;
    for (int i = 0; i < n; i++) tasks[i].installed = -1;
    mkdir(plat_temp_dir(), 0777);
    find_kept();
    check_start(n);
}

static void on_dl(void* user, uint64_t done, uint64_t total) {
    task_t* t = user;
    double now = plat_now();
    t->done = done;
    t->total = total;
    t->progress = total ? (float)((double)done / total) : 0;
    if (total && !t->space_checked) { /* better to say it right away than after two hours */
        uint64_t room;
        t->space_checked = true;
        if (plat_space(plat_temp_dir(), &room, NULL)) {
            log_info("[task] need %.0f MB, free %.0f MB", (total - done) / 1048576.0, room / 1048576.0);
            if (total - done > room && !t->cancel) t->cancel = 2;
            /* the installer copies the package, so for a while it takes the space twice */
            t->tight = total - done + total > room;
        }
    }
    if (t->last_t == 0) {
        t->last_t = now;
        t->last_bytes = done;
    }
    double dt = now - t->last_t;
    if (dt >= 0.5) {
        float inst = (float)((done - t->last_bytes) / dt);
        t->speed = t->speed ? t->speed * 0.7f + inst * 0.3f : inst;
        t->last_t = now;
        t->last_bytes = done;
    }
}

static void on_install(void* user, uint64_t done, uint64_t total) {
    task_t* t = user;
    t->progress = total ? (float)((double)done / total) : 0;
}

/* the thread changes the state only when nobody has pressed Stop in the meantime */
static bool step(task_t* t, tstate_t s) {
    pthread_mutex_lock(&mu);
    bool ok = t->cancel != 1;
    if (ok) {
        t->finished_at = plat_now();
        t->state = s;
    }
    pthread_mutex_unlock(&mu);
    return ok;
}

static void work(int i) {
    task_t* t = &tasks[i];
    const app_t* a = &catalog.apps[i];
    char dst[700];
    dst_path(i, dst, sizeof dst);

    t->last_t = 0;
    t->space_checked = t->tight = false;
    double t0 = plat_now();
    log_info("[task] %s: downloading %s", a->tid, a->package_url);
    bool github = !strncmp(a->package_url, SOLO_URL, strlen(SOLO_URL));
    int r;
#if !defined(__ORBIS__)
    /* the preview build fakes the transfer unless asked to really download */
    if (!getenv("STORE_REAL_DOWNLOADS")) {
        uint64_t total = 48ull << 20;
        for (uint64_t d = 0; d <= total && !t->cancel; d += total / 120) {
            on_dl(t, d, total);
            usleep(25000);
        }
        r = t->cancel ? -42 : 0;
        if (!r) {
            FILE* f = fopen(dst, "wb");
            if (f) fclose(f);
        }
    } else
#endif
        r = github ? from_github(a->package_url + strlen(SOLO_URL), dst, on_dl, t, &t->cancel)
                   : net_get_big(a->package_url, dst, on_dl, t, &t->cancel);

    double t1 = plat_now();
    log_info("[task] %s: %.0f MB in %.0f s, %.1f MB/s", a->tid, t->done / 1048576.0, t1 - t0,
             t1 > t0 ? t->done / 1048576.0 / (t1 - t0) : 0);
    t->kept = net_kept(dst);
    if (t->cancel == 2) {
        char need[24];
        snprintf(need, sizeof need, "%.1f", t->total / 1073741824.0);
        lang_num(need);
        for (char* c = need; *c; c++)
            if (*c == '.') *c = ',';
        snprintf(t->error, sizeof t->error, tr("Not enough space on the PS4. This needs %s GB."), need);
        step(t, T_FAILED);
        return;
    }
    if (t->cancel) {
        /* also what an earlier download left, when Stop came before this one began */
        unlink(dst);
        net_forget(dst);
        t->kept = 0;
        return;
    }
    if (r != 0) {
        if (github && r != -23)
            snprintf(t->error, sizeof t->error,
                     tr(r > 0 ? "GitHub answered with error %d" : "PS4 can't connect to GitHub (%d)"),
                     r > 0 ? r : -r);
        else
            snprintf(t->error, sizeof t->error,
                     tr(r > 0      ? "The PC answered with error %d"
                        : r == -23 ? "No space left on the disk (%d)"
                                   : "Connection lost (%d)"),
                     r > 0 ? r : -r);
        step(t, T_FAILED);
        return;
    }

    /* do not start installing while nobody is looking */
    while (net_paused && !t->cancel) usleep(100000);
    t->progress = 0;
    if (!step(t, T_INSTALLING)) {
        unlink(dst);
        return;
    }
    log_info("[task] %s: installing", a->tid);
    r = plat_install_pkg(dst, a->tid, a->name, on_install, t);
    log_info("[task] %s: installed in %.0f s", a->tid, plat_now() - t1);
    if (r != 0) {
        const char* why = plat_error_text(r);
        if (why)
            snprintf(t->error, sizeof t->error, "%s", why);
        else
            snprintf(t->error, sizeof t->error, tr("Install failed (0x%08X)"), (unsigned)r);
        step(t, T_FAILED);
    } else {
        t->installed = 1;
        t->progress = 1;
        step(t, T_DONE);
    }
}

static void* job(void* arg) {
    int i = (int)(intptr_t)arg;
    work(i);
    tasks[i].alive = false; /* the last touch: from now on the task may start again */
    return NULL;
}

void tasks_start(int i) {
    if (i < 0 || i >= ntasks) return;
    task_t* t = &tasks[i];
    if (t->state == T_QUEUED || t->state == T_DOWNLOADING || t->state == T_INSTALLING) return;
    /* the rest in tasks_update: a thread that is just stopping must finish first */
    t->state = T_QUEUED;
}

void tasks_cancel(int i) {
    if (i < 0 || i >= ntasks) return;
    task_t* t = &tasks[i];
    pthread_mutex_lock(&mu);
    if (t->state == T_DOWNLOADING) t->cancel = 1;
    if (t->state == T_DOWNLOADING || t->state == T_QUEUED) {
        log_info("[task] %s: stopped by the user", catalog.apps[i].tid);
        t->state = T_CANCELLED;
        t->finished_at = plat_now();
        t->kept = 0;
    }
    pthread_mutex_unlock(&mu);
}

bool tasks_ending(void) {
    for (int i = 0; i < ntasks; i++)
        if (tasks[i].alive && tasks[i].cancel == 1) return true;
    return false;
}

task_view_t tasks_get(int i) {
    task_view_t v = {0};
    if (i < 0 || i >= ntasks) return v;
    task_t* t = &tasks[i];
    v.state = t->state;
    v.progress = t->progress;
    v.done = t->done;
    v.total = t->total;
    v.speed = t->speed;
    v.finished_at = t->finished_at;
    v.kept = t->kept;
    v.tight = t->tight;
    memcpy(v.error, t->error, sizeof v.error);
    return v;
}

int tasks_active(void) {
    int n = 0;
    for (int i = 0; i < ntasks; i++)
        if (tasks[i].state == T_DOWNLOADING || tasks[i].state == T_INSTALLING || tasks[i].state == T_QUEUED)
            n++;
    return n + (rm_app >= 0);
}

static void* remove_job(void* arg) {
    char* tid = arg;
    rm_rc = plat_uninstall(tid);
    free(tid);
    rm_done = true;
    return NULL;
}

bool tasks_remove(int i) {
    pthread_t th;
    if (i < 0 || i >= ntasks || rm_app >= 0 || tasks_active() || tasks[i].installed != 1) return false;
    char* tid = strdup(catalog.apps[i].tid);
    if (!tid) return false;
    rm_done = false;
    rm_app = i;
    if (thread_start(&th, remove_job, tid) != 0) {
        free(tid);
        rm_app = -1;
        return false;
    }
    pthread_detach(th);
    return true;
}

int tasks_removing(void) { return rm_app; }

bool tasks_removed(int* app, int* rc) {
    if (rm_app < 0 || !rm_done) return false;
    *app = rm_app;
    *rc = rm_rc;
    if (rm_rc == 0) {
        tasks[rm_app].installed = 0;
        tasks[rm_app].state = T_IDLE;
    }
    rm_app = -1;
    return true;
}

bool tasks_known(int i) { return i >= 0 && i < ntasks && tasks[i].installed >= 0; }

int tasks_find(tstate_t s) {
    for (int i = 0; i < ntasks; i++)
        if (tasks[i].state == s) return i;
    return -1;
}

bool tasks_installed(int i) {
    if (i < 0 || i >= ntasks) return false;
    return tasks[i].installed == 1;
}

void tasks_update(double now) {
    (void)now;
    int running = 0;
    for (int i = 0; i < ntasks; i++)
        if (tasks[i].alive) running++;
    for (int i = 0; i < ntasks && running < MAX_PARALLEL && rm_app < 0; i++) {
        task_t* t = &tasks[i];
        if (t->state != T_QUEUED) continue;
        /* it has already finished, so this does not wait */
        if (t->joinable) {
            pthread_join(t->th, NULL);
            t->joinable = false;
        }
        t->cancel = 0;
        t->progress = t->speed = 0;
        t->done = t->total = 0;
        t->error[0] = 0;
        t->state = T_DOWNLOADING;
        t->alive = true;
        if (thread_start(&t->th, job, (void*)(intptr_t)i) == 0) {
            t->joinable = true;
            running++;
        } else {
            t->alive = false;
            snprintf(t->error, sizeof t->error, "Couldn't start");
            t->state = T_FAILED;
            t->finished_at = now;
        }
    }
}

void tasks_shutdown(void) {
    for (int i = 0; i < ntasks; i++) tasks[i].cancel = 1;
    for (int i = 0; i < ntasks; i++)
        if (tasks[i].joinable && tasks[i].state != T_INSTALLING) pthread_join(tasks[i].th, NULL);
    pthread_mutex_lock(&mu);
    check_gen++;
    check_left = 0;
    free(tasks);
    tasks = NULL;
    ntasks = 0;
    pthread_mutex_unlock(&mu);
}
