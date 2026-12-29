/* From PS4-Store by LightningMods (https://github.com/LightningMods/PS4-Store), GPL v3. Changed for Come2Store. */
#include "thread.h"
#include "covers.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "catalog.h"
#include "log.h"
#include "net.h"
#include "plat.h"

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO_FALLBACK
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include "stb_image.h"

/* Piglet has 36 MB of video memory for everything: 2:3 covers of 384x576 (864 KB), at most 26 at once (~22 MB)
   plus a 4 MB glyph atlas. At most 18 are visible on the screen. */
#define TEX_W 384
#define TEX_H 576
#define MAX_RESIDENT 26
#define UPLOADS_PER_FRAME 2
#define WORKERS 2

typedef enum { C_NONE, C_QUEUED, C_LOADING, C_DECODED, C_READY, C_FAILED } cstate_t;

typedef struct {
    cstate_t state;
    float prio;
    unsigned last_want;
    double ready_at, retry_at;
    uint8_t* px;
    image_t img;
} cover_t;

static cover_t* covers;
static int ncovers;
static unsigned frame_no = 1;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static pthread_t workers[WORKERS];
static volatile int quitting;

/* ------------------------------------------------------------------ pixels */

static uint8_t* resize_bilinear(const uint8_t* src, int sw, int sh, int dw, int dh) {
    uint8_t* dst = malloc((size_t)dw * dh * 4);
    if (!dst) return NULL;
    for (int y = 0; y < dh; y++) {
        float fy = (y + 0.5f) * sh / dh - 0.5f;
        int y0 = fy < 0 ? 0 : (int)fy, y1 = y0 + 1 < sh ? y0 + 1 : sh - 1;
        float ty = fy - y0;
        if (ty < 0) ty = 0;
        for (int x = 0; x < dw; x++) {
            float fx = (x + 0.5f) * sw / dw - 0.5f;
            int x0 = fx < 0 ? 0 : (int)fx, x1 = x0 + 1 < sw ? x0 + 1 : sw - 1;
            float tx = fx - x0;
            if (tx < 0) tx = 0;
            for (int c = 0; c < 4; c++) {
                float a = src[(y0 * sw + x0) * 4 + c], b = src[(y0 * sw + x1) * 4 + c];
                float d = src[(y1 * sw + x0) * 4 + c], e = src[(y1 * sw + x1) * 4 + c];
                float v = (a + (b - a) * tx) * (1 - ty) + (d + (e - d) * tx) * ty;
                dst[(y * dw + x) * 4 + c] = (uint8_t)(v + 0.5f);
            }
        }
    }
    return dst;
}

static void round_corners(uint8_t* px, int w, int h) {
    const float R = 14;
    for (int y = 0; y < (int)R; y++)
        for (int x = 0; x < (int)R; x++) {
            float dx = R - (x + 0.5f), dy = R - (y + 0.5f);
            float a = R - sqrtf(dx * dx + dy * dy) + 0.5f;
            a = a < 0 ? 0 : a > 1 ? 1 : a;
            int pts[4][2] = {{x, y}, {w - 1 - x, y}, {x, h - 1 - y}, {w - 1 - x, h - 1 - y}};
            for (int k = 0; k < 4; k++) {
                uint8_t* p = &px[(pts[k][1] * w + pts[k][0]) * 4 + 3];
                *p = (uint8_t)(*p * a);
            }
        }
}

/* cuts a rectangle of dw:dh proportions from the middle of the source and scales it to dw x dh */
static uint8_t* crop_fit(const uint8_t* px, int w, int h, int dw, int dh) {
    int cw = w, ch = (int)((long)w * dh / dw);
    if (ch > h) ch = h, cw = (int)((long)h * dw / dh);
    if (cw < 1 || ch < 1) return NULL;
    int ox = (w - cw) / 2, oy = (h - ch) / 2;
    uint8_t* c = malloc((size_t)cw * ch * 4);
    if (!c) return NULL;
    for (int y = 0; y < ch; y++) memcpy(c + (size_t)y * cw * 4, px + ((size_t)(y + oy) * w + ox) * 4, (size_t)cw * 4);
    /* halving before scaling, so that large pictures do not shimmer */
    while (cw >= dw * 2 && ch >= dh * 2) {
        int hw = cw / 2, hh = ch / 2;
        for (int y = 0; y < hh; y++)
            for (int x = 0; x < hw; x++)
                for (int k = 0; k < 4; k++) {
                    const uint8_t* q = c + ((size_t)y * 2 * cw + x * 2) * 4 + k;
                    c[((size_t)y * hw + x) * 4 + k] = (uint8_t)((q[0] + q[4] + q[cw * 4] + q[cw * 4 + 4] + 2) / 4);
                }
        cw = hw, ch = hh;
    }
    uint8_t* out = resize_bilinear(c, cw, ch, dw, dh);
    free(c);
    return out;
}

/* Box blur in one direction; step = distance between neighbours in pixels */
static void blur_line(float* v, float* tmp, int n, int stride, int r) {
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < n; i++) {
            float s = 0;
            for (int d = -r; d <= r; d++) {
                int q = i + d < 0 ? 0 : i + d >= n ? n - 1 : i + d;
                s += v[(q * stride) * 3 + k];
            }
            tmp[i] = s / (2 * r + 1);
        }
        for (int i = 0; i < n; i++) v[(i * stride) * 3 + k] = tmp[i];
    }
}

/* Square or landscape cover: stands whole in the middle, with its blurred and darkened copy behind. */
static uint8_t* poster(const uint8_t* px, int w, int h) {
    enum { SW = 48, SH = 72 };
    int iw = TEX_W, ih = (int)((long)TEX_W * h / w);
    if (ih > TEX_H) ih = TEX_H, iw = (int)((long)TEX_H * w / h);
    if (ih < 1) ih = 1;
    uint8_t* icon = crop_fit(px, w, h, iw, ih);
    uint8_t* tiny = crop_fit(px, w, h, SW, SH);
    uint8_t* out = NULL;
    static const int passes = 3;
    if (icon && tiny) {
        float(*f)[3] = malloc(sizeof(float) * 3 * SW * SH);
        float tmp[SH];
        if (f) {
            for (int i = 0; i < SW * SH; i++)
                for (int k = 0; k < 3; k++) f[i][k] = tiny[i * 4 + k] * (tiny[i * 4 + 3] / 255.f) + 21 * (1 - tiny[i * 4 + 3] / 255.f);
            for (int p = 0; p < passes; p++) {
                for (int y = 0; y < SH; y++) blur_line(f[y * SW], tmp, SW, 1, 6);
                for (int x = 0; x < SW; x++) blur_line(f[x], tmp, SH, SW, 6);
            }
            for (int i = 0; i < SW * SH; i++) {
                for (int k = 0; k < 3; k++) tiny[i * 4 + k] = (uint8_t)(f[i][k] * 0.5f);
                tiny[i * 4 + 3] = 255;
            }
            free(f);
            out = resize_bilinear(tiny, SW, SH, TEX_W, TEX_H);
        }
    }
    if (out) {
        int ox = (TEX_W - iw) / 2, oy = (TEX_H - ih) / 2;
        for (int y = 0; y < ih; y++)
            for (int x = 0; x < iw; x++) {
                const uint8_t* s = icon + ((size_t)y * iw + x) * 4;
                uint8_t* o = out + ((size_t)(y + oy) * TEX_W + x + ox) * 4;
                for (int k = 0; k < 3; k++) o[k] = (uint8_t)((s[k] * s[3] + o[k] * (255 - s[3])) / 255);
            }
    }
    free(icon), free(tiny);
    return out;
}

uint8_t* image_decode(const uint8_t* mem, size_t n, const char* path, int* w, int* h) {
    int comp;
    return mem ? stbi_load_from_memory(mem, (int)n, w, h, &comp, 4) : stbi_load(path, w, h, &comp, 4);
}

static const char* basename_of(const char* p) {
    const char* s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static void local_path(const app_t* a, char* out, size_t n) {
    if (a->cover_path[0]) snprintf(out, n, "%s/%s", plat_cover_dir(), basename_of(a->cover_path));
    else snprintf(out, n, "%s/%s_cover.png", plat_cover_dir(), a->tid);
}

static uint8_t* load_cover(const app_t* a) {
    char path[600];
    local_path(a, path, sizeof path);
    int w = 0, h = 0, comp;
    uint8_t* px = stbi_load(path, &w, &h, &comp, 4);
#if !defined(__ORBIS__)
    if (!px) {
        /* preview build: read straight from a local copy of the site's images/ folder when given one */
        const char* src = getenv("STORE_COVER_SOURCE");
        if (src) {
            char p2[700];
            snprintf(p2, sizeof p2, "%s/%s/cover.png", src, a->tid);
            px = stbi_load(p2, &w, &h, &comp, 4);
        }
    }
#endif
    if (!px && a->image_url[0] && !quitting) {
        /* one cover download at a time (decoding still runs on both workers) */
        static pthread_mutex_t dl_mu = PTHREAD_MUTEX_INITIALIZER;
        pthread_mutex_lock(&dl_mu);
        int r = quitting ? -1 : net_get_file(a->image_url, path, NULL, NULL, &quitting);
        pthread_mutex_unlock(&dl_mu);
        if (r == 0) px = stbi_load(path, &w, &h, &comp, 4);
        else unlink(path);
    }
    if (!px) return NULL;
    uint8_t* out = NULL;
    if (w > 0 && h > 0 && w <= 8192 && h <= 8192) out = (float)w / h < 0.85f ? crop_fit(px, w, h, TEX_W, TEX_H) : poster(px, w, h);
    stbi_image_free(px);
    if (out) round_corners(out, TEX_W, TEX_H);
    return out;
}

static void* worker(void* arg) {
    (void)arg;
    while (!quitting) {
        pthread_mutex_lock(&mu);
        int pick = -1;
        while (!quitting) {
            float best = 1e9f;
            for (int i = 0; i < ncovers; i++) {
                cover_t* c = &covers[i];
                if (c->state == C_QUEUED && c->prio < best && frame_no - c->last_want < 8) best = c->prio, pick = i;
            }
            if (pick >= 0) break;
            pthread_cond_wait(&cv, &mu);
        }
        if (quitting) {
            pthread_mutex_unlock(&mu);
            break;
        }
        covers[pick].state = C_LOADING;
        pthread_mutex_unlock(&mu);

        uint8_t* px = load_cover(&catalog.apps[pick]);

        pthread_mutex_lock(&mu);
        if (px) {
            covers[pick].px = px;
            covers[pick].state = C_DECODED;
        } else {
            covers[pick].state = C_FAILED;
            covers[pick].retry_at = -1; /* set on the main thread */
        }
        pthread_mutex_unlock(&mu);
    }
    return NULL;
}

/* ------------------------------------------------------------------ main thread API */

void covers_init(int n) {
    covers = calloc(n, sizeof(cover_t));
    ncovers = n;
    quitting = 0;
    mkdir(plat_cover_dir(), 0777);
    for (int i = 0; i < WORKERS; i++) thread_start(&workers[i], worker, NULL);
}

void covers_shutdown(void) {
    if (!covers) return;
    pthread_mutex_lock(&mu);
    quitting = 1;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
    for (int i = 0; i < WORKERS; i++) pthread_join(workers[i], NULL);
    for (int i = 0; i < ncovers; i++) {
        free(covers[i].px);
        gfx_image_free(&covers[i].img);
    }
    free(covers);
    covers = NULL;
    ncovers = 0;
}

void covers_want(int i, float prio) {
    if (i < 0 || i >= ncovers) return;
    cover_t* c = &covers[i];
    c->last_want = frame_no;
    c->prio = prio;
    if (c->state == C_NONE) {
        pthread_mutex_lock(&mu);
        if (c->state == C_NONE) c->state = C_QUEUED;
        pthread_cond_signal(&cv);
        pthread_mutex_unlock(&mu);
    }
}

const image_t* covers_get(int i, double now, float* fade) {
    *fade = 0;
    if (i < 0 || i >= ncovers || covers[i].state != C_READY) return NULL;
    float t = (float)((now - covers[i].ready_at) / 0.5);
    *fade = t > 1 ? 1 : t < 0 ? 0 : t;
    return &covers[i].img;
}

/* frees the longest-unwanted resident cover; false when every resident one is still in use */
static bool evict_one(void) {
    int victim = -1;
    unsigned oldest = frame_no;
    for (int i = 0; i < ncovers; i++)
        if (covers[i].state == C_READY && covers[i].last_want < oldest) oldest = covers[i].last_want, victim = i;
    if (victim < 0 || frame_no - oldest < 2) return false;
    gfx_image_free(&covers[victim].img);
    covers[victim].state = C_NONE;
    return true;
}

void covers_update(double now) {
    int uploads = 0, resident = 0, queued = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < ncovers; i++)
        if (covers[i].state == C_READY) resident++;
    for (int i = 0; i < ncovers; i++) {
        cover_t* c = &covers[i];
        /* decoded but scrolled away before its upload: drop the pixels instead of holding them */
        if (c->state == C_DECODED && frame_no - c->last_want > 30) {
            free(c->px);
            c->px = NULL;
            c->state = C_NONE;
            continue;
        }
        /* never go over the GPU budget: make room first, or leave it decoded until there is room */
        if (c->state == C_DECODED && uploads < UPLOADS_PER_FRAME && resident >= MAX_RESIDENT && evict_one()) resident--;
        if (c->state == C_DECODED && uploads < UPLOADS_PER_FRAME && resident < MAX_RESIDENT) {
            if (gfx_image_from_rgba(&c->img, c->px, TEX_W, TEX_H)) {
                c->state = C_READY;
                c->ready_at = now;
                resident++;
            } else {
                c->state = C_FAILED;
                c->retry_at = now + 30;
            }
            free(c->px);
            c->px = NULL;
            uploads++;
        }
        if (c->state == C_FAILED && c->retry_at < 0) c->retry_at = now + 60;
        if (c->state == C_FAILED && now > c->retry_at && frame_no - c->last_want < 2) c->state = C_QUEUED;
        /* a queued cover that scrolled out of view goes back to idle */
        if (c->state == C_QUEUED && frame_no - c->last_want > 30) c->state = C_NONE;
        if (c->state == C_QUEUED) queued++;
    }
    /* a cover can be re-wanted without a fresh signal after a worker went to sleep; keep them awake */
    if (uploads || queued) pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
    frame_no++;
}
