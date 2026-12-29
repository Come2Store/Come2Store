/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* Characters and icons in the Come2play style (assets/img), built into the program. */
#pragma once
#include "gfx.h"
typedef enum {A_ADD, A_DISK, A_WAVE, A_DONE, A_PLAYER, A_HOORAY, A_COFFEE, A_KEY, A_COMPUTER, A_COMPUTER_OFF, A_TAG, A_THINKING, A_PEOPLE, A_DOWNLOAD, A_WEAK, A_STANDING, A_SUPER, A_TYPE, A_OKAY, A_CHIP, A_CHIP_BAD, A_COUNT} art_t;
void art_init(void);
/* draws at height h, returns the width */
float art_draw(art_t a, float x, float y, float h, float alpha);
float art_width(art_t a, float h);
