#pragma once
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

inline const float DEG = 3.14159265358979f / 180.0f;

// ---------------------------------------------------------------- random
inline uint32_t g_rng = 0x12345678;
inline float rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return (g_rng & 0xFFFFFF) / 16777216.0f; }
inline float rndRange(float a, float b) { return a + (b - a) * rnd(); }
inline int rndInt(int a, int b) { int r = a + (int)(rnd() * (b - a)); return r >= b ? b - 1 : r; } // [a,b)

inline float GP(int i, float d) { static float v[8]; static bool init = false; if (!init) { init = true; for (int k = 0; k < 8; k++) { char n[8]; snprintf(n, 8, "GP%d", k); const char *e = getenv(n); v[k] = e ? atof(e) : -999; } } return v[i] == -999 ? d : v[i]; }
// ---------------------------------------------------------------- prefs
inline std::map<std::string, int> g_prefs;
inline int P(const char *k) { auto it = g_prefs.find(k); return it == g_prefs.end() ? 0 : it->second; }
inline void PS(const char *k, int v) { g_prefs[k] = v; }

// ---------------------------------------------------------------- math
struct M2 { float a, b, c, d, x, y; };
inline M2 mmul(const M2 &p, const M2 &q) {
    return { p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b, p.a * q.c + p.c * q.d, p.b * q.c + p.d * q.d,
             p.a * q.x + p.c * q.y + p.x, p.b * q.x + p.d * q.y + p.y };
}
inline M2 trs(float x, float y, float deg, float sx, float sy) {
    float c = cosf(deg * DEG), s = sinf(deg * DEG);
    return { c * sx, s * sx, -s * sy, c * sy, x, y };
}
inline void mapp(const M2 &m, float x, float y, float &ox, float &oy) { ox = m.a * x + m.c * y + m.x; oy = m.b * x + m.d * y + m.y; }
inline float lerpf(float a, float b, float t) { if (t > 1) t = 1; if (t < 0) t = 0; return a + (b - a) * t; }

// ---------------------------------------------------------------- data
struct SpriteDef { std::string name; float pos[8]; float uv[8]; };
struct FontChar { bool valid = false; float p0x, p0y, p1x, p1y, u0, v0, u1, v1, adv; int flipped; };
inline std::vector<SpriteDef> g_sprites;
inline std::map<std::string, int> g_spriteByName;
inline FontChar g_font[256];
inline float g_fontLineHeight = 0.14f;
inline uint32_t g_layerMatrix[32];
inline int g_texAtlas = -1, g_texFont = -1;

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

inline std::vector<Node> g_template;
inline std::vector<Node> N;     // live scene
inline int g_sceneGen = 0;

inline int find(const char *name, int from = -1) {
    if (from < 0) { for (size_t i = 0; i < N.size(); i++) if (N[i].name == name) return (int)i; return -1; }
    for (int c : N[from].children) if (N[c].name == name) return c;
    return -1;
}
inline int findPath(const char *path) { // "A/B/C"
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
inline bool activeInHier(int i) { while (i >= 0) { if (!N[i].active) return false; i = N[i].parent; } return true; }

// ---------------------------------------------------------------- loading

// ---------------------------------------------------------------- time (Unity semantics)
inline float g_timeScale = 0.85f, g_fixedDT = 0.017f;
inline double g_scaledTime = 0;
struct CoTimer { double at; std::function<void()> fn; };
inline std::vector<CoTimer> g_timers;
inline void wait(float secs, std::function<void()> fn) { g_timers.push_back({ g_scaledTime + secs, fn }); }

// ---------------------------------------------------------------- audio manager (AudioManager.cs)
inline int g_clipIds[32];
inline float g_musicVolume = 0.75f;
inline bool g_musicOn = true, g_sfxOn = true;
inline b2World *g_world = nullptr;
inline b2Body *g_ground = nullptr;
inline int g_nodeOfFixture(b2Fixture *f) { return (int)f->GetUserData().pointer - 1; }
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
inline Player g_pl[4];          // P1, P1G, P2, P2G
inline Player *plByRoot(int root) { for (auto &p : g_pl) if (p.root == root) return &p; return nullptr; }
inline Player *plOfNode(int i) { while (i >= 0) { if (Player *p = plByRoot(i)) return p; i = N[i].parent; } return nullptr; }

struct BallState {
    b2Vec2 anchor{0,0}; float still=0; int nudges=0;
    int root = -1, phys = -1, graphic = -1; bool kinematic = true;
    bool touchingP1 = false, touchingP2 = false, grounded = false, isAmerican = false;
    float alwaysMove = 0.5f, constantSpeed = 0.1f;

    int ready = -1, info = -1, modeFTF = -1, modeEndless = -1, oob = -1, spawn1 = -1, spawn2 = -1;
}; inline BallState g_ball;

struct Cam { float x = 0, y = 1.76f, ortho = 4.28f, oz = 4.28f; }; inline Cam g_cam;
inline float g_guiOrtho = 4.88f; inline float g_guiY = 1.76f;

inline bool g_goalOver[2];
inline int g_goalNodes[2] = { -1, -1 }; // Goal1, Goal2 (active set)
inline int g_goalText[2] = { -1, -1 };  // GoalRed, GoalBlue
inline int g_continue = -1, g_blueWins = -1, g_redWins = -1, g_winBalls = -1, g_flawless = -1;
inline bool g_continueSet = false;
inline int g_resetBtn = -1, g_buttonsRoot = -1;
inline float g_resetHideY = 0;
inline int g_btn[2] = { -1, -1 }; // Button1 (P1), Button2 (P2) containers
inline bool g_checkHideStarted = false; inline bool g_checkHide[2];
inline bool g_pendingLoad = false; inline int g_pendingScene = 0;
inline int g_scene = 0; // 0 menu, 1 game
inline bool g_paused = false;
inline double g_sceneRealT = 0;
inline int g_rainNode = -1;

inline void loadLevel(int scene) { g_pendingLoad = true; g_pendingScene = scene; }
struct PairKey { b2Fixture *a, *b; bool operator<(const PairKey &o) const { return a < o.a || (a == o.a && b < o.b); } };
inline std::set<PairKey> g_prevPairs;
struct MenuState { int sel = 1; float t = 0; }; inline MenuState g_menu;
inline uint32_t g_prevBtns = 0;
void AM_init();
void AM_PlaySound(int id);
void AM_PlaySoundDelayed(int id, float d);
void AM_PlayHop();
void AM_PlayBallSound(float vol);
void AM_PlayJumpSound(bool isG);
void AM_PlayWoosh();
void AM_Update(float dt);
void setActive(int i, bool a);
void updateTransforms();
void pressKey(Player &pl);
void releaseKey(Player &pl);
void sceneStartMain();
void updateMain(float dt, uint32_t btns, const PTouch &touch);
void godAI(Player &pl);
void nightmareAI(Player &pl);
void menuStart();
void updateMenu(float dt, uint32_t btns, const PTouch &touch);
void drawText(const M2 &m, const TextC &t, float alpha, float camX, float camY, float ppu);
void renderScene();
void renderMenu();
void loadAI();
void learnGoal(bool);
b2RevoluteJoint *hingeOf(int);
#ifdef SOCCER_VITA
#define SAVE "ux0:data/SOCP00001-"
#else
#define SAVE "SOCP00001-"
#endif
struct Season {
    int snow=1, target=1, streak=0, best=0;
    int red=0, blue=0, panel=0, row=0;
    bool tutorial=true, circle=false;
    void save();
    void load();
    void result(bool human);
    void reset(){red=blue=0;}
    bool done() const {return red>=target || blue>=target;}
};
inline Season season;
void snowReset();
void snowStep(float dt);
void snowRender(float ppu);
float snowDepth(float x);
void updateCheck(bool download=false);
std::string updateStatus();
bool updateOffered();
void dismissUpdate();

namespace keeperHUD {
constexpr int left=54, right=SCREEN_W-left, y=475;
inline bool hit(float x,float py,int center){
    return fabsf(x-center)<=38 && fabsf(py-y)<=40;
}
}
