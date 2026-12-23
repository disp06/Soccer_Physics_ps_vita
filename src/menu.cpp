#include "internal.h"
void menuStart() {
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

void updateMenu(float dt, uint32_t btns, const PTouch &touch) {
    uint32_t pressed = btns & ~g_prevBtns;
    g_menu.t += dt;
    if(updateOffered() && season.panel!=3){season.panel=3;return;}
    if(season.panel){
        if(pressed & (BTN_CIRCLE|BTN_SELECT)){
            if(season.panel==3) dismissUpdate();
            season.panel=season.panel==2?1:0;return;
        }
        if(season.panel==1){
            if(pressed & BTN_UP) season.row=(season.row+2)%3;
            if(pressed & BTN_DOWN) season.row=(season.row+1)%3;
            if(pressed & (BTN_LEFT|BTN_RIGHT|BTN_CROSS)){
                if(season.row==0)season.snow^=1;
                if(season.row==1)season.target=season.target==1?5:season.target==5?10:1;
                if(season.row==2)season.panel=2;
                season.save();
            }
        }else if(pressed & BTN_CROSS){updateCheck(season.panel==3);season.panel=2;}
        return;
    }
    if(pressed & BTN_SELECT){season.panel=1;return;}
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
        season.reset();snowReset();season.tutorial=false;season.save();
        AM_PlaySound(16);
        PS("GameOver", 0); PS("Continued", 0); PS("P1Score", 0); PS("P2Score", 0); PS("P1Starts", rndInt(0, 2));
        PS("AI", activate == 0 ? 1 : 0);
        loadLevel(1); AM_PlaySound(8); PS("JustStarted", 1);
    } else if (activate == 2) { PS("Endless", P("Endless") ? 0 : 1); AM_PlaySound(16); }
    else if (activate == 3) { g_musicOn = !g_musicOn; AM_PlaySound(16); }
    else if (activate == 4) { g_sfxOn = !g_sfxOn; AM_PlaySound(16); }
}


void Season::save(){
    FILE *f=fopen(SAVE "season.txt","w");
    if(f){fprintf(f,"1 %d %d %d %d\n",snow,target,streak,best);fclose(f);}
}
void Season::load(){
    FILE *f=fopen(SAVE "season.txt","r");
    if(f){
        int a,b,c,d;
        if(fscanf(f,"1 %d %d %d %d",&a,&b,&c,&d)==4 && (a==0||a==1) &&
           (b==1||b==5||b==10) && c>=0 && d>=c && d<100000000){
            snow=a;target=b;streak=c;best=d;tutorial=false;
        }
        fclose(f);
    }
}
void Season::result(bool human){
    if(human) ++red; else ++blue;
    if(P("AI") && P("AIGod")==2){
        streak=human?streak+1:0;best=std::max(streak,best);save();
    }
}
#ifndef SOCCER_VITA
void updateCheck(bool){}
bool updateOffered(){return false;}
std::string updateStatus(){return "VITA ONLY";}
#endif
#ifndef SOCCER_VITA
void dismissUpdate(){}
#endif
