#include "internal.h"
void game_seed(uint32_t s) { g_rng = s ? s : 1; }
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
void AM_init() {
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
void AM_PlaySound(int id) { if (g_sfxOn) audio_play(id, 1, 1); }
void AM_PlaySoundDelayed(int id, float d) { if (g_sfxOn) audio_play(id, 1, 1, d / (g_timeScale > 0 ? 1 : 1)); }
void AM_PlayHop() {
    if (!g_sfxOn) return;
    int n = rndInt(9, 13);
    int guard = 0;
    while (audio_is_playing(n) && guard++ < 20) {
        n = rndInt(1, 4);
        if (audio_is_playing(1) && audio_is_playing(2) && audio_is_playing(3) && audio_is_playing(4)) break;
    }
    audio_play(n, rndRange(0.4f, 0.5f), rndRange(0.9f, 1.1f));
}
void AM_PlayBallSound(float vol) {
    if (!g_sfxOn || audio_is_playing(1) || audio_is_playing(2) || audio_is_playing(3)) return;
    int n = rndInt(1, 4); float v = vol / 50.0f; if (v > 1) v = 1;
    audio_play(n, v, rndRange(0.9f, 1.1f));
}
void AM_PlayJumpSound(bool isG) {
    if (!g_sfxOn) return;
    if (isG) audio_play(0, rndRange(0.8f, 0.9f), rndRange(0.9f, 1.1f));
    else audio_play(0, rndRange(0.4f, 0.5f), rndRange(1.2f, 1.4f));
}
void AM_PlayWoosh() { if (g_sfxOn) audio_play(4, rndRange(0.3f, 0.4f), rndRange(0.9f, 1.1f)); }
void AM_Update(float dt) { // QuietMusic
    static const int loud[] = { 7, 5, 8, 13, 17, 18, 19, 20, 21, 22, 23, 24, 25 };
    bool any = false; for (int i : loud) if (audio_is_playing(i)) any = true;
    float mv = g_musicOn ? g_musicVolume : 0;
    if (any) audio_set_volume(6, mv * 0.9f);
    else audio_set_volume(6, lerpf(audio_get_volume(6), mv, 20 * dt));
}

// ---------------------------------------------------------------- physics
// ---------------------------------------------------------------- public API
bool game_init() {
    if (!loadData()) { plat_log("data load failed"); return false; }
    loadAI();
    season.load();updateCheck();
    AM_init();
    audio_set_master(1, 1);
    // AudioManager.Awake: title jingle + music after 1.2s
    audio_play(13, 1, 1); audio_play(6, g_musicVolume, 1, 1.2);
    menuStart();
    return true;
}

void game_frame(float dt, uint32_t btns, const PTouch &touch) {
    if(dt>.1f && dt<=.3f)dt=.1f;
    if(g_scene && dt>.3f){g_paused=true;g_prevBtns=btns;return;}
    if(!g_paused) g_sceneRealT += dt;
    if (g_scene == 0) updateMenu(dt, btns, touch);
    else updateMain(dt, btns, touch);
    g_prevBtns = btns;
    if (g_pendingLoad) {
        g_pendingLoad = false;
        if (g_pendingScene == 0) menuStart();
        else { g_scene = 1; sceneStartMain(); }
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
