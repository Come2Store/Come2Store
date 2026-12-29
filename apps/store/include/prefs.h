/* Started from the file of the same name in PS4-Store by LightningMods (https://github.com/LightningMods/PS4-Store), GPL v3;
   most of it is new. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
/* Address of the computer with the Come2Store server, kept in <data>/settings.ini (CDN=...). */
#ifndef DEFAULT_SERVER /* set by the Makefile (SERVER) */
#define DEFAULT_SERVER "http://127.0.0.1:8787" /* nobody is there, so the app starts by searching the network */
#endif

/* tidies a typed address ("192.168.1.20" -> "http://192.168.1.20:8787"); NULL when fine, otherwise what is wrong */
const char* server_check(char* url, size_t n);
/* saves settings.cdn and settings.lang */
bool prefs_save(void);
