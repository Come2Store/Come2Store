/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#pragma once
#include <stdbool.h>
#include <stddef.h>

/* Come2Files on the console side. The browser asks the server, the server leaves the task number in the remote's mailbox,
   and we fetch the task description, do it in the background and send the result back. */
void files_start(void);
/* "file <no>" (short) or "job <no>" (long, with progress). false: not a command for us */
bool files_command(const char* line);
/* copying in progress: do not start anything else */
bool files_busy(void);
/* short description of the long job for the top bar, false when nothing is running */
bool files_status(char* out, size_t n);
