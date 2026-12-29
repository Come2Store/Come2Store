/* From PS4-Store by LightningMods (https://github.com/LightningMods/PS4-Store), GPL v3. Changed for Come2Store. */
/*
 * Cover art: cached on disk next to older Store builds' cache, downloaded when missing, decoded on worker
 * threads and uploaded to the GPU a few per frame. Only covers near the selection stay resident.
 */
#pragma once
#include "gfx.h"

/* PNG/JPG from memory or, when mem is NULL, from a file -> RGBA (release with free) */
uint8_t* image_decode(const uint8_t* mem, size_t n, const char* path, int* w, int* h);

void covers_init(int app_count);
void covers_shutdown(void);
/* ask for a cover this frame; lower priority loads first */
void covers_want(int app, float priority);
/* the cover if it is on the GPU; *fade is 0..1 for the half-second fade-in after it arrives */
const image_t* covers_get(int app, double now, float* fade);
/* per frame on the GL thread: upload decoded covers and evict ones nobody wants */
void covers_update(double now);
