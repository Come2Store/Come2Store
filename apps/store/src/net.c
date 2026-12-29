/* Started from the file of the same name in PS4-Store by LightningMods
   (https://github.com/LightningMods/PS4-Store), GPL v3; most of it is new. */
#include "net.h"
#include <errno.h>
#include <arpa/inet.h>
#include <curl/curl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <unistd.h>
#include "log.h"

#ifdef __ORBIS__
/* The prebuilt libcurl measures time with clock no. 1. On Linux that is CLOCK_MONOTONIC, but on the PS4
 * (FreeBSD) it is processor time, so limits like "15 seconds" lasted minutes. The linker redirects the calls
 * (--wrap=clock_gettime). */
#include <time.h>
int __real_clock_gettime(clockid_t id, struct timespec* ts);
int __wrap_clock_gettime(clockid_t id, struct timespec* ts);

int __wrap_clock_gettime(clockid_t id, struct timespec* ts) {
    return __real_clock_gettime(id == 1 ? 4 : id, ts); /* 4: CLOCK_MONOTONIC on FreeBSD */
}
#endif

volatile bool net_paused;

void net_init(void) { curl_global_init(CURL_GLOBAL_ALL); }

/* ------------------------------------------------------------------ DNS
 * The console's curl is built with its threaded resolver (and HAVE_GETADDRINFO_THREADSAFE forced on), so
 * every transfer starts a resolver thread with the small default stack, and parallel cover downloads resolve
 * at the same moment. That crashed the console. Hosts are resolved here instead, one at a time on the
 * caller's (large-stack) thread, cached for the session, and handed to curl with CURLOPT_RESOLVE so it never
 * resolves. */

static pthread_mutex_t dns_mu = PTHREAD_MUTEX_INITIALIZER;

static struct {
    char host[256], ip[64];
} dns_cache[16];

static int dns_n;

static bool url_host_port(const char* url, char* host, size_t hn, int* port) {
    const char* p = strstr(url, "://");
    if (!p) return false;
    int def = strncmp(url, "https", 5) == 0 ? 443 : 80;
    p += 3;
    size_t n = strcspn(p, ":/?#");
    if (!n || n >= hn) return false;
    memcpy(host, p, n);
    host[n] = 0;
    *port = p[n] == ':' ? atoi(p + n + 1) : def;
    return *port > 0;
}

static bool resolve(const char* host, char* ip, size_t n) {
    bool ok = false;
    pthread_mutex_lock(&dns_mu);
    for (int i = 0; i < dns_n && !ok; i++)
        if (!strcmp(dns_cache[i].host, host)) ok = snprintf(ip, n, "%s", dns_cache[i].ip) > 0;
    if (!ok) {
        struct addrinfo hints, *res = NULL;
        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET; /* curl here has no IPv6 */
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host, NULL, &hints, &res) == 0 && res) {
            ok = inet_ntop(AF_INET, &((struct sockaddr_in*)res->ai_addr)->sin_addr, ip, (socklen_t)n) != NULL;
            freeaddrinfo(res);
        }
        if (ok && dns_n < (int)(sizeof dns_cache / sizeof dns_cache[0])) {
            snprintf(dns_cache[dns_n].host, sizeof dns_cache[0].host, "%s", host);
            snprintf(dns_cache[dns_n].ip, sizeof dns_cache[0].ip, "%s", ip);
            dns_n++;
            log_info("[net] %s -> %s", host, ip);
        } else if (!ok)
            log_warn("[net] cannot resolve %s", host);
    }
    pthread_mutex_unlock(&dns_mu);
    return ok;
}

/* the CURLOPT_RESOLVE list for url's host (NULL when it cannot be resolved; curl then fails or resolves
 * itself) */
static struct curl_slist* pin_host(CURL* c, const char* url) {
    char host[256], ip[64], entry[400];
    int port;
    if (!url_host_port(url, host, sizeof host, &port)) return NULL;
    /* a numeric address: no DNS needed */
    if (inet_pton(AF_INET, host, &(struct in_addr){0}) == 1) return NULL;
    if (!resolve(host, ip, sizeof ip)) return NULL;
    snprintf(entry, sizeof entry, "%s:%d:%s", host, port, ip);
    struct curl_slist* l = curl_slist_append(NULL, entry);
    if (l) curl_easy_setopt(c, CURLOPT_RESOLVE, l);
    return l;
}

static CURL* make(const char* url, struct curl_slist** pinned) {
    CURL* c = curl_easy_init();
    *pinned = NULL;
    if (!c) return NULL;
    *pinned = pin_host(c, url);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_USERAGENT, plat_user_agent());
    /* the console has no list of authorities, so we carry our own: nobody can pretend to be GitHub */
    if (!strncmp(url, "https://", 8)) {
        char ca[600];
        snprintf(ca, sizeof ca, "%s/cacert.pem", plat_asset_dir());
        curl_easy_setopt(c, CURLOPT_CAINFO, ca);
        /* libcurl has /etc/ssl/certs built in; the PS4 has no such folder and every connection failed with
         * error 77 */
        curl_easy_setopt(c, CURLOPT_CAPATH, NULL);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(c, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
    }
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
    /* give up on a stalled transfer (under 1 KB/s for 30 s) */
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    return c;
}

typedef struct {
    progress_fn cb;
    void* user;
    volatile int* cancel;
    uint64_t base; /* bytes from earlier attempts */
} prog_t;

static int xferinfo(void* p, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    (void)ultotal, (void)ulnow;
    prog_t* pr = p;
    if (pr->cancel && *pr->cancel) return 1;
    if (pr->cb && net_paused) return 1; /* net_get_file waits and continues from this place */
    if (pr->cb) pr->cb(pr->user, pr->base + (uint64_t)dlnow, dltotal ? pr->base + (uint64_t)dltotal : 0);
    return 0;
}

typedef struct {
    FILE* fp;
    uint64_t written;
} sink_t;

static size_t file_write(void* ptr, size_t sz, size_t nm, void* ud) {
    sink_t* k = ud;
    size_t n = fwrite(ptr, 1, sz * nm, k->fp);
    k->written += n;
    return n;
}

/* A larger receive buffer: over Wi-Fi the computer does not wait for the console's confirmation after every
 * portion. Set before connecting, because that is when the TCP window is decided. A refusal by the system
 * breaks nothing. */
static int big_rcvbuf(void* user, curl_socket_t fd, curlsocktype purpose) {
    (void)user, (void)purpose;
    int now = 0;
    socklen_t len = sizeof now;
    getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &now, &len);
    for (int want = 1024 * 1024; want >= 256 * 1024 && want > now; want /= 2)
        if (setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &want, sizeof want) == 0) break;
    return CURL_SOCKOPT_OK;
}

/* version mark of the file on the server (ETag). Only the same file may be continued */
typedef struct {
    char tag[80];
    const char* path; /* where to save it so that it survives switching the console off */
} tag_t;

static size_t on_header(char* p, size_t sz, size_t nm, void* ud) {
    tag_t* t = ud;
    size_t n = sz * nm;
    if (n > 7 && n < sizeof t->tag + 7 && !strncasecmp(p, "ETag: ", 6)) {
        snprintf(t->tag, sizeof t->tag, "%.*s", (int)(n - 6), p + 6);
        t->tag[strcspn(t->tag, "\r\n")] = 0;
        FILE* f = fopen(t->path, "w");
        if (f) {
            fputs(t->tag, f);
            fclose(f);
        }
    }
    return n;
}

/* one attempt; writes on from where the previous one ended */
static int fetch_once(const char* url, sink_t* k, prog_t* pr, tag_t* tag) {
    struct curl_slist *pinned, *h = NULL;
    char only[100];
    CURL* c = make(url, &pinned);
    if (!c) return -1001;
    pr->base = k->written;
    /* the text of an error must not end up in the file */
    curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
    if (k->written) curl_easy_setopt(c, CURLOPT_RESUME_FROM_LARGE, (curl_off_t)k->written);
    /* a different file than before: the server sends all of it, and curl says it cannot continue */
    if (tag && k->written && tag->tag[0]) {
        snprintf(only, sizeof only, "If-Range: %s", tag->tag);
        h = curl_slist_append(NULL, only);
        curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    } else if (tag) {
        curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
        curl_easy_setopt(c, CURLOPT_HEADERDATA, tag);
    }
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, file_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, k);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, xferinfo);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, pr);
    curl_easy_setopt(c, CURLOPT_BUFFERSIZE, 256L * 1024L);
    if (pr->cb) curl_easy_setopt(c, CURLOPT_SOCKOPTFUNCTION, big_rcvbuf);
    CURLcode res = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    curl_slist_free_all(pinned);
    curl_slist_free_all(h);
    if (code >= 400) return (int)code;
    return res == CURLE_OK ? 0 : -(int)res;
}

#define REDO                                                                                          \
    (16ull << 20) /* after a sudden power-off the end of the file can be empty, so the last 16 MB are \
                     downloaded again */

uint64_t net_kept(const char* dst) {
    char p[1024];
    struct stat st;
    snprintf(p, sizeof p, "%s.part.txt", dst);
    if (stat(p, &st) || !st.st_size) return 0;
    snprintf(p, sizeof p, "%s.part", dst);
    return !stat(p, &st) && (uint64_t)st.st_size > REDO ? (uint64_t)st.st_size - REDO : 0;
}

void net_forget(const char* dst) {
    char p[1024];
    snprintf(p, sizeof p, "%s.part", dst);
    unlink(p);
    snprintf(p, sizeof p, "%s.part.txt", dst);
    unlink(p);
}

static int get_file(const char* url, const char* dst, progress_fn cb, void* user, volatile int* cancel,
                    bool keep) {
    char part[1024], note[1040];
    snprintf(part, sizeof part, "%s.part", dst);
    snprintf(note, sizeof note, "%s.txt", part);
    prog_t pr = {cb, user, cancel, 0};
    tag_t tag = {"", note};
    sink_t k = {NULL, keep ? net_kept(dst) : 0};
    if (k.written) {
        FILE* f = fopen(note, "r");
        if (f) {
            if (!fgets(tag.tag, sizeof tag.tag, f)) tag.tag[0] = 0;
            fclose(f);
        }
        if (tag.tag[0] && (k.fp = fopen(part, "r+b")) && fseeko(k.fp, (off_t)k.written, SEEK_SET)) {
            fclose(k.fp);
            k.fp = NULL;
        }
        if (k.fp) log_info("[net] continuing from %llu B", (unsigned long long)k.written);
    }
    if (!k.fp) {
        k.written = 0;
        unlink(note);
        /* while the app briefly works with system permissions (plat_as_root), writing to its own folder is
         * sometimes refused */
        for (int i = 0; !(k.fp = fopen(part, "wb")) && (errno == EACCES || errno == EPERM) && i < 20; i++)
            usleep(150 * 1000);
    }
    if (!k.fp) {
        log_error("[net] cannot write %s", part);
        return -1000;
    }
    /* packages are written in 1 MB portions instead of 16 KB: much less work for the console's disk */
    char* wbuf = cb ? malloc(1 << 20) : NULL;
    if (wbuf) setvbuf(k.fp, wbuf, _IOFBF, 1 << 20);
    /* packages (the ones with progress) continue after the network breaks; covers and the catalog get one
     * attempt */
    int tries = cb ? 6 : 1, r = 0;
    for (int i = 0; i < tries; i++) {
        if (cb && net_paused) {
            fflush(k.fp);
            log_info("[net] paused, have %llu B", (unsigned long long)k.written);
            while (net_paused && !(cancel && *cancel)) usleep(100000);
            if (cancel && *cancel) {
                r = -(int)CURLE_ABORTED_BY_CALLBACK;
                break;
            }
            log_info("[net] continuing");
        }
        uint64_t before = k.written;
        r = fetch_once(url, &k, &pr, keep ? &tag : NULL);
        /* the pause interrupted us, not the network */
        if (cb && r == -(int)CURLE_ABORTED_BY_CALLBACK && !(cancel && *cancel)) {
            i--;
            continue;
        }
        /* moving forward: count the attempts anew */
        if (cb && k.written > before + (32u << 20)) i = 0;
        if (r == 0 || (cancel && *cancel) || r == -(int)CURLE_WRITE_ERROR || (r >= 400 && r != 416)) break;
        /* the server does not continue: from the beginning */
        if (r == -(int)CURLE_RANGE_ERROR || r == 416) {
            fseek(k.fp, 0, SEEK_SET);
            if (ftruncate(fileno(k.fp), 0)) log_warn("[net] cannot shorten the file");
            k.written = 0;
            tag.tag[0] = 0;
        }
        log_warn("[net] attempt %d: %d, have %llu B", i + 1, r, (unsigned long long)k.written);
        for (int s = 0; s < 20 * (i + 1) && i + 1 < tries && !(cancel && *cancel); s++) usleep(100000);
    }
    if (fclose(k.fp) != 0 && r == 0) r = -(int)CURLE_WRITE_ERROR;
    free(wbuf);
    if (r != 0 || (cancel && *cancel)) {
        /* broken network or an expired address (403): stays for later */
        if (!keep || (cancel && *cancel == 1) || (r >= 400 && r != 403)) {
            unlink(part);
            unlink(note);
        }
        log_warn("[net] GET %s -> %d", url, r);
        return r ? r : -(int)CURLE_ABORTED_BY_CALLBACK;
    }
    unlink(note);
    unlink(dst);
    if (rename(part, dst) != 0) {
        unlink(part);
        return -1002;
    }
    return 0;
}

int net_get_file(const char* url, const char* dst, progress_fn cb, void* user, volatile int* cancel) {
    return get_file(url, dst, cb, user, cancel, false);
}

int net_get_big(const char* url, const char* dst, progress_fn cb, void* user, volatile int* cancel) {
    return get_file(url, dst, cb, user, cancel, true);
}

static size_t file_read(char* to, size_t sz, size_t nm, void* ud) {
    void** u = ud;
    prog_t* pr = u[1];
    while (net_paused && !(pr->cancel && *pr->cancel)) usleep(100000);
    return pr->cancel && *pr->cancel ? CURL_READFUNC_ABORT : fread(to, sz, nm, u[0]);
}

static int put_info(void* p, curl_off_t dt, curl_off_t dn, curl_off_t total, curl_off_t done) {
    (void)dt, (void)dn;
    prog_t* pr = p;
    if (pr->cb) pr->cb(pr->user, (uint64_t)done, (uint64_t)total);
    return pr->cancel && *pr->cancel;
}

static size_t put_reply(void* ptr, size_t sz, size_t nm, void* ud) {
    (void)ptr, (void)ud;
    return sz * nm;
}

int net_put_file(const char* url, const char* path, progress_fn cb, void* user, volatile int* cancel) {
    FILE* fp = fopen(path, "rb");
    if (!fp) return -1000;
    struct curl_slist *pinned, *h = NULL;
    CURL* c = make(url, &pinned);
    if (!c) {
        fclose(fp);
        return -1001;
    }
    prog_t pr = {cb, user, cancel, 0};
    void* ud[2] = {fp, &pr};
    fseeko(fp, 0, SEEK_END);
    curl_off_t size = (curl_off_t)ftello(fp);
    fseeko(fp, 0, SEEK_SET);
    h = curl_slist_append(h, "X-Come2Store: 1");
    h = curl_slist_append(h, "Content-Type: application/octet-stream");
    h = curl_slist_append(h, "Expect:");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, size);
    curl_easy_setopt(c, CURLOPT_READFUNCTION, file_read);
    curl_easy_setopt(c, CURLOPT_READDATA, ud);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, put_reply);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 0L); /* in the PS4 menu sending stops and waits */
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, put_info);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &pr);
    CURLcode res = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    curl_slist_free_all(pinned);
    curl_slist_free_all(h);
    fclose(fp);
    return res == CURLE_OK || code >= 400 ? (int)code : -(int)res;
}

typedef struct {
    char* buf;
    size_t n, max;
} membuf_t;

static size_t mem_write(void* ptr, size_t sz, size_t nm, void* ud) {
    membuf_t* m = ud;
    size_t add = sz * nm;
    if (m->n + add > m->max) return 0;
    char* nb = realloc(m->buf, m->n + add + 1);
    if (!nb) return 0;
    m->buf = nb;
    memcpy(m->buf + m->n, ptr, add);
    m->n += add;
    m->buf[m->n] = 0;
    return add;
}

/* a small request may be stopped too: without this, Stop waited until GitHub answered */
static int text_info(void* p, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)a, (void)b, (void)c, (void)d;
    return *(volatile int*)p != 0;
}

static void stoppable(CURL* c, volatile int* cancel) {
    if (!cancel) return;
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, text_info);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, (void*)cancel);
}

char* net_get_text(const char* url, size_t max_bytes) { return net_get_text_or_stop(url, max_bytes, NULL); }

char* net_get_text_or_stop(const char* url, size_t max_bytes, volatile int* cancel) {
    struct curl_slist* pinned;
    if (cancel && *cancel) return NULL;
    CURL* c = make(url, &pinned);
    if (!c) return NULL;
    stoppable(c, cancel);
    membuf_t m = {NULL, 0, max_bytes};
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &m);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    CURLcode res = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    curl_slist_free_all(pinned);
    if (res != CURLE_OK || code < 200 || code > 299) {
        if (!strncmp(url, "https://", 8)) log_warn("[net] %.80s: curl %d, HTTP %ld", url, (int)res, code);
        free(m.buf);
        return NULL;
    }
    if (!m.buf) m.buf = calloc(1, 1);
    return m.buf;
}

int net_follow(const char* url, char* out, size_t n, volatile int* cancel) {
    char at[2048];
    snprintf(at, sizeof at, "%s", url);
    for (int hop = 0; hop < 6; hop++) {
        struct curl_slist* pinned;
        if (cancel && *cancel) return -(int)CURLE_ABORTED_BY_CALLBACK;
        CURL* c = make(at, &pinned);
        if (!c) return -(int)CURLE_OUT_OF_MEMORY;
        stoppable(c, cancel);
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
        curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
        CURLcode res = curl_easy_perform(c);
        long code = 0;
        char* next = NULL;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &next);
        bool more = res == CURLE_OK && code >= 300 && code < 400 && next && strlen(next) < sizeof at;
        if (more)
            snprintf(at, sizeof at, "%s", next);
        else if (res != CURLE_OK)
            log_warn("[net] %.60s: %s", at, curl_easy_strerror(res));
        curl_easy_cleanup(c);
        curl_slist_free_all(pinned);
        if (more) continue;
        if (res != CURLE_OK) return -(int)res;
        if (code >= 400) return (int)code;
        return snprintf(out, n, "%s", at) < (int)n ? 0 : -(int)CURLE_OUT_OF_MEMORY;
    }
    return -(int)CURLE_TOO_MANY_REDIRECTS;
}

static size_t drop_write(void* ptr, size_t sz, size_t nm, void* ud) {
    (void)ptr, (void)ud;
    return sz * nm;
}

static int post(const char* url, const void* data, size_t len, membuf_t* out) {
    struct curl_slist *pinned, *h = NULL;
    CURL* c = make(url, &pinned);
    if (!c) return -CURLE_OUT_OF_MEMORY;
    h = curl_slist_append(h, "X-Come2Store: 1");
    h = curl_slist_append(h, "Content-Type: text/plain");
    h = curl_slist_append(h, "Expect:");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, data);
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)len);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, out ? mem_write : drop_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    CURLcode res = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    curl_slist_free_all(pinned);
    curl_slist_free_all(h);
    return res == CURLE_OK ? (int)code : -(int)res;
}

int net_post(const char* url, const void* data, size_t len) { return post(url, data, len, NULL); }

char* net_ask(const char* url, const void* data, size_t len, size_t max_bytes) {
    membuf_t m = {NULL, 0, max_bytes};
    if (post(url, data, len, &m) != 200) {
        free(m.buf);
        return NULL;
    }
    return m.buf ? m.buf : calloc(1, 1);
}

/* Asks AT_ONCE addresses of the same network at a time (a.b.c.1 to 254). We know the server by its answer
 * {"hash": ...} */
#define AT_ONCE 40

static bool find_in(const char* net, char* out, size_t n) {
    CURLM* all = curl_multi_init();
    CURL* c[AT_ONCE];
    membuf_t m[AT_ONCE];
    char url[128];
    bool ok = false;
    if (!all) return false;
    for (int from = 1; from < 255 && !ok; from += AT_ONCE) {
        int left = 0;
        for (int i = 0; i < AT_ONCE; i++) {
            struct curl_slist* pinned;
            char ip[24];
            m[i] = (membuf_t){NULL, 0, 256};
            c[i] = NULL;
            snprintf(ip, sizeof ip, "%s%d", net, from + i);
            if (from + i > 254) continue;
            snprintf(url, sizeof url, "http://%s:8787/api.php?db_check_hash=true", ip);
            if (!(c[i] = make(url, &pinned))) continue;
            curl_easy_setopt(c[i], CURLOPT_CONNECTTIMEOUT_MS, 900L);
            curl_easy_setopt(c[i], CURLOPT_TIMEOUT_MS, 2500L);
            curl_easy_setopt(c[i], CURLOPT_WRITEFUNCTION, mem_write);
            curl_easy_setopt(c[i], CURLOPT_WRITEDATA, &m[i]);
            curl_multi_add_handle(all, c[i]);
        }
        do {
            int fds;
            if (curl_multi_perform(all, &left) != CURLM_OK) break;
            if (left) {
                curl_multi_wait(all, NULL, 0, 100, &fds);
                usleep(10000);
            }
        } while (left);
        for (int i = 0; i < AT_ONCE; i++) {
            if (!c[i]) continue;
            if (!ok && m[i].buf && !strncmp(m[i].buf, "{\"hash\"", 7)) {
                ok = true;
                snprintf(out, n, "http://%s%d:8787", net, from + i);
            }
            curl_multi_remove_handle(all, c[i]);
            curl_easy_cleanup(c[i]);
            free(m[i].buf);
        }
    }
    curl_multi_cleanup(all);
    return ok;
}

bool net_find(char* out, size_t n) {
    char mine[24] = "", net[24] = "";
    bool ok = false;
    if (plat_my_ip(mine, sizeof mine)) {
        snprintf(net, sizeof net, "%s", mine);
        strrchr(net, '.')[1] = 0;
        ok = find_in(net, out, n);
    }
    /* The console is sometimes behind a second router, a repeater or a hotspot and then has an address from
       another network than the computer. It can still reach the computer, so we also check the most common
       home networks. */
    static const char* const USUAL[] = {"192.168.1.",   "192.168.0.",  "192.168.8.",
                                        "192.168.100.", "192.168.50.", "10.0.0."};
    for (size_t i = 0; i < sizeof USUAL / sizeof *USUAL && !ok; i++)
        if (strcmp(USUAL[i], net)) ok = find_in(USUAL[i], out, n);
    log_info("[net] looking for the server (me: %s): %s", mine[0] ? mine : "?", ok ? out : "none");
    return ok;
}

char* net_ctl(const char* url, const char* method, int* code) {
    membuf_t m = {NULL, 0, 65536};
    struct curl_slist *pinned, *h = NULL;
    CURL* c = make(url, &pinned);
    long http = 0;
    *code = -CURLE_OUT_OF_MEMORY;
    if (!c) return NULL;
    h = curl_slist_append(h, "X-BTA-Control: 1");
    h = curl_slist_append(h, "Content-Length: 0");
    if (method) {
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
        curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    }
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &m);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 4L);
    CURLcode res = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &http);
    curl_easy_cleanup(c);
    curl_slist_free_all(pinned);
    curl_slist_free_all(h);
    *code = res == CURLE_OK ? (int)http : -(int)res;
    if (*code == 200) return m.buf ? m.buf : calloc(1, 1);
    free(m.buf);
    return NULL;
}

typedef struct {
    uint8_t* p;
    size_t n, cap;
} rbuf_t;

static size_t range_write(void* ptr, size_t sz, size_t nm, void* ud) {
    rbuf_t* b = ud;
    size_t n = sz * nm;
    /* the server does not know Range: stop instead of reading the whole movie */
    if (n > b->cap - b->n) return 0;
    memcpy(b->p + b->n, ptr, n);
    b->n += n;
    return n;
}

static int range_cancel(void* p, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)a, (void)b, (void)c, (void)d;
    return p && *(volatile int*)p;
}

long net_range(void** conn, const char* url, uint64_t from, size_t len, void* buf, volatile int* cancel) {
    typedef struct {
        CURL* c;
        struct curl_slist* pinned;
    } conn_t;

    conn_t* k = *conn;
    if (!k) {
        if (!(k = calloc(1, sizeof *k))) return -1;
        if (!(k->c = make(url, &k->pinned))) {
            free(k);
            return -1;
        }
        *conn = k;
    }
    rbuf_t b = {buf, 0, len};
    char r[64];
    snprintf(r, sizeof r, "%llu-%llu", (unsigned long long)from, (unsigned long long)(from + len - 1));
    curl_easy_setopt(k->c, CURLOPT_RANGE, r);
    curl_easy_setopt(k->c, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(k->c, CURLOPT_WRITEFUNCTION, range_write);
    curl_easy_setopt(k->c, CURLOPT_WRITEDATA, &b);
    curl_easy_setopt(k->c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(k->c, CURLOPT_XFERINFOFUNCTION, range_cancel);
    curl_easy_setopt(k->c, CURLOPT_XFERINFODATA, (void*)cancel);
    curl_easy_setopt(k->c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(k->c, CURLOPT_SOCKOPTFUNCTION, big_rcvbuf);
    CURLcode res = curl_easy_perform(k->c);
    if (res != CURLE_OK) return -(long)res;
    long code = 0;
    curl_easy_getinfo(k->c, CURLINFO_RESPONSE_CODE, &code);
    return code == 206 || from == 0 ? (long)b.n : -1000;
}

void net_range_close(void** conn) {
    struct {
        CURL* c;
        struct curl_slist* pinned;
    }* k = *conn;

    if (!k) return;
    curl_easy_cleanup(k->c);
    curl_slist_free_all(k->pinned);
    free(k);
    *conn = NULL;
}
