/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* Come2Store without a computer: the list of apps is inside the program, and packages go straight from GitHub to the PS4. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "start.h"

/* Adds the apps from our list to the catalog. For those already there it changes the address to GitHub. Returns how many there are in total. */
int solo_catalog(void);
/* the list for the Come2Start screen, in the app's language */
void solo_view(start_view_t* v);
/* the folders the apps need, one per line */
const char* solo_folders(void);

/* package address "github:project/name" or "github:project/name#file.pkg" */
#define SOLO_URL "github:"
/* The newest package of a project: a plain download address and the release number. 0 or an error code (HTTP > 0, curl < 0).
   These are up to four questions to GitHub; *cancel != 0 stops them (cancel may be NULL). */
int solo_find(const char* repo, const char* file, char* url, size_t n, char* tag, size_t tn, volatile int* cancel);
