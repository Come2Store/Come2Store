/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/*
 * Music in the menu. The whole MP3 file (a few MB) sits in memory, and the sound thread decodes it piece by
 * piece, so a song of any length costs little. Decoder: minimp3 by lieff, public domain (vendor/minimp3.h).
 */
#include "music.h"
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "log.h"
#include "plat.h"
#include "thread.h"
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"
#ifdef __clang__
#pragma clang diagnostic pop
#endif

#define LOUD 0.2f                   /* it plays under the clicks and the talking, not over them */
#define FADE (1.f / (0.6f * 48000)) /* from silence to full in 0.6 s */
#define MAX_FILE (32 << 20)

static uint8_t* file;
static size_t size, first; /* first: where the sound begins in the file */
/* samples to leave out at the beginning, samples of the song (0: until the end of the file) */
static long skip, length;
static volatile bool ready, want, silent = true;
static const char* name = "";
static bool playing, refused;

/* only the sound thread touches these */
static mp3dec_t dec;
static mp3dec_frame_info_t info;
static size_t at;
static long decoded; /* samples since the beginning of the song */
static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
static int have; /* how many samples per channel are in pcm */
/* where we are in pcm; a fraction, because a 44.1 kHz file is stretched to 48 kHz */
static double place;
static float last[2], gain;

/* An MP3 file always has a moment of silence added at both ends, and in a loop it is heard as a stumble. The
 * program that made the file writes in the first frame how much it added (the "Info" or "Xing" mark), so we
 * can leave it out. */
static void find_ends(void) {
    mp3dec_init(&dec);
    for (size_t i = 0; i < size;) {
        int n = mp3dec_decode_frame(&dec, file + i, (int)(size - i), pcm, &info);
        if (!info.frame_bytes) return;
        const uint8_t *f = file + i + info.frame_offset, *end = file + i + info.frame_bytes;
        i += (size_t)info.frame_bytes;
        if (n <= 0) continue;
        for (const uint8_t* p = f; p + 148 < end && p < f + 40; p++) {
            if (memcmp(p, "Info", 4) && memcmp(p, "Xing", 4)) continue;
            first = i; /* this frame holds only the description */
            const uint8_t* q = p + 8 + (p[7] & 1 ? 4 : 0) + (p[7] & 2 ? 4 : 0) + (p[7] & 4 ? 100 : 0) +
                               (p[7] & 8 ? 4 : 0) + 21;
            long frames = (long)p[8] << 24 | p[9] << 16 | p[10] << 8 | p[11], before = q[0] << 4 | q[1] >> 4,
                 after = (q[1] & 15) << 8 | q[2];
            if (!(p[7] & 1) || !before) return;
            skip = before + 529; /* 529: the decoder itself is late by this much */
            length = frames * n - before - after;
            log_info("[music] %ld samples, %ld added at the beginning, %ld at the end", length, before,
                     after);
            return;
        }
        return;
    }
}

/* the next piece of the song; at the end from the beginning. false: there is no music in this file */
static bool next_piece(void) {
    for (int starts = 0; starts < 2;) {
        if (at >= size) {
            at = first;
            decoded = 0;
            starts++;
            mp3dec_init(&dec);
        }
        int n = mp3dec_decode_frame(&dec, file + at, (int)(size - at), pcm, &info);
        if (!info.frame_bytes) {
            at = size;
            continue;
        }
        at += (size_t)info.frame_bytes;
        if (n <= 0 || info.hz <= 0) continue;
        long from = skip > decoded ? skip - decoded : 0,
             to = length && skip + length - decoded < n ? skip + length - decoded : n;
        decoded += n;
        if (length && decoded >= skip + length) at = size; /* what follows is the added silence */
        if (to <= from) continue;
        memmove(pcm, pcm + from * info.channels, (size_t)(to - from) * (size_t)info.channels * sizeof *pcm);
        have = (int)(to - from);
        return true;
    }
    return false;
}

static void play(int16_t* out, int frames, void* user) {
    (void)user;
    for (int i = 0; i < frames; i++, out += 2) {
        float to = want ? LOUD : 0;
        gain = gain < to ? fminf(gain + LOUD * FADE, to) : fmaxf(gain - LOUD * FADE, to);
        if (!ready || (gain <= 0 && !want)) { /* the song waits in this place */
            out[0] = out[1] = 0;
            silent = true;
            continue;
        }
        silent = false;
        while (place >= have) {
            if (have) {
                last[0] = pcm[(have - 1) * info.channels];
                last[1] = pcm[have * info.channels - 1];
            }
            place -= have;
            if (!next_piece()) {
                have = 0;
                place = 0;
                ready = false; /* there was no music in this file after all */
                break;
            }
        }
        if (!have) {
            out[0] = out[1] = 0;
            continue;
        }
        int k = (int)place, ch = info.channels;
        float part = (float)(place - k);
        for (int c = 0; c < 2; c++) { /* between two neighbouring samples */
            float b = pcm[k * ch + (c < ch ? c : 0)], a = k ? pcm[(k - 1) * ch + (c < ch ? c : 0)] : last[c];
            out[c] = (int16_t)((a + (b - a) * part) * gain);
        }
        place += info.hz / 48000.0;
    }
}

static bool load(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    struct stat st;
    bool ok = !fstat(fileno(f), &st) && st.st_size > 1000 && st.st_size <= MAX_FILE &&
              (file = malloc((size_t)st.st_size)) &&
              fread(file, 1, (size_t)st.st_size, f) == (size_t)st.st_size;
    fclose(f);
    if (ok)
        size = (size_t)st.st_size;
    else {
        free(file);
        file = NULL;
    }
    log_info("[music] %s: %s (%lld B)", path, ok ? "loaded" : "cannot use it", (long long)st.st_size);
    return ok;
}

static void* load_job(void* arg) { /* reading a few MB from the disk must not hold up the picture */
    (void)arg;
    char own[600], ours[600];
    snprintf(own, sizeof own, "%s/Come2Store", plat_apps_data_dir());
    /* it is there from the start, so in Come2Files you can see where your song goes */
    mkdir(own, 0777);
    snprintf(own, sizeof own, "%s/Come2Store/music.mp3", plat_apps_data_dir());
    snprintf(ours, sizeof ours, "%s/music.mp3", plat_asset_dir());
    bool mine = load(own);
    if (mine || load(ours)) {
        /* he asks to be named; the song itself is CC0 (NOTICE.txt) */
        if (!mine) name = "Elevator Music 2, Alex McCulloch";
        find_ends();
        at = size; /* next_piece starts from the beginning */
        ready = true;
    }
    return NULL;
}

void music_init(void) {
    pthread_t th;
    if (thread_start(&th, load_job, NULL) == 0) pthread_detach(th);
}

bool music_have(void) { return ready; }

const char* music_name(void) { return name; }

void music_want(bool on) {
    on = on && ready;
    want = on;
    if (on && !playing && !refused) {
        silent = false;
        playing = plat_audio_start(play, NULL);
        refused = !playing; /* no sound output: ask once, not in every frame */
    } else if (!on && playing && silent)
        music_stop();
}

void music_stop(void) {
    if (!playing) return;
    plat_audio_stop();
    playing = false;
    silent = true;
}
