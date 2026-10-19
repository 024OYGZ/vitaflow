#pragma once
#include <stdint.h>

#define EQ_BANDS 10

extern const float EQ_FREQS[EQ_BANDS];

int   player_init(void);
void  player_shutdown(void);

/* 0 = ok, <0 = error (-1 open, -2 too big, -3 no memory, -4 decode init) */
int   player_load_and_play(const char *path);

void  player_toggle_pause(void);
void  player_set_playing(int on);
int   player_is_playing(void);
int   player_has_track(void);
int   player_track_ended(void);          /* returns 1 once when track finishes */

void  player_seek_sec(float sec);
void  player_seek_rel(float delta_sec);
float player_position_sec(void);
float player_duration_sec(void);

void  player_set_volume(float v);        /* 0..1 */
float player_get_volume(void);

void  player_get_wave(float *out512);    /* last 512 mono samples, for visualizer */

/* equalizer */
void  eq_set_gain(int band, float db);   /* -12..+12 */
float eq_get_gain(int band);
void  eq_set_enabled(int on);
int   eq_enabled(void);
