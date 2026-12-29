/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Movies from a USB drive and from the PS4 disk (/data/movies or /data/movies): no computer, no network.
   Same rules as on the server (films, episode and subtitles in server/parts/movies.py). */
typedef struct {
    char id[24], title[200], series[120], part[40], path[600];
    int season, number;
    uint64_t bytes;
    bool usb;
} local_t;
/* Looks for movies. Returns how many, and the array in *out (free). Takes a while, so never call it from the drawing loop. */
int local_scan(local_t** out);
/* which USB drives are plugged in: one bit per slot */
unsigned local_drives(void);
/* subtitles lying next to the movie, always as UTF-8 (free), or NULL */
char* local_subs(const char* film);
