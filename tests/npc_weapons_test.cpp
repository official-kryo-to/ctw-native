// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "script/ped.h"
#include "sound.h"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}
struct CollisionTestAccess {
    static void wall(Collision& collision, int y = 0) {
        collision.cells_.clear();
        if (!y) return;
        auto cell = std::make_unique<Collision::Cell>();
        cell->loaded = true;
        cell->boxes.push_back({0, y * 4096, 8192, 8 * 4096, 512, 8192, 0, 0});
        collision.cells_[70 * 100 + 50] = std::move(cell);
    }
};
struct GameTestAccess { static void arrested(Game& game, bool on) { game.arrested_ = on; } };
struct PedsTestAccess {
    static bool police(Game& game) { return game.peds.policeStep(game, game.peds.peds[0]); }
    static void script(Game& game, Pedestrians::Ped& p) { game.peds.scriptOrders(game, p); game.peds.scriptStep(game, p); }
};
struct SoundTestAccess {
    static void prepare() {
        Sound& sound = TheSound(); sound.res_.data.resize(1);
        sound.people_.clear(); sound.stopSlots(sound.ped_);
        sound.tables_.events[0].mode = sound.tables_.events[73].mode = sound.tables_.events[99].mode = 2;
        sound.tables_.events[39].mode = sound.tables_.events[77].mode = 2;   // cUzi::FireSfx / ReloadSfx
        sound.tables_.events[3].mode = sound.tables_.events[74].mode = 2;    // cAK47::FireSfx / ReloadSfx
    }
    static bool npcEvent(uint32_t uid, int event, const int32_t pos[3]) {
        const Sound& sound = TheSound();
        auto found = sound.people_.find(uid);
        if (found == sound.people_.end() || !std::equal(pos, pos + 3, found->second.pos)) return false;
        for (const auto& slot : found->second.s) if (slot.event == event) return true;
        return false;
    }
    static bool playerSilent() {
        for (const auto& slot : TheSound().ped_.s) if (slot.event != 0x9C) return false;
        return true;
    }
};

static void tables(const std::filesystem::path& dir) {
    WeaponTables table{};
    for (auto& weapon : table.info) weapon.scale[0] = weapon.scale[1] = 4096;
    for (int type : {0, 1, 5, 8, 13}) {
        auto& weapon = table.info[type]; weapon.maxAmmo = type < 5 ? -1 : 100;
        weapon.range = (type < 5 ? 3 : 30) * 4096; weapon.damage = type < 5 ? 10 : 20;
        weapon.fireDelay = 6; weapon.reloadTime = 8; weapon.effect = type;
    }
    table.info[5].clip = 2; table.info[5].slot = 2;
    table.info[8].clip = 3; table.info[8].slot = 3;
    table.info[13].clip = 3; table.info[13].slot = 4;
    for (int32_t& life : table.traceLife) life = 3;
    std::ofstream weapons(dir / "weapon_tables.bin", std::ios::binary);
    weapons.write("CTWWPN01", 8); weapons.write((const char*)table.info, sizeof table.info);
    weapons.write((const char*)table.defaultAmmo, sizeof table.defaultAmmo);
    weapons.write((const char*)table.traceLife, sizeof table.traceLife);
    std::ofstream wanted(dir / "wanted_tables.bin", std::ios::binary);
    wanted.write("CTWWANT1", 8);
    for (uint16_t threshold : {0, 40, 150, 500, 1000, 2000, 4000, 8000}) {
        const uint16_t chances = 0;
        wanted.write((const char*)&threshold, 2); wanted.write((const char*)&chances, 2);
    }
    uint16_t crimes[26]; std::fill_n(crimes, 26, 60);
    wanted.write((const char*)crimes, sizeof crimes);
    int32_t carCrimes[13]; std::fill_n(carCrimes, 13, 16);
    wanted.write((const char*)carCrimes, sizeof carCrimes);
    const int32_t takeDowns[7] = {0, 1, 1, 2, 2, 3, 3}, subtract[7] = {0, 10, 20, 30, 40, 50, 60}, zero[7]{};
    wanted.write((const char*)takeDowns, sizeof takeDowns); wanted.write((const char*)subtract, sizeof subtract);
    for (int i = 0; i < 10; ++i) wanted.write((const char*)zero, sizeof zero);
    const int32_t failed = 100; wanted.write((const char*)&failed, 4);
}
static Player& scene(Game& game) {
    game.player = Player{}; game.player.pos[0] = game.player.pos[2] = 0; game.player.pos[1] = 10 * 4096;
    game.playerCar = -1; game.peds.clear(); game.cars.clear(); game.peds.peds.reserve(4);
    game.peds.peds.emplace_back(); auto& cop = game.peds.peds.back();
    cop.uid = 41; cop.type = 10; cop.body.playerControlled = false;
    std::fill_n(cop.body.pos, 3, 0);
    cop.body.setHeading(0); cop.body.fireDir[0] = cop.body.fireDir[2] = 0; cop.body.fireDir[1] = 4096;
    game.sectors.reset(); game.sectors.hold(0, 0); game.stats.data() = {};
    game.wanted.reset(); GameTestAccess::arrested(game, false);
    CollisionTestAccess::wall(game.collision); SoundTestAccess::prepare(); game.muzzleFlashes.beginTick();
    return cop.body;
}
static Weapon pistol() { Weapon weapon(5); weapon.addAmmo(4); return weapon; }

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-npc-weapons-test";
    std::filesystem::create_directories(dir); tables(dir);
    check(Weapons_Init(dir.string()), "synthetic weapon tables load");
    gEventManager().init();
    Game game; check(game.wanted.init(dir.string()), "synthetic wanted table makes accidental player crimes observable");
    scene(game); game.multiplayerWorld.setRole(game, CTW_MULTIPLAYER_HOST);
    game.wanted.setLevel(2, false, true);
    check(PedsTestAccess::police(game), "wanted police execute their weapon task");
    CtwWorldPed police{}; police.size = sizeof police;
    check(game.multiplayerWorld.getPed(game, 0, &police) && police.weapon == 5 &&
          (police.flags & CTW_PUPPET_FIRING), "police task publishes its active pistol and firing state");
    game.wanted.setLevel(0, false, true); PedsTestAccess::police(game);
    police.size = sizeof police;
    check(game.multiplayerWorld.getPed(game, 0, &police) && !(police.flags & CTW_PUPPET_FIRING),
          "police stop publishing firing when pursuit ends");
    scene(game); game.player.pos[1] = 100 * 4096;
    const int32_t target[3] = {0, 10 * 4096, 0};
    auto remote = game.peds.spawnPuppet(game, target, 0, 1, 0, 0);
    Weapon hostGun = pistol();
    Weapons_NpcFrame(game, game.peds.peds[0].body, hostGun, true, 41);
    check(game.peds.find(remote)->puppet.worldDamage == 20 && !game.peds.find(remote)->puppet.damage,
          "host NPC bullet queues damage for the remote player without entering the PvP queue");
    scene(game); game.player.pos[1] = 100 * 4096;
    const int32_t nearTarget[3] = {0, 2 * 4096, 0};
    remote = game.peds.spawnPuppet(game, nearTarget, 0, 1, 0, 0);
    Weapon fists(0); fists.ammo = -1; fists.reload();
    Weapons_NpcFrame(game, game.peds.peds[0].body, fists, true, 41);
    check(game.peds.find(remote)->puppet.worldDamage == 10 && !game.peds.find(remote)->puppet.damage,
          "host NPC melee queues damage for the remote player without entering the PvP queue");
    game.multiplayerWorld.setRole(game, CTW_MULTIPLAYER_OFF);
    Player& cop = scene(game);
    game.playerWeapons.give(5, 17, true);
    Weapon& playerWeapon = *game.playerWeapons.current();
    const int playerAmmo = playerWeapon.ammo, playerState = playerWeapon.state, playerTimer = playerWeapon.timer;
    Weapon gun = pistol();
    Weapons_NpcFrame(game, cop, gun, true, 41);
    check(game.player.health == 120 && cop.health == 127, "NPC bullet damages the player while excluding the shooter");
    check(gun.ammo == 3 && gun.clip == 1 && gun.state == 1 && cop.weaponType == 5 && cop.upperAim,
          "NPC owns its ammunition, fire state and aimed weapon animation");
    check(playerWeapon.ammo == playerAmmo && playerWeapon.state == playerState && playerWeapon.timer == playerTimer,
          "NPC fire never borrows the player's weapon manager or timing");
    check(SoundTestAccess::npcEvent(41, 0, cop.pos) && SoundTestAccess::playerSilent(),
          "gunfire uses the NPC's positional sound entity, independently of player sounds");
    check(game.muzzleFlashes.count() == 1, "NPC gunfire produces the existing muzzle flash");
    MuzzleFlashes::Quad flash{};
    check(game.muzzleFlashes.quad(0, flash) && flash.centre[1] < 10 && flash.centre[2] == 2,
          "muzzle flash originates from the NPC two units above its feet");
    {   // cMuzzleFlashes::RenderFlash's quad through RenderWorldScaleCamAligned: at angle 0 (right +x, forward +y) the
        // flash sheet rect's (left, top) corner is at centre + width along +x - length along +y
        MuzzleFlashes flashes;
        const int32_t at[3] = {0x4000, 0x8000, 0x2000};
        flashes.add(at, 0, 0, 0x1000);
        MuzzleFlashes::Quad q{};
        float corners[4][3];
        const bool ok = flashes.quad(0, q);
        SheetSpriteCorners(q.centre, q.right, q.forward, q.halfWidth, q.halfLength, corners);
        check(ok && q.right[0] == 1.f && q.forward[1] == 1.f && corners[0][0] == q.centre[0] + q.halfWidth &&
                  corners[0][1] == q.centre[1] - q.halfLength && corners[2][0] == q.centre[0] - q.halfWidth &&
                  corners[3][1] == q.centre[1] + q.halfLength,
              "the muzzle flash rect's left edge on +right, its top on -forward");
    }
    Weapons_NpcFrame(game, cop, gun, true, 41);
    check(game.player.health == 120 && gun.ammo == 3, "fire held during native fire delay cannot shoot every tick");
    for (int i = 0; i < 2; ++i) Weapons_NpcFrame(game, cop, gun, true, 41);
    check(game.player.health == 113 && gun.ammo == 2 && gun.clip == 0, "the next shot occurs when native fire delay expires");
    bool reload = false;
    for (int i = 0; i < 20 && (gun.state || !gun.clip); ++i) {
        Weapons_NpcFrame(game, cop, gun, false, 41); reload |= gun.state == 3 || gun.state == 4;
    }
    check(reload && gun.state == 0 && gun.clip == 2 && gun.ammo == 2 && SoundTestAccess::npcEvent(41, 73, cop.pos),
          "empty clips traverse reload delay and reload time, with positional reload sound");

    scene(game); gun = pistol(); CollisionTestAccess::wall(game.collision, 4);
    Weapons_NpcFrame(game, game.peds.peds[0].body, gun, true, 41);
    check(game.player.health == 127 && gun.ammo == 3, "static walls stop NPC bullets while a shot still consumes ammunition");
    scene(game); gun = pistol(); CollisionTestAccess::wall(game.collision, 4); game.player.pos[1] = 3 * 4096;
    Weapons_NpcFrame(game, game.peds.peds[0].body, gun, true, 41);
    check(game.player.health == 120, "a wall behind the target cannot absorb a bullet before it reaches the target");
    scene(game); gun = pistol(); CollisionTestAccess::wall(game.collision, 4); game.player.pos[1] = 5 * 4096;
    Weapons_NpcFrame(game, game.peds.peds[0].body, gun, true, 41);
    check(game.player.health == 127, "native two-unit hit-search margin cannot extend NPC bullets through a wall");

    scene(game); gun = pistol(); game.player.pos[1] = 40 * 4096;
    Weapons_NpcFrame(game, game.peds.peds[0].body, gun, true, 41);
    check(game.player.health == 127, "targets outside the native weapon range are not hit");

    scene(game); gun = pistol();
    game.peds.peds.emplace_back(); auto& victim = game.peds.peds.back();
    victim.uid = 42; victim.body.pos[0] = victim.body.pos[2] = 0; victim.body.pos[1] = 5 * 4096; victim.body.health = 5;
    Weapons_NpcFrame(game, game.peds.peds[0].body, gun, true, 41);
    check(victim.body.dead && victim.deadFrames == 0 && game.player.health == 127,
          "the nearest collateral pedestrian receives the hit before a player further away");
    // (cPed::HandlePreDead counts a kill whose source is no vehicle while the player is on foot: no vehicle on either side)
    check(game.stats.data().bulletsThatHit == 0 && game.stats.data().peopleKilled == 1 &&
          game.stats.data().weaponKills[5] == 0 && game.wanted.rating() == 0,
          "NPC collateral kills do not increase player accuracy, kill statistics or wanted rating");

    scene(game); gun = pistol();
    VehicleInfo info{}; const int32_t carPosition[3] = {0, 7 * 4096, 0};
    game.cars.emplace_back(); game.cars[0].init(info, 0, carPosition, 0, 0);
    game.cars[0].uid = 7; game.cars[0].hx = game.cars[0].hy = 4096;
    game.cars[0].lastDamagedBy = Game::kPlayerOnFoot; game.playerCar = 0;
    game.peds.peds.emplace_back(); auto& driver = game.peds.peds.back();
    driver.uid = 42; driver.type = 10; driver.vehicle = 7; driver.seat = 0; game.cars[0].seatUser[0] = 42;
    const int before = game.cars[0].health();
    Weapons_NpcFrame(game, game.peds.peds[0].body, gun, true, 41);
    check(game.cars[0].health() == before - 5 && game.player.health == 127 &&
          game.cars[0].lastDamagedBy == 0 && game.wanted.rating() == 0,
          "NPC shots hit the player's vehicle with quarter damage without inherited player attribution");
    gun = pistol(); Weapons_NpcFrame(game, game.peds.peds[0].body, gun, true, 41);
    check(game.wanted.rating() == 0, "repeated NPC damage to a cop's vehicle cannot register a player crime");

    for (int type : {0, 1}) {
        scene(game); game.player.pos[1] = 2 * 4096; Weapon melee(type);
        Weapons_NpcFrame(game, game.peds.peds[0].body, melee, true, 41);
        check(game.player.health == 126 && game.peds.peds[0].body.health == 127,
              "NPC fists and nightstick use melee damage without self damage");
        scene(game); game.player.pos[0] = 3 * 4096; game.player.pos[1] = 0; melee = Weapon(type);
        Weapons_NpcFrame(game, game.peds.peds[0].body, melee, true, 41);
        check(game.player.health == 127, "NPC melee respects the native facing cone");
        scene(game); game.player.pos[1] = 2 * 4096; CollisionTestAccess::wall(game.collision, 1); melee = Weapon(type);
        Weapons_NpcFrame(game, game.peds.peds[0].body, melee, true, 41);
        // HitStuffHelper tests the line of sight only when the attacker is the player (ClassId 0x36)
        check(game.player.health == 126, "NPC melee takes no line of sight: it reaches through a wall");
        scene(game); melee = Weapon(type); game.peds.peds.emplace_back();
        auto& bystander = game.peds.peds.back(); bystander.uid = 42; bystander.body.health = 5;
        bystander.body.pos[0] = bystander.body.pos[2] = 0; bystander.body.pos[1] = 2 * 4096;
        Weapons_NpcFrame(game, game.peds.peds[0].body, melee, true, 41);
        check(bystander.body.dead && game.stats.data().peopleKilled == 1 && game.stats.data().meleeKills == 0 &&
              game.wanted.rating() == 0, "NPC melee collateral kills also preserve player statistics and wanted rating");
    }
    scene(game); gun = pistol(); game.player.setArmour(10);
    Weapons_NpcFrame(game, game.peds.peds[0].body, gun, true, 41);
    check(game.player.armour == 0 && game.player.health == 127, "NPC shots pass through the player's normal armour rules");
    scene(game); gun = pistol(); GameTestAccess::arrested(game, true);
    Weapons_NpcFrame(game, game.peds.peds[0].body, gun, true, 41);
    check(game.player.health == 127 && gun.ammo == 4, "arrested players are protected from new NPC attacks");
    scene(game); gun = pistol(); game.peds.peds[0].body.dead = true;
    Weapons_NpcFrame(game, game.peds.peds[0].body, gun, true, 41);
    check(game.player.health == 127 && gun.ammo == 4, "dead NPCs cannot fire");
    scene(game); Weapon unsupported(17); unsupported.ammo = 5;
    Weapons_NpcFrame(game, game.peds.peds[0].body, unsupported, true, 41);
    check(game.player.health == 127 && unsupported.ammo == 5 && game.projectiles.list().empty(),
          "unsupported NPC weapon types cannot invoke player projectile paths");
    {   // Ped::SetKill: a mission ped stands, aims and fires its own pistol; the shots go through Damage
        scene(game); game.player.pos[1] = 100 * 4096; game.peds.peds.clear(); game.peds.peds.reserve(4);
        const int32_t at[3] = {0, 0, 0}, there[3] = {0, 10 * 4096, 0};
        const uint32_t shooter = game.peds.createMissionPed(game, 1, at), victim = game.peds.createMissionPed(game, 1, there);
        auto ped = [&](uint32_t uid) -> Pedestrians::Ped& { return *game.peds.find(uid); };
        std::copy(at, at + 3, ped(shooter).body.pos); std::copy(there, there + 3, ped(victim).body.pos);
        ped(shooter).body.health = ped(victim).body.health = 127;
        check(game.peds.giveWeapon(ped(shooter), 5, 50, false) && ped(shooter).script.weapons->current()->type == 5,
              "Ped::GiveWeapon gives the mission ped its own pistol");
        game.peds.setFireChance(ped(shooter), 100);
        check(!game.peds.setKill(ped(shooter), victim, 0x4000000), "a kill order that minds the drops is not taken");
        check(game.peds.setKill(ped(shooter), victim, 0x10C00000), "the mission's kill order is taken");
        game.peds.setProofs(ped(victim), true, false, false, false, false, true, false, false, false);
        const int ammo = ped(shooter).script.weapons->current()->ammo;
        for (int i = 0; i < 12; ++i) PedsTestAccess::script(game, ped(shooter));
        check(ped(shooter).script.weapons->current()->ammo < ammo && ped(shooter).body.fireDir[1] > 4000,
              "the ped aims at its target and fires");
        check(ped(victim).body.health == 127, "Entity::SetProofs' bullet proof stops the shots (cEntity::CanBeHit)");
        game.peds.setProofs(ped(victim), false, false, false, false, false, false, false, false, false);
        for (int i = 0; i < 12; ++i) PedsTestAccess::script(game, ped(shooter));
        check(ped(victim).body.health < 127, "without the proof the shots take the target's health");
        ped(victim).body.dead = true;
        PedsTestAccess::script(game, ped(shooter));
        check(ped(shooter).script.cur.kind == Pedestrians::Ped::Script::Order::None && !ped(shooter).script.fire.yoke.held,
              "a dead target ends the order and the fire is let go");
        // cPed::FireIfPossible: a shot rolled above the fire chance is fired to miss (no bullet, no ammunition)
        ped(victim).body.dead = false; ped(victim).body.health = 127;
        game.peds.setFireChance(ped(shooter), 0);
        game.peds.setKill(ped(shooter), victim, 0x10C00000);
        const int before = ped(shooter).script.weapons->current()->ammo;
        int misses = 0;
        for (int i = 0; i < 40; ++i) {
            PedsTestAccess::script(game, ped(shooter));
            misses += ped(shooter).script.fire.yoke.miss && ped(shooter).script.weapons->current()->state == 1;
        }
        check(misses > 0 && before - ped(shooter).script.weapons->current()->ammo <= 1 && ped(victim).body.health >= 107,
              "shots above the fire chance miss: the firing state without a bullet");
        game.peds.peds.clear();
    }
    {   // cUzi::CreateBullet for a ped: its own bullet and clip, cUzi::FireSfx (39) and cUzi::ReloadSfx (77) on the ped
        Player& gunman = scene(game);
        Weapon uzi(8); uzi.addAmmo(6);
        Weapons_NpcFrame(game, gunman, uzi, true, 41);
        check(game.player.health == 120 && gunman.health == 127 && uzi.ammo == 5 && uzi.clip == 2 && uzi.state == 1 &&
              gunman.weaponType == 8 && gunman.upperAim, "a ped's Uzi fires its own bullet at the player");
        check(SoundTestAccess::npcEvent(41, 39, gunman.pos) && SoundTestAccess::playerSilent() &&
              game.muzzleFlashes.count() == 1, "the Uzi's fire sound and muzzle flash are the ped's");
        bool reloaded = false;
        for (int i = 0; i < 30 && !reloaded; ++i) {
            Weapons_NpcFrame(game, gunman, uzi, true, 41);
            reloaded = SoundTestAccess::npcEvent(41, 77, gunman.pos);
        }
        check(reloaded && uzi.ammo == 3 && game.player.health < 120, "the Uzi empties its clip of 3, then reloads on the ped");
    }
    {   // cAK47::CreateBullet for a ped: its own bullet and clip, cAK47::FireSfx (3) and cAK47::ReloadSfx (74) on the ped
        Player& gunman = scene(game);
        Weapon ak(13); ak.addAmmo(6);
        Weapons_NpcFrame(game, gunman, ak, true, 41);
        check(game.player.health == 120 && gunman.health == 127 && ak.ammo == 5 && ak.clip == 2 && ak.state == 1 &&
              gunman.weaponType == 13 && gunman.upperAim, "a ped's AK47 fires its own bullet at the player");
        check(SoundTestAccess::npcEvent(41, 3, gunman.pos) && SoundTestAccess::playerSilent() &&
              game.muzzleFlashes.count() == 1, "the AK47's fire sound and muzzle flash are the ped's");
        bool reloaded = false;
        for (int i = 0; i < 30 && !reloaded; ++i) {
            Weapons_NpcFrame(game, gunman, ak, true, 41);
            reloaded = SoundTestAccess::npcEvent(41, 74, gunman.pos);
        }
        check(reloaded && ak.ammo == 3 && game.player.health < 120, "the AK47 empties its clip of 3, then reloads on the ped");
    }
    for (int sub : {0, 1, 2, 3}) {   // SetPedType's AK47 for cop subtype 1, Uzi for 2 and 3, in the armed response
        scene(game); game.peds.peds[0].subtype = sub; game.wanted.setLevel(6, false, true);
        PedsTestAccess::police(game);
        check(game.peds.peds[0].enforcer.weapon.type == (sub == 1 ? 13 : sub ? 8 : 5) && game.player.health < 127,
              "cop subtype 1 fires the AK47, 2 and 3 the Uzi they are given, subtype 0 the pistol");
        game.wanted.setLevel(0, false, true); PedsTestAccess::police(game);
    }
    {   // cPed::FirePrimary through a mission ped's own manager with the Uzi Ped::GiveWeapon hands it
        scene(game); game.player.pos[1] = 100 * 4096; game.peds.peds.clear(); game.peds.peds.reserve(4);
        const int32_t at[3] = {0, 0, 0}, there[3] = {0, 10 * 4096, 0};
        const uint32_t shooter = game.peds.createMissionPed(game, 1, at), victim = game.peds.createMissionPed(game, 1, there);
        auto ped = [&](uint32_t uid) -> Pedestrians::Ped& { return *game.peds.find(uid); };
        std::copy(at, at + 3, ped(shooter).body.pos); std::copy(there, there + 3, ped(victim).body.pos);
        ped(shooter).body.health = ped(victim).body.health = 127;
        check(game.peds.giveWeapon(ped(shooter), 8, 50, false) && ped(shooter).script.weapons->current()->type == 8,
              "Ped::GiveWeapon(8) puts the Uzi in the mission ped's hand");
        game.peds.setFireChance(ped(shooter), 100);
        check(game.peds.setKill(ped(shooter), victim, 0x10C00000), "the kill order is taken");
        for (int i = 0; i < 12; ++i) PedsTestAccess::script(game, ped(shooter));
        check(ped(shooter).script.weapons->current()->ammo < 50 && ped(victim).body.health < 127 &&
              ped(shooter).body.weaponType == 8, "the mission ped fires its Uzi at its target");
        game.peds.peds.clear();
    }
    {   // Ambient gang ped reactive Attack (cPed::HandleReaction -> cKill targeting kPlayerTarget): fires Uzi at player
        // and stops once the player is dead (cPlayer::IsArrestedOrDead)
        scene(game);
        game.player.dead = false; game.player.health = 127;
        game.player.pos[0] = 0; game.player.pos[1] = 8 * 4096; game.player.pos[2] = 0;
        auto& gang = game.peds.peds[0];
        gang.type = 2; gang.subtype = 1; gang.weapon = 8;
        gang.body.pos[0] = gang.body.pos[1] = gang.body.pos[2] = 0;
        game.peds.giveWeapon(gang, 8, 999, true);
        game.peds.setFireChance(gang, 100);
        gang.script.on = true;
        gang.script.reactiveAttack = true;
        gang.script.pending = {};
        gang.script.pending.kind = Pedestrians::Ped::Script::Order::Kill;
        gang.script.pending.target = Pedestrians::kPlayerTarget;
        gang.script.pending.flags = 0x0204041Bu;
        for (int i = 0; i < 12; ++i) PedsTestAccess::script(game, gang);
        check(game.player.health < 127 && gang.body.weaponType == 8,
              "reactive Attack cKill targeting kPlayerTarget fires the ped's Uzi at the player");
        game.player.dead = true;
        PedsTestAccess::script(game, gang);
        check(!gang.script.on && !gang.script.reactiveAttack,
              "reactive Attack cKill clears once the player is dead");
        game.peds.peds.clear();
    }
    {   // Ped::SetKill targeting the player: an unprovoked scripted order (setKillPlayer), the capability the gang
        // family and scripted enemies need. The same cKill task as a ped target, run for kPlayerTarget, hunts and
        // fires at the player and ends on cPlayer::IsArrestedOrDead.
        scene(game); game.player.pos[0] = 0; game.player.pos[1] = 8 * 4096; game.player.pos[2] = 0;
        game.player.dead = false; game.player.health = 127; game.peds.peds.clear(); game.peds.peds.reserve(2);
        const int32_t at[3] = {0, 0, 0};
        const uint32_t enemyUid = game.peds.createMissionPed(game, 1, at);
        auto& enemy = *game.peds.find(enemyUid);
        std::copy(at, at + 3, enemy.body.pos); enemy.body.health = 127;
        check(game.peds.giveWeapon(enemy, 8, 999, true) && enemy.script.weapons->current()->type == 8,
              "the mission ped is armed with its own Uzi");
        game.peds.setFireChance(enemy, 100);
        check(!game.peds.setKillPlayer(enemy, 0x04000000) && !game.peds.setKill(enemy, enemyUid, 0x04000000),
              "a kill-player order with a flag cKill's port leaves out is refused, like setKill");
        Pedestrians::Ped unarmed; unarmed.uid = enemyUid + 50;
        check(!game.peds.setKillPlayer(unarmed, 0x10C00000),
              "a ped with no weapon manager cannot take the order");
        check(!game.peds.setKill(enemy, Pedestrians::kPlayerTarget, 0x10C00000),
              "setKill still refuses the player as a ped target: the existing guard is untouched");
        check(game.peds.setKillPlayer(enemy, 0x10C00000) &&
              enemy.script.pending.kind == Pedestrians::Ped::Script::Order::Kill &&
              enemy.script.pending.target == Pedestrians::kPlayerTarget &&
              enemy.script.pending.flags == (0x10C00000u | 0x41Bu),
              "setKillPlayer creates a pending kill order on the player with the exact flags (flags | 0x41B)");
        PedsTestAccess::script(game, enemy);   // scriptOrders promotes the pending order to the running one
        check(enemy.script.cur.kind == Pedestrians::Ped::Script::Order::Kill &&
              enemy.script.cur.target == Pedestrians::kPlayerTarget && enemy.script.cur.flags == 0x10C0041Bu &&
              !enemy.script.reactiveAttack,
              "the running order targets the player with the exact flags and is not a reactive attack");
        const int ammo = enemy.script.weapons->current()->ammo;
        for (int i = 0; i < 12; ++i) PedsTestAccess::script(game, enemy);
        check(game.player.health < 127 && enemy.body.weaponType == 8 && enemy.body.fireDir[1] > 4000 &&
              enemy.script.weapons->current()->ammo < ammo,
              "the ped aims at the player, fires its Uzi and takes the player's health");
        game.player.dead = true;
        PedsTestAccess::script(game, enemy);
        check(enemy.script.cur.kind == Pedestrians::Ped::Script::Order::None && !enemy.script.fire.yoke.held,
              "a dead player ends the order and the fire is let go (cPlayer::IsArrestedOrDead)");
        game.peds.peds.clear();
    }
    {   // Ped::SetKillStrafe: to a point first, firing at the player all the way; there he waits for another order
        scene(game); game.player.pos[0] = 0; game.player.pos[1] = 8 * 4096; game.player.pos[2] = 0;
        game.player.dead = false; game.player.health = 127; game.peds.peds.clear(); game.peds.peds.reserve(2);
        const int32_t at[3] = {0, 0, 0}, side[3] = {6 * 4096, 0, 0};
        const uint32_t uid = game.peds.createMissionPed(game, 1, at);
        auto& enemy = *game.peds.find(uid);
        std::copy(at, at + 3, enemy.body.pos); enemy.body.health = 127;
        game.peds.giveWeapon(enemy, 8, 999, true);
        game.peds.setFireChance(enemy, 100);
        check(!game.peds.setKillStrafe(enemy, Pedestrians::kPlayerTarget, side, 0x04000000) &&
              game.peds.setKillStrafe(enemy, Pedestrians::kPlayerTarget, side, 0), "the order is taken");
        PedsTestAccess::script(game, enemy);
        check(enemy.script.cur.flags == 0xC0041Bu && enemy.script.kill.state == 5, "with the flags its constructor adds");
        for (int i = 0; i < 12; ++i) PedsTestAccess::script(game, enemy);
        check(std::abs((int16_t)(enemy.body.heading() - 0x4000)) < 0x800, "he makes for the point, across the way to the player");
        check(game.player.health < 127 && enemy.body.fireDir[1] > 4000, "and fires at the player as he goes");
        std::copy(side, side + 3, enemy.body.pos);
        PedsTestAccess::script(game, enemy);
        check(enemy.script.kill.state == 5 && enemy.script.kill.sub == Pedestrians::Ped::Script::KillTask::NoSub,
              "at the point his goto is done");
        for (int i = 0; i < 3; ++i) PedsTestAccess::script(game, enemy);
        check(enemy.script.cur.kind == Pedestrians::Ped::Script::Order::Kill && !enemy.script.fire.yoke.held,
              "and he holds his fire until another order comes");
        // cPed::FirePrimary: the last shot raises the out of ammo list, on which a script gives him more
        int told = 0;
        const auto hears = std::make_shared<int>();
        gEventManager().process();
        const script::Ped handle = script::Ped::Of(game, uid);   // (the last handle gone would take him with it)
        handle.WhenOutOfAmmo(CallBack{hears, [&] { ++told; }});
        enemy.script.weapons->current()->ammo = 2; enemy.script.weapons->current()->clip = 1;
        game.peds.setKillPlayer(enemy, 0x10C00000);
        for (int i = 0; i < 40; ++i) { PedsTestAccess::script(game, enemy); ++gEventManager().frameCounter; gEventManager().process(); }
        check(told == 1 && enemy.script.weapons->current()->type == 0, "his last round fired, the script hears of it and he has his fists");
        game.peds.peds.clear();
    }
    SoundTestAccess::prepare(); std::filesystem::remove_all(dir); SDL_Quit();
    return failures ? 1 : 0;
}
