/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#pragma once
#include <stdbool.h>

/* Language of the app. The code is written in English, and lang.c holds the Polish translation.
   Plain texts are translated by the drawing code (gfx.c). tr() is needed only where something is inserted (%s, %d). */
#if defined(__GNUC__)
const char* tr(const char* en) __attribute__((format_arg(1)));
#else
const char* tr(const char* en);
#endif
/* sets the language: "pl" or "en". English until someone chooses */
void lang_set(const char* code);
/* true: translate nothing (movie subtitles must stay as they are) */
extern bool lang_raw;
/* "46.2 GB" -> "46,2 GB", but only in Polish. Works the other way too. Changes t in place. */
char* lang_num(char* t);
const char* lang_code(void);
/* movie sound and subtitles in Polish: the chosen language or, without a choice, the one from the PS4 settings */
bool lang_films_pl(void);
static inline bool lang_en(void) { return lang_code()[0] == 'e'; }
