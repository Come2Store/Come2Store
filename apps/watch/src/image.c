/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
#include <stdint.h>
#include <stdlib.h>
#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"
uint8_t* image_decode(const uint8_t* mem, size_t n, const char* path, int* w, int* h) {
    int comp;
    return mem ? stbi_load_from_memory(mem, (int)n, w, h, &comp, 4) : stbi_load(path, w, h, &comp, 4);
}
