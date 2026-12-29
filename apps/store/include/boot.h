/* From PS4-Store by LightningMods (https://github.com/LightningMods/PS4-Store), GPL v3. Changed for Come2Store. */
/* Downloads the catalog from the computer. Works in its own thread while the interface animates. */
#pragma once
#include <stdbool.h>

typedef enum { BOOT_RUNNING, BOOT_READY, BOOT_FAILED } boot_state_t;

typedef struct {
    char cdn[256]; /* e.g. http://192.168.1.20:8787 */
    char temp_path[256];
    char lang[4]; /* "pl", "en"; empty: the PS4 language */
    bool quiet;   /* music in the menu switched off */
} settings_t;
extern settings_t settings;

void boot_start(void); /* also a reload; do not touch the catalog until the state is BOOT_READY */
boot_state_t boot_state(void);
bool boot_offline(void);
bool boot_solo(void);  /* a list without a server: apps come from GitHub. Changes only together with a new list */
bool boot_alone(void); /* solo, and there never was a computer here (not even an old list) */
bool boot_looked(void); /* we have already searched the whole network */
bool boot_reached(void); /* the server answers, but the list could not be loaded */ /* the computer does not answer: the list from last time */
bool boot_changed(void); /* the computer already has a newer list (checked every few seconds) */
bool boot_searching(void); /* checks the whole home network */
const char* boot_found(void); /* the computer's address that was just found (once), then NULL */

bool md5_file_hex(const char* path, char out[33]);
