/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/*
 * Come2Rescue (the guard): a small program for LaunchPad and BinLoader in GoldHEN.
 * In the background it asks the computer whether there is anything to do. It closes a hung app, starts
 * Come2Listen and passes commands to it. It also listens on port 8798, but not every PS4 lets connections in
 * from outside. Every one can connect out. Come2Store writes the computer's address into the file when it
 * copies it to payloads (addr below). It changes neither the kernel nor permissions. It uses only the process
 * list (sysctl) and kill().
 *
 * The way it starts (a copy into its own memory and a separate thread) follows BTAudio4,
 * Copyright (c) 2026 Alexutzu, MIT licence.
 *
 * Commands: "L" list, "K" close an app (these two and "S" also on port 8798, with the prefix C2R1),
 * "S" start Come2Listen, "H" and an HTTP request: pass it to Come2Listen.
 */
typedef unsigned long u64;
typedef unsigned int u32;
typedef unsigned char u8;

#define PORT 8798
#define LISTEN_PORT 8097
#define LISTEN_FILE "/data/payloads/come2listen.bin"
#define BUF (1u << 20)
#define KI_PID 72
#define KI_COMM 447
#define MAX_KILL 8

extern const char __image_start[], __image_end[];

/* Come2Store looks for these eight characters in the file and writes the address after them: 4 bytes of IP, 2
 * bytes of port */
__attribute__((used, aligned(8))) static const volatile struct {
    char mark[8];
    u8 ip[4], port[2];
} addr = {{'C', '2', 'R', '-', 'A', 'D', 'R', '='}, {0}, {0}};

__attribute__((noinline)) static long sc(long n, long a, long b, long c, long d, long e, long f) {
    register long r10 __asm__("r10") = d;
    register long r8 __asm__("r8") = e;
    register long r9 __asm__("r9") = f;
    long o;
    __asm__ volatile("syscall; jnc 1f; neg %%rax; 1:"
                     : "=a"(o), "+d"(c), "+D"(a), "+S"(b), "+r"(r10), "+r"(r8), "+r"(r9)
                     : "a"(n)
                     : "rcx", "r11", "cc", "memory");
    return o;
}

#define S1(n, a) sc(n, (long)(a), 0, 0, 0, 0, 0)
#define S3(n, a, b, c) sc(n, (long)(a), (long)(b), (long)(c), 0, 0, 0)
#define S5(n, a, b, c, d, e) sc(n, (long)(a), (long)(b), (long)(c), (long)(d), (long)(e), 0)

void* memset(void* p, int v, u64 n) {
    u8* d = p;
    while (n--) *d++ = (u8)v;
    return p;
}

void* memcpy(void* d, const void* s, u64 n) {
    u8* a = d;
    const u8* b = s;
    while (n--) *a++ = *b++;
    return d;
}

static int same(const char* a, const char* b, int n) {
    for (int i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

static long resolve(const char* name, void* out) { return S3(591, 0x2001, name, out); }

static void nap(long ms) {
    long ts[2] = {ms / 1000, ms % 1000 * 1000000};
    S3(240, ts, 0, 0);
}

typedef struct {
    char t[16384];
    int n;
} text_t;

static void put(text_t* o, const char* s) {
    while (*s && o->n < (int)sizeof o->t - 1) o->t[o->n++] = *s++;
}

static void num(text_t* o, long v) {
    char b[24];
    int i = 23;
    b[i] = 0;
    int neg = v < 0;
    if (neg) v = -v;
    do b[--i] = (char)('0' + v % 10);
    while (v /= 10);
    if (neg) b[--i] = '-';
    put(o, b + i);
}

typedef struct {
    u32 app_id;
    u64 unknown1;
    char title_id[14];
    char rest[0x100];
} app_info_t;

typedef int (*get_info_t)(int, app_info_t*);

/* title of the process: a game or an app has e.g. CUSA00001, the system has NPXS..., other processes nothing
 */
static void title(get_info_t get, int pid, char out[10]) {
    app_info_t in;
    memset(&in, 0, sizeof in);
    memset(out, 0, 10);
    if (!get || get(pid, &in)) return;
    for (int i = 0; i < 9; i++) {
        char c = in.title_id[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            memset(out, 0, 10);
            return;
        }
        out[i] = c;
    }
}

/* Collects running apps. Returns their number or an error below zero. */
static int scan(u8* buf, get_info_t get, int self, int* pids, text_t* o) {
    int mib[4] = {1, 14, 8, 0}; /* CTL_KERN, KERN_PROC, KERN_PROC_PROC */
    u64 len = BUF;
    long rc = sc(202, (long)mib, 4, (long)buf, (long)&len, 0, 0);
    if (rc < 0) return (int)rc;
    int n = 0, all = 0;
    for (u64 at = 0; at + KI_COMM + 20 <= len;) {
        u32 size = *(u32*)(buf + at);
        if (size < KI_COMM + 20 || size > 8192 || at + size > len) break;
        int pid = *(int*)(buf + at + KI_PID);
        const char* comm = (const char*)buf + at + KI_COMM;
        at += size;
        all++;
        if (pid <= 1 || pid == self || !same(comm, "eboot.bin", 10)) continue;
        char tid[10];
        title(get, pid, tid);
        if (same(tid, "NPXS", 4)) continue; /* part of the system */
        if (!tid[0]) {                      /* nobody knows what this is: leave it alone */
            if (o) {
                put(o, "unknown ");
                num(o, pid);
                put(o, "\n");
            }
            continue;
        }
        if (n >= MAX_KILL) break;
        pids[n++] = pid;
        if (o) {
            put(o, "app ");
            num(o, pid);
            put(o, " ");
            put(o, tid);
            put(o, "\n");
        }
    }
    if (o) {
        put(o, "processes ");
        num(o, all);
        put(o, "\n");
    }
    return n;
}

static int alive(u8* buf, get_info_t get, int self, int pid) {
    int p[MAX_KILL], n = scan(buf, get, self, p, 0);
    for (int i = 0; i < n; i++)
        if (p[i] == pid) return 1;
    return 0;
}

static int open_port(void) {
    long s = S3(97, 2, 1, 0);
    if (s < 0) return -1;
    int one = 1;
    S5(105, s, 0xffff, 4, &one, 4);
    u8 sa[16] = {16, 2, PORT >> 8, PORT & 255};
    if (S3(104, s, sa, 16) < 0 || S3(106, s, 2, 0) < 0) {
        S1(6, s);
        return -1;
    }
    return (int)s;
}

/* Every thread has its own memory: for the process list and for the answer */
static u8* room(void) {
    void* (*map)(void*, u64, int, int, int, u64) = 0;
    if (resolve("mmap", &map) || !map) return 0;
    u8* p = map(0, BUF + 0x10000, 3, 0x1002, -1, 0);
    return p == (u8*)-1 ? 0 : p;
}

/* L: list, K: close an app. The result goes to o */
static void work(char cmd, u8* buf, get_info_t get, int self, text_t* o) {
    int pids[MAX_KILL];
    o->n = 0;
    put(o, "rescue 2\nuid ");
    num(o, S1(24, 0));
    put(o, "\n");
    int n = scan(buf, get, self, pids, o);
    if (n < 0) {
        put(o, "error ");
        num(o, n);
        put(o, "\n");
    }
    if (cmd == 'K')
        for (int i = 0; i < n; i++) {
            long rc = S3(37, pids[i], 9, 0);
            int left = 1;
            for (int w = 0; rc >= 0 && left && w < 20; w++) {
                nap(250);
                left = alive(buf, get, self, pids[i]);
            }
            put(o, "kill ");
            num(o, pids[i]);
            put(o, " ");
            num(o, rc);
            put(o, left ? " zostala\n" : " closed\n");
        }
    put(o, "ok\n");
}

/* A connection to the computer or to a program on the same console. We wait for data for at most sec seconds
 */
static long dial(const volatile u8* ip, int port, long sec) {
    u8 sa[16] = {16, 2, (u8)(port >> 8), (u8)port, ip[0], ip[1], ip[2], ip[3]};
    long tv[2] = {sec, 0}, s = S3(97, 2, 1, 0), r;
    int one = 1;
    if (s < 0) return s;
    S5(105, s, 0xffff, 0x800, &one, 4); /* a broken connection is an error, not a signal */
    S5(105, s, 0xffff, 0x1006, tv, 16);
    S5(105, s, 0xffff, 0x1005, tv, 16);
    r = S3(98, s, sa, 16);
    if (r < 0) S1(6, s);
    return r < 0 ? r : s;
}

static long send_all(long s, const char* p, int n) {
    long r = 1;
    for (int at = 0; r > 0 && at < n; at += (int)r) r = S3(4, s, p + at, n - at);
    return r;
}

/* H: a bridge to Come2Listen. An HTTP request from the computer goes to 127.0.0.1:8097, and the answer comes
 * back unchanged */
static void bridge(const char* ask, int n, text_t* o) {
    static const u8 here[4] = {127, 0, 0, 1};
    long s = dial(here, LISTEN_PORT, 4), r = s;
    o->n = 0;
    if (s >= 0) {
        r = send_all(s, ask, n);
        while (r > 0 && o->n < (int)sizeof o->t && (r = S3(3, s, o->t + o->n, sizeof o->t - o->n)) > 0)
            o->n += (int)r;
        S1(6, s);
    }
    if (!o->n) {
        put(o, "missing ");
        num(o, r);
        put(o, "\n");
    }
}

/* S: starts Come2Listen from the disk the way BinLoader would: into memory and a jump to the start of the
 * file */
static void start_listen(text_t* o) {
    void* (*map)(void*, u64, int, int, int, u64) = 0;
    int (*unmap)(void*, u64) = 0;
    long rc = -1, r = 1;
    u64 n = 0, cap = 0x80000;
    o->n = 0;
    if (!resolve("mmap", &map) && map && !resolve("munmap", &unmap) && unmap) {
        u8* p = map(0, cap, 7, 0x1002, -1, 0);
        if (p && p != (u8*)-1) {
            rc = S3(5, LISTEN_FILE, 0, 0);
            if (rc >= 0) {
                while (n < cap && (r = S3(3, rc, p + n, cap - n)) > 0) n += (u64)r;
                S1(6, rc);
                /* the end of the file has a mark, so an unfinished copy will not start */
                rc = n > 4096 && same((const char*)p + n - 8, "C2L-END=", 8) ? ((int (*)(void))(void*)p)()
                                                                             : -8;
            }
            unmap(p, cap);
        }
    }
    put(o, "start ");
    num(o, rc);
    put(o, "\n");
}

/* Asks the computer: sends the result of the previous command, and the server holds the question for up to 20
 * s and gives back the next one */
__attribute__((used)) static void* caller(void* arg) {
    (void)arg;
    int self = (int)S1(20, 0), port = addr.port[0] << 8 | addr.port[1];
    get_info_t get = 0;
    u8* buf = room();
    if (!buf || !port) return 0; /* nobody has written the address in */
    text_t *o = (text_t*)(buf + BUF), *q = (text_t*)(buf + BUF + 0x8000);
    if (resolve("sceKernelGetAppInfo", &get)) get = 0;
    o->n = 0;
    for (;;) {
        char* in = (char*)buf; /* the process list is not needed now */
        int got = 0, body = 0;
        long s = dial(addr.ip, port, 30), r;
        if (s >= 0) {
            q->n = 0;
            put(q, "POST /api/ps4/rescue HTTP/1.0\r\nHost: ");
            for (int i = 0; i < 4; i++) {
                num(q, addr.ip[i]);
                put(q, i < 3 ? "." : ":");
            }
            num(q, port);
            put(q, "\r\nX-Come2Store: 1\r\nContent-Length: ");
            num(q, o->n);
            put(q, "\r\n\r\n");
            r = send_all(s, q->t, q->n);
            if (r > 0 && o->n) r = send_all(s, o->t, o->n);
            while (r > 0 && got < 4000 && (r = S3(3, s, in + got, 4000 - got)) > 0) got += (int)r;
            S1(6, s);
        }
        for (int i = 0; i + 4 <= got && !body; i++)
            if (same(in + i, "\r\n\r\n", 4)) body = i + 4;
        if (got > 12 && same(in + 9, "200", 3) && body) {
            char cmd = body < got ? in[body] : 0;
            o->n = 0; /* the result got through */
            if (cmd == 'L' || cmd == 'K')
                work(cmd, buf, get, self, o);
            else if (cmd == 'H')
                bridge(in + body + 1, got - body - 1, o);
            else if (cmd == 'S')
                start_listen(o);
        } else
            nap(4000); /* the computer sleeps or there is no network */
    }
}

__attribute__((used)) static void* guard(void* arg) {
    int s = (int)(long)arg, bad = 0, self = (int)S1(20, 0);
    u8* buf = room();
    text_t* o;
    get_info_t get = 0;
    if (!buf) {
        S1(6, s);
        return 0;
    }
    o = (text_t*)(buf + BUF);
    if (resolve("sceKernelGetAppInfo", &get)) get = 0;
    for (;;) {
        u8 from[16] = {0};
        u32 fl = 16;
        long c = s < 0 ? -1 : S3(30, s, from, &fl);
        if (c < 0) { /* e.g. after rest mode: wait and open the port again */
            nap(2000);
            if (s < 0 || ++bad >= 5) {
                if (s >= 0) S1(6, s);
                s = open_port();
                bad = 0;
            }
            continue;
        }
        bad = 0;
        long tv[2] = {4, 0};
        S5(105, c, 0xffff, 0x1006, tv, 16);
        S5(105, c, 0xffff, 0x1005, tv, 16);
        char cmd[5];
        int got = 0;
        while (got < 5) {
            long r = S3(3, c, cmd + got, 5 - got);
            if (r <= 0) break;
            got += (int)r;
        }
        if (got == 5 && same(cmd, "C2R1", 4)) {
            if (cmd[4] != 'S')
                work(cmd[4], buf, get, self, o);
            else if (from[4] == 127)
                start_listen(o); /* only our own app on this console */
            else
                o->n = 0;
            S3(4, c, o->t, o->n);
        }
        S1(6, c);
    }
}

/* Start of the file: BinLoader jumps here. A busy port means the guard is already running. */
__attribute__((section(".text.start"), used)) int _start(void) {
    int s = open_port();
    if (s < 0) return 1;
    void* (*map)(void*, u64, int, int, int, u64) = 0;
    int (*create)(void**, void*, void* (*)(void*), void*, const char*) = 0;
    int (*detach)(void*) = 0;
    if (resolve("mmap", &map) || resolve("scePthreadCreate", &create) ||
        resolve("scePthreadDetach", &detach) || !map || !create || !detach) {
        S1(6, s);
        return 2;
    }
    const u8 *a, *b, *e, *f;
    __asm__ volatile(
        "lea __image_start(%%rip),%0; lea __image_end(%%rip),%1; lea guard(%%rip),%2; lea caller(%%rip),%3"
        : "=r"(a), "=r"(b), "=r"(e), "=r"(f));
    u8* copy = map(0, 0x4000, 7, 0x1002, -1, 0);
    if (!copy || copy == (u8*)-1 || b - a > 0x4000) {
        S1(6, s);
        return 3;
    }
    memcpy(copy, a, (u64)(b - a));
    void *th = 0, *call = 0;
    if (!create(&call, 0, (void* (*)(void*))(copy + (f - a)), 0, "Come2Rescue")) detach(call);
    if (create(&th, 0, (void* (*)(void*))(copy + (e - a)), (void*)(long)s, "Come2Rescue2")) {
        S1(6, s);
        return 4;
    }
    detach(th);
    return 0;
}
