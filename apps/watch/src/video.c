/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/*
 * Movies through FFmpeg: the processor decodes, and the picture goes to the screen as an ordinary texture
 * (like covers in Come2Store), because the PS4 has no shader compiler. Thread layout and seeking after
 * OrbisMozi (goph-R, MIT, see NOTICE).
 *
 *   reading    packets from the file on the computer (remote.c) into two queues, subtitles right away
 *   picture    decodes and converts to RGBA
 *   sound      decodes into a 48 kHz stereo buffer the speaker thread takes from
 *   drawing    shows a frame once the sound clock reaches its time
 *
 * Seeking increases `serial`; everything made under the old number is thrown away.
 */
#include "video.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include "gfx.h"
#include "lang.h"
#include "log.h"
#include "net.h"
#include "plat.h"
#include "usb.h"
#include "remote.h"
#include "thread.h"

#define NET_MEM (40u << 20)
#define Q_CAP 2048
#define Q_ENOUGH 48
#define Q_BYTES (24 << 20)
#define PICS 4 /* ready RGBA frames */
#define RATE 48000
#define RING (RATE / 2) /* half a second of sound */
#define LATENCY 0.03    /* buffer of the speaker and the mixer */
#define CUES 256
#define TRACKS 24

typedef struct {
    AVPacket* p[Q_CAP];
    int head, n;
    int64_t bytes;
} queue_t;

typedef struct {
    double a, b;
    int stream; /* -1: a subtitle file next to the movie */
    char t[300];
} cue_t;

typedef struct {
    uint8_t* px;
    double pts;
    /* w: texture width (a multiple of 16), vis_w: how much of it is the picture */
    int serial, w, h, vis_w;
    float aspect;
} pic_t;

static struct {
    AVFormatContext* fmt;
    AVCodecContext *vdec, *adec, *sdec[TRACKS];
    AVIOContext* io;
    /* sub: index in subs, -1 off, -2 the file next to the movie */
    int vi, ai, ai_want, audio[TRACKS], n_audio, subs[TRACKS], n_subs, sub;
    int64_t pos;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    queue_t vq, aq;
    bool eof, vdone, adone, quit, ready, seek_req, live;
    int serial;
    double seek_to, seek_from, origin, duration;
    cue_t cue[CUES];
    int cue_at;
    cue_t* ext;
    int n_ext;
    pic_t pic[PICS];
    int pic_at, pic_n;
    size_t pic_cap;
    int16_t ring[RING * 2];
    int r_at, r_n, r_serial;
    double r_pts, clock_pts, clock_t0; /* time of the first sample in the buffer; the clock */
    bool clock_ok;
    char bad[160]; /* reason of an error in a thread */
    unsigned decoded, late, conv_n, under;
    double conv_ms;
} P;

static vstate_t state = V_OFF;
static char err[160], url_now[600], subs_now[600];
static uint64_t size_now;
static double start_at, opened_at, pos_now, wall_pts, wall_t0, last_log, pause_t0;
static bool paused, have_pic, audio_live;
static int shown_serial;
static unsigned shown, up_n, shown_logged;
static double up_ms;
static uint8_t* net_mem;
static image_t tex[2];
static int tex_now;
static float tex_aspect = 16.f / 9, tex_part = 1;
static pthread_t th_open, th_video, th_audio;
static bool on_open, on_video, on_audio;
static volatile int volume = 100;
static volatile double sync_by, subs_by; /* seconds */

#define LOCK pthread_mutex_lock(&P.mu)
#define UNLOCK pthread_mutex_unlock(&P.mu)
#define WAKE pthread_cond_broadcast(&P.cv)
#define WAIT pthread_cond_wait(&P.cv, &P.mu)

static void ff_log(void* a, int level, const char* f, va_list v) {
    static int left = 60;
    if (level > AV_LOG_WARNING || left <= 0) return;
    char m[300];
    int prefix = 1;
    av_log_format_line2(a, level, f, v, m, sizeof m, &prefix);
    size_t n = strlen(m);
    while (n && m[n - 1] == '\n') m[--n] = 0;
    if (n) {
        left--;
        log_info("[ffmpeg] %s", m);
    }
}

/* ------------------------------------------------------------------ file */

static int io_read(void* o, uint8_t* buf, int len) {
    (void)o;
    int n = remote_read(buf, (uint64_t)P.pos, (uint32_t)len);
    if (n <= 0) return n < 0 ? AVERROR(EIO) : AVERROR_EOF;
    P.pos += n;
    return n;
}

static int64_t io_seek(void* o, int64_t to, int how) {
    (void)o;
    if (how & AVSEEK_SIZE) return (int64_t)size_now;
    how &= ~AVSEEK_FORCE;
    if (how == SEEK_CUR)
        to += P.pos;
    else if (how == SEEK_END)
        to += (int64_t)size_now;
    if (to < 0) return AVERROR(EINVAL);
    return P.pos = to;
}

static int interrupted(void* o) {
    (void)o;
    return P.quit;
}

/* ------------------------------------------------------------------ queues (under P.mu) */

static void q_clear(queue_t* q) {
    for (; q->n; q->n--) {
        av_packet_free(&q->p[q->head]);
        q->head = (q->head + 1) % Q_CAP;
    }
    q->bytes = 0;
}

static bool q_full(void) {
    if (P.vq.n >= Q_CAP - 1 || P.aq.n >= Q_CAP - 1 || P.vq.bytes + P.aq.bytes > Q_BYTES) return true;
    return P.vq.n >= Q_ENOUGH && (P.ai < 0 || P.aq.n >= Q_ENOUGH);
}

/* 1: a packet, 0: end of file, -1: closing */
static int q_pop(queue_t* q, AVPacket** out, int* serial) {
    LOCK;
    while (!P.quit && !q->n && !P.eof) WAIT;
    int rc = P.quit ? -1 : q->n > 0;
    *serial = P.serial;
    *out = NULL;
    if (rc == 1) {
        *out = q->p[q->head];
        q->head = (q->head + 1) % Q_CAP;
        q->n--;
        q->bytes -= (*out)->size;
        WAKE;
    }
    UNLOCK;
    return rc;
}

/* ------------------------------------------------------------------ subtitles */

static void clean(char* s) { /* without the {..} and <..> tags, without empty ends */
    char *o = s, *p = s;
    while (*p) {
        char* e;
        if (*p == '{' && (e = strchr(p, '}')))
            p = e + 1;
        else if (*p == '<' && (e = strchr(p, '>')) && e - p < 40)
            p = e + 1;
        else if (*p == '\r')
            p++;
        else
            *o++ = *p++;
    }
    while (o > s && (o[-1] == '\n' || o[-1] == ' ')) o--;
    *o = 0;
}

static void ass_text(const char* a, char* o, size_t n) {
    size_t k = 0;
    for (int c = 0; c < 8 && *a; a++) c += *a == ',';
    while (*a && k + 1 < n) {
        if (a[0] == '\\' && (a[1] == 'N' || a[1] == 'n')) {
            o[k++] = '\n';
            a += 2;
        } else if (a[0] == '\\' && a[1] == 'h') {
            o[k++] = ' ';
            a += 2;
        } else
            o[k++] = *a++;
    }
    o[k] = 0;
    /* a cut UTF-8 character */
    while (k && ((unsigned char)o[k - 1] & 0xC0) == 0x80 && *a) o[--k] = 0;
    clean(o);
}

static void sub_packet(AVPacket* p) {
    for (int i = 0; i < P.n_subs; i++) {
        if (P.subs[i] != p->stream_index || !P.sdec[i]) continue;
        AVSubtitle s;
        int got = 0;
        if (avcodec_decode_subtitle2(P.sdec[i], &s, &got, p) < 0 || !got) return;
        double tb = av_q2d(P.fmt->streams[p->stream_index]->time_base);
        double a = (p->pts != AV_NOPTS_VALUE ? p->pts * tb : 0) + s.start_display_time / 1000.0;
        double d = p->duration > 0                                          ? p->duration * tb
                   : s.end_display_time && s.end_display_time != UINT32_MAX ? s.end_display_time / 1000.0
                                                                            : 4;
        for (unsigned k = 0; k < s.num_rects; k++) {
            cue_t c = {.a = a, .b = a + d, .stream = p->stream_index};
            if (s.rects[k]->ass)
                ass_text(s.rects[k]->ass, c.t, sizeof c.t);
            else if (s.rects[k]->text) {
                snprintf(c.t, sizeof c.t, "%s", s.rects[k]->text);
                clean(c.t);
            }
            if (!c.t[0]) continue;
            LOCK;
            P.cue[P.cue_at] = c;
            P.cue_at = (P.cue_at + 1) % CUES;
            UNLOCK;
        }
        avsubtitle_free(&s);
        return;
    }
}

/* A file next to the movie, already UTF-8: SRT or MicroDVD ({frame}{frame}text|second line) */
static void load_ext(double fps) {
    if (!subs_now[0]) return;
    char* t = subs_now[0] == '/' ? local_subs(subs_now) : net_get_text(subs_now, 4 << 20);
    if (!t) return;
    int cap = 0;
    for (char* c = t; *c; c++) cap += *c == '\n';
    P.ext = calloc((size_t)cap + 2, sizeof *P.ext);
    cue_t* cur = NULL;
    for (char *l = t, *e; P.ext && l && *l; l = e) {
        e = strchr(l, '\n');
        if (e) *e++ = 0;
        size_t n = strlen(l);
        while (n && (l[n - 1] == '\r' || l[n - 1] == ' ')) l[--n] = 0;
        int h1, m1, s1, x1, h2, m2, s2, x2, used = 0;
        if (sscanf(l, "%d:%d:%d%*[,.]%d --> %d:%d:%d%*[,.]%d", &h1, &m1, &s1, &x1, &h2, &m2, &s2, &x2) == 8) {
            cur = &P.ext[P.n_ext++];
            cur->a = h1 * 3600 + m1 * 60 + s1 + x1 / 1000.0;
            cur->b = h2 * 3600 + m2 * 60 + s2 + x2 / 1000.0;
        } else if (sscanf(l, "{%d}{%d}%n", &x1, &x2, &used) == 2 && used) {
            cue_t* c = &P.ext[P.n_ext++];
            c->a = x1 / fps;
            c->b = x2 / fps;
            snprintf(c->t, sizeof c->t, "%s", l + used);
            for (char* k = c->t; *k; k++)
                if (*k == '|') *k = '\n';
            clean(c->t);
        } else if (!n)
            cur = NULL;
        else if (cur) {
            size_t k = strlen(cur->t);
            snprintf(cur->t + k, sizeof cur->t - k, "%s%s", k ? "\n" : "", l);
        }
    }
    for (int i = 0; i < P.n_ext; i++) clean(P.ext[i].t);
    free(t);
    log_info("[film] subtitles next to the movie: %d", P.n_ext);
}

/* ------------------------------------------------------------------ opening and reading */

static AVCodecContext* decoder(AVStream* st, int threads) {
    const AVCodec* c = avcodec_find_decoder(st->codecpar->codec_id);
    AVCodecContext* x = c ? avcodec_alloc_context3(c) : NULL;
    if (!x) return NULL;
    x->thread_count = threads;
    x->pkt_timebase = st->time_base;
    int rc = avcodec_parameters_to_context(x, st->codecpar);
    if (rc >= 0) rc = avcodec_open2(x, c, NULL);
    if (rc < 0) {
        log_warn("[film] decoder %s: %s", c->name, av_err2str(rc));
        avcodec_free_context(&x);
    }
    return x;
}

static const char* lang(AVStream* s) {
    AVDictionaryEntry* e = av_dict_get(s->metadata, "language", NULL, 0);
    return e && strcmp(e->value, "und") ? e->value : "";
}

/* a track in the person's language, not always the app's: the app is in English until someone chooses */
static bool ours(AVStream* s) {
    return !strcmp(lang(s), lang_films_pl() ? "pol" : "eng") ||
           !strcmp(lang(s), lang_films_pl() ? "pl" : "en");
}

static const char* lost(void) {
    return url_now[0] == '/' ? "Can't read the USB drive. Is it plugged in?" : "Lost connection to your PC";
}

static bool open_film(void) {
    if (!remote_open(url_now, size_now, net_mem, NET_MEM)) {
        snprintf(P.bad, sizeof P.bad, "%s", lost());
        return false;
    }
    uint8_t* b = av_malloc(1 << 18);
    P.io = b ? avio_alloc_context(b, 1 << 18, 0, NULL, io_read, NULL, io_seek) : NULL;
    P.fmt = avformat_alloc_context();
    if (!P.io || !P.fmt) {
        snprintf(P.bad, sizeof P.bad, "Out of memory");
        return false;
    }
    P.fmt->pb = P.io;
    P.fmt->interrupt_callback.callback = interrupted;
    int rc = avformat_open_input(&P.fmt, "", NULL, NULL);
    if (rc >= 0) rc = avformat_find_stream_info(P.fmt, NULL);
    if (rc < 0) {
        log_error("[film] opening: %s", av_err2str(rc));
        snprintf(P.bad, sizeof P.bad, "%s", remote_failed() ? lost() : "Can't open this file");
        return false;
    }
    P.vi = av_find_best_stream(P.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    P.ai = av_find_best_stream(P.fmt, AVMEDIA_TYPE_AUDIO, -1, P.vi, NULL, 0);
    if (P.vi < 0) {
        snprintf(P.bad, sizeof P.bad, "This file has no video");
        return false;
    }
    for (unsigned i = 0; i < P.fmt->nb_streams; i++) {
        AVStream* s = P.fmt->streams[i];
        const AVCodecDescriptor* d = avcodec_descriptor_get(s->codecpar->codec_id);
        bool known = avcodec_find_decoder(s->codecpar->codec_id) != NULL;
        s->discard = AVDISCARD_ALL;
        if (s->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && known && P.n_audio < TRACKS) {
            /* our language, if there is one */
            if (ours(s) && P.ai >= 0 && !ours(P.fmt->streams[P.ai])) P.ai = (int)i;
            P.audio[P.n_audio++] = (int)i;
        } else if (s->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE && known && d &&
                   (d->props & AV_CODEC_PROP_TEXT_SUB) && P.n_subs < TRACKS) {
            if ((P.sdec[P.n_subs] = decoder(s, 1))) {
                s->discard = AVDISCARD_DEFAULT;
                P.subs[P.n_subs++] = (int)i;
            }
        }
    }
    AVStream* v = P.fmt->streams[P.vi];
    v->discard = AVDISCARD_DEFAULT;
    if (v->codecpar->width > 1920 || v->codecpar->height > 1088) {
        snprintf(P.bad, sizeof P.bad, "The video is too large, 1920x1080 at most");
        return false;
    }
    bool big = v->codecpar->width > 1280 || v->codecpar->height > 720;
    if (!(P.vdec = decoder(v, big ? 6 : 4))) {
        snprintf(P.bad, sizeof P.bad, tr("Unknown video format (%s)"),
                 avcodec_get_name(v->codecpar->codec_id));
        return false;
    }
    if (P.ai >= 0 && !(P.adec = decoder(P.fmt->streams[P.ai], 1))) P.ai = -1;
    if (P.ai >= 0) P.fmt->streams[P.ai]->discard = AVDISCARD_DEFAULT;
    P.ai_want = P.ai;
    P.origin = P.fmt->start_time != AV_NOPTS_VALUE ? P.fmt->start_time / (double)AV_TIME_BASE : 0;
    P.duration = P.fmt->duration > 0 ? P.fmt->duration / (double)AV_TIME_BASE : 0;
    double fps = v->avg_frame_rate.num > 0 ? av_q2d(v->avg_frame_rate) : 25;
    P.sub = -1;
    load_ext(fps);
    if (P.n_ext) P.sub = -2; /* someone put subtitles next to the movie, so they want them */
    if (P.sub == -1 && P.ai >= 0 && lang(P.fmt->streams[P.ai])[0] &&
        !ours(P.fmt->streams[P.ai])) /* foreign sound: our subtitles by themselves */
        for (int i = 0; i < P.n_subs && P.sub == -1; i++)
            if (ours(P.fmt->streams[P.subs[i]])) P.sub = i;
    log_info("[film] %s: %s %dx%d %.2f fps, sound %s %d Hz %d ch., tracks %d, subtitles %d+%d, %.0f s",
             P.fmt->iformat->name, avcodec_get_name(v->codecpar->codec_id), v->codecpar->width,
             v->codecpar->height, fps,
             P.ai < 0 ? "missing" : avcodec_get_name(P.fmt->streams[P.ai]->codecpar->codec_id),
             P.ai < 0 ? 0 : P.fmt->streams[P.ai]->codecpar->sample_rate,
             P.ai < 0 ? 0 : P.fmt->streams[P.ai]->codecpar->ch_layout.nb_channels, P.n_audio, P.n_subs,
             P.n_ext, P.duration);
    return true;
}

static void* video_job(void*);
static void* audio_job(void*);

static void* open_job(void* a) {
    (void)a;
    if (!open_film()) {
        LOCK;
        if (!P.bad[0]) snprintf(P.bad, sizeof P.bad, "Can't open this file");
        UNLOCK;
        return NULL;
    }
    LOCK;
    if (start_at > 5) {
        P.seek_req = true;
        P.seek_to = P.origin + start_at;
        P.seek_from = P.seek_to + 1;
    }
    UNLOCK;
    on_video = thread_start(&th_video, video_job, NULL) == 0;
    on_audio = P.ai >= 0 && thread_start(&th_audio, audio_job, (void*)(intptr_t)P.ai) == 0;
    LOCK;
    if (!on_video) snprintf(P.bad, sizeof P.bad, "Out of memory");
    P.ready = true;
    UNLOCK;
    for (;;) {
        LOCK;
        while (!P.quit && !P.seek_req && (P.eof || q_full())) WAIT;
        bool quit = P.quit, seek = P.seek_req;
        double to = P.seek_to, from = P.seek_from;
        int want = P.ai_want;
        UNLOCK;
        if (quit) return NULL;
        /* to a key frame on the side the jump went to, so that every press does something */
        if (seek) {
            int64_t ts = (int64_t)(to * AV_TIME_BASE), d = (int64_t)((to - from) * AV_TIME_BASE);
            int rc = avformat_seek_file(P.fmt, -1, d > 0 ? ts - d + 2 : INT64_MIN, ts,
                                        d < 0 ? ts - d - 2 : INT64_MAX, 0);
            if (rc < 0) rc = avformat_seek_file(P.fmt, -1, INT64_MIN, ts, INT64_MAX, 0);
            log_info("[film] seek to %.0f s: %s", to - P.origin, rc < 0 ? av_err2str(rc) : "ok");
            if (rc >= 0 && want >= 0 && P.ai >= 0 && want != P.ai) {
                P.fmt->streams[P.ai]->discard = AVDISCARD_ALL;
                P.fmt->streams[want]->discard = AVDISCARD_DEFAULT;
            }
            LOCK;
            if (rc >= 0) {
                q_clear(&P.vq);
                q_clear(&P.aq);
                memset(P.cue, 0, sizeof P.cue);
                if (P.ai >= 0 && want >= 0) P.ai = want;
                P.serial++;
                P.eof = P.vdone = P.adone = P.clock_ok = false;
                P.r_n = 0;
            }
            if (P.seek_to == to) P.seek_req = false;
            WAKE;
            UNLOCK;
            continue;
        }
        AVPacket* p = av_packet_alloc();
        int rc = p ? av_read_frame(P.fmt, p) : AVERROR(ENOMEM);
        if (rc < 0) {
            if (rc != AVERROR_EOF) log_warn("[film] reading: %s", av_err2str(rc));
            av_packet_free(&p);
            LOCK;
            P.eof = true;
            WAKE;
            UNLOCK;
            continue;
        }
        queue_t* q = p->stream_index == P.vi ? &P.vq : p->stream_index == P.ai ? &P.aq : NULL;
        if (!q) {
            sub_packet(p);
            av_packet_free(&p);
            continue;
        }
        LOCK;
        q->p[(q->head + q->n++) % Q_CAP] = p;
        q->bytes += p->size;
        WAKE;
        UNLOCK;
    }
}

/* ------------------------------------------------------------------ clock */

/* the movie time heard now; NAN when the sound has not started yet (under P.mu) */
static double clock_now(double now) {
    if (audio_live && P.ai >= 0) {
        /* the sound ended before the picture: the clock goes on by itself */
        bool out = P.adone && !P.r_n;
        if (P.clock_ok) {
            double d = paused ? 0 : now - P.clock_t0;
            return P.clock_pts - LATENCY - sync_by + (d > 0.2 && !out ? 0.2 : d);
        }
        if (!out && !P.r_n) return NAN;
    }
    return shown_serial == P.serial ? wall_pts + ((paused ? pause_t0 : now) - wall_t0) : NAN;
}

/* ------------------------------------------------------------------ picture */

static void* video_job(void* arg) {
    (void)arg;
    AVStream* st = P.fmt->streams[P.vi];
    double tb = av_q2d(st->time_base),
           step = st->avg_frame_rate.num > 0 ? 1 / av_q2d(st->avg_frame_rate) : 0.04, next = 0;
    struct SwsContext* sws = NULL;
    int sw = 0, sh = 0, sf = -1, mine = 0, dw = 0, dh = 0, skipped = 0;
    AVFrame* f = av_frame_alloc();
    bool stop = !f;
    while (!stop) {
        AVPacket* p;
        int serial, got = q_pop(&P.vq, &p, &serial);
        if (got < 0) break;
        if (serial != mine) {
            avcodec_flush_buffers(P.vdec);
            mine = serial;
        }
        avcodec_send_packet(P.vdec, p);
        av_packet_free(&p);
        while (!stop && avcodec_receive_frame(P.vdec, f) == 0) {
            double pts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp * tb : next;
            next = pts + step;
            LOCK;
            while (!P.quit && P.serial == mine && P.pic_n == PICS) WAIT;
            stop = P.quit;
            double c = clock_now(plat_now());
            bool old = P.serial != mine, late = !isnan(c) && pts < c - 0.1 && skipped < 10;
            int slot = (P.pic_at + P.pic_n) % PICS;
            P.decoded++;
            if (late && !old) P.late++;
            UNLOCK;
            if (stop || old || late) {
                skipped = late ? skipped + 1 : 0;
                av_frame_unref(f);
                continue;
            }
            skipped = 0;
            if (!sws || f->width != sw || f->height != sh || f->format != sf) {
                sws_freeContext(sws);
                sw = f->width;
                sh = f->height;
                sf = f->format;
                dw = sw;
                dh = sh;
                /* bigger than the screen: scale down while converting colors */
                if (dw > VW || dh > VH) {
                    double k = fmin((double)VW / dw, (double)VH / dh);
                    dw = (int)(dw * k) & ~1;
                    dh = (int)(dh * k) & ~1;
                }
                sws =
                    sws_getContext(sw, sh, sf, dw, dh, AV_PIX_FMT_RGBA, SWS_FAST_BILINEAR, NULL, NULL, NULL);
                if (sws) {
                    const int* k =
                        sws_getCoefficients(f->colorspace == AVCOL_SPC_BT709 ||
                                                    (f->colorspace == AVCOL_SPC_UNSPECIFIED && sh >= 700)
                                                ? SWS_CS_ITU709
                                            : f->colorspace == AVCOL_SPC_BT2020_NCL ? SWS_CS_BT2020
                                                                                    : SWS_CS_ITU601);
                    sws_setColorspaceDetails(sws, k, f->color_range == AVCOL_RANGE_JPEG,
                                             sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
                }
                size_t need = (size_t)((dw + 15) & ~15) * 4 * (size_t)dh + 64;
                LOCK;
                while (!P.quit && P.pic_n) WAIT; /* we replace the buffers when nobody uses them */
                bool ok = sws != NULL;
                slot = P.pic_at;
                if (need > P.pic_cap)
                    for (int i = 0; i < PICS; i++) {
                        av_free(P.pic[i].px);
                        if (!(P.pic[i].px = av_malloc(need))) ok = false;
                    }
                if (ok && need > P.pic_cap) P.pic_cap = need;
                if (!ok) snprintf(P.bad, sizeof P.bad, "Not enough memory for video");
                stop = !ok || P.quit;
                UNLOCK;
                log_info("[film] picture %dx%d %s -> %dx%d", sw, sh, av_get_pix_fmt_name(sf), dw, dh);
                if (stop) break;
            }
            pic_t* o = &P.pic[slot];
            double t0 = plat_now();
            int tw = (dw + 15) & ~15, stride[4] = {tw * 4};
            uint8_t* dst[4] = {o->px};
            sws_scale(sws, (const uint8_t* const*)f->data, f->linesize, 0, sh, dst, stride);
            for (int y = 0; tw != dw && y < dh; y++) /* the strip that pads to 16: black */
                for (int x = dw; x < tw; x++) ((uint32_t*)o->px)[y * tw + x] = 0xFF000000u;
            AVRational sar = av_guess_sample_aspect_ratio(P.fmt, st, f);
            o->aspect = (float)sw / (float)sh * (sar.num > 0 && sar.den > 0 ? (float)av_q2d(sar) : 1);
            o->w = tw;
            o->h = dh;
            o->vis_w = dw;
            o->pts = pts;
            o->serial = mine;
            av_frame_unref(f);
            LOCK;
            P.conv_ms += (plat_now() - t0) * 1000;
            P.conv_n++;
            P.pic_n++;
            WAKE;
            UNLOCK;
        }
        if (!got && !stop) { /* end of the movie: wait for a seek or for closing */
            LOCK;
            P.vdone = true;
            WAKE;
            while (!P.quit && P.serial == mine) WAIT;
            stop = P.quit;
            UNLOCK;
        }
    }
    av_frame_free(&f);
    sws_freeContext(sws);
    LOCK;
    P.vdone = true;
    WAKE;
    UNLOCK;
    return NULL;
}

/* ------------------------------------------------------------------ sound */

static void* audio_job(void* arg) {
    int idx = (int)(intptr_t)arg, mine = 0, rate = 0, fmt = -1, cap = 0;
    double tb = av_q2d(P.fmt->streams[idx]->time_base), next = NAN;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO, in = {0};
    SwrContext* swr = NULL;
    int16_t* buf = NULL;
    AVFrame* f = av_frame_alloc();
    bool stop = !f;
    while (!stop) {
        AVPacket* p;
        int serial, got = q_pop(&P.aq, &p, &serial);
        if (got < 0) break;
        if (P.ai < 0) { /* the speaker did not start */
            av_packet_free(&p);
            break;
        }
        if (serial != mine) {
            mine = serial;
            next = NAN;
            swr_free(&swr);
            if (idx != P.ai) { /* another track */
                idx = P.ai;
                tb = av_q2d(P.fmt->streams[idx]->time_base);
                avcodec_free_context(&P.adec);
                P.adec = decoder(P.fmt->streams[idx], 1);
            } else if (P.adec)
                avcodec_flush_buffers(P.adec);
        }
        if (P.adec) avcodec_send_packet(P.adec, p);
        av_packet_free(&p);
        while (P.adec && !stop && avcodec_receive_frame(P.adec, f) == 0) {
            if (!swr || f->sample_rate != rate || f->format != fmt ||
                av_channel_layout_compare(&f->ch_layout, &in)) {
                swr_free(&swr);
                av_channel_layout_uninit(&in);
                av_channel_layout_copy(&in, &f->ch_layout);
                rate = f->sample_rate;
                fmt = f->format;
                if (swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, RATE, &in, fmt, rate, 0, NULL) <
                        0 ||
                    swr_init(swr) < 0) {
                    log_warn("[film] cannot convert this sound");
                    swr_free(&swr);
                    av_frame_unref(f);
                    break;
                }
            }
            int most = swr_get_out_samples(swr, f->nb_samples);
            if (most > cap) {
                cap = most + 1024;
                av_free(buf);
                buf = av_malloc((size_t)cap * 4);
            }
            if (!buf) {
                stop = true;
                break;
            }
            uint8_t* o = (uint8_t*)buf;
            int n = swr_convert(swr, &o, cap, (const uint8_t**)f->extended_data, f->nb_samples), at = 0;
            double pts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp * tb
                         : isnan(next)                              ? P.origin
                                                                    : next;
            next = pts + (double)f->nb_samples / f->sample_rate;
            av_frame_unref(f);
            LOCK;
            while (at < n && !P.quit && P.serial == mine) {
                if (P.r_n == RING) {
                    WAIT;
                    continue;
                }
                if (!P.r_n) P.r_at = 0;
                P.r_pts = pts + (double)at / RATE - (double)P.r_n / RATE;
                P.r_serial = mine;
                int w = (P.r_at + P.r_n) % RING, k = RING - P.r_n;
                if (k > n - at) k = n - at;
                if (k > RING - w) k = RING - w;
                memcpy(P.ring + w * 2, buf + at * 2, (size_t)k * 4);
                P.r_n += k;
                at += k;
            }
            stop = P.quit;
            UNLOCK;
        }
        if (!got && !stop) {
            LOCK;
            P.adone = true;
            WAKE;
            while (!P.quit && P.serial == mine) WAIT;
            stop = P.quit;
            UNLOCK;
        }
    }
    av_frame_free(&f);
    swr_free(&swr);
    av_channel_layout_uninit(&in);
    av_free(buf);
    LOCK;
    P.adone = true;
    WAKE;
    UNLOCK;
    return NULL;
}

/* speaker thread: never waits for the decoder */
static void speaker(int16_t* out, int n, void* user) {
    (void)user;
    static int16_t last[2];
    static bool fresh = true;
    int k = 0;
    LOCK;
    /* after a seek the sound starts together with the picture, otherwise the clock runs ahead of the first
     * frame */
    bool go = !paused && P.r_serial == P.serial && P.live && P.r_n;
    if (go && !P.clock_ok) { /* the start: exactly with the first frame */
        double w = wall_pts + plat_now() - wall_t0, early = (w - P.r_pts) * RATE;
        if (early < -0.05 * RATE)
            go = false;
        else if (early > 0.02 * RATE) {
            int skip = early > P.r_n ? P.r_n : (int)early;
            P.r_at = (P.r_at + skip) % RING;
            P.r_n -= skip;
            P.r_pts += (double)skip / RATE;
            WAKE;
            go = P.r_n > 0;
        }
    }
    if (go) {
        k = P.r_n < n ? P.r_n : n;
        for (int i = 0; i < k; i++) {
            out[i * 2] = P.ring[(P.r_at + i) % RING * 2];
            out[i * 2 + 1] = P.ring[(P.r_at + i) % RING * 2 + 1];
        }
        P.r_at = (P.r_at + k) % RING;
        P.r_n -= k;
        P.r_pts += (double)k / RATE;
        P.clock_pts = P.r_pts;
        P.clock_t0 = plat_now();
        P.clock_ok = true;
        if (k < n && !P.adone) P.under++;
        WAKE;
    }
    UNLOCK;
    if (k && fresh)
        for (int i = 0; i < k; i++) {
            out[i * 2] = (int16_t)(out[i * 2] * i / k);
            out[i * 2 + 1] = (int16_t)(out[i * 2 + 1] * i / k);
        }
    /* the ear hears logarithmically, so half of the slider is a quarter of the signal */
    int v = volume;
    if (v < 100)
        for (int i = 0; i < k * 2; i++) out[i] = (int16_t)(out[i] * v / 100 * v / 100);
    else if (v > 100)
        for (int i = 0; i < k * 2; i++) { /* louder, and the peaks flatten gently instead of crackling */
            int x = out[i] * v / 100, a = x < 0 ? -x : x;
            if (a > 22000) a = 22000 + (a - 22000) * 10000 / (a - 22000 + 10000);
            out[i] = (int16_t)(x < 0 ? -a : a);
        }
    if (k) {
        last[0] = out[k * 2 - 2];
        last[1] = out[k * 2 - 1];
    }
    fresh = k < n;
    for (int i = k; i < n; i++) { /* gently to silence, without a click */
        out[i * 2] = (int16_t)(last[0] * (n - 1 - i) / n);
        out[i * 2 + 1] = (int16_t)(last[1] * (n - 1 - i) / n);
        if (i == n - 1) last[0] = last[1] = 0;
    }
}

/* ------------------------------------------------------------------ the whole */

static void fail(const char* t) {
    snprintf(err, sizeof err, "%s", t);
    log_error("[film] %s", t);
    state = V_ERROR;
}

static void stats(double now) {
    unsigned r, b;
    double mb;
    remote_stats(&r, &b, &mb);
    LOCK;
    log_info(
        "[film] %.1f s, frames %u (%.1f/s), late %u, colors %.1f ms, upload %.1f ms, queued %d+%d, sound %d ms, gaps %u, network %u MB %.0f MB/s",
        pos_now, shown, (shown - shown_logged) / fmax(now - last_log, 0.1), P.late,
        P.conv_n ? P.conv_ms / P.conv_n : 0, up_n ? up_ms / up_n : 0, P.vq.n, P.pic_n, P.r_n * 1000 / RATE,
        P.under, b, mb);
    P.conv_ms = 0;
    P.conv_n = 0;
    UNLOCK;
    up_ms = 0;
    up_n = 0;
    shown_logged = shown;
    last_log = now;
}

void video_open(const char* url, const char* subs_url, uint64_t size, double start) {
    video_close();
    static bool once;
    if (!once) {
        once = true;
        av_log_set_callback(ff_log);
        log_info("[film] FFmpeg %s", av_version_info());
    }
    snprintf(url_now, sizeof url_now, "%s", url);
    snprintf(subs_now, sizeof subs_now, "%s", subs_url ? subs_url : "");
    size_now = size;
    start_at = start;
    err[0] = 0;
    log_info("[film] opening %s, %u MB, from %.0f s", url, (unsigned)(size >> 20), start);
    memset(&P, 0, sizeof P);
    P.vi = P.ai = P.ai_want = -1;
    P.sub = -1;
    pthread_mutex_init(&P.mu, NULL);
    pthread_cond_init(&P.cv, NULL);
    paused = have_pic = audio_live = false;
    shown = up_n = shown_logged = 0;
    up_ms = 0;
    shown_serial = -1;
    pos_now = start;
    opened_at = last_log = plat_now();
    state = V_OPENING;
    if (!net_mem) net_mem = malloc(NET_MEM);
    on_video = on_audio = false;
    on_open = net_mem && thread_start(&th_open, open_job, NULL) == 0;
    if (!on_open) fail("Out of memory");
}

void video_close(void) {
    if (state == V_OFF) return;
    if (on_open) {
        stats(plat_now());
        LOCK;
        P.quit = true;
        WAKE;
        UNLOCK;
        remote_cancel();
        if (audio_live) plat_audio_stop();
        pthread_join(th_open, NULL); /* it starts the others, so it goes first */
        if (on_video) pthread_join(th_video, NULL);
        if (on_audio) pthread_join(th_audio, NULL);
        remote_close();
    }
    on_open = on_video = on_audio = audio_live = false;
    q_clear(&P.vq);
    q_clear(&P.aq);
    avcodec_free_context(&P.vdec);
    avcodec_free_context(&P.adec);
    for (int i = 0; i < TRACKS; i++) avcodec_free_context(&P.sdec[i]);
    avformat_close_input(&P.fmt);
    if (P.io) {
        av_freep(&P.io->buffer);
        avio_context_free(&P.io);
    }
    for (int i = 0; i < PICS; i++) av_freep(&P.pic[i].px);
    free(P.ext);
    P.ext = NULL;
    P.n_ext = 0;
    pthread_mutex_destroy(&P.mu);
    pthread_cond_destroy(&P.cv);
    for (int i = 0; i < 2; i++) gfx_image_free(&tex[i]);
    have_pic = false;
    state = V_OFF;
    log_info("[film] closed");
}

static void show(pic_t* p) {
    double t0 = plat_now();
    int n = tex_now ^ 1;
    if (tex[n].tex && (tex[n].w != p->w || tex[n].h != p->h)) gfx_image_free(&tex[n]);
    if (!tex[n].tex) {
        if (!gfx_image_from_rgba(&tex[n], p->px, p->w, p->h)) {
            if (!tex[tex_now].tex) { /* not even one fits */
                snprintf(P.bad, sizeof P.bad, "The GPU rejected the video");
                return;
            }
            n = tex_now;
            gfx_image_update(&tex[n], p->px);
        }
    } else
        gfx_image_update(&tex[n], p->px);
    tex_now = n;
    tex_aspect = p->aspect;
    tex_part = (float)p->vis_w / (float)p->w;
    have_pic = true;
    double ms = (plat_now() - t0) * 1000;
    up_ms += ms;
    up_n++;
    if (++shown == 1) log_info("[film] first frame after %.1f s, upload %.1f ms", plat_now() - opened_at, ms);
}

void video_update(double now) {
    if (state != V_OPENING && state != V_PLAYING) return;
    LOCK;
    bool ready = P.ready;
    char bad[160];
    snprintf(bad, sizeof bad, "%s", P.bad);
    UNLOCK;
    if (!bad[0] && remote_failed()) snprintf(bad, sizeof bad, "%s", lost());
    if (bad[0]) {
        fail(bad);
        return;
    }
    if (!ready) return;
    if (P.ai >= 0 && on_audio && !audio_live) {
        audio_live = plat_audio_start(speaker, NULL);
        if (!audio_live) {
            log_warn("[film] no sound");
            LOCK;
            P.ai = P.ai_want = -1; /* nobody would empty the buffer */
            q_clear(&P.aq);
            WAKE;
            UNLOCK;
        }
    }
    /* the newest frame whose time has come; older ones on the way are dropped */
    pic_t* p = NULL;
    LOCK;
    now = plat_now();
    while (P.pic_n) {
        pic_t* q = &P.pic[P.pic_at];
        if (q->serial == P.serial) {
            /* the first one after opening or a seek: right away, and the sound starts */
            if (shown_serial != P.serial) {
                if (P.seek_req) goto drop;
                shown_serial = P.serial;
                wall_pts = q->pts;
                wall_t0 = pause_t0 = now;
                P.live = true;
                pos_now = q->pts - P.origin;
                p = q;
                break;
            }
            double c = clock_now(now);
            if (isnan(c)) {
                wall_pts = P.origin + pos_now;
                wall_t0 = now;
            }
            if (isnan(c) || q->pts > c + 0.008) break;
            pic_t* next = P.pic_n > 1 ? &P.pic[(P.pic_at + 1) % PICS] : NULL;
            if (!next || next->serial != P.serial || next->pts > c + 0.008) {
                p = q;
                break;
            }
            P.late++;
        }
    drop:
        P.pic_at = (P.pic_at + 1) % PICS;
        P.pic_n--;
        WAKE;
    }
    if (shown_serial == P.serial && !P.seek_req) {
        double c = clock_now(now);
        if (!isnan(c)) pos_now = c - P.origin;
    } else
        P.live = P.live && shown_serial == P.serial;
    bool end = P.vdone && !P.pic_n && !P.seek_req && (P.ai < 0 || !audio_live || (P.adone && !P.r_n));
    UNLOCK;
    if (p) {
        show(p); /* outside the lock: the buffer is ours until we give it back */
        LOCK;
        P.pic_at = (P.pic_at + 1) % PICS;
        P.pic_n--;
        WAKE;
        UNLOCK;
        if (state == V_OPENING) state = V_PLAYING;
    }
    if (now - last_log > 5) stats(now);
    if (end && !paused) {
        if (!shown) {
            fail("Couldn't decode the video");
            return;
        }
        log_info("[film] end");
        state = V_ENDED;
    }
}

static bool fill;

void video_fill(bool on) { fill = on; }

void video_draw(void) {
    if (!have_pic) return;
    float w = VW, h = VH;
    if ((tex_aspect > w / h) != fill)
        h = w / tex_aspect;
    else
        w = h * tex_aspect;
    gfx_image(&tex[tex_now], (VW - w) / 2, (VH - h) / 2, w / tex_part, h, 1);
}

vstate_t video_state(void) { return state; }

const char* video_error(void) { return err; }

bool video_paused(void) { return paused; }

void video_pause(bool on) {
    if (state != V_PLAYING || paused == on) return;
    double now = plat_now();
    LOCK;
    if (on) {
        double c = clock_now(now);
        if (P.clock_ok && !isnan(c)) P.clock_pts = c + LATENCY + sync_by;
        pause_t0 = now;
    } else {
        wall_t0 += now - pause_t0;
        P.clock_t0 = now;
    }
    paused = on;
    WAKE;
    UNLOCK;
}

static void jump(double to, int track) {
    LOCK;
    P.seek_from = P.origin + pos_now;
    P.seek_to = P.origin + (to < 0 ? 0 : to);
    P.ai_want = track;
    P.seek_req = true;
    WAKE;
    UNLOCK;
}

void video_seek(double sec) {
    if (state != V_PLAYING) return;
    video_pause(false);
    jump(sec, P.ai_want);
    pos_now = sec < 0 ? 0 : sec;
}

void video_volume(int v) { volume = v < 0 ? 0 : v > 200 ? 200 : v; }

void video_sync(double sec) {
    LOCK;
    sync_by = sec < -0.3 ? -0.3 : sec > 1 ? 1 : sec;
    UNLOCK;
}

void video_subs_shift(double sec) { subs_by = sec; }

double video_time(void) { return pos_now < 0 ? 0 : pos_now; }

double video_duration(void) { return P.ready ? P.duration : 0; }

static const char* track_name(int stream, char* o, size_t n) {
    static const char* const L[][3] = {{"pol", "pl", "Polish"},   {"eng", "en", "English"},
                                       {"ger", "de", "German"},   {"deu", "de", "German"},
                                       {"jpn", "ja", "Japanese"}, {"fre", "fr", "French"},
                                       {"spa", "es", "Spanish"},  {"ukr", "uk", "Ukrainian"},
                                       {"rus", "ru", "Russian"},  {"ita", "it", "Italian"}};
    AVStream* s = P.fmt->streams[stream];
    AVDictionaryEntry* t = av_dict_get(s->metadata, "title", NULL, 0);
    const char* l = lang(s);
    for (size_t i = 0; i < sizeof L / sizeof *L; i++)
        if (!strcmp(l, L[i][0]) || !strcmp(l, L[i][1])) l = tr(L[i][2]);
    if (t && t->value[0])
        snprintf(o, n, "%s%s%.60s", l, l[0] ? ", " : "", t->value);
    else
        snprintf(o, n, "%s", l);
    return o;
}

void video_next_audio(char* label, size_t n) {
    char t[120];
    label[0] = 0;
    if (state != V_PLAYING || P.ai_want < 0) {
        snprintf(label, n, "This movie has no audio");
        return;
    }
    int k = 0;
    for (int i = 0; i < P.n_audio; i++)
        if (P.audio[i] == P.ai_want) k = i;
    if (P.n_audio < 2) {
        snprintf(label, n, "Audio: only one track");
        return;
    }
    k = (k + 1) % P.n_audio;
    video_pause(false);
    jump(pos_now, P.audio[k]);
    snprintf(label, n, tr("Audio %d of %d  %s"), k + 1, P.n_audio, track_name(P.audio[k], t, sizeof t));
}

void video_next_subs(char* label, size_t n) {
    char t[120];
    label[0] = 0;
    if (state != V_PLAYING) return;
    if (!P.n_ext && !P.n_subs) {
        snprintf(label, n, "This movie has no subtitles");
        return;
    }
    /* in turn: the file next to the movie, tracks from the movie, off */
    P.sub = P.sub == -1 && P.n_ext ? -2
            : P.sub == -2          ? (P.n_subs ? 0 : -1)
            : P.sub + 1 < P.n_subs ? P.sub + 1
                                   : -1;
    if (P.sub == -1)
        snprintf(label, n, "Subtitles off");
    else if (P.sub == -2)
        snprintf(label, n, "Subtitles from the file next to the movie");
    else
        snprintf(label, n, tr("Subtitles %d of %d  %s"), P.sub + 1, P.n_subs,
                 track_name(P.subs[P.sub], t, sizeof t));
}

bool video_subs(char* out, size_t n) {
    out[0] = 0;
    if (state != V_PLAYING || P.sub == -1) return false;
    size_t k = 0;
    if (P.sub == -2) {
        for (int i = 0; i < P.n_ext; i++)
            if (pos_now - subs_by >= P.ext[i].a && pos_now - subs_by < P.ext[i].b && k < n)
                k += (size_t)snprintf(out + k, n - k, "%s%s", k ? "\n" : "", P.ext[i].t);
    } else {
        double t = pos_now - subs_by + P.origin;
        LOCK;
        for (int i = 0; i < CUES; i++) {
            cue_t* c = &P.cue[(P.cue_at + i) % CUES];
            if (c->t[0] && c->stream == P.subs[P.sub] && t >= c->a && t < c->b && k < n)
                k += (size_t)snprintf(out + k, n - k, "%s%s", k ? "\n" : "", c->t);
        }
        UNLOCK;
    }
    return out[0] != 0;
}
