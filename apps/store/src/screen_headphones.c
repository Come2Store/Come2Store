/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* OPTIONS > Headphones: the first three lines are fixed, then the list and the search. */
#include <math.h>
#include <stdio.h>
#include "ui.h"
#include "ears.h"

static bool ears_live(const ears_t* e) { return e->running && e->link >= 1 && e->link <= 3; }

void draw_ears(float x, float w, float v) {
    ears_t e;
    char t[32];
    ears_get(&e);
    static const char* const STATE[] = {"Disconnected",
                                        "Connecting",
                                        "Playing on your headphones",
                                        "Connection lost, trying again",
                                        "No answer. Are they on, and disconnected from your phone?",
                                        "Searching"};
    const char* say = !e.known     ? "Checking"
                      : e.busy     ? "One moment"
                      : e.note[0]  ? e.note
                      : !e.running ? "PS4 sound on your Bluetooth headphones."
                      : e.scanning ? "Searching. Put your headphones in pairing mode."
                                   : STATE[e.link >= 0 && e.link < 6 ? e.link : 0];
    gfx_text_fit(T_H2, x + 56, 112, w - 112, e.running && e.name[0] ? e.name : "Headphones", TEXT);
    gfx_text_wrap(T_GHOST, x + 56, 156, w - 112, 32, 2, say,
                  e.note[0] && !e.busy       ? ORANGE
                  : e.running && e.link == 2 ? LIME
                                             : DIM);
    float y = 222, bw = w - 112;
    int rows = EAR_LIST + e.n;
    float step = fminf(SET_STEP, (VH - FOOT - 24 - y) / (rows + 1)); /* a full list fits too */
    snprintf(t, sizeof t, "%d%%", e.volume);
    set_line(x, y, bw,
             ears_live(&e) ? "Disconnect"
             : e.running   ? "Connect"
                           : "Turn on and connect",
             "", DIM, ui.ear_row == EAR_GO, v);
    set_line(x, y + step, bw, "Volume", e.running ? t : "", TEXT, ui.ear_row == EAR_VOL, v);
    set_line(x, y + 2 * step, bw, "Keep TV sound on", e.running ? e.tv ? "Yes" : "No" : "", DIM,
             ui.ear_row == EAR_TV, v);
    for (int i = 0; i < e.n; i++)
        set_line(x, y + (EAR_LIST + i) * step, bw, e.list[i].name,
                 e.list[i].on      ? "Selected"
                 : e.list[i].saved ? "Connect"
                                   : "New",
                 e.list[i].on ? LIME : DIM, ui.ear_row == EAR_LIST + i, v);
    set_line(x, y + rows * step, bw, e.scanning ? "Searching" : "Search for new ones", "", DIM,
             ui.ear_row == rows, v);
}

void ears_input(const input_t* in) {
    ears_t e;
    ears_get(&e);
    int rows = EAR_LIST + e.n + 1;
    if (ui.ear_row >= rows) ui.ear_row = rows - 1;
    if (in->pressed & (BTN_CIRCLE | BTN_OPTIONS))
        ui.ears_open = false;
    else if (in->fire & BTN_UP)
        ui.ear_row = (ui.ear_row + rows - 1) % rows;
    else if (in->fire & BTN_DOWN)
        ui.ear_row = (ui.ear_row + 1) % rows;
    else if (ui.ear_row == EAR_VOL && e.running && (in->fire & (BTN_LEFT | BTN_RIGHT)))
        ears_volume(e.volume + (in->fire & BTN_RIGHT ? 5 : -5));
    else if ((in->pressed & BTN_CROSS) && !e.busy) {
        if (ui.ear_row == EAR_GO)
            ears_do(ears_live(&e) ? EARS_STOP : EARS_GO, NULL);
        else if (ui.ear_row == EAR_TV)
            e.running ? ears_do(EARS_TV, NULL) : (void)0;
        else if (ui.ear_row == rows - 1)
            e.scanning ? (void)0 : ears_do(EARS_SCAN, NULL);
        else if (ui.ear_row >= EAR_LIST)
            ears_do(EARS_PICK, e.list[ui.ear_row - EAR_LIST].mac);
    }
}
