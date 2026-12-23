#include "internal.h"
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

void drawText(const M2 &m, const TextC &t, float alpha, float camX, float camY, float ppu) {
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

static void label(float y,const std::string &text,float size=3.2f){
    TextC t={4,size,size,1,1,1,1,1,.02f,0,0,text};
    drawText(trs(0,(272-y)/55.7f,0,1,1),t,1,0,0,55.7f);
}
static void keeperButton(int x,bool down){
    int y=keeperHUD::y;
    auto box=[&](int w,int h,int offset,float r,float g,float b){
        plat_draw_rect(x-w/2,y-h/2+offset,w,h,r,g,b,1);
    };
    box(56,58,0,.98f,.99f,1);
    box(52,54,0,.11f,.14f,.18f);
    box(48,50,0,.54f,.58f,.63f);
    int dy=down?3:-2;
    box(48,44,dy,.12f,down?.51f:.72f,.33f);
    for(int i=0;i<5;i++) box(4+4*i,2,dy-15+2*i,1,1,1);
    box(8,7,dy-4,1,1,1);
    TextC text={4,2.4f,2.4f,1,1,1,1,1,0,0,0,"GK"};
    drawText(trs((x-480)/55.7f,(272-y-dy-4)/55.7f,0,1,1),text,1,0,0,55.7f);
}
void renderScene() {
    updateTransforms();
    float ppu = (SCREEN_H * 0.5f) / g_cam.ortho;
    plat_begin_frame(0.62f, 0.88f, 0.89f);
    std::vector<DrawItem> items;
    collect(items, false, g_cam.x, g_cam.y);
    bool rainDrawn = false;
    for (auto &it : items) {
        Node &n = N[it.idx];
        if (!rainDrawn && it.order > -1) { snowRender(ppu); drawRain(g_cam.x, g_cam.y, ppu); rainDrawn = true; }
        if (it.kind == 0) drawSpriteM(n.m, n.spr.id, n.spr.sx, n.spr.sy, n.spr.r, n.spr.g, n.spr.b, n.spr.a, g_cam.x, g_cam.y, ppu);
        else drawText(n.m, n.txt, 1, g_cam.x, g_cam.y, ppu);
    }
    if(!rainDrawn)snowRender(ppu);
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
        keeperButton(keeperHUD::left,!g_pl[3].released);
        if(!g_pl[0].isAI)keeperButton(keeperHUD::right,!g_pl[1].released);
        if(!P("Endless") && season.target>1){
            char series[96];
            snprintf(series,sizeof series,"%s   RED %d - %d BLUE   FIRST TO %d",
                season.done()?"FINAL":"SERIES",season.red,season.blue,season.target);
            plat_draw_rect(323,2,314,21,.04,.14,.23,.84);
            label(8,series,1.89f);
        }
        if (P("GameOver") == 1 && g_continueSet) {
            TextC t = { 4, 3.4f, 3.4f, 1, 1, 1, 1, 1, 0.02f, 0, 0, season.circle?"CIRCLE: REMATCH    CROSS: MENU":"CROSS: REMATCH    CIRCLE: MENU" };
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

void renderMenu() {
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
    float ts = 4.05f + 0.09f * sinf(t * 2.2f);
    drawSpriteM(trs(0, 4.86f, 2 * sinf(t * 1.3f), 1, 1), g_spriteByName["title"], ts, ts, 1, 1, 1, 1, 0, gy, gppu);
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
    plat_draw_rect(0,0,960,34,.04,.19,.26,.95);
    label(9,"^Cff6755FFCHRISTMAS ^CFFFFFFFFEDITION   1.04",2.9f);
    plat_draw_rect(0,499,960,45,.04,.15,.23,.94);
    label(504,season.tutorial?"UP: RED TEAM    TRIANGLE: BLUE TEAM":"UP: RED    TRIANGLE: BLUE    KEEPERS: LEFT AND SQUARE",2.55f);
    label(525,"^Cffda68FFSELECT: SETTINGS     SQUARE: CPU LEVEL",2.55f);
    if(!season.panel)return;
    plat_draw_rect(0,0,960,544,0,.06,.12,.65);
    plat_draw_rect(145,78,670,388,.04,.14,.22,1);
    plat_draw_rect(145,78,670,5,.95,.32,.28,1);
    label(121,season.panel==1?"SETTINGS":"ABOUT   /   CHRISTMAS 1.04",4.4f);
    if(season.panel==1){
        std::string rows[]={season.snow?"SNOW ON":"SNOW OFF",season.target==1?"SINGLE MATCH":season.target==5?"FIRST TO 5 WINS":"FIRST TO 10 WINS","ABOUT / UPDATES"};
        for(int i=0;i<3;i++){
            int y=185+i*51;
            if(i==season.row)plat_draw_rect(223,y-21,514,42,.16,.41,.53,1);
            label(y,(i==season.row?"^Cffda68FF":"")+rows[i],3.7f);
        }
        char line[96];snprintf(line,sizeof line,"NIGHTMARE   STREAK %d   BEST %d",season.streak,season.best);
        label(365,line);
    }else{
        label(205,"SOCCER PHYSICS   /   PS VITA",3.6f);
        label(274,updateStatus(),3.4f);
        label(353,season.panel==3?"CONFIRM TO DOWNLOAD AND INSTALL":"CONFIRM TO CHECK FOR UPDATES",2.9f);
    }
    label(422,season.circle?"CIRCLE: SELECT    CROSS: BACK":"CROSS: SELECT    CIRCLE: BACK",2.8f);
}
