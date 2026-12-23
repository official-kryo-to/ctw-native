// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The poses a script gives a ped (port/game/pedposes.cpp): Ped::SetPlayAnim, SetStopAnim, SetIdle(ePedIdle) and
// SetCrouching, by the animations the ped is drawn with. A synthetic animation table: made-up lengths.
#define SDL_MAIN_HANDLED
#define private public
#include "game.h"
#undef private
#include "random.h"
#include "script/ped.h"
#include "weapons.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>

static int failures;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}
static void animations(PedSprites& sprites) {
    constexpr int kCount = 0x226, kData = 0x460;
    sprites.anims_.assign(kData + 24, 0);
    struct Entry { uint16_t frames; int16_t rate; uint16_t angle; uint8_t flags, parts; };
    const Entry entries[3] = {{1, 256, 0, 0, 0}, {2, 5120, 0, 1, 0}, {11, 1536, 0, 1, 0}};   // round and round; short; long
    std::memcpy(&sprites.anims_[kData], entries, sizeof entries);
    for (int i = 0; i < kCount; ++i) {
        const int anim = i % 0x113;
        const int kind = anim == 0xEA ? 1 : (anim >= 0xA8 && anim <= 0xAD) ? 2 : 0;
        const uint16_t at = (uint16_t)((kData + kind * 8) / 4);
        std::memcpy(&sprites.anims_[(size_t)(i + 1) * 2], &at, 2);
    }
}

namespace {
struct Scene {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    script::Ped ped;
    Scene() {
        g.playerCar = -1;
        g.player.pos[0] = -30 * 4096;
        g.player.pos[1] = g.player.pos[2] = 0;
        animations(g.pedSprites);
        ped = script::CreatePed(g, 1);
        const int32_t at[3] = {0, 0, 0};
        std::copy(at, at + 3, body().pos);
        body().health = 127;
    }
    Pedestrians::Ped& p() { return *ped.AsPed(); }
    Player& body() { return p().body; }
    int upper() { return g.peds.find(ped.uid())->body.animUpper_ - body().bodySet * 0x113; }
    int legs() { return body().animLegs_ - body().bodySet * 0x113; }
    void frame(int n = 1) {
        while (n-- > 0) {
            ++g.frame;
            g.peds.update(g);
        }
    }
    bool aims() { return upper() == 0xEA && legs() == 1; }
    static bool fidget(int upper, int legs) { return (upper == 0xA8 || upper == 0xAA || upper == 0xAC) && legs == upper + 1; }
};
}

int main() {
    SDL_Init(0);
    using Order = Pedestrians::Ped::Script::Order;
    for (bool hold : {false, true}) {   // kena03's and kena10's police: SetPlayAnim(1, 0xEA, ..)
        Scene s;
        s.frame(3);
        check(s.ped.SetPlayAnim(1, 0xEA, hold), "the order is taken");
        s.frame();
        check(!s.aims(), "what he was doing has this frame");
        s.frame();
        check(s.aims() && s.body().frameUpper_ > 0 && s.body().spriteFade[0] == 0x1F, "then he raises his gun");
        s.frame(200);
        check(s.aims() && s.body().frameUpper_ >> 8 == 1, "and keeps it up: the legs' animation goes round");
        check(s.ped.SetStopAnim(), "SetStopAnim");
        s.frame();
        check(s.upper() == 0 && s.legs() == 1 && !s.p().playAnim.on, "until he is told to stop");
        s.frame(3);
        check(!s.aims(), "and it does not come back");
    }
    for (bool hold : {false, true}) {   // two one-shots: over by themselves, or held on the last frame
        Scene s;
        s.ped.SetIdle(0, false);
        s.ped.SetPlayAnim(0xA9, 0xA8, hold);
        s.frame(2);
        check(s.upper() == 0xA8 && s.legs() == 0xA9, "the pair is drawn");
        int frames = 1;
        while (s.upper() == 0xA8 && frames < 100) { s.frame(); ++frames; }
        if (hold) check(frames == 100 && s.body().frameUpper_ >> 8 == 10, "held, the last frame stays");
        else check(frames > 50 && frames < 65 && s.upper() == 0, "through once, his order goes on: he stands");
    }
    {   // the orders below wait for the animation, and go on after it
        Scene s;
        const int32_t to[3] = {0, 8 * 4096, 0};
        s.ped.SetGoTo(to, 0);
        s.frame(20);
        const int32_t y = s.body().pos[1];
        check(y > 0 && s.upper() != 0, "he walks");
        s.ped.SetPlayAnim(1, 0xEA, false);
        s.frame(20);
        const int32_t stopped = s.body().pos[1];
        s.frame(10);
        check(s.aims(), "he aims");
        check(s.body().pos[1] == stopped, "and stands");
        // (cPed's slowing: a few frames at a run, 0.4 units each, and four at a walk)
        if (stopped - y >= 3 * 4096) std::fprintf(stderr, "went on for %d\n", stopped - y);
        check(stopped - y < 3 * 4096, "after a few steps");
        s.ped.SetStopAnim();
        s.frame(200);
        check(s.body().pos[1] > 6 * 4096 && s.p().script.cur.kind != Order::GoTo, "then he walks the rest");
    }
    {   // ClearAllOrders ends it too; a blow takes its place; a new one takes the old one's
        Scene s;
        s.ped.SetPlayAnim(1, 0xEA, true);
        s.frame(5);
        s.ped.SetPlayAnim(0xA9, 0xA8, true);
        s.frame(2);
        check(s.upper() == 0xA8, "the later animation is the one");
        s.ped.ClearAllOrders();
        s.frame();
        check(s.upper() != 0xA8, "ClearAllOrders takes it away");
        s.ped.SetPlayAnim(1, 0xEA, true);
        s.frame(5);
        const int32_t push[3] = {0, 4096, 0};
        s.body().knockedOff(push);
        check(s.body().reacting(), "he is knocked over");
        s.frame();
        check(!s.p().playAnim.on && !s.aims(), "which ends the pose");
    }
    {   // cPed::Daze over it, on the same thread
        Scene s;
        s.ped.SetPlayAnim(1, 0xEA, true);
        s.frame(5);
        check(s.g.peds.daze(s.g, s.p(), 30, true), "he is dazed");
        s.frame();
        check(s.p().dazed.on && !s.p().playAnim.on, "the daze takes the animation's place");
        s.ped.SetPlayAnim(1, 0xEA, true);
        s.frame(2);
        check(s.aims() && !s.p().dazed.on, "and an animation the daze's");
    }
    {   // cPed::ApplyDefaultOrders: a ped with nothing to do fidgets at once, and again after 5 to 9 seconds
        Scene s;
        s.frame(2);
        check(Scene::fidget(s.upper(), s.legs()) && s.p().script.cur.kind == Order::Idle, "a ped with no order fidgets");
        s.frame(70);
        check(s.upper() == 0, "and stands");
        int stood = 70;
        while (s.upper() == 0 && stood < 400) { s.frame(); ++stood; }
        check(stood >= 5 * 30 && stood <= 9 * 30 + 61, "for some seconds, before he does so again");
    }
    {   // SetIdle(ePedIdle 3): all the time (kena02's teacher)
        Scene s;
        s.ped.SetIdle((script::PedIdle)3, 0);
        int fidgets = 0;
        for (int i = 0; i < 400; ++i) { s.frame(); fidgets += Scene::fidget(s.upper(), s.legs()); }
        check(fidgets > 380, "kind 3 fidgets without a pause");
    }
    {   // a kind with a time: the pair 0xC0 and 0xC1 for that long
        Scene s;
        s.ped.SetIdle((script::PedIdle)8, 40);
        int held = 0;
        for (int i = 0; i < 60; ++i) { s.frame(); held += s.upper() == 0xC0 && s.legs() == 0xC1; }
        check(held == 40, "kind 8 is held for its 40 frames");
        s.ped.SetIdle((script::PedIdle)11, 0);
        s.frame(3);
        check(s.legs() == 0xC1 && s.p().script.cur.idle[0].sub == Pedestrians::Ped::Script::IdleTask::Nested,
              "kind 11 does one of the others for a while");
        s.ped.SetIdle(0, false);
        s.frame(3);
        check(s.upper() == 0 && s.legs() == 1, "SetIdle with flags stands");
    }
    {   // cCrouch
        Scene s;
        s.ped.SetHeading(90);
        const int16_t heading = s.body().heading();
        s.ped.SetCrouching(true);
        s.frame(2);
        check(s.body().crouching && s.p().script.cur.kind == Order::Crouch, "he crouches");
        s.body().level_ = 2;
        const int32_t half = s.body().currentSpeed();
        s.body().crouching = false;
        const int32_t whole = s.body().currentSpeed();
        check(half > 0 && whole - 2 * half >= 0 && whole - 2 * half < 0x80, "at half the speed");
        s.body().level_ = 0;
        s.frame(100);
        check(s.body().crouching && s.body().heading() == heading, "and stays so");
        s.ped.SetPlayAnim(1, 0xEA, true);   // kena10: the gun up, over it
        s.frame(3);
        check(s.aims() && !s.body().crouching, "with an animation over it he stands");
        s.ped.SetStopAnim();
        s.frame(2);
        check(s.body().crouching, "and is down again after it");
        s.ped.SetCrouching(false);
        s.frame(2);
        check(!s.body().crouching && s.upper() == 0, "SetCrouching(false): he stands up");
    }
    SDL_Quit();
    return failures ? 1 : 0;
}
