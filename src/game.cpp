// Soccer Physics - native port of the Unity 4.5 game logic.
// Scene data (exported from SceneMain) is loaded from the data folder and
// rebuilt with Box2D; the C# MonoBehaviours are re-implemented below.
#include "platform.h"
#include "audio.h"
#include "game.h"
#include "box2d/box2d.h"
#include <vector>
#include <string>
#include <map>
#include <set>
#include <functional>
#include <algorithm>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "stb_image.h"

static const float DEG = 3.14159265358979f / 180.0f;

// ---------------------------------------------------------------- random
static uint32_t g_rng = 0x12345678;
static float rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return (g_rng & 0xFFFFFF) / 16777216.0f; }
static float rndRange(float a, float b) { return a + (b - a) * rnd(); }
static int rndInt(int a, int b) { int r = a + (int)(rnd() * (b - a)); return r >= b ? b - 1 : r; } // [a,b)
void game_seed(uint32_t s) { g_rng = s ? s : 1; }

static float GP(int i, float d) { static float v[8]; static bool init = false; if (!init) { init = true; for (int k = 0; k < 8; k++) { char n[8]; snprintf(n, 8, "GP%d", k); const char *e = getenv(n); v[k] = e ? atof(e) : -999; } } return v[i] == -999 ? d : v[i]; }
// ---------------------------------------------------------------- prefs
static std::map<std::string, int> g_prefs;
static int P(const char *k) { auto it = g_prefs.find(k); return it == g_prefs.end() ? 0 : it->second; }
static void PS(const char *k, int v) { g_prefs[k] = v; }

// ---------------------------------------------------------------- math
struct M2 { float a, b, c, d, x, y; };
static M2 mmul(const M2 &p, const M2 &q) {
    return { p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b, p.a * q.c + p.c * q.d, p.b * q.c + p.d * q.d,
             p.a * q.x + p.c * q.y + p.x, p.b * q.x + p.d * q.y + p.y };
}
static M2 trs(float x, float y, float deg, float sx, float sy) {
    float c = cosf(deg * DEG), s = sinf(deg * DEG);
    return { c * sx, s * sx, -s * sy, c * sy, x, y };
}
static void mapp(const M2 &m, float x, float y, float &ox, float &oy) { ox = m.a * x + m.c * y + m.x; oy = m.b * x + m.d * y + m.y; }
static float lerpf(float a, float b, float t) { if (t > 1) t = 1; if (t < 0) t = 0; return a + (b - a) * t; }

// ---------------------------------------------------------------- data
struct SpriteDef { std::string name; float pos[8]; float uv[8]; };
struct FontChar { bool valid = false; float p0x, p0y, p1x, p1y, u0, v0, u1, v1, adv; int flipped; };
static std::vector<SpriteDef> g_sprites;
static std::map<std::string, int> g_spriteByName;
static FontChar g_font[256];
static float g_fontLineHeight = 0.14f;
static uint32_t g_layerMatrix[32];
static int g_texAtlas = -1, g_texFont = -1;

struct SpriteC { int id; float r, g, b, a, sx, sy; int order; };
struct TextC { int anchor; float sx, sy, r, g, b, a; int inl; float lineSpacing, spacing; int order; std::string text; };
struct ColDef { char type; bool trigger; std::string mat; float fric, bounce; std::vector<float> d; };
struct HingeDef { int conn; float ax, ay, cax, cay; bool useMotor; float speed, maxF; bool useLimits; float lo, hi; bool cc; };
struct RBDef { bool has = false; float mass, ldrag, adrag, grav; bool fixedAngle, kinematic; int cd; };

struct Node {
    int parent = -1; std::vector<int> children;
    std::string name, tag; int layer = 0; bool active = true;
    float px = 0, py = 0, pz = 0, rz = 0, sx = 1, sy = 1;
    bool hasSprite = false; SpriteC spr;
    bool hasText = false; TextC txt;
    std::vector<std::string> scripts; std::string anim;
    std::vector<ColDef> cols; std::vector<HingeDef> hinges; RBDef rb;
    float ortho = 0;
    // runtime
    M2 m; float wrot = 0, lsx = 1, lsy = 1; float wx = 0, wy = 0, wz = 0;
    b2Body *body = nullptr; bool built = false; std::vector<b2Fixture *> fixtures;
    float m0 = 1, c0x = 0, c0y = 0, icom0 = 0;  // shape-derived mass properties
    bool hasScript(const char *s) const { for (auto &x : scripts) if (x == s) return true; return false; }
    // animation helpers (UI)
    float animScale = 1, animAlpha = 1, animDY = 0; double animT = -1;
};

static std::vector<Node> g_template;
static std::vector<Node> N;     // live scene
static int g_sceneGen = 0;

static int find(const char *name, int from = -1) {
    if (from < 0) { for (size_t i = 0; i < N.size(); i++) if (N[i].name == name) return (int)i; return -1; }
    for (int c : N[from].children) if (N[c].name == name) return c;
    return -1;
}
static int findPath(const char *path) { // "A/B/C"
    char buf[256]; strncpy(buf, path, 255); buf[255] = 0;
    char *tok = strtok(buf, "/"); int cur = -1;
    while (tok) {
        if (cur < 0) { cur = -1; for (size_t i = 0; i < N.size(); i++) if (N[i].parent == -1 && N[i].name == tok) { cur = (int)i; break; } }
        else cur = find(tok, cur);
        if (cur < 0) return -1;
        tok = strtok(nullptr, "/");
    }
    return cur;
}
static bool activeInHier(int i) { while (i >= 0) { if (!N[i].active) return false; i = N[i].parent; } return true; }

// ---------------------------------------------------------------- loading
static std::vector<std::string> split(const std::string &s) {
    std::vector<std::string> out; size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && s[i] == ' ') i++;
        size_t j = i; while (j < s.size() && s[j] != ' ') j++;
        if (j > i) out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}
static std::vector<std::string> lines(const char *txt) {
    std::vector<std::string> out; const char *p = txt;
    while (*p) { const char *e = strchr(p, '\n'); if (!e) e = p + strlen(p); std::string l(p, e - p); if (!l.empty() && l.back() == '\r') l.pop_back(); out.push_back(l); p = *e ? e + 1 : e; }
    return out;
}
static float F(const std::string &s) { return (float)atof(s.c_str()); }

static int loadTexture(const char *name) {
    long sz; char *d = plat_read_file(name, &sz);
    if (!d) { plat_log("missing %s", name); return -1; }
    int w, h, c; uint8_t *px = stbi_load_from_memory((uint8_t *)d, (int)sz, &w, &h, &c, 4);
    free(d);
    // stbi gives top row first; Unity UVs have v=0 at bottom. Flip rows.
    std::vector<uint8_t> fl(w * h * 4);
    for (int y = 0; y < h; y++) memcpy(&fl[y * w * 4], px + (h - 1 - y) * w * 4, w * 4);
    stbi_image_free(px);
    return plat_create_texture(w, h, fl.data());
}

static bool loadData() {
    long sz;
    char *t = plat_read_file("sprites.txt", &sz); if (!t) return false;
    for (auto &l : lines(t)) {
        auto v = split(l); if (v.size() < 18) continue;
        SpriteDef s; s.name = v[1];
        for (int k = 0; k < 8; k++) { s.pos[k] = F(v[2 + k]); s.uv[k] = F(v[10 + k]); }
        g_spriteByName[s.name] = (int)g_sprites.size(); g_sprites.push_back(s);
    }
    free(t);
    t = plat_read_file("font.txt", &sz); if (!t) return false;
    { auto L = lines(t); g_fontLineHeight = F(L[0]);
      for (size_t i = 1; i < L.size(); i++) { auto v = split(L[i]); if (v.size() < 11) continue; int c = atoi(v[0].c_str()); if (c < 0 || c > 255) continue;
        FontChar &f = g_font[c]; f.valid = true; f.p0x = F(v[1]); f.p0y = F(v[2]); f.p1x = F(v[3]); f.p1y = F(v[4]); f.u0 = F(v[5]); f.v0 = F(v[6]); f.u1 = F(v[7]); f.v1 = F(v[8]); f.adv = F(v[9]); f.flipped = atoi(v[10].c_str()); } }
    free(t);
    t = plat_read_file("layers.txt", &sz); if (!t) return false;
    { auto v = split(lines(t)[0]); for (int i = 0; i < 32 && i < (int)v.size(); i++) g_layerMatrix[i] = (uint32_t)strtoul(v[i].c_str(), 0, 10); }
    free(t);
    t = plat_read_file("scene.txt", &sz); if (!t) return false;
    for (auto &l : lines(t)) {
        if (l.size() < 2) continue;
        char k = l[0];
        if (k == 'T') {
            // text is everything after the 11th field
            int fields = 0; size_t i = 0;
            while (i < l.size() && fields < 12) { while (i < l.size() && l[i] == ' ') i++; while (i < l.size() && l[i] != ' ') i++; fields++; }
            auto v = split(l.substr(0, i));
            std::string raw = i < l.size() ? l.substr(i + 1) : "", txt;
            for (size_t j = 0; j < raw.size(); j++) { if (raw[j] == '\\' && j + 1 < raw.size()) { j++; txt += raw[j] == 'n' ? '\n' : raw[j]; } else txt += raw[j]; }
            Node &n = g_template.back(); n.hasText = true;
            n.txt = { atoi(v[1].c_str()), F(v[2]), F(v[3]), F(v[4]), F(v[5]), F(v[6]), F(v[7]), atoi(v[8].c_str()), F(v[9]), F(v[10]), atoi(v[11].c_str()), txt };
            continue;
        }
        auto v = split(l);
        if (k == 'N') {
            Node n; n.parent = atoi(v[1].c_str()); n.name = v[2]; n.tag = v[3]; n.layer = atoi(v[4].c_str()); n.active = v[5] == "1";
            n.px = F(v[6]); n.py = F(v[7]); n.pz = F(v[8]); n.rz = F(v[9]); n.sx = F(v[10]); n.sy = F(v[11]);
            if (n.parent >= 0) g_template[n.parent].children.push_back((int)g_template.size());
            g_template.push_back(n);
        } else if (g_template.empty()) continue;
        else if (k == 'S') { Node &n = g_template.back(); n.hasSprite = true; n.spr = { atoi(v[1].c_str()), F(v[2]), F(v[3]), F(v[4]), F(v[5]), F(v[6]), F(v[7]), atoi(v[8].c_str()) }; }
        else if (k == 'M') g_template.back().scripts.push_back(v[1]);
        else if (k == 'A') g_template.back().anim = v[1];
        else if (k == 'K') g_template.back().ortho = F(v[1]);
        else if (k == 'R') { RBDef &r = g_template.back().rb; r.has = true; r.mass = F(v[1]); r.ldrag = F(v[2]); r.adrag = F(v[3]); r.grav = F(v[4]); r.fixedAngle = v[5] == "1"; r.kinematic = v[6] == "1"; r.cd = atoi(v[7].c_str()); }
        else if (k == 'C') { ColDef c; c.type = v[1][0]; c.trigger = v[2] == "1"; c.mat = v[3]; c.fric = F(v[4]); c.bounce = F(v[5]); for (size_t j = 6; j < v.size(); j++) c.d.push_back(F(v[j])); g_template.back().cols.push_back(c); }
        else if (k == 'H') { HingeDef h; h.conn = atoi(v[1].c_str()); h.ax = F(v[2]); h.ay = F(v[3]); h.cax = F(v[4]); h.cay = F(v[5]); h.useMotor = v[6] == "1"; h.speed = F(v[7]); h.maxF = F(v[8]); h.useLimits = v[9] == "1"; h.lo = F(v[10]); h.hi = F(v[11]); h.cc = v[12] == "1"; g_template.back().hinges.push_back(h); }
    }
    free(t);
    g_texAtlas = loadTexture("atlas0.png");
    g_texFont = loadTexture("fontti.png");
    return g_texAtlas >= 0 && g_texFont >= 0 && !g_template.empty();
}

// ---------------------------------------------------------------- time (Unity semantics)
static float g_timeScale = 0.85f, g_fixedDT = 0.017f;
static double g_scaledTime = 0;
struct CoTimer { double at; std::function<void()> fn; };
static std::vector<CoTimer> g_timers;
static void wait(float secs, std::function<void()> fn) { g_timers.push_back({ g_scaledTime + secs, fn }); }

// ---------------------------------------------------------------- audio manager (AudioManager.cs)
static int g_clipIds[32];
static float g_musicVolume = 0.75f;
static bool g_musicOn = true, g_sfxOn = true;
static void AM_init() {
    const char *names[26] = { "jump", "hit1", "hit2", "hit3", "woosh", "oob", "music1", "goal", "ready", "hop1", "hop2", "hop3", nullptr, "title",
                              "whistle", "menudown", "menuup", "winsblue", "winsred", "modeftf", "modeendless", "flawless", "goalb", "goalc", "goald", "goale" };
    for (int i = 0; i < 26; i++) {
        g_clipIds[i] = -1;
        if (!names[i]) continue;
        char fn[64]; snprintf(fn, sizeof fn, "%s.%s", names[i], i == 6 ? "ogg" : "wav");
        g_clipIds[i] = audio_load(fn);
        audio_assign(i, g_clipIds[i], i == 6);
    }
    audio_set_music_source(6);
}
static void AM_PlaySound(int id) { if (g_sfxOn) audio_play(id, 1, 1); }
static void AM_PlaySoundDelayed(int id, float d) { if (g_sfxOn) audio_play(id, 1, 1, d / (g_timeScale > 0 ? 1 : 1)); }
static void AM_PlayHop() {
    if (!g_sfxOn) return;
    int n = rndInt(9, 13);
    int guard = 0;
    while (audio_is_playing(n) && guard++ < 20) {
        n = rndInt(1, 4);
        if (audio_is_playing(1) && audio_is_playing(2) && audio_is_playing(3) && audio_is_playing(4)) break;
    }
    audio_play(n, rndRange(0.4f, 0.5f), rndRange(0.9f, 1.1f));
}
static void AM_PlayBallSound(float vol) {
    if (!g_sfxOn || audio_is_playing(1) || audio_is_playing(2) || audio_is_playing(3)) return;
    int n = rndInt(1, 4); float v = vol / 50.0f; if (v > 1) v = 1;
    audio_play(n, v, rndRange(0.9f, 1.1f));
}
static void AM_PlayJumpSound(bool isG) {
    if (!g_sfxOn) return;
    if (isG) audio_play(0, rndRange(0.8f, 0.9f), rndRange(0.9f, 1.1f));
    else audio_play(0, rndRange(0.4f, 0.5f), rndRange(1.2f, 1.4f));
}
static void AM_PlayWoosh() { if (g_sfxOn) audio_play(4, rndRange(0.3f, 0.4f), rndRange(0.9f, 1.1f)); }
static void AM_Update(float dt) { // QuietMusic
    static const int loud[] = { 7, 5, 8, 13, 17, 18, 19, 20, 21, 22, 23, 24, 25 };
    bool any = false; for (int i : loud) if (audio_is_playing(i)) any = true;
    float mv = g_musicOn ? g_musicVolume : 0;
    if (any) audio_set_volume(6, mv * 0.9f);
    else audio_set_volume(6, lerpf(audio_get_volume(6), mv, 20 * dt));
}

// ---------------------------------------------------------------- physics
static b2World *g_world = nullptr;
static b2Body *g_ground = nullptr;
static int g_nodeOfFixture(b2Fixture *f) { return (int)f->GetUserData().pointer - 1; }

struct Filter : b2ContactFilter {
    bool ShouldCollide(b2Fixture *a, b2Fixture *b) override {
        int ia = g_nodeOfFixture(a), ib = g_nodeOfFixture(b);
        if (ia < 0 || ib < 0) return false;
        if (!activeInHier(ia) || !activeInHier(ib)) return false;
        return (g_layerMatrix[N[ia].layer] >> N[ib].layer) & 1;
    }
} g_filter;

static int bodyNodeOf(int colNode) { // nearest ancestor (incl self) that owns a built body
    int i = colNode;
    while (i >= 0) { if (N[i].rb.has && N[i].body) return i; i = N[i].parent; }
    return -1;
}

static void updateTransforms();

static void addPolygon(b2Body *body, std::vector<b2Vec2> pts, const b2FixtureDef &fdTemplate, std::vector<b2Fixture *> &out) {
    // ensure CCW
    float area = 0;
    for (size_t i = 0; i < pts.size(); i++) { auto &a = pts[i], &b = pts[(i + 1) % pts.size()]; area += a.x * b.y - b.x * a.y; }
    if (area < 0) std::reverse(pts.begin(), pts.end());
    // remove near-duplicates
    std::vector<b2Vec2> p;
    for (auto &v : pts) if (p.empty() || b2DistanceSquared(p.back(), v) > 1e-6f) p.push_back(v);
    if (p.size() > 2 && b2DistanceSquared(p.front(), p.back()) < 1e-6f) p.pop_back();
    auto convex = [&](const std::vector<b2Vec2> &q) {
        for (size_t i = 0; i < q.size(); i++) { b2Vec2 a = q[i], b = q[(i + 1) % q.size()], c = q[(i + 2) % q.size()]; if (b2Cross(b - a, c - b) < -1e-6f) return false; }
        return true;
    };
    auto emit = [&](const b2Vec2 *v, int n) {
        float ar = 0; for (int i = 0; i < n; i++) ar += v[i].x * v[(i + 1) % n].y - v[(i + 1) % n].x * v[i].y;
        if (fabsf(ar) < 2e-5f) return;
        b2PolygonShape s; s.Set(v, n);
        b2FixtureDef fd = fdTemplate; fd.shape = &s; out.push_back(body->CreateFixture(&fd));
    };
    if (p.size() < 3) return;
    if (p.size() <= 8 && convex(p)) { emit(p.data(), (int)p.size()); return; }
    // ear clipping
    std::vector<b2Vec2> q = p; int guard = 0;
    while (q.size() > 3 && guard++ < 200) {
        bool cut = false;
        for (size_t i = 0; i < q.size(); i++) {
            b2Vec2 a = q[(i + q.size() - 1) % q.size()], b = q[i], c = q[(i + 1) % q.size()];
            if (b2Cross(b - a, c - b) <= 1e-7f) continue;
            bool inside = false;
            for (size_t j = 0; j < q.size(); j++) {
                if (j == i || j == (i + 1) % q.size() || j == (i + q.size() - 1) % q.size()) continue;
                b2Vec2 P = q[j];
                if (b2Cross(b - a, P - a) >= 0 && b2Cross(c - b, P - b) >= 0 && b2Cross(a - c, P - c) >= 0) { inside = true; break; }
            }
            if (inside) continue;
            b2Vec2 tri[3] = { a, b, c }; emit(tri, 3);
            q.erase(q.begin() + i); cut = true; break;
        }
        if (!cut) break;
    }
    if (q.size() == 3) emit(q.data(), 3);
}

static void refreshMass(Node &n) {
    b2MassData md; n.body->GetMassData(&md);
    n.m0 = md.mass > 0 ? md.mass : 1; n.c0x = md.center.x; n.c0y = md.center.y;
    n.icom0 = md.I - md.mass * (md.center.x * md.center.x + md.center.y * md.center.y);
    if (n.icom0 <= 0 || md.mass <= 0) { // fixture-less body (e.g. Head): use a small box
        n.m0 = 1; n.c0x = n.c0y = 0; n.icom0 = (0.35f * 0.35f + 0.4f * 0.4f) / 12.0f;
    }
}
static void setMassCOM(Node &n, float mass, float cx, float cy) {
    if (!n.body || n.body->GetType() != b2_dynamicBody) return;
    b2MassData md; md.mass = mass; md.center.Set(cx, cy);
    md.I = n.icom0 * (mass / n.m0) + mass * (cx * cx + cy * cy);
    n.body->SetMassData(&md);
}
static void setMass(Node &n, float mass) { setMassCOM(n, mass, n.c0x, n.c0y); }

static void buildPhysics(int root) {
    updateTransforms();
    std::vector<int> sub; std::vector<int> stack = { root };
    while (!stack.empty()) { int i = stack.back(); stack.pop_back(); sub.push_back(i); for (int c : N[i].children) stack.push_back(c); }
    std::sort(sub.begin(), sub.end());
    std::vector<int> newBodies;
    for (int i : sub) {
        Node &n = N[i];
        if (n.built || !activeInHier(i) || !n.rb.has) continue;
        b2BodyDef bd;
        bd.type = n.rb.kinematic ? b2_kinematicBody : b2_dynamicBody;
        bd.position.Set(n.wx, n.wy); bd.angle = n.wrot * DEG;
        bd.linearDamping = n.rb.ldrag; bd.angularDamping = n.rb.adrag; bd.gravityScale = n.rb.grav;
        bd.fixedRotation = n.rb.fixedAngle; bd.bullet = n.rb.cd == 1;
        n.body = g_world->CreateBody(&bd);
        newBodies.push_back(i);
    }
    for (int i : sub) {
        Node &n = N[i];
        if (n.built || !activeInHier(i)) continue;
        if (n.cols.empty()) { if (n.rb.has) n.built = true; continue; }
        int bn = bodyNodeOf(i);
        b2Body *body = bn >= 0 ? N[bn].body : g_ground;
        b2Vec2 bp = body->GetPosition(); float ba = body->GetAngle();
        float cb = cosf(-ba), sb = sinf(-ba);
        auto toBody = [&](float lx, float ly) { float wx, wy; mapp(n.m, lx, ly, wx, wy); wx -= bp.x; wy -= bp.y; return b2Vec2(cb * wx - sb * wy, sb * wx + cb * wy); };
        for (auto &c : n.cols) {
            b2FixtureDef fd; fd.friction = c.fric; fd.restitution = c.bounce; fd.isSensor = c.trigger;
            fd.density = c.trigger ? 0.0f : 1.0f; fd.userData.pointer = (uintptr_t)(i + 1);
            if (c.type == 'B') {
                float cx = c.d[0], cy = c.d[1], hw = fabsf(c.d[2]) / 2, hh = fabsf(c.d[3]) / 2;
                std::vector<b2Vec2> pts = { toBody(cx - hw, cy - hh), toBody(cx + hw, cy - hh), toBody(cx + hw, cy + hh), toBody(cx - hw, cy + hh) };
                addPolygon(body, pts, fd, n.fixtures);
            } else if (c.type == 'C') {
                b2CircleShape s; s.m_p = toBody(c.d[0], c.d[1]);
                float sc = std::max(fabsf(n.lsx), fabsf(n.lsy));
                s.m_radius = c.d[2] * sc; fd.shape = &s; n.fixtures.push_back(body->CreateFixture(&fd));
            } else {
                int cnt = (int)c.d[0]; std::vector<b2Vec2> pts;
                for (int k = 0; k < cnt; k++) pts.push_back(toBody(c.d[1 + k * 2], c.d[2 + k * 2]));
                addPolygon(body, pts, fd, n.fixtures);
            }
        }
        n.built = true;
    }
    for (int i : newBodies) {
        Node &n = N[i];
        if (n.body->GetType() == b2_dynamicBody) { refreshMass(n); setMass(n, n.rb.mass); }
    }
    // joints (owner = node with the HingeJoint2D, must have a body)
    for (int i : sub) {
        Node &n = N[i];
        if (!n.body || n.hinges.empty() || !activeInHier(i)) continue;
        for (auto &h : n.hinges) {
            b2Body *B = h.conn >= 0 && N[h.conn].body ? N[h.conn].body : nullptr;
            if (!B) continue;
            Node &cn = N[h.conn];
            float awx, awy, cwx, cwy; mapp(n.m, h.ax, h.ay, awx, awy); mapp(cn.m, h.cax, h.cay, cwx, cwy);
            b2RevoluteJointDef jd;
            jd.bodyA = n.body; jd.bodyB = B;
            jd.localAnchorA = n.body->GetLocalPoint(b2Vec2(awx, awy));
            jd.localAnchorB = B->GetLocalPoint(b2Vec2(cwx, cwy));
            jd.referenceAngle = B->GetAngle() - n.body->GetAngle();
            jd.enableLimit = h.useLimits; jd.lowerAngle = std::min(h.lo, h.hi) * DEG; jd.upperAngle = std::max(h.lo, h.hi) * DEG;
            jd.enableMotor = h.useMotor; jd.motorSpeed = h.speed * DEG; jd.maxMotorTorque = h.maxF;
            jd.collideConnected = h.cc;
            g_world->CreateJoint(&jd);
        }
    }
}

static b2RevoluteJoint *hingeOf(int node) {
    if (node < 0 || !N[node].body) return nullptr;
    for (b2JointEdge *e = N[node].body->GetJointList(); e; e = e->next)
        if (e->joint->GetBodyA() == N[node].body && e->joint->GetType() == e_revoluteJoint) return (b2RevoluteJoint *)e->joint;
    return nullptr;
}

static void refilterSubtree(int root) {
    std::vector<int> st = { root };
    while (!st.empty()) {
        int i = st.back(); st.pop_back();
        for (auto *f : N[i].fixtures) f->Refilter();
        if (N[i].body) N[i].body->SetEnabled(activeInHier(i));
        for (int c : N[i].children) st.push_back(c);
    }
}
static void setActive(int i, bool a) {
    if (i < 0 || N[i].active == a) return;
    N[i].active = a;
    if (!g_world) return;
    if (a) { buildPhysics(i); }
    refilterSubtree(i);
}

// ---------------------------------------------------------------- transforms
static void updateTransforms() {
    for (size_t i = 0; i < N.size(); i++) {
        Node &n = N[i];
        const Node *p = n.parent >= 0 ? &N[n.parent] : nullptr;
        float plsx = p ? p->lsx : 1, plsy = p ? p->lsy : 1;
        n.lsx = plsx * n.sx; n.lsy = plsy * n.sy;
        n.wz = (p ? p->wz : 0) + n.pz;
        bool fromBody = n.body && n.body->GetType() == b2_dynamicBody && n.body->IsEnabled();
        if (fromBody) {
            b2Vec2 bp = n.body->GetPosition();
            n.wx = bp.x; n.wy = bp.y; n.wrot = n.body->GetAngle() / DEG;
            n.m = trs(n.wx, n.wy, n.wrot, n.lsx, n.lsy);
        } else if (n.hasScript("ShadowGround") && p) {
            // mirrored reflection below the ground line
            n.wx = p->wx; n.wy = -p->wy - 0.8f; n.wrot = -p->wrot; n.wz = p->wz;
            n.m = trs(n.wx, n.wy, n.wrot, plsx * n.sx, plsy * n.sy);
        } else {
            M2 local = trs(n.px, n.py, n.rz, n.sx, n.sy);
            n.m = p ? mmul(p->m, local) : local;
            n.wx = n.m.x; n.wy = n.m.y; n.wrot = (p ? p->wrot : 0) + n.rz;
            if (n.hasScript("Shadow")) { n.m.y -= 0.05f; n.wy -= 0.05f; }
        }
    }
}
static void syncKinematic() {
    for (auto &n : N) if (n.body && n.body->GetType() != b2_dynamicBody) {
        b2Vec2 p = n.body->GetPosition();
        if (fabsf(p.x - n.wx) > 1e-5f || fabsf(p.y - n.wy) > 1e-5f || fabsf(n.body->GetAngle() - n.wrot * DEG) > 1e-5f)
            n.body->SetTransform(b2Vec2(n.wx, n.wy), n.wrot * DEG);
    }
}

// ---------------------------------------------------------------- game objects
struct Player {
    int root = -1; bool isP1 = false, isAI = false, aiTriggered = false, isG = false; float inverter = 1;
    int torso = -1, head = -1, headCol = -1, legKick = -1, leg = -1, armB = -1, armF = -1;
    float jumpPower1 = 495, jumpPower2 = 375; int jump2delayMax = 3; float jump2delay = 3;
    float com1 = -1.6f, com2 = -0.2f;
    bool grounded = false, jumped = false, jumped2 = false, kickSoundPlayed = false, released = true;
    int jumpLimiterMax = 10, jumpLimiter = 0;
    float leg2MotorSpeed = 300, legKickMaxTorque = 2000;
    int buttonUp = -1, buttonDown = -1;
    float curMass = -1, curCom = 99;
    int aiHold = 0, aiCool = 0, aiIdle = 0;
};
static Player g_pl[4];          // P1, P1G, P2, P2G
static Player *plByRoot(int root) { for (auto &p : g_pl) if (p.root == root) return &p; return nullptr; }
static Player *plOfNode(int i) { while (i >= 0) { if (Player *p = plByRoot(i)) return p; i = N[i].parent; } return nullptr; }

struct BallState {
    int root = -1, phys = -1, graphic = -1; bool kinematic = true;
    bool touchingP1 = false, touchingP2 = false, grounded = false, isAmerican = false;
    float alwaysMove = 0.5f, constantSpeed = 0.1f;

    int ready = -1, info = -1, modeFTF = -1, modeEndless = -1, oob = -1, spawn1 = -1, spawn2 = -1;
} g_ball;

struct Cam { float x = 0, y = 1.76f, ortho = 4.28f, oz = 4.28f; } g_cam;
static float g_guiOrtho = 4.88f; static float g_guiY = 1.76f;

static bool g_goalOver[2];
static int g_goalNodes[2] = { -1, -1 }; // Goal1, Goal2 (active set)
static int g_goalText[2] = { -1, -1 };  // GoalRed, GoalBlue
static int g_continue = -1, g_blueWins = -1, g_redWins = -1, g_winBalls = -1, g_flawless = -1;
static bool g_continueSet = false;
static int g_resetBtn = -1, g_buttonsRoot = -1;
static float g_resetHideY = 0;
static int g_btn[2] = { -1, -1 }; // Button1 (P1), Button2 (P2) containers
static bool g_checkHideStarted = false; static bool g_checkHide[2];
static bool g_pendingLoad = false; static int g_pendingScene = 0;
static int g_scene = 0; // 0 menu, 1 game
static bool g_paused = false;
static double g_sceneRealT = 0;
static int g_rainNode = -1;

static void loadLevel(int scene) { g_pendingLoad = true; g_pendingScene = scene; }

// ----- Player.cs
static void updateLooks(Player &pl) {
    int hair = find("Hair", pl.head);
    if (hair >= 0) {
        char nm[16]; snprintf(nm, sizeof nm, "hair%d", rndInt(1, 12));
        auto it = g_spriteByName.find(nm); if (it != g_spriteByName.end()) N[hair].spr.id = it->second;
        SpriteC &h = N[hair].spr; h.r = 24 / 85.f; h.g = 11 / 51.f; h.b = 8 / 51.f; h.a = 1;
        int num2 = rndInt(0, 6); float value = rnd();
        float cr, cg, cb;
        auto hc = [&](float r, float g, float b) { h.r = r; h.g = g; h.b = b; };
        switch (num2) {
        case 0: case 1: cr = 0.96862745f; cg = 0.88235295f; cb = 63 / 85.f;
            if (value < .25f) hc(0.4745098f, 19 / 51.f, 0.2f); else if (value < .5f) hc(0.64705884f, 23 / 51.f, 0.23137255f); else if (value < .75f) hc(0.4627451f, 24 / 85.f, 0.1764706f); else hc(82 / 85.f, 43 / 51.f, 27 / 85.f); break;
        case 2: cr = 79 / 85.f; cg = 61 / 85.f; cb = 37 / 85.f;
            if (value < .25f) hc(0.4745098f, 19 / 51.f, 0.2f); else if (value < .5f) hc(0.64705884f, 23 / 51.f, 0.23137255f); else if (value < .75f) hc(0.4627451f, 24 / 85.f, 0.1764706f); else hc(82 / 85.f, 43 / 51.f, 27 / 85.f); break;
        case 3: cr = 0.95686275f; cg = 66 / 85.f; cb = 0.56078434f;
            if (value < .33f) hc(0.4745098f, 19 / 51.f, 0.2f); else if (value < .66f) hc(48 / 85.f, 23 / 51.f, 12 / 85.f); else hc(0.4627451f, 24 / 85.f, 0.1764706f); break;
        case 4: cr = 0.83137256f; cg = 0.6431373f; cb = 0.4745098f; if (value < .2f) hc(0.6392157f, 25 / 51.f, 0.23137255f); break;
        default: cr = 48 / 85.f; cg = 0.41960785f; cb = 0.23529412f; if (value < .02f) hc(0.6392157f, 25 / 51.f, 0.23137255f); break;
        }
        if (rnd() < 0.0001f) { cr = 0.58431375f; cg = 0.7490196f; cb = 0.2901961f; }
        const char *tag = pl.isP1 ? (pl.isG ? "SkinP1G" : "SkinP1") : (pl.isG ? "SkinP2G" : "SkinP2");
        for (auto &n : N) if (n.tag == tag && n.hasSprite) { n.spr.r = cr; n.spr.g = cg; n.spr.b = cb; n.spr.a = 1; }
    }
}

static void setSprite(int node, const char *name) {
    auto it = g_spriteByName.find(name);
    if (node >= 0 && it != g_spriteByName.end()) N[node].spr.id = it->second;
}
static void randomOutfit(Player &pl) {
    int parts[5] = { pl.torso, pl.armB, pl.armF, pl.leg, pl.legKick };
    for (int k = 0; k < 5; k++) {
        int nd = parts[k]; if (nd < 0) continue;
        const char *kind = k == 0 ? "torso" : (k < 3 ? "arm" : "leg");
        char nm[32];
        if (!pl.isG) {
            int o = P(pl.isP1 ? "Outfit1" : "Outfit2");
            const char *suf[6] = { "", "", "b", "c", "d", "e" };
            if (o < 1 || o > 5) continue;
            snprintf(nm, sizeof nm, "%s%d%s", kind, pl.isP1 ? 2 : 1, suf[o]);
        } else {
            int o = P(pl.isP1 ? "Outfit1G" : "Outfit2G");
            if (o < 1 || o > 2) continue;
            snprintf(nm, sizeof nm, "%s%d%s", kind, pl.isP1 ? 3 : 4, o == 2 ? "b" : "");
        }
        setSprite(nd, nm);
    }
}

static void playerStart(Player &pl, int root) {
    pl = Player(); pl.root = root;
    const std::string &nm = N[root].name;
    pl.isP1 = nm == "P1" || nm == "P1G"; pl.isG = nm == "P1G" || nm == "P2G";
    int btn = findPath(pl.isP1 ? "GUICamera/OneButton/Button1" : "GUICamera/OneButton/Button2");
    pl.inverter = pl.isP1 ? 1.f : -1.f;
    pl.buttonUp = find("Up", btn); pl.buttonDown = find("Down", btn);
    setActive(pl.buttonUp, true); setActive(pl.buttonDown, false);
    pl.torso = find("Torso", root); pl.head = find("Head", root); pl.headCol = find("HeadCol", pl.torso);
    pl.legKick = find("LegKick", root); pl.leg = find("Leg", root); pl.armB = find("ArmB", root); pl.armF = find("ArmF", root);
    pl.isAI = pl.isP1 && P("AI") == 1;
    pl.com1 = -1.6f; pl.com2 = -0.2f;
    if (P("Headless") == 1) { pl.com1 *= 0.85f; pl.com2 *= 0.85f; }
    updateLooks(pl);
    randomOutfit(pl);
    if (P("Splits") == 1) {
        for (auto &h : N[pl.leg].hinges) {
            if (fabsf(std::max(h.lo, h.hi)) == 6.f) { if (h.hi > h.lo) h.hi *= 10; else h.lo *= 10; }
            else if (fabsf(std::min(h.lo, h.hi)) == 6.f) { if (h.lo < h.hi) h.lo *= 10; else h.hi *= 10; }
        }
        pl.leg2MotorSpeed = 700;
        for (auto &c : N[pl.torso].cols) if (c.type == 'B') { c.d[0] = 0; c.d[1] = -0.02603376f; c.d[2] = 0.3f; c.d[3] = 0.6520675f; }
    } else {
        setActive(find("SkinWB", pl.armB), false); setActive(find("SkinWB", pl.armF), false); setActive(find("TorsoWB", pl.torso), false);
    }
    N[root].py += rnd() / 2;
    if (P("Headless") == 1) { setActive(pl.head, false); setActive(pl.headCol, false); }
    if (P("JustStarted") == 1) {
        if (pl.isP1) { PS("P1Ready", 0); PS("P1PReady", 0); PS("P1GReady", 0); }
        else { PS("P2Ready", 0); PS("P2PReady", 0); PS("P2GReady", 0); }
    }
    if (pl.isAI && P("P1Ready") == 0) PS("P1Ready", 1);
    if (pl.isAI && P("AIGod") >= 1) { pl.jumpPower1 *= GP(6, 1.2f); pl.jumpPower2 *= GP(6, 1.2f); }
}
static void playerPostPhysics(Player &pl) {
    if (b2RevoluteJoint *j = hingeOf(pl.legKick)) {
        if (pl.isAI && P("AIGod") >= 1) j->SetMaxMotorTorque(j->GetMaxMotorTorque() * (P("AIGod") == 2 ? 2.2f : 1.6f));
        pl.legKickMaxTorque = j->GetMaxMotorTorque();
    }
    float num = rndRange(2, 3); if (rnd() < 0.5f) num = -num;
    if (N[pl.torso].body) { N[pl.torso].body->ApplyAngularImpulse(num, true); setMassCOM(N[pl.torso], 45, 0, 0); }
}

static void doJump(Player &pl, bool first) {
    float num = pl.isG ? pl.jumpPower1 : pl.jumpPower2;
    num = first ? num * 0.75f : num * 0.25f;
    b2Body *b = N[pl.torso].body; if (!b) return;
    float a = b->GetAngle(); b2Vec2 up(-sinf(a), cosf(a));
    b2Vec2 f = (1.3f * up + b2Vec2(0, 1.2f)); f *= 0.5f * num;
    b->ApplyLinearImpulseToCenter(f, true);
}

static void pressKey(Player &pl) {
    if (P("P1Ready") == 0 || P("P2Ready") == 0) {
        if (pl.isP1 && P("P1Ready") == 0) PS("P1Ready", 1);
        if (!pl.isP1 && P("P2Ready") == 0) PS("P2Ready", 1);
    }
    setActive(pl.buttonUp, false); setActive(pl.buttonDown, true);
    if (auto *j = hingeOf(pl.legKick)) { j->SetMotorSpeed(800 * pl.inverter * DEG); }
    if (auto *j = hingeOf(pl.leg)) { j->SetMotorSpeed(-pl.leg2MotorSpeed * pl.inverter * DEG); j->SetMaxMotorTorque(pl.legKickMaxTorque); }
    if (auto *j = hingeOf(pl.armB)) { j->EnableMotor(true); j->SetMotorSpeed(-400 * pl.inverter * DEG); }
    if (auto *j = hingeOf(pl.armF)) { j->EnableMotor(true); j->SetMotorSpeed(-400 * pl.inverter * DEG); }
    if (!pl.kickSoundPlayed && g_timeScale != 0.1f) { AM_PlayWoosh(); AM_PlayHop(); }
    pl.kickSoundPlayed = true;
    if (!pl.jumped && pl.grounded && pl.released && pl.jumpLimiter <= 0) {
        if (g_timeScale != 0.1f) AM_PlayJumpSound(pl.isG);
        float num = -5; if (!pl.isP1) num = 5;
        pl.jump2delay = (float)pl.jump2delayMax;
        doJump(pl, true);
        if (N[pl.torso].body) N[pl.torso].body->ApplyAngularImpulse(num, true);
        pl.grounded = false; pl.jumped = true; pl.jumpLimiter = pl.jumpLimiterMax;
    }
    pl.released = false;
}
static void releaseKey(Player &pl) {
    pl.jumped = false; pl.jumped2 = false; pl.released = true; pl.kickSoundPlayed = false;
    setActive(pl.buttonUp, true); setActive(pl.buttonDown, false);
    if (auto *j = hingeOf(pl.legKick)) j->SetMotorSpeed(-400 * pl.inverter * DEG);
    if (auto *j = hingeOf(pl.leg)) { j->SetMotorSpeed(300 * pl.inverter * DEG); j->SetMaxMotorTorque(pl.legKickMaxTorque); }
    if (auto *j = hingeOf(pl.armB)) j->EnableMotor(false);
    if (auto *j = hingeOf(pl.armF)) j->EnableMotor(false);
}
static void playerFixedUpdate(Player &pl) {
    if (pl.root < 0) return;
    Node &t = N[pl.torso];
    auto apply = [&](float mass, float com) {
        if (pl.curMass != mass || pl.curCom != com) { setMassCOM(t, mass, 0, com); pl.curMass = mass; pl.curCom = com; }
    };
    if (pl.grounded && !pl.jumped) apply(45, pl.com1);
    else if (pl.jumped && !pl.grounded) {
        if (pl.jump2delay > 0) pl.jump2delay -= 1;
        else if (!pl.jumped2) { doJump(pl, false); pl.jumped2 = true; }
    }
    if (!pl.grounded) apply(30, pl.com2);
    if (pl.jumpLimiter > 0) pl.jumpLimiter--;
}

// ----- Ball.cs
static void ballSpawn();
static void updateScore();
static void ballStart() {
    BallState &b = g_ball; b = BallState();
    b.root = find("Ball");
    b.spawn1 = findPath("Ground/Spawn1"); b.spawn2 = findPath("Ground/Spawn2");
    int am = find("PhysicsAmerican", b.root), eu = find("PhysicsEuropean", b.root), be = find("PhysicsBeach", b.root);
    if (P("Ball") == 2) { b.phys = be; setActive(am, false); setActive(eu, false); }
    else if (P("Ball") == 1) { b.phys = am; b.isAmerican = true; setActive(eu, false); setActive(be, false); }
    else { b.phys = eu; setActive(am, false); setActive(be, false); }
    N[b.phys].rb.kinematic = true; b.kinematic = true;
    // Keep the different ball weights and shapes, with less speed lost in flight.
    N[b.phys].rb.ldrag *= 0.55f;
    if (P("Ball") == 2)
        for (auto &col : N[b.phys].cols) col.bounce = 0.80f;
    b.graphic = find("BallGraphic", b.phys);
    setActive(b.graphic, false);
    b.ready = findPath("GUICamera/Ready"); b.info = findPath("GUICamera/Info");
    b.modeFTF = findPath("GUICamera/ModeFTF"); b.modeEndless = findPath("GUICamera/ModeEndless");
    setActive(b.modeFTF, false); setActive(b.modeEndless, false); setActive(b.info, false);
    b.oob = findPath("GUICamera/OOB"); setActive(b.oob, false);
    if (P("JustStarted") == 0) { ballSpawn(); setActive(b.ready, false); }
    b.alwaysMove = 0.5f; b.constantSpeed = 0.1f;
}
static void startAnim(int node) { if (node >= 0) N[node].animT = g_sceneRealT; }
static void ballSpawn() {
    BallState &b = g_ball;
    int sp;
    if (P("OutOfBounds") == 1) sp = P("P1Last") == 0 ? b.spawn1 : b.spawn2;
    else sp = P("P1Starts") == 1 ? b.spawn1 : b.spawn2;
    updateTransforms();
    if (sp >= 0) { N[b.root].px = N[sp].wx; N[b.root].py = N[sp].wy; }
    PS("OutOfBounds", 0);
    int gen = g_sceneGen;
    auto seq = [b, gen]() {
        if (gen != g_sceneGen) return;
        // 0.1 off, 0.1 on (+whistle), 0.1 off, 0.1 on, 0.1 off, 0.1 on, 0.1 release
        wait(0.1f, [=] { if (gen != g_sceneGen) return; setActive(b.graphic, false);
        wait(0.1f, [=] { if (gen != g_sceneGen) return; setActive(b.graphic, true); AM_PlaySound(14);
        wait(0.1f, [=] { if (gen != g_sceneGen) return; setActive(b.graphic, false);
        wait(0.1f, [=] { if (gen != g_sceneGen) return; setActive(b.graphic, true);
        wait(0.1f, [=] { if (gen != g_sceneGen) return; setActive(b.graphic, false);
        wait(0.1f, [=] { if (gen != g_sceneGen) return; setActive(b.graphic, true);
        wait(0.1f, [=] { if (gen != g_sceneGen) return;
            g_ball.kinematic = false; N[g_ball.phys].rb.kinematic = false;
            if (b2Body *bd = N[g_ball.phys].body) { bd->SetType(b2_dynamicBody); refreshMass(N[g_ball.phys]); setMass(N[g_ball.phys], N[g_ball.phys].rb.mass); bd->SetAwake(true); }
        }); }); }); }); }); }); });
    };
    if (P("JustStarted") == 1) {
        if (P("Endless") == 1) { setActive(b.modeEndless, true); startAnim(b.modeEndless); AM_PlaySound(20); wait(0.4f, seq); }
        else { setActive(b.modeFTF, true); startAnim(b.modeFTF); AM_PlaySound(19); wait(0.9f, seq); }
    } else { setActive(b.info, true); startAnim(b.info); seq(); }
}
static void ballFixedUpdate() {
    BallState &b = g_ball;
    if (b.phys < 0) return;
    b2Body *body = N[b.phys].body;
    if (!b.kinematic && body) {
        b2Vec2 v = body->GetLinearVelocity();
        if (v.LengthSquared() < b.alwaysMove && !b.touchingP1 && !b.touchingP2) {
            b2Vec2 nv = v; float l = nv.Normalize(); if (l > 0) body->SetLinearVelocity(v + b.constantSpeed * nv);
        }
        if (!b.isAmerican && b.graphic >= 0) N[b.graphic].rz += -v.x * 2 * g_timeScale;
    } else if (P("JustStarted") == 1 && P("P1Ready") == 1 && P("P2Ready") == 1) {
        ballSpawn(); PS("JustStarted", 0); setActive(b.ready, false);
    }
}
// Apply grip to this impact only. Mutating the fixture after Step used to
// leave the next ground contact with the player's zero restitution.
static struct BallContacts : b2ContactListener {
    void PreSolve(b2Contact *c, const b2Manifold *) override {
        int a = g_nodeOfFixture(c->GetFixtureA()), b = g_nodeOfFixture(c->GetFixtureB());
        if (a < 0 || b < 0) return;
        if (b == g_ball.phys) std::swap(a, b);
        if (a != g_ball.phys) return;
        if (N[b].tag == "P1" || N[b].tag == "P2") {
            c->SetFriction(0.24f);
            c->SetRestitution(0.84f);
        }
    }
} ballContacts;

// Three lead times, with decaying goal rewards and occasional exploration.
#ifdef SOCCER_VITA
static const char *profilePath = "ux0:data/SOCP00001-ai.bin";
#else
static const char *profilePath = "SOCP00001-ai.bin";
#endif
struct Tactics {
    unsigned char version = 1, rounds = 0, choice = 0, value[3] = {128,128,128};
    void load() {
        FILE *f = fopen(profilePath, "rb");
        if (!f) return;
        Tactics tmp;
        if (fread(&tmp, sizeof tmp, 1, f) == 1 && tmp.version == 1 && tmp.choice < 3)
            *this = tmp;
        fclose(f);
    }
    void learn(bool scored) {
        value[choice] = (7 * value[choice] + (scored ? 255 : 0) + 4) / 8;
        ++rounds;
        choice = rounds % 7 == 0 ? (rounds / 7) % 3 :
            std::max_element(value, value + 3) - value;
        FILE *f = fopen(profilePath, "wb");
        if (f) {
            bool ok = fwrite(this, sizeof *this, 1, f) == 1;
            if (fclose(f) == 0 && ok) return;
        }
        plat_log("Nightmare progress is in memory only");
    }
} tactics;

// ----- GoalParent.cs
static void doGoal(int gi) {
    if (rnd() < 0.15f && (P("P2Score") > 0 || P("P1Score") > 0)) AM_PlaySound(rndInt(22, 26));
    else AM_PlaySound(7);
    bool isP1G = gi == 0; // Goal1 is P1's goal
    if (isP1G) { PS("P2Score", P("P2Score") + 1); PS("P1Starts", 1); }
    else { PS("P1Score", P("P1Score") + 1); PS("P1Starts", 0); }
    if (g_pl[0].isAI && P("AIGod") == 2) tactics.learn(!isP1G);
    int txt = g_goalText[gi];
    setActive(txt, true); startAnim(find("Goal", txt));
    updateScore();
    g_timeScale = 0.1f; g_fixedDT = g_timeScale * 0.02f;
    g_goalOver[gi] = true;
    int gen = g_sceneGen;
    if (P("Endless") != 1 && P("GameOver") != 1 && (P("P1Score") == 5 || P("P2Score") == 5))
        wait(0.13f, [gen] { if (gen == g_sceneGen) PS("GameOver", 1); });
    else wait(0.16f, [gen] { if (gen == g_sceneGen) loadLevel(1); });
}

// ----- score text
static void updateScore() {
    int s = findPath("GUICamera/Score");
    if (s < 0) return;
    char buf[128]; snprintf(buf, sizeof buf, "^Cff6c50FF%d ^CFFFFFFFF- ^C75bff0FF%d", P("P2Score"), P("P1Score"));
    N[s].txt.text = buf;
}

// ---------------------------------------------------------------- contact events
struct PairKey { b2Fixture *a, *b; bool operator<(const PairKey &o) const { return a < o.a || (a == o.a && b < o.b); } };
static std::set<PairKey> g_prevPairs;

static void onCollision(int recv, int kind, int otherT, int otherCol) {
    Node &r = N[recv];
    const std::string &otag = N[otherT].tag;
    (void)otherCol;
    for (auto &s : r.scripts) {
        if (s == "Grounder" && kind == 1) { if (otag != "Ball") if (Player *p = plOfNode(recv)) p->grounded = true; }
        else if (s == "BallCol") {
            BallState &b = g_ball;
            if (kind == 0) {
                if (g_timeScale != 0.1f && N[b.phys].body) AM_PlayBallSound(N[b.phys].body->GetLinearVelocity().LengthSquared());
                if (otag == "P1") { PS("P1Last", 1); b.touchingP1 = true; }
                else if (otag == "P2") { PS("P1Last", 0); b.touchingP2 = true; }
                else if (otag == "Ground") b.grounded = true;
            } else if (kind == 2) {
                if (otag == "P1") b.touchingP1 = false;
                else if (otag == "P2") b.touchingP2 = false;
                else if (otag == "Ground") b.grounded = false;
            }
        }
    }
}
static void onTrigger(int recv, int kind, int otherCol) {
    Node &r = N[recv];
    const std::string &otag = N[otherCol].tag;
    for (auto &s : r.scripts) {
        if (s == "Grounder" && kind == 1) { if (otag == "DJFix") if (Player *p = plOfNode(recv)) p->grounded = false; }
        else if (s == "AITrigger") {
            Player *p = plOfNode(recv);
            if (p && otag == "Ball") { if (kind == 1) p->aiTriggered = true; else if (kind == 2) p->aiTriggered = false; }
        } else if (s == "Goal" && kind == 0) {
            int gp = r.parent; int gi = N[gp].name == "Goal1" ? 0 : 1;
            if (otag == "Ball" && !g_goalOver[gi] && P("GameOver") != 1) doGoal(gi);
        } else if (s == "BallCol" && kind == 0) {
            if (otag == "LevelBounds" && P("OutOfBounds") != 1 && P("GameOver") != 1) {
                PS("OutOfBounds", 1); setActive(g_ball.oob, true); startAnim(g_ball.oob);
                int gen = g_sceneGen;
                wait(0.55f, [gen] { if (gen == g_sceneGen) loadLevel(1); });
                AM_PlaySound(5);
            }
        }
    }
}
static void dispatchPair(b2Fixture *self, b2Fixture *other, int kind, bool trigger, std::vector<std::function<void()>> &trig) {
    int cn = g_nodeOfFixture(self), on = g_nodeOfFixture(other);
    int bn = bodyNodeOf(cn), obn = bodyNodeOf(on);
    int otherT = obn >= 0 ? obn : on;
    int recv[2] = { cn, bn != cn ? bn : -1 };
    for (int r : recv) {
        if (r < 0) continue;
        if (trigger) trig.push_back([=] { onTrigger(r, kind, on); });
        else onCollision(r, kind, otherT, on);
    }
}
static void processContacts() {
    std::set<PairKey> cur;
    for (b2Contact *c = g_world->GetContactList(); c; c = c->GetNext()) {
        if (!c->IsTouching() || !c->IsEnabled()) continue;
        b2Fixture *a = c->GetFixtureA(), *b = c->GetFixtureB();
        if (a > b) std::swap(a, b);
        cur.insert({ a, b });
    }
    std::vector<std::function<void()>> trig;
    auto ev = [&](const PairKey &k, int kind) {
        bool t = k.a->IsSensor() || k.b->IsSensor();
        dispatchPair(k.a, k.b, kind, t, trig); dispatchPair(k.b, k.a, kind, t, trig);
    };
    for (auto &k : cur) { if (!g_prevPairs.count(k)) ev(k, 0); ev(k, 1); }
    for (auto &k : g_prevPairs) if (!cur.count(k)) ev(k, 2);
    for (auto &f : trig) f();
    g_prevPairs.swap(cur);
}

// ---------------------------------------------------------------- scene load
static int g_ai = 1; // menu selection carried in prefs too

static void sceneStartMain() {
    N = g_template; g_sceneGen++; g_sceneRealT = 0;
    g_timers.clear(); g_prevPairs.clear();
    if (g_world) { delete g_world; g_world = nullptr; }
    g_world = new b2World(b2Vec2(0, -20));
    g_world->SetContactListener(&ballContacts);
    g_world->SetContactFilter(&g_filter);
    b2BodyDef gd; g_ground = g_world->CreateBody(&gd);
    g_goalOver[0] = g_goalOver[1] = false;
    g_continueSet = false; g_checkHideStarted = false; g_checkHide[0] = g_checkHide[1] = false;

    // Game.Start
    g_timeScale = 0.85f; g_fixedDT = g_timeScale * 0.02f;
    PS("Goaled", 0);
    setActive(findPath("GUICamera/TwoButtons"), false); setActive(findPath("GUICamera/OneButton"), true);
    PS("Outfit1", rndInt(1, 6)); PS("Outfit2", rndInt(1, 6)); PS("Outfit1G", rndInt(1, 3)); PS("Outfit2G", rndInt(1, 3));
    if (P("P1Score") == 0 && P("P2Score") == 0) {
        PS("Ground", 1); PS("Ball", 0); PS("Headless", 0); PS("MiniGoals", 0); PS("BigGoals", 0); PS("Splits", 0);
    } else {
        PS("Splits", rnd() < 0.87f ? 0 : 1);
        PS("Ground", rnd() < 0.8f ? 1 : 2);
        PS("MiniGoals", rnd() > 0.9f ? 1 : 0);
        PS("BigGoals", (rnd() > 0.82f && P("MiniGoals") != 1) ? 1 : 0);
        float v = rnd(); PS("Ball", v > 0.88f ? 2 : (v < 0.15f ? 1 : 0));
        PS("Headless", rnd() > 0.92f ? 1 : 0);
    }
    // Mode.Start
    int mode = find("Mode");
    int goals = find("Goals", mode), mini = find("MiniGoals", mode), big = find("BigGoals", mode);
    setActive(goals, false); setActive(mini, false); setActive(big, false);
    int gset = P("MiniGoals") == 1 ? mini : (P("BigGoals") == 1 ? big : goals);
    setActive(gset, true);
    g_goalNodes[0] = find("Goal1", gset); g_goalNodes[1] = find("Goal2", gset);
    // Ground.Start
    int ground = find("Ground");
    int grass = find("Grass", ground), rainy = find("GrassRainy", ground);
    setActive(grass, false); setActive(rainy, false);
    setActive(P("Ground") == 2 ? rainy : grass, true);
    g_rainNode = P("Ground") == 2 ? find("Rain", rainy) : -1;
    // GoalParent.Start
    g_goalText[0] = findPath("GUICamera/GoalRed"); g_goalText[1] = findPath("GUICamera/GoalBlue");
    setActive(g_goalText[0], false); setActive(g_goalText[1], false);
    // Ball.Start
    ballStart();
    // Players
    const char *roots[4] = { "P1", "P1G", "P2", "P2G" };
    for (int k = 0; k < 4; k++) playerStart(g_pl[k], find(roots[k]));
    // Ready.Start (PC guides, single button), relabelled for Vita
    int guides = findPath("GUICamera/Ready/GuidesPC");
    setActive(findPath("GUICamera/Ready/GuidesIOS"), false);
    for (const char *g : { "Guide1", "Guide2", "Guide1two", "Guide2two" }) setActive(find(g, guides), false);
    int guide = find(P("AI") == 1 ? "Guide1" : "Guide2", guides);
    setActive(guide, true); startAnim(guide); startAnim(g_ball.ready);
    if (guide >= 0) {
        std::string &t = N[guide].txt.text;
        size_t p;
        if ((p = t.find("^C75bff0FFBLUE TEAM: UP ARROW")) != std::string::npos) t.replace(p, 29, P("AI") == 1 ? "^Cff6c50FFRED TEAM: UP" : "^Cff6c50FFRED TEAM (P1): UP");
        if ((p = t.find("^Cff6c50FFRED TEAM: W")) != std::string::npos) t.replace(p, 21, "^C75bff0FFBLUE TEAM (P2): TRIANGLE");
    }
    // Button.Start
    g_btn[0] = findPath("GUICamera/OneButton/Button1"); g_btn[1] = findPath("GUICamera/OneButton/Button2");
    for (int k = 0; k < 2; k++) {
        int b = g_btn[k]; if (b < 0) continue;
        int arrow = find("Arrow", b), check = find("Check", b);
        if (k == 0 && P("AI") == 1) { N[b].py -= 20; setActive(arrow, false); }
        setActive(check, false);
        if (P("JustStarted") == 0) setActive(arrow, false);
    }
    // player 1 (Up) is the left team now: swap the key icons
    { int u1 = find("Up", g_btn[0]), d1 = find("Down", g_btn[0]), u2 = find("Up", g_btn[1]), d2 = find("Down", g_btn[1]);
      if (u1 >= 0 && u2 >= 0) { std::swap(N[u1].spr.id, N[u2].spr.id); std::swap(N[d1].spr.id, N[d2].spr.id); } }
    g_buttonsRoot = findPath("GUICamera/OneButton");
    if (P("JustStarted") == 1) startAnim(g_buttonsRoot); else N[g_buttonsRoot].animT = -1;
    // ResetButton
    g_resetBtn = findPath("GUICamera/ButtonReset");
    setActive(find("Down", g_resetBtn), false);
    g_resetHideY = N[g_resetBtn].py + 3;
    // ReplayHandler
    setActive(findPath("GUICamera/ReplayHandler/ButtonReplay"), false);
    // Continue.Start
    g_continue = findPath("GUICamera/Continue");
    g_blueWins = find("BlueWins", g_continue); g_redWins = find("RedWins", g_continue);
    g_winBalls = find("WinBalls", g_continue); g_flawless = find("Flawless", g_continue);
    setActive(g_redWins, false); setActive(g_blueWins, false); setActive(g_winBalls, false); setActive(g_flawless, false);
    setActive(find("ButtonContinue", g_continue), false);
    setActive(find("Down", find("ButtonMenu", g_continue)), false);
    setActive(find("Down", find("ButtonRematch", g_continue)), false);
    // ShadowGround.Start (scale y mirrored *1.05 handled in transform: apply 1.05 here)
    for (auto &n : N) if (n.hasScript("ShadowGround")) { n.sx *= 1.05f; n.sy *= -1.05f; }
    // Info.Start
    {
        int info = g_ball.info; std::string t; int total = 0;
        auto add = [&](const char *s) { if (total > 0) t += "^C8ae379FF + "; t += "^CFFFFFFFF"; t += s; total++; };
        if (P("Ground") == 2) add("SLIPPERY");
        if (P("Splits") == 1) add("ACROBATIC");
        if (P("MiniGoals") == 1) add("SMALL GOALS");
        if (P("BigGoals") == 1) add("HUGE GOALS");
        if (P("Ball") == 1) add("AMERICAN");
        if (P("Ball") == 2) add("BEACH BALL");
        if (P("Headless") == 1) add("NO HEADS");
        if (info >= 0) N[info].txt.text = t;
    }
    updateScore();
    // camera
    int mc = find("Main_Camera");
    g_cam.oz = mc >= 0 && N[mc].ortho > 0 ? N[mc].ortho : 4.28f;
    g_cam.ortho = g_cam.oz + 0.3f; g_cam.x = 0; g_cam.y = mc >= 0 ? N[mc].py : 1.76f;
    int gc = find("GUICamera"); if (gc >= 0) { g_guiOrtho = N[gc].ortho > 0 ? N[gc].ortho : 4.88f; g_guiY = N[gc].py; }

    // create physics for everything active
    for (size_t i = 0; i < N.size(); i++) if (N[i].parent < 0) buildPhysics((int)i);
    for (auto &p : g_pl) playerPostPhysics(p);
    for (auto &p : g_pl) releaseKey(p), p.released = true, p.kickSoundPlayed = false; // initial motor state = released
    for (auto &p : g_pl) { setActive(p.buttonUp, true); setActive(p.buttonDown, false); }
}

// ---------------------------------------------------------------- menu
struct MenuState { int sel = 1; float t = 0; } g_menu;
static void menuStart() {
    // reuse SceneMain's background (sky, grass, goals) as backdrop
    N = g_template; g_sceneGen++; g_timers.clear(); g_prevPairs.clear();
    if (g_world) { delete g_world; g_world = nullptr; }
    int mode = find("Mode");
    setActive(find("MiniGoals", mode), false); setActive(find("BigGoals", mode), false);
    int ground = find("Ground"); setActive(find("GrassRainy", ground), false);
    for (auto &n : N) if (n.hasScript("ShadowGround")) { n.sx *= 1.05f; n.sy *= -1.05f; }
    for (const char *r : { "P1", "P2", "P1G", "P2G", "Ball", "BallIndicator", "GUICamera" }) setActive(find(r), false);
    g_timeScale = 0.9f;
    g_cam.x = 0; g_cam.y = 1.76f; g_cam.oz = g_cam.ortho = 4.28f;
    g_menu.t = 0;
    g_scene = 0;
}

// ---------------------------------------------------------------- rendering
struct DrawItem { float order; float dist; int idx; int kind; };

static void drawSpriteM(const M2 &m, int id, float sx, float sy, float r, float g, float b, float a, float camX, float camY, float ppu) {
    if (id < 0 || id >= (int)g_sprites.size()) return;
    const SpriteDef &s = g_sprites[id];
    PVtx v[4];
    for (int k = 0; k < 4; k++) {
        float wx, wy; mapp(m, s.pos[k * 2] * sx, s.pos[k * 2 + 1] * sy, wx, wy);
        v[k].x = SCREEN_W * 0.5f + (wx - camX) * ppu; v[k].y = SCREEN_H * 0.5f - (wy - camY) * ppu;
        v[k].u = s.uv[k * 2]; v[k].v = s.uv[k * 2 + 1];
    }
    plat_draw_quad(g_texAtlas, v, r, g, b, a);
}

static float hexv(const char *p) { int v = 0; for (int i = 0; i < 2; i++) { char c = p[i]; v = v * 16 + (c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0'); } return v / 255.0f; }

static void drawText(const M2 &m, const TextC &t, float alpha, float camX, float camY, float ppu) {
    // layout lines
    std::vector<std::string> L; std::string cur;
    for (char c : t.text) { if (c == '\n') { L.push_back(cur); cur.clear(); } else cur += c; }
    L.push_back(cur);
    float lh = (g_fontLineHeight + t.lineSpacing) * t.sy;
    auto lineWidth = [&](const std::string &s) {
        float w = 0;
        for (size_t i = 0; i < s.size(); i++) {
            if (t.inl && s[i] == '^' && i + 1 < s.size() && (s[i + 1] == 'C' || s[i + 1] == 'c')) { i += 9; continue; }
            unsigned char ch = (unsigned char)s[i]; if (!g_font[ch].valid) ch = ' ';
            w += (g_font[ch].adv + t.spacing) * t.sx;
        }
        return w;
    };
    float textHeight = -lh * L.size();
    int ax = t.anchor % 3, ay = t.anchor / 3; // 0 upper,1 middle,2 lower (tk2dTextGeomGen)
    float tex = 0.01f;
    float yA = ay == 0 ? -lh : (ay == 1 ? floorf(((-textHeight) / 2 - lh) / (tex * t.sy)) * (tex * t.sy) : -textHeight - lh);
    float r = t.r, g = t.g, b = t.b, a = t.a;
    for (size_t li = 0; li < L.size(); li++) {
        const std::string &s = L[li];
        float w = lineWidth(s);
        float x = ax == 0 ? 0 : (ax == 1 ? floorf((-w / 2) / (tex * t.sx)) * (tex * t.sx) : -w);
        float y = yA - li * lh;
        for (size_t i = 0; i < s.size(); i++) {
            if (t.inl && s[i] == '^' && i + 9 < s.size() + 1 && (s[i + 1] == 'C' || s[i + 1] == 'c') && i + 9 < s.size() + 1) {
                r = t.r * hexv(&s[i + 2]); g = t.g * hexv(&s[i + 4]); b = t.b * hexv(&s[i + 6]); a = t.a * hexv(&s[i + 8]); i += 9; continue;
            }
            unsigned char ch = (unsigned char)s[i]; if (!g_font[ch].valid) ch = ' ';
            const FontChar &f = g_font[ch];
            float lx[4] = { x + f.p0x * t.sx, x + f.p1x * t.sx, x + f.p0x * t.sx, x + f.p1x * t.sx };
            float ly[4] = { y + f.p0y * t.sy, y + f.p0y * t.sy, y + f.p1y * t.sy, y + f.p1y * t.sy };
            float uu[4], vv[4];
            if (f.flipped) { uu[0] = f.u1; vv[0] = f.v1; uu[1] = f.u1; vv[1] = f.v0; uu[2] = f.u0; vv[2] = f.v1; uu[3] = f.u0; vv[3] = f.v0; }
            else { uu[0] = f.u0; vv[0] = f.v0; uu[1] = f.u1; vv[1] = f.v0; uu[2] = f.u0; vv[2] = f.v1; uu[3] = f.u1; vv[3] = f.v1; }
            PVtx v[4];
            for (int k = 0; k < 4; k++) {
                float wx, wy; mapp(m, lx[k], ly[k], wx, wy);
                v[k].x = SCREEN_W * 0.5f + (wx - camX) * ppu; v[k].y = SCREEN_H * 0.5f - (wy - camY) * ppu;
                v[k].u = uu[k]; v[k].v = vv[k];
            }
            if (f.p1x != f.p0x) plat_draw_quad(g_texFont, v, r, g, b, a * alpha);
            x += (f.adv + t.spacing) * t.sx;
        }
    }
}

// procedural replacements for the Mecanim UI animations
static M2 uiAnim(int i, float &alpha) {
    Node &n = N[i]; alpha = 1;
    M2 m = n.m;
    if (n.animT < 0) return m;
    float t = (float)(g_sceneRealT - n.animT);
    float s = 1, dy = 0;
    const std::string &a = n.anim;
    if (a == "Goal") {
        s = t < 0.15f ? t / 0.15f * 1.25f : (t < 0.3f ? 1.25f - (t - 0.15f) / 0.15f * 0.25f : (t < 1.25f ? 1 : fmaxf(0, 1 - (t - 1.25f) / 0.2f)));
    } else if (a == "OOB" || a == "Wins" || a == "Flawless" || a == "Check") {
        s = t < 0.15f ? t / 0.15f * 1.25f : (t < 0.3f ? 1.25f - (t - 0.15f) / 0.15f * 0.25f : 1);
    } else if (a == "Ready") {
        s = 1 + 0.06f * sinf(t * 6);
    } else if (a == "Info") {
        alpha = t < 0.25f ? t / 0.25f : (t < 2.6f ? 1 : 1 - (t - 2.6f) / 0.4f);
        dy = t < 0.25f ? (1 - t / 0.25f) * -0.3f : 0;
    } else if (a == "Guide") {
        alpha = t < 0.25f ? t / 0.25f : 1;
        dy = t < 0.25f ? (1 - t / 0.25f) * -0.3f : 0;
    } else if (a == "Arrow") {
        dy = 0.12f * sinf(t * 8);
    } else if (a == "Buttons") {
        dy = t < 0.5f ? -(1 - t / 0.5f) * (1 - t / 0.5f) * 3 : 0;
    } else return m;
    if (alpha < 0) alpha = 0; if (alpha > 1) alpha = 1;
    // scale around node origin
    M2 sc = { s, 0, 0, s, 0, dy };
    return mmul(m, sc);
}

static void collect(std::vector<DrawItem> &items, bool gui, float camX, float camY) {
    for (size_t i = 0; i < N.size(); i++) {
        Node &n = N[i];
        if (!(n.hasSprite || n.hasText)) continue;
        if ((n.layer == 5) != gui) continue;
        if (!activeInHier((int)i)) continue;
        float cz = n.wz + 10.0f; // both cameras sit at z=-10, near 0.3 / far 1000
        if (cz < 0.3f || cz > 1000.0f) continue;
        float cx = n.m.x, cy = n.m.y;
        float dist = (cx - camX) * (cx - camX) + (cy - camY) * (cy - camY) + 100.0f;
        items.push_back({ (float)(n.hasSprite ? n.spr.order : n.txt.order), dist, (int)i, n.hasSprite ? 0 : 1 });
    }
    std::stable_sort(items.begin(), items.end(), [](const DrawItem &a, const DrawItem &b) {
        if (a.order != b.order) return a.order < b.order;
        if (fabsf(a.dist - b.dist) > 1e-4f) return a.dist > b.dist;
        return a.idx < b.idx;
    });
}

static void drawRain(float camX, float camY, float ppu) {
    if (g_rainNode < 0 || !activeInHier(g_rainNode)) return;
    float t = (float)g_scaledTime;
    for (int k = 0; k < 140; k++) {
        float seed = k * 12.9898f;
        float fx = fmodf(sinf(seed) * 43758.5453f, 1.0f); if (fx < 0) fx += 1;
        float sp = 9 + fmodf(fabsf(cosf(seed) * 9123.1f), 5.0f);
        float x = camX - 9 + fx * 18;
        float y = 10.7f - fmodf(t * sp + fx * 17, 11.3f);
        float sx = SCREEN_W * 0.5f + (x - camX) * ppu, sy = SCREEN_H * 0.5f - (y - camY) * ppu;
        plat_draw_rect(sx, sy, 2, 10, 0.85f, 0.95f, 1.0f, 0.55f);
    }
}

static void renderScene() {
    updateTransforms();
    float ppu = (SCREEN_H * 0.5f) / g_cam.ortho;
    plat_begin_frame(0.62f, 0.88f, 0.89f);
    std::vector<DrawItem> items;
    collect(items, false, g_cam.x, g_cam.y);
    bool rainDrawn = false;
    for (auto &it : items) {
        Node &n = N[it.idx];
        if (!rainDrawn && it.order > -1) { drawRain(g_cam.x, g_cam.y, ppu); rainDrawn = true; }
        if (it.kind == 0) drawSpriteM(n.m, n.spr.id, n.spr.sx, n.spr.sy, n.spr.r, n.spr.g, n.spr.b, n.spr.a, g_cam.x, g_cam.y, ppu);
        else drawText(n.m, n.txt, 1, g_cam.x, g_cam.y, ppu);
    }
    if (!rainDrawn) drawRain(g_cam.x, g_cam.y, ppu);
    if (g_scene == 1) {
        items.clear();
        float gppu = (SCREEN_H * 0.5f) / g_guiOrtho;
        collect(items, true, 0, g_guiY);
        for (auto &it : items) {
            Node &n = N[it.idx];
            // find animated ancestor (UI animations apply to subtree)
            float alpha = 1; M2 m = n.m;
            int a = it.idx; while (a >= 0 && N[a].anim.empty()) a = N[a].parent;
            if (a >= 0 && N[a].animT >= 0) {
                M2 am = uiAnim(a, alpha);
                // m = am * inv(N[a].m) * n.m
                M2 &pm = N[a].m; float det = pm.a * pm.d - pm.b * pm.c;
                if (fabsf(det) > 1e-9f) {
                    M2 inv = { pm.d / det, -pm.b / det, -pm.c / det, pm.a / det, (pm.c * pm.y - pm.d * pm.x) / det, (pm.b * pm.x - pm.a * pm.y) / det };
                    m = mmul(am, mmul(inv, n.m));
                }
            }
            if (it.kind == 0) drawSpriteM(m, n.spr.id, n.spr.sx, n.spr.sy, n.spr.r, n.spr.g, n.spr.b, n.spr.a * alpha, 0, g_guiY, gppu);
            else drawText(m, n.txt, alpha, 0, g_guiY, gppu);
        }
        if (P("GameOver") == 1 && g_continueSet) {
            TextC t = { 4, 3.4f, 3.4f, 1, 1, 1, 1, 1, 0.02f, 0, 0, "CROSS: REMATCH    CIRCLE: MENU" };
            drawText(trs(0, -2.15f, 0, 1, 1), t, 1, 0, g_guiY, gppu);
        }
        if (g_paused) {
            plat_draw_rect(0, 0, SCREEN_W, SCREEN_H, 0, 0, 0, 0.45f);
            TextC t = { 4, 7, 7, 1, 1, 1, 1, 1, 0.02f, 0, 0, "PAUSED\n\n^C75bff0FFSTART: RESUME\n^Cff6c50FFSELECT: MENU" };
            M2 m = trs(0, g_guiY + 0.5f, 0, 1, 1);
            drawText(m, t, 1, 0, g_guiY, gppu);
        }
    }
}

static void renderMenu() {
    updateTransforms();
    float ppu = (SCREEN_H * 0.5f) / g_cam.ortho;
    plat_begin_frame(0.62f, 0.88f, 0.89f);
    std::vector<DrawItem> items;
    collect(items, false, g_cam.x, g_cam.y);
    for (auto &it : items) {
        Node &n = N[it.idx];
        if (it.kind == 0) drawSpriteM(n.m, n.spr.id, n.spr.sx, n.spr.sy, n.spr.r, n.spr.g, n.spr.b, n.spr.a, g_cam.x, g_cam.y, ppu);
    }
    float gppu = (SCREEN_H * 0.5f) / 4.88f, gy = 1.76f;
    float t = g_menu.t;
    float ts = 4.6f + 0.12f * sinf(t * 2.2f);
    drawSpriteM(trs(0, 5.0f, 2 * sinf(t * 1.3f), 1, 1), g_spriteByName["title"], ts, ts, 1, 1, 1, 1, 0, gy, gppu);
    struct B { const char *up, *down; float x, y, s; } btns[5] = {
        { "buttonStart1", "buttonStart1Pressed", -2.3f, 1.95f, 4.3f }, { "buttonStart2", "buttonStart2Pressed", 2.3f, 1.95f, 4.3f },
        { P("Endless") ? "buttonEndlessOn" : "buttonEndlessOff", P("Endless") ? "buttonEndlessOnPressed" : "buttonEndlessOffPressed", 0, -0.35f, 4.0f },
        { g_musicOn ? "buttonMusicOn" : "buttonMusicOff", g_musicOn ? "buttonMusicOnPressed" : "buttonMusicOffPressed", -2.3f, -1.75f, 4.0f },
        { g_sfxOn ? "buttonSFXOn" : "buttonSFXOff", g_sfxOn ? "buttonSFXOnPressed" : "buttonSFXOffPressed", 2.3f, -1.75f, 4.0f } };
    for (int k = 0; k < 5; k++) {
        bool sel = g_menu.sel == k;
        float s = btns[k].s * (sel ? 1.07f + 0.03f * sinf(t * 7) : 1.0f);
        drawSpriteM(trs(btns[k].x, btns[k].y, 0, 1, 1), g_spriteByName[sel ? btns[k].down : btns[k].up], s, s, 1, 1, 1, 1, 0, gy, gppu);
    }
    {
        TextC lv = { 4, 2.8f, 2.8f, 1, 1, 1, 1, 1, 0, 0, 0, P("AIGod") == 2 ? "CPU: ^Cff4545FFNIGHTMARE" : P("AIGod") ? "CPU: ^Cffd84aFFGODLIKE" : "CPU: NORMAL" };
        drawText(trs(-2.3f, 3.85f, 0, 1, 1), lv, 1, 0, gy, gppu);
    }
    TextC tx = { 7, 3.2f, 3.2f, 1, 1, 1, 1, 1, 0.02f, 0, 0, "^Cff6c50FFP1 (LEFT): UP   ^C75bff0FFP2 (RIGHT): TRIANGLE   ^CFFFFFFFFSQUARE: CPU LEVEL" };
    drawText(trs(0, -3.0f, 0, 1, 1), tx, 1, 0, gy, gppu);
}

// ---------------------------------------------------------------- per-frame logic
static uint32_t g_prevBtns = 0;
static bool g_keyHeld[2];

// Godlike CPU: reads ball position/velocity every physics step and times its
// kicks and hops instead of pressing at random. Controls the right team (faces left).
static void godAI(Player &pl) {
    if (pl.root < 0 || !N[pl.torso].body) return;
    b2Body *tb = N[pl.torso].body;
    if (g_ball.kinematic || g_ball.phys < 0 || !N[g_ball.phys].body) { releaseKey(pl); return; }
    b2Vec2 bp = N[g_ball.phys].body->GetPosition(), bv = N[g_ball.phys].body->GetLinearVelocity();
    b2Vec2 tp = tb->GetPosition();
    float ang = tb->GetAngle(); ang = remainderf(ang, 2 * 3.14159265f);
    float px = bp.x + bv.x * GP(5, 0.12f), py = bp.y + bv.y * GP(5, 0.12f);   // where the ball will be
    float dx = px - tp.x, dy = py - tp.y;
    bool kickZone = dx > GP(0, -1.6f) && dx < GP(1, 0.4f) && dy < 2.0f && dy > -1.4f;
    bool want = kickZone;
    if (!pl.isG) {
        if (!kickZone && pl.grounded && fabsf(dx) > 0.9f)
            want = (dx < 0 && ang > -0.5f) || (dx > 0 && ang < 0.5f);   // hop toward the ball
        if (dx >= 0.4f && dx < 1.3f && dy < 1.6f) want = true;          // ball behind: flip over it
        if (++pl.aiIdle > GP(2, 35)) want = true;                               // never stand still
    } else {
        bool incoming = bv.x > 0.8f && px > tp.x - 3.0f;
        if (incoming && dy > -0.6f && dy < 2.8f && fabsf(dx) < 1.9f) want = true; // jump to block
    }
    if (want) pl.aiIdle = 0;
    if (pl.aiCool > 0) { pl.aiCool--; releaseKey(pl); return; }
    if (want) {
        pressKey(pl);
        if (++pl.aiHold >= GP(3, 3)) { releaseKey(pl); pl.aiHold = 0; pl.aiCool = (int)GP(4, 1); }
    } else if (pl.aiHold > 0 || !pl.released) { releaseKey(pl); pl.aiHold = 0; }
}

// Simulate a short free flight using the active ball's gravity and drag.
static void nightmareAI(Player &pl) {
    b2Body *ball = g_ball.phys < 0 ? nullptr : N[g_ball.phys].body;
    if (!ball || g_ball.kinematic || g_timeScale == 0.1f) {
        releaseKey(pl);
        pl.aiHold = pl.aiCool = 0;
        return;
    }
    b2Body *body = N[pl.torso].body;
    if (!body) return;
    const int lead[] = {7, 4, 10};
    b2Vec2 pos = ball->GetPosition(), v = ball->GetLinearVelocity();
    b2Vec2 target = body->GetPosition();
    bool strike = false;
    for (int i = 0; i <= lead[tactics.choice] + (pl.isG ? 4 : 0); ++i) {
        b2Vec2 d = pos - target;
        if (d.x > -1.24f && d.x < 0.34f && d.y > -1.5f && d.y < 1.65f &&
            (!pl.isG || d.y > -0.5f || d.x > -0.8f)) strike = true;
        v += (g_fixedDT * ball->GetGravityScale()) * g_world->GetGravity();
        v *= 1.f / (1.f + g_fixedDT * ball->GetLinearDamping());
        pos += g_fixedDT * v;
        target += g_fixedDT * body->GetLinearVelocity();
    }
    // Nightmare can steer and regain balance. Limit acceleration so hits
    // still knock players over, and leave the ball entirely to Box2D.
    float home = pl.isG ? 3.55f : std::max(-3.2f, std::min(2.6f, pos.x + 0.62f));
    float speed = std::clamp(7.f * (home - body->GetPosition().x), -6.f, 6.f);
    float accel = std::clamp(12.f * (speed - body->GetLinearVelocity().x), -38.f, 38.f);
    body->ApplyForceToCenter(b2Vec2(body->GetMass() * accel, 0), true);
    float angle = remainderf(body->GetAngle(), 2 * 3.14159265f);
    body->ApplyTorque(body->GetInertia() * (-90.f * angle - 14.f * body->GetAngularVelocity()), true);
    float dx = pos.x - target.x;
    float tilt = sinf(body->GetAngle());
    bool chase = !pl.isG && pl.grounded && pos.y > target.y + 0.6f &&
        ((dx < -1 && tilt > -0.12f) || (dx > 0.45f && tilt < 0));
    bool block = pl.isG && v.x > 0 && dx > -1.2f && dx < 1.2f && pos.y > target.y;
    if (pl.aiCool > 0) { --pl.aiCool; releaseKey(pl); return; }
    if (strike || block || chase || (pl.aiHold && pl.aiHold < 3)) {
        pressKey(pl);
        if (++pl.aiHold >= 5) { pl.aiHold = 0; pl.aiCool = 2; }
    } else { releaseKey(pl); pl.aiHold = 0; }
}

static void fixedUpdateMain() {
    // InputReceiver.FixedUpdate (AI)
    Player &p2 = g_pl[0], &p2g = g_pl[1];
    if (p2.isAI && P("P2Ready") == 1) {
        if (P("AIGod") == 2) { nightmareAI(p2); nightmareAI(p2g); }
        else if (P("AIGod") == 1) { godAI(p2); godAI(p2g); }
        else {
            if ((p2.aiTriggered || p2g.aiTriggered || rnd() < 0.02f) && rnd() < 0.4f) { pressKey(p2); pressKey(p2g); }
            else if (rnd() < 0.05f) { releaseKey(p2); releaseKey(p2g); }
            if (rnd() < 0.01f) { releaseKey(p2); releaseKey(p2g); }
        }
    }
    for (auto &p : g_pl) playerFixedUpdate(p);
    ballFixedUpdate();
    // Continue.FixedUpdate
    if (P("Endless") != 1 && P("GameOver") == 1 && P("Continued") != 1) {
        if (!g_continueSet) {
            if (P("P1Score") < P("P2Score")) { setActive(g_redWins, true); startAnim(find("RedWins", g_redWins)); AM_PlaySound(18); }
            else { setActive(g_blueWins, true); startAnim(find("BlueWins", g_blueWins)); AM_PlaySound(17); }
            if (P("P1Score") == 0 || P("P2Score") == 0) { AM_PlaySoundDelayed(21, 1.2f); setActive(g_flawless, true); startAnim(g_flawless); }
            // Continue snaps to (0,3) world before the win balls are created
            N[g_continue].py = 3 - g_guiY; N[g_continue].pz = 1;
            setActive(g_winBalls, true);
            for (int c : N[g_winBalls].children) if (N[c].body) {
                b2Body *b = N[c].body;
                b->SetTransform(b->GetPosition() + b2Vec2(rndRange(-1, 1), rndRange(-2, 12)), rndRange(0, 360) * DEG);
                b->ApplyLinearImpulseToCenter(b2Vec2(rndRange(-1, 1), 0), true);
            }
        }
        g_continueSet = true;
        N[g_continue].py = lerpf(N[g_continue].py, 3 - g_guiY, 200 * g_fixedDT); N[g_continue].pz = 1;
    }
    // BallWin.FixedUpdate
    if (g_winBalls >= 0 && activeInHier(g_winBalls))
        for (int c : N[g_winBalls].children) if (N[c].body) { int gr = find("BallGraphic", c); if (gr >= 0) N[gr].rz += -N[c].body->GetLinearVelocity().x * 2 * g_timeScale; }

    syncKinematic();
    g_world->Step(g_fixedDT, 8, 8);
    processContacts();
}

static void updateMain(float dt, uint32_t btns, const PTouch &touch) {
    uint32_t pressed = btns & ~g_prevBtns;
    if (pressed & BTN_START) g_paused = !g_paused;
    if (g_paused) {
        if (pressed & BTN_SELECT) { g_paused = false; AM_PlaySound(15); loadLevel(0); }
        return;
    }
    if (pressed & BTN_SELECT) { AM_PlaySound(15); loadLevel(0); return; } // ResetButton
    // touch: UI buttons first, otherwise right half = blue (P1), left half = red (P2)
    static int prevTouchCount = 0;
    bool newTouch = touch.count > 0 && prevTouchCount == 0;
    prevTouchCount = touch.count;
    auto hitButton = [&](int node, float hw, float hh) {
        if (node < 0 || !activeInHier(node) || touch.count == 0) return false;
        float gppu = (SCREEN_H * 0.5f) / g_guiOrtho;
        float sx = SCREEN_W * 0.5f + N[node].wx * gppu, sy = SCREEN_H * 0.5f - (N[node].wy - g_guiY) * gppu;
        return fabsf(touch.x[0] - sx) < hw * gppu && fabsf(touch.y[0] - sy) < hh * gppu;
    };
    bool touchUI = false;
    if (P("GameOver") == 1 && g_continueSet) {
        if (hitButton(find("ButtonRematch", g_continue), 2.1f, 0.65f)) { touchUI = true; if (newTouch) pressed |= BTN_CROSS; }
        if (hitButton(find("ButtonMenu", g_continue), 2.1f, 0.65f)) { touchUI = true; if (newTouch) pressed |= BTN_CIRCLE; }
    }
    if (hitButton(g_resetBtn, 0.7f, 0.7f)) { touchUI = true; if (newTouch) { AM_PlaySound(15); loadLevel(0); return; } }
    bool tP1 = false, tP2 = false;
    if (!touchUI) for (int i = 0; i < touch.count; i++) { if (touch.x[i] >= SCREEN_W / 2) tP1 = true; else tP2 = true; }
    bool k2 = (btns & BTN_UP) || tP2;        // player 1 = left team
    bool k1 = (btns & BTN_TRIANGLE) || tP1;  // player 2 = right team
    // InputReceiver.Update
    if (g_pl[0].isAI) {} else if (k1) { pressKey(g_pl[0]); pressKey(g_pl[1]); }
    else if (g_keyHeld[0]) { releaseKey(g_pl[0]); releaseKey(g_pl[1]); }
    {
        if (k2) { pressKey(g_pl[2]); pressKey(g_pl[3]); }
        else if (g_keyHeld[1]) { releaseKey(g_pl[2]); releaseKey(g_pl[3]); }
    }
    g_keyHeld[0] = k1; g_keyHeld[1] = k2;
    // Game over buttons
    if (P("GameOver") == 1 && g_continueSet) {
        if (pressed & BTN_CROSS) { // Rematch
            AM_PlaySound(16);
            PS("GameOver", 0); PS("Continued", 0); PS("P1Score", 0); PS("P2Score", 0); PS("P1Starts", rndInt(0, 2));
            AM_PlaySound(8); PS("JustStarted", 1); loadLevel(1); return;
        }
        if (pressed & BTN_CIRCLE) { AM_PlaySound(16); loadLevel(0); return; }
    }

    // fixed steps (Unity: accumulate scaled time)
    static double acc = 0;
    acc += dt * g_timeScale;
    int steps = 0;
    while (acc >= g_fixedDT && steps < 5) { acc -= g_fixedDT; fixedUpdateMain(); steps++; if (g_pendingLoad) break; }
    if (steps == 5) acc = 0;
    float sdt = dt * g_timeScale;
    g_scaledTime += sdt;
    // coroutines
    for (size_t i = 0; i < g_timers.size();) {
        if (g_timers[i].at <= g_scaledTime) { auto f = g_timers[i].fn; g_timers.erase(g_timers.begin() + i); f(); }
        else i++;
    }
    // Button.Update (arrow -> check)
    for (int k = 0; k < 2; k++) {
        int b = g_btn[k]; if (b < 0) continue;
        int arrow = find("Arrow", b), check = find("Check", b);
        if (activeInHier(arrow) && N[arrow].active) {
            if ((P("P1Ready") == 1 && k == 0) || (P("P2Ready") == 1 && k == 1)) { setActive(arrow, false); setActive(check, true); startAnim(check); }
        }
        if (N[check].active && P("P1Ready") == 1 && P("P2Ready") == 1 && !g_checkHide[k]) {
            g_checkHide[k] = true;
            int gen = g_sceneGen;
            wait(1.0f, [gen, check] { if (gen == g_sceneGen) setActive(check, false); });
        }
    }
    for (int k = 0; k < 2; k++) if (g_btn[k] >= 0) { int a = find("Arrow", g_btn[k]); if (a >= 0 && N[a].animT < 0) startAnim(a); }
    // ResetButton.Update
    if (P("GameOver") == 1) N[g_resetBtn].py = lerpf(N[g_resetBtn].py, g_resetHideY, 50 * sdt);
    // BallIndicator.Update
    updateTransforms();
    {
        int bi = find("BallIndicator"); int ind = find("Indicator", bi);
        if (g_ball.phys >= 0) {
            float by = N[g_ball.phys].wy, bx = N[g_ball.phys].wx;
            if (by > 6.2f) { setActive(ind, true); N[bi].px = bx; } else setActive(ind, false);
        }
    }
    // CameraFollow.Update
    if (g_ball.phys >= 0) {
        float bx = N[g_ball.phys].wx;
        if (g_timeScale == 0.1f && P("GameOver") != 1) { g_cam.ortho = lerpf(g_cam.ortho, g_cam.oz - 0.7f, 20 * sdt); g_cam.x = lerpf(g_cam.x, bx / 4, 13 * sdt); }
        else if (P("GameOver") == 1) { g_cam.ortho = lerpf(g_cam.ortho, g_cam.oz, 10 * sdt); g_cam.x = lerpf(g_cam.x, bx / 7, 10 * sdt); }
        else { g_cam.ortho = lerpf(g_cam.ortho, g_cam.oz, 1 * sdt); g_cam.x = lerpf(g_cam.x, bx / 9, 10 * sdt); }
    }
}

static void updateMenu(float dt, uint32_t btns, const PTouch &touch) {
    uint32_t pressed = btns & ~g_prevBtns;
    g_menu.t += dt;
    int &s = g_menu.sel;
    int before = s;
    if (pressed & BTN_LEFT) { if (s == 1) s = 0; else if (s == 4) s = 3; }
    if (pressed & BTN_RIGHT) { if (s == 0) s = 1; else if (s == 3) s = 4; }
    if (pressed & BTN_DOWN) { if (s <= 1) s = 2; else if (s == 2) s = 3; else s = 0; }
    if (pressed & BTN_UP) { if (s <= 1) s = 3; else if (s == 2) s = 0; else s = 2; }
    if (s != before) AM_PlaySound(15);
    int activate = -1;
    if (pressed & (BTN_CROSS | BTN_START)) activate = s;
    if (pressed & BTN_SQUARE) { PS("AIGod", (P("AIGod") + 1) % 3); AM_PlaySound(16); }
    static int prevTouch = 0;
    if (touch.count > 0 && prevTouch == 0) {
        float gppu = (SCREEN_H * 0.5f) / 4.88f;
        float wx = (touch.x[0] - SCREEN_W * 0.5f) / gppu, wy = -(touch.y[0] - SCREEN_H * 0.5f) / gppu + 1.76f;
        if (wy > 0.3f && wy < 3.6f && fabsf(wx) < 4.2f) activate = wx < 0 ? 0 : 1;
        else if (wy > -0.95f && wy < 0.25f && fabsf(wx) < 2.2f) activate = 2;
        else if (wy > -2.35f && wy < -1.15f && fabsf(wx) < 4.4f) activate = wx < 0 ? 3 : 4;
        if (activate >= 0) s = activate;
    }
    prevTouch = touch.count;
    if (activate == 0 || activate == 1) {
        AM_PlaySound(16);
        PS("GameOver", 0); PS("Continued", 0); PS("P1Score", 0); PS("P2Score", 0); PS("P1Starts", rndInt(0, 2));
        PS("AI", activate == 0 ? 1 : 0);
        loadLevel(1); AM_PlaySound(8); PS("JustStarted", 1);
    } else if (activate == 2) { PS("Endless", P("Endless") ? 0 : 1); AM_PlaySound(16); }
    else if (activate == 3) { g_musicOn = !g_musicOn; AM_PlaySound(16); }
    else if (activate == 4) { g_sfxOn = !g_sfxOn; AM_PlaySound(16); }
}

// ---------------------------------------------------------------- public API
bool game_init() {
    if (!loadData()) { plat_log("data load failed"); return false; }
    tactics.load();
    AM_init();
    audio_set_master(1, 1);
    // AudioManager.Awake: title jingle + music after 1.2s
    audio_play(13, 1, 1); audio_play(6, g_musicVolume, 1, 1.2);
    menuStart();
    return true;
}

void game_frame(float dt, uint32_t btns, const PTouch &touch) {
    if (dt > 0.1f) dt = 0.1f;
    g_sceneRealT += dt;
    if (g_scene == 0) updateMenu(dt, btns, touch);
    else updateMain(dt, btns, touch);
    g_prevBtns = btns;
    if (g_pendingLoad) {
        g_pendingLoad = false;
        if (g_pendingScene == 0) menuStart();
        else { g_scene = 1; sceneStartMain(); }
        g_keyHeld[0] = g_keyHeld[1] = false;
    }
    if (!g_musicOn && audio_is_playing(6)) audio_set_volume(6, 0);
    AM_Update(dt);
}

void game_render() {
    if (g_scene == 0) renderMenu(); else renderScene();
    plat_end_frame();
}

// debug helpers for the desktop test harness
void game_debug(char *out, int n) {
    if (g_scene != 1) { snprintf(out, n, "menu"); return; }
    updateTransforms();
    auto &p1 = g_pl[0]; auto &p2 = g_pl[2];
    snprintf(out, n, "score %d-%d ball(%.2f,%.2f) kin=%d P1torso(%.2f,%.2f a=%.0f g=%d) P2torso(%.2f,%.2f a=%.0f g=%d) P1kick=%.0f ts=%.2f go=%d",
             P("P2Score"), P("P1Score"), g_ball.phys >= 0 ? N[g_ball.phys].wx : 0, g_ball.phys >= 0 ? N[g_ball.phys].wy : 0, (int)g_ball.kinematic,
             N[p1.torso].wx, N[p1.torso].wy, N[p1.torso].wrot, (int)p1.grounded, N[p2.torso].wx, N[p2.torso].wy, N[p2.torso].wrot, (int)p2.grounded,
             hingeOf(p1.legKick) ? hingeOf(p1.legKick)->GetJointAngle() / DEG : 0, g_timeScale, P("GameOver"));
}
int game_scene() { return g_scene; }
void game_debug_text() {
    plat_begin_frame(0.2f, 0.2f, 0.2f);
    TextC t = { 4, 5, 5, 1, 1, 1, 1, 1, 0.01f, 0, 0, "CONTROLS:\n^C75bff0FFBLUE TEAM" };
    drawText(trs(0, 1.76f, 0, 1, 1), t, 1, 0, 1.76f, 55.7f);
    plat_end_frame();
}
