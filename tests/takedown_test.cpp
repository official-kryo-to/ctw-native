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

    // Gui::cTakedownHud / Gui::cTdElemtent / cMiniHud::OnTakedown / cWantedManager takedown HUD hooks
    {
        const std::filesystem::path hudDir = std::filesystem::temp_directory_path() / "ctw_takedown_hud_test";
        std::filesystem::create_directories(hudDir);
        {
            std::ofstream out(hudDir / "wanted_tables.bin", std::ios::binary);
            out.write("CTWWANT1", 8);
            const uint16_t thresholds[8] = {0, 40, 150, 500, 1000, 2000, 4000, 8000};
            for (uint16_t threshold : thresholds) {
                const uint16_t chances = 0;
                out.write((const char*)&threshold, 2); out.write((const char*)&chances, 2);
            }
            const uint16_t crimes[26]{};
            const int32_t carCrimes[13]{}, levels[7] = {0, 1, 2, 3, 4, 5, 6}, zero[7]{}, probation = 100;
            out.write((const char*)crimes, sizeof crimes); out.write((const char*)carCrimes, sizeof carCrimes);
            out.write((const char*)levels, sizeof levels);
            for (int i = 0; i < 11; ++i) out.write((const char*)zero, sizeof zero);
            out.write((const char*)&probation, 4);
        }
        Game tg;
        tg.wanted.init(hudDir.string());
        TakedownHud& hud = tg.gameplayHud.takedownHud();
        check(hud.state() == 1 && hud.totalElements() == 0, "takedown HUD starts idle with zero elements");

        // Reaching 2 stars triggers cMiniHud::OnTakedownMechanicStart -> StartNewTakedown (2 cars at level 2)
        tg.wanted.setLevel(2, false, false);
        check(hud.state() == 2 && hud.totalElements() == 2 && hud.remaining() == 2,
              "raising to 2 stars shows 2 takedown car icons");
        check(hud.element(1).car.shown && hud.element(0).car.shown && !hud.element(1).cross.shown,
              "active car icons are shown uncrossed");
        check(hud.element(1).car.x < hud.element(0).car.x && hud.element(1).car.y == 0x2C,
              "ResetPositions lays out elem[total-1] at left, elem[0] to its right at y=0x2C");
        check(!hud.shouldOneMoreStarBeLit() && !hud.shouldLastStarBeInvisibleDueToFlashing(),
              "before any pop, no extra star is lit and no star is hidden by flashing");

        // Synthetic projection: vehicle 42 projects to (400, 300), vehicle 43 to (5, 800) (clamped to [16, 752]),
        // vehicle 45 is alive but behind camera (OffScreen), all others are Missing.
        auto proj = [](uint32_t uid, int& sx, int& sy, void*) -> TakedownHud::ProjectResult {
            if (uid == 42) { sx = 400; sy = 300; return TakedownHud::ProjectResult::Projected; }
            if (uid == 43) { sx = 5; sy = 800; return TakedownHud::ProjectResult::Projected; }
            if (uid == 45) return TakedownHud::ProjectResult::OffScreen;
            return TakedownHud::ProjectResult::Missing;
        };

        // First takedown at 2 stars (remaining 2 -> 1): cPlayer::OnTakeDown calls Pop before WantedManager::OnTakeDown
        tg.onTakeDown(42);
        check(hud.state() == 3 && !hud.shouldOneMoreStarBeLit(),
              "first takedown of 2 enters state 3 without keeping an extra star lit (remaining == 2)");
        // Frame 1: flying cross appears at 3x scale (0x3000) at projected (400, 300)
        hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
        check(hud.flyCross().shown && hud.flyCross().scale == 0x3000 &&
              hud.flyCross().x == 400 && hud.flyCross().y == 300,
              "flying cross spawns at 3x scale over the taken-down cop car");
        // Shrinks from 0x3000 to 0x2000 by 0xCC/frame (21 frames), holds 19 frames, flies 15 frames -> crosses elem[1]
        for (int f = 0; f < 60 && hud.state() == 3; ++f)
            hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
        check(hud.state() == 2 && hud.remaining() == 1 && !hud.flyCross().shown,
              "after shrink, hold and 15-frame flight, first car icon is crossed out and HUD returns to state 2");
        check(hud.element(1).crossedOut && hud.element(1).cross.flashing && hud.element(1).flashTimer == 0x2D,
              "crossed-out first icon flashes for 45 frames (0x2D)");
        check(!hud.element(0).crossedOut && hud.element(0).car.shown,
              "second icon remains uncrossed");

        // Second takedown (remaining 1 -> 0): takes down the 2nd star, queues StartNewTakedown for 1-star
        tg.onTakeDown(43);
        check(hud.state() == 3 && hud.shouldOneMoreStarBeLit(),
              "last takedown of a star keeps the star lit while flying cross animates");
        // First frame checks clamping: (5, 800) clamps to (16, 752)
        hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
        check(hud.flyCross().x == 0x10 && hud.flyCross().y == 0x2F0,
              "WorldCoordToScreenCoordWithinLimits clamps off-edge car to [16, 1008] x [16, 752]");
        // Run until flying cross finishes landing -> DecrementStack -> Transition (state 4)
        for (int f = 0; f < 60 && hud.state() == 3; ++f)
            hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
        check(hud.state() == 4 && hud.remaining() == 0 && hud.shouldOneMoreStarBeLit(),
              "crossing out the last icon transitions to state 4 and keeps the extra star lit");
        check(hud.element(0).flashTimer == (int16_t)-1,
              "dropping to one-star dimmed probation sets flashTimer to -1 (forever)");
        // Advance a few frames so cross toggles off and verify ShouldLastStarBeInvisibleDueToFlashing
        bool sawHidden = false;
        for (int f = 0; f < 10; ++f) {
            hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
            hud.refreshSprites();
            if (hud.shouldLastStarBeInvisibleDueToFlashing()) sawHidden = true;
            // After 10 frames it should have transitioned to the queued 1-star row (or stayed if not queued)
            if (hud.state() != 4) break;
        }
        check(hud.state() == 2 && hud.totalElements() == 1 && hud.remaining() == 1,
              "state 4 clears and starts the queued 1-star takedown row");

        // Verify ShouldLastStarBeInvisibleDueToFlashing directly during a 1-star forever flash
        tg.onTakeDown(42);
        for (int f = 0; f < 60 && hud.state() == 3; ++f) {
            hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
            hud.refreshSprites();
        }
        check(hud.state() == 4 && hud.totalElements() == 1 && hud.element(0).flashTimer == (int16_t)-1,
              "1-star takedown enters state 4 with forever flash while on one-star dimmed probation");
        sawHidden = false;
        for (int f = 0; f < 8; ++f) {
            hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
            hud.refreshSprites();
            if (hud.shouldLastStarBeInvisibleDueToFlashing()) sawHidden = true;
        }
        check(sawHidden, "ShouldLastStarBeInvisibleDueToFlashing toggles in sync with flashing elem[0].cross");

        // Verify GameplayHud::process runs Show BEFORE RefreshSprite so flashing crosses actually blink off at render time
        tg.wanted.forceDropWantedLevel(true);
        hud.reset();
        tg.wanted.setLevel(2, false, false);
        tg.onTakeDown(42);
        for (int f = 0; f < 60 && hud.state() == 3; ++f) {
            ++tg.frame;
            tg.gameplayHud.process(tg);
        }
        check(hud.state() == 2 && hud.element(1).crossedOut && hud.element(1).cross.flashing,
              "GameplayHud::process drives flying cross to completion and starts elem[1] flashing");
        bool sawCrossBlinkOff = false;
        for (int f = 0; f < 8; ++f) {
            ++tg.frame;
            tg.gameplayHud.process(tg);
            if (!hud.element(1).cross.shown) sawCrossBlinkOff = true;
        }
        check(sawCrossBlinkOff, "GameplayHud::process refreshes sprites after Show so crossed-out icon actually blinks off");

        // Rapid back-to-back takedowns queue in delayedVehicles_ and drain in order
        tg.wanted.setLevel(3, false, false);
        check(hud.state() == 2 && hud.totalElements() == 3 && hud.remaining() == 3,
              "3 stars shows 3 takedown car icons");
        tg.onTakeDown(42);
        tg.onTakeDown(43);
        tg.onTakeDown(44);
        check(hud.state() == 3 && hud.delayedCount() == 3 && !hud.isNewTakeDownOnVehicleStack(),
              "3 rapid takedowns at 3 stars start flying first and queue 2 vehicles + 1 StartNewTakedown sentinel");
        for (int f = 0; f < 220 && hud.state() != 2; ++f) {
            hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
            hud.refreshSprites();
        }
        check(hud.state() == 2 && hud.totalElements() == 2 && hud.remaining() == 2 && hud.delayedCount() == 0,
              "draining all 3 rapid takedowns finishes the 3-star row and starts the queued 2-star row");

        // cWantedManager::RegisterCrime at level 1 when !isTakeDownHudDisplayingCars() restarts takedown HUD
        tg.wanted.forceDropWantedLevel(true);
        hud.reset();
        tg.wanted.setLevel(1, false, false);
        hud.clearAndHide();
        check(!hud.isTakeDownHudDisplayingCars(), "ClearAndHide leaves takedown HUD not displaying cars");
        tg.wanted.registerCrime(WantedManager::HitPed, 10);
        check(hud.state() == 2 && hud.totalElements() == 1 && hud.remaining() == 1,
              "RegisterCrime at level 1 restarts takedown HUD when not displaying cars");

        // Dropping wanted level to 0 clears and hides the HUD
        tg.wanted.forceDropWantedLevel(true);
        hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
        check(hud.state() == 1 && hud.totalElements() == 0,
              "clearing wanted level clears and hides the takedown HUD");

        // OffScreen vs Missing during the 19-frame hold: an alive behind-camera vehicle keeps holding (animTimer_ + 1),
        // while a Missing vehicle ends the hold immediately (animTimer_ = 0x12 -> 0x13).
        tg.wanted.forceDropWantedLevel(true);
        hud.reset();
        tg.wanted.setLevel(2, false, false);
        tg.onTakeDown(45);   // OffScreen
        hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);   // spawn (scale 0x3000)
        for (int f = 0; f < 21; ++f)                                       // shrink 0x3000 -> 0x2000
            hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
        check(hud.state() == 3 && hud.flyCross().scale == 0x2000 && hud.animTimer() == 0,
              "after shrink, OffScreen vehicle enters hold with animTimer == 0");
        hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);   // first hold frame
        check(hud.animTimer() == 1,
              "OffScreen vehicle during hold increments animTimer by 1 without cutting hold short");
        // Missing vehicle cuts the hold short immediately on the first hold frame (0x12 -> 0x13)
        tg.wanted.forceDropWantedLevel(true);
        hud.reset();
        tg.wanted.setLevel(2, false, false);
        tg.onTakeDown(999);   // Missing
        hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
        for (int f = 0; f < 21; ++f)
            hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
        hud.processAfterMiniHud(tg.wanted, 764.f, 1024, proj, nullptr);
        check(hud.animTimer() == 0x13,
              "Missing vehicle during hold sets animTimer to 0x12 (+1 -> 0x13) to start flight immediately");

        // Exercise projectTakedownVehicle through GameplayHud::process with a real behind-camera car in tg.cars
        tg.wanted.forceDropWantedLevel(true);
        hud.reset();
        tg.cars.clear();
        tg.wanted.setLevel(2, false, false);
        {
            const int32_t eye[3] = {0, 30 * 4096, 4096};
            tg.view.set(eye, 0, 0, 640, 480);   // looking north (+Y), so car at (0, 0, 0) is behind camera
            Vehicle behind = car(0, 0);
            behind.uid = 777;
            tg.cars.push_back(behind);
            tg.onTakeDown(777);
            ++tg.frame;
            tg.gameplayHud.process(tg);   // spawn
            for (int f = 0; f < 21; ++f) {
                ++tg.frame;
                tg.gameplayHud.process(tg);
            }
            ++tg.frame;
            tg.gameplayHud.process(tg);   // first hold frame with behind-camera vehicle
            check(hud.animTimer() == 1,
                  "GameplayHud::process treats a behind-camera car in g.cars as OffScreen, not Missing");
            tg.cars.clear();              // now remove the car -> Missing
            ++tg.frame;
            tg.gameplayHud.process(tg);   // second hold frame with missing vehicle
            check(hud.animTimer() == 0x13,
                  "GameplayHud::process cuts hold short once the car is removed from g.cars");
        }
        std::filesystem::remove_all(hudDir);
    }

    // cWheeledVehicle::IsCarInWater, cEntity::SetInWater, cVehicle::OnEnteringWater, cVehicle::SetHealth,
    // cWheeledVehicle::UpdateIsInWater and type-14 non-explosive water death
    {
        VehicleInfo heavy{};
        heavy.raw[0x51] = 0x10;   // mass 0x1000
        const int32_t seaPos[3] = {0, 0, -8 * 4096};
        Vehicle v;
        v.init(heavy, 0, seaPos, 0, 0);
        v.hx = 4096; v.hy = 8192; v.hz = 2048;

        int32_t waterZ = 1234;
        // Sea (isLake = false -> -7.5 = 0xFFFF8800), ground below water (-10.0)
        check(v.isCarInWater(waterZ, -10 * 4096, false) && waterZ == (int32_t)0xFFFF8800,
              "IsCarInWater detects a car submerged in the sea (-7.5)");
        // Bridge above sea (groundZ = 0 > -7.5): not in water
        check(!v.isCarInWater(waterZ, 0, false) && waterZ == (int32_t)0xFFFF8800,
              "IsCarInWater rejects a car when groundZ is above waterZ (bridge)");
        // Lake (isLake = true -> -2.5 = 0xFFFFD800) at z = -3.0
        v.pos[2] = -3 * 4096;
        check(v.isCarInWater(waterZ, -4 * 4096, true) && waterZ == (int32_t)0xFFFFD800,
              "IsCarInWater detects a car submerged in a lake (-2.5)");
        // Above lake surface (z = 0, bottom = -0.5 > -2.5 - 0.3): not in water
        v.pos[2] = 0;
        check(!v.isCarInWater(waterZ, -4 * 4096, true),
              "IsCarInWater returns false when all bbox vertices are above waterZ - 0x4CC");

        // cEntity::SetInWater -> cVehicle::OnEnteringWater -> SignalPossibleTakeDown(false) once per entry
        const TakeDownSignal hook(&countSignal, nullptr);
        signals = 0;
        v.setInWater(true);
        check(v.inWater && signals == 1, "entering water signals Takedown by water");
        v.setInWater(true);
        check(signals == 1, "staying in water does not re-signal");
        v.setInWater(false);
        check(!v.inWater && signals == 1, "leaving water clears inWater without signalling");

        // cVehicle::SetHealth(0x4F, true) caps health at 79 and shifts takeDownHealth by (79 - prev)
        v.stampTakeDownInfo();   // takeDownHealth = 255
        v.setHealth(0x4F, true);
        check(v.health() == 0x4F && v.takeDownHealth == 0x4F,
              "SetHealth(0x4F, true) sets health to 79 and shifts takeDownHealth accordingly");

        // cWheeledVehicle::UpdateIsInWater: buoyancy, drag, siren off and 601-frame drowning timer
        v.pos[2] = -4 * 4096;   // bottomZ = -4.5, refZ = -4.0, depth = -4.0 - (-2.5) = -1.5 -> submerged = 0x800 > 0x666
        v.vel[0] = 10 * 4096; v.vel[1] = 0; v.vel[2] = 0;
        v.angVel[2] = 4096;
        v.siren = true;
        v.updateIsInWater((int32_t)0xFFFFD800);
        check(!v.siren && v.waterTimer() == 1 && !v.waterKillPending,
              "UpdateIsInWater turns off siren and starts waterTimer when submerged > 0x666");
        check(v.vel[0] < 10 * 4096 && v.angVel[2] < 4096,
              "UpdateIsInWater damps linear and angular velocity");
        // Shallow water (submerged <= 0x666) resets waterTimer
        v.pos[2] = -2 * 4096;   // bottomZ = -2.5, refZ = -2.0, depth = +0.5 -> submerged = 0
        v.updateIsInWater((int32_t)0xFFFFD800);
        check(v.waterTimer() == 0, "UpdateIsInWater resets waterTimer when submerged <= 0x666");
        // Deep water for 601 frames triggers waterKillPending
        v.pos[2] = -4 * 4096;
        for (int f = 0; f < 0x258; ++f) v.updateIsInWater((int32_t)0xFFFFD800);
        check(v.waterTimer() == 0x258 && !v.waterKillPending, "600 frames submerged does not yet kill the car");
        v.updateIsInWater((int32_t)0xFFFFD800);
        check(v.waterTimer() == 0x259 && v.waterKillPending, "601st frame (0x259) sets waterKillPending");

        // Type-14 water death sets diedInWater = true (cVehicle::Damage skips debris and explosion)
        // (After 601 frames in water, the 90-frame takedown stamp has long since expired.)
        g.cars.clear();
        v.takeDownTimer = 0;
        g.cars.push_back(v);
        g.cars[0].uid = 808;
        DamageTarget onCar;
        onCar.car = &g.cars[0];
        DamageInfo drown = DamageInfo::from(DamageInfo::CarSource, 808, 1000, 14);
        drown.weaponType = 0x1D;
        Damage(g, onCar, drown);
        check(g.cars[0].dead() && g.cars[0].diedInWater,
              "type-14 drowning kills the vehicle with diedInWater set to skip explosion");

        // Player-driven vehicle: normal lethal damage still holds at 0x1E (30), but type-14 drowning bypasses the
        // 0x1E hold (cVehicle::Damage CMP W25, #0xE) and kills the vehicle without exploding.
        g.cars.clear();
        Vehicle pv;
        pv.init(heavy, 0, seaPos, 0, 0);
        pv.uid = 809;
        pv.act(Vehicle::Controls{}, true, nullptr);   // marks playerDriving_ = true
        g.cars.push_back(pv);
        DamageTarget onPlayerCar;
        onPlayerCar.car = &g.cars[0];
        DamageInfo blast = DamageInfo::from(DamageInfo::NoSource, 0, 1000, 7);
        Damage(g, onPlayerCar, blast);
        check(!g.cars[0].dead() && g.cars[0].health() == 0x1E,
              "non-type-14 lethal damage holds a player-driven vehicle at 0x1E health");
        DamageInfo drownPlayer = DamageInfo::from(DamageInfo::CarSource, 809, 1000, 14);
        drownPlayer.weaponType = 0x1D;
        Damage(g, onPlayerCar, drownPlayer);
        check(g.cars[0].dead() && g.cars[0].health() == 0 && g.cars[0].diedInWater,
              "type-14 drowning bypasses the 0x1E hold and kills a player-driven vehicle with diedInWater set");
    }

    // cPlayer::Process in-vehicle tail: alarming-car crime 0xC every 8 frames in cop view, open-top water knock-off,
    // and Gui::cSinkingCarApp::PullPlayerOutOfCar
    {
        g.cars.clear();
        g.wanted.setLevel(0, false, true);
        g.player.dead = false;
        g.player.health = 100;
        g.player.hidden = true;
        VehicleInfo openInfo{};
        openInfo.raw[0x8E] = 4;   // bit 2: openTop()
        const int32_t at[3] = {0, 0, 0};
        Vehicle v;
        v.init(openInfo, 0, at, 0, 0);
        v.uid = 901;
        v.seatUser[0] = -2;
        v.alarmTimer = 200;
        g.cars.push_back(v);
        g.playerCar = 0;
        g.frame = 8;
        g.wanted.setCopInView(8, at, false);
        const uint32_t ratingBefore = g.wanted.rating();
        g.frame = 9;   // not a multiple of 8
        g.processPlayerInVehicle();
        check(g.wanted.rating() == ratingBefore, "alarming car crime does not fire off the 8-frame cadence");
        g.frame = 8;   // multiple of 8, cop in view, wanted level 0
        g.processPlayerInVehicle();
        // Open-top car in water knocks the player off
        g.cars[0].setInWater(true);
        g.processPlayerInVehicle();
        check(g.playerCar == -1 && !g.player.hidden && g.cars[0].seatUser[0] == -1,
              "driving an open-top car into water knocks the player out of the seat");
        // PullPlayerOutOfCar removes the player cleanly without fall damage
        g.cars.clear();
        VehicleInfo closedInfo{};
        Vehicle closed;
        closed.init(closedInfo, 0, at, 0, 0);
        closed.uid = 902;
        closed.seatUser[0] = -2;
        g.cars.push_back(closed);
        g.playerCar = 0;
        g.player.hidden = true;
        g.player.health = 88;
        g.pullPlayerOutOfCar();
        check(g.playerCar == -1 && !g.player.hidden && g.player.health == 88 && g.cars[0].seatUser[0] == -1,
              "PullPlayerOutOfCar removes the player from a sinking car without taking damage");
    }

    std::fprintf(stderr, failures ? "takedown test: %d failures\n" : "takedown test ok\n", failures);
    SDL_Quit();
    return failures ? 1 : 0;
}
