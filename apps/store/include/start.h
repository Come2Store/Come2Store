/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* Come2Start on the console side: asks the server what was chosen, creates folders and says what to install.
   app.c draws it. Here is only the talk with the server, in its own thread. */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define START_APPS 24
#define START_GOALS 6

typedef struct {
    char key[16], name[64], desc[160];
} start_goal_t;
typedef struct {
    char key[24], tid[12], goals[100], mark[16], author[64], state[12], name[44], desc[208], note[300], error[220];
    int part; /* percent of the download to the computer */
} start_app_t;
typedef struct {
    bool ready; /* the server has answered */
    char fw[8];
    int ngoals, napps;
    start_goal_t goal[START_GOALS];
    start_app_t app[START_APPS];
} start_view_t;

void start_init(void);
/* the screen is open: refresh the list every second */
void start_watch(bool on);
/* a copy of the list; false when nothing has changed since the last time */
bool start_get(start_view_t* out);
/* chosen apps, keys separated by commas: the server will download them */
void start_choose(const char* keys);

/* A report for the server: what is installed and what has finished. The module takes over the text (free).
   The answer brings folders, which we create right away, and the list of things to install. */
void start_sync(char* report);
bool start_syncing(void);
/* the report did not get through: it must be repeated (once) */
bool start_failed(void);
/* the next thing to install. again: install even if it is already there */
bool start_want(char tid[12], bool* again);
