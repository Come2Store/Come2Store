/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
/* A movie on the computer that looks like a file. Only our thread reads the network; the player takes ready data from memory. */
bool remote_open(const char* url, uint64_t size, void* mem, uint64_t mem_size);
int remote_read(void* buf, uint64_t pos, uint32_t len); /* waits for data; -1 after an error or closing */
void remote_cancel(void);  /* wakes everyone who waits, the remaining reads return -1 */
void remote_close(void);
bool remote_failed(void);
void remote_stats(unsigned* reads, unsigned* blocks, double* mbps);
