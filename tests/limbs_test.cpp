// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The severed limbs on synthetic peds (no game data): nLimbs::CreateLimbs from cPed::CutPedInHalf, cSegregatedLimb's
// flight, landing and life, and the +0x338 bits the cut leaves on the ped.
#define SDL_MAIN_HANDLED
#include "damage.h"
#include "game.h"
#include "random.h"
#include <SDL.h>
#include <cmath>
#include <cstdio>

struct PlayerTestAccess {
    static void setUpperAnim(Player& p, int anim) { p.animUpper_ = anim; }
};

static int failures;
static void check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}

static const int32_t origin[3] = {-2475 * 4096, -1475 * 4096, 0};

static void reset(Game& g) {
    g.peds.clear();
    g.peds.limbs.limbs.clear();
    g.cars.clear();
    g.playerCar = -1;
    g.player = Player{};
    g.player.health = 127;
    g.player.dead = false;
    std::copy(origin, origin + 3, g.player.pos);
    const int32_t eye[3] = {origin[0], origin[1] - 10 * 4096, origin[2] + 4096};
    g.view.set(eye, 0x8000, 0, 640, 480);   // looking away: no sprite is seen
}

static Pedestrians::Ped& addPed(Game& g, uint32_t uid) {
    Pedestrians::Ped p;
    p.uid = uid;
    p.type = 1;
    p.body.playerControlled = false;
    p.body.health = 127;
    p.body.palUpper = 9;
    std::copy(origin, origin + 3, p.body.pos);
    g.peds.peds.push_back(std::move(p));
    return g.peds.peds.back();
}

static int32_t shared(int32_t r, int32_t half) { return (int32_t)((uint32_t)(r * half) >> 12); }

int main() {
    SDL_Init(0);
    Game& g = TheGame();

    {   // nLimbs::CreateLimbs: two arms 4 units up, each with half the direction, 1 up, and a Rand32Critical(0x5000)
        // share of the direction turned a quarter, to either side
        reset(g);
        Pedestrians::Ped& p = addPed(g, 1);
        const int16_t north[3] = {0, 0x1000, 0};
        RandInit(5);
        const int32_t r1 = (int16_t)Rand32Critical(0x5000), r2 = (int16_t)Rand32Critical(0x5000);
        RandInit(5);
        check(g.peds.limbs.create(p.body, 1, 1, p.body.pos, north), "the arms are made");
        const auto& l = g.peds.limbs.limbs;
        check(l.size() == 2, "two arms");
        if (l.size() == 2) {
            check(l[0].part == 1 && !l[0].side && l[1].part == 1 && l[1].side, "arm, side 0 then side 1");
            check(l[0].sprite == 0x17 && l[0].colour == 9 && l[0].life == 0x1E && l[0].ped == 1, "an arm's sprite, colour and life");
            check(l[0].pos[0] == origin[0] && l[0].pos[1] == origin[1] && l[0].pos[2] == 0x4000, "from 4 units up");
            check(l[0].vel[0] == (int16_t)shared(r1, 0x800) && l[0].vel[1] == 0x800 && l[0].vel[2] == 0x1000,
                  "the first arm: half the direction, its share to +x, 1 up");
            check(l[1].vel[0] == (int16_t)-shared(r2, 0x800) && l[1].vel[1] == 0x800, "the second arm to -x");
            check(l[0].vel[0] > 0, "(the share is positive)");
        }
        // the legs, 1 unit up; a direction 1 down gives no climb, which the limb turns into a fall of 0x333
        const int16_t down[3] = {0x1000, 0, -0x2000};
        check(g.peds.limbs.create(p.body, 1, 2, p.body.pos, down) && l.size() == 4, "the legs are made");
        check(l[2].part == 2 && l[2].sprite == 0x16 && l[2].pos[2] == 0x1000 && l[2].vel[2] == -0x333,
              "a leg from 1 unit up, its small climb pushed down to -0x333");
        check(l[2].vel[0] == 0x800, "half the x direction (the turn is along -y)");
        // the pool of 20: a create needs two free
        g.peds.limbs.limbs.resize(18);
        check(g.peds.limbs.create(p.body, 1, 1, p.body.pos, north) && l.size() == 20, "18 used: two more");
        g.peds.limbs.limbs.resize(19);
        check(!g.peds.limbs.create(p.body, 1, 1, p.body.pos, north) && l.size() == 19, "19 used: no more limbs");
    }

    {   // cSegregatedLimb::Process: the flight, the landing at 0x333 and the life by the ped's body
        reset(g);
        Pedestrians::Ped& p = addPed(g, 2);
        p.body.setHealth(0);
        const int16_t north[3] = {0, 0x1000, 0};
        RandInit(9);
        g.peds.limbs.create(p.body, 2, 1, p.body.pos, north);
        g.peds.limbs.limbs.resize(1);
        Limbs::Limb& l = g.peds.limbs.limbs[0];
        const int16_t vx = l.vel[0];
        g.frame = 0;
        g.peds.limbs.process(g);
        const int32_t fx = (int32_t)(((int64_t)vx * 0xE66) >> 12);
        check(l.vel[0] == fx && l.vel[1] == 0x733 && l.vel[2] == 0xCCD, "a frame slows x and y by 0xE66 and drops z by 0x333");
        check(l.pos[0] == origin[0] + fx && l.pos[1] == origin[1] + 0x733 && l.pos[2] == 0x4000 + 0xCCD,
              "and moves by the new velocity");
        int frames = 1;
        const int emitters = TheParticles().emitterCount();
        while (l.pos[2] != 0x333 && frames < 100) { g.peds.limbs.process(g); ++frames; }
        check(frames == 13 && l.pos[2] == 0x333, "it lands at 0x333 on its 13th frame");
        check(TheParticles().emitterCount() == emitters,
              "the landing adds no emitter: the original's splat (pool 6) draws nothing");
        const int32_t x = l.pos[0], y = l.pos[1];
        for (int i = 0; i < 200; ++i) { ++g.frame; g.peds.limbs.process(g); }
        check(g.peds.limbs.limbs.size() == 1 && l.pos[0] == x && l.pos[1] == y && l.pos[2] == 0x333,
              "on the ground it stays where it fell");
        check(l.life == 0x1E, "while the ped's body lies (timer not 1), the limb keeps its life");
        // the body fades (timer 1): one life every even frame
        p.deadTimer = 1;
        g.frame = 0;
        for (int i = 0; i < 58; ++i) { g.peds.limbs.process(g); ++g.frame; }
        check(g.peds.limbs.limbs.size() == 1 && g.peds.limbs.limbs[0].life == 1, "29 even frames out of 58 take 29");
        g.peds.limbs.process(g);
        check(g.peds.limbs.limbs.empty(), "the 30th even frame destroys it");
        // the ped gone: one life a frame
        RandInit(9);
        g.peds.limbs.create(p.body, 2, 1, p.body.pos, north);
        g.peds.clear();
        for (int i = 0; i < 29; ++i) g.peds.limbs.process(g);
        check(g.peds.limbs.limbs.size() == 2 && g.peds.limbs.limbs[0].life == 1, "with the ped gone, 29 frames take 29");
        g.peds.limbs.process(g);
        check(g.peds.limbs.limbs.empty(), "and the 30th destroys both");
    }

    {   // cPed::CutPedInHalf: the chainsaw throws the arms when Rand16Critical(0x1E) & 3 is 0
        int arms = 0, none = 0;
        for (uint32_t seed = 1; seed <= 40; ++seed) {
            reset(g);
            Pedestrians::Ped& p = addPed(g, 3);
            DamageTarget t;
            t.ped = &p;
            DamageInfo i = DamageInfo::from(DamageInfo::LocalPlayer, 0, 0x12C, 12);
            i.dir[0] = 4096;
            i.effect = 1;
            i.fatalEffect = 1;
            i.weaponType = 0x1D;
            RandInit(seed);
            Damage(g, t, i);
            const Player& b = g.peds.peds.back().body;
            const size_t n = g.peds.limbs.limbs.size();
            check(b.dead && b.cut && !b.legsOff, "a chainsaw kill cuts, and never takes the legs");
            if (n == 2) {
                ++arms;
                check(b.armsOff && b.bleeding && b.upperParts == 1, "with the arms off the ped bleeds, +0x3A is 1");
                check(g.peds.limbs.limbs[0].vel[0] == 0x800 && g.peds.limbs.limbs[0].vel[2] == 0x1000,
                      "the arms fly along the cut (+x), half its speed");
            } else {
                ++none;
                check(n == 0 && !b.armsOff && !b.bleeding && b.upperParts == 0xFF, "no arms: nothing more");
            }
            g.peds.peds.back().body.bloodSpray = nullptr;
        }
        check(arms && none && arms < none, "the arms come off in some chainsaw kills, fewer than not");

        // a ped that may not be cut (+0x338 bit 20 clear) and the minigun's cut, which throws nothing
        reset(g);
        Pedestrians::Ped& whole = addPed(g, 4);
        whole.body.cuttable = false;
        DamageTarget t;
        t.ped = &whole;
        DamageInfo i = DamageInfo::from(DamageInfo::LocalPlayer, 0, 0x12C, 12);
        i.effect = 1;
        i.fatalEffect = 1;
        RandInit(1);
        Damage(g, t, i);
        check(!whole.body.cut && g.peds.limbs.limbs.empty(), "an uncuttable ped keeps its limbs");
        whole.body.bloodSpray = nullptr;
        reset(g);
        Pedestrians::Ped& shot = addPed(g, 5);
        t.ped = &shot;
        DamageInfo m = DamageInfo::from(DamageInfo::LocalPlayer, 0, 200, 2);
        m.fatalEffect = 2;
        Damage(g, t, m);
        check(shot.body.cut && g.peds.limbs.limbs.empty() && !shot.body.bleeding, "the minigun cuts without limbs");
    }

    {   // a blast: an odd Rand16Critical(0) cuts, a limbs' roll of 3 throws all four; cPed::RenderDead then hides the
        // legs (their +0x3F at 1) and stops the body
        int four = 0;
        for (uint32_t seed = 1; seed <= 60 && !four; ++seed) {
            reset(g);
            Pedestrians::Ped& p = addPed(g, 6);
            p.body.health = 1;   // (the blast's 0x40 kills)
            DamageTarget t;
            t.ped = &p;
            DamageInfo i = DamageInfo::from(DamageInfo::LocalPlayer, 0, 0x40, 6);   // scope 5 - 1 = 4
            i.dir[1] = 4096;
            i.effect = 2;
            i.fatalEffect = 2;
            RandInit(seed);
            Damage(g, t, i);
            Player& b = g.peds.peds.back().body;
            if (g.peds.limbs.limbs.size() != 4) { check(!b.legsOff, "no legs off without the four"); continue; }
            ++four;
            check(b.cut && b.armsOff && b.legsOff && b.bleeding && b.upperParts == 1, "all four off: bits 22 and 23, bleeding");
            check(g.peds.limbs.limbs[2].part == 2 && g.peds.limbs.limbs[2].pos[2] == origin[2] + 0x1000, "the legs from 1 up");
            check(b.vel[0] || b.vel[1] || b.vel[2], "the blast throws the body");
            b.spriteFade[1] = 7;
            g.peds.spriteFades(g);
            check(b.spriteFade[1] == 1 && !b.vel[0] && !b.vel[1] && !b.vel[2], "RenderDead: legs' fade 1, the body stopped");
            b.bloodSpray = nullptr;
        }
        check(four, "a blast throws all four limbs for some seeds");
    }

    {   // the timer's fade test takes the legs' sprite once the arms are off; RenderDead's still body stops bleeding
        reset(g);
        Pedestrians::Ped& p = addPed(g, 7);
        p.body.setHealth(0);
        p.body.armsOff = true;
        p.deadTimer = 1;
        p.body.spriteFade[0] = 1;
        p.body.spriteFade[1] = 9;
        g.peds.update(g);
        check(g.peds.find(7) && g.peds.find(7)->deadTimer == 1, "held at 1 while the legs' sprite has not faded");
        g.peds.find(7)->body.armsOff = false;
        g.peds.update(g);
        check(!g.peds.find(7), "without bit 22 the faded upper sprite lets it go");

        reset(g);
        Pedestrians::Ped& s = addPed(g, 8);
        s.body.setHealth(0);
        s.body.bleeding = true;
        s.body.deadStop();
        PlayerTestAccess::setUpperAnim(s.body, s.body.bodySet * 0x113 + 0x10);
        s.body.deadBodyStill();
        check(s.body.bleeding, "a body in another animation keeps bleeding");
        PlayerTestAccess::setUpperAnim(s.body, s.body.bodySet * 0x113 + 26);
        s.body.vel[0] = 0x1000;
        s.body.deadBodyStill();
        check(s.body.bleeding, "a moving body keeps bleeding");
        s.body.deadStop();
        s.body.deadBodyStill();
        check(!s.body.bleeding, "a fallen body lying still stops bleeding");
    }

    {   // cSegregatedLimb::ManagedRender's frame: a limb flying north (ATan2(-0, 0x800) = 0) lies at 0x6000 on side 0,
        // its axes (s, -c) and (c, s) at 135 degrees, normalised; side 1 a quarter back, its sprite flipped
        Limbs::Limb l;
        l.vel[0] = 0;
        l.vel[1] = 0x800;
        int32_t right[3], up[3], size[2];
        Limbs::spriteFrame(l, right, up, size);
        check(right[0] == 2896 && right[1] == 2896 && right[2] == 0, "side 0: right is (s, -c) of 0x6000");
        check(up[0] == -2896 && up[1] == 2896 && up[2] == 0, "side 0: up is (c, s)");
        check(size[0] == 0x999 && size[1] == 0x999, "half width and height 0x999");
        l.side = true;
        Limbs::spriteFrame(l, right, up, size);
        check(right[0] == 2896 && right[1] == -2896 && up[0] == 2896 && up[1] == 2896, "side 1 at 0x2000");
        check(size[0] == 0x999 && size[1] == -0x999, "side 1 flips the sprite (height -0x999)");
    }

    {   // RenderWorldScaleCamAligned's strip with Limbs::render's arguments: the arm sheet rect's (left, top) corner lies
        // at pos + width x right - height x up, (right, top) at pos - width x right - height x up
        Limbs::Limb l;
        l.pos[0] = 0x1000; l.pos[1] = 0x2000; l.pos[2] = 0x3000;
        l.vel[1] = 0x800;
        int32_t right[3], up[3], size[2];
        Limbs::spriteFrame(l, right, up, size);
        const float p[3] = {l.pos[0] / 4096.f, l.pos[1] / 4096.f, l.pos[2] / 4096.f};
        const float ax[3] = {right[0] / 4096.f, right[1] / 4096.f, right[2] / 4096.f};
        const float ay[3] = {up[0] / 4096.f, up[1] / 4096.f, up[2] / 4096.f};
        float q[4][3];
        SheetSpriteCorners(p, ax, ay, size[0] / 4096.f, size[1] / 4096.f, q);
        const float w = 0x999 / 4096.f, r = 2896 / 4096.f;
        auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
        check(near(q[0][0], 1 + w * r + w * r) && near(q[0][1], 2 + w * r - w * r) && near(q[0][2], 3),
              "the limb's rect (left, top) at pos + width x right - height x up");
        check(near(q[2][0], 1 - w * r + w * r) && near(q[2][1], 2 - w * r - w * r),
              "the limb's rect (right, top) at pos - width x right - height x up");
        check(near(q[3][0], 1 - w * r - w * r) && near(q[3][1], 2 - w * r + w * r) && near(q[1][0], 1 + w * r - w * r),
              "the bottom corners at + height x up");
    }

    reset(g);
    if (failures) std::fprintf(stderr, "limbs test: %d failures\n", failures);
    else std::printf("limbs: all checks passed\n");
    return failures ? 1 : 0;
}
