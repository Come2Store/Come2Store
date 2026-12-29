/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef enum { V_OFF, V_OPENING, V_PLAYING, V_ENDED, V_ERROR } vstate_t;
/* player built on FFmpeg: the same code on the PS4 and in the preview on a computer */
/* url: an address on the server or a file path. subs_url: address of the subtitles, or the path of the movie they lie next to */
void video_open(const char* url, const char* subs_url, uint64_t size, double start);
void video_close(void);
void video_update(double now); /* every frame, drawing thread */
void video_draw(void);         /* the whole screen, in the movie's proportions */
vstate_t video_state(void);
const char* video_error(void);
void video_fill(bool on);      /* true: the picture fills the screen, with the edges cut off */
void video_pause(bool on);
bool video_paused(void);
void video_seek(double sec);
double video_time(void);
double video_duration(void); /* 0: unknown */
void video_volume(int percent); /* 0..200, stays for the next movies; above 100 boosts quiet movies */
void video_sync(double sec);    /* the sound reaches the ears this much later (Bluetooth headphones); the picture waits */
void video_subs_shift(double sec); /* subtitles later (+) or earlier (-) */
/* next track; the name to show goes to label */
void video_next_audio(char* label, size_t n);
void video_next_subs(char* label, size_t n);
bool video_subs(char* out, size_t n); /* the subtitle for now, lines separated by \n */
