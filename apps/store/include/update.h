/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#pragma once
#include <stddef.h>
#define OUR_REPO "Come2Store/Come2Store" /* our releases on GitHub */
#define STORE_VERSION "1.46" /* together with VERSION in the Makefile; the build checks it */

/* Checks (once, in the background) whether the computer has a newer Come2Store and puts it in /data/pkg/Come2Store.pkg. */
void update_check(void);
/* the version waiting to be installed or NULL */
const char* update_ready(void);
/* Is Come2Rescue (the guard) running in the background now: 1 yes, -1 no, 0 not known yet. guard_check asks in its own thread. */
void guard_check(void);
int guard_state(void);
/* Creates folders from the list (one per line) in /data; empty list: the ones we already know. Call from a thread, not from the drawing loop. */
void folders_make(const char* list);
/* which folders exist: lines "folder<TAB>name<TAB>0 or 1" */
size_t folders_report(char* out, size_t n);
