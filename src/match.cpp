#include "internal.h"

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

void updateTransforms();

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

b2RevoluteJoint *hingeOf(int node) {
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
void setActive(int i, bool a) {
    if (i < 0 || N[i].active == a) return;
    N[i].active = a;
    if (!g_world) return;
    if (a) { buildPhysics(i); }
    refilterSubtree(i);
}

// ---------------------------------------------------------------- transforms
void updateTransforms() {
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
    pl.buttonUp = pl.isG ? -1 : find("Up", btn); pl.buttonDown = pl.isG ? -1 : find("Down", btn);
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

void pressKey(Player &pl) {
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
void releaseKey(Player &pl) {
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
    N[b.phys].rb.ldrag *= 0.38f;
    if (P("Ball") == 2)
        for (auto &col : N[b.phys].cols) col.bounce = 0.89f;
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
            if (b2Body *bd = N[g_ball.phys].body) { bd->SetBullet(true); bd->SetType(b2_dynamicBody); refreshMass(N[g_ball.phys]); setMass(N[g_ball.phys], N[g_ball.phys].rb.mass); bd->SetAwake(true); }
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
        // Recover a ball pinned between two fallen players without awarding a goal.
        if((body->GetPosition()-b.anchor).LengthSquared()>.16f){
            b.anchor=body->GetPosition(); b.still=0; b.nudges=0;
        }else if(!P("Goaled") && !P("GameOver") && (b.still+=g_fixedDT)>3.4f){
            b.still=0;
            if(++b.nudges>2){loadLevel(1);return;}
            body->ApplyLinearImpulseToCenter(body->GetMass()*b2Vec2(b.anchor.x<0?1.6f:-1.6f,6.f),true);
        }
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
        if (season.snow && (N[a].tag=="Ground" || N[b].tag=="Ground")) {
            float depth=snowDepth((N[a].tag=="Ground"?c->GetFixtureB():c->GetFixtureA())->GetBody()->GetPosition().x);
            c->ResetFriction(); c->SetFriction(c->GetFriction() / (1+40*depth));
            if(a==g_ball.phys) { c->ResetRestitution(); c->SetRestitution(c->GetRestitution()*(1-.65f*depth)); }
        }
        if (a != g_ball.phys) return;
        if (N[b].tag == "P1" || N[b].tag == "P2") {
            c->SetFriction(0.17f);
            c->SetRestitution(g_ball.isAmerican ? .82f : .94f);
        }
    }
} ballContacts;

// ----- GoalParent.cs
static void doGoal(int gi) {
    if (rnd() < 0.15f && (P("P2Score") > 0 || P("P1Score") > 0)) AM_PlaySound(rndInt(22, 26));
    else AM_PlaySound(7);
    bool isP1G = gi == 0; // Goal1 is P1's goal
    if (isP1G) { PS("P2Score", P("P2Score") + 1); PS("P1Starts", 1); }
    else { PS("P1Score", P("P1Score") + 1); PS("P1Starts", 0); }
    if (g_pl[0].isAI && P("AIGod") == 2) learnGoal(!isP1G);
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

void sceneStartMain() {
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
    if(season.snow) PS("Ground",1);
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
    if(!P("Endless") && season.target>1){
        int score=findPath("GUICamera/Score");
        if(score>=0) N[score].py-=.30f;
    }
    // Button.Start
    g_btn[0] = findPath("GUICamera/OneButton/Button1"); g_btn[1] = findPath("GUICamera/OneButton/Button2");
    for (int k = 0; k < 2; k++) {
        int b = g_btn[k]; if (b < 0) continue;
        N[b].sx*=.55f; N[b].sy*=.55f;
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
            season.result(P("P2Score") > P("P1Score"));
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

void updateMain(float dt, uint32_t btns, const PTouch &touch) {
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
    bool leftKeeper=false,rightKeeper=false;
    if(!touchUI) for(int i=0;i<touch.count;i++){
        float x=touch.x[i],y=touch.y[i];
        if(keeperHUD::hit(x,y,keeperHUD::left)) leftKeeper=true;
        else if(keeperHUD::hit(x,y,keeperHUD::right)) rightKeeper=true;
        else if(x>=SCREEN_W/2) tP1=true;
        else tP2=true;
    }
    bool k2 = (btns & BTN_UP) || tP2;        // player 1 = left team
    bool k1 = (btns & BTN_TRIANGLE) || tP1;  // player 2 = right team
    auto control=[](Player &p,bool down){
        if(down)pressKey(p);
        else if(!p.released) releaseKey(p);
    };
    if(!g_pl[0].isAI){
        control(g_pl[0],k1);
        control(g_pl[1],k1 || rightKeeper || (btns & BTN_SQUARE));
    }
    control(g_pl[2],k2);
    control(g_pl[3],k2 || leftKeeper || (btns & BTN_LEFT));
    // Game over buttons
    if (P("GameOver") == 1 && g_continueSet) {
        if (pressed & BTN_CROSS) { // Rematch
            if(season.done()) season.reset();
            snowReset();
            AM_PlaySound(16);
            PS("GameOver", 0); PS("Continued", 0); PS("P1Score", 0); PS("P2Score", 0); PS("P1Starts", rndInt(0, 2));
            AM_PlaySound(8); PS("JustStarted", 1); loadLevel(1); return;
        }
        if (pressed & BTN_CIRCLE) { AM_PlaySound(16); loadLevel(0); return; }
    }

    snowStep(dt);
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

