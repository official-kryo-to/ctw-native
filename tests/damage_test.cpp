// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The damage dispatch on synthetic peds and a synthetic player: no game data.
#define SDL_MAIN_HANDLED
#include "damage.h"
#include "game.h"
#include <SDL.h>
#include <cstdio>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

static void reset(Game& g) {
    g.peds.clear();
    g.cars.clear();
    g.playerCar = -1;
    g.player = Player{};
    g.player.health = 127;
    g.player.dead = false;
}

static Pedestrians::Ped* addPed(Game& g, uint32_t uid) {
    Pedestrians::Ped p;
    p.uid = uid;
    p.type = 1;
    p.body.playerControlled = false;
    p.body.health = 127;
    g.peds.peds.push_back(std::move(p));
    return &g.peds.peds.back();
}

static DamageInfo bullet(uint32_t damage, int effect) {
    DamageInfo i = DamageInfo::from(DamageInfo::LocalPlayer, 0, damage, 1);
    i.dir[1] = 4096;
    i.effect = effect;
    i.fatalEffect = 2;
    i.weaponType = 3;
    return i;
}

int main() {
    SDL_Init(0);
    Game& g = TheGame();

    // a ped: FixDamageForArmour (scale 100), SetHealth, and the response to a hit that does not kill (effect 1: state 6)
    reset(g);
    Pedestrians::Ped* ped = addPed(g, 1);
    DamageTarget onPed;
    onPed.ped = ped;
    Damage(g, onPed, bullet(30, 1));
    check(ped->body.health == 97 && !ped->body.dead, "a bullet takes its damage from the ped's health");
    check(ped->body.reacting() && ped->deadFrames == 0, "effect 1 knocks the ped down (state 6)");
    const int stats = g.stats.data().bulletsThatHit;
    Damage(g, onPed, bullet(10, 0));
    check(ped->body.health == 87 && g.stats.data().bulletsThatHit == stats + 1, "the player's bullets are counted");

    // a kill: SetHealth(0), the fall, the stats of HandlePreDead
    const auto killed = g.stats.data().peopleKilled;
    Damage(g, onPed, bullet(200, 0));
    check(ped->body.dead && ped->body.health == 0 && ped->body.reacting(), "a fatal bullet kills the ped and starts its fall");
    check(g.stats.data().peopleKilled == killed + 1, "the player's kill is counted");
    Damage(g, onPed, bullet(5, 0));
    check(ped->body.health == 0 && g.stats.data().peopleKilled == killed + 1, "a dead ped takes nothing more");

    // flags2C bit 4 leaves the ped one point
    reset(g);
    ped = addPed(g, 2);
    onPed.ped = ped;
    DamageInfo spare = bullet(500, 0);
    spare.flags2C = 0x10;
    Damage(g, onPed, spare);
    check(ped->body.health == 1 && !ped->body.dead, "a lethal hit with +0x2C bit 4 leaves one health point");

    // CanBeHit: a ped in a closed vehicle is not hit, one on foot is
    reset(g);
    ped = addPed(g, 3);
    onPed.ped = ped;
    Vehicle car;
    car.uid = 77;
    g.cars.push_back(car);
    ped->vehicle = 77;
    check(!Damage_CanBeHit(g, onPed, bullet(10, 0)), "a ped in a closed vehicle cannot be hit");
    Damage(g, onPed, bullet(10, 0));
    check(ped->body.health == 127, "so it loses nothing");
    ped->vehicle = 0;
    check(Damage_CanBeHit(g, onPed, bullet(10, 0)), "a ped on foot can");

    // the player: cPlayer::Damage halves a bullet, cPed::Damage takes gPlayerDamagePercent (75) of it
    reset(g);
    DamageTarget onPlayer;
    onPlayer.player = true;
    Damage(g, onPlayer, bullet(40, 0));
    check(g.player.health == 127 - 15, "a bullet of 40 does 20 to the player, 75 percent of it 15");
    Damage(g, onPlayer, bullet(1, 0));
    check(g.player.health == 127 - 16, "one point stays one point");
    g.player.setArmour(10);
    Damage(g, onPlayer, bullet(40, 0));
    check(g.player.armour == 0 && g.player.health == 127 - 16 - 7, "armour absorbs first: 20 less 10 leaves 10, 75 percent is 7");

    // the water jet: type 13 does no damage and knocks down (effect 3, state 14); the source is no entity
    reset(g);
    ped = addPed(g, 4);
    onPed.ped = ped;
    DamageInfo jet = DamageInfo::from(DamageInfo::NoSource, 0, 0, 13);
    jet.dir[0] = 0x7000;
    jet.effect = 3;
    Damage(g, onPed, jet);
    check(ped->body.health == 127 && ped->body.reacting() && ped->deadFrames == 0, "a water jet knocks a ped down unhurt");

    // a hit from a friend does nothing (cPed::IsFriendOf through the ped's record): none are loaded here, so a ped
    // that is its own source (not a friend check) still takes damage
    reset(g);
    ped = addPed(g, 5);
    onPed.ped = ped;
    DamageInfo own = DamageInfo::from(DamageInfo::PedSource, 5, 10, 1);
    Damage(g, onPed, own);
    check(ped->body.health == 117, "a ped hit by itself takes the damage");

    // a vehicle: a bullet does a quarter, a rocket (type 10) the whole damage; SetPlayerDamageStatus(1) refuses what is
    // not the player's
    reset(g);
    Vehicle target;
    target.uid = 9;
    g.cars.push_back(target);
    DamageTarget onCar;
    onCar.car = &g.cars[0];
    const int full = g.cars[0].health();
    Damage(g, onCar, bullet(40, 0));
    check(g.cars[0].health() == full - 10, "a bullet does a quarter of its damage to a vehicle");
    DamageInfo rocket = DamageInfo::from(DamageInfo::LocalPlayer, 0, 100, 10);
    Damage(g, onCar, rocket);
    check(g.cars[0].health() == full - 110, "a rocket's direct hit does its whole damage");
    g.cars[0].playerDamageOnly = true;
    DamageInfo npc = DamageInfo::from(DamageInfo::NoSource, 0, 100, 10);
    Damage(g, onCar, npc);
    check(g.cars[0].health() == full - 110 && !Damage_CanBeHit(g, onCar, npc), "a vehicle that only the player can hurt refuses others");
    Damage(g, onCar, rocket);
    check(g.cars[0].health() == full - 210, "and takes the player's");
    ped = addPed(g, 8);
    onPed.ped = ped;
    rocket.damage = 500;
    Damage(g, onPed, rocket);
    check(ped->body.dead, "a rocket's direct hit kills a ped");

    std::fprintf(stderr, failures ? "damage test: %d failures\n" : "damage test ok\n", failures);
    return failures ? 1 : 0;
}
