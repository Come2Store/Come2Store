/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include "art.h"
#include <stdio.h>
#include <stdlib.h>
#include "covers.h"
#include "fonts_embed.h"
#include "log.h"
#include "plat.h"

static const char* const files[A_COUNT] = {
    "add.png",  "disk.png",     "wave.png",         "done.png", "player.png",   "hooray.png", "coffee.png",
    "key.png",  "computer.png", "computer_off.png", "tag.png",  "thinking.png", "people.png", "download.png",
    "weak.png", "standing.png", "super.png",        "type.png", "okay.png",     "chip.png",   "chip_bad.png"};
static image_t img[A_COUNT];

void art_init(void) {
    for (int i = 0; i < A_COUNT; i++) {
        size_t n = 0;
        const uint8_t* mem = fonts_embedded(files[i], &n);
        char path[700];
        snprintf(path, sizeof path, "%s/img/%s", plat_asset_dir(), files[i]);
        int w = 0, h = 0;
        uint8_t* px = image_decode(mem, n, path, &w, &h);
        if (!px || !gfx_image_from_rgba(&img[i], px, w, h)) log_warn("[art] missing %s", files[i]);
        free(px);
    }
}

float art_width(art_t a, float h) { return img[a].h ? h * img[a].w / img[a].h : h; }

float art_draw(art_t a, float x, float y, float h, float alpha) {
    float w = art_width(a, h);
    if (img[a].tex) gfx_image(&img[a], x, y, w, h, alpha);
    return w;
}
