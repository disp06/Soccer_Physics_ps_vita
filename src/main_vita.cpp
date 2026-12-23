#include "internal.h"
#include <psp2/system_param.h>
// PS Vita platform layer: vita2d rendering, SceCtrl/SceTouch input, SceAudio output.
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/audioout.h>
#include <psp2/power.h>
#include <psp2/apputil.h>
#include <psp2/rtc.h>
#include <vita2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <vector>
#include "platform.h"
#include "game.h"

int _newlib_heap_size_user = 96 * 1024 * 1024;

static const char *DATA_DIRS[] = { "app0:soccerphydata/" };
static const char *g_dir = DATA_DIRS[0];
static std::vector<vita2d_texture *> g_tex;
static FILE *g_log = nullptr;

const char *plat_data_dir() { return g_dir; }

void plat_log(const char *fmt, ...) {
    if (!g_log) g_log = fopen("ux0:data/SOCP00001.log", "w");
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

char *plat_read_file(const char *name, long *size) {
    char path[256]; snprintf(path, sizeof path, "%s%s", g_dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return nullptr;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *d = (char *)malloc(n + 1);
    fread(d, 1, n, f); fclose(f); d[n] = 0;
    if (size) *size = n;
    return d;
}

int plat_create_texture(int w, int h, const uint8_t *rgba) {
    vita2d_texture *t = vita2d_create_empty_texture(w, h);
    uint8_t *dst = (uint8_t *)vita2d_texture_get_datap(t);
    unsigned stride = vita2d_texture_get_stride(t);
    // vita2d default format is ABGR8888 = bytes R,G,B,A in memory
    for (int y = 0; y < h; y++) memcpy(dst + y * stride, rgba + y * w * 4, w * 4);
    vita2d_texture_set_filters(t, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
    g_tex.push_back(t);
    return (int)g_tex.size() - 1;
}

static unsigned col(float r, float g, float b, float a) {
    auto c = [](float v) { int i = (int)(v * 255.0f + 0.5f); return (unsigned)(i < 0 ? 0 : i > 255 ? 255 : i); };
    return RGBA8(c(r), c(g), c(b), c(a));
}

void plat_begin_frame(float r, float g, float b) {
    vita2d_start_drawing();
    vita2d_set_clear_color(col(r, g, b, 1));
    vita2d_clear_screen();
}

void plat_draw_quad(int tex, const PVtx *v, float r, float g, float b, float a) {
    if (tex < 0 || a <= 0.003f) return;
    vita2d_texture *t = g_tex[tex];
    vita2d_texture_vertex *vt = (vita2d_texture_vertex *)vita2d_pool_memalign(6 * sizeof(vita2d_texture_vertex), sizeof(vita2d_texture_vertex));
    if (!vt) return;
    static const int idx[6] = { 0, 1, 3, 0, 3, 2 };
    for (int i = 0; i < 6; i++) {
        const PVtx &p = v[idx[i]];
        // textures are uploaded bottom row first (Unity UV space), so v maps directly
        vt[i].x = p.x; vt[i].y = p.y; vt[i].z = 0.5f; vt[i].u = p.u; vt[i].v = p.v;
    }
    vita2d_draw_array_textured(t, SCE_GXM_PRIMITIVE_TRIANGLES, vt, 6, col(r, g, b, a));
}

static vita2d_color_vertex *snowBatch=nullptr;
static int vertexCount;
void beginSnowBatch(){
    vertexCount=0;
    snowBatch=(vita2d_color_vertex*)vita2d_pool_memalign(6*352*sizeof(vita2d_color_vertex),4);
}
void endSnowBatch(){
    if(snowBatch && vertexCount)vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES,snowBatch,vertexCount);
    snowBatch=nullptr;
}
void plat_draw_rect(float x, float y, float w, float h, float r, float g, float b, float a) {
    unsigned c=col(r,g,b,a);
    if(snowBatch && vertexCount<352*6){
        vita2d_color_vertex v[]={{x,y,.5f,c},{x+w,y,.5f,c},{x,y+h,.5f,c},{x+w,y+h,.5f,c}};
        for(int i:{0,1,2,2,1,3})snowBatch[vertexCount++]=v[i];
    }else vita2d_draw_rectangle(x,y,w,h,c);
}

void plat_end_frame() {
    vita2d_end_drawing();
    vita2d_swap_buffers();
}

uint32_t plat_buttons() {
    SceCtrlData pad; memset(&pad, 0, sizeof pad);
    sceCtrlPeekBufferPositive(0, &pad, 1);
    uint32_t b = 0;
    if (pad.buttons & SCE_CTRL_UP) b |= BTN_UP;
    if (pad.buttons & SCE_CTRL_DOWN) b |= BTN_DOWN;
    if (pad.buttons & SCE_CTRL_LEFT) b |= BTN_LEFT;
    if (pad.buttons & SCE_CTRL_RIGHT) b |= BTN_RIGHT;
    if (pad.buttons & SCE_CTRL_TRIANGLE) b |= BTN_TRIANGLE;
    if (pad.buttons & SCE_CTRL_CROSS) b |= season.circle?BTN_CIRCLE:BTN_CROSS;
    if (pad.buttons & SCE_CTRL_CIRCLE) b |= season.circle?BTN_CROSS:BTN_CIRCLE;
    if (pad.buttons & SCE_CTRL_SQUARE) b |= BTN_SQUARE;
    if (pad.buttons & SCE_CTRL_START) b |= BTN_START;
    if (pad.buttons & SCE_CTRL_SELECT) b |= BTN_SELECT;
    if (pad.buttons & SCE_CTRL_LTRIGGER) b |= BTN_L;
    if (pad.buttons & SCE_CTRL_RTRIGGER) b |= BTN_R;
    return b;
}

void plat_touch(PTouch *t) {
    SceTouchData td; memset(&td, 0, sizeof td);
    sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1);
    t->count = td.reportNum > 4 ? 4 : td.reportNum;
    for (int i = 0; i < t->count; i++) { t->x[i] = td.report[i].x / 2.0f; t->y[i] = td.report[i].y / 2.0f; }
}

double plat_time() {
    return sceKernelGetProcessTimeWide() / 1000000.0;
}

static volatile int g_audioRun = 1;
static int audio_thread(SceSize, void *) {
    const int GRAIN = 512;
    int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, GRAIN, 48000, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) return 0;
    int vol[2] = { SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB };
    sceAudioOutSetVolume(port, (SceAudioOutChannelFlag)(SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH), vol);
    static int16_t buf[2][GRAIN * 2];
    int cur = 0;
    while (g_audioRun) {
        audio_mix(buf[cur], GRAIN);
        sceAudioOutOutput(port, buf[cur]);
        cur ^= 1;
    }
    sceAudioOutReleasePort(port);
    return 0;
}

int main() {
    SceAppUtilInitParam init{}; SceAppUtilBootParam boot{};
    sceAppUtilInit(&init,&boot);
    int enter=SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON,&enter);
    season.circle=enter==SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE;
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

    for (const char *d : DATA_DIRS) {
        char p[256]; snprintf(p, sizeof p, "%sscene.txt", d);
        FILE *f = fopen(p, "rb"); if (f) { fclose(f); g_dir = d; break; }
    }

    vita2d_init_advanced(4 * 1024 * 1024);
    vita2d_set_vblank_wait(1);

    SceRtcTick tick; sceRtcGetCurrentTick(&tick);
    game_seed((uint32_t)tick.tick ^ 0x9E3779B9u);

    if (!game_init()) {
        // show a red screen if the data folder is missing
        for (int i = 0; i < 600; i++) {
            vita2d_start_drawing(); vita2d_set_clear_color(RGBA8(150, 30, 30, 255)); vita2d_clear_screen();
            vita2d_end_drawing(); vita2d_swap_buffers();
        }
        vita2d_fini(); sceKernelExitProcess(0); return 0;
    }

    SceUID th = sceKernelCreateThread("audio", audio_thread, 0x10000100, 0x10000, 0, 0, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);

    double last = plat_time();
    sceRtcGetCurrentTick(&tick);
    while (1) {
        double now = plat_time();
        float dt = (float)(now - last); last = now;
        SceRtcTick wall{};
        if(sceRtcGetCurrentTick(&wall)>=0){
            if(wall.tick-tick.tick>300000)dt=1;
            tick=wall;
        }
        PTouch t; plat_touch(&t);
        game_frame(dt, plat_buttons(), t);
        game_render();
    }
    g_audioRun = 0;
    vita2d_fini();
    sceKernelExitProcess(0);
    return 0;
}
