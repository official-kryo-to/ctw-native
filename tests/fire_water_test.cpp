// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Attached and loose fire behaviour over synthetic land and water.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "projectiles.h"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <memory>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct CollisionTestAccess {
    static void ground(Collision& collision, bool water) {
        collision.cells_.clear();
        auto cell = std::make_unique<Collision::Cell>();
        cell->loaded = true;
        // At the origin, cell (70, 50) and the first ground-map square are used.
        cell->groundMap.assign(400, water ? 0xAA : 0x55); // type 2 water or type 1 land
        collision.cells_[70 * 100 + 50] = std::move(cell);
    }
};

struct ProjectilesTestAccess {
    // cMolotov::OnCollision with the car at index `car`, the molotov coming down on its roof
    static void collide(Game& g, Projectiles::Projectile& p, int car) {
        const int32_t normal[3] = {0, 0, 0x1000};
        g.projectiles.onCollision(g, p, normal, car, false);
    }
    // a static collision with the water (the record's surface 2)
    static void water(Game& g, Projectiles::Projectile& p) {
        const int32_t normal[3] = {0, 0, 0x1000};
        g.projectiles.onCollision(g, p, normal, -1, true);
    }
    static void destroy(Game& g, Projectiles::Projectile& p) { g.projectiles.destroy(g, p); }
};

struct GameTestAccess {
    static std::vector<Game::Explosion>& explosions(Game& g) { return g.explosions_; }
    static void waterExplosion(Game& g, Game::Explosion& e) { g.processWaterExplosion(e); }
    static std::vector<Game::Smoke>& smokes(Game& g) { return g.smokes_; }
    static void processSmokes(Game& g) { g.processSmokes(); }
};

struct VehicleTestAccess {
    static int32_t pendingLift(Vehicle& c) { c.recalcKinematics(); return c.vel[2]; }
    static void launched(Vehicle& c) { c.burnout_ = 3; c.playerDriving_ = true; c.hx = 0x1000; }
};

static void reset(Game& g, bool water) {
    g.fires.clear();
    g.peds.clear();
    g.cars.clear();
    g.player = Player{};
    std::fill(g.player.pos, g.player.pos + 3, 0);
    g.player.health = 127;
    g.player.dead = false;
    g.player.hidden = false;
    CollisionTestAccess::ground(g.collision, water);
    g.frame = 0;
}

static void addPed(Game& g, uint32_t uid) {
    Pedestrians::Ped p;
    p.uid = uid;
    p.body.playerControlled = false;
    p.body.pos[0] = p.body.pos[1] = p.body.pos[2] = 0;
    p.body.health = 127;
    g.peds.peds.push_back(std::move(p));
}

static void addCar(Game& g, uint32_t uid) {
    Vehicle c;
    c.uid = uid;
    c.pos[0] = c.pos[1] = c.pos[2] = 0;
    c.right[0] = 0x1000; c.right[1] = c.right[2] = 0;
    c.fwd[0] = c.fwd[2] = 0; c.fwd[1] = 0x1000;
    c.up[0] = c.up[1] = 0; c.up[2] = 0x1000;
    g.cars.push_back(std::move(c));
}

int main() {
    SDL_Init(0);
    Game& g = TheGame();

    reset(g, false);
    const int32_t at[3] = {0, 0, 0};
    g.fires.start(g, at, Fires::None, 0, 20, 0, false, false);
    g.fires.process(g);
    check(g.fires.burning(Fires::None, 0), "a loose fire over land remains eligible for burning");
    check(!g.fires.list().empty(), "a loose fire over land is not extinguished on its first process");

    reset(g, true);
    g.fires.start(g, at, Fires::None, 0, 20, 0, false, false);
    g.fires.process(g);
    check(g.fires.list().empty(), "a loose fire over water keeps its first-process extinguish behaviour");

    reset(g, false);
    addPed(g, 7);
    g.fires.start(g, at, Fires::Ped, 7, -1, 1, false, true);
    g.fires.process(g);
    check(g.fires.burning(Fires::Ped, 7), "an attached pedestrian fire remains active on land");
    check(g.peds.peds[0].body.health == 126, "an attached pedestrian fire damages its owner on land");

    reset(g, true);
    addPed(g, 7);
    g.fires.start(g, at, Fires::Ped, 7, -1, 1, false, true);
    g.fires.process(g);
    check(!g.fires.burning(Fires::Ped, 7), "a pedestrian fire is extinguished over water");
    check(g.peds.peds[0].body.health == 127, "a pedestrian fire over water causes no damage");

    reset(g, true);
    g.fires.start(g, at, Fires::Player, 0, -1, 1, false, true);
    g.fires.process(g);
    check(!g.fires.burning(Fires::Player, 0) && g.player.health == 127,
          "a player fire is extinguished over water before player damage");

    reset(g, true);
    addCar(g, 9);
    g.fires.start(g, at, Fires::Car, 9, 300, 2, false, true);
    g.fires.process(g);
    check(!g.fires.burning(Fires::Car, 9), "a vehicle fire is extinguished over water");

    // cFountainStream::OnCollision: a person in the jet is knocked into state 14 and given the reference
    // velocity (the fixed 7-unit diagonal and four times the upward jet); no health is lost.
    {
        reset(g, false);
        g.player.pos[0] = 0x1000 + Player::kRadius + 1;   // just clear of the 1 x 1 box
        addPed(g, 11);
        const int16_t up[3] = {0, 0, 0x2000};
        Fountain fountain(at, up);
        fountain.process(g);
        const Pedestrians::Ped& p = g.peds.peds[0];
        check(p.body.reacting() && p.deadFrames == 0, "a fountain jet knocks a standing pedestrian down");
        check(p.body.vel[0] == 0x7000 && p.body.vel[1] == 0x7000 && p.body.vel[2] == 0x8000,
              "a fountain jet sets the reference push velocity");
        check(p.body.health == 127, "a fountain jet does no damage");
        check(!g.player.reacting() && g.player.vel[0] == 0, "a fountain does not reach a player clear of its box");
        g.player.pos[0] = 0x1000 + Player::kRadius;
        fountain.process(g);
        check(g.player.reacting(), "a fountain reaches the player touching its box");
    }
    // Vehicles over the jet receive eight times its velocity as a type-1 force at the fountain's base.
    {
        reset(g, false);
        g.player.pos[0] = 50 * 4096;
        addCar(g, 12);
        const int16_t up[3] = {0, 0, 0x2000};
        Fountain fountain(at, up);
        fountain.process(g);
        check(VehicleTestAccess::pendingLift(g.cars[0]) > 0, "a fountain jet lifts a vehicle standing over it");
    }
    // CWaterCannon::PutOutFires: a fire under the stream loses two health a frame and goes out at zero.
    {
        reset(g, false);
        g.player.pos[0] = 50 * 4096;
        const int32_t beside[3] = {0x800, 0, 0};
        g.fires.start(g, beside, Fires::None, 0, -1, 0, false, false);
        const int16_t up[3] = {0, 0, 0x2000};
        Fountain fountain(at, up);
        int frames = 0;
        for (; frames < 100 && !g.fires.list().empty(); ++frames) {
            fountain.process(g);
            g.fires.process(g);
            ++g.frame;
        }
        check(g.fires.list().empty() && frames > 60 && frames < 70,
              "a fire beside a fountain is put out after its 127 health is worn down two at a time");
    }

    // cWheeledVehicle::AddSkidmarks: a launched burnout drops a short fire at each back wheel every frame
    {
        reset(g, false);
        addCar(g, 13);
        VehicleTestAccess::launched(g.cars[0]);
        Vehicles_AddSkidmarks(g, g.cars[0]);
        check(g.fires.list().size() == 2 && g.fires.list()[0].style == 5 && g.fires.list()[0].life >= 20 &&
              g.fires.list()[0].life < 40, "a launched burnout leaves a style-5 flame at each back wheel");
    }

    // cMolotov::OnCollision on a car: AttachFire(true, 300) puts the engine-end fire (emitter, 0.45 x the half length
    // ahead and 0.25 up); AttachFire(false, 300) the centre one (0.25 up). A second hit puts both out and relights them.
    {
        reset(g, false);
        addCar(g, 14);
        g.cars[0].hy = 0x1000;
        Projectiles::Projectile molotov;
        molotov.kind = Projectiles::Molotov;
        ProjectilesTestAccess::collide(g, molotov, 0);
        check(molotov.hitCar && g.fires.burning(Fires::Car, 14), "a molotov that hits a car sets it alight");
        const std::vector<Fires::Fire>& fl = g.fires.list();
        check(fl.size() == 2 && fl[0].attach == Fires::Car && fl[0].uid == 14 && fl[0].emitterWanted && fl[0].life == 300 &&
              fl[0].offset[0] == 0 && fl[0].offset[1] == 0x733 && fl[0].offset[2] == 0x400 && fl[0].carSlot == 0,
              "the engine-end fire is 0.45 x the half length ahead, 0.25 up, with an emitter, for 300 frames");
        check(fl.size() == 2 && fl[1].uid == 14 && !fl[1].emitterWanted && fl[1].offset[1] == 0 &&
              fl[1].offset[2] == 0x400 && fl[1].life == 300 && fl[1].carSlot == 1,
              "the centre fire has no emitter and sits 0.25 up");
        check(molotov.vel[0] == 0 && molotov.vel[1] == 0 && molotov.vel[2] == 0 && molotov.lifetime == 0,
              "the molotov stops and expires on the car");
        ProjectilesTestAccess::collide(g, molotov, 0);
        const std::vector<Fires::Fire>& again = g.fires.list();
        check(again.size() == 4 && again[0].out && again[1].out && !again[2].out && !again[3].out &&
              again[2].carSlot == 0 && again[3].carSlot == 1,
              "a second molotov puts the car's burning fires out and lights new ones in both slots");
    }

    // cGrenade::OnCollision and cMolotov::OnCollision in water: one type-9 splash at the projectile, scale 0x800 (a
    // projectile owner), no direction; the grenade slows to 1/32, the molotov's timer ends; nothing more once in water
    {
        GameTestAccess::explosions(g).clear();
        Projectiles::Projectile grenade;
        grenade.kind = Projectiles::Grenade;
        grenade.pos[0] = 3 * 4096; grenade.pos[1] = 5 * 4096; grenade.pos[2] = -0x800;
        grenade.vel[0] = 0x40000; grenade.vel[1] = -0x20000; grenade.vel[2] = -0x60000;
        ProjectilesTestAccess::water(g, grenade);
        auto& ex = GameTestAccess::explosions(g);
        check(ex.size() == 1 && ex[0].type == 9 && ex[0].scale == 0x800 && ex[0].pos[0] == 3 * 4096 &&
                  ex[0].pos[1] == 5 * 4096 && ex[0].pos[2] == -0x800 && ex[0].dir[0] == 0 && ex[0].dir[1] == 0 &&
                  ex[0].dir[2] == 0,
              "a grenade landing in water splashes (type 9, 0x800, no direction)");
        check(grenade.inWater && grenade.vel[0] == 0x2000 && grenade.vel[1] == -0x1000 && grenade.vel[2] == -0x3000,
              "and sinks at a 32nd of its speed");
        ProjectilesTestAccess::water(g, grenade);
        check(ex.size() == 1 && grenade.vel[0] == 0x2000, "a grenade in water already does nothing more");
        Projectiles::Projectile molotov;
        molotov.kind = Projectiles::Molotov;
        molotov.lifetime = 50;
        ProjectilesTestAccess::water(g, molotov);
        check(ex.size() == 2 && ex[1].type == 9 && ex[1].scale == 0x800 && molotov.inWater && molotov.lifetime == 0,
              "a molotov landing in water splashes and its timer ends");
        molotov.lifetime = 7;
        ProjectilesTestAccess::water(g, molotov);
        check(ex.size() == 2 && molotov.lifetime == 7, "a molotov in water already keeps its timer");
        ex.clear();

        // cGrenade::Destroy in water: AddExplosion type 10, a cExplosionWaterExplosion
        reset(g, true);
        addCar(g, 31);
        g.cars[0].pos[0] = 3 * 4096;   // three units from the blast: inside its 7-unit push
        const int health = g.cars[0].health();
        grenade.dead = false;
        grenade.pos[0] = grenade.pos[1] = 0; grenade.pos[2] = -0x800;
        ProjectilesTestAccess::destroy(g, grenade);
        check(ex.size() == 1 && ex[0].type == 10 && ex[0].pos[2] == -0x800 && !ex[0].fired,
              "a grenade going off in water queues a water explosion, not a blast");
        auto w = ex[0];
        const int splashes = WaterSplashEmitter::aliveCount();
        GameTestAccess::waterExplosion(g, w);   // state 0: on to 1
        check(w.state == 1 && w.counter == 0 && WaterSplashEmitter::aliveCount() == splashes, "the first call only starts it");
        GameTestAccess::waterExplosion(g, w);   // state 1: the ring, the sound, the smoke
        auto& smokes = GameTestAccess::smokes(g);
        check(w.state == 2 && WaterSplashEmitter::aliveCount() == splashes + 1 && smokes.size() == 1 &&
                  smokes[0].life == 0x32 && smokes[0].colour == 3 && smokes[0].pos[2] == -0x800,
              "then a ring on the water and black smoke for 0x32");
        int calls = 0;
        while (w.state == 2 && calls < 40) { GameTestAccess::waterExplosion(g, w); ++calls; }
        check(calls == 11 && w.state == 3 && WaterSplashEmitter::aliveCount() == splashes + 3,
              "0x15 later the push, the droplets and the plumes");
        check(g.cars[0].health() == health, "the push does no damage");
        calls = 0;
        while (!w.fired && calls < 40) { GameTestAccess::waterExplosion(g, w); ++calls; }
        check(calls == 11 && w.fired, "and 0x15 after that it is gone");
        int frames = 0;
        while (!smokes.empty() && frames < 100) { ++g.frame; GameTestAccess::processSmokes(g); ++frames; }
        check(frames == 25, "the smoke lasts 25 frames (2 a frame from 0x32)");
        ex.clear();
    }

    // cFireTruck::Act + CWaterCannon::GetCurrentPoint + cFireTruck::KnockOverPeds
    {
        reset(g, false);
        g.player.pos[0] = 50 * 4096;
        addCar(g, 20);
        g.cars[0].infoId = 6;   // Fire Truck
        g.cars[0].fwd[0] = 0; g.cars[0].fwd[1] = 4096; g.cars[0].fwd[2] = 0;
        g.cars[0].up[0] = 0; g.cars[0].up[1] = 0; g.cars[0].up[2] = 4096;
        addPed(g, 21);
        g.peds.peds[0].body.pos[0] = 0;
        g.peds.peds[0].body.pos[1] = 3 * 4096;
        g.peds.peds[0].body.pos[2] = 0;
        WaterCannon cannon;
        for (int f = 0; f < 6; ++f) {
            cannon.fireTruckAct(g, g.cars[0], true);
            cannon.step();
            ++g.frame;
        }
        int32_t pt[3]{};
        check(cannon.currentPoint(0, pt), "CWaterCannon::GetCurrentPoint returns active stream point");
        check(g.peds.peds[0].body.reacting() && g.peds.peds[0].body.health == 127,
              "cFireTruck::KnockOverPeds knocks down a pedestrian in the stream with 0 damage");
    }

    // cVehicle::Respray + GarageHandler::IsValidResprayCar + Game::resprayPlayerCar (Pay 'n' Spray)
    {
        reset(g, false);
        check(Vehicle::isValidResprayCar(0) && !Vehicle::isValidResprayCar(6) && !Vehicle::isValidResprayCar(18),
              "GarageHandler::IsValidResprayCar accepts civilian cars and rejects Fire Truck (6) and Cop Car (18)");
        addCar(g, 22);
        g.cars[0].infoId = 0;
        g.cars[0].palette = 24;
        g.cars[0].burstTyre(0);
        g.cars[0].damage(100);
        g.playerCar = 0;
        g.money = 500;
        const uint32_t spentBefore = g.stats.data().spentOnPayNSpray;
        check(g.resprayPlayerCar(200), "Pay 'n' Spray resprays a valid car when the player has $200");
        check(g.cars[0].health() == 255 && !g.cars[0].tyreBurst(0) && g.cars[0].palette == 0 &&
              g.money == 300 && g.stats.data().spentOnPayNSpray == spentBefore + 200,
              "respray repairs health/tyres, wraps palette 24->0, charges $200 and updates Pay 'n' Spray stat");
        g.cars[0].infoId = 18;   // Cop Car
        check(!g.resprayPlayerCar(200), "Pay 'n' Spray refuses police cars");
        g.playerCar = -1;
    }

    g.fires.clear();
    SDL_Quit();
    return failures ? 1 : 0;
}
