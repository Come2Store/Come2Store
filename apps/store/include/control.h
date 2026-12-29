/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* Remote on the phone. The app asks the server for commands (the server does not connect to the console) and says what it is doing.
   Shared by Come2Store and Come2Watch. */
void control_start(const char* app); /* "store" (store) or "watch" (movies) */
/* what to show on the phone: lines "key\tvalue\n"; call every frame, a thread does the sending */
void control_state(const char* rows);
/* the next command, e.g. "pause" or "play f1234". control_buttons already handles the buttons ("k X"). */
bool control_next(char* cmd, size_t n);
uint32_t control_buttons(void); /* buttons from the phone in this frame, to be joined with the pad */
