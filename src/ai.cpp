#include "internal.h"
// Three lead times, with decaying goal rewards and occasional exploration.
#ifdef SOCCER_VITA
static const char *profilePath = "ux0:data/SOCP00001-ai.bin";
#else
static const char *profilePath = "SOCP00001-ai.bin";
#endif
struct Tactics {
    unsigned char version=2, rounds=0, choice=0, value[3]={128,128,128};
    bool writable=true;
    void load() {
        FILE *f=fopen(profilePath,"rb");
        if(!f) return;
        unsigned char raw[11];
        size_t n=fread(raw,1,sizeof raw,f);
        fclose(f);
        int start=0;
        if(n==6 && raw[0]==1) start=1;
        if(n==10 && !memcmp(raw,"SPAI",4) && raw[4]==2) start=5;
        if(!start || raw[start+1]>=3) {
            writable=false;
            plat_log("Unknown AI profile preserved");
            return;
        }
        rounds=raw[start]; choice=raw[start+1]; memcpy(value,raw+start+2,3);
    }
    void learn(bool scored) {
        value[choice] = (7 * value[choice] + (scored ? 255 : 0) + 4) / 8;
        ++rounds;
        choice = rounds % 7 == 0 ? (rounds / 7) % 3 :
            std::max_element(value, value + 3) - value;
        if(!writable) return;
        unsigned char data[10]={'S','P','A','I',version,rounds,choice,value[0],value[1],value[2]};
        FILE *f = fopen(profilePath, "wb");
        if (f) {
            bool ok = fwrite(data, sizeof data, 1, f) == 1;
            if (fclose(f) == 0 && ok) return;
        }
        plat_log("Nightmare progress is in memory only");
    }
} tactics;


// Godlike CPU: reads ball position/velocity every physics step and times its
// kicks and hops instead of pressing at random. Controls the right team (faces left).
void godAI(Player &pl) {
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
void nightmareAI(Player &pl) {
    b2Body *ball = g_ball.phys < 0 ? nullptr : N[g_ball.phys].body;
    if (!ball || g_ball.kinematic || g_timeScale == 0.1f) {
        releaseKey(pl);
        pl.aiHold = pl.aiCool = 0;
        return;
    }
    b2Body *body = N[pl.torso].body;
    if (!body) return;
    const int lead[] = {4, 2, 6};
    b2Vec2 pos = ball->GetPosition(), v = ball->GetLinearVelocity();
    b2Vec2 target = body->GetPosition();
    bool strike = false;
    for (int i = 0; i <= lead[tactics.choice] + (pl.isG ? 2 : 0); ++i) {
        b2Vec2 d = pos - target;
        if (d.x > -1.24f && d.x < 0.34f && d.y > -1.5f && d.y < 1.65f &&
            (!pl.isG || d.y > -0.5f || d.x > -0.8f)) strike = true;
        v += (g_fixedDT * ball->GetGravityScale()) * g_world->GetGravity();
        v *= 1.f / (1.f + g_fixedDT * ball->GetLinearDamping());
        pos += g_fixedDT * v;
        target += g_fixedDT * body->GetLinearVelocity();
    }
    // Horizontal pursuit only. No corrective torque.
    float home = pl.isG ? 3.55f : std::max(-3.2f, std::min(2.6f, pos.x + 0.62f));
    float speed = std::clamp(7.f * (home - body->GetPosition().x), -6.f, 6.f);
    float accel = std::clamp(12.f * (speed - body->GetLinearVelocity().x), -38.f, 38.f);
    body->ApplyForceToCenter(b2Vec2(body->GetMass() * accel, 0), true);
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


void loadAI(){ tactics.load(); }
void learnGoal(bool scored){ tactics.learn(scored); }
