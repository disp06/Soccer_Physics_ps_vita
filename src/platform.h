// Platform abstraction: the game core only talks to these functions.
#pragma once
#include <stdint.h>

#define SCREEN_W 960
#define SCREEN_H 544

struct PVtx { float x, y, u, v; };

// buttons
enum {
    BTN_UP = 1 << 0, BTN_DOWN = 1 << 1, BTN_LEFT = 1 << 2, BTN_RIGHT = 1 << 3,
    BTN_TRIANGLE = 1 << 4, BTN_CROSS = 1 << 5, BTN_CIRCLE = 1 << 6, BTN_SQUARE = 1 << 7,
    BTN_START = 1 << 8, BTN_SELECT = 1 << 9, BTN_L = 1 << 10, BTN_R = 1 << 11,
};

struct PTouch { int count; float x[4], y[4]; };

// file / data
const char *plat_data_dir();                       // e.g. "app0:soccerphydata/"
char *plat_read_file(const char *name, long *size); // malloc'd, NUL terminated; path relative to data dir

// graphics: textures are RGBA8, uploaded once
int  plat_create_texture(int w, int h, const uint8_t *rgba);
void plat_begin_frame(float r, float g, float b);
// 4 vertices in tk2d order: 0=(-,-) 1=(+,-) 2=(-,+) 3=(+,+); drawn as triangles (0,1,3) (0,3,2)
void plat_draw_quad(int tex, const PVtx *v, float r, float g, float b, float a);
void plat_draw_rect(float x, float y, float w, float h, float r, float g, float b, float a);
void plat_end_frame();

// input
uint32_t plat_buttons();
void plat_touch(PTouch *t);

// audio: platform calls this from its audio thread to fill 48 kHz stereo s16
void audio_mix(int16_t *out, int frames);

double plat_time();   // seconds, monotonic
void plat_log(const char *fmt, ...);
