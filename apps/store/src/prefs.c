/* Started from the file of the same name in PS4-Store by LightningMods
   (https://github.com/LightningMods/PS4-Store), GPL v3; most of it is new. */
#include "prefs.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "boot.h"
#include "plat.h"

const char* server_check(char* url, size_t n) {
    char t[256], out[256];
    char* s = url;
    while (isspace((unsigned char)*s)) s++;
    snprintf(t, sizeof t, "%s", s);
    size_t len = strlen(t);
    while (len && (isspace((unsigned char)t[len - 1]) || t[len - 1] == '/')) t[--len] = 0;
    for (size_t i = 0; i < len; i++)
        if (isspace((unsigned char)t[i]) || t[i] == ',') return "The address can't contain spaces or commas";
    const char* scheme = strncmp(t, "https://", 8) == 0 ? "https://" : "http://";
    char* host = strstr(t, "://");
    host = host ? host + 3 : t;
    if (!host[0]) return "Enter the PC address";
    if (!strchr(host, '.')) return "That doesn't look like an address";
    bool port = strchr(host, ':') || strchr(host, '/') || scheme[4] == 's';
    snprintf(out, sizeof out, "%s%.200s%s", scheme, host, port ? "" : ":8787");
    if (strlen(out) >= n) return "The address is too long";
    snprintf(url, n, "%s", out);
    return NULL;
}

bool prefs_save(void) {
    char p[600];
    snprintf(p, sizeof p, "%s/settings.ini", plat_data_dir());
    FILE* f = fopen(p, "w");
    if (!f) return false;
    fprintf(f, "[Settings]\nCDN=%s\nLANG=%s\nMUSIC=%d\n", settings.cdn, settings.lang, !settings.quiet);
    return fclose(f) == 0;
}
