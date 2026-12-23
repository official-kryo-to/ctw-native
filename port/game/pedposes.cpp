// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The poses a script gives a ped: Ped::SetPlayAnim and Ped::SetStopAnim (cOneShotAnimationTask on cAITaskHub's thread 2),
// Ped::SetIdle(ePedIdle, int) (cIdle) and Ped::SetCrouching (cCrouch), the two on thread 0.
#include "peds.h"
#include "game.h"
#include "random.h"
#include "weapons.h"
#include "gfx/pedsprites.h"
#include <algorithm>

// Ped::SetPlayAnim(legs, upper, hold): a cOneShotAnimationTask of the two generic animations (the ped's body set is added
// to them) for AddOrder(task, 2, true). `hold` keeps the last frame when both are through; an animation that is no
// one-shot goes round and never is, so the pose stays until Ped::SetStopAnim.
// Not ported: iAppTask::AddAnim (a ped in a vehicle whose task shows an app), a ped rolling out of its vehicle (thread 1),
// and the flags a script's one-shot can have besides (its offset on what the ped is attached to: SetPlayAnim gives none).
bool Pedestrians::setPlayAnim(Ped& p, int legs, int upper, bool hold) {
    if (p.puppet.on || p.vehicle || p.body.dead || p.script.dive.state != Ped::Script::Dive::None) return false;
    auto& a = p.playAnim;
    const bool replaced = a.pending || p.dazed.pending;
    const bool ownDaze = p.dazed.on && p.dazed.cur.sub == Ped::Dazed::Animation;
    a.overReaction = replaced ? a.pending ? a.overReaction : p.dazed.overReaction : p.body.reacting() && !ownDaze;
    p.dazed.pending = false;
    a.next = {};
    a.next.upper = upper;
    a.next.legs = legs;
    a.next.hold = hold;
    a.pending = true;
    return true;
}

// Ped::SetStopAnim: cAITaskHub::OnScriptStopAnimation asks every task, running or pending, to stop; a script's one-shot
// alone listens (cOneShotAnimationTask +0x53 and +0x54), and is done at its next process.
void Pedestrians::setStopAnim(Ped& p) { p.playAnim.cur.stop = p.playAnim.next.stop = true; }

// Ped::SetIdle(ePedIdle, int): cIdle(kind, frames, false) for AddOrder(task, 0, true); 0 frames: until another order
void Pedestrians::setIdle(Ped& p, int kind, int frames) {
    Ped::Script::Order o;
    o.kind = Ped::Script::Order::Idle;
    o.idle[0].kind = kind;
    o.idle[0].time = (uint32_t)frames;
    giveOrder(p, o);
}

// Ped::SetCrouching: cCrouch(the ped's heading) for AddOrder(task, 0, true), and to stand up cIdle(the heading) instead
void Pedestrians::setCrouching(Ped& p, bool crouching) {
    Ped::Script::Order o;
    o.kind = crouching ? Ped::Script::Order::Crouch : Ped::Script::Order::Idle;
    o.idle[0].turn = true;
    o.idle[0].heading = p.body.heading();
    giveOrder(p, o);
}

// cAITaskHub::Process while thread 2 has a script's one-shot, or one waits for it. The task that runs has the frame, and
// what it gives way to begins on the next: a cDazed with the stop request, a damage response's cAnimation, an earlier
// one-shot, or thread 0's (`begin`: it goes on this frame, then sleeps). Thread 0 comes back the frame after the last.
// A damage response (its cAnimation is ordered on thread 2, replacing) takes the one-shot's place, running or waiting.
bool Pedestrians::playAnimThread(Game& g, Ped& p, bool& begin) {
    auto& a = p.playAnim;
    auto& d = p.dazed;
    begin = false;
    if (a.on) {
        if (p.body.reacting()) {
            a.on = false;
            if (!a.overReaction) a.pending = false;
            if (!a.pending) return false;
        } else {
            const bool done = playAnimStep(g, p);
            if (a.pending) {
                a.cur = a.next;
                a.pending = false;
            } else if (d.pending) {   // (cPed::Daze's order replaces the one-shot)
                a.on = false;
                d.cur = d.next;
                d.on = true;
                d.pending = false;
            } else if (done) a.on = false;
            return true;
        }
    }
    const bool ownDaze = d.on && d.cur.sub == Ped::Dazed::Animation && d.cur.subBegun;
    if (p.body.reacting() && !ownDaze && !a.overReaction) {   // the response came after the order
        a.pending = false;
        return false;
    }
    if (d.on) {
        dazedStep(g, p, true);
        d.on = false;
    } else if (p.body.reacting()) {
        p.body.actReaction(&g.pedSprites, vehicleAbove(g, p.body), Fires_PedOnFire(g, p.uid), g.view.pos);
        p.body.resetReaction();
        p.movementPrepared = true;
        // (thread 0 slept when the cAnimation took the hub; the port's ped kept its orders through the reaction)
        getInSleep(g, p);
        if (underOrders(p)) scriptSleep(p);
    } else {
        begin = true;
        return false;
    }
    a.cur = a.next;
    a.on = true;
    a.pending = false;
    return true;
}

// cOneShotAnimationTask::Process for a script's: true when it is done. Asked to stop it is done before it shows anything
// (the ped's own walk or stand is drawn). The first time, both halves start at frame 0 and are drawn unfaded.
bool Pedestrians::playAnimStep(Game& g, Ped& p) {
    auto& t = p.playAnim.cur;
    Player::Input in;
    in.taskAnimation = !t.stop;
    p.body.act(in, &g.pedSprites);
    p.movementPrepared = true;
    const bool done = t.stop || (oneShot(g, p, t.begun, t.upper, t.legs, false) && !t.hold);
    std::copy(p.body.fwd, p.body.fwd + 3, p.body.fireDir);
    scriptWeapons(g, p, false);
    return done;
}

// The two halves of a cOneShotAnimationTask: set up the first time, a step a frame until both are through
bool Pedestrians::oneShot(Game& g, Ped& p, bool& begun, int upper, int legs, bool flip) {
    if (!begun) {
        begun = true;
        p.body.playOneShot(upper, legs, flip, true);
        if (!p.body.dead) p.body.spriteFade[0] = p.body.spriteFade[1] = 0x1F;
    }
    return p.body.stepOneShot(&g.pedSprites, true);
}

// cIdle::Process: true when it is done, by its time (+0x1C) or the ped's reaction animation (cPed +0xEB). A kind has its
// animations, begun again each time they are through (3 and 4 one of three, 4 after 5 to 9 seconds; 11 and 14 a cIdle of
// another kind for a while); the kinds from 8 to 11 sit on the first frame of the pair 0xC0 and 0xC1 between them. A
// sub-task begins the frame after it is made. In the water nothing is begun.
// Not ported: the yoke's +0xAB and +0xC1 (the ped's time slice), and the frame that kind 7 mirrors the standing ped when
// it begins an animation. cPed::FightIdleActive (vtable +0x348) is always false for a ped.
bool Pedestrians::idleStep(Game& g, Ped& p, Ped::Script::IdleTask* t, Player::Input& in) {
    using Idle = Ped::Script::IdleTask;
    if (t->turn) {
        in.moving = true;
        in.heading = t->heading;
        in.maxLevel = 0;
    }
    if (p.body.reactionAnim()) return true;
    const auto pair = [&] {
        in.taskAnimation = true;
        p.body.holdPair(0xC0, 0xC1, &g.pedSprites);
    };
    if (t->time && --t->time == 0) {
        if ((t->kind & ~3) == 8) pair();
        return true;
    }
    if (t->sub != Idle::NoSub) {
        bool done;
        if (t->sub == Idle::Nested) done = idleStep(g, p, t + 1, in);
        else {
            in.taskAnimation = true;
            done = oneShot(g, p, t->begun, t->upper, t->legs, t->flip);
        }
        if (done) t->sub = Idle::NoSub;
        return false;
    }
    if (p.body.inWater) return false;
    const auto shot = [&](int upper, int legs, bool flip = false) {
        t->sub = Idle::Shot;
        t->begun = false;
        t->upper = upper;
        t->legs = legs;
        t->flip = flip;
    };
    const auto nested = [&](int kind, uint32_t time, bool paired) {
        t->sub = Idle::Nested;
        t[1] = {};
        t[1].kind = kind;
        t[1].time = time;
        t[1].paired = paired;
        if (paired) t->paired = true;
    };
    const auto wait = [&] { t->wait = (Rand32Critical(5) + 5) * 0x1E; };
    switch (t->kind) {
        case 0: shot(0xAC, 0xAD); break;
        case 1: shot(0xAA, 0xAB); break;
        case 2: shot(0xA8, 0xA9); break;
        case 3:
        case 4: {
            if (t->kind == 4 && t->wait) { --t->wait; break; }
            wait();
            const uint32_t pick = Rand16Critical(3);
            if (pick == 2) shot(0xA8, 0xA9);
            else if (pick == 1) shot(0xAA, 0xAB);
            else shot(0xAC, 0xAD);
            break;
        }
        case 5: shot(0x10A, 0x112); break;
        case 6: shot(0x10B, 0x112); break;
        case 7: {
            wait();
            const int upper = Rand16Critical(2) == 1 ? 0x10B : 0x10A;
            Rand32Critical(1);   // (rolled for the yoke's flip, which SetAnimFlipped then sets whatever it is)
            shot(upper, 0x112, true);
            break;
        }
        case 8: shot(0xC0, 0xC1); t->paired = true; break;
        case 9: shot(0x10C, 0xC1); t->paired = true; break;
        case 10: shot(0x10D, 0xC1); t->paired = true; break;
        case 11:
            if (Rand16Critical(100) < 0x47) nested(8, Rand32Critical(0x32) + 0x28, true);
            else if (Rand16Critical(2) == 0) nested(9, Rand32Critical(0x64) + 0x96, true);
            else nested(10, Rand32Critical(0x64) + 0x96, true);
            break;
        case 12: shot(0x10C, 0x112); break;
        case 13: shot(0x10D, 0x112); break;
        case 14:
            if (t->wait) { --t->wait; break; }
            wait();
            if (Rand16Critical(2) == 0) nested(12, Rand32Critical(0x64) + 0x96, false);
            else nested(13, Rand32Critical(0x64) + 0x96, false);
            break;
        default: break;
    }
    if (t->paired) {
        pair();
        t->paired = false;
    }
    return false;
}
