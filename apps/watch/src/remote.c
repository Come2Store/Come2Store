/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include "remote.h"
#include <fcntl.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include "log.h"
#include "net.h"
#include "plat.h"
#include "thread.h"

#define BLOCK (1u << 20)
#define MAX_BLOCKS 64

static struct {
    char url[600];
    uint64_t size;
    uint8_t* mem;
    int n;                     /* how many blocks fit in memory */
    int64_t id[MAX_BLOCKS];    /* number of the movie block or -1 */
    unsigned used[MAX_BLOCKS]; /* when it was last read */
    unsigned tick;
    int64_t want, last; /* what someone waits for; where reading is now */
    bool open;
    pthread_t th;
    volatile int stop;
    volatile bool failed;
    unsigned reads, got;
    double secs;
} R = {.want = -1};

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

static int find(int64_t b) {
    for (int i = 0; i < R.n; i++)
        if (R.id[i] == b) return i;
    return -1;
}

/* what to fetch now: first what someone waits for, then a reserve ahead */
static int64_t pick(void) {
    int64_t end = (int64_t)((R.size + BLOCK - 1) / BLOCK);
    if (R.want >= 0 && find(R.want) < 0) return R.want;
    int ahead = R.n * 2 / 3;
    for (int64_t b = R.last; b < R.last + ahead && b < end; b++)
        if (find(b) < 0) return b;
    return -1;
}

static void* fetcher(void* arg) {
    (void)arg;
    void* conn = NULL;
    /* a path: a movie from a USB drive, no network */
    int errors = 0, fd = R.url[0] == '/' ? open(R.url, O_RDONLY) : -1;
    while (!R.stop) {
        pthread_mutex_lock(&mu);
        int64_t b = pick();
        int slot = -1;
        if (b >= 0) {
            /* a free one or the one read longest ago, but not from the reserve ahead of the reader */
            for (int i = 0; i < R.n; i++) {
                if (R.id[i] < 0) {
                    slot = i;
                    break;
                }
                if (R.id[i] >= R.last && R.id[i] < R.last + R.n * 2 / 3) continue;
                if (slot < 0 || R.used[i] < R.used[slot]) slot = i;
            }
            if (slot < 0) slot = 0;
            R.id[slot] = -1;
        }
        pthread_mutex_unlock(&mu);
        if (b < 0) {
            usleep(4000);
            continue;
        }
        uint64_t from = (uint64_t)b * BLOCK;
        size_t len = R.size - from < BLOCK ? (size_t)(R.size - from) : BLOCK;
        double t0 = plat_now();
        uint8_t* to = R.mem + (size_t)slot * BLOCK;
        long got = R.url[0] == '/' ? (long)pread(fd, to, len, (off_t)from)
                                   : net_range(&conn, R.url, from, len, to, &R.stop);
        if (got == (long)len) {
            pthread_mutex_lock(&mu);
            R.id[slot] = b;
            R.used[slot] = ++R.tick;
            R.got++;
            R.secs += plat_now() - t0;
            pthread_mutex_unlock(&mu);
            errors = 0;
            continue;
        }
        if (R.stop) break;
        log_warn("[net] block %lld: %ld", (long long)b, got);
        net_range_close(&conn);
        /* the network comes back, an unplugged drive does not */
        if (++errors >= (R.url[0] == '/' ? 3 : 8)) {
            R.failed = true;
            break;
        }
        for (int i = 0; i < 10 * errors && !R.stop; i++) usleep(50000);
    }
    net_range_close(&conn);
    if (fd >= 0) close(fd);
    return NULL;
}

bool remote_open(const char* url, uint64_t size, void* mem, uint64_t mem_size) {
    remote_close();
    snprintf(R.url, sizeof R.url, "%s", url);
    R.size = size;
    R.mem = mem;
    R.n = (int)(mem_size / BLOCK > MAX_BLOCKS ? MAX_BLOCKS : mem_size / BLOCK);
    if (!mem || R.n < 4 || !size) return false;
    for (int i = 0; i < MAX_BLOCKS; i++) {
        R.id[i] = -1;
        R.used[i] = 0;
    }
    R.tick = 0;
    R.want = -1;
    R.last = 0;
    R.stop = 0;
    R.failed = false;
    R.reads = R.got = 0;
    R.secs = 0;
    R.open = thread_start(&R.th, fetcher, NULL) == 0;
    return R.open;
}

/* called from the player's threads: no network, no malloc, no log */
int remote_read(void* buf, uint64_t pos, uint32_t len) {
    uint8_t* out = buf;
    uint32_t done = 0;
    if (pos >= R.size) return 0;
    if (len > R.size - pos) len = (uint32_t)(R.size - pos);
    while (done < len) {
        int64_t b = (int64_t)((pos + done) / BLOCK);
        uint32_t off = (uint32_t)((pos + done) % BLOCK),
                 n = BLOCK - off < len - done ? BLOCK - off : len - done;
        if (R.stop || R.failed) return -1;
        pthread_mutex_lock(&mu);
        int i = find(b);
        if (i >= 0) {
            memcpy(out + done, R.mem + (size_t)i * BLOCK + off, n);
            R.used[i] = ++R.tick;
            R.last = b;
            if (R.want == b) R.want = -1;
            done += n;
            R.reads++;
        } else
            R.want = b;
        pthread_mutex_unlock(&mu);
        if (i < 0) usleep(1000);
    }
    return (int)done;
}

void remote_cancel(void) { R.stop = 1; }

void remote_close(void) {
    if (!R.open) return;
    R.stop = 1;
    pthread_join(R.th, NULL);
    R.open = false;
}

bool remote_failed(void) { return R.failed; }

void remote_stats(unsigned* reads, unsigned* blocks, double* mbps) {
    *reads = R.reads;
    *blocks = R.got;
    *mbps = R.secs > 0 ? R.got / R.secs : 0;
}
