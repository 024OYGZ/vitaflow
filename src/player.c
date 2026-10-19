/*
 * VitaFlow - audio engine
 *  - whole file is loaded into RAM, decoded by minimp3 / dr_flac / stb_vorbis
 *  - dedicated audio thread (keeps playing while the screen is off)
 *  - 10 band peaking-biquad equalizer
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <stdint.h>

#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>

#define MINIMP3_NO_STDIO
#define MINIMP3_NO_SIMD
#include "third_party/minimp3_ex.h"

#define DR_FLAC_NO_STDIO
#include "third_party/dr_flac.h"

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_HEADER_ONLY
#include "third_party/stb_vorbis.c"

#include "player.h"

#define GRAIN      2048                 /* frames per audio buffer (multiple of 64) */
#define MAX_FILE   (80u * 1024u * 1024u)

const float EQ_FREQS[EQ_BANDS] = { 31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };

/* ------------------------------------------------------------------ */
/* decoder                                                            */
/* ------------------------------------------------------------------ */
typedef enum { FMT_NONE = 0, FMT_MP3, FMT_FLAC, FMT_OGG } Fmt;

static struct {
    Fmt        fmt;
    uint8_t   *data;
    size_t     size;
    mp3dec_ex_t mp3;
    drflac    *flac;
    stb_vorbis *ogg;
    int        rate, ch;
    uint64_t   total, pos;              /* in frames */
} D;

static SceUID g_mtx = -1, g_thread = -1;
static volatile int g_run = 0, g_playing = 0, g_ended = 0;
static volatile float g_volume = 0.8f;

static void dec_close(void)
{
    switch (D.fmt) {
    case FMT_MP3:  mp3dec_ex_close(&D.mp3); break;
    case FMT_FLAC: if (D.flac) drflac_close(D.flac); break;
    case FMT_OGG:  if (D.ogg) stb_vorbis_close(D.ogg); break;
    default: break;
    }
    free(D.data);
    memset(&D, 0, sizeof(D));
}

/* takes ownership of data; frees it on failure */
static int dec_open(Fmt fmt, uint8_t *data, size_t size)
{
    memset(&D, 0, sizeof(D));
    D.data = data;
    D.size = size;

    switch (fmt) {
    case FMT_MP3:
        if (mp3dec_ex_open_buf(&D.mp3, data, size, MP3D_SEEK_TO_SAMPLE))
            goto fail;
        D.rate  = D.mp3.info.hz;
        D.ch    = D.mp3.info.channels;
        D.total = D.ch ? (uint64_t)(D.mp3.samples / D.ch) : 0;
        break;
    case FMT_FLAC:
        D.flac = drflac_open_memory(data, size, NULL);
        if (!D.flac) goto fail;
        D.rate  = (int)D.flac->sampleRate;
        D.ch    = (int)D.flac->channels;
        D.total = D.flac->totalPCMFrameCount;
        break;
    case FMT_OGG: {
        int err = 0;
        D.ogg = stb_vorbis_open_memory(data, (int)size, &err, NULL);
        if (!D.ogg) goto fail;
        stb_vorbis_info vi = stb_vorbis_get_info(D.ogg);
        D.rate  = (int)vi.sample_rate;
        D.ch    = vi.channels;
        D.total = stb_vorbis_stream_length_in_samples(D.ogg);
        break;
    }
    default: goto fail;
    }

    if (D.ch < 1 || D.ch > 8 || D.rate < 8000 || D.rate > 192000) {
        D.fmt = fmt;
        dec_close();
        return -1;
    }
    D.fmt = fmt;
    return 0;

fail:
    free(data);
    memset(&D, 0, sizeof(D));
    return -1;
}

static int16_t tmpbuf[8 * 2048];

/* reads `frames` frames, always returns interleaved STEREO int16 */
static int dec_read(int16_t *out, int frames)
{
    int done = 0;
    while (done < frames) {
        int want = frames - done;
        if (want > 2048) want = 2048;
        int got = 0;

        switch (D.fmt) {
        case FMT_MP3:
            got = (int)(mp3dec_ex_read(&D.mp3, tmpbuf, (size_t)want * D.ch) / (size_t)D.ch);
            break;
        case FMT_FLAC:
            got = (int)drflac_read_pcm_frames_s16(D.flac, (drflac_uint64)want, tmpbuf);
            break;
        case FMT_OGG:
            got = stb_vorbis_get_samples_short_interleaved(D.ogg, D.ch, tmpbuf, want * D.ch);
            break;
        default: break;
        }
        if (got <= 0) break;

        for (int i = 0; i < got; i++) {
            int16_t l = tmpbuf[i * D.ch];
            int16_t r = (D.ch > 1) ? tmpbuf[i * D.ch + 1] : l;
            out[(done + i) * 2]     = l;
            out[(done + i) * 2 + 1] = r;
        }
        done  += got;
        D.pos += (uint64_t)got;
    }
    return done;
}

/* ------------------------------------------------------------------ */
/* resampler (only for sample rates the Vita can't output natively)   */
/* ------------------------------------------------------------------ */
#define RS_CAP 4096
static int16_t rs_buf[(RS_CAP + 4) * 2];
static int     rs_len = 0;
static double  rs_pos = 0.0;

static int rate_native(int r)
{
    static const int ok[] = { 8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000 };
    for (unsigned i = 0; i < sizeof(ok) / sizeof(ok[0]); i++)
        if (ok[i] == r) return 1;
    return 0;
}

static int produce_resampled(int16_t *out, int n)
{
    double step = (double)D.rate / 48000.0;
    for (int i = 0; i < n; i++) {
        int idx = (int)rs_pos;
        while (idx + 1 >= rs_len) {
            if (idx > 0) {
                memmove(rs_buf, rs_buf + idx * 2, (size_t)(rs_len - idx) * 4);
                rs_len -= idx;
                rs_pos -= idx;
                idx = 0;
            }
            int got = dec_read(rs_buf + rs_len * 2, RS_CAP - rs_len);
            if (got <= 0) return i;
            rs_len += got;
            idx = (int)rs_pos;
        }
        float fr = (float)(rs_pos - idx);
        for (int c = 0; c < 2; c++) {
            float a = rs_buf[idx * 2 + c], b = rs_buf[(idx + 1) * 2 + c];
            out[i * 2 + c] = (int16_t)(a + (b - a) * fr);
        }
        rs_pos += step;
    }
    return n;
}

/* ------------------------------------------------------------------ */
/* equalizer                                                          */
/* ------------------------------------------------------------------ */
typedef struct { float b0, b1, b2, a1, a2; } Coef;
typedef struct { float z1, z2; } BqState;

static volatile float g_gain[EQ_BANDS];
static volatile int   g_eq_dirty = 1, g_eq_on = 1;

static Coef    eq_co[EQ_BANDS];
static BqState eq_st[2][EQ_BANDS];
static int     eq_act[EQ_BANDS], eq_nact = 0;
static float   eq_pre = 1.0f, eq_pre_cur = 1.0f;
static int     eq_fs = 0;

void eq_set_gain(int b, float db)
{
    if (b < 0 || b >= EQ_BANDS) return;
    if (db > 12.f) db = 12.f;
    if (db < -12.f) db = -12.f;
    g_gain[b] = db;
    g_eq_dirty = 1;
}
float eq_get_gain(int b) { return (b >= 0 && b < EQ_BANDS) ? g_gain[b] : 0.f; }
void  eq_set_enabled(int on) { g_eq_on = on ? 1 : 0; }
int   eq_enabled(void) { return g_eq_on; }

static void eq_recalc(int fs)
{
    const float Q = 1.41f;
    float maxb = 0.f;
    g_eq_dirty = 0;
    eq_nact = 0;
    eq_fs = fs;

    for (int b = 0; b < EQ_BANDS; b++) {
        float db = g_gain[b];
        float f  = EQ_FREQS[b];
        if (db > maxb) maxb = db;
        if (fabsf(db) < 0.05f || f > 0.45f * (float)fs) {
            eq_st[0][b].z1 = eq_st[0][b].z2 = 0;
            eq_st[1][b].z1 = eq_st[1][b].z2 = 0;
            continue;
        }
        float A  = powf(10.0f, db / 40.0f);
        float w0 = 2.0f * 3.14159265f * f / (float)fs;
        float al = sinf(w0) / (2.0f * Q);
        float cw = cosf(w0);
        float a0 = 1.0f + al / A;
        eq_co[b].b0 = (1.0f + al * A) / a0;
        eq_co[b].b1 = (-2.0f * cw) / a0;
        eq_co[b].b2 = (1.0f - al * A) / a0;
        eq_co[b].a1 = (-2.0f * cw) / a0;
        eq_co[b].a2 = (1.0f - al / A) / a0;
        eq_act[eq_nact++] = b;
    }
    eq_pre = powf(10.0f, -maxb / 20.0f);   /* avoid clipping when boosting */
}

static inline float bq(BqState *s, const Coef *c, float x)
{
    float y = c->b0 * x + s->z1;
    s->z1 = c->b1 * x - c->a1 * y + s->z2;
    s->z2 = c->b2 * x - c->a2 * y;
    return y;
}

/* ------------------------------------------------------------------ */
/* audio thread                                                       */
/* ------------------------------------------------------------------ */
static float g_wave[512];
static volatile int g_wpos = 0;

static int audio_thread(SceSize args, void *argp)
{
    (void)args; (void)argp;
    static int16_t src[GRAIN * 2]  __attribute__((aligned(64)));
    static int16_t outb[GRAIN * 2] __attribute__((aligned(64)));
    int   port = -1, port_rate = 0;
    float fade = 0.0f;

    while (g_run) {
        if (!g_playing && fade < 0.001f) {
            sceKernelDelayThread(20000);
            continue;
        }

        int n = 0, ended = 0, have, out_rate = 48000;

        sceKernelLockMutex(g_mtx, 1, NULL);
        have = (D.fmt != FMT_NONE);
        if (have) {
            int native = rate_native(D.rate);
            out_rate = native ? D.rate : 48000;
            n = native ? dec_read(src, GRAIN) : produce_resampled(src, GRAIN);
            if (n < GRAIN) {
                ended = 1;
                memset(src + n * 2, 0, (size_t)(GRAIN - n) * 4);
            }
        }
        sceKernelUnlockMutex(g_mtx, 1);

        if (!have) { g_playing = 0; fade = 0; continue; }

        if (port < 0 || port_rate != out_rate) {
            if (port >= 0) sceAudioOutReleasePort(port);
            port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, GRAIN, out_rate,
                                       SCE_AUDIO_OUT_MODE_STEREO);
            port_rate = out_rate;
            eq_recalc(out_rate);
            if (port < 0) { sceKernelDelayThread(100000); continue; }
        }
        if (g_eq_dirty || eq_fs != out_rate) eq_recalc(out_rate);

        float vol  = g_volume; vol *= vol;           /* perceptual curve */
        int   eqon = g_eq_on;
        float tgt  = g_playing ? 1.0f : 0.0f;
        float pk   = 0.0f;

        for (int i = 0; i < GRAIN; i++) {
            fade += (tgt - fade) * 0.003f;
            eq_pre_cur += (eq_pre - eq_pre_cur) * 0.0005f;

            float l = src[i * 2]     * (1.0f / 32768.0f);
            float r = src[i * 2 + 1] * (1.0f / 32768.0f);

            if (eqon) {
                for (int k = 0; k < eq_nact; k++) {
                    int b = eq_act[k];
                    l = bq(&eq_st[0][b], &eq_co[b], l);
                    r = bq(&eq_st[1][b], &eq_co[b], r);
                }
                l *= eq_pre_cur;
                r *= eq_pre_cur;
            }
            float g = vol * fade;
            l *= g; r *= g;
            if (l > 1.f) l = 1.f; else if (l < -1.f) l = -1.f;
            if (r > 1.f) r = 1.f; else if (r < -1.f) r = -1.f;

            outb[i * 2]     = (int16_t)(l * 32767.0f);
            outb[i * 2 + 1] = (int16_t)(r * 32767.0f);

            if ((i & 15) == 0) {
                g_wave[g_wpos] = (l + r) * 0.5f;
                g_wpos = (g_wpos + 1) & 511;
            }
            float a = fabsf(l); if (a > pk) pk = a;
        }
        (void)pk;

        sceAudioOutOutput(port, outb);              /* blocks until buffer consumed */
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);

        if (ended && g_playing) {
            g_playing = 0;
            g_ended = 1;
        }
    }

    if (port >= 0) sceAudioOutReleasePort(port);
    return 0;
}

/* ------------------------------------------------------------------ */
/* public api                                                         */
/* ------------------------------------------------------------------ */
int player_init(void)
{
    g_mtx = sceKernelCreateMutex("vf_mtx", 0, 0, NULL);
    if (g_mtx < 0) return -1;
    g_run = 1;
    g_thread = sceKernelCreateThread("vf_audio", audio_thread, 0x10000100, 0x40000, 0, 0, NULL);
    if (g_thread < 0) return -1;
    sceKernelStartThread(g_thread, 0, NULL);
    return 0;
}

void player_shutdown(void)
{
    g_run = 0;
    if (g_thread >= 0) {
        sceKernelWaitThreadEnd(g_thread, NULL, NULL);
        sceKernelDeleteThread(g_thread);
    }
    dec_close();
    if (g_mtx >= 0) sceKernelDeleteMutex(g_mtx);
}

static Fmt fmt_from_path(const char *p)
{
    const char *e = strrchr(p, '.');
    if (!e) return FMT_NONE;
    if (!strcasecmp(e, ".mp3"))  return FMT_MP3;
    if (!strcasecmp(e, ".flac")) return FMT_FLAC;
    if (!strcasecmp(e, ".ogg"))  return FMT_OGG;
    return FMT_NONE;
}

int player_load_and_play(const char *path)
{
    Fmt fmt = fmt_from_path(path);
    if (fmt == FMT_NONE) return -1;

    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || (unsigned long)sz > MAX_FILE) { fclose(f); return -2; }

    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return -3; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return -1; }
    fclose(f);

    sceKernelLockMutex(g_mtx, 1, NULL);
    dec_close();
    int r = dec_open(fmt, buf, (size_t)sz);
    rs_len = 0; rs_pos = 0.0;
    sceKernelUnlockMutex(g_mtx, 1);

    if (r) return -4;
    g_ended = 0;
    g_playing = 1;
    return 0;
}

void player_toggle_pause(void)
{
    if (D.fmt == FMT_NONE) return;
    g_playing = !g_playing;
}
void player_set_playing(int on) { if (D.fmt != FMT_NONE) g_playing = on ? 1 : 0; }
int  player_is_playing(void)    { return g_playing; }
int  player_has_track(void)     { return D.fmt != FMT_NONE; }

int player_track_ended(void)
{
    if (g_ended) { g_ended = 0; return 1; }
    return 0;
}

void player_seek_sec(float sec)
{
    if (D.fmt == FMT_NONE) return;
    if (sec < 0) sec = 0;
    sceKernelLockMutex(g_mtx, 1, NULL);
    uint64_t fr = (uint64_t)((double)sec * D.rate);
    if (D.total && fr >= D.total) fr = D.total - 1;
    switch (D.fmt) {
    case FMT_MP3:  mp3dec_ex_seek(&D.mp3, fr * (uint64_t)D.ch); break;
    case FMT_FLAC: drflac_seek_to_pcm_frame(D.flac, fr); break;
    case FMT_OGG:  stb_vorbis_seek(D.ogg, (unsigned int)fr); break;
    default: break;
    }
    D.pos = fr;
    rs_len = 0; rs_pos = 0.0;
    sceKernelUnlockMutex(g_mtx, 1);
    g_ended = 0;
}

void player_seek_rel(float d) { player_seek_sec(player_position_sec() + d); }

float player_position_sec(void)
{
    return D.rate ? (float)((double)D.pos / (double)D.rate) : 0.f;
}
float player_duration_sec(void)
{
    return D.rate ? (float)((double)D.total / (double)D.rate) : 0.f;
}

void  player_set_volume(float v) { if (v < 0) v = 0; if (v > 1) v = 1; g_volume = v; }
float player_get_volume(void)    { return g_volume; }

void player_get_wave(float *out)
{
    int p = g_wpos;
    for (int i = 0; i < 512; i++) out[i] = g_wave[(p + i) & 511];
}
