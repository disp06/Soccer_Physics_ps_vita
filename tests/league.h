#include "internal.h"
#include <cassert>
static int league(int games){
    auto tick=[](unsigned buttons=0){game_frame(1.f/60,buttons,{});};
    tick(BTN_CROSS);tick(); // two players
    game_frame(1.f/60,0,PTouch{2,{54,906},{475,475}});
    assert(g_pl[0].released && !g_pl[1].released && g_pl[2].released && !g_pl[3].released);
    tick();
    assert(g_pl[1].released && g_pl[3].released);
    tick(BTN_LEFT);
    assert(g_pl[2].released && !g_pl[3].released && g_pl[3].isG);
    tick(BTN_SQUARE);
    assert(g_pl[0].released && !g_pl[1].released && g_pl[1].isG && g_pl[3].released);
    tick(BTN_UP|BTN_LEFT);tick(BTN_LEFT);
    assert(g_pl[2].released && !g_pl[3].released);
    tick();
    double old=g_scaledTime;
    game_frame(45,0,{});
    tick();
    assert(g_paused && old==g_scaledTime);
    tick(BTN_START);tick();tick(BTN_SELECT);tick();
    season.snow=getenv("DRY")?0:1;
    season.target=5;
    tick(BTN_SQUARE);tick();tick(BTN_SQUARE);tick();tick(BTN_LEFT);tick();
    int wins=0,blue=0,red=0;
    for(int i=0;i<games;i++){
        game_seed(7401+i);
        tick(BTN_CROSS);tick();
        assert(P("AI")==1 && P("AIGod")==2);
        for(int frame=0;frame<60*300 && !g_continueSet;frame++){
            tick(frame%37<9?BTN_UP:0);
            if(frame==240 && season.snow)assert(snowDepth(0)+snowDepth(1)+snowDepth(-1)>0);
        }
        if(!g_continueSet){fprintf(stderr,"Timeout in game %d\n",i+1);return 3;}
        int a=P("P1Score"),b=P("P2Score");
        assert(std::max(a,b)==5);
        wins+=a>b;blue+=a;red+=b;
        if(i==0 && getenv("WIN_SHOT")){for(int j=0;j<90;j++)tick();g_frameName=getenv("WIN_SHOT");game_render();}
        printf("game %d Nightmare %d baseline %d series %d-%d\n",i+1,a,b,season.blue,season.red);
    }
    printf("Nightmare wins %d/%d goals %d-%d\n",wins,games,blue,red);
    return 0;
}
