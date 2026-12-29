/* Started from the file of the same name in PS4-Store by LightningMods (https://github.com/LightningMods/PS4-Store), GPL v3;
   most of it is new. */
/* Fonts and drawings of the interface, built into the program for good. */
#include <string.h>
#include "fonts_embed.h"

#if defined(__ORBIS__)

/* .incbin paths are relative to the directory make runs in (store/) */
#define EMBED(sym, path)                                                                                       \
    __asm__(".section .rodata\n.balign 16\n.global " #sym "\n.hidden " #sym "\n" #sym ":\n.incbin \"" path    \
            "\"\n.global " #sym "_end\n.hidden " #sym "_end\n" #sym "_end:\n.previous\n");                      \
    extern const uint8_t sym[], sym##_end[];

EMBED(font_800, "assets/fonts/Outfit-800.ttf")
EMBED(font_600, "assets/fonts/Outfit-600.ttf")
EMBED(font_700, "assets/fonts/Outfit-700.ttf")
EMBED(font_400, "assets/fonts/Outfit-400.ttf")

EMBED(img_add, "assets/img/add.png")
EMBED(img_disk, "assets/img/disk.png")
EMBED(img_wave, "assets/img/wave.png")
EMBED(img_done, "assets/img/done.png")
EMBED(img_player, "assets/img/player.png")
EMBED(img_hooray, "assets/img/hooray.png")
EMBED(img_coffee, "assets/img/coffee.png")
EMBED(img_key, "assets/img/key.png")
EMBED(img_computer, "assets/img/computer.png")
EMBED(img_computer_off, "assets/img/computer_off.png")
EMBED(img_tag, "assets/img/tag.png")
EMBED(img_thinking, "assets/img/thinking.png")
EMBED(img_people, "assets/img/people.png")
EMBED(img_download, "assets/img/download.png")
EMBED(img_weak, "assets/img/weak.png")
EMBED(img_standing, "assets/img/standing.png")
EMBED(img_super, "assets/img/super.png")
EMBED(img_type, "assets/img/type.png")
EMBED(img_okay, "assets/img/okay.png")
EMBED(img_chip, "assets/img/chip.png")
EMBED(img_chip_bad, "assets/img/chip_bad.png")

static const struct {
    const char* file;
    const uint8_t *start, *end;
} embedded[] = {
    {"add.png", img_add, img_add_end},
    {"disk.png", img_disk, img_disk_end},
    {"wave.png", img_wave, img_wave_end},
    {"done.png", img_done, img_done_end},
    {"player.png", img_player, img_player_end},
    {"hooray.png", img_hooray, img_hooray_end},
    {"coffee.png", img_coffee, img_coffee_end},
    {"key.png", img_key, img_key_end},
    {"computer.png", img_computer, img_computer_end},
    {"computer_off.png", img_computer_off, img_computer_off_end},
    {"tag.png", img_tag, img_tag_end},
    {"thinking.png", img_thinking, img_thinking_end},
    {"people.png", img_people, img_people_end},
    {"download.png", img_download, img_download_end},
    {"weak.png", img_weak, img_weak_end},
    {"standing.png", img_standing, img_standing_end},
    {"super.png", img_super, img_super_end},
    {"type.png", img_type, img_type_end},
    {"okay.png", img_okay, img_okay_end},
    {"chip.png", img_chip, img_chip_end},
    {"chip_bad.png", img_chip_bad, img_chip_bad_end},
    {"Outfit-800.ttf", font_800, font_800_end},
    {"Outfit-600.ttf", font_600, font_600_end},
    {"Outfit-700.ttf", font_700, font_700_end},
    {"Outfit-400.ttf", font_400, font_400_end},
};

const uint8_t* fonts_embedded(const char* file, size_t* len) {
    for (size_t i = 0; i < sizeof embedded / sizeof embedded[0]; i++)
        if (strcmp(embedded[i].file, file) == 0) {
            *len = (size_t)(embedded[i].end - embedded[i].start);
            return embedded[i].start;
        }
    return NULL;
}

#else /* desktop preview: assets/ sits next to the binary */

const uint8_t* fonts_embedded(const char* file, size_t* len) {
    (void)file;
    *len = 0;
    return NULL;
}

#endif
