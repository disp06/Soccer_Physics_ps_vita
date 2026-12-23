// Desktop test harness: runs the game headless with a software rasterizer and
// scripted input, dumping PNG frames + debug state so the port can be verified
// without a Vita.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <vector>
#include <algorithm>
#include <string>
#include "platform.h"
#include "game.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

static std::string g_dir = "soccerphydata/";
struct Tex { int w, h; std::vector<uint8_t> px; };
static std::vector<Tex> g_tex;
static std::vector<float> fb(SCREEN_W * SCREEN_H * 3);
static double g_t = 0;
static uint32_t desktopButtons = 0;
static std::string g_frameName;
static PTouch g_touch = {};

const char *plat_data_dir() { return g_dir.c_str(); }
void plat_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); }
char *plat_read_file(const char *name, long *size) {
    std::string p = g_dir + name; FILE *f = fopen(p.c_str(), "rb"); if (!f) return nullptr;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *d = (char *)malloc(n + 1); fread(d, 1, n, f); fclose(f); d[n] = 0; if (size) *size = n; return d;
}
int plat_create_texture(int w, int h, const uint8_t *rgba) { Tex t{ w, h, std::vector<uint8_t>(rgba, rgba + w * h * 4) }; g_tex.push_back(t); return (int)g_tex.size() - 1; }
void plat_begin_frame(float r, float g, float b) { for (int i = 0; i < SCREEN_W * SCREEN_H; i++) { fb[i * 3] = r; fb[i * 3 + 1] = g; fb[i * 3 + 2] = b; } }

static void tri(const Tex *t, const PVtx &a, const PVtx &b, const PVtx &c, float cr, float cg, float cb, float ca) {
    float minx = floorf(fminf(a.x, fminf(b.x, c.x))), maxx = ceilf(fmaxf(a.x, fmaxf(b.x, c.x)));
    float miny = floorf(fminf(a.y, fminf(b.y, c.y))), maxy = ceilf(fmaxf(a.y, fmaxf(b.y, c.y)));
    if (minx < 0) minx = 0; if (miny < 0) miny = 0; if (maxx > SCREEN_W) maxx = SCREEN_W; if (maxy > SCREEN_H) maxy = SCREEN_H;
    float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (fabsf(area) < 1e-6f) return;
    for (int y = (int)miny; y < (int)maxy; y++) for (int x = (int)minx; x < (int)maxx; x++) {
        float px = x + 0.5f, py = y + 0.5f;
        float w0 = ((b.x - px) * (c.y - py) - (c.x - px) * (b.y - py)) / area;
        float w1 = ((c.x - px) * (a.y - py) - (a.x - px) * (c.y - py)) / area;
        float w2 = 1 - w0 - w1;
        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
        float r = cr, g = cg, bl = cb, al = ca;
        if (t) {
            float u = w0 * a.u + w1 * b.u + w2 * c.u, v = w0 * a.v + w1 * b.v + w2 * c.v;
            int tx = (int)(u * t->w), ty = (int)(v * t->h);
            if (tx < 0) tx = 0; if (ty < 0) ty = 0; if (tx >= t->w) tx = t->w - 1; if (ty >= t->h) ty = t->h - 1;
            const uint8_t *p = &t->px[(ty * t->w + tx) * 4];
            r *= p[0] / 255.f; g *= p[1] / 255.f; bl *= p[2] / 255.f; al *= p[3] / 255.f;
        }
        float *d = &fb[(y * SCREEN_W + x) * 3];
        d[0] = d[0] * (1 - al) + r * al; d[1] = d[1] * (1 - al) + g * al; d[2] = d[2] * (1 - al) + bl * al;
    }
}
void plat_draw_quad(int tex, const PVtx *v, float r, float g, float b, float a) {
    if (getenv("DBGQ") && !g_frameName.empty() && fminf(fminf(v[0].x,v[1].x),fminf(v[2].x,v[3].x))<=420 && fmaxf(fmaxf(v[0].x,v[1].x),fmaxf(v[2].x,v[3].x))>=420 && fminf(fminf(v[0].y,v[1].y),fminf(v[2].y,v[3].y))<=200 && fmaxf(fmaxf(v[0].y,v[1].y),fmaxf(v[2].y,v[3].y))>=200) { static int n=0; if (n++<60) fprintf(stderr,"q tex%d c=%.2f %.2f %.2f %.2f v0=(%.1f,%.1f,%.3f,%.3f) v3=(%.1f,%.1f,%.3f,%.3f)\n",tex,r,g,b,a,v[0].x,v[0].y,v[0].u,v[0].v,v[3].x,v[3].y,v[3].u,v[3].v); }
    const Tex *t = tex >= 0 ? &g_tex[tex] : nullptr;
    tri(t, v[0], v[1], v[3], r, g, b, a); tri(t, v[0], v[3], v[2], r, g, b, a);
}
void plat_draw_rect(float x, float y, float w, float h, float r, float g, float b, float a) {
    PVtx v[4] = { { x, y, 0, 0 }, { x + w, y, 0, 0 }, { x, y + h, 0, 0 }, { x + w, y + h, 0, 0 } };
    tri(nullptr, v[0], v[1], v[3], r, g, b, a); tri(nullptr, v[0], v[3], v[2], r, g, b, a);
}
void plat_end_frame() {
    if (g_frameName.empty()) return;
    std::vector<uint8_t> out(SCREEN_W * SCREEN_H * 3);
    for (size_t i = 0; i < out.size(); i++) { float v = fb[i]; out[i] = (uint8_t)(v < 0 ? 0 : v > 1 ? 255 : v * 255); }
    stbi_write_png(g_frameName.c_str(), SCREEN_W, SCREEN_H, 3, out.data(), SCREEN_W * 3);
    g_frameName.clear();
}
uint32_t plat_buttons() { return desktopButtons; }
void plat_touch(PTouch *t) { *t = g_touch; }
double plat_time() { return g_t; }

// script: lines "time buttons" (buttons as names joined by +), "shot time file"
#include "../tests/league.h"
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s datadir script [seed]\n", argv[0]); return 1; }
    g_dir = argv[1]; if (g_dir.back() != '/') g_dir += '/';
    game_seed(argc > 3 ? atoi(argv[3]) : 1234);
    if (!game_init()) return 2;
    if(!strcmp(argv[2],"--league"))return league(argc>3?atoi(argv[3]):10);
    if (getenv("DBGT")) { extern void game_debug_text(); g_frameName = "test/t.png"; game_debug_text(); return 0; }
    struct Ev { double t; int kind; uint32_t btn; std::string file; };
    std::vector<Ev> ev;
    FILE *f = fopen(argv[2], "r"); char line[256];
    double end = 10;
    while (f && fgets(line, sizeof line, f)) {
        char a[64], b[128]; double t;
        if (sscanf(line, "shot %lf %127s", &t, b) == 2) ev.push_back({ t, 1, 0, b });
        else if (sscanf(line, "end %lf", &t) == 1) end = t;
        else if (sscanf(line, "log %lf", &t) == 1) ev.push_back({ t, 2, 0, "" });
        else if (sscanf(line, "%lf %63s", &t, a) == 2) {
            uint32_t m = 0; std::string s = a;
            struct { const char *n; uint32_t b; } map[] = { { "up", BTN_UP }, { "down", BTN_DOWN }, { "left", BTN_LEFT }, { "right", BTN_RIGHT }, { "tri", BTN_TRIANGLE },
                { "cross", BTN_CROSS }, { "circle", BTN_CIRCLE }, { "square", BTN_SQUARE }, { "start", BTN_START }, { "select", BTN_SELECT } };
            for (auto &mm : map) if (s.find(mm.n) != std::string::npos) m |= mm.b;
            ev.push_back({ t, 0, m, "" });
        }
    }
    if (f) fclose(f);
    std::stable_sort(ev.begin(), ev.end(), [](const Ev &a, const Ev &b) { return a.t < b.t; });
    // render a frame only when a screenshot is due; physics stepping each 1/60
    const float dt = 1.0f / 60;
    size_t ei = 0; char dbg[512];
    for (int frame = 0; g_t < end; frame++) {
        bool shot = false;
        while (ei < ev.size() && ev[ei].t <= g_t) {
            if (ev[ei].kind == 0) desktopButtons = ev[ei].btn;
            else if (ev[ei].kind == 1) { g_frameName = ev[ei].file; shot = true; }
            else { game_debug(dbg, sizeof dbg); printf("t=%.2f %s\n", g_t, dbg); }
            ei++;
        }
        game_frame(dt, desktopButtons, g_touch);
        if (getenv("AUDIO_WAV")) { static FILE *wf = fopen(getenv("AUDIO_WAV"), "wb"); int16_t buf[800 * 2]; audio_mix(buf, 800); fwrite(buf, 2, 1600, wf); fflush(wf); }
        if (shot) game_render();
        g_t += dt;
    }
    return 0;
}
