/* Started from the file of the same name in PS4-Store by LightningMods (https://github.com/LightningMods/PS4-Store), GPL v3;
   most of it is new. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "plat.h"

void net_init(void);
/* true: package downloads stop where they are (no network reads, no disk writes) and wait for false */
extern volatile bool net_paused;
/* Downloads url to dst (via dst.part, renamed on success). Returns 0, a negative curl error, or the HTTP status.
   cancel may be NULL; set *cancel to stop the transfer. */
int net_get_file(const char* url, const char* dst, progress_fn cb, void* user, volatile int* cancel);
/* The same, but an interrupted download waits on the disk (dst.part and dst.part.txt) and continues from there next time.
   *cancel = 1 deletes it from the disk, any other value only interrupts. */
int net_get_big(const char* url, const char* dst, progress_fn cb, void* user, volatile int* cancel);
/* how much is already on the disk after an interrupted net_get_big; 0: nothing */
uint64_t net_kept(const char* dst);
void net_forget(const char* dst);
/* Sends a file from the console to the server. Returns the HTTP code or a negative curl error. */
int net_put_file(const char* url, const char* path, progress_fn cb, void* user, volatile int* cancel);
/* Small GET into memory (NUL-terminated). Caller frees. NULL on failure. */
char* net_get_text(const char* url, size_t max_bytes);
/* The same, and *cancel != 0 stops it (cancel may be NULL). */
char* net_get_text_or_stop(const char* url, size_t max_bytes, volatile int* cancel);
/* Follows redirects and returns the last address (url and out may be the same). 0, an HTTP code or a negative curl error.
   We do it ourselves, because every host must get its address from our DNS (pin_host). */
int net_follow(const char* url, char* out, size_t n, volatile int* cancel);
/* A piece of the file [from, from+len) into buf over one kept connection (*conn, NULL at first). Returns the number of bytes or an error < 0. */
long net_range(void** conn, const char* url, uint64_t from, size_t len, void* buf, volatile int* cancel);
void net_range_close(void** conn);
/* Sends a small file to the Come2Store server. HTTP code or a negative curl error. */
int net_post(const char* url, const void* data, size_t len);
/* The same, but returns the answer (text, the caller frees it). NULL on error. */
char* net_ask(const char* url, const void* data, size_t len, size_t max_bytes);
/* Looks for the Come2Store server on the home network (port 8787). Up to 10 seconds. out: e.g. http://192.168.1.20:8787 */
bool net_find(char* out, size_t n);
/* A command to a program on the same console. method NULL: an ordinary GET. *code: HTTP code or a negative curl error. */
char* net_ctl(const char* url, const char* method, int* code);
