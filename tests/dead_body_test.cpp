// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Dead bodies on synthetic peds: cPed +0x34A's timer, the sprites' fade counters (cPedSprite +0x3F) and the removal.
#include "game.h"
#include "random.h"
#include <cstdio>

static int failures;
static void check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}
static const int32_t origin[3] = {-2475 * 4096, -1475 * 4096, 0};

static Pedestrians::Ped& addPed(Game& g, uint32_t uid, bool dead) {
    g.peds.peds.emplace_back();
    Pedestrians::Ped& p = g.peds.peds.back();
    p.uid = uid;
    p.body.playerControlled = false;
    p.body.pos[0] = origin[0] + 3 * 4096; p.body.pos[1] = origin[1]; p.body.pos[2] = origin[2];
    if (dead) p.body.setHealth(0);
    return p;
}

static void lookAt(Game& g, bool seen) {   // the camera 10 units south, looking north (or away)
    const int32_t eye[3] = {origin[0] + 3 * 4096, origin[1] - 10 * 4096, origin[2] + 4096};
    g.view.set(eye, seen ? 0 : 0x8000, 0, 640, 480);
}

static void frame(Game& g) { g.peds.update(g); g.peds.spriteFades(g); }

int main() {
    RandInit(1);
    {   // off screen: the body never fades in or out (counter 1, from cPedSprite::cPedSprite), so it goes at 0
        Game g;
        std::copy(origin, origin + 3, g.player.pos);
        lookAt(g, false);
        addPed(g, 1, true);
        for (int i = 0; i < 599; ++i) frame(g);
        const Pedestrians::Ped* p = g.peds.find(1);
        check(p && p->deadTimer == 1 && p->body.spriteFade[0] == 1, "599 frames after death the timer is 1");
        frame(g);
        check(!g.peds.find(1), "the 600th frame destroys a body nobody sees");
    }
    {   // in view: a living ped fades in (+2 a frame to 0x1F), then its body fades out from timer 1 before it goes
        Game g;
        std::copy(origin, origin + 3, g.player.pos);
        lookAt(g, true);
        Pedestrians::Ped& alive = addPed(g, 2, false);
        alive.body.pos[1] += 3 * 4096;   // (apart from the dead one)
        addPed(g, 3, true);
        frame(g);
        check(g.peds.find(2)->body.spriteFade[0] == 3 && g.peds.find(2)->body.spriteFade[1] == 3,
              "a ped in view fades in, both sprites by 2 a frame");
        for (int i = 1; i < 15; ++i) frame(g);
        const Pedestrians::Ped* p = g.peds.find(2);
        check(p && p->body.spriteFade[0] == 0x1F && p->deadTimer == 0x258, "it is opaque (0x1F) after 15 frames");
        frame(g);
        check(g.peds.find(2)->body.spriteFade[0] == 0x1F, "and stays at 0x1F");
        int frames = 16;
        for (; frames < 599; ++frames) frame(g);
        p = g.peds.find(3);
        check(p && p->deadTimer == 1 && p->body.spriteFade[0] == 29 && p->body.spriteFade[1] == 29,
              "the body starts fading the frame its timer reaches 1");
        frame(g); ++frames;
        p = g.peds.find(3);
        check(p && p->deadTimer == 1 && p->body.spriteFade[0] == 27, "the timer waits at 1 while the sprite is not faded");
        while (g.peds.find(3) && frames < 700) { frame(g); ++frames; }
        check(frames == 614, "the body goes the frame after its sprite reaches 1 (15 frames of fading)");
        check(g.peds.find(2) && g.peds.find(2)->deadTimer == 0x258, "a living ped keeps its timer at 0x258");
    }
    {   // a body the script holds (cEntity::OnReferenced) keeps its timer
        Game g;
        std::copy(origin, origin + 3, g.player.pos);
        lookAt(g, false);
        Pedestrians::Ped& held = addPed(g, 4, true);
        held.script.on = true;
        for (int i = 0; i < 700; ++i) frame(g);
        check(g.peds.find(4) && g.peds.find(4)->deadTimer == 0x258, "a mission ped's body is not timed out");
    }
    if (failures) std::fprintf(stderr, "%d failures\n", failures);
    else std::printf("dead bodies: all checks passed\n");
    return failures ? 1 : 0;
}
