/* From PS4-Store by LightningMods (https://github.com/LightningMods/PS4-Store), GPL v3. Changed for Come2Store. */
/*
 * Download + install jobs, one per app. Each runs on its own thread:
 * QUEUED -> DOWNLOADING -> INSTALLING -> DONE (or FAILED / CANCELLED).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { T_IDLE, T_QUEUED, T_DOWNLOADING, T_INSTALLING, T_DONE, T_FAILED, T_CANCELLED } tstate_t;

typedef struct {
    tstate_t state;
    float progress;  /* 0..1 within the current phase */
    uint64_t done, total;
    float speed;     /* bytes/s, smoothed */
    double finished_at;
    char error[96];
    uint64_t kept;   /* this much is already on the disk after an interrupted download */
    bool tight;      /* the file fits, but there may be no room left for the installation */
} task_view_t;

void tasks_init(int app_count);
void tasks_shutdown(void);
void tasks_start(int app);
void tasks_forget(int app); /* deletes the unfinished download */
int tasks_kept(void);        /* the first unfinished thing or -1 */
void tasks_cancel(int app); /* at once on the screen, the thread ends in the background; an install the console accepted keeps going */
bool tasks_ending(void);    /* a stopped download is still closing its connection: do not reload the list now */
task_view_t tasks_get(int app);
int tasks_active(void);     /* how many are waiting, downloading or installing */
int tasks_find(tstate_t s); /* the first task in this state or -1 */
bool tasks_installed(int app); /* false also when it is not known yet (tasks_known) */
bool tasks_known(int app);
/* removes from the console in its own thread. Does not start while anything is downloading, installing or being removed */
bool tasks_remove(int app);
int tasks_removing(void); /* what is being removed now or -1 */
bool tasks_removed(int* app, int* rc); /* once after it ends: what, and with what result */
int tasks_unchecked(void); /* how many apps the system has not answered about yet */
void tasks_update(double now); /* main thread: starts queued jobs */
