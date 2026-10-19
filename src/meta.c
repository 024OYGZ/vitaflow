/* VitaFlow - tags and cover art: ID3v2.3/2.4 (mp3), FLAC metadata, folder cover fallback */
#include "meta.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_COVER (6u * 1024u * 1024u)

static uint32_t ss32(const uint8_t *b)
{
    return ((uint32_t)(b[0] & 0x7F) << 21) | ((uint32_t)(b[1] & 0x7F) << 14) |
           ((uint32_t)(b[2] & 0x7F) << 7)  |  (uint32_t)(b[3] & 0x7F);
}
static uint32_t be32(const uint8_t *b)
{
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
}
static uint32_t le32(const uint8_t *b)
{
    return ((uint32_t)b[3] << 24) | ((uint32_t)b[2] << 16) | ((uint32_t)b[1] << 8) | b[0];
}

/* ---------- text decoding -> UTF-8 ---------- */
static void put_cp(char *dst, size_t *o, size_t n, uint32_t u)
{
    if (u < 0x80) {
        if (*o + 1 < n) dst[(*o)++] = (char)u;
    } else if (u < 0x800) {
        if (*o + 2 < n) { dst[(*o)++] = (char)(0xC0 | (u >> 6)); dst[(*o)++] = (char)(0x80 | (u & 0x3F)); }
    } else if (u < 0x10000) {
        if (*o + 3 < n) {
            dst[(*o)++] = (char)(0xE0 | (u >> 12));
            dst[(*o)++] = (char)(0x80 | ((u >> 6) & 0x3F));
            dst[(*o)++] = (char)(0x80 | (u & 0x3F));
        }
    } else {
        if (*o + 4 < n) {
            dst[(*o)++] = (char)(0xF0 | (u >> 18));
            dst[(*o)++] = (char)(0x80 | ((u >> 12) & 0x3F));
            dst[(*o)++] = (char)(0x80 | ((u >> 6) & 0x3F));
            dst[(*o)++] = (char)(0x80 | (u & 0x3F));
        }
    }
}

/* many Russian mp3 files are tagged as "latin1" but really contain cp1251 */
static int looks_cp1251(const uint8_t *p, size_t n)
{
    int na = 0, letters = 0;
    for (size_t i = 0; i < n && p[i]; i++) {
        if (p[i] >= 0x80) {
            if (!(p[i] >= 0xC0 || p[i] == 0xA8 || p[i] == 0xB8)) return 0;
            na++;
        }
        if (p[i] > ' ') letters++;
    }
    return na >= 3 && na * 2 >= letters;
}

static void decode_text(char *dst, size_t n, int enc, const uint8_t *p, size_t len)
{
    size_t o = 0;
    if (enc == 0) {
        int cyr = looks_cp1251(p, len);
        for (size_t i = 0; i < len && p[i]; i++) {
            uint32_t u = p[i];
            if (u >= 0x80 && cyr) {
                if (u >= 0xC0)       u = 0x410 + (u - 0xC0);
                else if (u == 0xA8)  u = 0x401;
                else if (u == 0xB8)  u = 0x451;
            }
            put_cp(dst, &o, n, u);
        }
    } else if (enc == 3) {
        for (size_t i = 0; i < len && p[i] && o + 1 < n; i++) dst[o++] = (char)p[i];
    } else {
        int be = (enc == 2);
        size_t i = 0;
        if (enc == 1 && len >= 2) {
            if (p[0] == 0xFF && p[1] == 0xFE)      { be = 0; i = 2; }
            else if (p[0] == 0xFE && p[1] == 0xFF) { be = 1; i = 2; }
        }
        for (; i + 1 < len; i += 2) {
            uint32_t u = be ? ((uint32_t)p[i] << 8 | p[i + 1]) : ((uint32_t)p[i + 1] << 8 | p[i]);
            if (u == 0) break;
            if (u >= 0xD800 && u < 0xDC00 && i + 3 < len) {
                uint32_t u2 = be ? ((uint32_t)p[i + 2] << 8 | p[i + 3]) : ((uint32_t)p[i + 3] << 8 | p[i + 2]);
                u = 0x10000 + ((u - 0xD800) << 10) + (u2 - 0xDC00);
                i += 2;
            }
            put_cp(dst, &o, n, u);
        }
    }
    dst[o] = 0;
}

static void take_cover(Meta *m, const uint8_t *p, size_t n)
{
    if (m->cover || n < 16 || n > MAX_COVER) return;
    m->cover = (uint8_t *)malloc(n);
    if (m->cover) { memcpy(m->cover, p, n); m->cover_size = n; }
}

/* ---------- ID3v2 ---------- */
static void id3_apic(const uint8_t *b, size_t len, Meta *m)
{
    if (len < 4) return;
    int enc = b[0];
    size_t i = 1;
    while (i < len && b[i]) i++;           /* mime */
    i++;
    i++;                                    /* picture type */
    if (enc == 0 || enc == 3) {
        while (i < len && b[i]) i++;
        i++;
    } else {
        while (i + 1 < len && !(b[i] == 0 && b[i + 1] == 0)) i += 2;
        i += 2;
    }
    if (i < len) take_cover(m, b + i, len - i);
}

static void parse_id3(FILE *f, Meta *m)
{
    uint8_t h[10];
    if (fread(h, 1, 10, f) != 10 || memcmp(h, "ID3", 3) != 0) return;
    int ver = h[3];
    uint32_t size = ss32(h + 6);
    if (ver < 3 || size == 0 || size > 16u * 1024u * 1024u) return;

    uint8_t *t = (uint8_t *)malloc(size);
    if (!t) return;
    if (fread(t, 1, size, f) != size) { free(t); return; }

    size_t pos = 0;
    if ((h[5] & 0x40) && size >= 4) {
        uint32_t es = (ver == 4) ? ss32(t) : be32(t) + 4;
        if (es < size) pos = es;
    }
    while (pos + 10 <= size) {
        const uint8_t *fh = t + pos;
        if (fh[0] == 0) break;
        uint32_t fs = (ver == 4) ? ss32(fh + 4) : be32(fh + 4);
        if (fs == 0 || pos + 10 + fs > size) break;
        const uint8_t *b = fh + 10;

        if (!memcmp(fh, "TIT2", 4) && fs > 1)      decode_text(m->title,  sizeof m->title,  b[0], b + 1, fs - 1);
        else if (!memcmp(fh, "TPE1", 4) && fs > 1) decode_text(m->artist, sizeof m->artist, b[0], b + 1, fs - 1);
        else if (!memcmp(fh, "TALB", 4) && fs > 1) decode_text(m->album,  sizeof m->album,  b[0], b + 1, fs - 1);
        else if (!memcmp(fh, "APIC", 4))           id3_apic(b, fs, m);

        pos += 10 + fs;
    }
    free(t);
}

/* ---------- FLAC ---------- */
static void flac_comment(const uint8_t *p, size_t n, Meta *m)
{
    if (n < 8) return;
    size_t pos = 4 + le32(p);
    if (pos + 4 > n) return;
    uint32_t cnt = le32(p + pos);
    pos += 4;
    for (uint32_t i = 0; i < cnt && pos + 4 <= n; i++) {
        uint32_t l = le32(p + pos);
        pos += 4;
        if (l > n - pos) break;
        const char *s = (const char *)(p + pos);
        char tmp[256];
        size_t cl = l < sizeof(tmp) - 1 ? l : sizeof(tmp) - 1;
        memcpy(tmp, s, cl);
        tmp[cl] = 0;
        if (!strncasecmp(tmp, "TITLE=", 6))       snprintf(m->title,  sizeof m->title,  "%s", tmp + 6);
        else if (!strncasecmp(tmp, "ARTIST=", 7)) snprintf(m->artist, sizeof m->artist, "%s", tmp + 7);
        else if (!strncasecmp(tmp, "ALBUM=", 6))  snprintf(m->album,  sizeof m->album,  "%s", tmp + 6);
        pos += l;
    }
}

static void flac_picture(const uint8_t *p, size_t n, Meta *m)
{
    size_t pos = 4;                                   /* picture type */
    if (n < 32) return;
    uint32_t ml = be32(p + pos); pos += 4 + ml;       /* mime */
    if (pos + 4 > n) return;
    uint32_t dl = be32(p + pos); pos += 4 + dl;       /* description */
    pos += 16;                                        /* w, h, depth, colors */
    if (pos + 4 > n) return;
    uint32_t pl = be32(p + pos); pos += 4;
    if (pl > n - pos) return;
    take_cover(m, p + pos, pl);
}

static void parse_flac(FILE *f, Meta *m)
{
    uint8_t magic[4];
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "fLaC", 4) != 0) return;
    for (int guard = 0; guard < 64; guard++) {
        int hd = fgetc(f);
        uint8_t l3[3];
        if (hd == EOF || fread(l3, 1, 3, f) != 3) return;
        int last = hd & 0x80, type = hd & 0x7F;
        uint32_t len = ((uint32_t)l3[0] << 16) | ((uint32_t)l3[1] << 8) | l3[2];

        if ((type == 4 || type == 6) && len < 8u * 1024u * 1024u) {
            uint8_t *b = (uint8_t *)malloc(len ? len : 1);
            if (!b) return;
            if (fread(b, 1, len, f) != len) { free(b); return; }
            if (type == 4) flac_comment(b, len, m); else flac_picture(b, len, m);
            free(b);
        } else {
            fseek(f, (long)len, SEEK_CUR);
        }
        if (last) return;
    }
}

/* ---------- folder cover ---------- */
static void folder_cover(const char *path, Meta *m)
{
    char dir[320];
    snprintf(dir, sizeof dir, "%s", path);
    char *s = strrchr(dir, '/');
    if (!s) return;
    s[1] = 0;

    static const char *names[] = { "cover.jpg", "folder.jpg", "cover.png", "folder.png",
                                   "Cover.jpg", "Folder.jpg", "front.jpg", "albumart.jpg", NULL };
    for (int i = 0; names[i] && !m->cover; i++) {
        char full[400];
        snprintf(full, sizeof full, "%s%s", dir, names[i]);
        FILE *f = fopen(full, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 16 && (unsigned long)sz < MAX_COVER) {
            uint8_t *b = (uint8_t *)malloc((size_t)sz);
            if (b && fread(b, 1, (size_t)sz, f) == (size_t)sz) { m->cover = b; m->cover_size = (size_t)sz; }
            else free(b);
        }
        fclose(f);
    }
}

void meta_read(const char *path, Meta *m)
{
    memset(m, 0, sizeof(*m));
    FILE *f = fopen(path, "rb");
    if (f) {
        const char *e = strrchr(path, '.');
        if (e && !strcasecmp(e, ".mp3"))       parse_id3(f, m);
        else if (e && !strcasecmp(e, ".flac")) parse_flac(f, m);
        fclose(f);
    }
    if (!m->cover) folder_cover(path, m);

    if (!m->title[0]) {                                  /* fallback: file name */
        const char *b = strrchr(path, '/');
        b = b ? b + 1 : path;
        snprintf(m->title, sizeof m->title, "%s", b);
        char *dot = strrchr(m->title, '.');
        if (dot) *dot = 0;
    }
}

void meta_free(Meta *m)
{
    free(m->cover);
    m->cover = NULL;
    m->cover_size = 0;
}
