/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* Which apps are on the list and in what order: tabs, sorting, search. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "ui.h"

static bool passes(const app_t* a, int i, const filter_t* f) {
    return f->kind == F_ALL || (f->kind == F_HAVE && tasks_installed(i)) ||
           (f->kind == F_CAT && a->category == f->cat) || (f->kind == F_PAIR && a->max_players >= 2);
}

void build_filters(void) {
    static const filter_t all[] = {{0, F_ALL, 0, "All"},
                                   {0, F_HAVE, 0, "Installed"},
                                   {CAT_GAME, F_CAT, 0, "Games"},
                                   {0, F_PAIR, 0, "For two"},
                                   {CAT_MEDIA, F_CAT, 0, "Media"},
                                   {CAT_UTILITY, F_CAT, 0, "Tools"},
                                   {CAT_EMULATOR, F_CAT, 0, "Emulators"},
                                   {CAT_PLUGIN, F_CAT, 0, "Plugins"}};
    const char* was = ui.nfilters ? ui.filters[ui.filter].label : NULL;
    ui.nfilters = ui.filter = 0;
    for (size_t k = 0; k < sizeof all / sizeof all[0]; k++) {
        filter_t f = all[k];
        for (int i = 0; i < catalog.count; i++) f.count += passes(&catalog.apps[i], i, &f);
        if (!f.count && f.kind != F_ALL) continue;
        if (was && !strcmp(was, f.label)) ui.filter = ui.nfilters;
        ui.filters[ui.nfilters++] = f;
    }
}

static double size_num(const char* s) { /* "46,2 GB" -> bytes */
    int a = 0, b = 0;
    double v = sscanf(s ? s : "", "%d%*[.,]%d", &a, &b) == 2 ? a + b / (b > 9 ? 100.0 : 10.0) : a;
    return s && strstr(s, "GB") ? v * 1024 : v;
}

static int by_order(const void* pa, const void* pb) {
    int a = *(const int*)pa, b = *(const int*)pb;
    const app_t *x = &catalog.apps[a], *y = &catalog.apps[b];
    int r = 0;
    if (ui.sort == 1)
        r = strcasecmp(x->name, y->name);
    else if (ui.sort == 2) {
        double d = size_num(y->size) - size_num(x->size);
        r = d > 0 ? 1 : d < 0 ? -1 : 0;
    }
    return r ? r : a - b; /* the newest are first in the database */
}

void rebuild_list(const char* keep) {
    int* tmp = malloc(sizeof(int) * (catalog.count + 1));
    if (!tmp) return;
    int n = catalog_search(ui.query, tmp, catalog.count);
    /* search results have their own order */
    if (ui.sort && !ui.query[0]) qsort(tmp, (size_t)n, sizeof *tmp, by_order);
    ui.nlist = 0;
    ui.sel = 0;
    for (int i = 0; i < n; i++) {
        const app_t* a = &catalog.apps[tmp[i]];
        if (!passes(a, tmp[i], &ui.filters[ui.filter])) continue;
        if (keep && !strcmp(keep, a->tid)) ui.sel = ui.nlist;
        ui.list[ui.nlist++] = tmp[i];
    }
    free(tmp);
    ui.list_t0 = ui.now;
}

int sel_app(void) { return ui.nlist ? ui.list[ui.sel] : -1; }

/* required firmware "10.01+" -> 1001 */
int fw_num(const char* s) {
    int a = 0, b = 0;
    return sscanf(s, "%d.%d", &a, &b) >= 1 ? a * 100 + b : 0;
}

bool fw_too_new(const app_t* a) {
    int have = plat_firmware(), need = fw_num(a->fw);
    return have && need > have;
}

bool busy(tstate_t s) { return s == T_QUEUED || s == T_DOWNLOADING || s == T_INSTALLING; }

void select_to(int i) { ui.sel = i < 0 ? 0 : i >= ui.nlist ? ui.nlist - 1 : i; }
