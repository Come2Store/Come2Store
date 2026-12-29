/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#pragma once
#include <stdbool.h>

/* Headphones in Come2Store. We talk directly to Come2Listen on the same console (127.0.0.1:8097), so no computer is needed. */
#define EARS_MAX 5

typedef struct {
    char mac[13], name[72];
    bool saved, on; /* remembered from before; chosen now */
} ear_t;

typedef struct {
    bool known;    /* we have already asked */
    bool running;  /* Come2Listen is running */
    bool busy;     /* a command is being carried out */
    bool scanning, tv;
    int link;      /* 0 disconnected, 1 connecting, 2 playing, 3 lost, 4 cannot, 5 searching */
    int volume, n;
    char name[72];
    char note[200]; /* when something went wrong */
    ear_t list[EARS_MAX];
} ears_t;

typedef enum { EARS_NONE, EARS_GO, EARS_STOP, EARS_PICK, EARS_SCAN, EARS_TV } ears_do_t;

/* true: keep asking in the background; false: stop */
void ears_open(bool on);
void ears_get(ears_t* out);
void ears_do(ears_do_t what, const char* mac);
void ears_volume(int v);
