#include "internal.h"
namespace {
constexpr int cells=80;
constexpr float turf=-.40f;
struct Flake { float x,y,vx,vy,size; };
struct Weather {
    float depth[cells]{},clock=0,wind=0,cool[4]{};
    Flake flakes[170]{};
    unsigned seed=91743;
    float roll(){seed=1664525*seed+1013904223; return (seed>>8)/16777216.f;}
    void spawn(Flake &f,bool initial) {
        f={20*roll()-10, initial?turf+10*roll():9.6f,wind, -1-roll(), 2+floorf(roll()*3)};
    }
} w;
int cell(float x){return std::clamp(int((x+10)*4),0,cells-1);}
}
void snowReset(){
    w=Weather{};
    for(auto &f:w.flakes) w.spawn(f,true);
}
float snowDepth(float x){return w.depth[cell(x)];}
void snowStep(float dt){
    if(!season.snow || P("GameOver"))return;
    w.clock=fmodf(w.clock+dt,32.f);
    bool storm=w.clock>18 && w.clock<27;
    w.wind=(storm?4.7f:1.1f)*sinf(w.clock*.82f);
    for(auto &f:w.flakes){
        f.vx+=dt*2*(w.wind+.48f*sinf(f.y*3+f.size)-f.vx);
        f.vy+=dt*3*(-.72f*f.size-(storm?2:0)-f.vy);
        f.x+=dt*f.vx; f.y+=dt*f.vy;
        if(f.x>10) f.x-=20;
        if(f.x< -10) f.x+=20;
        int i=cell(f.x);
        if(f.y<=turf+w.depth[i]){
            // Wind packs deeper ridges. Excess slides toward the lower neighbour.
            float cap=.115f+.255f*powf(.5f+.5f*cosf(i*.61f),3);
            float add=storm?.048f:.023f;
            if(i>0 && i<cells-1 && w.depth[i]>.06f+std::min(w.depth[i-1],w.depth[i+1]))
                i+=w.depth[i-1]<w.depth[i+1]?-1:1;
            w.depth[i]=std::min(.38f,w.depth[i]+add*std::max(0.f,1-w.depth[i]/cap));
            w.spawn(f,false);
        }
    }
    for(int k=0;k<4;k++){
        auto &p=g_pl[k]; w.cool[k]-=dt;
        if(!p.grounded || p.torso<0)continue;
        auto *b=N[p.torso].body;
        if(!b)continue;
        float &depth=w.depth[cell(b->GetPosition().x)];
        float vx=b->GetLinearVelocity().x;
        float drag=std::max(0.f,depth-.12f)*14;
        b->ApplyLinearImpulseToCenter({-b->GetMass()*vx*drag*dt,0},true);
        if(w.cool[k]<=0 && fabsf(vx)>.65f && w.roll()<dt*depth*4){
            b->ApplyAngularImpulse(b->GetInertia()*copysignf(3.4f,vx),true);
            w.cool[k]=2;
        }
        depth=std::max(0.f,depth-dt*.017f*fabsf(vx));
    }
}
void snowRender(float ppu){
    if(!season.snow)return;
#ifdef SOCCER_VITA
    extern void beginSnowBatch(),endSnowBatch();
    beginSnowBatch();
#endif
    auto X=[=](float x){return roundf(480+(x-g_cam.x)*ppu);};
    auto Y=[=](float y){return roundf(272-(y-g_cam.y)*ppu);};
    for(int i=0;i<cells;i++){
        float x=X(i*.25f-10),y=Y(turf+w.depth[i]);
        if(w.depth[i]>.005f && x>=-40 && x<960){
            float width=X((i+1)*.25f-10)-x;
            plat_draw_rect(x,y,width,Y(turf)-y+2,.77,.91,1,1);
            plat_draw_rect(x,y,width,2,1,1,1,1);
        }
    }
    for(auto f:w.flakes){
        float x=X(f.x),y=Y(f.y);
        if(x>=0 && x<960 && y>=0 && y<544)
            plat_draw_rect(x,y,f.size,f.size,1,1,1,.93);
    }
#ifdef SOCCER_VITA
    endSnowBatch();
#endif
}
