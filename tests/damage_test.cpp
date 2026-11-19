// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The damage dispatch on synthetic peds and a synthetic player: no game data.
#define SDL_MAIN_HANDLED
#include "damage.h"
#include "game.h"
#include "lookups.h"
#include "particles.h"
#include "random.h"
#include <SDL.h>
#include <cstdio>
#include <filesystem>
#include <fstream>

struct PlayerTestAccess {
    static int reaction(const Player& p) { return p.reaction_; }
};

struct ParticlesTestAccess {
    static int active(const Emitter& e) { return e.alive_; }
    static const Particle* first(const Emitter& e) {
        for (const Particle& p : e.parts_) if (p.active) return &p;
        return nullptr;
    }
    static void step(Emitter& e, Particle& p) { e.updateParticle(p); }
    static int count(const Emitter& e, uint16_t colour) {
        int n = 0;
        for (const Particle& p : e.parts_) n += p.active && p.colour == colour;
        return n;
    }
    static Particle& firstMutable(Emitter& e) {
        for (Particle& p : e.parts_) if (p.active) return p;
        return e.parts_.front();
    }
};

struct VehicleTestAccess {   // Vehicle::onCollision against the world
    static void collide(Vehicle& v, const int32_t f[3]) { v.onCollision(f, nullptr); }
};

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

    // cVehicle::Damage's hit effects: the player's bullet from ten units along x throws a spark and a shrapnel flake
    // one unit from the car towards him (the general particle controller's emitters at the origin)
    {
        const int32_t origin[3] = {0, 0, 0};
        g.sparks = TheParticles().add<SparksEmitter>(origin);
        g.shrapnel = TheParticles().add<ShrapnelEmitter>(origin, 0x14, false);
        // a synthetic palette table: palette 2's colour 6 is 0x2468
        g.vehiclePalettes.assign(4 * 32, 0);
        g.vehiclePalettes[2 * 32 + 0xC] = 0x68;
        g.vehiclePalettes[2 * 32 + 0xD] = 0x24;
        reset(g);
        VehicleInfo info{};
        Vehicle car;
        car.init(info, 0, origin, 0, 2);
        car.uid = 21;
        g.cars.push_back(car);
        onCar.car = &g.cars[0];
        g.player.pos[0] = 10 * 4096; g.player.pos[1] = 0; g.player.pos[2] = 0;
        check(g.cars[0].shrapnelColour == 0xFFFF, "a vehicle missing from the shrapnel table keeps 0xFFFF");
        Damage(g, onCar, bullet(40, 0));
        check(ParticlesTestAccess::active(*g.sparks) == 1, "a bullet hit on a car throws one spark");
        check(ParticlesTestAccess::active(*g.shrapnel) == 1, "and one shrapnel flake");
        if (const Particle* p = ParticlesTestAccess::first(*g.shrapnel)) {
            // at (1, 0, 0) x 1/7 of the range; dir 0x333 along x: angle -ATan2(-0x333, 0) = 16383; size
            // (0x1A6 = 0.1 + 0.1 x 0x333^2) x inv 36 >> 12 = 3; jittered velocity within +-0.1 of dir, scaled
            check(p->p[0] == 36 && p->p[1] == 0 && p->p[2] == 0, "the flake starts one unit towards the shooter");
            check(p->colour == 0x2468, "a car without its own colour throws its palette's colour 6");
            check(p->alpha == 0x1D && p->life == 0x14 && p->spin == 0 && p->grow == 0, "alpha 29 for 20 frames, no spin");
            check(p->angle == 16383 && p->size == 3, "turned along its throw and sized by its length");
            check(p->v[0] >= 3 && p->v[0] <= 10 && p->v[1] >= -4 && p->v[1] <= 3, "thrown along x within the jitter");
        }
        // a taser (type 3) is not one of the types (mask 0x1807) that throw anything
        DamageInfo taser = DamageInfo::from(DamageInfo::LocalPlayer, 0, 10, 3);
        Damage(g, onCar, taser);
        check(ParticlesTestAccess::active(*g.sparks) == 1 && ParticlesTestAccess::active(*g.shrapnel) == 1,
              "a taser hit throws no spark and no flake");
        // a source within 0x29 on x + y: the effects start at the source itself, unnormalised
        g.player.pos[0] = 0x10; g.player.pos[1] = 0x10; g.player.pos[2] = 0;
        Damage(g, onCar, bullet(4, 0));
        check(ParticlesTestAccess::active(*g.shrapnel) == 2, "a hit from close by throws another flake");

        // the table (vehicle_tables.bin) gives vehicle 40 its own colour, which wins over the palette
        const auto dir = std::filesystem::current_path() / "damage-test-data";
        std::filesystem::create_directories(dir);
        {
            std::ofstream f(dir / "vehicle_tables.bin", std::ios::binary);
            uint8_t ids[54] = {};
            uint16_t colours[54] = {};
            for (uint8_t& id : ids) id = 0xFF;
            ids[5] = 40; colours[5] = 0x1357;
            f.write("CTWVEH01", 8);
            f.write((const char*)ids, sizeof ids);
            f.write((const char*)colours, sizeof colours);
        }
        check(LoadVehicleTables(dir.string()), "a synthetic vehicle table loads");
        reset(g);
        Vehicle own;
        own.init(info, 40, origin, 0, 2);
        own.uid = 22;
        g.cars.push_back(own);
        onCar.car = &g.cars[0];
        check(g.cars[0].shrapnelColour == 0x1357, "cVehicle::cVehicle takes vehicle 40's shrapnel colour from the table");
        g.player.pos[0] = 0; g.player.pos[1] = -10 * 4096; g.player.pos[2] = 0;
        const int before = ParticlesTestAccess::active(*g.shrapnel);
        Damage(g, onCar, bullet(40, 0));
        check(ParticlesTestAccess::active(*g.shrapnel) == before + 1, "the own-colour car throws a flake");
        check(ParticlesTestAccess::count(*g.shrapnel, 0x1357) == 1, "in the table's colour, not the palette's");
        std::filesystem::remove_all(dir);

        // a flickering emitter shows white one frame in three; the controller's does not flicker
        ShrapnelEmitter flicker(origin, 4, true);
        const int16_t up[3] = {0, 0, 0x333};
        flicker.addParticle(origin, up, 0x0421, 0x14, 0x1000);
        Particle& q = ParticlesTestAccess::firstMutable(flicker);
        bool white = false, coloured = false;
        for (int i = 0; i < 60; ++i) {
            q.life = 0x14;
            ParticlesTestAccess::step(flicker, q);
            white |= q.colour == 0x7FFF;
            coloured |= q.colour == 0x0421;
        }
        check(white && coloured, "a flickering flake alternates between white and its colour");
        Particle& c = ParticlesTestAccess::firstMutable(*g.shrapnel);
        const uint16_t was = c.colour;
        c.life = 0x14;
        ParticlesTestAccess::step(*g.shrapnel, c);
        check(c.colour == was, "the controller's flakes keep their colour");
        TheParticles().remove(g.sparks);
        TheParticles().remove(g.shrapnel);
        g.sparks = nullptr;
        g.shrapnel = nullptr;
    }

    {   // cPed::CutPedInHalf: a kill with a fatal effect gets that effect's response, forced over the fall, at strength 10
        // (4 for a blast on the player); then, for a ped that may be cut (+0x338 bit 20), the cut's rolls: none for the
        // minigun, Rand16Critical(0x1E) for the chainsaw, Rand16Critical(0) for a blast and, when it is odd, the limbs'
        // roll off the water. Each roll shifts the critical generator by one step against a ped that may not be cut.
        const int32_t north[3] = {0, 4096, 0};   // (heading 0: the speed is along y alone)
        struct Kill { int reaction; int32_t vel[3]; uint32_t next; bool dead; };
        auto kill = [&](uint32_t seed, int type, uint32_t damage, int effect, int fatal, bool cuttable, bool player) {
            reset(g);
            DamageTarget t;
            Player* body = &g.player;
            if (player) t.player = true;
            else { t.ped = addPed(g, 70); body = &t.ped->body; }
            body->cuttable = cuttable;
            DamageInfo i = DamageInfo::from(DamageInfo::LocalPlayer, 0, damage, type);
            for (int k = 0; k < 3; ++k) i.dir[k] = north[k];
            i.effect = effect;
            i.fatalEffect = fatal;
            i.weaponType = 0x1D;
            RandInit(seed);
            Damage(g, t, i);
            Kill r{PlayerTestAccess::reaction(*body), {body->vel[0], body->vel[1], body->vel[2]}, Rand16Critical(0), body->dead};
            body->bloodSpray = nullptr;
            return r;
        };
        auto step = [](uint32_t s) { return s * 0x5D588B65u + 0x269EC3u; };
        // a bullet hit that does not kill: effect 1 at cPed::Damage's strength 20 gives the unit (fastsin(0x4000))
        const Kill hit = kill(1, 1, 5, 1, 2, true, false);
        const int32_t unit = hit.vel[1] / 20;
        check(!hit.dead && hit.reaction == 6 && hit.vel[1] == unit * 20 && unit > 4000, "a bullet hit's state 6 at strength 20");

        // the chainsaw's killing cut (type 12, fatal effect 1): state 6 at 10 units a second, not the fall
        const Kill cut = kill(7, 12, 0x12C, 1, 1, true, false), whole = kill(7, 12, 0x12C, 1, 1, false, false);
        check(cut.dead && cut.reaction == 6, "the chainsaw's kill throws the ped back (state 6) instead of the fall");
        check(cut.vel[0] == 0 && cut.vel[1] == unit * 10,
              "at the cut's strength 10, half a bullet hit's 20");
        check(whole.reaction == 6 && whole.vel[1] == cut.vel[1], "a ped that may not be cut gets the same response");
        check(cut.next == step(whole.next), "the chainsaw's cut rolls once more (Rand16Critical(0x1E), the arms)");

        // the minigun (type 2, fatal effect 2): state 7, 20 along and 10 up, the cut without a roll
        const Kill shot = kill(9, 2, 200, 0, 2, true, false), spared = kill(9, 2, 200, 0, 2, false, false);
        check(shot.dead && shot.reaction == 7 && shot.vel[1] == unit * 20 && shot.vel[2] == 10 * 4096,
              "a minigun kill throws the ped (state 7) at strength 10");
        check(shot.next == spared.next, "the minigun always cuts, rolling nothing");

        // a blast (type 6): Rand16Critical(0) decides the cut; an odd one rolls the limbs too (no collision: off the water)
        int once = 0, twice = 0;
        for (uint32_t seed = 1; seed <= 16; ++seed) {
            const Kill b = kill(seed, 6, 200, 2, 2, true, false), n = kill(seed, 6, 200, 2, 2, false, false);
            check(b.reaction == 7 && b.vel[2] == 10 * 4096, "a blast kill throws the ped at strength 10");
            if (b.next == step(n.next)) ++once;
            else if (b.next == step(step(n.next))) ++twice;
        }
        check(once && twice && once + twice == 16, "a blast's cut roll, and the limbs' roll after an odd one");

        // the player: strength 4 for a blast, and none of the cut
        const Kill me = kill(5, 7, 1000, 2, 2, true, true), meToo = kill(5, 7, 1000, 2, 2, false, true);
        check(me.dead && me.reaction == 7 && me.vel[2] == 4 * 4096, "a blast kills the player at strength 4");
        check(me.next == meToo.next, "the player is never cut");

        // cPed::Damage's own strengths: 3 for the taser's effect 1
        const Kill jolt = kill(3, 3, 1, 1, 6, true, false);
        check(!jolt.dead && jolt.reaction == 6 && jolt.vel[1] == unit * 3,
              "the taser's effect 1 at strength 3");
        reset(g);
    }

    // cVehicle::Damage's knock-off: a punch (type 0) on a bike with a rider throws him off (KnockOffDriver);
    // a bullet on the same bike, or a punch on a car, leaves the driver in his seat
    {
        auto ride = [&](bool bike, uint32_t pedUid, uint32_t carUid) {
            VehicleInfo info{};
            info.raw[0] = bike ? 1 : 0;   // the info's type: 1 is a cBike
            const int32_t at[3] = {0, 0, 0};
            Vehicle v;
            v.init(info, 0, at, 0, 0);
            v.uid = carUid;
            g.cars.push_back(v);
            Pedestrians::Ped* rider = addPed(g, pedUid);
            rider->vehicle = carUid;
            rider->seat = 0;
            rider->body.hidden = true;
            g.cars.back().seatUser[0] = (int)pedUid;
            return rider;
        };
        reset(g);
        g.peds.peds.reserve(8);
        Pedestrians::Ped* biker = ride(true, 41, 301);
        DamageTarget onBike;
        onBike.car = &g.cars[0];
        DamageInfo punch = DamageInfo::from(DamageInfo::LocalPlayer, 0, 10, 0);
        punch.dir[0] = 4096;
        DamageInfo shot = DamageInfo::from(DamageInfo::LocalPlayer, 0, 10, 1);
        Damage(g, onBike, shot);
        check(biker->vehicle == 301 && g.cars[0].seatUser[0] == 41, "a bullet on a bike leaves its rider on it");
        Damage(g, onBike, punch);
        check(biker->vehicle == 0 && biker->seat == -1 && g.cars[0].seatUser[0] == -1 && !biker->body.hidden,
              "a punch on a bike knocks its rider off");
        check(biker->body.health == 126 && biker->body.reacting(), "with KnockOffDriver's one-point type-21 hit");
        reset(g);
        g.peds.peds.reserve(8);
        Pedestrians::Ped* driver = ride(false, 42, 302);
        DamageTarget onCar2;
        onCar2.car = &g.cars[0];
        Damage(g, onCar2, punch);
        check(driver->vehicle == 302 && g.cars[0].seatUser[0] == 42, "a punch on a car leaves its driver inside");
    }

    // cVehicle::Damage's TryToTriggerAlarm(false): a hit on a parked generated car with a hotwire class sets its alarm
    // off before CanBeHit, so even a hit the car refuses does; not with its engine running
    {
        reset(g);
        VehicleInfo info{};
        const int32_t at[3] = {0, 0, 0};
        Vehicle parked;
        parked.init(info, 0, at, 0, 0);
        parked.uid = 401;
        parked.setHotWireMode(1);   // a hotwire class on a generated car (+0x944 bits 11 to 13)
        g.cars.push_back(parked);
        DamageTarget onParked;
        onParked.car = &g.cars[0];
        DamageInfo punch = DamageInfo::from(DamageInfo::LocalPlayer, 0, 10, 0);
        Damage(g, onParked, punch);
        check(g.cars[0].alarmTimer == 0xFF, "a punch on a parked generated car sets its alarm off");
        g.cars[0].alarmTimer = 0;
        g.cars[0].playerDamageOnly = true;
        DamageInfo stranger = DamageInfo::from(DamageInfo::NoSource, 0, 10, 0);
        const int health = g.cars[0].health();
        Damage(g, onParked, stranger);
        check(g.cars[0].alarmTimer == 0xFF && g.cars[0].health() == health,
              "a hit the car refuses (CanBeHit) still sets the alarm off first");
        g.cars[0].alarmTimer = 0;
        g.cars[0].engineOn = true;
        Damage(g, onParked, punch);
        check(g.cars[0].alarmTimer == 0, "a car with its engine running has no alarm to set off");
    }

    // the type-8 Damage of a collision (Vehicle::onCollision) sets a parked generated car's alarm off before its CanBeHit
    {
        VehicleInfo heavy{};
        heavy.raw[0x51] = 0x10;   // mass 0x1000 (info +0x50): the inverse mass 0x1000
        const int32_t at[3] = {0, 0, 0};
        Vehicle hit;
        hit.init(heavy, 0, at, 0, 0);
        hit.setHotWireMode(1);
        const int32_t knock[3] = {450 * 4096, 0, 0}, nudge[3] = {10 * 4096, 0, 0};
        VehicleTestAccess::collide(hit, nudge);
        check(hit.alarmTimer == 0, "a nudge too soft to damage the car sets no alarm off");
        const int health = hit.health();
        VehicleTestAccess::collide(hit, knock);
        check(hit.alarmTimer == 0xFF && hit.health() < health, "a crash into a parked generated car sets its alarm off");
        Vehicle guarded;
        guarded.init(heavy, 0, at, 0, 0);
        guarded.setHotWireMode(1);
        guarded.playerDamageOnly = true;
        const int guardedHealth = guarded.health();
        VehicleTestAccess::collide(guarded, knock);
        check(guarded.alarmTimer == 0xFF && guarded.health() == guardedHealth,
              "even when its CanBeHit then refuses the damage");
    }

    std::fprintf(stderr, failures ? "damage test: %d failures\n" : "damage test ok\n", failures);
    return failures ? 1 : 0;
}
