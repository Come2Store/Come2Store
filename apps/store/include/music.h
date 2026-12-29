/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* Quiet music in the menu: one MP3 file played in a loop. */
#pragma once
#include <stdbool.h>

/* Takes /data/Come2Store/music.mp3 (your own song) or, when it is not there, assets/music.mp3 from the package. */
void music_init(void);
bool music_have(void);
const char* music_name(void); /* the title and author of our song, "" for the person's own */
/* every frame: true plays, false goes quiet and closes the sound output, so nothing gets in the way of other apps */
void music_want(bool on);
void music_stop(void);
