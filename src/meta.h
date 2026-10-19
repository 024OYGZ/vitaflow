#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct {
    char     title[128];
    char     artist[128];
    char     album[128];
    uint8_t *cover;        /* raw JPEG/PNG bytes (malloc'd) or NULL */
    size_t   cover_size;
} Meta;

void meta_read(const char *path, Meta *m);   /* never fails: falls back to file name */
void meta_free(Meta *m);
