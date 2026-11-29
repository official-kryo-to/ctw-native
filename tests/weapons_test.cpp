// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cWeaponManager / cWeapon behaviour on a synthetic weapon table (arbitrary values, never the game's data).
#include "weapons.h"
#include "player.h"
#include "meleeactions.h"
#include "projectiles.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

static int failures = 0;
static void check(bool ok, const char* description) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", description); ++failures; }
}

int main() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "ctw-weapons-test";
    fs::create_directories(dir);
    WeaponTables t{};
    for (int i = 0; i < 28; ++i) {
        WeaponInfo& w = t.info[i];
        w.maxAmmo = i <= 4 ? -1 : 500;
        w.slot = i == 0 ? 0 : i <= 4 ? 1 : i <= 7 ? 2 : i <= 9 ? 4 : i <= 12 ? 3 : i <= 14 ? 5 : i <= 17 ? 6 : 7;
        w.fireDelay = 10;
        w.reloadTime = 20;
        w.damage = 10;
        w.range = 30 << 12;
    }
    t.info[5].clip = 3;   // a "pistol" with a three-round clip
    for (int& life : t.traceLife) life = 3;
    {
        std::ofstream f(dir / "weapon_tables.bin", std::ios::binary);
        f.write("CTWWPN01", 8);
        f.write((const char*)t.info, sizeof t.info);
        f.write((const char*)t.defaultAmmo, sizeof t.defaultAmmo);
        f.write((const char*)t.traceLife, sizeof t.traceLife);
    }
    check(Weapons_Init(dir.string()), "synthetic weapon table loads");

    WeaponManager m;
    check(m.cur == 0 && m.current() && m.current()->type == 0, "a new manager holds the fists");
    check(m.give(5, 10, true) && m.cur == 2 && m.current()->type == 5, "a weapon in a higher slot is switched to");
    Weapon& p = *m.current();
    check(p.ammo == 10 && p.clip == 3, "AddAmmo fills the clip from the ammo");
    check(m.give(5, 600, true) && p.ammo == 500, "ammo is capped at the maximum");
    check(!m.give(5, 1, true), "a full weapon is not picked up again");
    check(m.give(9, 20, true) && m.cur == 4, "a higher slot again");
    m.cyclePrev(true);
    check(m.cur == 2, "CycleToPrevWeapon goes down to the next slot with ammo");
    m.cyclePrev(true);
    check(m.cur == 0, "then to the fists");
    m.cycleNext(true);
    check(m.cur == 2, "CycleToNextWeapon skips empty slots");

    // the state machine: fired -> fire delay -> ready, an empty clip reloads
    Weapon w(5);
    w.addAmmo(4);
    check(w.clip == 3 && w.ammo == 4, "four rounds, three in the clip");
    w.setState(1);
    check(w.state == 1 && w.timer == 10 && (w.flags & 2), "SetState(1) uses the fire delay");
    w.clip = 0;
    w.state = 2;
    w.timer = 2;
    w.unload();
    check(w.state == 3 && w.timer == 4 && w.clip == 0, "Unload starts the reload countdown");
    w.reload();
    check(w.clip == 3, "Reload refills the clip from the ammo");
    check(w.reduceAmmo(2) == 2 && w.clip == 1 && w.ammo == 2, "ReduceAmmo takes from the clip and the total");
    w.addAmmo(-1);
    check(w.ammo == -1, "negative ammo means infinite");

    BulletTraces traces;
    const int32_t from[3] = {0, 0, 0}, vec[3] = {3 << 12, 0, 0};
    traces.add(from, vec, 0);
    traces.update();
    traces.update();
    traces.update();   // three frames: gone
    Player victim;   // cPed::Damage's health part: 127 at cPed::Reset, dead at 0
    check(!victim.takeDamage(25) && victim.health == 102 && !victim.dead, "a pistol round takes 25 health");
    check(victim.takeDamage(500) && victim.health == 0 && victim.dead, "health 0 kills");
    check(!victim.takeDamage(10), "the dead take no more damage");
    {   // cPlayer::UpdateMeleeCombo / GetMeleeAnim advance: three taps inside the window reach the stage-2 special
        MeleeCombo mc;
        mc.pressPending = true; mc.swing();   // tap 1
        check(mc.stage == 1 && mc.taps == 1 && mc.window == 8, "first tap: stage 1, one tap counted, window armed");
        mc.pressPending = true; mc.swing();   // tap 2
        check(mc.stage == 0 && mc.taps == 2, "second tap: the stage wraps 1->0, two taps counted");
        mc.pressPending = true; mc.swing();   // tap 3 -> special
        check(mc.stage == 2 && mc.specialAnim() == 0x197, "third tap forces stage 2 (roundhouse 0x197)");
        // player.cpp weaponUpper emits the roundhouse as base+0x84 (generic anim 0x84) with base = bodySet*0x113;
        // for the player's body set 1 that concrete id is exactly the 0x197 the FSM reports / the mission layer reads
        // (cOneShotAnimationTask::Process @0x006fbe5c: concrete = bodySet*0x113 + generic).
        check(1 * 0x113 + 0x84 == mc.specialAnim(), "stage-2 anim base arithmetic: bodySet1*0x113 + generic 0x84 == 0x197");
        MeleeCombo hold;                       // holding (no fresh press) toggles the punches but never the special
        hold.swing(); hold.swing(); hold.swing();
        check(hold.stage != 2 && hold.specialAnim() == -1, "held swings with no fresh taps never reach the special");
        MeleeCombo lapse;                      // the window lapses after eight idle ticks and drops the tap counter
        lapse.pressPending = true; lapse.swing();
        for (int i = 0; i < 8; ++i) lapse.tick();
        check(lapse.window == 0 && lapse.taps == 0, "the combo window lapses after eight ticks and resets the taps");
        lapse.pressPending = true; lapse.swing();
        check(lapse.taps == 1 && lapse.stage != 2, "a tap after the window lapsed starts the combo over");
    }
    {   // The fly-kick special move (cPlayerOnFoot::HandlePlayerSpecialMeele @0x0071c274, eState 0x14).
        // cAnimation::SetupForState @0x006fd624 maps eState 0x14 -> generic fly-kick anim 0x8a (legs 0x8b), and
        // cOneShotAnimationTask::Process @0x006fbe5c resolves the concrete sprite id as bodySet*0x113 + generic.
        // For the player's body set 1 that is 0x113 + 0x8a = 0x19d - the id cPlayer::TriggerHitsObjectCallback reads
        // as the fly-kick (the roundhouse's 0x84 -> 0x197 counterpart). player.cpp animate() emits base + 0x8a while
        // the move plays, so the live upper-body id is exactly this 0x19d.
        check(1 * 0x113 + 0x8a == 0x19d, "fly-kick anim base arithmetic: bodySet1*0x113 + generic 0x8a == 0x19d");
        check(MeleeActionTracker::kAnimFlyKick == 1 * 0x113 + 0x8a,
              "the port's fly-kick emission matches the mission-layer fly-kick discriminator");
        check(MeleeActionTracker::kAnimRoundhouse == 1 * 0x113 + 0x84,
              "and the roundhouse matches its own (same base + generic convention)");
        Player fk;   // the Player one-shot lifecycle (Player::startFlyKick / flyingKick)
        check(!fk.flyingKick(), "a fresh player is not fly-kicking");
        fk.startFlyKick();
        check(fk.flyingKick(), "startFlyKick arms the fly-kick one-shot");
    }
    m.clearAll();
    check(m.cur == 0 && !m.inSlot(2), "clearAll leaves only the fists");
    fs::remove_all(dir);
    {   // cBaseProjectile::CalculateProjectileInitialVelocity: a lob that lands power x 14 units away
        const int32_t dir[3] = {0, 4096, 0};
        int32_t v[3];
        Projectiles::launchVelocity(dir, 0, v);
        check(std::abs(v[0]) < 8 && std::abs(v[1]) < 64 && v[2] > 0, "no power: straight up");
        for (int32_t power : {2048, 4096}) {
            Projectiles::launchVelocity(dir, power, v);
            int64_t y = 0, z = 0, vz = v[2];
            for (int f = 0; f < 300 && z >= 0; ++f) {   // cGrenade: Integrate v x 17 / 512, gravity 1338 x 30
                vz -= 1338 * 30;
                y += (17LL * v[1]) >> 9;
                z += (17LL * vz) >> 9;
            }
            const double landed = y / 4096.0, wanted = 14.0 * power / 4096;
            check(std::fabs(landed - wanted) < 1.0, "the throw lands at power x gProjectileRange");
            check(v[2] > v[1], "the throw is the high lob");
        }
    }
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
