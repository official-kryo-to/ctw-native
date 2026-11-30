// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena02::cGroundThug cover/lookout melee-enemy FSM. Drives synthetic world inputs through every state and
// checks the real transitions, timers and distances ported from libGame.so (see groundthug.cpp for addresses):
//   patrol loop GetToLookoutPoint->LookoutForPlayer(30..60)->GetToCoverPoint->StayInCover(30..120)->loop,
//   melee ambush WaitForPlayer->GetOutOfCover->AttackPlayer at the 3.0-unit arrival radius,
//   WhenDamaged (melee -> attack) and WhenDead (-> cleanup) interrupts.
// No engine objects: positions are synthetic Q12 vectors and the RandomInt hook is pinned.
#include "groundthug.h"
#include <cstdio>

using namespace kena02;

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

static Vec3 v(int ux, int uy, int uz = 0) { return {ux * 4096, uy * 4096, uz * 4096}; } // world units -> Q12

static bool has(const std::vector<Action>& as, ActionKind k) {
    for (auto& a : as) if (a.kind == k) return true;
    return false;
}

// A tick where the ped sits at a fixed position, no events.
static WorldInputs at(const Vec3& pedPos, int dt = 1) {
    WorldInputs in; in.pedPos = pedPos; in.dtTicks = dt; return in;
}

int main() {
    const Vec3 spawn = v(0, 0);
    const Vec3 lookout = v(10, 0);
    const Vec3 cover = v(0, 10);

    // RandomInt hook returns the low bound so holds are exactly the minimums.
    auto rngLow = [](int lo, int /*hi*/) { return lo; };

    // --- construction: WaitForPlayer, armed flag recorded ---
    {
        GroundThug t;
        t.make(spawn, 0x400, lookout, cover, /*armed=*/true, rngLow);
        check(t.state() == State::WaitForPlayer, "make -> WaitForPlayer");
        check(t.armed(), "armed flag stored");
        check(t.lookoutPoint().x == 10 * 4096 && t.coverPoint().y == 10 * 4096, "lookout/cover points stored");
        auto a = t.update(at(spawn));
        check(has(a, ActionKind::Idle), "WaitForPlayer emits Idle while nothing triggers");
    }

    // --- full patrol loop: lookout <-> cover with the real holds and 3.0 arrival radius ---
    {
        GroundThug t;
        t.make(spawn, 0, lookout, cover, /*armed=*/false, rngLow);

        auto a = t.beginLookoutPatrol(); // SetStateGetToLookoutPoint
        check(t.state() == State::GetToLookoutPoint, "beginLookoutPatrol -> GetToLookoutPoint");
        check(has(a, ActionKind::GoTo) && a[0].point.x == lookout.x, "GoTo lookout emitted");

        // Still 4.0 units away (> 3.0): no arrival.
        t.update(at(v(6, 0)));
        check(t.state() == State::GetToLookoutPoint, "not arrived at 4.0 units (> 3.0 radius)");
        // Within 2.0 units (< 3.0): arrive -> LookoutForPlayer with a 30-tick hold.
        t.update(at(v(8, 0)));
        check(t.state() == State::LookoutForPlayer, "arrived within 3.0 -> LookoutForPlayer");
        check(t.lookoutHold() == kLookoutWaitMin, "lookout hold = RandomInt(30,60) low = 30");

        // Hold runs down; at 0 it heads for cover.
        t.update(at(v(8, 0), /*dt=*/29));
        check(t.state() == State::LookoutForPlayer, "still holding after 29 of 30 ticks");
        a = t.update(at(v(8, 0), /*dt=*/1));
        check(t.state() == State::GetToCoverPoint, "lookout hold expired -> GetToCoverPoint");
        check(has(a, ActionKind::GoTo) && a[0].point.y == cover.y, "GoTo cover emitted");

        // Arrive at cover -> idle + StayInCover, 30-tick hold.
        a = t.update(at(v(0, 9)));
        check(t.state() == State::StayInCover, "arrived at cover -> StayInCover");
        check(has(a, ActionKind::Idle), "GotToCover emits Idle");
        check(t.coverHold() == kCoverWaitMin, "cover hold = RandomInt(30,120) low = 30");

        // Cover hold expires -> back to the lookout leg (loop closes).
        a = t.update(at(v(0, 9), /*dt=*/30));
        check(t.state() == State::GetToLookoutPoint, "cover hold expired -> GetToLookoutPoint (loop)");
        check(has(a, ActionKind::GoTo) && a[0].point.x == lookout.x, "loop re-issues GoTo lookout");
    }

    // --- melee ambush: player enters trigger -> GetOutOfCover -> AttackPlayer (melee) ---
    {
        GroundThug t;
        t.make(spawn, 0, lookout, cover, /*armed=*/false, rngLow);
        WorldInputs trig = at(spawn);
        trig.playerInTriggerArea = true;
        auto a = t.update(trig);
        check(t.state() == State::GetOutOfCover, "player-in-area (melee) -> GetOutOfCover");
        check(has(a, ActionKind::GoTo) && a[0].point.x == lookout.x, "GetOutOfCover closes on lookout point");

        // Far from the lookout: re-poll GoTo every 10 ticks, no attack yet.
        t.update(at(v(0, 0)));
        check(t.state() == State::GetOutOfCover, "still closing while far from lookout");
        // Within 3.0 of lookout -> turn + attack (melee, not ranged).
        a = t.update(at(v(9, 0)));
        check(t.state() == State::AttackPlayer, "within 3.0 of lookout -> AttackPlayer");
        check(has(a, ActionKind::TurnToPlayer), "turns to player before attacking");
        bool meleeKill = false;
        for (auto& x : a) if (x.kind == ActionKind::Attack) meleeKill = !x.ranged;
        check(meleeKill, "melee thug issues a melee (non-ranged) kill");
    }

    // --- armed thug: ThugDamaged records the flag but does NOT auto-attack (melee-only) ---
    {
        GroundThug t;
        t.make(spawn, 0, lookout, cover, /*armed=*/true, rngLow);
        t.beginLookoutPatrol();
        WorldInputs dmg = at(v(0, 0));
        dmg.damaged = true;
        t.update(dmg);
        check(t.wasDamaged(), "ThugDamaged records the +0x119 flag");
        check(t.state() == State::GetToLookoutPoint, "armed thug does not auto-attack on damage");
    }

    // --- armed thug engaged by the script issues a RANGED kill (SetKill flag 0x10000000) on arrival ---
    {
        GroundThug t;
        t.make(spawn, 0, lookout, cover, /*armed=*/true, rngLow);
        auto a = t.engagePlayer(); // mission script path (PlayerCloseToGroundPeds)
        check(t.state() == State::GetOutOfCover, "engagePlayer -> GetOutOfCover");
        check(has(a, ActionKind::GoTo), "engagePlayer closes on the lookout point");
        a = t.update(at(v(9, 0))); // within 3.0 of lookout
        check(t.state() == State::AttackPlayer, "armed thug reaches AttackPlayer");
        bool rangedKill = false;
        for (auto& x : a) if (x.kind == ActionKind::Attack) rangedKill = x.ranged;
        check(rangedKill, "armed thug issues a ranged kill (SetKill 0x10000000)");
    }

    // --- death interrupt: WhenDead -> Cleanup, terminal Dead ---
    {
        GroundThug t;
        t.make(spawn, 0, lookout, cover, false, rngLow);
        t.beginCoverPatrol();
        WorldInputs dead = at(v(1, 1));
        dead.died = true;
        auto a = t.update(dead);
        check(t.state() == State::Dead, "WhenDead -> Dead");
        check(has(a, ActionKind::Cleanup), "ThugDied emits Cleanup");
        auto b = t.update(at(v(1, 1)));
        check(b.empty() && t.state() == State::Dead, "Dead is terminal");
    }

    // --- release(): AttackRelease teardown ---
    {
        GroundThug t;
        t.make(spawn, 0, lookout, cover, false, rngLow);
        auto a = t.release();
        check(has(a, ActionKind::Cleanup) && t.state() == State::Dead, "release -> Cleanup + Dead");
    }

    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::printf("groundthug: all checks passed\n");
    return 0;
}
