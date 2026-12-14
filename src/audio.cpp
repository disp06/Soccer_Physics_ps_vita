// Small software mixer emulating Unity AudioSources (one clip per source,
// per-source volume and pitch, Play() restarts the source).
#include "audio.h"
#include "platform.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <atomic>

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

struct Clip {
    int16_t *pcm = nullptr; int frames = 0; int rate = 44100; int ch = 1;
    // streamed (ogg) clips
    stb_vorbis *vb = nullptr; uint8_t *ogg = nullptr;
    int16_t sbuf[4097 * 2]; int sframes = 0; double spos = 0; bool seof = false; volatile bool restart = false;
};
struct Source {
    Clip *clip = nullptr;
    std::atomic<int> playing{0};
    double pos = 0;          // in clip frames
    float vol = 1, pitch = 1;
    bool loop = false;
    double delay = 0;        // seconds before start
};

static Clip g_clips[64];
static int g_nclips = 0;
static Source g_src[32];
static float g_master_music = 1, g_master_sfx = 1;
static int g_music_src = -1;

static int16_t rd16(const uint8_t *p) { return (int16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

int audio_load(const char *name) {
    long sz = 0;
    char *data = plat_read_file(name, &sz);
    if (!data) { plat_log("audio: missing %s", name); return -1; }
    Clip &c = g_clips[g_nclips];
    const uint8_t *d = (const uint8_t *)data;
    if (sz > 12 && !memcmp(d, "RIFF", 4)) {
        long p = 12; int bits = 16;
        while (p + 8 <= sz) {
            uint32_t len = rd32(d + p + 4);
            if (!memcmp(d + p, "fmt ", 4)) { c.ch = d[p + 10] | (d[p + 11] << 8); c.rate = rd32(d + p + 12); bits = d[p + 22]; }
            else if (!memcmp(d + p, "data", 4)) {
                if (len > (uint32_t)(sz - p - 8)) len = sz - p - 8;
                int bps = bits / 8;
                c.frames = len / (bps * c.ch);
                c.pcm = (int16_t *)malloc(c.frames * c.ch * 2);
                for (int i = 0; i < c.frames * c.ch; i++) {
                    if (bits == 16) c.pcm[i] = rd16(d + p + 8 + i * 2);
                    else c.pcm[i] = (int16_t)((d[p + 8 + i] - 128) << 8);
                }
                break;
            }
            p += 8 + len + (len & 1);
        }
    } else {
        int err = 0;
        c.vb = stb_vorbis_open_memory(d, (int)sz, &err, nullptr);
        if (c.vb) {
            stb_vorbis_info inf = stb_vorbis_get_info(c.vb);
            c.ch = inf.channels; c.rate = inf.sample_rate; c.ogg = (uint8_t *)data;
            return g_nclips++;     // keep compressed data alive
        }
    }
    free(data);
    if (!c.pcm) return -1;
    return g_nclips++;
}

void audio_assign(int src, int clip, bool loop) {
    if (src < 0 || src >= 32) return;
    g_src[src].clip = clip >= 0 ? &g_clips[clip] : nullptr;
    g_src[src].loop = loop;
}
void audio_set_music_source(int src) { g_music_src = src; }
void audio_set_master(float music, float sfx) { g_master_music = music; g_master_sfx = sfx; }

void audio_play(int src, float vol, float pitch, double delay) {
    Source &s = g_src[src];
    if (!s.clip) return;
    s.playing = 0;
    s.pos = 0; s.vol = vol; s.pitch = pitch; s.delay = delay;
    if (s.clip->vb) { s.clip->sframes = 0; s.clip->spos = 0; s.clip->seof = false; s.clip->restart = true; }
    s.playing = 1;
}
void audio_set_volume(int src, float vol) { g_src[src].vol = vol; }
float audio_get_volume(int src) { return g_src[src].vol; }
void audio_stop(int src) { g_src[src].playing = 0; }
bool audio_is_playing(int src) { return g_src[src].playing != 0; }

static bool refill(Source &s, Clip &c) {
    // keep the last frame for interpolation, decode more after it
    int keep = c.sframes > 0 ? 1 : 0;
    if (keep) { for (int k = 0; k < c.ch && k < 2; k++) c.sbuf[k] = c.sbuf[(c.sframes - 1) * c.ch + k]; }
    int n = 0;
    for (int tries = 0; tries < 2 && n == 0; tries++) {
        n = stb_vorbis_get_samples_short_interleaved(c.vb, c.ch, c.sbuf + keep * c.ch, (4096 - keep) * c.ch);
        if (n == 0) { if (s.loop) stb_vorbis_seek_start(c.vb); else return false; }
    }
    if (n == 0) return false;
    c.spos -= (c.sframes - keep);
    if (c.spos < 0) c.spos = 0;
    c.sframes = keep + n;
    return true;
}
static void mixStream(Source &s, Clip &c, float *acc, int frames, int si) {
    if (c.restart) { stb_vorbis_seek_start(c.vb); c.restart = false; c.sframes = 0; c.spos = 0; }
    float gain = s.vol * (si == g_music_src ? g_master_music : g_master_sfx);
    double step = (double)c.rate / 48000.0 * s.pitch;
    for (int i = 0; i < frames; i++) {
        if (s.delay > 0) { s.delay -= 1.0 / 48000.0; continue; }
        while ((int)c.spos + 1 >= c.sframes) { if (!refill(s, c)) { s.playing = 0; return; } }
        int i0 = (int)c.spos; float fr = (float)(c.spos - i0);
        float l, r;
        if (c.ch == 1) l = r = c.sbuf[i0] * (1 - fr) + c.sbuf[i0 + 1] * fr;
        else { l = c.sbuf[i0 * 2] * (1 - fr) + c.sbuf[i0 * 2 + 2] * fr; r = c.sbuf[i0 * 2 + 1] * (1 - fr) + c.sbuf[i0 * 2 + 3] * fr; }
        acc[i * 2] += l * gain; acc[i * 2 + 1] += r * gain;
        c.spos += step;
    }
}

void audio_mix(int16_t *out, int frames) {
    static float acc[4096 * 2];
    if (frames > 4096) frames = 4096;
    memset(acc, 0, sizeof(float) * frames * 2);
    for (int si = 0; si < 32; si++) {
        Source &s = g_src[si];
        if (!s.playing || !s.clip) continue;
        Clip &c = *s.clip;
        if (c.vb) { mixStream(s, c, acc, frames, si); continue; }
        float gain = s.vol * (si == g_music_src ? g_master_music : g_master_sfx);
        double step = (double)c.rate / 48000.0 * s.pitch;
        for (int i = 0; i < frames; i++) {
            if (s.delay > 0) { s.delay -= 1.0 / 48000.0; continue; }
            int i0 = (int)s.pos;
            if (i0 >= c.frames - 1) {
                if (s.loop) { s.pos = 0; i0 = 0; }
                else { s.playing = 0; break; }
            }
            float fr = (float)(s.pos - i0);
            float l, r;
            if (c.ch == 1) {
                l = r = (c.pcm[i0] * (1 - fr) + c.pcm[i0 + 1] * fr);
            } else {
                l = c.pcm[i0 * 2] * (1 - fr) + c.pcm[i0 * 2 + 2] * fr;
                r = c.pcm[i0 * 2 + 1] * (1 - fr) + c.pcm[i0 * 2 + 3] * fr;
            }
            acc[i * 2] += l * gain; acc[i * 2 + 1] += r * gain;
            s.pos += step;
        }
    }
    for (int i = 0; i < frames * 2; i++) {
        float v = acc[i] * 0.8f;
        if (v > 32767) v = 32767; if (v < -32768) v = -32768;
        out[i] = (int16_t)v;
    }
}
