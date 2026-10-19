/*
 * VitaFlow - minimalist music player for PS Vita (homebrew)
 * UI / input / library browser / equalizer screen.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <stdint.h>

#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/power.h>
#include <psp2/gxm.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <vita2d.h>

#include "player.h"
#include "meta.h"

unsigned int _newlib_heap_size_user = 128 * 1024 * 1024;

typedef unsigned int u32;
#define SW 960
#define SH 544
#define C(r, g, b, a) RGBA8((int)(r), (int)(g), (int)(b), (int)(a))
#define MAX_ENTRIES 2000
#define ROWS 11
#define ROW_H 34
#define ROW_Y 130

/* ===================================================================== */
/* state                                                                 */
/* ===================================================================== */
typedef enum { SCR_PLAYER, SCR_BROWSER, SCR_EQ } Screen;
typedef enum { REP_OFF = 0, REP_ALL, REP_ONE } Repeat;

typedef struct { char name[256]; int is_dir; } Entry;
typedef struct { char path[320]; } QItem;

static Screen screen = SCR_BROWSER;
static Entry *entries; static int ecount, esel, escroll;
static QItem *queue;   static int qcount, qindex = -1;
static char   cur_dir[320] = "ux0:/music/";

static Repeat repeat_mode = REP_OFF;
static int    shuffle_on = 0;

static char cur_title[128] = "Nothing playing", cur_artist[128] = "", cur_album[128] = "";
static vita2d_texture *cover_tex = NULL;

static float cur_acc[3] = { 120, 150, 255 }, tgt_acc[3] = { 120, 150, 255 };
static float cur_bg[3]  = { 22, 24, 44 },    tgt_bg[3]  = { 22, 24, 44 };

static vita2d_font *g_font = NULL;
static vita2d_pgf  *g_pgf  = NULL;

/* equalizer */
#define NPRESETS 6
static const char *preset_names[NPRESETS] = { "Flat", "Bass Boost", "Vocal", "Rock", "Electronic", "Acoustic" };
static const float presets[NPRESETS][EQ_BANDS] = {
    {  0,  0,  0,  0,  0,  0,  0,  0,  0,  0 },
    {  6,  5,  4,  2,  0,  0,  0,  0,  0,  0 },
    { -2, -2, -1,  1,  3,  4,  3,  1,  0, -1 },
    {  5,  4,  2, -1, -2, -1,  2,  4,  5,  5 },
    {  5,  4,  1,  0, -2,  2,  1,  3,  4,  5 },
    {  4,  3,  2,  1,  2,  2,  3,  3,  2,  1 },
};
static const char *freq_lbl[EQ_BANDS] = { "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k" };
static int preset = 0;           /* -1 = custom */
static int eq_sel = 5;

/* input */
static unsigned btn_now, btn_old, btn_pressed;
static int hold[4];
static const unsigned dpad[4] = { SCE_CTRL_UP, SCE_CTRL_DOWN, SCE_CTRL_LEFT, SCE_CTRL_RIGHT };
static int   t_down, t_was, t_tap, t_rel;
static float t_x, t_y, t_lx, t_ly;
#define PRESSED(b) (btn_pressed & (b))

static int screen_off = 0;
static int drag_seek = 0; static float drag_frac = 0;

static char toast_msg[96]; static int toast_t = 0;
static int cfg_dirty = 0, cfg_idle = 0;

/* ===================================================================== */
/* config                                                                */
/* ===================================================================== */
#define CFG_MAGIC 0x56464C32
#define CFG_PATH  "ux0:data/VitaFlow/config.bin"
typedef struct {
    uint32_t magic;
    float gains[EQ_BANDS];
    int preset, eq_on, repeat, shuffle;
    float volume;
    char dir[320];
} Config;

static void save_config(void)
{
    Config c;
    memset(&c, 0, sizeof c);
    c.magic = CFG_MAGIC;
    for (int i = 0; i < EQ_BANDS; i++) c.gains[i] = eq_get_gain(i);
    c.preset = preset; c.eq_on = eq_enabled(); c.repeat = repeat_mode; c.shuffle = shuffle_on;
    c.volume = player_get_volume();
    snprintf(c.dir, sizeof c.dir, "%s", cur_dir);
    sceIoMkdir("ux0:data/VitaFlow", 0777);
    FILE *f = fopen(CFG_PATH, "wb");
    if (f) { fwrite(&c, 1, sizeof c, f); fclose(f); }
    cfg_dirty = 0;
}

static void load_config(void)
{
    Config c;
    FILE *f = fopen(CFG_PATH, "rb");
    if (!f) return;
    size_t r = fread(&c, 1, sizeof c, f);
    fclose(f);
    if (r != sizeof c || c.magic != CFG_MAGIC) return;
    for (int i = 0; i < EQ_BANDS; i++) eq_set_gain(i, c.gains[i]);
    preset = c.preset; eq_set_enabled(c.eq_on);
    repeat_mode = (Repeat)c.repeat; shuffle_on = c.shuffle;
    player_set_volume(c.volume);
    if (c.dir[0]) snprintf(cur_dir, sizeof cur_dir, "%s", c.dir);
}

static void touch_cfg(void) { cfg_dirty = 1; cfg_idle = 0; }

/* ===================================================================== */
/* text helpers                                                          */
/* ===================================================================== */
static int tw(const char *s, float px)
{
    if (g_font) return vita2d_font_text_width(g_font, (unsigned)px, s);
    return vita2d_pgf_text_width(g_pgf, px / 20.0f, s);
}
static void txt(float x, float y, u32 c, float px, const char *s)
{
    if (g_font) vita2d_font_draw_text(g_font, (int)x, (int)y, c, (unsigned)px, s);
    else        vita2d_pgf_draw_text(g_pgf, (int)x, (int)y, c, px / 20.0f, s);
}
static void txt_r(float xr, float y, u32 c, float px, const char *s) { txt(xr - tw(s, px), y, c, px, s); }
static void txt_c(float xc, float y, u32 c, float px, const char *s) { txt(xc - tw(s, px) / 2.0f, y, c, px, s); }

static void fit(char *dst, size_t n, const char *src, float px, int maxw)
{
    snprintf(dst, n, "%s", src);
    if (tw(dst, px) <= maxw) return;
    size_t len = strlen(dst);
    while (len > 1) {
        len--;
        while (len > 1 && (((unsigned char)dst[len]) & 0xC0) == 0x80) len--;
        char tmp[300];
        snprintf(tmp, sizeof tmp, "%.*s...", (int)len, dst);
        if (tw(tmp, px) <= maxw) { snprintf(dst, n, "%s", tmp); return; }
    }
    snprintf(dst, n, "...");
}

static void toast(const char *s) { snprintf(toast_msg, sizeof toast_msg, "%s", s); toast_t = 120; }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

/* ===================================================================== */
/* drawing primitives                                                    */
/* ===================================================================== */
static void tri_right(float x, float y, float w, float h, u32 c)
{
    int cols = (int)(w / 2);
    for (int i = 0; i < cols; i++) {
        float hh = h * (1.0f - (float)i / (float)cols);
        vita2d_draw_rectangle(x + i * 2, y + (h - hh) / 2, 2, hh, c);
    }
}
static void tri_left(float x, float y, float w, float h, u32 c)
{
    int cols = (int)(w / 2);
    for (int i = 0; i < cols; i++) {
        float hh = h * (1.0f - (float)i / (float)cols);
        vita2d_draw_rectangle(x + w - (i + 1) * 2, y + (h - hh) / 2, 2, hh, c);
    }
}
static void icon_prev(float cx, float cy, float s, u32 c)
{
    vita2d_draw_rectangle(cx - s, cy - s * 0.8f, 3, s * 1.6f, c);
    tri_left(cx - s + 5, cy - s * 0.8f, s * 1.6f, s * 1.6f, c);
}
static void icon_next(float cx, float cy, float s, u32 c)
{
    vita2d_draw_rectangle(cx + s - 3, cy - s * 0.8f, 3, s * 1.6f, c);
    tri_right(cx - s - 2, cy - s * 0.8f, s * 1.6f, s * 1.6f, c);
}

static int hit(float x, float y, float w, float h)
{
    return t_tap && t_x >= x && t_x <= x + w && t_y >= y && t_y <= y + h;
}

/* small pill button in the top bar, right-aligned at xr. returns 1 if tapped */
static int chip(float xr, float y, const char *label, int active)
{
    float w = (float)tw(label, 15) + 24, x = xr - w;
    vita2d_draw_rectangle(x, y, w, 28, C(255, 255, 255, active ? 46 : 20));
    txt(x + 12, y + 20, C(255, 255, 255, active ? 255 : 190), 15, label);
    return hit(x, y, w, 28);
}

static void draw_bg(void)
{
    for (int i = 0; i < SH / 8; i++) {
        float t = (float)i / (float)(SH / 8 - 1);
        t = powf(t, 0.65f);
        vita2d_draw_rectangle(0, (float)(i * 8), SW, 8,
            C(lerpf(cur_bg[0], 11, t), lerpf(cur_bg[1], 11, t), lerpf(cur_bg[2], 15, t), 255));
    }
}

static void theme_update(void)
{
    for (int i = 0; i < 3; i++) {
        cur_acc[i] = lerpf(cur_acc[i], tgt_acc[i], 0.08f);
        cur_bg[i]  = lerpf(cur_bg[i],  tgt_bg[i],  0.08f);
    }
}
static u32 acc(int a) { return C(cur_acc[0], cur_acc[1], cur_acc[2], a); }

static void fmt_time(char *b, size_t n, int s)
{
    if (s < 0) s = 0;
    snprintf(b, n, "%d:%02d", s / 60, s % 60);
}

/* ===================================================================== */
/* cover art                                                             */
/* ===================================================================== */
static void cover_theme(vita2d_texture *t)
{
    int w = vita2d_texture_get_width(t), h = vita2d_texture_get_height(t);
    int st = vita2d_texture_get_stride(t);
    const uint8_t *d = (const uint8_t *)vita2d_texture_get_datap(t);
    float r = 0, g = 0, b = 0;
    for (int j = 0; j < 8; j++)
        for (int i = 0; i < 8; i++) {
            int x = (2 * i + 1) * w / 16, y = (2 * j + 1) * h / 16;
            uint32_t p = *(const uint32_t *)(d + y * st + x * 4);
            r += (float)(p & 0xFF); g += (float)((p >> 8) & 0xFF); b += (float)((p >> 16) & 0xFF);
        }
    r /= 64; g /= 64; b /= 64;
    float m = fmaxf(r, fmaxf(g, b)); if (m < 1) m = 1;
    float k = 235.0f / m;
    tgt_acc[0] = clampf(r * k, 90, 255); tgt_acc[1] = clampf(g * k, 90, 255); tgt_acc[2] = clampf(b * k, 90, 255);
    tgt_bg[0] = r * 0.30f; tgt_bg[1] = g * 0.30f; tgt_bg[2] = b * 0.30f;
}

static void set_cover(const Meta *m)
{
    if (cover_tex) { vita2d_wait_rendering_done(); vita2d_free_texture(cover_tex); cover_tex = NULL; }
    if (m->cover && m->cover_size > 4) {
        if (m->cover[0] == 0xFF && m->cover[1] == 0xD8) cover_tex = vita2d_load_JPEG_buffer(m->cover, m->cover_size);
        else if (m->cover[0] == 0x89 && m->cover[1] == 'P') cover_tex = vita2d_load_PNG_buffer(m->cover);
    }
    if (cover_tex) {
        vita2d_texture_set_filters(cover_tex, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
        cover_theme(cover_tex);
    } else {
        tgt_acc[0] = 120; tgt_acc[1] = 150; tgt_acc[2] = 255;
        tgt_bg[0] = 22;   tgt_bg[1] = 24;   tgt_bg[2] = 44;
    }
}

/* ===================================================================== */
/* library / queue                                                       */
/* ===================================================================== */
static int is_audio(const char *n)
{
    const char *e = strrchr(n, '.');
    return e && (!strcasecmp(e, ".mp3") || !strcasecmp(e, ".flac") || !strcasecmp(e, ".ogg"));
}
static int at_root(const char *p)
{
    const char *c = strchr(p, ':');
    return c && c[1] == '/' && c[2] == 0;
}
static int dir_ok(const char *p)
{
    SceUID d = sceIoDopen(p);
    if (d < 0) return 0;
    sceIoDclose(d);
    return 1;
}
static int cmp_entry(const void *a, const void *b)
{
    const Entry *x = (const Entry *)a, *y = (const Entry *)b;
    if (x->is_dir != y->is_dir) return y->is_dir - x->is_dir;
    return strcasecmp(x->name, y->name);
}

static void scan_dir(void)
{
    ecount = 0; esel = 0; escroll = 0;
    int first = 0;
    if (!at_root(cur_dir)) {
        snprintf(entries[0].name, sizeof entries[0].name, "..");
        entries[0].is_dir = 1;
        ecount = 1; first = 1;
    }
    SceUID d = sceIoDopen(cur_dir);
    if (d < 0) return;
    SceIoDirent ent;
    while (ecount < MAX_ENTRIES) {
        memset(&ent, 0, sizeof ent);
        if (sceIoDread(d, &ent) <= 0) break;
        if (ent.d_name[0] == '.') continue;
        int isd = SCE_S_ISDIR(ent.d_stat.st_mode) ? 1 : 0;
        if (!isd && !is_audio(ent.d_name)) continue;
        snprintf(entries[ecount].name, sizeof entries[ecount].name, "%s", ent.d_name);
        entries[ecount].is_dir = isd;
        ecount++;
    }
    sceIoDclose(d);
    qsort(entries + first, (size_t)(ecount - first), sizeof(Entry), cmp_entry);
}

static void go_parent(void)
{
    size_t l = strlen(cur_dir);
    if (l > 0 && cur_dir[l - 1] == '/') cur_dir[--l] = 0;
    char *s = strrchr(cur_dir, '/');
    if (s) s[1] = 0; else strcat(cur_dir, "/");
    scan_dir();
}

static void switch_drive(int dir)
{
    static const char *drives[] = { "ux0:/", "uma0:/", "imc0:/", "xmc0:/", "ur0:/" };
    const int n = 5;
    int cur = 0;
    for (int i = 0; i < n; i++) if (!strncmp(cur_dir, drives[i], strlen(drives[i]) - 1)) cur = i;
    for (int k = 1; k <= n; k++) {
        int j = ((cur + dir * k) % n + n) % n;
        if (dir_ok(drives[j])) {
            snprintf(cur_dir, sizeof cur_dir, "%s", drives[j]);
            scan_dir();
            toast(drives[j]);
            return;
        }
    }
}

static void play_index(int i)
{
    if (i < 0 || i >= qcount) return;
    qindex = i;
    int r = player_load_and_play(queue[i].path);
    if (r < 0) { toast(r == -2 ? "File too large (max 80 MB)" : "Can't play this file"); return; }
    Meta m;
    meta_read(queue[i].path, &m);
    snprintf(cur_title, sizeof cur_title, "%s", m.title);
    snprintf(cur_artist, sizeof cur_artist, "%s", m.artist);
    snprintf(cur_album, sizeof cur_album, "%s", m.album);
    set_cover(&m);
    meta_free(&m);
}

static void advance(int dir, int manual)
{
    if (qcount == 0) return;
    int n = qindex;
    if (!manual && repeat_mode == REP_ONE) {
        n = qindex;
    } else if (shuffle_on && qcount > 1) {
        do { n = rand() % qcount; } while (n == qindex);
    } else {
        n = qindex + dir;
        if (n >= qcount) {
            if (repeat_mode == REP_ALL || manual) n = 0;
            else { player_seek_sec(0); player_set_playing(0); return; }
        }
        if (n < 0) n = manual ? qcount - 1 : 0;
    }
    play_index(n);
}

static void open_entry(int idx)
{
    if (idx < 0 || idx >= ecount) return;
    Entry *e = &entries[idx];
    if (e->is_dir) {
        if (!strcmp(e->name, "..")) { go_parent(); return; }
        char np[320];
        snprintf(np, sizeof np, "%s%s/", cur_dir, e->name);
        if (dir_ok(np)) { snprintf(cur_dir, sizeof cur_dir, "%s", np); scan_dir(); touch_cfg(); }
        return;
    }
    qcount = 0;
    int start = 0;
    for (int i = 0; i < ecount; i++) {
        if (entries[i].is_dir) continue;
        if (i == idx) start = qcount;
        snprintf(queue[qcount].path, sizeof queue[qcount].path, "%s%s", cur_dir, entries[i].name);
        qcount++;
    }
    play_index(start);
    screen = SCR_PLAYER;
}

/* ===================================================================== */
/* equalizer helpers                                                     */
/* ===================================================================== */
static void apply_preset(int p)
{
    if (p < 0) p = NPRESETS - 1;
    if (p >= NPRESETS) p = 0;
    preset = p;
    for (int b = 0; b < EQ_BANDS; b++) eq_set_gain(b, presets[p][b]);
    touch_cfg();
}
static void adjust_band(int b, float db)
{
    eq_set_gain(b, eq_get_gain(b) + db);
    preset = -1;
    touch_cfg();
}

/* ===================================================================== */
/* input                                                                 */
/* ===================================================================== */
static int rep(int i, int first, int every)
{
    int h = hold[i];
    return h == 1 || (h > first && ((h - first) % every) == 0);
}

static void poll_input(void)
{
    SceCtrlData pad;
    memset(&pad, 0, sizeof pad);
    sceCtrlPeekBufferPositive(0, &pad, 1);
    btn_old = btn_now; btn_now = pad.buttons;
    btn_pressed = btn_now & ~btn_old;
    for (int i = 0; i < 4; i++) hold[i] = (btn_now & dpad[i]) ? hold[i] + 1 : 0;

    SceTouchData td;
    memset(&td, 0, sizeof td);
    sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1);
    t_was = t_down;
    t_down = td.reportNum > 0;
    if (t_down) {
        t_lx = t_x; t_ly = t_y;
        t_x = td.report[0].x * 0.5f; t_y = td.report[0].y * 0.5f;
    }
    t_tap = t_down && !t_was;
    t_rel = !t_down && t_was;
    if (t_tap) { t_lx = t_x; t_ly = t_y; }
}

/* ===================================================================== */
/* screens                                                               */
/* ===================================================================== */
#define COVER_S 300
#define COVER_X 90
#define COVER_Y 122
#define COL_X   470.0f
#define COL_W   410.0f

static void screen_player(void)
{
    draw_bg();
    txt(40, 46, C(255, 255, 255, 150), 17, "VitaFlow");
    char bat[16];
    snprintf(bat, sizeof bat, "%d%%", scePowerGetBatteryLifePercent());
    txt_r(920, 46, C(255, 255, 255, 130), 15, bat);
    float bw = (float)tw(bat, 15);
    int to_eq  = chip(920 - bw - 18, 26, "EQ", eq_enabled());
    int to_lib = chip(920 - bw - 18 - ((float)tw("EQ", 15) + 24) - 10, 26, "LIBRARY", 0);

    /* ----- cover ----- */
    for (int k = 1; k <= 6; k++)
        vita2d_draw_rectangle(COVER_X - k, COVER_Y - k + 10, COVER_S + 2 * k, COVER_S + 2 * k, C(0, 0, 0, 16));
    if (cover_tex) {
        float w = (float)vita2d_texture_get_width(cover_tex), h = (float)vita2d_texture_get_height(cover_tex);
        float s = COVER_S / fmaxf(w, h);
        vita2d_draw_rectangle(COVER_X, COVER_Y, COVER_S, COVER_S, C(0, 0, 0, 255));
        vita2d_draw_texture_scale(cover_tex, COVER_X + (COVER_S - w * s) / 2, COVER_Y + (COVER_S - h * s) / 2, s, s);
    } else {
        float cx = COVER_X + COVER_S / 2, cy = COVER_Y + COVER_S / 2;
        vita2d_draw_rectangle(COVER_X, COVER_Y, COVER_S, COVER_S, C(255, 255, 255, 12));
        vita2d_draw_fill_circle(cx, cy, 118, C(255, 255, 255, 12));
        vita2d_draw_fill_circle(cx, cy, 84, C(255, 255, 255, 12));
        vita2d_draw_fill_circle(cx, cy, 50, C(255, 255, 255, 12));
        vita2d_draw_fill_circle(cx, cy, 14, acc(255));
    }

    /* ----- title / artist ----- */
    char buf[300];
    fit(buf, sizeof buf, cur_title, 32, (int)COL_W);
    txt(COL_X, 196, C(255, 255, 255, 255), 32, buf);
    const char *sub = cur_artist[0] ? cur_artist : (cur_album[0] ? cur_album : "");
    fit(buf, sizeof buf, sub, 21, (int)COL_W);
    txt(COL_X, 232, C(255, 255, 255, 150), 21, buf);

    /* ----- waveform ----- */
    {
        float wv[512];
        player_get_wave(wv);
        float py = 0, px = 0;
        int playing = player_is_playing();
        u32 wc = acc(playing ? 170 : 60);
        for (int k = 0; k < 100; k++) {
            float a = wv[k * 5 + 2] * 30.0f;
            float x = COL_X + k * (COL_W / 99.0f), y = 270 + clampf(a, -16, 16);
            if (k > 0) vita2d_draw_line(px, py, x, y, wc);
            px = x; py = y;
        }
    }

    /* ----- progress ----- */
    float pos = player_position_sec(), dur = player_duration_sec();
    float frac = dur > 0 ? clampf(pos / dur, 0, 1) : 0;
    if (t_tap && t_x >= COL_X - 16 && t_x <= COL_X + COL_W + 16 && t_y >= 296 && t_y <= 346 && player_has_track()) drag_seek = 1;
    if (drag_seek) {
        if (t_down) drag_frac = clampf((t_x - COL_X) / COL_W, 0, 1);
        if (t_rel) { player_seek_sec(drag_frac * dur); drag_seek = 0; }
        frac = drag_frac;
    }
    vita2d_draw_rectangle(COL_X, 318, COL_W, 4, C(255, 255, 255, 46));
    vita2d_draw_rectangle(COL_X, 318, COL_W * frac, 4, C(255, 255, 255, 255));
    vita2d_draw_fill_circle(COL_X + COL_W * frac, 320, drag_seek ? 9 : 6, C(255, 255, 255, 255));
    char t1[16], t2[16];
    fmt_time(t1, sizeof t1, (int)(frac * dur));
    fmt_time(t2, sizeof t2, (int)dur);
    txt(COL_X, 352, C(255, 255, 255, 140), 15, t1);
    txt_r(COL_X + COL_W, 352, C(255, 255, 255, 140), 15, t2);

    /* ----- transport ----- */
    const float cy = 410, px_ = COL_X + COL_W / 2;
    icon_prev(px_ - 90, cy, 14, C(255, 255, 255, 235));
    icon_next(px_ + 90, cy, 14, C(255, 255, 255, 235));
    vita2d_draw_fill_circle(px_, cy, 34, C(255, 255, 255, 255));
    if (player_is_playing()) {
        vita2d_draw_rectangle(px_ - 10, cy - 13, 7, 26, C(15, 15, 20, 255));
        vita2d_draw_rectangle(px_ + 3, cy - 13, 7, 26, C(15, 15, 20, 255));
    } else {
        tri_right(px_ - 8, cy - 14, 24, 28, C(15, 15, 20, 255));
    }

    /* ----- status row ----- */
    {
        const char *rl = repeat_mode == REP_OFF ? "REPEAT OFF" : (repeat_mode == REP_ALL ? "REPEAT ALL" : "REPEAT ONE");
        float x = COL_X;
        txt(x, 484, C(255, 255, 255, repeat_mode ? 230 : 90), 14, rl);
        x += tw(rl, 14) + 22;
        txt(x, 484, C(255, 255, 255, shuffle_on ? 230 : 90), 14, "SHUFFLE");
        x += tw("SHUFFLE", 14) + 22;
        txt(x, 484, C(255, 255, 255, eq_enabled() ? 230 : 90), 14, "EQ");
        float v = player_get_volume();
        vita2d_draw_rectangle(COL_X + COL_W - 110, 479, 110, 3, C(255, 255, 255, 46));
        vita2d_draw_rectangle(COL_X + COL_W - 110, 479, 110 * v, 3, C(255, 255, 255, 220));
    }
    txt(COL_X, 522, C(255, 255, 255, 70), 13,
        "X Play   L/R Track   <> Seek   ^v Volume   /\\ Library   [] EQ   O Repeat   START Shuffle   SELECT Screen off");

    /* ----- input ----- */
    int pl = (t_tap && hypotf(t_x - px_, t_y - cy) < 46);
    int tp = (t_tap && hypotf(t_x - (px_ - 90), t_y - cy) < 40);
    int tn = (t_tap && hypotf(t_x - (px_ + 90), t_y - cy) < 40);

    if (PRESSED(SCE_CTRL_CROSS) || pl) { if (player_has_track()) player_toggle_pause(); else screen = SCR_BROWSER; }
    if (PRESSED(SCE_CTRL_LTRIGGER) || tp) {
        if (player_position_sec() > 3.0f) player_seek_sec(0); else advance(-1, 1);
    }
    if (PRESSED(SCE_CTRL_RTRIGGER) || tn) advance(1, 1);
    if (rep(2, 25, 8)) player_seek_rel(-5);
    if (rep(3, 25, 8)) player_seek_rel(5);
    if (rep(0, 12, 3)) { player_set_volume(player_get_volume() + 0.02f); touch_cfg(); }
    if (rep(1, 12, 3)) { player_set_volume(player_get_volume() - 0.02f); touch_cfg(); }
    if (PRESSED(SCE_CTRL_TRIANGLE) || to_lib) screen = SCR_BROWSER;
    if (PRESSED(SCE_CTRL_SQUARE) || to_eq) screen = SCR_EQ;
    if (PRESSED(SCE_CTRL_CIRCLE))  { repeat_mode = (Repeat)((repeat_mode + 1) % 3); touch_cfg(); }
    if (PRESSED(SCE_CTRL_START))   { shuffle_on = !shuffle_on; touch_cfg(); }
    if (PRESSED(SCE_CTRL_SELECT))  {
        screen_off = 1;
        scePowerRequestDisplayOff();
    }
}

static void screen_browser(void)
{
    draw_bg();
    txt(40, 46, C(255, 255, 255, 150), 17, "VitaFlow");
    int to_player = player_has_track() ? chip(920, 26, "NOW PLAYING", 1) : 0;

    txt(60, 92, C(255, 255, 255, 255), 30, "Library");
    char buf[300];
    fit(buf, sizeof buf, cur_dir, 15, 800);
    txt(60, 116, C(255, 255, 255, 110), 15, buf);

    if (esel < escroll) escroll = esel;
    if (esel >= escroll + ROWS) escroll = esel - ROWS + 1;

    if (ecount == 0)
        txt_c(SW / 2, 300, C(255, 255, 255, 110), 20, "No music here. Put files in ux0:/music or press L/R to change drive.");

    for (int r = 0; r < ROWS; r++) {
        int i = escroll + r;
        if (i >= ecount) break;
        float y = ROW_Y + r * ROW_H;
        int sel = (i == esel);
        if (sel) {
            vita2d_draw_rectangle(40, y, 880, ROW_H - 2, C(255, 255, 255, 24));
            vita2d_draw_rectangle(40, y, 3, ROW_H - 2, acc(255));
        }
        float iy = y + (ROW_H - 2) / 2;
        if (entries[i].is_dir) {
            vita2d_draw_rectangle(66, iy - 5, 16, 11, C(255, 255, 255, sel ? 200 : 110));
            vita2d_draw_rectangle(66, iy - 8, 7, 3, C(255, 255, 255, sel ? 200 : 110));
        } else {
            vita2d_draw_fill_circle(74, iy, 4, sel ? acc(255) : C(255, 255, 255, 110));
        }
        fit(buf, sizeof buf, entries[i].name, 20, 780);
        txt(100, y + 23, C(255, 255, 255, sel ? 255 : 190), 20, buf);
    }

    /* scrollbar */
    if (ecount > ROWS) {
        float th = (float)(ROWS * ROW_H);
        float bh = th * ROWS / ecount, by = ROW_Y + th * escroll / ecount;
        vita2d_draw_rectangle(928, ROW_Y, 2, th, C(255, 255, 255, 25));
        vita2d_draw_rectangle(928, by, 2, bh, C(255, 255, 255, 120));
    }
    txt(60, 526, C(255, 255, 255, 70), 13, "X Open / Play   O Parent folder   L/R Drive   /\\ Now playing   Tap a row to open it");

    /* input */
    if (rep(0, 15, 3) && esel > 0) esel--;
    if (rep(1, 15, 3) && esel < ecount - 1) esel++;
    if (rep(2, 15, 4)) { esel -= ROWS; if (esel < 0) esel = 0; }
    if (rep(3, 15, 4)) { esel += ROWS; if (esel > ecount - 1) esel = ecount - 1; }
    if (PRESSED(SCE_CTRL_CROSS)) open_entry(esel);
    if (PRESSED(SCE_CTRL_CIRCLE) && !at_root(cur_dir)) go_parent();
    if (PRESSED(SCE_CTRL_LTRIGGER)) switch_drive(-1);
    if (PRESSED(SCE_CTRL_RTRIGGER)) switch_drive(1);
    if ((PRESSED(SCE_CTRL_TRIANGLE) || to_player) && player_has_track()) screen = SCR_PLAYER;

    if (t_tap && t_y >= ROW_Y && t_y < ROW_Y + ROWS * ROW_H && t_x < 920) {
        int row = escroll + (int)((t_y - ROW_Y) / ROW_H);
        if (row < ecount) { esel = row; open_entry(row); }
    }
}

static void screen_eq(void)
{
    draw_bg();
    txt(40, 46, C(255, 255, 255, 150), 17, "VitaFlow");
    int back = chip(920, 26, "BACK", 0);
    int tgl  = chip(920 - ((float)tw("BACK", 15) + 24) - 10, 26, eq_enabled() ? "EQ ON" : "EQ OFF", eq_enabled());

    txt(60, 92, C(255, 255, 255, 255), 30, "Equalizer");
    txt(60, 118, acc(255), 17, preset >= 0 ? preset_names[preset] : "Custom");

    const float x0 = 90, slot = 78, top = 140, bot = 400, mid = 270;
    float dim = eq_enabled() ? 1.0f : 0.35f;

    /* touch: drag on bars */
    if (t_down && t_x >= x0 && t_x < x0 + slot * EQ_BANDS && t_y >= top - 20 && t_y <= bot + 20 && !back && !tgl) {
        int b = (int)((t_x - x0) / slot);
        if (t_tap || b == eq_sel) {
            eq_sel = b;
            float g = (mid - t_y) / (mid - top) * 12.0f;
            g = roundf(clampf(g, -12, 12) * 2.0f) / 2.0f;
            if (g != eq_get_gain(b)) { eq_set_gain(b, g); preset = -1; touch_cfg(); }
        }
    }

    for (int i = 0; i < EQ_BANDS; i++) {
        float cx = x0 + slot * i + slot / 2;
        float g = eq_get_gain(i);
        float y = mid - g / 12.0f * (mid - top);
        int sel = (i == eq_sel);
        vita2d_draw_rectangle(cx - 1.5f, top, 3, bot - top, C(255, 255, 255, 40 * dim));
        vita2d_draw_rectangle(cx - 10, mid - 1, 20, 2, C(255, 255, 255, 70 * dim));
        float fy = y < mid ? y : mid;
        vita2d_draw_rectangle(cx - 1.5f, fy, 3, fabsf(y - mid), acc(255 * dim));
        vita2d_draw_fill_circle(cx, y, sel ? 12 : 8, sel ? C(255, 255, 255, 255 * dim) : acc(255 * dim));
        txt_c(cx, 432, C(255, 255, 255, (sel ? 255 : 140) * dim), 16, freq_lbl[i]);
        char gb[16];
        snprintf(gb, sizeof gb, "%+.1f", g);
        txt_c(cx, 456, C(255, 255, 255, (sel ? 230 : 100) * dim), 15, gb);
    }
    txt_c(x0 - 38, mid + 5, C(255, 255, 255, 80), 13, "0 dB");
    txt_c(x0 - 38, top + 5, C(255, 255, 255, 60), 13, "+12");
    txt_c(x0 - 38, bot + 5, C(255, 255, 255, 60), 13, "-12");

    txt(60, 526, C(255, 255, 255, 70), 13,
        "<> Band   ^v Gain (0.5 dB)   L/R Preset   X Reset   /\\ EQ on/off   O Back   Drag the bars with your finger");

    /* input */
    if (rep(2, 15, 4) && eq_sel > 0) eq_sel--;
    if (rep(3, 15, 4) && eq_sel < EQ_BANDS - 1) eq_sel++;
    if (rep(0, 12, 3)) adjust_band(eq_sel, 0.5f);
    if (rep(1, 12, 3)) adjust_band(eq_sel, -0.5f);
    if (PRESSED(SCE_CTRL_LTRIGGER)) apply_preset(preset < 0 ? 0 : preset - 1);
    if (PRESSED(SCE_CTRL_RTRIGGER)) apply_preset(preset < 0 ? 0 : preset + 1);
    if (PRESSED(SCE_CTRL_CROSS))    apply_preset(0);
    if (PRESSED(SCE_CTRL_TRIANGLE) || tgl) { eq_set_enabled(!eq_enabled()); touch_cfg(); }
    if (PRESSED(SCE_CTRL_CIRCLE) || PRESSED(SCE_CTRL_SQUARE) || back) { screen = SCR_PLAYER; save_config(); }
}

/* ===================================================================== */
int main(void)
{
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

    vita2d_init();
    vita2d_set_clear_color(RGBA8(11, 11, 15, 255));
    g_font = vita2d_load_font_file("app0:font.ttf");
    if (!g_font) g_pgf = vita2d_load_default_pgf();

    entries = (Entry *)calloc(MAX_ENTRIES, sizeof(Entry));
    queue   = (QItem *)calloc(MAX_ENTRIES, sizeof(QItem));
    player_init();
    load_config();
    if (!dir_ok(cur_dir)) snprintf(cur_dir, sizeof cur_dir, "ux0:/");
    scan_dir();

    int frame = 0;
    while (1) {
        poll_input();
        frame++;

        if (player_track_ended()) advance(1, 0);

        if (screen_off) {
            if (btn_pressed || t_tap) {
                scePowerRequestDisplayOn();
                screen_off = 0;
                btn_pressed = 0; t_tap = 0;
            }
            sceKernelDelayThread(33000);
            continue;
        }

        theme_update();
        vita2d_start_drawing();
        vita2d_clear_screen();

        switch (screen) {
        case SCR_PLAYER:  screen_player();  break;
        case SCR_BROWSER: screen_browser(); break;
        case SCR_EQ:      screen_eq();      break;
        }

        if (toast_t > 0) {
            int a = toast_t > 20 ? 255 : toast_t * 12;
            float w = (float)tw(toast_msg, 17) + 40;
            vita2d_draw_rectangle(SW / 2 - w / 2, 470, w, 36, C(0, 0, 0, a * 0.75f));
            txt_c(SW / 2, 494, C(255, 255, 255, a), 17, toast_msg);
            toast_t--;
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();

        if (cfg_dirty && ++cfg_idle > 120) save_config();
        (void)frame;
    }

    return 0;
}
