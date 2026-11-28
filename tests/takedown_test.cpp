// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Cop car takedowns on synthetic data: cTakeDownProperties::TakedownDamage, cVehicle::StampTakeDownInfo and its
// ProcessAlways timer, cVehicle::Damage's takedown bookkeeping, cVehicle::SignalPossibleTakeDown / SetTakenDown /
// cPlayer::OnTakeDown and cAggressiveDriving::UpdateTarget's stamp.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "damage.h"
#include <SDL.h>
#include <cstdio>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct TrafficTestAccess {   // cAggressiveDriving::UpdateTarget's pursuit, one frame of it
    static void pursue(Game& g, Vehicle& v, uint16_t& hangAround) {
        Traffic::Driver::Pursuit state;
        state.initialized = true;
        state.course = 1;
        state.offset = 8;
        state.hangAround = hangAround;
        int32_t aim[3];
        g.traffic.pursuitTarget(g, v, state, aim);
        hangAround = state.hangAround;
    }
};

struct PropDynamicsTestAccess {
    static void smashEffect(Game& g, int effect, Vehicle* car) {
        PropDynamics::Loose prop{};
        prop.body.pos[0] = prop.body.pos[1] = prop.body.pos[2] = 0;
        const int32_t zero[3] = {0, 0, 0};
        g.propDynamics.smashParticles(g, prop, zero, zero, effect, nullptr, nullptr, car != nullptr, 0x5000, car);
    }
};

struct VehicleTestAccess {
    static void collide(Vehicle& v, const int32_t f[3], const Vehicle* other) { v.onCollision(f, other); }
    static void setHealth(Vehicle& v, int h) { v.health_ = (uint8_t)h; }
    static int pending(const Vehicle& v, int slot) { return v.pendingDebris_[slot]; }
    static void rock(Vehicle& v, int32_t throttle, int32_t steer) {
        Vehicle::Controls y;
        y.throttle = throttle;
        y.steer = steer;
        v.rockOnSide(y, nullptr);
    }
    static bool onSide(const Vehicle& v) { return v.onItsSide(nullptr); }
    static void wall(Vehicle& v, const int32_t n[3]) { v.staticGeometryTakeDown(n); }
    static void bump(Vehicle& v, const Vehicle& other) { v.aggressiveCollision(other); }
    static void drivenByPlayer(Vehicle& v) { v.playerDriving_ = true; }
    static int16_t rocking(const Vehicle& v) { return v.sideRock_; }
    static void setRocking(Vehicle& v, int16_t r) { v.sideRock_ = r; }
    static void roll(Vehicle& v) {   // on its left side: its right row points up
        v.right[0] = 0; v.right[1] = 0; v.right[2] = 4096;
        v.fwd[0] = 0; v.fwd[1] = 4096; v.fwd[2] = 0;
        v.up[0] = -4096; v.up[1] = 0; v.up[2] = 0;
    }
    static void invert(Vehicle& v, int32_t z) {   // upside down on its roof
        v.right[0] = -4096; v.right[1] = 0; v.right[2] = 0;
        v.fwd[0] = 0; v.fwd[1] = 4096; v.fwd[2] = 0;
        v.up[0] = 0; v.up[1] = 0; v.up[2] = -4096;
        v.pos[2] = z;
    }
};

static int signals;
static bool countSignal(Vehicle&, bool, void*) { ++signals; return false; }

static void wantedTable(const std::filesystem::path& path) {   // one takedown per star (police_test's fixture)
    std::ofstream out(path, std::ios::binary);
    out.write("CTWWANT1", 8);
    const uint16_t thresholds[8] = {0, 40, 150, 500, 1000, 2000, 4000, 8000};
    for (uint16_t threshold : thresholds) {
        const uint16_t chances = 0;
        out.write((const char*)&threshold, 2); out.write((const char*)&chances, 2);
    }
    const uint16_t crimes[26]{};
    const int32_t carCrimes[13]{}, levels[7] = {0, 1, 1, 1, 1, 1, 1}, zero[7]{}, probation = 100;
    out.write((const char*)crimes, sizeof crimes); out.write((const char*)carCrimes, sizeof carCrimes);
    out.write((const char*)levels, sizeof levels);
    for (int i = 0; i < 11; ++i) out.write((const char*)zero, sizeof zero);
    out.write((const char*)&probation, 4);
}

static Vehicle car(int32_t x, int32_t y) {
    VehicleInfo info{};
    const int32_t at[3] = {x, y, 0};
    Vehicle v;
    v.init(info, 0, at, 0, 0);
    return v;
}

int main() {
    SDL_Init(0);
    Game& g = TheGame();
    const auto dir = std::filesystem::temp_directory_path() / "ctw-takedown-synthetic";
    std::filesystem::create_directories(dir);
    wantedTable(dir / "wanted_tables.bin");
    check(g.wanted.init(dir.string()), "synthetic wanted fixture loads");

    // TakedownDamage: hits under 20 count for more, 20 and over as they are
    check(Vehicle::takedownDamage(0) == 0 && Vehicle::takedownDamage(1) == 7 && Vehicle::takedownDamage(10) == 17 &&
          Vehicle::takedownDamage(19) == 19, "TakedownDamage raises small hits");
    check(Vehicle::takedownDamage(20) == 20 && Vehicle::takedownDamage(50) == 50, "and leaves a hit of 20 or more");

    // the stamp and its timer: 0x5A frames on screen, then held at 1 (mbOnePassTakeDown); off screen straight to 1
    {
        Vehicle v = car(0, 0);
        VehicleTestAccess::setHealth(v, 200);
        v.stampTakeDownInfo();
        check(v.takeDownTimer == 0x5A && v.takeDownHealth == 200, "a stamp sets the timer and takes the health");
        VehicleTestAccess::setHealth(v, 150);
        v.stampTakeDownInfo();
        check(v.takeDownHealth == 200, "a stamp on a running timer keeps the health it took");
        v.screenTimer = 0xFF;
        for (int i = 0; i < 0x59; ++i) v.processTakeDownTimer();
        check(v.takeDownTimer == 1, "the timer counts down on screen");
        v.processTakeDownTimer();
        check(v.takeDownTimer == 1, "and stays at 1 once it runs out");
        v.takeDownTimer = 40;
        v.screenTimer = 0xFE;
        v.processTakeDownTimer();
        check(v.takeDownTimer == 1, "off screen it drops to 1");
        Vehicle fresh = car(0, 0);
        fresh.processTakeDownTimer();
        check(fresh.takeDownTimer == 0, "an unstamped car has no timer");
    }

    // the health bookkeeping: counted hits more than 75 below the stamp's health take the car down (from 81 or more it
    // is held at 80); a collision needs a final hit of 9
    {
        Vehicle v = car(0, 0);
        v.stampTakeDownInfo();   // health 255
        check(!v.takeDownHealthDamage(40, true, false, 8, 40) && v.health() == 215, "a hit 40 below is not yet a takedown");
        check(v.takeDownHealthDamage(40, true, false, 8, 40) && v.health() == 80 && v.takeDownHealth == 160,
              "80 below is: held at 80, the loss carried into +0x9A1");
        Vehicle soft = car(0, 0);
        soft.stampTakeDownInfo();
        VehicleTestAccess::setHealth(soft, 150);
        check(!soft.takeDownHealthDamage(8, true, false, 8, 8), "a collision's final hit under 9 does not take it down");
        Vehicle wall = car(0, 0);
        wall.stampTakeDownInfo();
        VehicleTestAccess::setHealth(wall, 60);
        check(!wall.takeDownHealthDamage(20, false, false, 8, 20) && wall.health() == 80 && wall.takeDownHealth == 255,
              "a wall (not counted) leaves a stamped car at 31..79 held at 80");
        Vehicle lethal = car(0, 0);
        lethal.stampTakeDownInfo();
        VehicleTestAccess::setHealth(lethal, 100);
        check(!lethal.takeDownHealthDamage(150, false, false, 3, 150) && !lethal.dead() && lethal.health() == 80 &&
              lethal.takeDownHealth == 235, "a lethal hit on a stamped car leaves 80");
        Vehicle shot = car(0, 0);
        shot.stampTakeDownInfo();
        VehicleTestAccess::setHealth(shot, 100);
        check(!shot.takeDownHealthDamage(150, false, true, 1, 150) && shot.dead(),
              "the player's own weapon kills a stamped car with no hold");
        VehicleInfo heavy{};
        heavy.raw[0x51] = 0x10;   // mass 0x1000 (info +0x50), as damage_test's crash
        const int32_t at[3] = {0, 0, 0};
        Vehicle crash;
        crash.init(heavy, 0, at, 0, 0);
        int32_t knock[3] = {450 * 4096, 0, 0};
        crash.stampTakeDownInfo();
        Vehicle rammer = car(5 * 4096, 0);
        VehicleTestAccess::collide(crash, knock, &rammer);
        check(crash.health() < 255 && !crash.dead(), "a stamped car takes a collision through the bookkeeping");
    }

    // cWheeledVehicle::Act's car on its side: rocked with the steer, pushed over with the throttle, and after 11 frames
    // the takedown signal
    {
        VehicleInfo heavy{};
        heavy.raw[0x51] = 0x10;   // mass 0x1000
        const int32_t at[3] = {0, 0, 0};
        Vehicle v;
        v.init(heavy, 0, at, 0, 0);
        check(!VehicleTestAccess::onSide(v), "an upright car is not on its side");
        VehicleTestAccess::roll(v);
        check(VehicleTestAccess::onSide(v), "a car rolled over 90 degrees is");
        const TakeDownSignal hook(&countSignal, nullptr);
        signals = 0;
        VehicleTestAccess::rock(v, 0, 4096);
        check(VehicleTestAccess::rocking(v) == 0x1D, "steering right rocks it (0x1E, less one as it settles)");
        VehicleTestAccess::rock(v, 0, -4096);
        check(VehicleTestAccess::rocking(v) == -0x3B + 1, "steering left rocks it the other way");
        VehicleTestAccess::setRocking(v, 0x50);
        const int32_t before = v.angVel[1];
        VehicleTestAccess::rock(v, 4096, 0);
        check(v.angVel[1] == before - 0x4000 && v.physicsActive(), "rocked far enough, the throttle pushes it over");
        for (int i = 0; i < 7; ++i) VehicleTestAccess::rock(v, 0, 0);
        check(signals == 0, "ten frames on its side are not yet a takedown");
        VehicleTestAccess::rock(v, 0, 0);
        check(signals == 1, "the eleventh is signalled");
        Vehicle up;
        up.init(heavy, 0, at, 0, 0);
        VehicleTestAccess::rock(up, 0, 4096);
        check(VehicleTestAccess::rocking(up) == 0 && signals == 1, "upright, nothing counts");
    }

    // cAggressiveDriving::OnCollision: a pursuing cop car driven head on into a wall at speed signals a takedown
    {
        const TakeDownSignal hook(&countSignal, nullptr);
        signals = 0;
        Vehicle v = car(0, 0);
        v.fwd[0] = 0; v.fwd[1] = 4096; v.fwd[2] = 0;
        v.vel[0] = 0; v.vel[1] = 30 * 4096; v.vel[2] = 0;
        const int32_t wall[3] = {0, -4096, 0}, floor[3] = {0, 0, 4096}, side[3] = {-4096, 0, 0};
        VehicleTestAccess::wall(v, wall);
        check(signals == 0, "a car not in a pursuit is not");
        v.pursuing = true;
        VehicleTestAccess::wall(v, floor);
        check(signals == 0, "nor a pursuing one landing on a floor");
        VehicleTestAccess::wall(v, side);
        check(signals == 0, "nor one grazing a wall");
        VehicleTestAccess::wall(v, wall);
        check(signals == 1, "a pursuing car head on into a wall at 30 units a second is");
        v.vel[1] = 20 * 4096;
        VehicleTestAccess::wall(v, wall);
        check(signals == 1, "at 20 units a second it is not");
    }

    // cAggressiveDriving::OnCollision against vehicles: the player's car hit outside a ram stamps the cop car; a
    // stamped cop car passes its stamp on to another cop car it hits
    {
        Vehicle cop = car(0, 0);
        cop.copDriver = true;
        cop.seatUser[0] = 7;
        cop.pursuing = true;
        Vehicle player = car(5 * 4096, 0);
        VehicleTestAccess::drivenByPlayer(player);
        cop.pursuitCourse = 9;
        VehicleTestAccess::bump(cop, player);
        check(!cop.takeDownTimer, "a cop's own ram (course 9) does not stamp his car");
        cop.pursuitCourse = 1;
        VehicleTestAccess::bump(cop, player);
        check(cop.takeDownTimer == 0x5A, "the player's car hitting a pursuing cop car stamps it");
        Vehicle other = car(0, 0);
        other.copDriver = true;
        other.seatUser[0] = 8;
        VehicleTestAccess::setHealth(other, 120);
        cop.takeDownTimer = 33;
        VehicleTestAccess::bump(other, cop);
        check(other.takeDownTimer == 33 && other.takeDownHealth == 120,
              "a stamped cop car passes its timer to a cop car that runs into it");
        Vehicle civilian = car(0, 0);
        VehicleTestAccess::bump(civilian, cop);
        check(!civilian.takeDownTimer, "but not to a car without a cop driver");
    }

    // SignalPossibleTakeDown: stamped, on screen and wholly seen, the player wanted -> SetTakenDown and OnTakeDown
    {
        g.cars.clear();
        g.playerCar = -1;
        g.wanted.setLevel(2, false, true);
        const int32_t eye[3] = {0, -30 * 4096, 4096};
        g.view.set(eye, 0, 0, 640, 480);   // 30 units south, looking north at the car
        g.cars.push_back(car(0, 0));
        Vehicle& v = g.cars[0];
        v.siren = true;
        check(!g.signalPossibleTakeDown(v, false), "an unstamped car is not taken down");
        v.stampTakeDownInfo();
        v.screenTimer = 0xFE;
        check(!g.signalPossibleTakeDown(v, false), "nor one off screen");
        v.screenTimer = 0xFF;
        const int before = g.wanted.takeDowns();
        check(g.signalPossibleTakeDown(v, false) && v.takenDown && !v.siren && v.takeDownTimer == 0,
              "a stamped cop car in full view is taken down: siren off, timer cleared");
        check(g.wanted.takeDowns() == before + 1, "and it counts as a takedown for the wanted level");
        int thrown = 0;
        for (int slot = 0; slot < 5; ++slot) thrown += VehicleTestAccess::pending(v, slot) == 0x5000;
        check(thrown >= 1, "its panels are thrown off (CreateDebris 0x5000)");
        check(!g.signalPossibleTakeDown(v, true), "a car is taken down once");
        g.cars.reserve(4);
        g.cars.push_back(car(0, 0));
        g.cars[1].stampTakeDownInfo();
        g.cars[1].screenTimer = 0xFF;
        const int32_t away[3] = {0, 30 * 4096, 4096};
        g.view.set(away, 0, 0, 640, 480);   // looking away from it
        check(!g.signalPossibleTakeDown(g.cars[1], false), "a car the camera does not see whole is not");
        check(g.signalPossibleTakeDown(g.cars[1], true), "unless forced");
        g.cars.push_back(car(0, 0));
        g.cars[2].stampTakeDownInfo();
        g.wanted.setLevel(0, false, true);
        check(!g.signalPossibleTakeDown(g.cars[2], true), "with the player not wanted, never");
    }

    // the whole chain from a hit: the player's hit that is not his weapon (type 9) counts; his bullets do not
    {
        g.cars.clear();
        g.wanted.setLevel(2, false, true);
        const int32_t eye[3] = {0, -30 * 4096, 4096};
        g.view.set(eye, 0, 0, 640, 480);
        g.cars.push_back(car(0, 0));
        g.cars[0].uid = 501;
        g.cars[0].stampTakeDownInfo();
        g.cars[0].screenTimer = 0xFF;
        DamageTarget t;
        t.car = &g.cars[0];
        Damage(g, t, DamageInfo::from(DamageInfo::LocalPlayer, 0, 50, 1));
        check(!g.cars[0].takenDown, "the player's bullets do not take a stamped car down");
        Damage(g, t, DamageInfo::from(DamageInfo::LocalPlayer, 0, 100, 9));
        check(g.cars[0].takenDown, "a big enough hit of his that is not his weapon does");
    }

    // cAggressiveDriving::UpdateTarget: within twenty units for more than one frame, the cop stamps his car
    {
        g.cars.clear();
        g.playerCar = -1;
        g.wanted.setLevel(2, false, true);
        g.player.pos[0] = g.player.pos[1] = g.player.pos[2] = 0;
        Vehicle v = car(5 * 4096, 0);
        v.screenTimer = 0xFF;
        uint16_t hang = 0;
        TrafficTestAccess::pursue(g, v, hang);
        check(hang == 1 && !v.takeDownTimer, "the count starts on screen within twenty units");
        TrafficTestAccess::pursue(g, v, hang);
        check(hang == 2 && !v.takeDownTimer, "and goes on");
        TrafficTestAccess::pursue(g, v, hang);
        check(v.takeDownTimer == 0x5A, "past one frame the car is stamped");
        Vehicle far = car(60 * 4096, 0);
        far.screenTimer = 0xFF;
        uint16_t farHang = 2;
        TrafficTestAccess::pursue(g, far, farHang);
        check(farHang == 0 && !far.takeDownTimer, "beyond twenty units the count is reset");
        g.wanted.setLevel(0, false, true);
    }

    // cVehicle::IsOnRoof and cVehicle::Process's inversion damage, takedown and roof sparks
    {
        Vehicle v = car(0, 0);
        v.uid = 2;
        v.hz = 2048;   // 2 * hz = 4096
        check(!v.isOnRoof(nullptr), "an upright car is not on its roof");
        VehicleTestAccess::invert(v, 3 * 4096);
        check(!v.isOnRoof(nullptr), "an upside-down car high above the ground is not on its roof");
        VehicleTestAccess::invert(v, 4096);
        check(v.isOnRoof(nullptr), "an upside-down car with 2*hz at ground level is on its roof");
        const TakeDownSignal hook(&countSignal, nullptr);
        signals = 0;
        int32_t sparkPos[3]{}; int16_t sparkDir[3]{};
        // odd parity (frame 1 + uid 2 = 3): no roof damage or inversion takedown on this frame
        check(!v.processRoof(1, nullptr, true, sparkPos, sparkDir) && v.health() == 255 && signals == 0,
              "roof damage and inversion takedown run on alternating frames");
        // even parity (frame 2 + uid 2 = 4), stopped (|vel|^2 <= 0xFFFFFFF): takes 1 damage and signals takedown
        check(!v.processRoof(2, nullptr, true, sparkPos, sparkDir) && v.health() == 254 && signals == 1,
              "a stationary car on its roof takes 1 damage and signals Takedown by inversion");
        // fast slide (|vel|^2 >= 0xA000001): emits roof sparks at (pos.x, pos.y, 0x800) along -vel/2, no inversion takedown
        v.pos[0] = 7 * 4096; v.pos[1] = -3 * 4096;
        v.vel[0] = 5 * 4096; v.vel[1] = 0; v.vel[2] = 0;   // 5^2 * 4096^2 = 0x19000000 > 0xFFFFFFF and >= 0xA000001
        check(v.processRoof(4, nullptr, true, sparkPos, sparkDir) && v.health() == 253 && signals == 1,
              "a sliding car on its roof emits sparks and takes damage without inversion takedown while moving fast");
        check(sparkPos[0] == 7 * 4096 && sparkPos[1] == -3 * 4096 && sparkPos[2] == 0x800 &&
              sparkDir[0] == -2048 && sparkDir[1] == 0 && sparkDir[2] == 0,
              "roof spark spawns at (pos.x, pos.y, 0x800) along (-vel normalised) >> 1");
    }

    // cDynamicProp::Smash2 (hotdog cart) and Smash3 (petrol pump) takedown signals when smashed by a vehicle
    {
        const TakeDownSignal hook(&countSignal, nullptr);
        signals = 0;
        Vehicle cop = car(0, 0);
        PropDynamicsTestAccess::smashEffect(g, 21, &cop);
        check(signals == 1, "smashing a petrol pump (effect 21) with a vehicle signals a takedown");
        PropDynamicsTestAccess::smashEffect(g, 23, &cop);
        check(signals == 2, "smashing a hotdog cart (effect 23) with a vehicle signals a takedown");
        PropDynamicsTestAccess::smashEffect(g, 21, nullptr);
        check(signals == 2, "a non-vehicle petrol pump smash does not signal a vehicle takedown");
    }

    std::fprintf(stderr, failures ? "takedown test: %d failures\n" : "takedown test ok\n", failures);
    SDL_Quit();
    return failures ? 1 : 0;
}
