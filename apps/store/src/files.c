/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include "files.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "boot.h"
#include "lang.h"
#include "log.h"
#include "net.h"
#include "plat.h"
#include "thread.h"

/*
 * Paths from the server are virtual: /data/... and /usb0/... to /usb7/...
 * Only place() turns them into real ones. There is no other way in, so the system folders are out of reach.
 */
#define PATH_N 900
#define DEEP 40 /* this many folders inside a folder; deeper means an error on the disk */
#define MAX_ROWS 3000
#define COPY_BUF (1u << 20)

typedef struct {
    char id[24];
    volatile uint64_t done, total;
    volatile int cancel;
    volatile bool end;
    char err[200]; /* empty: it worked */
    int code;      /* errno when the system refused */
} job_t;

typedef struct {
    char* p;
    size_t n, cap;
} text_t;

static char base[256];
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; /* one long job at a time */
/* now_job lives on the thread's stack, so read it only under this lock */
static pthread_mutex_t info_mu = PTHREAD_MUTEX_INITIALIZER;
static job_t* volatile now_job;

/* ------------------------------------------------------------------ small things */

static void set_now(job_t* j) {
    pthread_mutex_lock(&info_mu);
    now_job = j;
    pthread_mutex_unlock(&info_mu);
}

static void add(text_t* t, const char* s) {
    size_t k = strlen(s);
    if (t->n + k + 1 > t->cap) {
        size_t cap = (t->cap ? t->cap : 4096) * 2 + k;
        char* p = realloc(t->p, cap);
        if (!p) return;
        t->p = p;
        t->cap = cap;
    }
    memcpy(t->p + t->n, s, k + 1);
    t->n += k;
}

static bool fail(job_t* j, const char* what) {
    if (!j->err[0]) snprintf(j->err, sizeof j->err, "%s", what);
    return false;
}

static bool fail_errno(job_t* j, int e) {
    char t[120];
    const char* s = e == ENOSPC                 ? "No space left on the drive"
                    : e == EACCES || e == EPERM ? "The PS4 doesn't allow this"
                    : e == ENOENT               ? "This file is gone"
                    : e == EEXIST               ? "This name is already taken there"
                    : e == EROFS                ? "This drive is read-only"
                    : e == ENAMETOOLONG         ? "The name is too long"
                                                : NULL;
    if (!s) {
        snprintf(t, sizeof t, "PS4 error: %s", strerror(e));
        s = t;
    }
    if (!j->err[0]) j->code = e;
    return fail(j, s);
}

/* virtual path -> real one. Rejects "..", strange characters and links (symlinks) that could lead outside the
 * allowed folder */
static bool place(job_t* j, const char* v, char* out) {
    char root[600];
    const char* rest;
    if (!strncmp(v, "/data", 5)) {
        snprintf(root, sizeof root, "%s", plat_apps_data_dir());
        rest = v + 5;
    } else if (!strncmp(v, "/usb", 4) && v[4] >= '0' && v[4] <= '7') {
        if (!plat_usb_dir(v[4] - '0', root, sizeof root)) return fail(j, "This USB drive is gone");
        rest = v + 5;
    } else
        return fail(j, "This location is off limits");
    if (*rest && *rest != '/') return fail(j, "This location is off limits");
    size_t n = strlen(root);
    if (n + strlen(rest) + 1 > PATH_N) return fail(j, "The path is too long");
    memcpy(out, root, n + 1);
    while (*rest) {
        const char* a = rest + 1;
        size_t k = strcspn(a, "/");
        if (!k || (k == 1 && a[0] == '.') || (k == 2 && a[0] == '.' && a[1] == '.'))
            return fail(j, "Bad name");
        for (size_t i = 0; i < k; i++)
            if ((unsigned char)a[i] < 32) return fail(j, "Bad name");
        struct stat st;
        /* a folder on the way (not the last element) must not be a link */
        if (n > strlen(root) && !plat_lstat(out, &st) && S_ISLNK(st.st_mode))
            return fail(j, "This is a shortcut to another place. Leaving it alone.");
        out[n++] = '/';
        memcpy(out + n, a, k);
        n += k;
        out[n] = 0;
        rest = a + k;
    }
    return true;
}

/* these folders cannot be removed or renamed: without them GoldHEN stops working */
static bool locked(const char* v) {
    static const char* const KEEP[] = {"/data", "/data/GoldHEN", "/data/payloads"};
    for (size_t i = 0; i < sizeof KEEP / sizeof *KEEP; i++)
        if (!strcasecmp(v, KEEP[i])) return true;
    return !strncmp(v, "/usb", 4) && !v[5];
}

/* names from the folder into memory: only then we touch the files, because deleting while reading loses
 * entries */
static char** names(const char* dir, int* count) {
    DIR* d = opendir(dir);
    char** l = NULL;
    int n = 0, cap = 0;
    *count = 0;
    if (!d) return NULL;
    errno = 0;
    for (struct dirent* e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (n == cap) {
            char** m = realloc(l, (size_t)(cap = cap ? cap * 2 : 64) * sizeof *l);
            if (!m) break;
            l = m;
        }
        if (!(l[n] = strdup(e->d_name))) break;
        n++;
    }
    closedir(d);
    *count = n;
    return l ? l : calloc(1, sizeof *l);
}

static void names_free(char** l, int n) {
    for (int i = 0; l && i < n; i++) free(l[i]);
    free(l);
}

typedef bool (*visit_t)(job_t* j, const char* path, const struct stat* st, int depth);

/* calls fn for every thing in the folder */
static bool each(job_t* j, const char* dir, int depth, visit_t fn) {
    int n;
    char** l = names(dir, &n);
    if (!l) return fail_errno(j, errno);
    bool ok = depth < DEEP || fail(j, "Too many nested folders");
    for (int i = 0; ok && i < n; i++) {
        char p[PATH_N + 300];
        struct stat st;
        if (snprintf(p, sizeof p, "%s/%s", dir, l[i]) >= (int)sizeof p)
            ok = fail(j, "The path is too long");
        else if (plat_lstat(p, &st))
            ok = fail_errno(j, errno);
        else if (j->cancel)
            ok = fail(j, "Stopped");
        else
            ok = fn(j, p, &st, depth);
    }
    names_free(l, n);
    return ok;
}

static bool count_files(job_t* j, const char* p, const struct stat* st, int depth) {
    if (S_ISDIR(st->st_mode)) {
        j->total++;
        return each(j, p, depth + 1, count_files);
    }
    j->total++;
    return true;
}

static bool count_bytes(job_t* j, const char* p, const struct stat* st, int depth) {
    if (S_ISDIR(st->st_mode)) return each(j, p, depth + 1, count_bytes);
    j->total += S_ISREG(st->st_mode) ? (uint64_t)st->st_size : 0;
    return true;
}

static bool wipe(job_t* j, const char* p, const struct stat* st, int depth) {
    if (S_ISDIR(st->st_mode)) {
        if (!each(j, p, depth + 1, wipe)) return false;
        if (rmdir(p)) return fail_errno(j, errno);
    } else if (unlink(p))
        return fail_errno(j, errno); /* a link disappears by itself, its target stays */
    j->done++;
    return true;
}

static bool copy_file(job_t* j, const char* from, const char* to) {
    char part[PATH_N + 310];
    snprintf(part, sizeof part, "%s.part", to);
    FILE *in = fopen(from, "rb"), *out = in ? fopen(part, "wb") : NULL;
    char* buf = out ? malloc(COPY_BUF) : NULL;
    bool ok = buf != NULL || fail_errno(j, errno);
    size_t n;
    if (out) setvbuf(out, NULL, _IONBF, 0);
    while (ok && (n = fread(buf, 1, COPY_BUF, in)) > 0) {
        /* someone left to the PS4 menu: wait, do not write to the disk */
        while (net_paused && !j->cancel) usleep(100000);
        if (j->cancel)
            ok = fail(j, "Stopped");
        else if (fwrite(buf, 1, n, out) != n)
            ok = fail_errno(j, errno ? errno : ENOSPC);
        else
            j->done += n;
    }
    if (ok && ferror(in)) ok = fail(j, "Can't read the file. The drive may be damaged.");
    if (out && fclose(out) && ok) ok = fail_errno(j, errno ? errno : ENOSPC);
    if (in) fclose(in);
    free(buf);
    if (ok && rename(part, to)) ok = fail_errno(j, errno);
    if (ok)
        chmod(to, 0777);
    else if (out)
        unlink(part);
    return ok;
}

static const char *copy_from, *copy_to; /* one long job at a time, so two variables are enough */

static bool copy_one(job_t* j, const char* p, const struct stat* st, int depth) {
    char to[PATH_N + 300];
    if (snprintf(to, sizeof to, "%s%s", copy_to, p + strlen(copy_from)) >= (int)sizeof to)
        return fail(j, "The path is too long");
    if (S_ISREG(st->st_mode)) return copy_file(j, p, to);
    if (!S_ISDIR(st->st_mode)) return true;
    if (mkdir(to, 0777)) return fail_errno(j, errno);
    chmod(to, 0777);
    return each(j, p, depth + 1, copy_one);
}

/* the folders leading to a file. We create only the missing ones, after place() has checked the path */
static void parents(void* arg) {
    char p[PATH_N];
    snprintf(p, sizeof p, "%s", (const char*)arg);
    for (char* s = p + 1; (s = strchr(s, '/')); s++) {
        *s = 0;
        if (access(p, F_OK) && !mkdir(p, 0777)) chmod(p, 0777);
        *s = '/';
    }
}

/* ------------------------------------------------------------------ short tasks */

typedef struct {
    job_t* j;
    const char *a, *b;
    int err;
} small_t;

static void do_mkdir(void* x) {
    small_t* s = x;
    s->err = mkdir(s->a, 0777) ? errno : (chmod(s->a, 0777), 0);
}

static void do_rename(void* x) {
    small_t* s = x;
    s->err = rename(s->a, s->b) ? errno : 0;
}

static void do_wipe(void* x) {
    small_t* s = x;
    struct stat st;
    s->j->code = 0;
    s->j->err[0] = 0;
    if (plat_lstat(s->a, &st))
        fail_errno(s->j, errno);
    else if (wipe(s->j, s->a, &st, 0) && !plat_lstat(s->a, &st))
        fail_errno(s->j, EACCES); /* "it worked", and the file is still there */
    s->err = s->j->code;
}

/* first the ordinary way; only when the console refuses, with system permissions from GoldHEN */
static int with_rights(void (*fn)(void*), small_t* s) {
    fn(s);
    int e = s->err;
    if (e && e != ENOENT && e != EEXIST && e != ENOSPC && e != EXDEV && e != ENOTEMPTY) {
        bool in = plat_as_root(fn, s);
        log_info("[files] refused %d (%s), with system permissions: %s", e, strerror(e),
                 !in      ? "GoldHEN did not give them"
                 : s->err ? strerror(s->err)
                          : "ok");
    }
    return s->err;
}

static void list_places(text_t* out) {
    for (int i = -1; i < 8; i++) { /* instead of size and date: free and total space */
        char p[600], row[100], name[12] = "/data";
        uint64_t room = 0, all = 0;
        if (i >= 0) {
            if (!plat_usb_dir(i, p, sizeof p)) continue;
            snprintf(name, sizeof name, "/usb%d", i);
        } else
            snprintf(p, sizeof p, "%s", plat_apps_data_dir());
        if (!plat_space(p, &room, &all)) room = all = 0;
        snprintf(row, sizeof row, "d\t%llu\t%llu\t%s\n", (unsigned long long)room, (unsigned long long)all,
                 name);
        add(out, row);
    }
}

static void list_folder(job_t* j, const char* dir, text_t* out) {
    int n, shown = 0;
    struct stat self;
    if (!plat_lstat(dir, &self) && S_ISLNK(self.st_mode)) {
        fail(j, "This is a shortcut to another place. Leaving it alone.");
        return;
    }
    char** l = names(dir, &n);
    if (!l) {
        fail_errno(j, errno);
        return;
    }
    for (int i = 0; i < n && shown < MAX_ROWS; i++) {
        char p[PATH_N + 300], row[400];
        struct stat st;
        if (strpbrk(l[i], "\t\n\r")) continue;
        if (snprintf(p, sizeof p, "%s/%s", dir, l[i]) >= (int)sizeof p || plat_lstat(p, &st) ||
            S_ISLNK(st.st_mode))
            continue;
        snprintf(row, sizeof row, "%c\t%llu\t%lld\t%s\n", S_ISDIR(st.st_mode) ? 'd' : 'f',
                 S_ISDIR(st.st_mode) ? 0ull : (unsigned long long)st.st_size, (long long)st.st_mtime, l[i]);
        add(out, row);
        shown++;
    }
    if (n > shown && shown == MAX_ROWS) add(out, "more\t0\t0\t\n");
    names_free(l, n);
}

/* ------------------------------------------------------------------ long jobs */

static void on_bytes(void* user, uint64_t done, uint64_t total) {
    job_t* j = user;
    j->done = done;
    if (total) j->total = total;
}

static void put_here(job_t* j, const char* v, const char* size, const char* url, const char* replace) {
    char to[PATH_N], full[700];
    struct stat st;
    if (!place(j, v, to)) return;
    j->total = strtoull(size, NULL, 10);
    if (!plat_lstat(to, &st)) {
        if (!S_ISREG(st.st_mode))
            fail(j, "There is a folder with this name");
        else if (*replace != '1')
            fail(j, "This file is already there");
        if (j->err[0]) return;
    }
    parents(to);
    char* slash = strrchr(to, '/');
    *slash = 0;
    if (access(to, W_OK)) {
        *slash = '/';
        plat_as_root(parents, to);
        *slash = 0;
    }
    if (access(to, W_OK)) fail(j, "The PS4 doesn't allow writing here");
    *slash = '/';
    if (j->err[0]) return;
    snprintf(full, sizeof full, "%s%s", base, url);
    int r = net_get_file(full, to, on_bytes, j, &j->cancel);
    if (j->cancel)
        fail(j, "Stopped");
    else if (r == -23)
        fail(j, "No space left on the drive");
    else if (r <= -1000)
        fail(j, "Can't save a file with this name");
    else if (r)
        fail(j, "Lost connection to the PC");
    else if (stat(to, &st) || (uint64_t)st.st_size != j->total) {
        unlink(to);
        fail(j, "The file did not arrive complete");
    } else
        chmod(to, 0777);
}

/* ---- a folder as one .tar file; the server turns it into a .zip */

static FILE* tar_out;
static size_t tar_skip; /* this many characters of the path are cut off at the front */

static bool tar_put(job_t* j, const void* p, size_t n) {
    static const char zero[512];
    size_t pad = (512 - n % 512) % 512;
    return (fwrite(p, 1, n, tar_out) == n && fwrite(zero, 1, pad, tar_out) == pad) ||
           fail(j, "No space left on the PS4");
}

static bool tar_head(job_t* j, const char* name, uint64_t size, char type) {
    char h[512] = {0};
    size_t n = strlen(name);
    if (n > 99) { /* long names: an extra entry of type L (GNU) */
        if (!tar_head(j, "././@LongLink", n + 1, 'L') || !tar_put(j, name, n + 1)) return false;
        n = 99;
    }
    memcpy(h, name, n);
    memcpy(h + 100, "0000777\0000000000\0000000000", 23);
    if (size < 1ull << 33)
        snprintf(h + 124, 12, "%011llo", (unsigned long long)size);
    else { /* above 8 GB the size is written as bytes */
        h[124] = (char)0x80;
        for (int i = 0; i < 8; i++) h[135 - i] = (char)(size >> (8 * i));
    }
    memcpy(h + 136, "00000000000", 11);
    memset(h + 148, ' ', 8);
    h[156] = type;
    memcpy(h + 257, "ustar  ", 8);
    unsigned sum = 0;
    for (int i = 0; i < 512; i++) sum += (unsigned char)h[i];
    snprintf(h + 148, 8, "%06o", sum);
    return tar_put(j, h, 512);
}

static bool tar_one(job_t* j, const char* p, const struct stat* st, int depth) {
    char name[PATH_N + 300];
    snprintf(name, sizeof name, "%s%s", p + tar_skip, S_ISDIR(st->st_mode) ? "/" : "");
    if (S_ISDIR(st->st_mode)) return tar_head(j, name, 0, '5') && each(j, p, depth + 1, tar_one);
    if (!S_ISREG(st->st_mode)) return true;
    uint64_t left = (uint64_t)st->st_size;
    FILE* in = fopen(p, "rb");
    char* buf = in ? malloc(COPY_BUF) : NULL;
    bool ok = buf ? tar_head(j, name, left, '0') : fail_errno(j, errno);
    while (ok && left) {
        size_t n = left < COPY_BUF ? (size_t)left : COPY_BUF;
        while (net_paused && !j->cancel) usleep(100000);
        if (j->cancel)
            ok = fail(j, "Stopped");
        else if (fread(buf, 1, n, in) != n)
            ok = fail(j, "The file changed while copying. Close the app that uses it.");
        else {
            ok = tar_put(j, buf, n);
            left -= n;
            j->done += n;
        }
    }
    free(buf);
    if (in) fclose(in);
    return ok;
}

static void send_folder(job_t* j, const char* v, const char* url) {
    char from[PATH_N], tar[700], full[700];
    struct stat st;
    if (!place(j, v, from)) return;
    if (plat_lstat(from, &st) || !S_ISDIR(st.st_mode)) {
        fail(j, "This folder is gone");
        return;
    }
    if (!count_bytes(j, from, &st, 0)) return;
    uint64_t bytes = j->total, room;
    j->total = bytes * 2; /* half of the bar is packing, half is sending */
    snprintf(tar, sizeof tar, "%s/come2files.tar", plat_temp_dir());
    if (plat_space(plat_temp_dir(), &room, NULL) && room < bytes + (64u << 20))
        fail(j, "Not enough space on the PS4 to pack this folder");
    else if (!(tar_out = fopen(tar, "wb")))
        fail_errno(j, errno);
    else {
        char* slash = strrchr(from, '/');
        tar_skip = (size_t)(slash - from) + 1;
        setvbuf(tar_out, NULL, _IOFBF, 1 << 20);
        bool ok = tar_one(j, from, &st, 0);
        if (ok) { /* end of the archive: two empty blocks */
            char zero[1024] = {0};
            ok = fwrite(zero, 1, 1024, tar_out) == 1024;
        }
        if (fclose(tar_out) && ok) fail(j, "No space left on the PS4");
        snprintf(full, sizeof full, "%s%s", base, url);
        if (!j->err[0]) {
            j->done = 0;
            j->total = 0;
            int r = net_put_file(full, tar, on_bytes, j, &j->cancel);
            if (j->cancel)
                fail(j, "Stopped");
            else if (r == 507)
                fail(j, "No space left on the PC");
            else if (r != 200)
                fail(j, "Lost connection to the PC");
        }
        unlink(tar);
    }
}

static void send_back(job_t* j, const char* v, const char* url) {
    char from[PATH_N], full[700];
    struct stat st;
    if (!place(j, v, from)) return;
    if (plat_lstat(from, &st) || !S_ISREG(st.st_mode)) {
        fail(j, "Only regular files can be downloaded");
        return;
    }
    j->total = (uint64_t)st.st_size;
    snprintf(full, sizeof full, "%s%s", base, url);
    int r = net_put_file(full, from, on_bytes, j, &j->cancel);
    if (j->cancel)
        fail(j, "Stopped");
    else if (r == 507)
        fail(j, "No space left on the PC");
    else if (r != 200)
        fail(j, "Lost connection to the PC");
}

static void copy_here(job_t* j, const char* va, const char* vb) {
    char a[PATH_N], b[PATH_N];
    struct stat st, there;
    size_t n = strlen(va);
    if (!place(j, va, a) || !place(j, vb, b)) return;
    if (!strncasecmp(va, vb, n) && (!vb[n] || vb[n] == '/'))
        fail(j, "Can't copy a folder into itself");
    else if (plat_lstat(a, &st))
        fail_errno(j, errno);
    else if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))
        fail(j, "This can't be copied");
    else if (!plat_lstat(b, &there))
        fail(j, "This name is already taken there");
    if (j->err[0] || !count_bytes(j, a, &st, 0)) return;
    copy_from = a;
    copy_to = b;
    if (!copy_one(j, a, &st, 0) && !plat_lstat(b, &there)) { /* do not leave half of it */
        job_t quiet = {0};
        wipe(&quiet, b, &there, 0);
    }
}

static void delete_here(job_t* j, const char* v) {
    char p[PATH_N];
    struct stat st;
    if (locked(v)) {
        fail(j, "This can't be deleted or renamed: the PS4 or GoldHEN needs it.");
        return;
    }
    if (!place(j, v, p)) return;
    if (plat_lstat(p, &st)) {
        fail_errno(j, errno);
        return;
    }
    if (!count_files(j, p, &st, 0)) j->err[0] = 0; /* counting is only for the progress bar */
    small_t s = {j, p, NULL, 0};
    with_rights(do_wipe, &s);
}

/* within one disk it is only a rename; between disks a copy, and removal only after it */
static void move_here(job_t* j, const char* va, const char* vb) {
    char a[PATH_N], b[PATH_N];
    struct stat st;
    small_t s = {j, a, b, 0};
    size_t n = strlen(va);
    if (locked(va))
        fail(j, "This can't be moved: the PS4 or GoldHEN needs it.");
    else if (!strncasecmp(va, vb, n) && (!vb[n] || vb[n] == '/'))
        fail(j, "Can't move a folder into itself");
    if (j->err[0] || !place(j, va, a) || !place(j, vb, b)) return;
    if (!plat_lstat(b, &st)) {
        fail(j, "This name is already taken there");
        return;
    }
    if (with_rights(do_rename, &s) == 0) {
        j->done = j->total = 1;
        return;
    }
    if (s.err != EXDEV) {
        fail_errno(j, s.err);
        return;
    }
    copy_here(j, va, vb);
    if (!j->err[0]) delete_here(j, va);
}

/* every moment tells the server how much is done; the server may answer "stop" */
static void* report(void* arg) {
    job_t* j = arg;
    char url[320], body[64];
    snprintf(url, sizeof url, "%s/api/ps4/progress?id=%s", base, j->id);
    for (int i = 0; !j->end; i++) {
        if (i % 5 == 0) {
            int n = snprintf(body, sizeof body, "%llu %llu%s", (unsigned long long)j->done,
                             (unsigned long long)j->total, net_paused ? " pause" : "");
            char* t = net_ask(url, body, (size_t)n, 64);
            if (t && !strncmp(t, "stop", 4)) j->cancel = 1;
            free(t);
        }
        usleep(100000);
    }
    return NULL;
}

static void perform(job_t* j, char* arg[5], text_t* out) {
    const char* op = arg[0];
    char a[PATH_N], b[PATH_N];
    struct stat st;
    small_t s = {j, a, b, 0};
    if (!strcmp(op, "disks"))
        list_places(out);
    else if (!strcmp(op, "list")) {
        if (place(j, arg[1], a)) list_folder(j, a, out);
    } else if (!strcmp(op, "folder")) {
        if (place(j, arg[1], a) && with_rights(do_mkdir, &s)) fail_errno(j, s.err);
    } else if (!strcmp(op, "rename")) {
        if (locked(arg[1]))
            fail(j, "This can't be deleted or renamed: the PS4 or GoldHEN needs it.");
        else if (place(j, arg[1], a) && place(j, arg[2], b)) {
            if (!plat_lstat(b, &st))
                fail(j, "This name is already taken there");
            else if (with_rights(do_rename, &s))
                fail_errno(j, s.err);
        }
    } else if (!strcmp(op, "upload"))
        put_here(j, arg[1], arg[2], arg[3], arg[4]);
    else if (!strcmp(op, "send"))
        send_back(j, arg[1], arg[2]);
    else if (!strcmp(op, "package"))
        send_folder(j, arg[1], arg[2]);
    else if (!strcmp(op, "move"))
        move_here(j, arg[1], arg[2]);
    else if (!strcmp(op, "copy"))
        copy_here(j, arg[1], arg[2]);
    else if (!strcmp(op, "delete"))
        delete_here(j, arg[1]);
    else
        fail(j, "This version of Come2Store can't do that yet");
    /* refused on a USB drive: say why. Not for preview and download, because those only read */
    const char* v = !strcmp(op, "copy") ? arg[2] : arg[1];
    if (j->err[0] && !j->cancel && !strncmp(v, "/usb", 4) && v[4] >= '0' && v[4] <= '7' &&
        strcmp(op, "list") && strcmp(op, "send") && strcmp(op, "package") &&
        plat_usb_dir(v[4] - '0', a, sizeof a) && plat_readonly(a))
        snprintf(
            j->err, sizeof j->err,
            "The PS4 mounted this USB drive as read-only, usually after an error on it. Fix it on your PC: Properties, Tools, Check.");
}

static void* run(void* x) {
    char* line = x; /* "file <no>" or "job <no>" */
    bool longer = line[1] == 'r';
    job_t j = {0};
    pthread_t th;
    bool told = false;
    char url[320];
    text_t out = {0};
    snprintf(j.id, sizeof j.id, "%s", strchr(line, ' ') + 1);
    free(line);
    if (longer) {
        pthread_mutex_lock(&mu);
        set_now(&j);
    }
    snprintf(url, sizeof url, "%s/api/ps4/task?id=%s", base, j.id);
    char *t = net_ask(url, "", 0, 8192), *arg[5] = {"", "", "", "", ""};
    if (t) {
        char* p = t;
        for (int i = 0; i < 5 && p; i++) {
            arg[i] = p;
            if ((p = strchr(p, '\n'))) *p++ = 0;
        }
        if (longer) told = thread_start(&th, report, &j) == 0;
        perform(&j, arg, &out);
        if (longer || (j.err[0] && strcmp(arg[0], "list")))
            log_info(
                "[files] %s %s %s: %s", arg[0], arg[1],
                !strcmp(arg[0], "copy") || !strcmp(arg[0], "rename") || !strcmp(arg[0], "move") ? arg[2] : "",
                j.err[0] ? j.err : "ok");
    }
    j.end = true;
    if (told) pthread_join(th, NULL);
    if (t) {
        text_t all = {0};
        if (j.err[0]) {
            add(&all, "error\t");
            add(&all, j.err);
            add(&all, "\n");
        } else {
            add(&all, "ok\n");
            add(&all, out.p ? out.p : "");
        }
        snprintf(url, sizeof url, "%s/api/ps4/result?id=%s", base, j.id);
        for (int i = 0; i < 4 && net_post(url, all.p, all.n) != 200; i++) usleep(700000);
        free(all.p);
    }
    if (longer) {
        set_now(NULL);
        pthread_mutex_unlock(&mu);
    }
    free(out.p);
    free(t);
    return NULL;
}

void files_start(void) { snprintf(base, sizeof base, "%s", settings.cdn); }

bool files_command(const char* line) {
    pthread_t th;
    if (strncmp(line, "file ", 5) && strncmp(line, "job ", 4)) return false;
    char* copy = strdup(line);
    /* the computer's address may have changed in the settings */
    snprintf(base, sizeof base, "%s", settings.cdn);
    if (copy && thread_start(&th, run, copy) == 0)
        pthread_detach(th);
    else
        free(copy);
    return true;
}

bool files_busy(void) { return now_job != NULL; }

bool files_status(char* out, size_t n) {
    pthread_mutex_lock(&info_mu);
    bool on = now_job != NULL;
    uint64_t t = on ? now_job->total : 0, d = on ? now_job->done : 0;
    pthread_mutex_unlock(&info_mu);
    if (on) snprintf(out, n, tr("Files %d%%"), t ? (int)((d > t ? t : d) * 100 / t) : 0);
    return on;
}
