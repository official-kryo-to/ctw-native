// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "gototask.h"
#include "explosions.h"
#include "gpsroute.h"
#include "padinput.h"
#include "sound.h"
#include "particles.h"
#include "audio/audio.h"
#include "os/os.h"
#include <SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* description) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", description); ++failures; }
}

namespace HudText {
struct HudInfoTestAccess {
    static size_t count(const Hud& hud);
    static bool objectivePending(const Hud& hud);
    static size_t miscCount(const Hud& hud);
    static const ScriptText* miscTop(Hud& hud);
    static void miscRegression();
    static void missionTitle();
    static void run();
};
}

struct VehicleTestAccess {
    static void drive(Vehicle& v, bool gas, bool reverse, int32_t accel) {
        v.engineOn = true; v.b62_ = gas ? 1 : 0; v.gear_ = reverse ? -1 : 1;
        v.accel_[0] = accel; v.tyre_[0].onGround = v.tyre_[1].onGround = true;
    }
    static bool fire(const Vehicle& v) { return v.fire_ != nullptr; }
    static void bike(Vehicle& v, bool bike) { v.bike_ = bike; }
    static void burnouts() {
        VehicleInfo info{}; info.raw[0x8F] = 2;   // info +0x8E bit 9: burnouts allowed
        info.raw[0x51] = 0x20;                     // mass 0x2000 (heavier than 0xBFF)
        const int32_t at[3] = {};
        Vehicle v; v.init(info,0,at,0,0);
        v.engineOn = true; v.gear_ = 1; v.tyre_[1].onGround = true;
        Vehicle::Controls held; held.burnout = true; held.throttle = -0x1000;
        v.act(held,true,nullptr);
        check(v.burnout_ == 1 && v.tyre_[1].spinning && v.burnoutPower_ == 0x1B && v.burnoutWindow_ == 0x800,
              "the burnout button spins the back wheels on the spot and builds up its power");
        for (int i = 1; i < 60; ++i) v.act(held,true,nullptr);
        Vehicle::Controls none;
        v.act(none,true,nullptr);
        check(v.burnout_ == 2, "letting go of the burnout opens the launch window");
        const int32_t before = v.vel[1];
        Vehicle::Controls gas; gas.throttle = 0x1000;
        v.act(gas,true,nullptr);
        check(v.burnout_ == 3 && v.vel[1] - before >= 0xC000 - 0x1000, "accelerating in the window launches it forward");
        Vehicle closed; closed.init(VehicleInfo{},0,at,0,0); closed.tyre_[1].onGround = true;
        closed.act(held,true,nullptr);
        check(closed.burnout_ == 0, "a vehicle without the burnout flag cannot burn out");
        // CEngine::Update: damage takes the power away
        const_cast<GameplayTables&>(TheGameplayTables()).gearRatio[2] = 0x100000000LL;   // (no game binary here)
        Vehicle engine; engine.init(info,0,at,0,0); engine.engineOn = true; engine.b62_ = 1;
        engine.maxTorque_ = 0x100000; engine.throttleAbs_ = 0x1000; engine.finalDrive_ = 0x1000;
        auto force = [&](uint8_t health, uint8_t burnout) {   // one Update in first gear, no shift pending
            engine.gear_ = 1; engine.shiftDelay_ = 0; engine.health_ = health; engine.burnout_ = burnout;
            engine.updateEngine();
            return engine.driveForce_;
        };
        const int32_t full = force(0xFF, 0);
        check(full != 0 && force(0x40, 0) == full >> 1, "a damaged engine has half its power");
        check(force(0x10, 0) == (int32_t)(((int64_t)full * 0x333) >> 12), "a burning engine has a fifth of its power");
        check(force(0xFF, 3) == (int32_t)(((int64_t)full * 0xA000) >> 12), "a heavy vehicle's burnout launch has ten times the power");
    }
    // cDirectVehicleControl (Vehicle::SetStop / SetTempAction) and what the vehicle does with its yoke
    static void directControl() {
        const int32_t at[3] = {};
        Vehicle v; v.init(VehicleInfo{},0,at,0,0);
        v.steerLock_ = 0x2000;
        Vehicle::Controls direct; direct.steerDirect = direct.noReverse = true; direct.steer = 0x800;
        v.act(direct,false,nullptr);
        check(v.b62_ == 0x20 && v.steerDirect_ == 0x800 && (v.b64_ & 1) && v.steerAngle_ == 0x800,
              "a direct yoke puts the wheels at the steer of half the lock, and its braking never reverses");
        Vehicle s; s.init(VehicleInfo{},0,at,0,0);
        s.vel[1] = 0x10000;
        Vehicle::Controls full; full.throttle = -0x1000;
        s.act(full,false,nullptr);
        check(s.vel[1] == 0x10000, "a full brake leaves the speed to the brakes");
        Vehicle::Controls hard; hard.throttle = -0xA000;
        s.act(hard,false,nullptr);
        check(s.vel[1] == 0xCCD0, "braking at ten times full takes a fifth of the speed off a frame");

        Vehicle c; c.init(VehicleInfo{},0,at,0,0); c.uid = 3;
        c.vel[1] = 0x8000;
        DirectVehicleControl stop(DirectVehicleControl::Stop, 0, c);
        Vehicle::Controls o;
        check(!stop.process(c, 0, o) && o.throttle == -0x1000 && o.steer == 0 && o.steerDirect && o.noReverse &&
              o.alignToMotion && !o.handbrake, "a stop order brakes at full where it was told");
        c.pos[1] += 0x2800;
        o = {}; stop.process(c, 0, o);
        check(o.throttle == -(0x1000 + 9 * 0x800), "the brake grows with the distance past the point");
        c.pos[1] += 0x5000;
        o = {}; stop.process(c, 0, o);
        check(o.throttle == -0xA000, "at most ten times full, five units past it");
        c.vel[1] = 0x198;
        o = {}; check(stop.process(c, 0, o), "the stop is done once the vehicle is all but still");
        c.vel[1] = 0;
        o = {}; stop.process(c, 0, o);
        check(o.throttle == 0, "nothing on the brake at a standstill");

        c.vel[1] = 0x8000;
        DirectVehicleControl brake(DirectVehicleControl::BrakeStop, 0x78, c);
        o = {}; check(!brake.process(c, 4, o) && o.throttle == -0x1800 && o.steer == -0x1000,
                      "the brake stop nudges the steering on every 8th frame (the frame and the entity's id byte)");
        o = {}; brake.process(c, 5, o);
        check(o.steer == 0, "and holds it straight between");
        c.vel[1] = 0x198;
        o = {}; check(brake.process(c, 5, o), "the brake stop is done at a standstill, not when its frames run out");

        c.vel[1] = 0x6000;
        DirectVehicleControl turn(DirectVehicleControl::HandbrakeTurn, 2, c);
        o = {}; check(!turn.process(c, 0, o) && o.handbrake && o.throttle == 0x1000 && o.steer == -0x1000,
                      "a handbrake turn: full throttle, the handbrake and the wheels hard left");
        o = {}; check(turn.process(c, 0, o), "the turn ends when its frames run out");
        DirectVehicleControl slow(DirectVehicleControl::HandbrakeTurn, 0x78, c);
        c.vel[1] = 0x4FFF;
        o = {}; check(slow.process(c, 0, o) && !o.handbrake && o.throttle == 0, "or once below 5 units a second");
    }
    static void knockOff() {
        VehicleInfo info{}; info.raw[0] = 1;   // a bike
        const int32_t at[3] = {};
        Vehicle bike; bike.init(info,0,at,0,0); bike.seatUser[0] = -2; bike.playerDriving_ = true;
        const int32_t soft[3] = {100 * 4096, 0, 0}, medium[3] = {300 * 4096, 0, 0}, hard[3] = {450 * 4096, 0, 0};
        bike.onCollision(medium, nullptr);
        check(!bike.knockOff.pending, "a moderate knock against the world keeps the player on an upright bike");
        bike.onCollision(hard, nullptr);
        check(bike.knockOff.pending && bike.knockOff.dir[0] == hard[0],
              "a collision force above 400 against the world throws the player off along the impact");
        Vehicle traffic; traffic.init(info,0,at,0,0); traffic.seatUser[0] = 7;
        traffic.onCollision(soft, nullptr);
        check(!traffic.knockOff.pending, "other riders keep their seat below 141");
        traffic.onCollision(medium, nullptr);
        check(traffic.knockOff.pending, "other riders fall off above 141");
        traffic.knockOff.pending = false;
        traffic.up[2] = 0x300; traffic.onCollision(soft, nullptr);
        check(traffic.knockOff.pending, "any hit throws the rider off a bike lying tipped over");
        Vehicle car; car.init(VehicleInfo{},0,at,0,0); car.seatUser[0] = -2; car.playerDriving_ = true;
        car.onCollision(hard, nullptr);
        check(!car.knockOff.pending, "car drivers are never thrown out by a collision");
    }
    static void flaps() {
        VehicleInfo info{}; info.raw[0x94]=1; info.raw[0x110]=2;
        const int32_t at[3]={};
        Vehicle v; v.init(info,0,at,0,0);
        v.flapBits_=1; v.flapDoors();
        check(v.doors_[0].speed==11 && v.doors_[0].mode==0,
              "a damaged door has the reference restoring force without a scripted opening animation");
        v.doors_[0]={40,0,0}; v.vel[1]=30*4096; v.flapDoors();
        check(v.doors_[0].speed==-33, "forward acceleration swings an unlatched door shut");
        v.doors_[0]={40,0,0}; v.vel[1]=0; v.flapDoors();
        check(v.doors_[0].speed==30, "deceleration swings an unlatched door outward");
        v.doors_[0]={40,0,0}; v.angVel[2]=4096; v.flapDoors();
        check(v.doors_[0].speed==2, "turning contributes twice the absolute spin along the car up axis");
        v.debris_[0].detached=true; v.doors_[0]={25,10,0}; v.updateDoors();
        check(v.doors_[0].angle==25 && v.doors_[0].speed==10,
              "the hinge controller cannot move a detached panel");
        v.flapBits_=16; v.angVel[2]=0; v.doors_[4]={40,0,0}; v.vel[1]=30*4096;
        v.flapDoors();
        check(v.doors_[4].speed==32, "the hatch uses its separate acceleration and gravity controller");
        Model m; m.nodes.resize(3); m.nodes[2].t[1]=-1; v.processDebris(&m);
        v.doors_[4]={40,0,0}; std::fill(v.flapPreviousVelocity_,v.flapPreviousVelocity_+3,0);
        v.flapDoors();
        check(v.bootReverse_ && v.doors_[4].speed==-33, "a rear hinge reverses the hatch response");
        v.releaseEffects();
    }
    // TryToTriggerAlarm: a parked generated car with a hotwire class queues its alarm list; the listeners run in the
    // next frame's Process, in the order they were registered, and not when their script has stopped
    static void alarm() {
        VehicleInfo info{}; info.raw[0x51] = 0x20;
        const int32_t at[3] = {};
        EventManager& events = gEventManager();
        events.init();
        auto frame = [&events] { ++events.frameCounter; events.process(); };
        ScriptProcess script, other;
        std::string rang;
        Vehicle v; v.init(info,0,at,0,0);
        v.setHotWireMode(2);
        v.whenAlarmTriggers(script.call([&rang] { rang += 'a'; }));
        v.whenAlarmTriggers(script.call([&rang] { rang += 'b'; }));
        v.whenAlarmTriggers(other.call([&rang] { rang += 'c'; }));
        v.engineOn = true;
        v.tryToTriggerAlarm(true); frame();
        check(rang.empty() && v.alarmTimer == 0, "a running engine has no alarm to trigger");
        v.engineOn = false; v.alarmOnlyFromHotwire = true;
        v.tryToTriggerAlarm(false); frame();
        check(rang.empty() && v.alarmTimer == 0, "an alarm that only the hotwiring triggers ignores other causes");
        v.tryToTriggerAlarm(true);
        check(rang.empty() && v.alarmTimer == 0xFF, "the alarm counts from 255 and its listeners wait for the next Process");
        frame();
        check(rang == "abc", "the alarm listeners run in the next frame, in the order they were registered");
        // a moved vehicle keeps its listeners and their order
        Vehicle moved = std::move(v);
        rang.clear(); other.stop();
        moved.alarmTimer = 0;
        moved.tryToTriggerAlarm(true); frame();
        check(rang == "ab" && moved.alarmTimer == 0xFF, "a moved vehicle keeps its listeners in order and a stopped script's listener is skipped");
        Vehicle plain; plain.init(info,0,at,0,0);
        plain.whenAlarmTriggers(script.call([&rang] { rang += 'z'; }));
        rang.clear();
        plain.tryToTriggerAlarm(true); frame();
        check(rang.empty() && plain.alarmTimer == 0, "a car with no hotwire class has no alarm");
        plain.setHotWireMode(1); plain.dead_ = true;
        plain.tryToTriggerAlarm(true); frame();
        check(rang.empty() && plain.alarmTimer == 0, "a dead car has no alarm");
        // an explosion's force sets the alarm off (AffectEntities calls TryToTriggerAlarm(false) after the force)
        Vehicle hit; hit.init(info,0,at,0,0);
        hit.setHotWireMode(1);
        hit.whenAlarmTriggers(script.call([&rang] { rang += 'e'; }));
        const ExplosionBlast blast(at, 0, 0x7000, 0x10000, 0x1000, 0);
        RandInit(0);
        hit.explosionHit(blast, false); frame();
        check(rang == "e" && hit.alarmTimer == 0xFF, "an explosion that pushes a parked generated car sets its alarm off");

        // cCar::UpdateAlarm over the 255 frames of the countdown, by hotwire class
        VehicleInfo lamps{};
        lamps.raw[0x8F] = 1;   // info +0x8E bit 8: the vehicle has head lights
        auto run = [&](int cls, int& horns, int& hornEvent, int& lit) {
            Vehicle car; car.init(lamps, 0, at, 0, 0);
            car.setHotWireMode(cls);
            car.tryToTriggerAlarm(true);
            horns = 0; hornEvent = 0; lit = 0;
            bool hazardsSeen = false;
            for (int i = 0; i < 300 && car.alarmTimer; ++i) {
                const int h = car.updateAlarm();
                if (h) { ++horns; hornEvent = h; }
                lit += car.headLights();
                hazardsSeen |= car.hazards;
            }
            check(car.alarmTimer == 0 && !car.headLights() && !car.hazards && !(car.indicators & 1),
                  "the countdown ends with StopAlarm: no alarm, lights off, no hazards, no left indicator");
            return hazardsSeen;
        };
        int horns, event, lit;
        const bool hazards1 = run(1, horns, event, lit);
        check(horns == 16 && event == 0x46 && hazards1 && lit == 0,
              "class 1: the horn (0x46) and the hazards each time the count is a multiple of 16");
        const bool hazards2 = run(2, horns, event, lit);
        check(horns == 0 && !hazards2 && lit == 127,
              "class 2: the lights flash with the count's bit 2 (its horn needs bit 2 clear: never)");
        run(3, horns, event, lit);
        check(horns == 255 && event == 0x50 && lit == 127, "class 3: the horn (0x50) every frame, the lights with bit 1");
        Vehicle wreck; wreck.init(lamps, 0, at, 0, 0);
        wreck.setHotWireMode(3);
        wreck.alarmTimer = 0x80;
        wreck.dead_ = true;
        check(wreck.updateAlarm() == 0 && wreck.alarmTimer == 0, "a wreck's alarm stops at once, silent");

        // cWheeledVehicle::UpdateHeadLights: one frame in 4 for the engine, one in 128 for the clock
        Vehicle lit2; lit2.init(lamps, 0, at, 0, 0);
        lit2.uid = 0x105;   // (its +0x63 byte: 5)
        lit2.lampResource_ = 0x1234;
        lit2.engineOn = true;
        lit2.seatUser[0] = 7;
        const uint32_t night = 22u << 12, noon = 12u << 12;
        lit2.updateHeadLights(0x80 - 5 + 1, night);
        check(!lit2.headLights(), "off the 4-frame beat nothing changes");
        lit2.updateHeadLights(0x80 - 5 + 4, night);
        check(!lit2.headLights(), "on the 4-frame beat but not the 128-frame one the clock is not read");
        lit2.updateHeadLights(0x80 - 5, night);
        check(lit2.headLights(), "a driven car with its engine on lights up at 22:00");
        lit2.updateHeadLights(0x100 - 5, noon);
        check(!lit2.headLights(), "and puts them out at noon");
        lit2.updateHeadLights(0x100 - 5, 6u << 12);
        check(lit2.headLights(), "06:00 is still night (07:00 .. 20:00 is day)");
        lit2.seatUser[0] = -1;
        lit2.updateHeadLights(0x180 - 5, noon);
        check(lit2.headLights(), "with no driver and the engine running the lights stay as they were");
        lit2.alarmTimer = 3;
        lit2.engineOn = false;
        lit2.updateHeadLights(0x180 - 5, noon);
        check(lit2.headLights(), "nothing changes while the alarm runs");
        lit2.alarmTimer = 0;
        lit2.updateHeadLights(0x180 - 5 + 4, noon);
        check(!lit2.headLights(), "an engine that stops puts them out on the next beat");
        lit2.lampResource_ = 0xFFFF;
        lit2.engineOn = true; lit2.seatUser[0] = 7;
        lit2.updateHeadLights(0x80 - 5, night);
        check(!lit2.headLights(), "a vehicle with no lamp model never lights");
        Vehicle dark; dark.init(info, 0, at, 0, 0);   // no info +0x8E bit 8
        dark.setHeadLights(true);
        check(!dark.headLights(), "a vehicle without head lights in its info cannot turn them on");
    }
    static void lockedDoors() {
        // cVehicle::DamageDoors: a locked car keeps its four doors on, while the hatch can still come off
        VehicleInfo info{}; info.raw[0x94]=1; info.raw[0x110]=2;
        const int32_t at[3]={};
        int lockedDoorFlaps = 0, lockedHatchFlaps = 0, unlockedDoorFlaps = 0;
        for (uint32_t seed = 0; seed < 400; ++seed) {
            for (int locked = 0; locked < 2; ++locked) {
                Vehicle v; v.init(info,0,at,0,0); v.doorsLocked = locked;
                RandInit(seed); v.damageDoors(20);
                if (locked) {
                    lockedDoorFlaps += (v.flapBits_ & 0xF) != 0;
                    lockedHatchFlaps += (v.flapBits_ & 0x10) != 0;
                } else unlockedDoorFlaps += (v.flapBits_ & 0xF) != 0;
            }
        }
        check(lockedDoorFlaps == 0 && unlockedDoorFlaps > 0,
              "a locked car's doors never come off in damage, while an unlocked car's do");
        check(lockedHatchFlaps > 0, "a locked car's hatch can still come off in damage");
    }
    static void debris() {
        VehicleInfo info{}; info.raw[0x94]=1; info.raw[0x95]=255; info.raw[0x96]=255; info.raw[0x97]=255;
        info.raw[0x110]=255;
        const int32_t at[3]={10*4096,20*4096,4096};
        Vehicle v; v.init(info,0,at,0,0); v.vel[0]=2*4096;
        Model model;
        NodeMatrix root{}; root.r[0][0]=root.r[1][1]=root.r[2][2]=1;
        model.world={root,root}; model.world[1].t[0]=-1; model.world[1].t[2]=2;
        RandInit(0);
        check(v.createDebris(0,0xA000,model) && !v.hasDoor(0), "detaching a door removes it from usable door slots");
        check(v.debris_[0].pos[0]==at[0]-4096 && v.debris_[0].pos[2]==at[2]+2*4096,
              "fragment starts at its model node in the vehicle's world transform");
        check(!v.createDebris(0,0xA000,model) && !v.createDebris(1,0xA000,model),
              "a missing node or already detached door cannot emit another fragment");
        auto& d=v.debris_[0];
        d.velocity[0]=d.velocity[1]=0; d.velocity[2]=40960;
        std::fill(d.angular,d.angular+3,0);
        const int32_t oldZ=d.pos[2]; v.processDebris(&model);
        check(d.velocity[2]==35173 && d.pos[2]==oldZ+1167, "debris uses the reference gravity, drag and 17/512 time step");
        const int32_t worldX=d.pos[0]; v.pos[0]+=100*4096;
        float matrix[16]; v.modelMatrix(matrix); NodeMatrix node;
        check(v.debrisNode(1,matrix,node) && std::abs(node.t[0]+matrix[12]-worldX/4096.f)<0.001f,
              "moving the wreck cannot drag its detached door through the world");
        d.pos[2]=-20*4096; v.processDebris(&model);
        check(d.pos[2]==-20*4096, "debris stops below the original -20-unit cutoff");
        check(v.repair() && v.hasDoor(0) && !v.debris_[0].detached, "repair restores missing door geometry and usability");
        v.engineOn=true; v.indicators=3; v.setDead();
        // cVehicle::SetDead masks +0x948 with 0xFB_FFFF_FD7F: the left indicator and the hazards go, the right bit
        // stays (a wreck has no driver, and without one only both bits together are drawn)
        check(!v.engineOn && v.indicators == 2 && !v.hazards && v.dead(), "a burnt wreck keeps only the right indicator bit");
        v.releaseEffects();
    }
};

struct WaterTestAccess {
    static void fountain(const Fountain& f, const int32_t at[3]) {
        check(std::equal(f.pos_,f.pos_+3,at) && f.vel_[0]==-1024 && f.vel_[1]==0 && f.vel_[2]==6144,
              "hydrant fountain stays at its base with the reference opposing horizontal jet and 1.5-unit lift");
    }
    static void run() {
        WaterCannon jet; const int32_t at[3]={},v[3]={0,0,6144};
        jet.input(at,v,0);
        check(jet.splash_.has_value(), "water input creates the missing nozzle splash emitter");
        jet.step();
        for(int i=1;i<90;++i) { jet.input(at,v,i); jet.step(); }
        check(jet.splash_.has_value() && jet.age_[(jet.head_-1)&15]==2, "sustained water input keeps its spray and ring stream alive");
        WaterCannon dry; dry.flags&=~8; dry.input(at,v,0);
        check(!dry.splash_, "the water splash flag controls spray emission");
    }
};

struct PlayerTestAccess {
    static void requireFullIntegration(Player& player) { player.clearance_ = 0; }
    static void fightIdle() {
        Player player;int upper=0,legs=1;
        player.upperAim=true;
        check(player.fightIdle(upper,legs) && player.fightIdleFrames_==89 &&
              upper==player.bodySet*275+104 && legs==player.bodySet*275+105,
              "unarmed aiming refreshes ninety fight-idle ticks before consuming the current tick");
        player.upperAim=false;
        for(int i=0;i<89;++i) check(player.fightIdle(upper,legs),"fight idle retains its original ninety-frame duration");
        check(!player.fightIdle(upper,legs),"fight idle releases its pose on the exact timer boundary");
        for(int weapon:{5,7,6,8,9}) {
            player.weaponType=weapon;player.upperAim=true;
            check(player.fightIdle(upper,legs) && player.fightIdleFrames_==0 &&
                  upper==player.bodySet*275+(weapon==6?231:weapon==8||weapon==9?239:234),
                  "aimed sidearms use their native pose without retaining an unarmed fight timer");
        }
        player.weaponType=0;player.upperAim=true;player.level_=3;
        check(!player.fightIdle(upper,legs) && player.fightIdleFrames_==0,"sprinting cancels the unarmed fight-idle timer");
        player.level_=2;player.upperAim=false;player.fightIdleFrames_=10;
        player.frameUpper_=0;player.frameLegs_=6<<8;
        check(player.walkFrame()==6,"fight-idle footsteps use the moving legs rather than the independent combat upper body");
        player.weaponType=3;
        check(!player.fightIdle(upper,legs) && !player.fightIdleFrames_,"equipping a melee weapon ends unarmed fight idle");
    }
    static void gait(Player& p, int frame, int level = 2, bool grounded = true, int legsFrame = -1) {
        p.frameUpper_ = frame << 8; p.frameLegs_ = (legsFrame < 0 ? frame : legsFrame) << 8;
        p.level_ = (uint8_t)level; p.onGround_ = grounded;
    }
};

struct SoundTestAccess {
    static void run() {
        Game game;
        game.vehicleInfos.resize(1); game.vehicleInfos[0] = VehicleInfo{};
        game.vehicleInfos[0].raw[0x8E] = 64;
        game.cars.resize(1); Vehicle& v = game.cars[0];
        v.infoId = 0; v.uid = 1; game.playerCar = 0;
        Sound sound;
        for (EventInfo& event : sound.tables_.events) { event.mode = 2; event.pan = -1; }
        for (int event : {0x31,0x32,0xD,0x56}) sound.tables_.events[event].mode = 1;
        sound.tables_.gears[0].vol = 20;
        sound.carBankEnum_ = 0;
        VehicleTestAccess::drive(v, true, false, 20000);
        Sound::Entity entity;
        sound.playerCar(game, v, entity);
        check(sound.state_ != 5, "forward acceleration does not trigger reverse sound state");
        check(std::none_of(std::begin(entity.s), std::end(entity.s), [](auto& s){ return s.event == 0x56 || s.event == 0x57; }),
              "firetruck reverse alarm is not emitted in forward gear");
        entity = Sound::Entity{};
        VehicleTestAccess::drive(v, true, true, 20000);
        sound.playerCar(game, v, entity);
        check(sound.state_ == 5, "reverse acceleration enters reversing state");
        check(std::any_of(std::begin(entity.s), std::end(entity.s), [](auto& s){ return s.event == 0x56; }),
              "reverse alarm remains available while actually reversing");
        VehicleTestAccess::drive(v, false, false, 0); v.vel[0] = 20;
        entity = Sound::Entity{};
        sound.playerCar(game, v, entity);
        check(sound.state_ == 0 && sound.volA_ == 0 && sound.volB_ == 0,
              "stopping with tiny physics drift resets the driving loops");
        check(std::all_of(std::begin(entity.s), std::end(entity.s), [](auto& s){ return (s.event != 0x31 && s.event != 0x32) || s.volume == 0; }),
              "engine volume offset cannot unmute a stopped driving loop");
        sound.state_ = 4; sound.revs_ = 400000; sound.volA_ = 100; sound.volB_ = 100;
        v.uid = 2; sound.playerCar(game, v, entity);
        check(sound.playerUid_ == 2 && sound.state_ == 0 && sound.revs_ == 0,
              "changing cars resets engine state even with the same sound bank");
        sound.carBanks_["carbnk1"].data = {1,2,3,4};
        sound.tables_.gears[0].bank = 1; sound.carBankEnum_ = -1;
        game.dataDir = "this-path-does-not-exist";
        sound.playerCar(game,v,entity);
        const auto* cached = sound.activeCarBank_;
        check(cached == &sound.carBanks_.at("carbnk1") && cached->data.size() == 4,
              "first entry selects its preloaded engine bank without opening the data directory");
        v.uid = 4; sound.playerCar(game,v,entity);
        check(sound.activeCarBank_ == cached && cached->data.data() == sound.carBanks_.at("carbnk1").data.data(),
              "a fresh car of the same model shares the cached bank without copying or loading samples");

        Sound::Entity loop;
        loop.s[0].event = 0x31; loop.s[0].radius = 300; loop.s[0].volume = 100;
        loop.s[0].active = false;
        sound.processEntity(game, loop, false);
        check(loop.s[0].event == 0x9C, "unrefreshed loop is removed before it can restart on entering earshot");
        loop.s[0].event = 0x31; loop.s[0].sfx = 0; loop.s[0].freq = 300;
        sound.addEvent(loop, 0x31, 80, 400, 1);
        check(loop.s[0].sfx == 1 && loop.s[0].freq == 0 && loop.s[0].radius == 400,
              "changing a looping sample replaces its sample and pitch state");

        Sound::Entity door;
        sound.addEvent(door, 0x61, 120, 1000, -1);
        v.uid = 3;
        sound.playerCar(game, v, door);
        check(std::any_of(std::begin(door.s), std::end(door.s), [](auto& s){ return s.event == 0x61; }),
              "taking the driver's seat preserves the queued closing-door sound");
        sound.stopLoops(door);
        check(std::any_of(std::begin(door.s), std::end(door.s), [](auto& s){ return s.event == 0x61; }) &&
              std::none_of(std::begin(door.s), std::end(door.s), [](auto& s){ return s.event == 0x31 || s.event == 0x32; }),
              "leaving the driver's seat stops engine loops but preserves closing-door one-shots");

        game.playerCar = -1;
        auto footfalls = [&]() { return std::count_if(std::begin(sound.ped_.s), std::end(sound.ped_.s), [](auto& s){ return s.event == 0x35; }); };
        PlayerTestAccess::gait(game.player, 0); sound.playerPed(game);
        check(footfalls() == 0, "walking cycle starts before the first footfall");
        PlayerTestAccess::gait(game.player, 6); sound.playerPed(game); sound.playerPed(game);
        check(footfalls() == 1 && sound.ped_.s[0].volume == 0x23 && sound.ped_.s[0].radius == 200,
              "first footfall follows the original unarmed frame, event volume and radius without repeats");
        PlayerTestAccess::gait(game.player, 12); sound.playerPed(game);
        check(footfalls() == 1, "first half-cycle produces one footfall");
        PlayerTestAccess::gait(game.player, 13); sound.playerPed(game);
        check(footfalls() == 2, "second footfall follows the second animation phase");
        PlayerTestAccess::gait(game.player, 0); sound.playerPed(game);
        PlayerTestAccess::gait(game.player, 7, 3); sound.playerPed(game);
        check(footfalls() == 3, "sprinting and skipped animation frames still alternate footfalls");
        PlayerTestAccess::gait(game.player, 14, 2, false); sound.playerPed(game);
        check(footfalls() == 3, "airborne player does not emit footsteps");
        PlayerTestAccess::gait(game.player, 6, 0); sound.playerPed(game);
        check(footfalls() == 3, "stationary player does not emit footsteps");
        game.player.attached = true; sound.playerPed(game);
        check(footfalls() == 0, "entry animations discard pending footsteps");
        game.player.attached = false; game.player.dead = true; sound.playerPed(game);
        check(footfalls() == 0, "dead player does not emit footsteps");
        game.player.dead = false;
        for (int weapon = 0; weapon < 28; ++weapon) {
            sound.stopSlots(sound.ped_); sound.firstFoot_ = true; sound.lastWalkFrame_ = -1;
            game.player.weaponType = weapon; game.player.weaponState = 0;
            PlayerTestAccess::gait(game.player, 0, 2, true, 6);
            sound.playerPed(game);
            const bool legs = weapon < 20 && ((1u << weapon) & 0x3FC1Eu);
            check(footfalls() == (legs ? 1 : 0),
                  "held weapons select the original upper/legs footstep cycle, including the sword");
            if (legs) {
                PlayerTestAccess::gait(game.player, 0, 2, true, 13); sound.playerPed(game);
                check(footfalls() == 2, "a fixed weapon upper pose cannot suppress alternating leg footfalls");
            }
        }
        for (int state = 0; state <= 4; ++state) {
            sound.stopSlots(sound.ped_); sound.firstFoot_ = true; sound.lastWalkFrame_ = -1;
            game.player.weaponType = 19; game.player.weaponState = state;
            PlayerTestAccess::gait(game.player, 0, 2, true, 6); sound.playerPed(game);
            check(footfalls() == ((state == 1 || state == 2) ? 1 : 0),
                  "taser footsteps select the legs only while firing or cooling down");
        }
        game.player.weaponType = game.player.weaponState = 0;
        sound.stopSlots(sound.ped_);

        // Arbitrary synthetic mapping and PCM, not the game's sound table or recordings.
        sound.res_.data.resize(0x20 + 2048, 128);
        const uint32_t length = 2048, rate = 22050;
        std::memcpy(sound.res_.data.data() + 4, &length, 4);
        std::memcpy(sound.res_.data.data() + 0x14, &rate, 4);
        sound.res_.entries.resize(18);
        sound.res_.entries[17] = {0, 0x20 + length, rate};
        sound.tables_.propSfx[4] = {17, 91, 0};
        const int32_t at[3] = {0, 0, 0};
        std::copy(at, at + 3, game.player.pos);
        sound.propSmash(at, -1); sound.propSmash(at, 57);
        check(sound.script_[0].s[0].event == 0x9C, "invalid smash effects do not index the sound table");
        sound.propSmash(at, 4);
        const auto& smash = sound.script_[0].s[0];
        check(smash.event == 0x30 && smash.sfx == 17 && smash.volume == 91 && smash.radius == 300,
              "object smash uses its mapped resident sample, volume and original positional event");
        for (int i = 0; i < 9; ++i) sound.propSmash(at, 4);
        check(std::count_if(std::begin(sound.script_), std::end(sound.script_), [](auto& e){ return e.s[0].event == 0x30; }) == 8,
              "simultaneous object sounds occupy the original eight one-shot entities without overwriting");
        Audio_SetSfxPaused(true);
        game.cars.clear(); sound.update(game);
        check(std::all_of(std::begin(sound.script_), std::end(sound.script_), [](auto& e){ return e.s[0].voice && Audio_SfxPlaying(e.s[0].voice); }),
              "object sounds start from resident PCM and survive without any vehicle entity");
        for (auto& e : sound.script_) sound.stopSlots(e);
        sound.propSmash(at, 4); sound.script_[0].pos[0] = 1000 * 4096; sound.update(game);
        check(sound.script_[0].s[0].event == 0x9C, "distant object sounds expire and release their script slot");
        sound.tables_.events[0x6C].mode=1; sound.tables_.events[0x6C].sfx=17;
        sound.waterStream(100,at,60);
        check(sound.water_.at(100).s[0].event==0x6C && sound.water_.at(100).s[0].radius==300,
              "water streams use their resident looping event and reference positional radius");
        sound.update(game); const int waterVoice=sound.water_.at(100).s[0].voice;
        check(waterVoice && Audio_SfxPlaying(waterVoice), "water loop starts from the resident sound bank");
        sound.waterStream(100,at,50); sound.update(game);
        check(sound.water_.at(100).s[0].voice==waterVoice, "refreshing a water stream preserves its voice instead of restarting it");
        sound.update(game);
        check(sound.water_.empty() && !Audio_SfxPlaying(waterVoice), "removing a fountain stops its loop and releases its audio entity");
        Audio_SetSfxPaused(false);
    }
};

struct CollisionTestAccess {
    // cMinigameCam: the slide along the view's right vector, cut short by a wall; the sine curve and the field of view
    static void minigameCamTests() {
        Collision col;
        col.world_.assign(40000,0);
        auto cell = std::make_unique<Collision::Cell>(); cell->loaded = true;
        const int32_t x = -2475*4096, y = -1475*4096;
        cell->boxes.push_back({x,y,6*4096,4096,4*4096,2048,0,0});
        col.cells_[2020] = std::move(cell);
        const int32_t right[3] = {4096,0,0};
        {
            const int32_t eye[3] = {x-20*4096,y,28*4096}, follow[3] = {x-20*4096,y,0};
            MinigameCam cam;
            cam.start(col,eye,0,0xD4E4,right,0xA000,follow,false,0);
            check(cam.target()[0] == x-10*4096 && cam.target()[1] == y && cam.target()[2] == 28*4096,
                  "an open slide ends 10 units along the right vector");
            int32_t at[3];
            cam.update(follow,&col); cam.position(at);
            check(at[0] == eye[0] && cam.fov() < 0x1555, "the first frame is still at the start, the lens already narrowing");
            for (int i = 1; i < 25; ++i) cam.update(follow,&col);
            check(cam.fov() == 0xE39, "after 25 frames the field of view is 0xE39 (20 degrees half-angle)");
            cam.update(follow,&col); cam.update(follow,&col); cam.position(at);
            const int32_t stopped = at[0];
            cam.update(follow,&col); cam.position(at);
            check(at[0] == stopped && stopped < x-10*4096 && stopped > x-10*4096-0x200,
                  "it stops after frame 26, just short of the end (sin of 26/25 of 90 degrees)");
        }
        {
            const int32_t eye[3] = {x-6*4096,y,6*4096}, follow[3] = {x-6*4096,y,0};
            MinigameCam cam;
            cam.start(col,eye,0,0xD4E4,right,0xA000,follow,false,0);
            check(std::abs(cam.target()[0]-(x-4096-0x14CC)) < 0x100 && cam.target()[2] == 6*4096,
                  "a wall stops the slide 1.3 units back from the contact");
        }
    }
    static void cameraTests() {
        Collision col;
        col.world_.assign(40000,0);
        auto cell = std::make_unique<Collision::Cell>(); cell->loaded = true;
        const int32_t x = -2475*4096, y = -1475*4096;
        auto& boxes = cell->boxes;
        boxes.push_back({x,y,6*4096,4096,4*4096,2048,0,0});
        col.cells_[2020] = std::move(cell);
        const int32_t target[3] = {x+3686,y,0}, vertical[3] = {x+3686,y,28*4096};
        int32_t camera[3] = {x-10*4096,y,28*4096};
        CameraObstruction state;
        for (int i = 0; i < 5; ++i) state.count(target,vertical,true,&col);
        state.recover(target,camera,&col);
        check(state.blockedFrames() == 5 && camera[0] == x-10*4096,
              "brief occlusion does not teleport the camera before six blocked frames");
        state.count(target,vertical,true,&col); state.recover(target,camera,&col);
        check(camera[0] > x+4096 && camera[1] == y && camera[2] == 28*4096+0x28,
              "sustained roof occlusion escapes the nearest edge and stores the original raised camera height");
        state.count(target,camera,true,&col);
        check(!state.blockedFrames(), "a recovered clear view resets the consecutive obstruction counter");
        state.reset(6); camera[0] = x-25*4096;
        boxes.clear(); boxes.push_back({x-10*4096,y,8*4096,4096,4096,8*4096,0,0});
        state.recover(target,camera,&col);
        check(camera[0] == target[0] && camera[1] == target[1],
              "distant blocked view recentres above the target when both vertical checks are clear");
        camera[0] = x-25*4096;
        boxes.push_back({target[0],y,45*4096,4096,4096,4096,0,0});
        state.recover(target,camera,&col);
        check(camera[0] == x-25*4096, "overhead obstruction prevents unsafe camera recentering");
        {
            boxes.clear(); boxes.push_back({x,y,6*4096,4*4096,8*4096,2048,0,0});
            const int32_t below[3] = {x,y,0};
            int32_t escaping[3] = {x-10*4096,y,28*4096};
            const int32_t escapedX = x+4*4096+0x14CD+0x28;
            state.reset(6); state.recover(below,escaping,&col);
            check(escaping[0] == escapedX && escaping[1] == y && escaping[2] == 28*4096+0x28,
                  "roof recovery tests both side routes horizontally at target height before committing the raised camera pose");
            boxes.push_back({escapedX,y,15*4096,4096,4096,2048,0,0});
            escaping[0] = x-10*4096; escaping[1] = y; escaping[2] = 28*4096;
            state.recover(below,escaping,&col);
            check(escaping[0] == x-10*4096 && escaping[1] == y && escaping[2] == 28*4096,
                  "a blocked vertical clearance probe rejects the escape without partially changing camera position");
        }
        boxes.clear(); boxes.push_back({x,y,6*4096,4096,4096,4096,0,2});
        Collision::LineHit hit;
        const int32_t a[3] = {x,y,0}, b[3] = {x,y,20*4096};
        check(col.staticLine(a,b,0x200,&hit) && hit.isBox && hit.box.flags == 2 && !col.staticLine(a,b,0x2200),
              "camera box filter preserves the original flag-2 cell gate");
        boxes.push_back({x,y,12*4096,4096,4096,4096,0,0});
        check(col.staticLine(a,b,0x80002200,&hit) && hit.box.flags == 2,
              "an unflagged hit opens the cell gate for its flagged boxes too");
        boxes[0].flags = 4;
        check(col.staticLine(a,b,0x1200,&hit) && hit.box.cz == 12*4096,
              "line filter excludes box flag 4 independently of the cell gate");
        std::reverse(boxes.begin(),boxes.end());
        check(col.staticLine(a,b,0x40000200,&hit) && hit.box.cz == 6*4096,
              "nearest line result uses contact fraction rather than shape-list order");
        auto next = std::make_unique<Collision::Cell>(); next->loaded = true;
        next->boxes.push_back({x+50*4096,y,6*4096,2*4096,4096,4096,0,2});
        col.cells_[2120] = std::move(next);
        const int32_t acrossA[3] = {x-10*4096,y,6*4096}, acrossB[3] = {x+60*4096,y,6*4096};
        check(!col.staticLine(acrossA,acrossB,0x80002200),
              "a failed gate ends a multi-cell query instead of testing earlier cells");
        check(col.staticLine(acrossA,acrossB,0x80000200), "ordinary box queries still visit the same blocked segment");
        col.cells_.erase(2120);
        boxes.clear(); col.cells_[2020]->cyls.push_back({x,y,0,4096,8*4096,0});
        const int32_t sideA[3] = {x-5*4096,y,4096}, sideB[3] = {x+5*4096,y,4096};
        check(col.staticLine(sideA,sideB,0x400,&hit) && !hit.isBox && hit.fraction > 0,
              "static line queries support cylinders without inventing a box result");
        FollowCarCam car; FollowPedCam ped;
        ped.reset(target,0); ped.inherit(vertical,0,55000,6);
        car.inherit(camera,0,55000,ped.blockedFrames());
        check(car.blockedFrames() == 6, "entry carries shared obstruction state to the vehicle camera");
        ped.reset(target,0);
        check(!ped.blockedFrames(), "fresh camera reset discards stale occlusion state");
    }
    static void propScene(Game& g, int32_t height = 0) {
        Collision::Prop p{}; p.x = -2475 * 4096; p.y = -1475 * 4096; p.z = height;
        g.player.pos[0] = p.x; g.player.pos[1] = p.y; g.player.pos[2] = p.z;
        auto cell = std::make_unique<Collision::Cell>(); cell->loaded = true;
        g.collision.world_.assign(10000*4,0);
        cell->groundMap.assign(400, 0x55); // synthetic land
        if (height > 0) cell->boxes.push_back({p.x,p.y,height/2,24*4096,24*4096,height/2,0,0});
        cell->props.push_back(p);
        Collision::Cell::PropShapes shapes;
        shapes.box0 = (uint32_t)cell->boxes.size();
        g.props.shapes(p, cell->boxes, cell->cyls, cell->meshes);
        shapes.boxes = (uint32_t)cell->boxes.size() - shapes.box0;
        shapes.cyls = (uint32_t)cell->cyls.size(); shapes.meshes = (uint32_t)cell->meshes.size();
        shapes.physical = true;
        cell->propShapes.push_back(shapes);
        g.collision.cells_[2020] = std::move(cell);
    }
    static bool solid(const Game& g) { return g.collision.cells_.at(2020)->propShapes[0].solid; }
    static void sea(Game& g) { g.collision.cells_.at(2020)->groundMap.assign(400,0); }
    static Collision::Prop garagePlacement(Game& g) {
        auto& p = g.collision.cells_.at(2020)->props[0]; p.kind = 1;
        return p;
    }
    static void physical(Game& g,bool on) { g.collision.cells_.at(2020)->propShapes[0].physical=on; }
    static void wall(Game& g) {
        const auto& p=g.collision.cells_.at(2020)->props[0];
        g.collision.setPropSolid(20,20,0,false);
        g.collision.cells_.at(2020)->boxes.push_back({p.x+5*4096,p.y,6*4096,4096,12*4096,6*4096,0,0});
    }
    static void run() {
        Collision col;
        int32_t p[3] = {-0xDAC000 + 20 * 0x32000 - 500, -0x9C4000 + 20 * 0x32000 + 1000, 4096};
        auto cell = std::make_unique<Collision::Cell>(); cell->loaded = true;
        cell->boxes.push_back({p[0] + 1000,p[1],4096,1000,1000,4096,0,0});
        col.cells_[20 * 100 + 20] = std::move(cell);
        Collision::Candidates candidates;
        col.candidates(p, 4096, false, candidates);
        check(candidates.boxes.size() == 1, "prop across a collision-cell boundary stays a candidate");
        auto& boxes = col.cells_[2020]->boxes;
        for (int i = 0; i < 70; ++i) boxes.push_back(boxes[0]);
        col.candidates(p, 4096, false, candidates);
        check(candidates.boxes.size() == 71, "dense collision lists do not discard later prop shapes");
        Collision::Cell::PropShapes dynamic; dynamic.box0=0; dynamic.boxes=1; dynamic.physical=true;
        col.cells_[2020]->propShapes.push_back(dynamic);
        col.candidates(p,4096,false,candidates,false);
        check(candidates.boxes.size()==70, "vehicle world queries omit only props handled by the physical contact pass");
        col.candidates(p,4096,false,candidates);
        check(candidates.boxes.size()==71, "pedestrian and camera queries still collide with unbroken movable props");
    }
};

struct PropTestAccess {
    static std::unique_ptr<Model> cuboid(int top, float nodeZ = 0) {
        auto m = std::make_unique<Model>(); m->scale = 0.25f;
        NodeMatrix node{}; node.r[0][0] = node.r[1][1] = node.r[2][2] = 1; node.t[2] = nodeZ;
        m->world.push_back(node);
        for (int x : {-2,2}) for (int y : {-4,4}) for (int z : {0,top}) {
            ModelVertex v{}; v.x = (int16_t)x; v.y = (int16_t)y; v.z = (int16_t)z;
            m->verts.push_back(v);
        }
        ModelBatch batch{}; batch.count = 8; m->batches.push_back(batch);
        return m;
    }
    static void furniture(Game& g, int effect, uint16_t broken = 101) {
        PropLibrary::Def def{}; def.model = 100; def.broken = broken; def.kind = 1;
        def.shapes = {{1,{0,0,0,4096,8192,16384}}};
        g.props.defs_.push_back(def);
        g.props.kinds_.push_back({0,0,-1,-1,0,0}); // test canonical lookup with a differing packed kind
        g.props.kinds_.push_back({1,15,5,-1.f/4096,(uint8_t)effect});
        g.props.models_[100] = cuboid(16, 0.25f);
        g.props.models_[101] = cuboid(4, 0.25f);
    }
    static void movable(Game& g) { g.props.kinds_[1].smashForce=-1; g.props.kinds_[1].uprootForce=.1f; }
    static void allowUproot(Game& g) { g.props.kinds_[1].uprootForce=.1f; }
    static void wide(Game& g) { g.props.defs_[0].shapes={{1,{0,0,0,12*4096,4*4096,2*4096}}}; }
    static void run() {
        PropLibrary lib;
        PropLibrary::Def def{};
        def.shapes = {{1,{0,0,0,8192,8192,8192}}, {4,{4096,0,0}},
                      {5,{0,0,0}}, {5,{8192,0,0}}, {5,{0,8192,0}}, {6,{1,2,3}}};
        lib.defs_.push_back(def);
        Collision::Prop prop{}; prop.x = 4096; prop.y = 8192;
        std::vector<Collision::Box> boxes; std::vector<Collision::Cyl> cyls; std::vector<Collision::Mesh> meshes;
        lib.shapes(prop, boxes, cyls, meshes);
        check(boxes.size() == 1 && boxes[0].cz == 4096 && boxes[0].hz == 4096, "prop boxes retain the resource's bottom-centre convention");
        check(meshes.size() == 1 && meshes[0].tris.size() == 1 && meshes[0].verts[0] == 8192 && meshes[0].tris[0].v[2] == 2,
              "prop mesh offset, vertices and one-based triangle indices are preserved");
        float radius, height; lib.footprint(0, radius, height);
        check(std::abs(radius - 3.f) < 0.001f && height == 2.f, "impact footprint includes the mesh header's offset");
        def.shapes = {{3,{0,0,8192,4096}}}; lib.defs_[0] = def;
        lib.footprint(0, radius, height);
        check(radius == 1.f && height == 3.f, "sphere footprint ends one radius above its centre");

        Game g; furniture(g, 36);
        check(g.props.smashedModel(0) == g.props.brokenModel(0), "valid broken model is selected");
        g.props.defs_[0].broken = 0xFFFE;
        check(!g.props.smashedModel(0), "remove-model sentinel cannot fall back to the intact model");
        g.props.defs_[0].broken = 0xFFFF;
        check(g.props.smashedModel(0) == g.props.model(0), "retain-model sentinel preserves the original mesh");
        g.props.defs_[0].broken = 102; g.props.models_[102].reset();
        check(!g.props.smashedModel(0), "failed replacement does not resurrect the undamaged object");
    }
};

struct ParticlesTestAccess {
    static size_t count() { return TheParticles().emitters_.size(); }
    static const Emitter* at(size_t i) { return TheParticles().emitters_.at(i).get(); }
    static const Emitter* at(const Particles& p, size_t i) { return p.emitters_.at(i).get(); }
    static const Particle& particle(const Emitter& e, size_t i = 0) { return e.parts_.at(i); }
    static bool billboard(const Emitter& e) { return e.billboard_; }
    static bool additive(const Emitter& e) { return e.additive_; }
    static int sprite(const Emitter& e) { return e.sprite_; }
    static int active(const Emitter& e) { return e.alive_; }
    static void step(Emitter& e, Particle& p, uint32_t frame) { e.frame_ = frame; e.updateParticle(p); }
    static void clear() { TheParticles().emitters_.clear(); }
};

struct GameTestAccess {
    static void navigationTexts(Game& g) {
        g.mainText_.resize(203);
        g.mainText_[101] = u"Alpha"; g.mainText_[202] = u"Beta";
    }
    static void snapshot(Game& g) { g.snapshotPoses(); }
    static size_t explosions(const Game& g) { return g.explosions_.size(); }
    static void blastPosition(const Game& g, int32_t out[3]) { std::copy(g.explosions_.front().pos,g.explosions_.front().pos+3,out); }
    static void processExplosions(Game& g) { g.processVehicleDeaths(); }
    static int explosionType(const Game& g) { return g.explosions_.front().type; }
    static int explosionState(const Game& g) { return g.explosions_.front().state; }
    static unsigned cloudCount(const Game& g, const int32_t at[3]) { return g.explosionParticleCount(at); }
};

struct NavigationTestAccess {
    static void configure(ZoneManager& zones) {
        zones.clear();
        zones.navigation_.rectangles = {{"A",-20,-20,20,20}, {"B",10,-20,30,20}, {"A",40,-20,50,20}};
        zones.navigationInfo_ = {{101,0,false}, {202,0,false}, {101,0,false}};
    }
    static void run() {
        const auto q = [](int grid) { return grid*5*4096; };
        ZoneManager zones;
        configure(zones);
        check(zones.playerInNewNavigationZone(q(15),0,0) && zones.currentNavigationText(q(15),0,0) == 101,
              "a first player-zone query emits the localized name of the first containing rectangle");
        check(zones.textKey(q(25),0) == 202, "an arbitrary navigation query populates the shared recent-zone cache");
        const int next = zones.navigation_.next;
        check(!zones.playerInNewNavigationZone(q(15),0,0) && zones.currentNavigationText(q(15),0,0) == 101 &&
              zones.navigation_.next == next,
              "a player's own rectangle wins an overlap without advancing the generic query cursor");
        check(zones.playerInNewNavigationZone(q(25),0,0) && !zones.playerInNewNavigationZone(q(15),0,0) &&
              zones.currentNavigationText(q(15),0,0) == 202,
              "moving into the second rectangle retains its name on returning to the overlap");
        check(zones.playerInNewNavigationZone(q(5),0,1) && zones.currentNavigationText(q(15),0,1) == 101 &&
              zones.currentNavigationText(q(15),0,0) == 202,
              "the two reserved player cache slots retain independent overlapping rectangles");
        check(zones.playerInNewNavigationZone(q(45),0,0) && !zones.playerInNewNavigationZone(q(5),0,0),
              "changing rectangle without changing its unsigned text key does not publish another caption");
        check(!zones.playerInNewNavigationZone(q(1000),0,0) && zones.navigation_.recent[0] == -1 &&
              zones.currentNavigationText(q(1000),0,0) == 143 && zones.playerInNewNavigationZone(q(5),0,0),
              "leaving all geometry clears the player cache without a caption and re-entry publishes again");
        check(!zones.playerInNewNavigationZone(q(-20),0,0) && zones.playerInNewNavigationZone(q(20),0,0),
              "player rectangle tests exclude the low boundary and include the high boundary");

        auto game = std::make_unique<Game>();
        configure(const_cast<ZoneManager&>(game->traffic.zones()));
        GameTestAccess::navigationTexts(*game);
        std::fill(game->player.pos,game->player.pos+3,0);
        game->player.pos[0] = q(5);
        game->tick();
        const auto top = [&] { return HudText::HudInfoTestAccess::miscTop(game->hudText); };
        check(top() && top()->text == u"Alpha" && top()->frames == 99,
              "the actual game tick admits the localized zone caption and ages it on the same prephysics frame");
        game->cutscene = true; game->player.pos[0] = q(25); game->tick();
        game->cutscene = false; game->tick();
        check(top() && top()->text == u"Alpha" && top()->frames == 97 &&
              HudText::HudInfoTestAccess::miscCount(game->hudText) == 1,
              "a cutscene consumes a real zone transition without deferring its caption until control returns");
        game->player.pos[0] = q(5); game->tick();
        game->player.pos[0] = q(25); game->tick();
        check(top() && top()->text == u"Beta" && top()->frames == 99 &&
              HudText::HudInfoTestAccess::miscCount(game->hudText) == 3,
              "a later real zone transition interrupts the misc head while retaining the older caption nodes");
        game->world.timeCycle().setExtraColours(true);
        game->player.pos[0] = q(5); game->processNavigationText();
        game->world.timeCycle().setExtraColours(false);
        game->processNavigationText();
        check(top() && top()->text == u"Beta" && HudText::HudInfoTestAccess::miscCount(game->hudText) == 3,
              "interior extra colours suppress admission and still consume the transition instead of queuing a delayed name");
    }
};

struct PropDynamicsTestAccess {
    static int32_t lowest(const RigidBody& body) {
        int32_t vertices[8][3]; body.bboxVerts(vertices);
        int32_t z = INT32_MAX;
        for (auto& v : vertices) z = std::min(z, v[2]);
        return z;
    }
    static void run() {
        const int32_t force[3] = {200*4096,0,0};
        Game hydrant; PropTestAccess::furniture(hydrant,9,0xFFFF); CollisionTestAccess::propScene(hydrant);
        auto tap=hydrant.propDynamics.makeBody(hydrant,20,20,0);
        const int32_t tapAt[3]={tap.prop.x,tap.prop.y,tap.prop.z};
        hydrant.propDynamics.applyForce(hydrant,tap,tapAt,force);
        check(tap.broken && !tap.collidable && tap.fountain && !tap.body.active(),
              "hydrant smash tilts its anchored model, clears contacts and starts a fountain");
        if(tap.fountain) WaterTestAccess::fountain(*tap.fountain,tapAt);
        float tilted[16]; tap.body.matrix(tilted);
        check(std::abs(tilted[8])>0.4f && std::abs(tilted[8])<0.44f, "hydrant tilt is capped at 25 degrees");
        auto upright=hydrant.propDynamics.makeBody(hydrant,20,20,0);
        const int32_t vertical[3]={0,0,200*4096};
        hydrant.propDynamics.applyForce(hydrant,upright,tapAt,vertical);
        check(!upright.broken && !upright.fountain && upright.collidable, "vertical hydrant impacts cannot substitute a sideways break");
        Game newsstand; PropTestAccess::furniture(newsstand,42); CollisionTestAccess::propScene(newsstand);
        auto news = newsstand.propDynamics.makeBody(newsstand,20,20,0);
        int32_t newsAt[3] = {news.prop.x,news.prop.y,news.prop.z+4096};
        const size_t firstEmitter = ParticlesTestAccess::count();
        newsstand.propDynamics.applyForce(newsstand,news,newsAt,force);
        check(ParticlesTestAccess::count() == firstEmitter+2 &&
              dynamic_cast<const WoodEmitter*>(ParticlesTestAccess::at(firstEmitter)) &&
              dynamic_cast<const PaperEmitter*>(ParticlesTestAccess::at(firstEmitter+1)),
              "newsstand breakage dispatches both wooden fragments and its distinct four-paper burst");
        newsstand.propDynamics.applyForce(newsstand,news,newsAt,force);
        check(ParticlesTestAccess::count() == firstEmitter+2, "hitting a broken prop cannot replay its smash burst");
        // Smash3's petrol pump: a type-7 big-vehicle explosion at its jittered centre and a petrol fire
        Game pump; PropTestAccess::furniture(pump,21); CollisionTestAccess::propScene(pump);
        auto pumpBody = pump.propDynamics.makeBody(pump,20,20,0);
        pump.propDynamics.applyForce(pump,pumpBody,newsAt,force);
        check(GameTestAccess::explosions(pump) == 1 && GameTestAccess::explosionType(pump) == 7 &&
              pump.fires.list().size() == 1 && pump.fires.list()[0].petrol && pump.fires.list()[0].life == 900,
              "a smashed petrol pump queues a type-7 explosion and starts a 900-frame petrol fire");
        pump.fires.clear();
        Game explosive; PropTestAccess::furniture(explosive,28); PropTestAccess::allowUproot(explosive);
        CollisionTestAccess::propScene(explosive);
        auto barrel = explosive.propDynamics.makeBody(explosive,20,20,0);
        int32_t blastCentre[3], blast[3]; barrel.body.worldCG(blastCentre);
        RandInit(0); const size_t beforeBlast = ParticlesTestAccess::count();
        explosive.propDynamics.applyForce(explosive,barrel,newsAt,force);
        GameTestAccess::blastPosition(explosive,blast);
        check(GameTestAccess::explosions(explosive) == 1 && !barrel.collidable &&
              blast[0] == blastCentre[0]-409 && blast[1] == blastCentre[1]-136 && blast[2] == blastCentre[2]+104 &&
              Rand32Critical(0) == 0xC910A194 && ParticlesTestAccess::count() == beforeBlast,
              "explosive prop queues one blast at its jittered world centre using three critical draws and clears contacts");
        explosive.propDynamics.applyForce(explosive,barrel,newsAt,force);
        check(GameTestAccess::explosions(explosive) == 1, "a smashed explosive prop cannot queue a second explosion");
        for (int i = 0; i < 2; ++i) GameTestAccess::processExplosions(explosive);
        check(ParticlesTestAccess::count() == beforeBlast, "generic prop explosion waits through its first two Process calls");
        GameTestAccess::processExplosions(explosive);
        check(ParticlesTestAccess::count() == beforeBlast+2 &&
              dynamic_cast<const ExplosionFlash*>(ParticlesTestAccess::at(beforeBlast)) &&
              dynamic_cast<const ExplosionCloud*>(ParticlesTestAccess::at(beforeBlast+1)),
              "third Process produces the typed flash and cloud without inventing vehicle debris");
        for (int i = 0; i < 10; ++i) GameTestAccess::processExplosions(explosive);
        check(GameTestAccess::explosions(explosive) == 1 && ParticlesTestAccess::count() == beforeBlast+2,
              "generic blast remains in its final state without replaying particles");
        GameTestAccess::processExplosions(explosive);
        check(GameTestAccess::explosions(explosive) == 0, "generic explosion leaves its final state after eleven Process calls");
        for (int effect : {23,30}) {
            Game vendor; PropTestAccess::furniture(vendor,effect); CollisionTestAccess::propScene(vendor);
            auto cart = vendor.propDynamics.makeBody(vendor,20,20,0);
            const size_t before = ParticlesTestAccess::count();
            const int32_t source[3] = {}, velocity[3] = {20*4096,0,0};
            RandInit(0); vendor.propDynamics.applyForce(vendor,cart,newsAt,force,source,velocity,true);
            check(GameTestAccess::explosions(vendor) == 1 && Rand32Critical(0) == 0x269EC3,
                  "both hotdog cart variants queue a small generic vehicle-impact blast without jitter or camera-shake random draws");
            for (int i = 0; i < 3; ++i) GameTestAccess::processExplosions(vendor);
            const Emitter* flash = ParticlesTestAccess::at(before);
            check(ParticlesTestAccess::count() == before+2 && dynamic_cast<const ExplosionFlash*>(flash) &&
                  ParticlesTestAccess::particle(*flash).grow == 2815 && ParticlesTestAccess::particle(*flash).size == 112,
                  "vehicle-struck hotdog cart preserves the reference 0x8CC scale through its delayed flash");
            // ApplyWorldForce hands Smash the force's magnitude: a hard push bursts the cart as the small blast
            Game other; PropTestAccess::furniture(other,effect); CollisionTestAccess::propScene(other);
            auto pushed = other.propDynamics.makeBody(other,20,20,0);
            other.propDynamics.applyForce(other,pushed,newsAt,force);
            check(GameTestAccess::explosions(other) == 1 && GameTestAccess::explosionType(other) == 0,
                  "a hard nonvehicle push bursts a hotdog cart at once with the small generic blast");
            // Damage hands Smash the damage beyond the health: finishing it off softly opens the gas jet
            Game jet; PropTestAccess::furniture(jet,effect); CollisionTestAccess::propScene(jet);
            auto shot = jet.propDynamics.makeBody(jet,20,20,0);
            const int32_t along[3] = {4096,0,0};
            jet.propDynamics.damage(jet,shot,20,7,along);
            check(GameTestAccess::explosions(jet) == 1 && GameTestAccess::explosionType(jet) == 11,
                  "a hotdog cart finished off by a little damage opens its type-11 gas jet");
            jet.muzzleFlashes.beginTick(); GameTestAccess::processExplosions(jet);
            check(jet.muzzleFlashes.count() == 1, "the gas jet draws its type-1 flame every frame");
            int frames = 1;
            while (GameTestAccess::explosionState(jet) == 0 && frames < 100) { GameTestAccess::processExplosions(jet); ++frames; }
            check(frames == 64, "the gas jet burns for sixty-three frames before it bursts");
        }
        for (int effect : {10,41}) {
            Game glass; PropTestAccess::furniture(glass,effect); PropTestAccess::allowUproot(glass);
            CollisionTestAccess::propScene(glass);
            auto prop = glass.propDynamics.makeBody(glass,20,20,0);
            // Force an exact quarter turn to catch debris incorrectly placed on the world X axis.
            prop.body.right[0]=0; prop.body.right[1]=4096;
            prop.body.fwd[0]=-4096; prop.body.fwd[1]=0;
            const size_t before = ParticlesTestAccess::count();
            glass.propDynamics.applyForce(glass,prop,newsAt,force);
            const size_t woodCount = effect == 41 ? 1 : 0;
            check(ParticlesTestAccess::count() == before+woodCount+6 && prop.collidable,
                  "glass emits six pairs of shards, preserving contact; effect 41 also emits wood");
            if (woodCount) check(dynamic_cast<const WoodEmitter*>(ParticlesTestAccess::at(before)),
                                 "combined Smash3 branch emits wood before falling through to glass");
            for (int i=0;i<6;++i) {
                const Emitter* shard = ParticlesTestAccess::at(before+woodCount+i);
                check(dynamic_cast<const GlassEmitter*>(shard) && shard->pos[0] == prop.prop.x &&
                      shard->pos[1] == prop.prop.y-prop.body.hx+i*(2*prop.body.hx/7) &&
                      shard->pos[2] == prop.prop.z+prop.body.hz,
                      "glass origins use the original transformed upper edge and seven-part width spacing");
            }
            glass.propDynamics.applyForce(glass,prop,newsAt,force);
            check(ParticlesTestAccess::count() == before+woodCount+6, "glass cannot replay on subsequent impacts");
        }
        for (int effect : {26,27}) {
            Game gate; PropTestAccess::furniture(gate,effect); CollisionTestAccess::propScene(gate);
            auto prop = gate.propDynamics.makeBody(gate,20,20,0);
            const int32_t impact[3] = {prop.prop.x+2048,prop.prop.y+4096,prop.prop.z+1024};
            const int32_t source[3] = {impact[0]-4096,impact[1],impact[2]}, velocity[3] = {0,20*4096,0};
            const size_t before = ParticlesTestAccess::count();
            gate.propDynamics.applyForce(gate,prop,impact,force,source,velocity);
            const Emitter* debris = ParticlesTestAccess::at(before);
            check(ParticlesTestAccess::count() == before+1 && dynamic_cast<const SlatsEmitter*>(debris) &&
                  debris->pos[0] == impact[0] && debris->pos[1] == impact[1] && debris->pos[2] == impact[2],
                  "both gate smash paths emit slats at the contact point rather than the prop placement");
            gate.propDynamics.applyForce(gate,prop,impact,force,source,velocity);
            check(prop.broken && !prop.uprooted && ParticlesTestAccess::count() == before+1,
                  "gate debris emits once without inventing physics for its anchored remnant");
        }
        for (int effect : {11,12,20,24,29,32,33,34,36,39,43,44,45,46,47,48,49,50,51,52,53,54,55}) {
            Game furniture; PropTestAccess::furniture(furniture,effect); CollisionTestAccess::propScene(furniture);
            auto prop = furniture.propDynamics.makeBody(furniture,20,20,0);
            const size_t before = ParticlesTestAccess::count();
            furniture.propDynamics.applyForce(furniture,prop,newsAt,force);
            check(ParticlesTestAccess::count() == before+1 &&
                  dynamic_cast<const WoodEmitter*>(ParticlesTestAccess::at(before)),
                  "verified furniture smash branch emits fragments instead of only switching meshes");
            Game movable; PropTestAccess::furniture(movable,effect); PropTestAccess::allowUproot(movable);
            CollisionTestAccess::propScene(movable);
            auto loose = movable.propDynamics.makeBody(movable,20,20,0);
            movable.propDynamics.applyForce(movable,loose,newsAt,force);
            check(loose.uprooted && loose.collidable == (effect != 20 && effect != 50),
                  "smash contact flags remain distinct from the original bullet-ignore flag");
        }
        Game g; PropTestAccess::furniture(g,36); CollisionTestAccess::propScene(g);
        auto& dynamics = g.propDynamics;
        auto anchored = dynamics.makeBody(g,20,20,0);
        check(anchored.prop.kind == 0 && anchored.body.mass_ == 4096,
              "prop mass comes from the canonical definition even if the packed kind differs");
        const int32_t point[3] = {anchored.prop.x,anchored.prop.y,anchored.prop.z+4096};
        dynamics.applyForce(g,anchored,point,force);
        check(anchored.broken && !anchored.uprooted && !anchored.body.active(),
              "smashing alone preserves anchored remnants instead of giving them a made-up impulse");
        dynamics.loose_.push_back(anchored);
        const int32_t z = anchored.body.pos[2];
        for (int i=0;i<90;++i) dynamics.update(g);
        check(dynamics.loose_[0].body.pos[2] == z, "anchored broken model keeps its placement");
        check(!CollisionTestAccess::solid(g) && (*g.collision.props(20,20))[0].state != 0,
              "broken prop loses its standing collision and light/render state");
        check(PropDynamics::drawnModel(g,anchored) == g.props.brokenModel(0), "broken-model state is preserved");
        check(!anchored.collidable, "negative Q12 uproot sentinel disables collisions on an anchored broken remnant");

        Game lamp; PropTestAccess::furniture(lamp,7,0xFFFF); CollisionTestAccess::propScene(lamp);
        auto falling = lamp.propDynamics.makeBody(lamp,20,20,0);
        int32_t at[3]={falling.prop.x,falling.prop.y,falling.prop.z+4096};
        lamp.propDynamics.applyForce(lamp,falling,at,force);
        lamp.propDynamics.loose_.push_back(falling);
        for (int i=0;i<7;++i) lamp.propDynamics.update(lamp);
        auto& post = lamp.propDynamics.loose_[0];
        check(post.lampTimer == 53 && !post.body.active(), "lamp bends during the original countdown before enabling physics at 53");
        lamp.propDynamics.update(lamp);
        check(post.lampTimer == 52 && post.body.active(), "lamp enters full physics at the original countdown phase");
        for (int i=0;i<60;++i) lamp.propDynamics.update(lamp);
        check(!post.lampTimer && !post.body.active(), "lamp fall window ends instead of integrating forever");

        PropLibrary::Physics shape{}; shape.half[0]=2048; shape.half[1]=4096; shape.half[2]=8192;
        shape.centre[2]=shape.cg[2]=8192;
        Collision::Prop placement{}; placement.z=10*4096;
        RigidBody light,heavy;
        light.init(placement,shape,4096,false); heavy.init(placement,shape,8192,false);
        light.setToPhysics(true); heavy.setToPhysics(true);
        const int32_t push[3]={30*4096,0,0}; int32_t cg[3]; light.worldCG(cg);
        light.applyWorldForce(cg,push); heavy.applyWorldForce(cg,push);
        light.recalcKinematics(); heavy.recalcKinematics();
        check(light.vel[0] == 4080 && heavy.vel[0] == 2040, "original reciprocal mass and 17/512 frame step control acceleration");
        int32_t offset[3]={cg[0]+4096,cg[1]+4096,cg[2]+4096};
        const int32_t twist[3]={0,40*4096,20*4096};
        light.applyWorldForce(offset,twist); light.recalcKinematics();
        check(light.angVel[0] && light.angVel[1] && light.angVel[2], "off-centre forces rotate the object about all three axes");
        const int32_t before=light.pos[0]; light.integrateStep(4096);
        check(light.pos[0] != before, "rigid-body velocity moves its centre of gravity");
        RigidBody fixed; fixed.init(placement,shape,-4096,false); fixed.setToPhysics(true);
        fixed.applyWorldForce(offset,twist); fixed.recalcKinematics();
        check(!fixed.active() && fixed.vel[0] == 0, "infinite-mass props cannot be uprooted by ordinary forces");
        RigidBody planar; planar.init(placement,shape,4096,true); planar.setToPhysics(true);
        planar.angVel[0]=planar.angVel[1]=planar.angVel[2]=4096;
        planar.integrateStep(4096); planar.damp();
        check(planar.up[0] == 0 && planar.up[1] == 0 && planar.angVel[0] == 0 && planar.angVel[1] == 0 && planar.angVel[2] != 0,
              "kind's planar flag preserves upright props while allowing yaw");
        light.vel[0]=1000*4096; light.recalcKinematics();
        check(light.speed() < 90*4096, "dynamic prop speed uses the original cap");

        RigidBody rotation; rotation.init(placement,shape,4096,false); rotation.setToPhysics(true);
        const int32_t quaternion[4]={100,-200,300,4079},angular[3]={4096,-2048,1024};
        const int32_t centre[3]={12345,-23456,34567},velocity[3]={4096,-8192,12288};
        std::copy(quaternion,quaternion+4,rotation.q_); std::copy(angular,angular+3,rotation.angVel);
        std::copy(centre,centre+3,rotation.cgWorld_); std::copy(velocity,velocity+3,rotation.vel);
        rotation.integrateStep(4096);
        const int32_t expectedQuat[4]={169,-230,319,4073},expectedCG[3]={12481,-23728,34975};
        check(std::equal(rotation.q_,rotation.q_+4,expectedQuat) && std::equal(rotation.cgWorld_,rotation.cgWorld_+3,expectedCG),
              "quaternion normalisation and Q12 frame arithmetic retain original numerical results");

        Game bridge; PropTestAccess::furniture(bridge,0,0xFFFF); CollisionTestAccess::propScene(bridge,3*4096);
        placement.x=bridge.player.pos[0]; placement.y=bridge.player.pos[1]; placement.z=8*4096;
        RigidBody body; body.init(placement,shape,4096,false);
        const int32_t axis[3]={0,4096,0}; body.rotate(axis,0x4000); body.setToPhysics(true); body.vel[2]=-80*4096;
        bool roadContact=false;
        for (int i=0;i<4;++i) { body.process(bridge.collision); roadContact |= body.contact(); }
        check(lowest(body) >= 3*4096-16, "swept box corners prevent fast falls through an elevated road");
        check(roadContact, "raised-road collision is reported to settling logic");

        Game wall; PropTestAccess::furniture(wall,0,0xFFFF); CollisionTestAccess::propScene(wall);
        CollisionTestAccess::wall(wall);
        placement.x=wall.player.pos[0]; placement.y=wall.player.pos[1]; placement.z=3*4096;
        RigidBody sliding; sliding.init(placement,shape,4096,false); sliding.setToPhysics(true); sliding.vel[0]=80*4096;
        bool wallContact=false;
        for(int i=0;i<6;++i) {
            sliding.process(wall.collision); wallContact |= sliding.contact();
            int32_t vertices[8][3]; sliding.bboxVerts(vertices);
            for(auto& v:vertices) check(v[0] <= placement.x+4*4096+16, "fast prop remains on the approach side of a wall");
        }
        check(wallContact, "rigid prop hits world geometry on horizontal axes as well as the ground");

        Game impacts; PropTestAccess::furniture(impacts,0,0xFFFF); CollisionTestAccess::propScene(impacts);
        PropTestAccess::movable(impacts);
        auto prop=impacts.propDynamics.makeBody(impacts,20,20,0);
        VehicleInfo info{};
        auto put16=[&](int off,int v){info.raw[off]=(uint8_t)v;info.raw[off+1]=(uint8_t)(v>>8);};
        put16(0x28,4096); put16(0x2A,8192); put16(0x2C,4096);
        const int32_t mass=2*4096; std::memcpy(info.raw+0x50,&mass,4);
        int32_t startPos[3]={prop.prop.x-4096,prop.prop.y,0};
        Vehicle car; car.init(info,0,startPos,0,0);
        car.vel[0]=-20*4096; car.vel[1]=0;
        impacts.propDynamics.hit(impacts,car,prop);
        check(!prop.uprooted, "motion away from a prop cannot break it using total vehicle speed");
        car.vel[0]=20*4096; car.vel[1]=0;
        check(impacts.propDynamics.hit(impacts,car,prop) && prop.uprooted && prop.body.active(),
              "contact impulse uproots the prop and activates full rigid-body physics");
        check(car.vel[0] < 20*4096 && prop.body.vel[0] > 0, "car and loose prop exchange reciprocal collision impulses");

        auto moving=impacts.propDynamics.makeBody(impacts,20,20,0),standing=moving;
        moving.uprooted=true; moving.body.setToPhysics(true);
        moving.body.cgWorld_[0]-=4096; moving.body.syncFromIntegrator(); moving.body.vel[0]=20*4096;
        check(impacts.propDynamics.hit(impacts,moving,standing) && standing.uprooted && standing.body.active(),
              "loose furniture can uproot another prop instead of passing through it");
        check(moving.body.vel[0] < 20*4096 && standing.body.vel[0] > 0,
              "prop pairs exchange mass and inertia based contact forces");
        moving.body.vel[0]=-20*4096; standing.body.vel[0]=20*4096;
        check(!impacts.propDynamics.hit(impacts,moving,standing), "separating props do not receive another collision impulse");
        int reactions[2]{};
        for(int separate=0;separate<2;++separate) {
            Game scene; PropTestAccess::furniture(scene,0,0xFFFF); PropTestAccess::movable(scene); PropTestAccess::wide(scene);
            CollisionTestAccess::propScene(scene); CollisionTestAccess::physical(scene,separate!=0);
            int32_t from[3]={scene.player.pos[0],scene.player.pos[1]-12*4096,0};
            scene.cars.resize(1); auto& vehicle=scene.cars[0]; vehicle.init(info,0,from,0,0);
            vehicle.setToPhysics(true); vehicle.vel[1]=30*4096;
            for(int frame=0;frame<90 && !scene.propDynamics.looseCount();++frame) {
                scene.propDynamics.checkImpacts(scene); vehicle.integrate(&scene.collision);
            }
            reactions[separate]=scene.propDynamics.looseCount();
        }
        check(!reactions[0] && reactions[1]==1,
              "a wide movable prop must receive its impact instead of stopping the car as an infinite-mass world box first");
    }
};

class FireProbe : public FireEmitter {
public:
    using FireEmitter::FireEmitter;
    int active() const { return alive_; }
    const Particle& first() const { return parts_[0]; }
};

class PaperProbe : public PaperEmitter {
public:
    using PaperEmitter::PaperEmitter;
    const Particle& first() const { return parts_[0]; }
    int active() const { return alive_; }
    bool billboard() const { return billboard_; }
    void terminalFall() { parts_[0].v[2] = -1000; updateParticle(parts_[0]); }
};

class WoodProbe : public WoodEmitter {
public:
    using WoodEmitter::WoodEmitter;
    const Particle& first() const { return parts_[0]; }
    int active() const { return alive_; }
    bool billboard() const { return billboard_; }
    void terminalFall() { parts_[0].v[2]=-0x800; parts_[0].p[2]=-0x6FFF; parts_[0].size=1; updateParticle(parts_[0]); }
};

class GlassProbe : public GlassEmitter {
public:
    using GlassEmitter::GlassEmitter;
    const Particle& first() const { return parts_[0]; }
    int active() const { return alive_; }
    bool billboard() const { return billboard_; }
};

class GarbageProbe : public GarbageEmitter {
public:
    using GarbageEmitter::GarbageEmitter;
    const Particle& first() const { return parts_[0]; }
    int active() const { return alive_; }
};

class SlatsProbe : public SlatsEmitter {
public:
    using SlatsEmitter::SlatsEmitter;
    const Particle& particle(int i) const { return parts_[i]; }
    int active() const { return alive_; }
    int sprite() const { return sprite_; }
    void step(Particle& p) { updateParticle(p); }
    void quad(const Particle& p, float out[4][3]) const { vertices(p,out); }
};

static void slats() {
    const int32_t origin[3] = {}, a[3] = {-4*4096,0,0}, b[3] = {4*4096,0,0}, velocity[3] = {0,4096,0};
    RandInit(0);
    SlatsProbe textured(origin,velocity,a,b,0xFFFFFF,0xFFFFFF,true,true,0x808080);
    check(textured.active() == 6 && textured.sprite() == 24, "textured gate fragments launch six strips during construction");
    for (int i=0;i<6;++i) {
        const Particle& p = textured.particle(i);
        check(p.life == 300 && p.grow == 0 && p.alpha == 31 && p.colour == 0x5AD6 &&
              p.p[0] == ((i & 1) ? 144 : -144) && p.p[1] == 0 && p.p[2] == 72 && p.v[2] == -1 &&
              p.size >= 18 && p.size < 72 && ((i & 1) ? p.spin >= 0x71C : p.spin <= -0x71C) &&
              p.angle == ((i & 1) ? 0x3FFF : 0xC001),
              "gate strips alternate endpoints, retain inverse-range quantisation and spin in opposite directions");
    }
    Particle fall = textured.particle(0);
    const Particle before = fall; textured.step(fall);
    check(fall.p[2] == before.p[2]+before.v[2] && fall.v[2] == -2 &&
          fall.spin == ((before.spin*0xE66) >> 12) && fall.life == 298 &&
          fall.v[0] == ((before.v[0]*0xF33) >> 12),
          "slats advance before damping horizontal motion and accelerating their downward speed");
    fall.p[2] = 0; fall.v[2] = -2; fall.life = 16;
    textured.step(fall);
    check(fall.p[2] == 3 && !fall.v[0] && !fall.v[1] && !fall.v[2] && !fall.spin && fall.alphaStep == -3,
          "slats stop below the original zero-height floor and begin fading in the final fifteen lifetime units");
    textured.step(fall);
    check(fall.p[2] == 3 && fall.alpha == 28, "resting slats stay at the reference offset while fading");
    const int32_t raised[3] = {0,0,10*4096};
    SlatsProbe elevated(raised,velocity,a,b,0xFFFFFF,0xFFFFFF,false,true,0);
    Particle belowOrigin = before; belowOrigin.p[2] = -144; belowOrigin.v[2] = -2;
    elevated.step(belowOrigin);
    check(belowOrigin.v[2] == -3 && belowOrigin.p[2] == -146,
          "slats below an elevated impact point still fall while they remain above the world-zero plane");
    belowOrigin.p[2] = -400; elevated.step(belowOrigin);
    check(belowOrigin.p[2] == 3 && !belowOrigin.v[2], "the slat floor test includes the emitter's world height");
    for (int i=0;i<160;++i) textured.process();
    check(textured.finished(), "six gate fragments expire and allow their emitter to be removed");
    RandInit(0);
    SlatsProbe slow(origin,velocity,a,b,0x4B74FD,0x4B74FD,false,true,0x808080);
    RandInit(0);
    SlatsProbe fast(origin,velocity,a,b,0x4B74FD,0x4B74FD,false,false,0x808080);
    check(slow.sprite() == 0 && slow.particle(0).colour == 0x35F6 && fast.particle(0).v[1] > slow.particle(0).v[1],
          "plain slats keep the warm ambient tint and the constructor distinguishes slow and fast launches");
    const int32_t small[3] = {1,1,0}, large[3] = {4096,4096,0};
    RandInit(0); SlatsProbe smallLaunch(origin,small,a,b,0xFFFFFF,0xFFFFFF,false,false,0);
    RandInit(0); SlatsProbe largeLaunch(origin,large,a,b,0xFFFFFF,0xFFFFFF,false,false,0);
    check(smallLaunch.particle(0).v[0] == largeLaunch.particle(0).v[0] &&
          smallLaunch.particle(0).v[1] == largeLaunch.particle(0).v[1],
          "slat launch normalisation rounds the original float result and is independent of force magnitude");
    const int32_t tiny[3] = {1,1,1};
    SlatsProbe invalid(origin,velocity,tiny,tiny,0xFFFFFF,0xFFFFFF,false,true,0);
    check(invalid.finished(), "degenerate gate endpoints cannot emit uninitialised particle data");
    Particle geometry{}; geometry.p[0]=144; geometry.p[2]=72; geometry.angle=0; geometry.size=64;
    float quad[4][3]; slow.quad(geometry,quad);
    check(std::abs(quad[0][0]-quad[1][0]) < 0.0001f && quad[0][1] > quad[1][1] &&
          quad[3][0]-quad[0][0] > 0.49f && quad[3][0]-quad[0][0] < 0.51f &&
          quad[0][1]-quad[1][1] > 3.5f && std::abs(quad[0][2]-2.f) < 0.05f,
          "slats render as long narrow horizontal strips, using the reconstructed range rather than square debris");
    geometry.angle=0x4000; slow.quad(geometry,quad);
    check(quad[1][0] > quad[0][0] && std::abs(quad[1][1]-quad[0][1]) < 0.0001f && quad[3][1] > quad[0][1],
          "slat geometry rotates both the long and short axes with its particle angle");
}

static void garbage() {
    int32_t origin[3] = {};
    GarbageProbe burst(origin, 0x300, false);
    check(!burst.active(), "garbage waits for its first process before emitting");
    burst.process(12u << 12);
    check(burst.active() == 8 && burst.first().life == 28 && burst.first().spin == 3000 && burst.first().grow == -8,
          "a bin smashed loose bursts eight pieces with the original spin, lifetime and shrink");
    check(burst.first().v[2] >= 0x199 - 0x51 && burst.first().v[2] < 0x199 + 0xA4 - 0x51,
          "garbage launches upwards and then falls with its own gravity");
    for (int i = 0; i < 20; ++i) burst.process(12u << 12);
    check(burst.finished(), "garbage pieces expire after thirty ticks");

    GarbageProbe spill(origin, 0x300, true);
    spill.process(12u << 12);
    check(spill.active() == 4, "a bin knocked over spills four pieces at first");
    spill.follow(origin, 0x4000001); spill.process(12u << 12);
    check(spill.active() == 4, "a rolling bin spills only on every other frame");
    spill.process(12u << 12);
    check(spill.active() == 5, "a bin rolling faster than 2 units/s keeps spilling");
    spill.follow(origin, 0x3FFFFFF); spill.process(12u << 12); spill.process(12u << 12);
    check(spill.active() == 5 && !spill.finished(), "a slow bin stops spilling but stays attached");
    spill.release();
    for (int i = 0; i < 20; ++i) spill.process(12u << 12);
    check(spill.finished(), "a released bin's rubbish expires");

    GarbageProbe day(origin, 0x300, false), night(origin, 0x300, false);
    RandInit(0); day.process(12u << 12);
    RandInit(0); night.process(0);
    check(night.first().colour != day.first().colour, "garbage is darker at night");
}

static void randomStreams() {
    RandInit(0);
    const uint32_t values32[] = {0x269EC3,0x55AE9CB2,0xA0C3B2FD,0xC910A194};
    const uint32_t values16[] = {0x269EC3,0x719F22B2,0xD2F5F4FD,0xE72DA594};
    for (int i=0;i<4;++i) {
        check(Rand32Critical(0) == values32[i] && Rand32NonCritical(0) == values32[i],
              "32-bit random streams follow the Android recurrence, including unbounded draws");
        check(Rand16Critical(0) == values16[i] && Rand16NonCritical(0) == values16[i],
              "16-bit random streams have their own recurrence and unbounded state");
    }
    RandInit(0);
    check(Rand32Critical(7) == 0 && Rand32Critical(1000) == 334 &&
          Rand16Critical(7) == 4 && Rand16Critical(1000) == 135,
          "bounded random draws use multiply-and-shift scaling instead of modulo");
    RandInit(0);
    check(Rand32Critical(0) == values32[0], "random stream reseeding restarts the sequence");
    int32_t origin[3] = {};
    GlassProbe glass(origin); glass.process();
    WoodProbe wood(origin,0,0,0xC00,0xFFFFFF,0xFFFFFF,false,0);
    PaperProbe paper(origin,7,0x1EB,0xFFFFFF,0xFFFFFF,true,0x808080); paper.process();
    check(Rand32Critical(0) == values32[1] && Rand16Critical(0) == values16[0],
          "glass, wood and paper cannot consume traffic or other critical random streams");
}

static void explosionsAndShake() {
    const int32_t origin[3] = {}, still[3] = {};
    RandInit(0); ExplosionDebris debris(origin);
    check(Rand16NonCritical(0) == 0x19D934AA && Rand32NonCritical(0) == 0xA9910645 &&
          Rand16Critical(0) == 0x269EC3 && Rand32Critical(0) == 0x269EC3,
          "debris birth consumes twenty-five 16-bit and ten 32-bit noncritical draws without changing simulation streams");
    ExplosionDebris fuelDebris(origin,2);
    const auto& chip = ParticlesTestAccess::particle(debris);
    check(!ParticlesTestAccess::billboard(debris) && ParticlesTestAccess::active(debris) == 5 && chip.life == 31 &&
          chip.alpha == 31 && chip.v[2] == 2048 && chip.p[2] == 1024 &&
          ParticlesTestAccess::particle(debris,1).p[2] == 256 && ParticlesTestAccess::particle(debris,4).p[2] == 4 &&
          ParticlesTestAccess::particle(fuelDebris).colour == 0x1D8E,
          "debris uses five horizontal fragments, repeated height conversion and type-specific colour");
    Particle falling{}; falling.active=1; falling.life=11; falling.alpha=31; falling.alphaStep=-1;
    falling.p[2]=1024; falling.v[2]=2048; falling.v[0]=-100; falling.size=600; falling.spin=10;
    ParticlesTestAccess::step(debris,falling,0);
    check(falling.p[2] == 2663 && falling.v[2] == 1474 && falling.v[0] == -90 && falling.angle == 10 &&
          falling.life == 9 && falling.alpha == 31, "debris applies gravity before travel and damping without fading or an early lifetime cutoff");
    for (int i=0;i<16;++i) debris.process();
    check(debris.finished(), "visible debris still expires at its original lifetime");
    RandInit(0);
    ExplosionFlash flash(origin,0), petrol(origin,2), white(origin,5,2048);
    const Particle& first = ParticlesTestAccess::particle(flash), &second = ParticlesTestAccess::particle(flash,1);
    FireEmitter fire(origin); SmokeEmitter ordinarySmoke(origin,1);
    check(first.colour == 0x37F && ParticlesTestAccess::additive(flash) && ParticlesTestAccess::additive(petrol) &&
          ParticlesTestAccess::additive(white) && ParticlesTestAccess::additive(fire) &&
          !ParticlesTestAccess::additive(ordinarySmoke) && !ParticlesTestAccess::additive(debris),
          "original flash tint stays yellow while flash/fire use additive blending and smoke/debris use ordinary alpha");
    check(!ParticlesTestAccess::billboard(flash) && first.angle == 0 && second.angle == 0x8000 &&
          first.spin == 2048 && second.spin == -2048 && first.p[2] == 512 && second.p[2] == 512 &&
          first.grow == 5120 && second.grow == 5120 && first.size == 204 && second.size == 204,
          "explosion flash consists of two horizontal expanding sprites with opposite spin and a shared height");
    check(Rand32NonCritical(0) == 0x269EC3, "flash construction does not consume an invented random angle");
    const auto& fuel = ParticlesTestAccess::particle(petrol);
    check(fuel.colour == 0x7C00 && fuel.alpha == 10 && fuel.alphaStep == -1 && fuel.life == 48 &&
          fuel.v[0] == 4096 && fuel.grow == 2560 && ParticlesTestAccess::sprite(white) == 14 &&
          ParticlesTestAccess::particle(white).colour == 0x7FFF && ParticlesTestAccess::particle(white).grow == 2560,
          "flash type controls colour, sprite, opacity, duration, damping and scale");
    flash.process(); petrol.process();
    check(ParticlesTestAccess::particle(flash).grow == 5120 && ParticlesTestAccess::particle(petrol).grow == 2303 &&
          ParticlesTestAccess::particle(flash).angle == 2048 && ParticlesTestAccess::particle(flash,1).angle == 30720,
          "only the petrol flash damps its growth while both flash layers rotate in opposite directions");
    for (int i = 0; i < 12; ++i) flash.process();
    check(flash.finished(), "flash layers fade and release their emitter");

    RandInit(0); ExplosionCloud main(origin,4,0,4096,4096,-4096,8);
    check(ParticlesTestAccess::additive(main), "the original complex explosion cloud belongs to the emissive pass");
    const Particle& big = ParticlesTestAccess::particle(main);
    check(ParticlesTestAccess::active(main) == 1 && big.size == 6144 && big.grow == 0 && big.v[0] == 1024 &&
          big.v[1] == -1024 && big.v[2] == 1024 && big.p[2] == 0 && Rand32NonCritical(0) == 0x269EC3,
          "phase-zero main cloud uses inherited velocity and emits exactly once without random draws");
    RandInit(0); ExplosionCloud burst(origin,0,1,4096,0,0,2);
    const Particle& a = ParticlesTestAccess::particle(burst), &b = ParticlesTestAccess::particle(burst,1);
    check(a.v[0] == -819 && a.v[1] == -271 && a.v[2] == 205 && a.p[2] == 1952 && a.size == 3905 && a.grow == 13 &&
          b.v[0] == -541 && b.v[1] == -470 && b.v[2] == 94 && b.p[2] == 2358 && b.size == 3741 && b.grow == 16 &&
          !a.angle && !b.angle && Rand32NonCritical(0) == 0xA9910645 && Rand32Critical(0) == 0x269EC3,
          "generic cloud retains Android birth values, in-place height conversion and five noncritical draws per particle");
    Particle fade{}; fade.active=1; fade.life=6; fade.alpha=28; fade.alphaStep=-1;
    fade.colour=0x7FFF; fade.v[0]=-100; fade.v[1]=100; fade.v[2]=10;
    ParticlesTestAccess::step(burst,fade,1);
    check(fade.life == 4 && fade.alpha == 28 && fade.colour == 0x7BDE && fade.v[0] == -90 && fade.v[1] == 91 && fade.v[2] == 10,
          "cloud damps signed velocity and darkens RGB independently of the global frame's opacity cadence");
    ParticlesTestAccess::step(burst,fade,2);
    check(fade.life == 6 && fade.alpha == 23, "cloud fades only on even game frames and extends life while visible");
    fade.colour = 1 | (0 << 5) | (2 << 10); fade.life=10;
    ParticlesTestAccess::step(burst,fade,3);
    check(fade.colour == (1 | (1 << 10)), "cloud darkening preserves zero channels and stops each channel at one");

    Particles pool; const int32_t at[3] = {10*4096,0,0};
    auto* cloud = pool.add<ExplosionCloud>(at,4,0,4096,0,0,1);
    for (uint32_t i = 0; i < 17; ++i) pool.update(i,12u << 12,origin);
    check(pool.emitterCount() == 1, "cloud waits until lifetime twenty-four before creating its secondary smoke");
    pool.update(17,12u << 12,origin);
    const Emitter* smoke = ParticlesTestAccess::at(pool,1);
    const Particle& cloudParticle = ParticlesTestAccess::particle(*cloud), &smokeParticle = ParticlesTestAccess::particle(*smoke);
    check(pool.emitterCount() == 2 && dynamic_cast<const SmokeEmitter*>(smoke) && smokeParticle.life == 20 &&
          smokeParticle.alpha == 30 && smokeParticle.p[0] == 2047 && smokeParticle.size == 1228 && smokeParticle.grow == 81 &&
          smokeParticle.p[2] == ((cloudParticle.p[2]*819) >> 12) &&
          smokeParticle.v[2] == ((cloudParticle.v[2]*819) >> 13),
          "cloud hands off a scaled particle to player-relative smoke at lifetime twenty-four without invalidating the update loop");
    const int32_t moved[3] = {4096,0,0}; pool.update(18,12u << 12,moved);
    check(smoke->pos[0] == moved[0] && ParticlesTestAccess::particle(*smoke).alpha == 29 &&
          ParticlesTestAccess::particle(*smoke).p[0] == 1843,
          "secondary smoke follows its player's controller while its world position remains fixed");
    for (uint32_t i = 19; i < 100; ++i) pool.update(i,12u << 12,moved);
    check(!pool.emitterCount(), "cloud and its secondary smoke both expire instead of accumulating");

    RandInit(0); CameraShake shake; int32_t pos[3] = {100,200,300};
    shake.start(8192,2867); shake.apply(pos);
    check(pos[0] == 100-8183 && pos[1] == 200-2709 && pos[2] == 300+5144 &&
          Rand32Critical(0) == 0xC910A194 && Rand32NonCritical(0) == 0x269EC3 && Rand16Critical(0) == 0x269EC3,
          "camera shake samples signed horizontal and upward vertical offsets from the critical 32-bit stream only");
    for (int i = 0; i < 20; ++i) shake.apply(pos);
    check(pos[0] == 100 && pos[1] == 200 && pos[2] == 300, "shake subtracts its prior offset and returns to the unshaken pose at cutoff");
    const int32_t near[3] = {50*4096-1,0,0}, boundary[3] = {50*4096,0,0}, above[3] = {0,0,50*4096};
    check(CameraShake::nearExplosion(origin,near) && !CameraShake::nearExplosion(origin,boundary) &&
          !CameraShake::nearExplosion(origin,above), "blast shake uses a strict fifty-unit three-dimensional distance");
    Game game; game.camera.reset(origin,0); game.camera.shake(8192,2867);
    Game clean; clean.camera.reset(origin,0); RandInit(0);
    game.camera.update(origin,0,still,nullptr); clean.camera.update(origin,0,still,nullptr);
    int32_t shaken[3], plain[3]; game.camera.position(shaken); clean.camera.position(plain);
    check(shaken[0]-plain[0] == -8183 && shaken[1]-plain[1] == -2709 && shaken[2]-plain[2] == 5144,
          "on-foot follow camera applies shake after following and collision recovery");
    game.freeCam.on = true; GameTestAccess::snapshot(game);
    game.camera.update(origin,0,still,nullptr);
    int32_t current[3]; game.camera.shakeOffset(current); float offset[3];
    game.renderAlpha = 0; game.cameraShake(offset);
    check(offset[0] == -8183/4096.f, "custom camera reads the previous tick's shake at interpolation alpha zero");
    game.renderAlpha = 0.5f; game.cameraShake(offset);
    check(offset[0] == (-8183 + (int32_t)std::lround((current[0]+8183)*0.5))/4096.f,
          "custom-camera shake interpolates even while a free camera supplies the view");
    game.renderAlpha = 1; game.cameraShake(offset);
    check(offset[0] == current[0]/4096.f, "custom-camera shake reads the current tick at alpha one");
    game.freeCam.on = false;
    Vehicle car; VehicleInfo info{}; car.init(info,0,origin,0,0);
    game.carCam.setBehind(car); clean.carCam.setBehind(car); game.playerCar=0; game.cars.push_back(car);
    game.shakeNearExplosion(near); RandInit(0); game.carCam.update(car,nullptr); clean.carCam.update(car,nullptr);
    game.carCam.position(shaken); clean.carCam.position(plain);
    check(shaken[0]-plain[0] == -8183 && shaken[1]-plain[1] == -2709 && shaken[2]-plain[2] == 5144,
          "nearby explosion selects the active driving camera and shakes its completed follow pose");
    clean.carCam.inherit(plain,0,0xD4E4); game.carCam.inherit(plain,0,0xD4E4);
    game.carCam.update(car,nullptr); clean.carCam.update(car,nullptr);
    game.carCam.position(shaken); clean.carCam.position(plain);
    check(std::equal(shaken,shaken+3,plain), "camera handoff clears old shake offsets");
    const int32_t eye[3] = {};
    game.playerCar=-1; game.camera.inherit(eye,0,0);
    const int32_t close[3]={15*4096,0,0}, far[3]={50*4096,0,0};
    check(GameTestAccess::cloudCount(game,close) == 1 && GameTestAccess::cloudCount(game,far) == 8,
          "generic explosion cloud count follows the original one-to-eight camera-distance rule");
    Game exploding; exploding.cars.emplace_back(); exploding.cars.back().justDied = true;
    ParticlesTestAccess::clear();   // only one explosion-debris emitter may exist at a time
    const size_t before = ParticlesTestAccess::count(); RandInit(0);
    GameTestAccess::processExplosions(exploding); GameTestAccess::processExplosions(exploding);
    check(ParticlesTestAccess::count() == before && Rand32Critical(0) == 0x269EC3,
          "type-four generic explosion waits two Process calls without an invented random delay or early flash");
    GameTestAccess::processExplosions(exploding);
    check(ParticlesTestAccess::count() == before+3 && GameTestAccess::explosions(exploding) == 1,
          "type-four flash, debris and cloud start together on the third Process call");
    for (int i=0;i<11;++i) GameTestAccess::processExplosions(exploding);
    check(!GameTestAccess::explosions(exploding), "type-four generic explosion retains its eleven-call final state");

    // cVehicle::Damage: vehicle 7 blows up as a type-6 cExplosionBigVehicle
    Game bus; bus.cars.emplace_back(); bus.cars.back().infoId = 7; bus.cars.back().justDied = true;
    Pedestrians::Ped bystander; bystander.uid = 3; bystander.body.playerControlled = false;
    bystander.body.pos[0] = 12 * 4096; bystander.body.health = 127;
    bus.peds.peds.push_back(bystander);
    bus.player.pos[0] = 100 * 4096;
    ParticlesTestAccess::clear();
    GameTestAccess::processExplosions(bus);
    check(GameTestAccess::explosions(bus) == 1 && GameTestAccess::explosionType(bus) == 6 &&
          GameTestAccess::explosionState(bus) == 1 && ParticlesTestAccess::count() == 2 &&
          dynamic_cast<const ExplosionFlash*>(ParticlesTestAccess::at(0)) &&
          dynamic_cast<const ExplosionTwirls*>(ParticlesTestAccess::at(1)),
          "a big vehicle's blast flashes, spawns its twirls and hits at once on its first Process");
    check(bus.peds.peds[0].body.health < 127 && bus.peds.peds[0].deadFrames == 0,
          "the big-vehicle blast's fifteen-unit damage radius reaches a pedestrian twelve units away");
    int waited = 0;
    while (GameTestAccess::explosionState(bus) == 1 && waited < 20) { GameTestAccess::processExplosions(bus); ++waited; }
    check(waited >= 5 && waited <= 10 && ParticlesTestAccess::count() == 5,
          "the big-vehicle clouds and debris follow five to ten Process calls later");
    const auto* ring = dynamic_cast<const ExplosionCloud*>(ParticlesTestAccess::at(3));
    check(ring && ParticlesTestAccess::particle(*ring).v[2] == (int16_t)((0xA66 * 0x400) >> 12),
          "the big-vehicle ring rises at the reference 0.65 units a frame");
    for (int i = 0; i < 11 && GameTestAccess::explosions(bus); ++i) GameTestAccess::processExplosions(bus);
    check(!GameTestAccess::explosions(bus), "the big-vehicle explosion destroys itself after its final wait");

    // cExplosionWaterSplashPed: a prop of mass 0.25 falling in: the sound, droplets, then ring, plumes and column
    Game splash; ParticlesTestAccess::clear();
    const int32_t into[3] = {0, 0, 0};
    splash.addWaterSplash(into, 9, still, 0x400);
    check(GameTestAccess::explosions(splash) == 1 && GameTestAccess::explosionType(splash) == 9,
          "a prop entering the water queues a type-9 splash");
    GameTestAccess::processExplosions(splash); GameTestAccess::processExplosions(splash);
    check(ParticlesTestAccess::count() == 0 && GameTestAccess::explosionState(splash) == 1,
          "the splash first plays its sound on the second Process");
    GameTestAccess::processExplosions(splash);
    check(ParticlesTestAccess::count() == 1 && dynamic_cast<const WaterSplashEmitter*>(ParticlesTestAccess::at(0)),
          "the splash throws its droplets next");
    GameTestAccess::processExplosions(splash); GameTestAccess::processExplosions(splash);
    check(ParticlesTestAccess::count() == 4, "a splash of scale 1 adds its ring, plumes and a column of droplets");
    ParticlesTestAccess::clear();
}

static void fireAndCamera() {
    int32_t origin[3] = {0,0,0};
    GlassProbe glass(origin);
    check(!glass.active(), "glass waits for its first process before emitting");
    Emitter* glassBase = &glass; glassBase->process();
    const Particle firstGlass = glass.first();
    check(glass.active() == 2 && !glass.billboard() && firstGlass.colour == 0x7F55 && firstGlass.alpha == 22 &&
          firstGlass.life == 58 && firstGlass.size == 0x4CC-40 && firstGlass.spin >= 2000 && firstGlass.spin < 6000,
          "polymorphic glass processing emits and advances two horizontal daylight shards on the same frame");
    check(firstGlass.p[2] == 0x999+firstGlass.v[2]+40 && firstGlass.v[2] >= 123 && firstGlass.v[2] < 205,
          "glass first moves at its launch speed and then applies its own gravity");
    glass.process(0);
    check(glass.active() == 2 && glass.first().life == 56 && glass.first().colour == firstGlass.colour &&
          glass.first().v[2] == firstGlass.v[2]-40,
          "glass emits only once and keeps its sampled colour when the clock changes");
    for (int i=0;i<29;++i) glass.process();
    check(glass.finished(), "glass shards expire at their sixty-tick lifetime");
    GlassProbe night(origin); night.process(0);
    check(night.first().colour == 0x3148, "night glass uses the independent forty-percent brightness curve");
    GlassProbe dawn(origin); dawn.process(7u << 12);
    GlassProbe dusk(origin); dusk.process(20u << 12);
    check(dawn.first().colour == dusk.first().colour && dawn.first().colour != firstGlass.colour &&
          dawn.first().colour != night.first().colour, "dawn and dusk interpolate the original glass colour");
    WoodProbe tiny(origin,0,0,0xC00,0xFFFFFF,0xFFFFFF,false,0);
    check(tiny.active() == 3 && !tiny.billboard() && tiny.first().colour == 0x7FFF && tiny.first().size == 0x4CC && tiny.first().grow == -40,
          "wood fragment count scales with collision radius and retains untinted colour and shrinking size");
    WoodProbe wood(origin,292,-292,0xA000,0xDEDEDE,0xDEDEDE,true,0x808080);
    check(wood.active() == 12 && wood.first().spin == 3000 && wood.first().life == 120 && wood.first().colour == 0x5294,
          "large moving furniture uses the original twelve-fragment cap, spin, lifetime and ambient tint");
    const Particle firstWood = wood.first(); wood.process();
    check(wood.first().p[0] == firstWood.p[0]+firstWood.v[0] && wood.first().v[0] == ((firstWood.v[0]*0xF33) >> 12) &&
          wood.first().v[2] == firstWood.v[2]-40,
          "moving wood first advances, then applies horizontal damping and gravity");
    const Particle stationary = tiny.first(); tiny.process();
    check(tiny.first().v[0] == stationary.v[0], "stationary-origin wood does not gain moving-furniture damping");
    wood.terminalFall();
    check(wood.first().v[2] == -0x800 && wood.first().p[2] == -0x7000 && wood.first().size == 0,
          "wood preserves the original terminal speed, fall bound and nonnegative size");
    for (int i=0;i<61;++i) wood.process();
    check(wood.finished(), "wood burst expires instead of accumulating persistent emitters");
    PaperProbe paper(origin,7,0x1EB,0xDEDEDE,0xDEDEDE,true,0x808080);
    check(!paper.active(), "paper waits until its first process, preserving random-stream call order");
    paper.process();
    check(paper.active() == 7 && !paper.billboard() && paper.first().size == 0x1EB && paper.first().life == 118 &&
          paper.first().spin == 2000 && paper.first().alpha == 31 && paper.first().colour == 0x5294,
          "paper burst keeps the original count, size, lifetime, spin and ambient tint");
    const Particle firstPaper = paper.first(); paper.process();
    check(paper.first().p[2] == firstPaper.p[2]+firstPaper.v[2] && paper.first().v[2] == firstPaper.v[2]-0x51,
          "paper first moves with its existing velocity, then accelerates downwards");
    paper.terminalFall();
    check(paper.first().v[2] == -0x199, "paper fall speed is capped at the original terminal velocity");
    for(int i=0;i<61;++i) paper.process();
    check(paper.finished(), "one-shot debris expires and can be removed from the particle system");
    PaperProbe plainPaper(origin,7,0x2E1,0xDEDEDE,0xDEDEDE,false,0x808080);
    plainPaper.process();
    check(plainPaper.first().alpha == 15 && plainPaper.first().size == 0x2E1,
          "newspaper fragments preserve the untextured variant and reduced opacity");
    FireProbe fire(origin); fire.addParticle();
    check(fire.active() == 1 && fire.first().life == 31 && fire.first().alpha == 22, "fire emits the original short-lived flame template");
    int initialZ = fire.first().p[2], size = fire.first().size;
    fire.process();
    check(fire.first().p[2] > initialZ && fire.first().size < size && fire.first().alpha == 21,
          "flames rise, shrink and fade");
    for (int i = 0; i < 50; ++i) fire.process();
    check(fire.active() == 0, "flame particles expire");
    Vehicle car;
    VehicleInfo info{};
    car.init(info,0,origin,0,0); car.damage(235); car.processDamage(1);
    check(VehicleTestAccess::fire(car), "burning vehicles create the missing fire emitter");
    car.releaseEffects();
    check(!VehicleTestAccess::fire(car), "vehicle removal releases its flame emitter");
    Game game; game.freeCam.on = true; game.freeCam.cam.eye[2] = 400; game.freeCam.cam.zFar = 150;
    check(!game.showDebug, "prototype HUD and collision diagnostics are off by default");
    check(game.key(SDL_SCANCODE_F3) && game.devMenu.open() && !game.showDebug, "F3 opens the developer menu");
    check(game.key(SDL_SCANCODE_W), "the developer menu keeps the keys from the game");
    check(game.key(SDL_SCANCODE_F3) && !game.devMenu.open(), "F3 closes it again");
    // PC bindings for the original pause overlay: gameplay keys stay consumed while paused.
    check(game.key(SDL_SCANCODE_ESCAPE) && game.pauseOpen && game.uiPaused && !game.quitRequested,
          "Esc opens the pause menu and pauses the simulation");
    check(game.key(SDL_SCANCODE_W) && game.pauseOpen, "paused gameplay input is consumed");
    check(game.key(SDL_SCANCODE_ESCAPE) && !game.pauseOpen && !game.uiPaused, "Esc resumes");
    game.key(SDL_SCANCODE_ESCAPE);
    check(game.key(SDL_SCANCODE_RETURN) && !game.pauseOpen && !game.quitRequested,
          "the confirm binding resumes the original overlay");
    game.setPause(false); game.quitRequested = false;
    WorldCamera cam; game.setRenderDistance(720); game.viewCamera(cam);
    check(cam.zFar > 720 && cam.zFar > game.freeCam.cam.zFar, "freecam far plane includes the requested radius and camera altitude");
    game.setRenderDistance(120); game.viewCamera(cam);
    check(cam.zFar > 400 && cam.zFar < 720, "reducing distance updates the actual camera without mutating the saved lens");

    Game entry;
    entry.camera.reset(origin, 0);
    entry.cars.emplace_back(); entry.cars[0].init(info,0,origin,0,0);
    entry.task.op = Game::CarTask::SlideIn; entry.task.car = 0;
    entry.player.attached = true;
    entry.scriptedInput = true; entry.scriptedMove[0] = 1;
    int32_t beforeView[3]; entry.camera.position(beforeView);
    entry.tick(); // no sprite data: synthetic one-shot completes immediately
    int32_t afterView[3], outgoingView[3]; entry.carCam.position(afterView); entry.camera.position(outgoingView);
    check(entry.playerCar == 0 && entry.player.hidden && entry.player.level() == 0 &&
          std::equal(entry.player.pos, entry.player.pos + 3, entry.cars[0].pos),
          "taking the seat cannot run an extra walking update or move the hidden player outside the vehicle");
    check(std::equal(beforeView,beforeView+3,outgoingView) && !std::equal(beforeView,beforeView+3,afterView),
          "entry updates the inherited car camera immediately and leaves the outgoing camera alone");

    {   // a controller (padinput.h): the keyboard wins, the pad fills in
        HostPad pad; pad.connected = true; pad.lx = 0.3f; pad.ly = 0.1f; pad.rt = 0.75f; pad.a = true;
        float mx = 0, my = 0; bool walk = false, sprint = false, fire = false, throwing = false, horn = false;
        PadInput_OnFoot(pad, mx, my, walk, sprint);
        check(mx == 0.3f && my == 0.1f && walk && sprint, "the left stick moves, a light push walks, A sprints");
        PadInput_Weapons(pad, fire, throwing);
        check(fire && !throwing, "RT fires, LT throws");
        Vehicle::Controls dc;
        PadInput_Driving(pad, dc, horn);
        check(dc.throttle == 0xC00 && dc.steer == (int32_t)(0.3f * 0x1000) && dc.handbrake && !horn,
              "RT accelerates in proportion, the stick steers, A is the handbrake");
        pad.rt = 0; pad.lt = 1; dc = Vehicle::Controls{};
        PadInput_Driving(pad, dc, horn);
        check(dc.throttle == -0x1000, "LT brakes and reverses");
        dc = Vehicle::Controls{}; dc.throttle = 0x1000; dc.steer = -0x1000;
        PadInput_Driving(pad, dc, horn);
        check(dc.throttle == 0x1000 && dc.steer == -0x1000, "the keyboard wins over the controller");
        HostPad none;
        float x = 0, y = 0; bool w = false, s = false;
        PadInput_OnFoot(none, x, y, w, s);
        check(x == 0 && !s, "no controller changes nothing");
    }

    Game wreck;
    std::copy(origin,origin+3,wreck.player.pos);
    wreck.cars.resize(2);
    for (auto& car : wreck.cars) car.init(info,0,origin,0,0);
    wreck.cars[0].damage(255);
    wreck.startEnter(0);
    check(wreck.task.op == Game::CarTask::None, "explicit entry cannot target a burnt wreck");
    wreck.startEnter();
    check(wreck.task.car == 1, "nearest-car entry skips the burnt wreck and finds an intact car");
    wreck.task.op = Game::CarTask::SlideIn; wreck.player.attached = true;
    wreck.cars[1].damage(255);
    check(!wreck.tickTask(false,0) && wreck.task.op == Game::CarTask::None && !wreck.player.attached && wreck.playerCar < 0,
          "a car destroyed during entry cancels the animation before taking the seat");
    wreck.player.dead = true;
    wreck.startEnter(1);
    check(wreck.task.op == Game::CarTask::None, "a dead player cannot start vehicle entry");

    Game occupant;
    occupant.cars.emplace_back(); occupant.cars[0].init(info,0,origin,0,0);
    occupant.cars[0].uid = 77; occupant.cars[0].seatUser[0] = -2;
    occupant.playerCar = 0; occupant.player.hidden = occupant.player.attached = true;
    occupant.carCam.setBehind(occupant.cars[0]);
    occupant.cars[0].damage(255);
    GameTestAccess::processExplosions(occupant);
    check(occupant.player.dead && occupant.player.health == 0 && !occupant.player.hidden && !occupant.player.attached &&
          occupant.playerCar == -1 && occupant.cars[0].seatUser[0] == -1,
          "a destroyed occupied car kills the player with zero health and clears its driver rather than ejecting a living player");
    for (auto& car : wreck.cars) car.releaseEffects();
    occupant.cars[0].releaseEffects();
}

struct RadioTestAccess {
    static void run() {
        Radio favourites;
        favourites.stations_.resize(7);
        for (int i = 0; i < 7; ++i) {
            favourites.stations_[i].stream = i;
            favourites.appOrder_.push_back(i);
        }
        favourites.stations_[0].listened = 5;
        check(favourites.favoriteStars(0) == 1 && favourites.favoriteStars(1) == 0,
              "zero-time stations are excluded before ranking the first listened station");
        favourites.stations_[1].listened = 1; favourites.stations_[3].listened = 2;
        favourites.stations_[4].listened = 3; favourites.stations_[5].listened = 4;
        favourites.stations_[6].stream = -1; favourites.stations_[6].listened = 100;
        check(favourites.favoriteStars(1) == 1 && favourites.favoriteStars(3) == 2 &&
              favourites.favoriteStars(0) == 5 && favourites.favoriteStars(6) == 0,
              "listening rank awards one through five stars and never ranks the off station");
        favourites.stations_[2].listened = 10;
        check(favourites.favoriteStars(2) == 5, "sixth and higher listening ranks remain capped at five stars");
        favourites.stations_[3].listened = 1;
        check(favourites.favoriteStars(1) == 1 && favourites.favoriteStars(3) == 2,
              "equal listening times keep their original station order");
        favourites.volumeShownAt_ = 10;
        check(std::fabs(favourites.volumeAlpha(10)-0.4f) < 0.001f &&
              std::fabs(favourites.volumeAlpha(10.11)-0.7f) < 0.001f && favourites.volumeAlpha(11) == 1,
              "the volume meter brightens from forty percent in original thirty-Hz steps");
        check(favourites.volumeAlpha(13) == 1 && std::fabs(favourites.volumeAlpha(13.44)-0.7f) < 0.001f &&
              std::fabs(favourites.volumeAlpha(20)-0.4f) < 0.001f,
              "the volume meter holds for one hundred frames and returns to forty percent without disappearing");
        const auto dir = std::filesystem::temp_directory_path() / ("ctw-radio-audio-test-" + std::to_string(SDL_GetTicks64()));
        std::filesystem::create_directories(dir);
        OS_SetDocumentsRoot(dir.string().c_str());
        // Synthetic silent MPEG-1 Layer III frames, not an extracted game recording.
        std::vector<unsigned char> mp3Frame(417, 0);
        mp3Frame[0] = 0xFF; mp3Frame[1] = 0xFB; mp3Frame[2] = 0x90; mp3Frame[3] = 0xC0;
        const auto path = dir / "station.mp3";
        {
            std::ofstream file(path, std::ios::binary);
            for (int i = 0; i < 100; ++i) file.write((const char*)mp3Frame.data(), mp3Frame.size());
        }
        AudioTrackInfo info;
        check(Audio_Probe(path.string(), &info) && info.seconds > 2, "synthetic radio broadcast decodes");
        Game game;
        Radio& radio = game.radio;
        radio.stations_.resize(3);
        radio.stations_[0].available = true; radio.stations_[0].stream = 0;
        radio.stations_[0].path = path.string();
        radio.stations_[1].available = false; radio.stations_[1].stream = 1;
        radio.stations_[2].available = true; radio.stations_[2].stream = -1;
        check(!radio.key(SDL_SCANCODE_R,game) && !radio.appOpen(), "walking player cannot open the radio");
        check(!radio.key(SDL_SCANCODE_RIGHTBRACKET,game), "walking player cannot tune the radio");
        check(!radio.key(SDL_SCANCODE_EQUALS,game) && !radio.key(SDL_SCANCODE_MINUS,game),
              "no shortcut changes the radio outside the Tab app");
        radio.select(2,game); radio.cycle(1,game);
        check(radio.station() == 0, "radio station selection wraps");
        radio.cycle(1,game);
        check(radio.station() == 2, "radio skips unavailable streams and retains the off station");
        radio.volume(-100); check(radio.volume_ == 0, "radio can be muted");
        radio.volume(100); check(radio.volume_ == 10, "radio volume clamps at ten levels");
        game.cars.resize(2); game.cars[0].uid = 1; game.cars[1].uid = 2; game.playerCar = 0;
        radio.select(0,game); game.playerCar = 1; radio.select(2,game); game.playerCar = 0;
        radio.update(game);
        check(radio.station() == 0 && game.cars[1].radioStation == 2, "station selections stay with individual cars");
        check(radio.key(SDL_SCANCODE_TAB,game) && radio.appOpen(), "Tab opens the radio app");
        uint32_t frame = game.frame; game.tick();
        check(game.frame == frame+1, "the paused radio app keeps the simulation ticking underneath");
        double before = Audio_MusicPosition();
        radio.key(SDL_SCANCODE_SPACE,game); radio.key(SDL_SCANCODE_RETURN,game);
        for (int i = 0; i < 50 && Audio_MusicPosition() <= before; ++i) SDL_Delay(20);
        check(Audio_MusicPlaying() && Audio_MusicPosition() > before,
              "Space and Enter cannot pause the broadcast while the radio app is open");
        radio.countListening();
        double listened = radio.stations_[0].listened;
        SDL_Delay(80); radio.countListening();
        check(radio.stations_[0].listened >= listened + 0.06,
              "listening statistics advance while the radio app pauses simulation");
        listened = radio.stations_[0].listened;
        for (int i = 0; i < 100; ++i) radio.update(game);
        check(radio.stations_[0].listened < listened + 0.5,
              "listening time measures playback time rather than counting simulation ticks");
        Audio_SetMusicPaused(true); radio.countListening(); listened = radio.stations_[0].listened;
        SDL_Delay(60); radio.countListening();
        check(radio.stations_[0].listened == listened, "paused audio does not earn listening time");
        Audio_SetMusicPaused(false);
        radio.appPointer(240,125,true,true,game); radio.appPointer(236,125,true,false,game);
        check(radio.station() == 0, "a radio drag below five logical pixels does not tune");
        radio.appPointer(235,125,true,false,game);
        check(radio.station() == 2, "a left swipe tunes forward at the original five-pixel threshold");
        radio.appPointer(200,125,true,false,game); radio.appPointer(200,125,false,false,game);
        check(radio.station() == 2, "holding and releasing a swipe does not tune twice");
        radio.appPointer(240,125,false,true,game);
        check(radio.station() == 2, "clicking the centre station cannot pause or retune the radio");
        radio.appPointer(240,125,true,true,game); radio.appPointer(245,125,true,false,game);
        radio.appPointer(245,125,false,false,game);
        check(radio.station() == 0, "a right swipe tunes backwards past unavailable stations");
        radio.appPointer(-20,125,true,true,game); radio.appPointer(10,125,true,false,game);
        radio.appPointer(10,125,false,false,game);
        check(radio.station() == 0, "a drag starting outside the app cannot tune the radio");
        radio.appPointer(240,260,true,true,game); radio.appPointer(260,260,true,false,game);
        radio.appPointer(260,260,false,false,game);
        check(radio.station() == 0, "a drag below the station region cannot tune the radio");
        radio.appStation(1,game);
        check(radio.station() == 2 && radio.playing_ == 0 && Audio_MusicPlaying(),
              "the previous broadcast keeps playing while its replacement logo scrolls into place");
        radio.update(game); radio.advanceCarousel(game);
        check(radio.playing_ == 0 && radio.appTuning_, "simulation updates cannot switch a pending carousel station early");
        for (int i = 0; i < 40; ++i) radio.advanceCarousel(game);
        check(radio.playing_ == -1 && !radio.appTuning_, "the off station stops the broadcast after its carousel settles");
        radio.appStation(-1,game); radio.advanceCarousel(game); radio.appStation(1,game);
        for (int i = 0; i < 40; ++i) radio.advanceCarousel(game);
        check(radio.station() == 2 && radio.playing_ == -1 && !radio.appTuning_,
              "reversing a swipe before it settles cannot briefly play the skipped station");
        radio.appStation(-1,game);
        check(radio.tune(0,game) && radio.playing_ == 0 && !radio.appTuning_,
              "explicit radio API tuning remains immediate while the app is open");
        radio.appPointer(180,290,false,true,game);
        check(radio.volumeLevel() == 9, "the radio minus sprite lowers volume by one step");
        radio.appPointer(290,290,false,true,game);
        check(radio.volumeLevel() == 10, "the radio plus sprite raises volume by one step");
        radio.appPointer(180,290,true,true,game); radio.appPointer(180,290,false,true,game);
        radio.appPointer(180,290,false,false,game);
        check(radio.volumeLevel() == 9, "a completed click clears prior pointer state instead of repeating on the next frame");
        check(radio.key(SDL_SCANCODE_TAB,game) && !radio.appOpen(), "Tab closes the app and resumes the game");
        radio.key(SDL_SCANCODE_TAB,game); radio.appStation(1,game); radio.key(SDL_SCANCODE_TAB,game);
        check(radio.playing_ == -1 && !radio.appTuning_, "closing the app commits its pending station before resuming gameplay");
        radio.key(SDL_SCANCODE_TAB,game); game.playerCar = -1; radio.update(game);
        check(!radio.appOpen() && radio.playing_ == -1, "leaving a car closes the app and stops music");
        game.playerCar = 0; game.player.dead = true;
        check(!radio.key(SDL_SCANCODE_TAB,game) && !radio.appOpen(), "dead player cannot open the radio");
        game.player.dead = false; VehicleTestAccess::bike(game.cars[0], true);
        check(!radio.key(SDL_SCANCODE_TAB,game), "bike rider cannot open the car radio");
        VehicleTestAccess::bike(game.cars[0], false);
        game.cars[0].infoId = 32;
        check(radio.key(SDL_SCANCODE_TAB,game) && radio.appOpen(), "vehicle model IDs are not mistaken for radio availability");
        radio.dir_ = dir.string(); radio.tables_.streams.resize(33);
        radio.tables_.streams[1] = radio.tables_.streams[3] = "station.mp3";
        game.playerCar = 100; radio.update(game);
        check(!radio.appOpen() && radio.ambience_ >= 0,
              "removed vehicle closes the app and restores ambience without indexing the removed car");
        radio.playPauseStream(0x16, false);
        check(radio.whichAmbience(game) == 0x16 && radio.fadeVol(0x16, false) == 0x7F &&
              radio.fadeVol(1, false) == 0x32 && radio.fadeVol(1, true) == 0x4B && radio.fadeVol(24, false) == 0x28,
              "the pause stream comes before the ambience; GetFadeVol's levels");
        radio.disableAmbientTrack(true);
        check(radio.fadeVol(23, false) == 0 && radio.fadeVol(3, true) == 0 && radio.fadeVol(0x15, false) == 0x7F,
              "DisableAmbientTrack silences the ambience loops but not the cutscene music");
        radio.disableAmbientTrack(false);
        radio.stopPauseStream();
        check(radio.whichAmbience(game) != 0x16, "EndCutsceneMusic gives the stream back to the ambience");
        // WhichAmbienceAmINear's x > 0x604000 test reads the player ped, not the car: the ped in the east, the car west;
        // the rain test (cTimeCycle value 0x800) only picks between 23 and 24, or 1 and 3
        game.playerCar = 0; game.cars[0].pos[0] = 0; game.player.pos[0] = 0x605000;
        const int eastOfPed = radio.whichAmbience(game);
        game.cars[0].pos[0] = 0x605000; game.player.pos[0] = 0;
        const int westOfPed = radio.whichAmbience(game);
        check((eastOfPed == 23 || eastOfPed == 24) && (westOfPed == 1 || westOfPed == 3),
              "the airport or city ambience follows the player ped's x, not the car's");
        game.playerCar = 0; radio.key(SDL_SCANCODE_TAB,game);
        game.cars[0].act(Vehicle::Controls{},false,nullptr); game.cars[0].damage(255); radio.update(game);
        check(!radio.appOpen() && radio.playing_ == -1, "destroyed vehicle closes the radio and stops music");
        radio.shutdown();
        std::filesystem::remove_all(dir);
    }
};

static void playerFrameIntegration() {
    // Exercise the complete frame: a second Integrate after the convenience update
    // doubles distance even though CurrentSpeed and the acceleration tests still pass.
    for (int gait : {1, 2, 3}) {
        Game game;
        game.scriptedInput = true;
        game.scriptedMove[1] = 1;
        game.scriptedState = gait;
        game.clockRunning = false;
        game.peds.densityScale = game.traffic.densityScale = 0;
        game.camera.reset(game.player.pos, 0);
        Player reference = game.player;
        Player::Input input;
        input.moving = true;
        input.sprint = gait == 3;
        input.maxLevel = gait == 1 ? 1 : 3;
        bool matches = true;
        for (int frame = 0; frame < 60; ++frame) {
            reference.update(input, nullptr, nullptr);
            game.tick();
            matches = matches && std::equal(reference.pos, reference.pos + 3, game.player.pos);
        }
        check(matches, "a complete walking/running/sprinting game frame integrates the player exactly once");
    }
}

static void vehicleEntry() {
    // Synthetic geometry exercises the real enter button, walk-to-door, occupant update and seat handoff.
    // No game data is needed; missing sprite frames make each one-shot finish on the next tick.
    GameplayTables& tables = const_cast<GameplayTables&>(TheGameplayTables());
    const GameplayTables saved = tables;
    tables.spawnOffset[0][0] = -4096; tables.spawnOffset[0][1] = 0;
    tables.spawnOffset[1][0] = 4096; tables.spawnOffset[1][1] = 0;
    VehicleInfo info{};
    auto put = [&](int offset, int32_t value) { std::memcpy(info.raw + offset, &value, 4); };
    put(0x10C, 2); // two seats
    info.raw[0x94] = 1; info.raw[0x95] = 2;
    put(0x98, -0x1800); put(0xA0, 0x1800); // door + spawn offset = +/-2.5 units
    put(0xDC, -0x800); put(0xE8, 0x800);
    const int32_t origin[3] = {};
    auto setup = [&](Game& game, int side, bool driver, int16_t heading = 0) {
        game.clockRunning = false; game.scriptedInput = true;
        game.peds.densityScale = game.traffic.densityScale = 0;
        game.cars.emplace_back(); game.cars[0].init(info, 32, origin, heading, 0);
        auto& car = game.cars[0]; car.uid = 17; car.keep = true;
        car.hx = 4096; car.hy = 8192; car.hz = 4096;
        int32_t door[3]; car.doorSpawnPoint(side, door); door[0] += side ? 4*4096 : -4*4096;
        car.localToWorld(door, game.player.pos);
        game.camera.reset(game.player.pos, 0);
        if (driver) {
            Pedestrians::Ped ped; ped.uid = 91; ped.vehicle = car.uid; ped.seat = 0;
            ped.body.hidden = ped.body.attached = true;
            car.seatOffset(0, ped.seatPosition); game.peds.peds.push_back(ped); car.seatUser[0] = 91;
        }
    };
    for (int16_t heading : {0,0x4000,0x7FFF}) for (int side : {0,1}) for (bool occupied : {false,true}) {
        Game game; setup(game, side, occupied, heading);
        game.enterPressed = true; game.tick();
        check(game.task.op == Game::CarTask::GotoDoor && game.task.seat == side && game.task.shuffle == (side == 1),
              "the normal enter button selects the near door, including the passenger side of an occupied car");
        bool opened = false, slid = false, shuffled = false, waitedForDriver = false;
        for (int frame = 0; frame < 150 && game.playerCar < 0; ++frame) {
            game.tick();
            const auto pose = game.player.renderPose(nullptr,0,0,0);
            if (game.task.op == Game::CarTask::OpenDoor) {
                opened = true;
                check(game.player.attached && pose.upper_animation == (side ? 8 : 6) &&
                      bool(pose.flags & CTW_CHARACTER_FLIPPED) == (side != 0),
                      "entry opens the selected door with the original side-specific animation and flip");
            }
            if (game.task.op == Game::CarTask::SlideIn && pose.upper_animation == 0xC) slid = true;
            if (game.task.op == Game::CarTask::SlideIn && pose.upper_animation == 0x92) {
                shuffled = true;
                check(game.task.seat == 0 && !game.task.shuffle && game.cars[0].seatUser[0] == -1,
                      "passenger entry starts the across-seat animation only after the driver seat is released");
            }
            if (occupied && game.task.jacked && game.playerCar < 0) waitedForDriver = true;
            if (occupied && game.cars[0].seatUser[0] == -2)
                check(game.peds.peds[0].vehicle == 0 && !game.peds.peds[0].body.hidden,
                      "entry never overwrites an NPC still attached to the driver's seat");
        }
        check(opened && slid && shuffled == (side == 1) && waitedForDriver == occupied,
              "complete entry runs opening, sliding, optional shuffle and the occupied-driver handoff");
        check(game.playerCar == 0 && game.player.hidden && !game.player.attached && game.task.op == Game::CarTask::None &&
              game.cars[0].seatUser[0] == -2 && game.cars[0].seatUser[1] == -1,
              "walking from either side reaches the driver's seat without getting stuck against the car body");
        if (occupied) check(game.peds.peds[0].vehicle == 0 && !game.peds.peds[0].exiting && !game.peds.peds[0].body.hidden,
                            "a jacked driver finishes exiting through the occupant update");
    }
    // Door obstruction chooses the next valid plan; a vehicle is a real obstruction in IsDoorValid.
    for (int blocked : {0,1}) {
        Game game; setup(game, blocked, false);
        const int32_t at[3] = {blocked ? 0x1800 : -0x1800,0,0};
        game.cars.emplace_back(); game.cars[1].init(info,32,at,0,0);
        game.cars[1].hx = game.cars[1].hy = 0x400; game.cars[1].hz = 0x2000;
        check(!game.doorClear(game.cars[0],blocked) && game.doorClear(game.cars[0],blocked^1),
              "the door world test detects a nearby blocking vehicle on only the obstructed side");
        game.startEnter(0);
        check(game.task.op == Game::CarTask::GotoDoor && game.task.seat == (blocked^1) && game.task.shuffle == (blocked == 0),
              "a blocked near door falls back to the clear door's original plan");
    }
    {
        Game game; setup(game,1,false); game.cars[0].seatUser[1] = 92;
        game.startEnter(0);
        check(game.task.seat == 0 && !game.task.shuffle,
              "an occupied passenger seat cannot be used as an intermediate route to the driver");
    }
    {
        Game game; setup(game,1,false);
        game.startEnter(0); game.player.setHeading(0);
        check(!game.tickTask(true,(int16_t)0x8000) && game.task.op == Game::CarTask::None && !game.player.attached,
              "pushing away cancels the door approach without attaching the player");
    }
    tables = saved;
}


// cSaveGameMgr: a slot is the 0xDB0-byte data as the original lays it out; the newer of slots 0 and 1 loads at the start
static void saveGames() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "ctw_save_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    OS_SetDocumentsRoot(dir.string().c_str());
    {
        Game game;
        SaveGame& save = game.saveGame;
        save.init("no-such-dir");   // (no tables: their words stay 0)
        save.tryAutoLoad(game);
        check(!save.hasSaveGameLoaded() && save.data()[0xF4] == 0x7F && save.currentSafehouse() == 0,
              "without a save the game starts new, with the cleared data");
        game.money = 1234;
        game.player.armour = 50;
        game.playerWeapons.give(5, 40, false);
        game.world.timeCycle().setTime(20u << 12);
        game.world.timeCycle().day = 6;
        game.hotwireLearnt[1] = 0x40;   // type 38 hotwired
        game.hotwireAttempts[2] = 3;
        save.setMissionPassed(SaveGame::kKenA01, SaveGame::kPassed);
        save.setSafehouseOwned(0, true);
        save.setHelpDisplayed(0x35, true);
        check(save.saveCurrent(game, 0, false, false) && save.slot() == 0, "saving writes slot 0");
        std::ifstream in(dir / "savegame0", std::ios::binary);
        std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        auto u16 = [&](int at) { return (unsigned)(file[at] | file[at + 1] << 8); };
        auto i32 = [&](int at) { int32_t v; std::memcpy(&v, &file[at], 4); return v; };
        check(file.size() == 0xDB0 && u16(0) == 0x1D && u16(2) == 0xDB0 && u16(4) == 0x52E && u16(6) == 0x5CE &&
              !std::memcmp(&file[8], " 3.0 (11:11:11 02/10/15)", 25), "the slot's header");
        check(i32(0x4C) == 1234 && file[0xF5] == 50 && file[0xF4] == 0x7F && i32(0x44) == (2 << 12) && i32(0x48) == 0,
              "the code section: money, armour, full health and the clock six hours on into the next day");
        const bool pistol = game.playerWeapons.inSlot(1) || game.playerWeapons.inSlot(2) || game.playerWeapons.inSlot(3);
        bool saved = false;
        for (int i = 0; i < 11; ++i) saved |= file[0xF6 + i] == 5 && (int16_t)u16(0x62 + 2 * i) == 40;
        check(!pistol || saved, "the weapons go into the slots' types and ammo");
        check((file[SaveGame::kScript + 0x2C + (0x35 >> 3)] >> (0x35 & 7) & 1) &&
              (file[SaveGame::kScript + 0x34] & 1) && (i32(SaveGame::kScript + 8) >> 10 & 3) == 3,
              "the script section: the help shown, the safehouse owned and KEN_A01 passed");
        check(game.stats.timesSaved() == 1, "saving counts in the stats");
        check(file[0x103] == 3 && file[0x154 + 4] == 0x40, "cHotWire::Save: the hotwires per class and the types");
    }
    {
        Game game;
        game.saveGame.init("no-such-dir");
        game.saveGame.tryAutoLoad(game);
        check(game.saveGame.hasSaveGameLoaded() && game.saveGame.isMissionPassed(SaveGame::kKenA01) &&
              game.money == 1234 && game.player.armour == 50 && game.player.health == 0x7F &&
              game.world.timeCycle().time() == (2u << 12) && game.world.timeCycle().day == 0 &&
              game.helpDisplayed(0x35) && game.saveGame.safehouseOwned(0) && game.stats.timesSaved() == 1,
              "the start loads the save back");
        check(game.hotwireLearnt[1] == 0x40 && game.hotwireAttempts[2] == 3 && !game.playerWeapons.noSwitchPrimary,
              "cHotWire::Load and the weapon switching setting");
    }
    {   // a second, later save in slot 1 is the one loaded
        std::vector<uint8_t> b;
        {
            std::ifstream in(dir / "savegame0", std::ios::binary);
            b.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }
        const int32_t money = 777, later = 3000;
        std::memcpy(&b[0x4C], &money, 4);
        std::memcpy(&b[0x28], &later, 4);   // a later year
        std::ofstream(dir / "savegame1", std::ios::binary).write((const char*)b.data(), (std::streamsize)b.size());
        Game game;
        game.saveGame.init("no-such-dir");
        game.saveGame.tryAutoLoad(game);
        check(game.saveGame.slot() == 1 && game.money == 777, "the newer of the two slots loads");
    }
    fs::remove_all(dir, ec);
    OS_SetDocumentsRoot("saves");
}

static void straightLineDriving() {
    const int32_t at[3] = {};
    Vehicle v; v.init(VehicleInfo{},0,at,0,0); v.uid = 1;
    const auto target = [](float x, float y) {
        return std::array<int32_t, 3>{(int32_t)(x * 4096), (int32_t)(y * 4096), 0};
    };
    Game game;
    const auto pointTarget = [&](float x, float y) {
        AITarget t;
        t.set(target(x, y).data());
        return t;
    };
    // frame 3: (3 + uid) & 7 is 4, so only the radius counts
    game.frame = 3;
    AITarget near = pointTarget(0, 2.9f), far = pointTarget(0, 3.1f);
    check(near.willComplete(game, v) && !far.willComplete(game, v), "a slow car completes within 3 units");
    AITarget ringed = pointTarget(0, 5.f);
    ringed.setRadius(0x2800);
    check(ringed.willComplete(game, v), "SetRadius adds to the 3 units");
    v.vel[1] = 40 << 12;   // half the speed is 20 units a second: 1 unit, and 0x88 x 20 / 4096 = 0.664 of one
    AITarget nearFast = pointTarget(0, 1.6f), farFast = pointTarget(0, 1.7f);
    check(nearFast.willComplete(game, v) && !farFast.willComplete(game, v), "from 15 units a second the radius tightens");
    // passing the target within 20 units between samples, every 8th frame ((6 + uid) & 7 == 7)
    AITarget passed = pointTarget(0, 0);
    v.vel[1] = 0;
    v.pos[0] = -50 << 12; v.pos[1] = 10 << 12;
    game.frame = 6;
    check(!passed.willComplete(game, v), "the first sample only records where it was");
    v.pos[0] = 50 << 12; v.pos[1] = 11 << 12;
    game.frame = 14;
    check(passed.willComplete(game, v), "the next one finds it has gone past within 20 units");
    AITarget missed = pointTarget(0, 0);
    v.pos[0] = -50 << 12; v.pos[1] = 30 << 12;
    game.frame = 6;
    missed.willComplete(game, v);
    v.pos[0] = 50 << 12; v.pos[1] = 31 << 12;
    game.frame = 14;
    check(!missed.willComplete(game, v), "more than 20 units off it does not count");
    AITarget orbit = pointTarget(0, 0);
    orbit.setRadius(10 << 12);   // the radius x ORBIT_SCALE: 30 units
    v.pos[0] = -50 << 12; v.pos[1] = 25 << 12;
    game.frame = 6;
    orbit.willComplete(game, v);
    v.pos[0] = 50 << 12; v.pos[1] = 26 << 12;
    game.frame = 14;
    check(orbit.willComplete(game, v), "a radius widens what counts as having passed it");
    AITarget unsampled = pointTarget(0, 0);
    v.pos[0] = -50 << 12; v.pos[1] = 10 << 12;
    game.frame = 6;
    unsampled.willComplete(game, v, true);
    v.pos[0] = 50 << 12; v.pos[1] = 11 << 12;
    game.frame = 14;
    check(!unsampled.willComplete(game, v, true), "flag bit 12 never samples the path");

    // the way round an obstacle 30 units dead ahead, on the way to a target 100 away: past it by the tangent
    v.pos[0] = v.pos[1] = 0;
    TrafficAvoidance::Intercept hit;
    hit.sourceRadius = hit.obstacleRadius = 2 << 12;
    hit.obstacle[1] = 30 << 12;
    const auto goal = target(0, 100);
    int32_t aim[3];
    bool side = false;
    DynamicAvoidance(v, hit, goal.data()).calculate(aim, side);
    check(side && std::abs(aim[0] + (4 << 12)) < 0x200 && aim[1] == 30 << 12,
          "cDynamicAvoidance aims four units beside an obstacle of radii 2 + 2 at 30");
    hit.obstacle[0] = -1 << 12;   // (to the left of the line: it passes on the right)
    DynamicAvoidance(v, hit, goal.data()).calculate(aim, side);
    check(!side && aim[0] > 0, "an obstacle on the other side of the line, it goes round the other way");
    hit.obstacle[0] = 0;
    hit.obstacle[1] = 150 << 12;
    DynamicAvoidance(v, hit, goal.data()).calculate(aim, side);
    check(aim[0] == 0 && aim[1] == goal[1], "an obstacle beyond the target changes nothing");
    hit.obstacle[1] = 3 << 12;   // (overlapping already: backed off, and turned as hard as it can)
    DynamicAvoidance(v, hit, goal.data()).calculate(aim, side);
    check(aim[0] != 0 && aim[1] != goal[1], "overlapping, it still steers away");

    // the contact behind the centre tells the task
    Vehicle c; c.init(VehicleInfo{},0,at,0,0);
    check(!c.hitBehind, "no hit yet");

    // the task: at its target it brakes without reversing and is done
    game.frame = 0;
    Vehicle car; car.init(VehicleInfo{},0,at,0,0); car.uid = 1;
    VehicleGoTo driver;
    const auto close = target(0, 1);
    driver.setGoTo(close.data(), 0);
    Vehicle::Controls y;
    check(driver.process(game, car, 10, y) && y.throttle == -0x1000 && y.noReverse && !y.handbrake && !driver.active(),
          "the goto ends at its target, on the brakes and without the handbrake");
    const auto away = target(0, 100);
    driver.setGoTo(away.data(), 0);
    check(!driver.process(game, car, 10, y) && driver.active(), "further off it keeps going");
    car.damage(0xFF);
    car.damage(0xFF);
    check(!car.dead() || driver.process(game, car, 10, y), "a dead car ends the task");

    // bit 30 (Vehicle::SetGoTo's follow): on the brakes at the target, and still going
    Vehicle holding; holding.init(VehicleInfo{},0,at,0,0); holding.uid = 1;
    VehicleGoTo keeping;
    keeping.setGoTo(close.data(), 0, true);
    check(!keeping.process(game, holding, 10, y) && y.throttle == -0x1000 && keeping.active(), "a follow never finishes");
    // the car the task aims at moves: where they will meet (at 30 units a second it covers 30 units in a second)
    game.cars.clear();
    const int32_t atTarget[3] = {0, 30 << 12, 0};
    Vehicle moving; moving.init(VehicleInfo{},0,atTarget,0,0); moving.uid = 2;
    moving.vel[0] = 10 << 12;
    game.cars.push_back(moving);
    Vehicle mover; mover.init(VehicleInfo{},0,at,0,0); mover.uid = 3;
    mover.vel[1] = 30 << 12;
    AITarget onCar;
    onCar.setEntity(2);
    check(onCar.valid(game), "the entity is there");
    int32_t met[3];
    onCar.worldPos(game, nullptr, -1, met);
    check(met[0] == 0 && met[1] == 30 << 12, "without a mover, as it is");
    onCar.worldPos(game, &mover, 3, met);
    check(met[1] == 30 << 12 && met[0] > 5 << 12, "with one, ahead by the time they meet");
    AITarget gone;
    gone.setEntity(99);
    check(!gone.valid(game), "an entity no longer there is not a target");

    // cVehicle::Damage, type 8: only the player's car hurts a car with SetPlayerDamageStatus(1), at its scale
    Vehicle a, b;
    a.init(VehicleInfo{},0,at,0,0); b.init(VehicleInfo{},0,at,0,0);
    a.uid = 4; b.uid = 5;
    check(a.avoidanceFat == 1 && a.collisionDamageScale == 0x1000, "the constructor's fat and damage scale");
}

// the way points are the shape of dword_482134, in a line 500 units apart
static void farDistance() {
    int32_t w[7][3] = {};
    for (int i = 0; i < 7; ++i) w[i][0] = (i * 500) << 12;
    int last = 0;
    const int32_t at[3] = {100 << 12, 0, 0};
    check(GetClosestWayPoint(w, at, last, nullptr) == 0 && last == 6, "the nearest, and the last index");
    int32_t near[3] = {600 << 12, 0, 0};
    const int32_t from[3] = {0, 0, 0};
    check(!HandleFarDistance(w, near, from) && near[0] == 600 << 12, "under 750 units the target stands");
    int32_t far[3] = {1500 << 12, 0, 0};
    check(HandleFarDistance(w, far, from) && far[0] == 1000 << 12, "beyond them the way round: from 500 one point on");
    int32_t back[3] = {3000 << 12, 0, 0};
    check(HandleFarDistance(w, back, from) && back[0] == 0, "half way round or more goes the other way");
}

// RoadNetwork's friend: a small network of two-way roads, built here
struct TrafficTestAccess {
    static void setFlags(RoadNetwork& rn, int node, uint16_t bits) { rn.nodes_[(size_t)node].flags |= bits; }
    static void build(RoadNetwork& rn, const std::vector<std::array<int16_t, 2>>& at,
                      const std::vector<std::vector<uint16_t>>& links) {
        rn.nodes_.clear();
        rn.links_.clear();
        for (size_t i = 0; i < at.size(); ++i) {
            RoadNetwork::Node n{};
            n.first = (uint16_t)rn.links_.size();
            n.flags = (uint16_t)(links[i].size() << 2);
            n.x = at[i][0];
            n.y = at[i][1];
            rn.nodes_.push_back(n);
            rn.links_.insert(rn.links_.end(), links[i].begin(), links[i].end());
        }
    }
};

// a plus of two-way roads: 0 - 1 - 2, with 3 off 1; 100 units a side
static void networkGoTo() {
    const auto roads = [](RoadNetwork& rn) {
        TrafficTestAccess::build(rn, {{0, 0}, {800, 0}, {1600, 0}, {800, 800}}, {{1}, {0, 2, 3}, {1}, {1}});
    };
    RoadNetwork rn;
    roads(rn);
    int attempts = 0, next = -1;
    check(Gps::NetworkAStarHelper(rn, 0, 2, false, attempts, 0, next) && next == 1 && attempts == 3, "the node after the start");
    check(!Gps::NetworkAStarHelper(rn, 2, 2, false, attempts, 0, next) && next == -1, "no node after a start at the goal");
    rn.incOffRef(1);
    check(!Gps::NetworkAStarHelper(rn, 0, 2, false, attempts, 0, next), "a node switched off bars the way");
    check(Gps::NetworkAStarHelper(rn, 0, 2, true, attempts, 0, next) && next == 1, "except to a cop or a script's car");
    rn.decOffRef(1);
    check(!(rn.node(1).flags & 3), "the count comes back");
    TrafficTestAccess::setFlags(rn, 1, 0x800);
    check(!Gps::NetworkAStarHelper(rn, 0, 2, true, attempts, 0, next), "a restricted road bars the world's path control");
    check(Gps::NetworkAStarHelper(rn, 0, 2, true, attempts, 0x20000, next) && next == 1, "not the GPS's (flag 0x20000)");

    // on the link 0 -> 1, the target out at 2: straight is too far, so the network; it rejoins where it stands
    Game game;
    roads(game.roads);
    const int32_t at[3] = {50 << 12, 0, 0};
    game.cars.resize(1);
    Vehicle& car = game.cars[0];
    car.init(VehicleInfo{}, 0, at, (int16_t)-0x4000, 0);
    car.uid = 1;
    const int32_t target[3] = {200 << 12, 0, 0};
    VehicleGoTo driver;
    driver.setGoTo(target, 0x21, true, true, 0x28000, 0x1000);
    Vehicle::Controls yoke;
    const auto network = [&] { return dynamic_cast<const OnNetworkTask*>(driver.task()->subTask()); };
    check(!driver.process(game, car, 0x78, yoke) && network() && network()->state() == 0, "too far for a straight line");
    for (int i = 0; i < 4 && network() && network()->state() == 0; ++i) { ++game.frame; driver.process(game, car, 0x78, yoke); }
    check(network() && network()->state() == 1, "rejoined, it follows the spline");
    check(network() && network()->spline().target(2).valid(), "with a target on the road");
    car.pos[0] = 180 << 12;
    for (int i = 0; i < 2; ++i) { ++game.frame; driver.process(game, car, 0x78, yoke); }
    check(dynamic_cast<const OnNetworkTask*>(driver.task()->subTask()) == nullptr, "within 40 units x 1 the straight line takes over");
}

static void radarBlips() {   // iPosition::DrawBlip
    Game g;
    auto frame = [&] { ++g.frame; g.gameplayHud.process(g); };
    int32_t at[3];
    g.focus(at);
    const int32_t nearby[3] = {at[0] + 10 * 4096, at[1], at[2]}, far[3] = {at[0] + 4000 * 4096, at[1], at[2]};
    g.addBlip(nearby, 0xFFFFFFFFu, 1, 1);
    g.blips.back().longRange = false;
    auto blip = [&]() -> RadarBlip& { return g.blips.back(); };
    check(blip().topScreen && blip().sprite == 106 && blip().appear == -0x2000,
          "a 3D marker's blip is for the top screen too and starts its pop-in");
    frame();
    check(blip().radarShown && !blip().topShown && blip().spriteScale == 0x2000 && blip().appear == 0x2000,
          "on the radar the sprite pops in at twice its size; without the setting nothing goes to the main view");
    for (int i = 0; i < 6; ++i) frame();
    check(blip().appear == 0x1000 && blip().spriteScale == 0x1000, "the pop-in settles at the blip's scale, 0x333 a frame");
    std::copy(far, far + 3, blip().pos);
    frame();
    check(!blip().radarShown && !blip().spritesMade && blip().cooldown == 0x1E,
          "a short-range blip that leaves the radar is hidden and not tried again for thirty frames");
    std::copy(nearby, nearby + 3, blip().pos);
    for (int i = 0; i < 30; ++i) frame();
    check(!blip().radarShown && blip().cooldown == 0, "the thirty frames pass whatever the blip does");
    frame();
    check(blip().radarShown && blip().spritesMade, "then it is drawn again");
    g.saveGame.codeSection()[0xE] |= 0x40;   // the settings' top-screen blips
    frame();
    check(!blip().radarShown && blip().cooldown == 0x1E, "with the setting the normal radar draws no short-range blip");
    blip().longRange = true;
    blip().cooldown = 0;
    std::copy(far, far + 3, blip().pos);
    frame();
    const bool seen = g.view.canSee(blip().pos, 0x800);
    check(!blip().radarShown && blip().topShown == !seen, "a long-range blip the camera cannot see goes to the main view");
    if (blip().topShown)
        check(blip().topAt[0] >= 0 && blip().topAt[0] <= 0x400000 && blip().topAt[1] >= 0 && blip().topAt[1] <= 0x300000,
              "clamped inside the 1024 x 768 screen");
    g.cutscene = true;
    frame();
    check(!blip().topShown, "not in a cutscene");
}

static void gpsRoutes() {
    Game game;
    // along x every 20 units (0 .. 4), and a longer way round from 1 to 3 through 5 at (40, 40); 1/8 units
    TrafficTestAccess::build(game.roads, {{0, 0}, {160, 0}, {320, 0}, {480, 0}, {640, 0}, {320, 320}},
                             {{1}, {0, 2, 5}, {1, 3}, {2, 4, 5}, {3}, {1, 3}});
    const int32_t start[3] = {5 << 12, 1 << 12, 0}, dest[3] = {75 << 12, 1 << 12, 0};
    Gps::RouteResult r;
    check(Gps::CalculateRoute(game, start, dest, r) && !r.direct && r.nodes == std::vector<uint32_t>{1, 2, 3},
          "the GPS takes the short way, from the start link's far end to the destination link's near end");
    int32_t s[3], d[3];
    r.start.worldPos(game.roads, s);
    r.dest.worldPos(game.roads, d);
    check(r.start.a == 0 && r.start.b == 1 && s[1] == 0 && std::abs(s[0] - (5 << 12)) < 8 && r.dest.a == 3 &&
          r.dest.b == 4 && std::abs(d[0] - (75 << 12)) < 8, "the route's ends are the points on its first and last links");
    const int32_t near[3] = {12 << 12, -1 << 12, 0};
    check(Gps::CalculateRoute(game, start, near, r) && r.direct && r.nodes.empty(),
          "on the same link as the start, the route is drawn straight");
    int32_t tilted[2] = {3 << 12, 4 << 12};
    Gps::Normalise2(tilted);
    check(std::abs(tilted[0] - 0x99A) <= 1 && std::abs(tilted[1] - 0xCCD) <= 1, "Normalise(tv2d) gives a Q12 unit");

    // the GPS markers on the road (cGPS::DrawWorldMarkersBetweenPoints): a script's route from the player at (5, 1)
    // to (75, 6), whose road point is (75, 0); off unless the save's settings have bit 24
    Gps::GenerateWorldPolyVerts();
    const auto& poly = Gps::WorldPolyVerts();
    check(poly[0][1].x == 0 && poly[0][1].y == 12 && poly[1][0].x == -5 && poly[1][0].rgba[3] == 0xFF &&
          poly[1][1].rgba[3] == 0 && poly[1][1].x == -6 && poly[1][1].y == -1 && poly[2][1].x == 5 &&
          poly[2][1].y == -1 && poly[4][2].x == 4, "the marker's five strips: the arrowhead and its fading edges");
    const int32_t far[3] = {75 << 12, 6 << 12, 0};
    const auto plotted = [&](bool on) {
        game.gps.reset();
        game.saveGame.codeSection()[0xF] = on ? 1 : 0;   // the settings' bit 24
        std::copy(start, start + 3, game.player.pos);
        game.gps.plot(game, far, false);
        game.gps.process(game);
        return game.gps.worldMarkers();
    };
    check(plotted(false).empty(), "without the setting no marker is drawn");
    const std::vector<GpsRoute::WorldMarker> laid = plotted(true);
    const auto at = [&](float x, float y, float z) {
        for (const auto& m : laid)
            if (m.matrix[12] == x && m.matrix[13] == y && m.matrix[14] == z) return &m;
        return (const GpsRoute::WorldMarker*)nullptr;
    };
    const GpsRoute::WorldMarker* road = at(20.f, 0.f, 0.5f + 0.3f);
    const GpsRoute::WorldMarker* next = at(40.f, 0.f, 0.5f + 0.3f);
    check(road && next && road->matrix[4] > 0.249f && std::abs(road->matrix[5]) < 0.001f && road->matrix[10] == 0.25f,
          "an arrow at each node ahead, half a unit up, pointing along the road (+x) at a quarter scale");
    const GpsRoute::WorldMarker* last = nullptr;   // (the destination's point on its link is within 8 / 4096 of 75)
    for (const auto& m : laid)
        if (std::abs(m.matrix[12] - 75.f) < 0.01f && m.matrix[13] == 0.f && m.matrix[14] == 0.3f) last = &m;
    check(last && last->matrix[0] == 0.25f && last->matrix[5] == 0.25f && last->matrix[4] == 0.f,
          "the last arrow at the route's end, turned to the destination 6 units off the road (+y)");
    check(!at(5.f, 0.f, 0.8f), "none behind the player");
    check(poly[0][0].rgba[0] == 0xCD && poly[0][0].rgba[1] == 0xCB && poly[0][0].rgba[2] == 0x12 &&
          poly[0][0].rgba[3] == 0xD8 && poly[3][1].rgba[0] == 0xCD, "a script's route (palette 7) lays yellow arrows");
    game.saveGame.codeSection()[0xF] = 0;
    game.gps.reset();
}

// cSinkingCarApp::Init's HUDImpl::DisplayHelp(0x19C ..., h 1, v 3) with the app of type 0x55 running: the help queued
// and the global alignment (1, table[2] = 4) pending; under an app below 0x3C only the help changes
static void sinkingCarHelp() {
    HudText::Hud hud;
    hud.displayHelpAligned(u"help", 999999999u, true, true, nullptr, 1, 3, 0x55);
    const std::u16string* help = hud.currentHelp();
    check(help && *help == u"help", "the sinking car's help is the one showing");
    check(hud.layout().pendingH() == 1 && hud.layout().pendingV() == 4,
          "the sinking car's help switches the global alignment to 1, 4 under the 0x55 app");
    HudText::Hud other;
    other.displayHelpAligned(u"help", 5, true, true, nullptr, 1, 3, 0x20);
    check(other.currentHelp() && *other.currentHelp() == u"help" && other.layout().pendingH() == 0 &&
          other.layout().pendingV() == 0, "under an app below 0x3C the alignment does not change");
    // HUDText::DisplayHelp keeps h and v 1..3 only: 3 is the last (v 3 reads the table's 4), 4 is out (both 0)
    HudText::Hud edge;
    edge.displayHelpAligned(u"help", 5, true, true, nullptr, 3, 2, 0x41);
    check(edge.layout().pendingH() == 3 && edge.layout().pendingV() == 1, "h 3 is kept, v 2 is the table's 1");
    HudText::Hud out;
    out.displayHelpAligned(u"help", 5, true, true, nullptr, 4, 4, 0x41);
    check(out.currentHelp() && *out.currentHelp() == u"help" && out.layout().pendingH() == 0 &&
          out.layout().pendingV() == 0, "h 4 and v 4 are out of range: the alignment switches to 0, 0");
}

// cHotWiringApp's intro: cPdaApp::SetTransitionOffset(0x21E, 0), then ProcessMinigameIntro a frame at a time. The
// offset (the timer bar's offset) eases from the start to the target and stops there, the state going to 2.
static void hotwireIntro() {
    HotWiring::Transition t;
    t.set(0x21E, 0, 0, 0);
    check(t.cur[0] == 0x21E && t.cur[1] == 0 && !t.step() && t.cur[0] == 0x21E && t.t == 0xCC,
          "the intro's first frame stays at the start and advances the ease by 0xCC");
    int frames = 1, last = t.cur[0];
    bool monotone = true;
    while (!t.step() && frames < 60) {
        ++frames;
        if (t.cur[0] > last || t.cur[0] < 0) monotone = false;
        last = t.cur[0];
    }
    check(t.cur[0] == 0 && t.cur[1] == 0 && frames < 60, "the intro ends on the target offset");
    check(monotone, "the intro slides straight to the target without going past it");
    check(t.step() && t.cur[0] == 0, "once there the intro is done and the offset stays put");
    HotWiring::Transition still;
    still.set(0, 0, 0, 0);
    check(still.step(), "an intro with nothing to slide is done at once");
    // mid-intro, the dashboard is drawn where it rests plus the container's offset (the whole app slides in)
    HotWiring app;
    app.intro().set(0x21E, 0, 0, 0);
    for (int i = 0; i < 3; ++i) app.intro().step();
    const int16_t mid = app.transition().cur[0];
    const auto dash = app.drawnPosition(0x400 - 0x19F, 0x300 - 0x172);
    check(mid != 0x21E && mid != 0 && dash.first == (0x400 - 0x19F) + mid && dash.second == 0x300 - 0x172,
          "mid-intro the dashboard is drawn at its rest position plus the container's offset");
}

struct HotWiringTestAccess {   // hard mode (Init_HardMode / Process_HardMode) on synthetic touches
    static void run() {
        HotWiring app;
        std::vector<int> sfx;
        int result = -1;
        app.playSfx = [&](int sample, int) { sfx.push_back(sample); };
        app.done_ = [&](bool success, bool quit) { result = success && !quit ? 1 : 0; };
        app.mode_ = 3;
        check(app.startHard({}), "hard mode starts");
        app.active_ = true;
        app.pdaState_ = 2;
        bool codeOk = true;
        for (int i = 0; i < 4; ++i) codeOk = codeOk && app.code_[i] < 10 && app.entered_[i] < 10 && app.delay_[i] >= 1 &&
                                             app.delay_[i] <= 3 && !app.locked_[i];
        check(codeOk && app.cable_[1].alpha == 1.f && app.exitX_ == 0x29E && app.exitY_ == 392 && app.timerLimit_ == 450,
              "four code digits, the panel spinning, the cable in its slot, the exit button and a 450-frame timer");
        auto frame = [&](bool down, float x, float y) {
            app.touchDown_ = down; app.touchX_ = x; app.touchY_ = y; app.processHard();
        };
        // the cable: grab the nub, drag it along the slot to its end
        const float gx = app.nubPos_.x + 30, gy = app.nubPos_.y + 30;
        frame(true, gx, gy);
        check(app.sliderState_ == 1 && app.nubGrabbed_ && !app.nubGlow_.flag, "a touch on the nub grabs the cable");
        frame(true, gx + 35, gy - 50);
        check(app.hardState_ == 1 && std::fabs(app.lamda_ - app.sliderLength_) < 3.f && app.plug_.shown &&
              !app.cable_[0].shown && !sfx.empty() && sfx.back() == 0x2B9,
              "dragged to the slot's end the cable plugs in (sfx 0x2B9) and the scanner starts");
        frame(false, 0, 0);
        int n = 0;
        while (app.hardState_ == 1 && n < 100) { frame(false, 0, 0); ++n; }
        check(app.hardState_ == 2 && app.scanPos_ == 4 && app.current_ == 0 && app.buttons_[0].ring.shown &&
              !app.buttons_[1].ring.shown, "the scanner reveals the four digits; then the first digit's ring alone shows");
        // a press on the first digit while it shows another number: the sound, nothing reset
        while (app.entered_[0] == app.code_[0] || app.buttons_[0].state != 1) frame(false, 0, 0);   // (its region ready)
        const auto& first = app.buttons_[0];
        const float bx = first.x + 50.f, by = first.y + 50.f;
        sfx.clear();
        frame(true, bx, by);
        check(app.hardState_ == 2 && !app.locked_[0] && sfx.size() == 1 && sfx[0] == 0x239,
              "a wrong first digit only plays its sound");
        frame(false, 0, 0);
        // each digit: wait for its code number (it holds 10 frames there), press, lift
        for (int d = 0; d < 4; ++d) {
            const auto& b = app.buttons_[d];
            n = 0;
            while ((app.entered_[d] != app.code_[d] || app.buttons_[d].state != 1) && n < 400) { frame(false, 0, 0); ++n; }
            frame(true, b.x + 50.f, b.y + 50.f);
            check(app.locked_[d] && app.hardState_ == 3 && app.lights_[d].shown && app.buttons_[d].digit.alpha == 1.f,
                  "a press while the digit shows its code locks it and lights its lamp");
            frame(false, 0, 0);
            if (d < 3) check(app.current_ == d + 1 && app.hardState_ == 2 && app.buttons_[d + 1].ring.shown,
                             "lifted, the next digit is up");
        }
        check(app.hardState_ == 5 && app.epilogue_ && !sfx.empty() && sfx.back() == 0x191, "the fourth digit turns the starter");
        frame(false, 0, 0);
        check(result == 1, "and the app finishes hotwired");
    }

    // medium mode (Init_MediumMode / Process_MediumMode) through Process on synthetic touches
    static void runMedium() {
        HotWiring app;
        std::vector<int> sfx;
        int result = -1;
        bool engine = false;
        app.playSfx = [&](int sample, int) { sfx.push_back(sample); };
        app.engineStarted = [&] { engine = true; };
        app.done_ = [&](bool success, bool quit) { result = success && !quit ? 1 : 0; };
        app.mode_ = 2;
        app.ortho_ = 1;
        check(app.startMedium({}), "medium mode starts");
        app.active_ = true;
        app.pdaState_ = 2;
        check(app.mediumState_ == 0 && app.exitX_ == 0x193 && app.exitY_ == 0x2D6 && app.timerLimit_ == 450 &&
                  app.timerLayer_ == 2 && app.wotsits_[4].sprite.index == 0x13 && app.wotsits_[3].y == 0x27E << 12 &&
                  !app.wires_[0][2].shown && app.transition_.cur[0] == -0x200,
              "the panel, its four screws, the wires, the exit button and a 450-frame timer; the app comes from the left");
        // the slide in (cPdaApp state 1) ends before the player can touch the app: the twist's stroke region is at the
        // arrow's drawn place, which carries the container's offset
        for (int i = 0; i < 100 && !app.intro().step(); ++i) {}
        check(app.transition_.cur[0] == 0 && app.transition_.cur[1] == 0, "the app has slid into place");
        auto frame = [&](bool down, float x, float y) {
            app.touchDown_ = down; app.touchX_ = x; app.touchY_ = y; app.process(0, 12.f);
        };
        auto count = [&](int sample) { return (int)std::count(sfx.begin(), sfx.end(), sample); };
        // a turn about (cx, cy), 50 out, by `step` radians a frame until `until` holds
        auto turn = [&](float cx, float cy, float step, auto until) {
            float a = 0;
            frame(true, cx + 50.f, cy);
            for (int n = 0; !until() && n < 400; ++n) {
                a += step;
                frame(true, cx + 50.f * std::cos(a), cy + 50.f * std::sin(a));
            }
        };
        int n = 0;
        while (app.mediumState_ == 0 && n < 30) { frame(false, 0, 0); ++n; }
        check(app.mediumState_ == 2 && n >= 15 && n <= 16 && app.screwArrow_.shown && app.screwArrow_.x == 0x59,
              "the zoom's 15 frames, then the first screw with its arrow");
        for (int i = 0; i < 4; ++i) {
            n = 0;
            while (app.mediumState_ == 1 && n < 30) { frame(false, 0, 0); ++n; }
            check(app.mediumState_ == 2 && app.screw_ == i, "each screw in turn");
            const float cx = (float)(app.wotsits_[i].x >> 12), cy = (float)(app.wotsits_[i].y >> 12);
            sfx.clear();
            n = 0;
            turn(cx, cy, 0.2f, [&] { return n++ > 8; });   // clockwise: the one-way prompt does not take it
            check(app.screwTurn_.value == 0.f && app.wotsits_[i].state == 0, "turned the wrong way, the screw stays");
            frame(false, 0, 0);
            turn(cx, cy, -0.2f, [&] { return app.mediumState_ != 2; });
            check(app.wotsits_[i].state == 2 && app.screw_ == i + 1 && count(0x153) == 5 && count(0x282) == 1 &&
                      !app.screwArrow_.shown,
                  "three turns anticlockwise (a ratchet click each 4 radians): the screw drops out with its sound");
            frame(false, 0, 0);
        }
        check(app.mediumState_ == 3 && app.wotsits_[4].state == 1, "after the fourth screw the panel is let go");
        n = 0;
        while (app.mediumState_ != 5 && n < 200) { frame(false, 0, 0); ++n; }
        bool gone = true;
        for (const auto& w : app.wotsits_) gone = gone && w.state == 3;
        check(app.mediumState_ == 5 && gone && count(0x282) == 2 && app.wires_[0][2].shown,
              "the screws and the panel fall off the screen; the first wire comes up");
        // the first wire: its nub at (114, 565), dragged to x 159
        frame(true, 124.f, 575.f);
        check(app.nubGrabbed_ && app.wireGlow_[0].shown, "a touch on the wire's end takes it; its place glows");
        frame(true, 124.f + 45.f, 575.f);
        check(app.mediumState_ == 6 && app.wires_[0][0].x == 0x9F && !app.wires_[0][2].shown && !app.wireGlow_[0].shown &&
                  app.wires_[1][2].shown && !engine,
              "dragged to its place the first wire stays; the second comes up");
        frame(false, 0, 0);
        sfx.clear();
        frame(true, 105.f, 575.f);
        frame(true, 105.f + 64.f, 575.f);
        check(app.mediumState_ == 7 && engine && sfx.size() == 2 && sfx[0] == 0x30E && sfx[1] == 0x191 &&
                  app.sparks_[0].shown,
              "the second wire in place: sparks, the starter and the engine on");
        n = 0;
        while (app.mediumState_ == 7 && n < 30) { frame(false, 0, 0); ++n; }
        check(app.mediumState_ == 8 && app.twistArrow_.shown && app.prompt_.mode == 0, "then the twist");
        sfx.clear();
        turn(167.f, 565.f, 0.2f, [&] { return app.twists_ == 1; });
        check(app.twisted_[0].shown && !app.twisted_[1].shown && !app.wires_[0][1].shown && app.mediumState_ == 8 &&
                  count(0x345) >= 1,
              "a full turn clockwise twists the wires once");
        turn(167.f, 565.f, 0.2f, [&] { return app.mediumState_ != 8; });
        check(app.mediumState_ == 10 && app.epilogue_ && app.twisted_[3].shown && !app.twisted_[2].shown &&
                  !app.twistArrow_.shown && !app.sparkOn_ && !app.sparks_[0].shown && !app.sparks_[1].shown &&
                  !app.sparks_[2].shown,
              "after the fourth the wires are joined and the sparks are over");
        frame(false, 0, 0);
        check(result == 1, "and the app finishes hotwired");
    }
};

struct InteriorTestAccess {
    static void run() {
        Game g;
        std::vector<uint8_t> table(80);
        std::memcpy(table.data(), "CTWINT01", 8);
        int32_t pairs[9][2] = {{0,0}, {0,0x14000}, {0x50000,0}, {0xA000,0}, {0x100000,0},
                               {0,0x5B33}, {0,-0x5800}, {0,0x3000}, {0,-0x3000}};
        std::memcpy(table.data()+8, pairs, sizeof pairs);
        check(g.scriptSwaps.tables.load(table), "synthetic interior constants load without game data");
        auto bad = table; bad.push_back(0);
        InteriorTables rejected;
        check(!rejected.load(bad), "interior constants reject an unexpected layout");
        g.scriptSwaps.init(g);
        check(g.scriptSwaps.doors_[0].count == 2 && g.scriptSwaps.doors_[0].locked &&
              g.scriptSwaps.doors_[0].heading[0] == -90 && g.scriptSwaps.doors_[1].travel[0][2] == 0x5000,
              "kind-zero entries retain both sliding doors and the separate rising door");
        const int32_t zero[3]{};
        int32_t p[3] = {0x53FE7, 0, 0};
        check(ScriptSwaps::nearDoor(p, zero), "interior scan includes its last positive x coordinate");
        p[0]++;
        check(!ScriptSwaps::nearDoor(p, zero), "interior scan excludes its positive x boundary");
        p[0] = -0x53FE8 + 1;
        check(ScriptSwaps::nearDoor(p, zero), "interior scan includes its first negative x coordinate");
        --p[0];
        check(!ScriptSwaps::nearDoor(p, zero), "interior scan keeps its unsigned negative x boundary");
        p[0] = 0; p[1] = -0x53FE8;
        check(!ScriptSwaps::nearDoor(p, zero), "interior scan excludes the negative y boundary");
        ++p[1]; p[2] = INT32_MAX;
        check(ScriptSwaps::nearDoor(p, zero), "interior scan ignores height");

        InteriorHandler::Area a;
        a.valid = true; a.half[0] = a.half[1] = 0x2C00;
        int32_t point[3] = {0xC00, 0, INT32_MAX};
        check(a.contains(point, 0x2000), "a fully-inside rectangle includes its contracted boundary and ignores z");
        ++point[0];
        check(!a.contains(point, 0x2000) && a.contains(point), "full-inside uses the original two-unit margin");
        point[0] = 0x4C00;
        check(a.contains(point, -0x2000), "a fully-outside rectangle includes the expanded boundary");
        ++point[0];
        check(!a.contains(point, -0x2000), "full-outside starts strictly beyond the expanded boundary");

        Collision::RuntimeShapes shape;
        shape.boxes.push_back({0,0,0,4096,4096,4096,0,0});
        g.collision.setRuntimeShapes(999, shape);
        Collision::Candidates candidates;
        g.collision.candidates(zero, 4096, false, candidates, false);
        check(candidates.boxes.size() == 1, "a frozen script door collides with physical movers without a sector placement");
        g.collision.removeRuntimeShapes(999);
        g.collision.candidates(zero, 4096, false, candidates);
        check(candidates.boxes.empty(), "deleting a script door removes its collision immediately");

        std::vector<int32_t> colourData(8*38*24);
        for (int weather=0;weather<8;++weather)
            std::fill(colourData.begin()+weather*38*24,colourData.begin()+(weather+1)*38*24,(weather+1)*4096);
        std::vector<uint8_t> colourBytes(colourData.size()*sizeof(int32_t));
        std::memcpy(colourBytes.data(),colourData.data(),colourBytes.size());
        {
            auto tie = std::make_unique<Game>();
            check(tie->scriptSwaps.tables.load(table) && tie->world.timeCycle().load(colourBytes),
                  "interior event-order regression loads only synthetic geometry and lighting");
            std::fill(tie->player.pos,tie->player.pos+3,0);
            tie->player.pos[1] = pairs[5][1];
            InteriorHandler ordered;
            InteriorHandler::DoorInfo one;
            one.count = 1; one.model[0] = 60; one.travel[0][2] = 0x5000;
            ordered.init(*tie,8,one);
            check(ordered.state_ == 0 && !ordered.animatePending_, "the simultaneous-edge fixture starts without an active animation timer");
            tie->player.pos[1] = pairs[6][1];
            ordered.tick(*tie);
            check(ordered.inside_ && ordered.state_ == 0 && tie->world.swaps().state(8) == 1 &&
                  tie->world.timeCycle().extraColours(),
                  "head-first area publication dispatches rear entry before front exit and preserves the actual interior swap and lighting");
            tie->player.pos[1] = pairs[5][1];
            ordered.tick(*tie);
            check(!ordered.inside_ && ordered.state_ == 0 && tie->world.swaps().state(8) == 0 &&
                  !tie->world.timeCycle().extraColours(),
                  "the reverse crossing dispatches front entry before rear exit and restores outdoor world state");
            ordered.cleanup(*tie);
        }
        TimeCycle& cycle = g.world.timeCycle();
        check(cycle.load(colourBytes), "interior lighting uses synthetic weather tables");
        cycle.setTime(0); cycle.setWeathers(2,4); cycle.evaluate();
        InteriorHandler lighting;
        lighting.group_=8; lighting.info_.locked=true;
        lighting.swapToggle(g);
        check(cycle.weather()==7 && cycle.nextWeather()==7 && cycle.value(13)==8*0x800,
              "entering an interior immediately selects its weather-seven ambient colours");
        lighting.swapToggle(g);
        check(cycle.weather()==2 && cycle.nextWeather()==4 && !cycle.extraColours() && cycle.value(13)==3*0x800,
              "leaving the interior restores both outdoor weather indices and ambient colours");
        std::fill(colourData.begin(),colourData.end(),0);
        colourData[3*24+1]=4096;
        for (int hour=0;hour<24;++hour) colourData[4*24+hour]=64*4096;
        std::memcpy(colourBytes.data(),colourData.data(),colourBytes.size());
        check(cycle.load(colourBytes), "sun interpolation uses synthetic hourly angle tables");
        cycle.setTime(0); cycle.setWeathers(0,0); cycle.evaluate();
        for (int frame=0;frame<20;++frame) g.tick();
        float lightDirection[3]; cycle.sunDirection(lightDirection);
        check(cycle.time()==40 && cycle.value(3)==2.5f && lightDirection[0]==0.f,
              "running clock retains fractional increments before converting the rendered sun angle");
        cycle.setTime(0xFFE); cycle.evaluate(); cycle.advanceFrames(1);
        check(cycle.time()==0x1000 && cycle.value(3)==256.f,
              "an hour boundary rebuilds interpolators at the new hour");
        cycle.advanceFrames(1);
        check(cycle.value(3)==255.875f,
              "the next running frame uses the newly rebuilt negative angle slope");

        InteriorHandler h;
        InteriorHandler::DoorInfo info;
        info.count = 1; info.model[0] = 60; info.travel[0][2] = 0x5000;
        g.player.pos[0] = 0; g.player.pos[1] = 0x20000; g.player.pos[2] = 0;
        h.init(g, 8, info);
        check(h.active_ && h.state_ == 0 && h.valid_[0] && g.blips.size() == 1,
              "an unlocked interior starts with its closed door and outside chevrons");
        check(g.blips[0].markerSize == 0x2000 && g.blips[0].spriteScale == 0x1000,
              "interior chevrons keep the constructor's two-unit world radius separately from one-unit sprite scale");
        g.player.pos[1] = 0x5B33;
        h.tick(g);
        check(h.state_ == 2 && h.info_.position[0][2] == 0x800 && g.blips.empty(),
              "entering the contracted front area opens the door by half a unit immediately and removes chevrons");
        for (int i = 1; i < 10; ++i) h.tick(g);
        check(h.state_ == 3 && h.info_.position[0][2] == 0x5000, "the rising door stops after exactly ten half-unit steps");
        g.player.pos[1] = -0x5800;
        h.tick(g);
        check(h.inside_ && g.world.swaps().state(8) == 1 && g.world.timeCycle().extraColours(),
              "crossing the rear area loads the interior and enables its extra colours");
        g.player.pos[1] = 0x20000;
        h.tick(g);
        check(h.state_ == 1 && h.info_.position[0][2] == 0x4800, "leaving the expanded area closes the door by half a unit");
        for (int i = 1; i < 10; ++i) h.tick(g);
        check(h.state_ == 0 && h.info_.position[0][2] == 0 && !g.blips.empty(),
              "closing reaches the original coordinates exactly before restoring chevrons");
        g.player.pos[0] = 0x78001;
        h.tick(g);
        check(!h.active_ && !h.valid_[0] && g.world.swaps().state(8) == 0 && !g.world.timeCycle().extraColours() &&
              g.blips.empty() && !h.areas_[0][0].valid, "leaving 120 units removes doors, markers, areas and interior colours");

        info.count = 2; info.locked = true;
        h.init(g, 0, info);
        check(h.active_ && h.watches_.empty() && g.blips.empty(), "locked interiors keep their doors shut without area watches or chevrons");
        h.info_.locked = false; h.insideState_ = 3; h.swapToggle(g);
        check(g.world.swaps().state(0) == 3 && g.world.swaps().state(11) == 1,
              "group zero also enables linked building group eleven");
        h.cleanup(g);
        check(g.world.swaps().state(0) == 0 && g.world.swaps().state(11) == 0,
              "cleanup restores both linked building groups");
    }
};

struct GarageTestAccess {
    static std::vector<uint8_t> records(const std::vector<std::array<int32_t,3>>& positions, int16_t heading = 0) {
        std::vector<uint8_t> bytes(positions.size()*16);
        for (size_t i=0;i<positions.size();++i) {
            std::memcpy(bytes.data()+i*16,positions[i].data(),12);
            std::memcpy(bytes.data()+i*16+12,&heading,2);
        }
        return bytes;
    }
    static void run() {
        Garages garages;
        check(garages.load(records({{0,0,0},{0,8*4096,0}})), "synthetic physical garage records load without game data");
        const auto& first = garages.garages_[0];
        check(first.front.centre[0] == 0 && first.front.centre[1] == 0 && first.front.centre[2] == 0 &&
              first.front.half[0] == 0x6000 && first.front.half[1] == 0xA000,
              "front areas use the garage record centre and the original heading-scaled half dimensions");
        check(first.inside.centre[0] == 0 && first.inside.centre[1] == 0x4CCC && first.inside.centre[2] == 0x1000 &&
              first.inside.half[0] == 0x7332 && first.inside.half[1] == 0x4CCC && first.inside.half[2] == 0x800,
              "inside areas retain the multiply/shift truncation and both vertical half-height additions");
        const int32_t nearSecond[3] = {0,0x4800,0};
        check(garages.closest(nearSecond) == 1, "nearest-garage selection measures front areas rather than shifted inside areas");
        Collision::Prop p{}; p.kind = 1; p.y = 0x4CCC;
        check(garages.doorOf(p) == 1, "a door beyond the first front-area sum limit is considered against the next record");
        p.y = -100*4096;
        check(garages.doorOf(p) == 0, "door assignment preserves the original one-sided signed sum comparison");
        p.kind = 0;
        check(garages.doorOf(p) == -1, "ordinary world props cannot bind as garage doors");
        auto& moving = garages.garages_[0];
        moving.bound = true; moving.height = 0x100; moving.state = Garages::kClosing;
        garages.process();
        check(moving.height == -0x233 && moving.state == Garages::kClosing && moving.shownZ == 0x100,
              "a low closing height takes the unsigned-underflow branch and displays its pre-step position");
        garages.process();
        check(moving.height == 0 && moving.state == Garages::kShut && moving.shownZ == -0x233,
              "the following negative-height frame clamps the garage shut after positioning its door");
        int opens = 0;
        garages.whenOpen(0,[&] { ++opens; });
        moving.height = 0x2CCD; garages.open(0);
        check(!garages.doorCollides(0), "Open clears a linked door's collision immediately");
        garages.process();
        check(opens == 1 && moving.state == Garages::kOpen && moving.height == 0x3000 &&
              moving.shownZ == 0x2CCD && garages.doorCollides(0),
              "the opening threshold invokes its callback before state/height completion and retains this frame's collision");
        garages.process();
        check(!garages.doorCollides(0) && moving.shownZ == 0x3000, "the subsequent open frame disables collision at the fully raised position");
        garages.open(0); garages.process();
        check(opens == 2, "the WhenOpen callback remains installed for a later Open command");
        garages.close(0);
        check(garages.doorCollides(0), "Close itself does not change the collision flag left by the preceding Process");

        Game world;
        PropTestAccess::furniture(world,0);
        CollisionTestAccess::propScene(world);
        const Collision::Prop placement = CollisionTestAccess::garagePlacement(world);
        check(world.garages.load(records({{placement.x,placement.y,placement.z}})), "a synthetic garage binds a synthetic streamed door");
        std::vector<uint8_t> table(456);
        std::memcpy(table.data(),"CTWGAR01",8);
        const int32_t box[4] = {0x1000,0x2000,0,0x2800};
        std::memcpy(table.data()+8,box,sizeof box);
        check(world.garages.loadTables(table), "garage runtime collision uses an extracted dedicated box instead of its model's shapes");
        const size_t cells = world.collision.cachedCells();
        world.garages.process(world);
        check(world.garages.controls(0,placement) && !CollisionTestAccess::solid(world) && world.collision.cachedCells() == cells,
              "garage binding replaces static placement collision without streaming distant sectors");
        const int32_t at[3] = {placement.x,placement.y,placement.z};
        Collision::Candidates candidates;
        world.collision.candidates(at,4096,false,candidates,false);
        check(candidates.boxes.size() == 1 && candidates.boxes[0]->cz == 0x2800 && candidates.boxes[0]->hx == 0x800,
              "a closed garage contributes a runtime collision box even when ordinary physical props are excluded");
        world.garages.open(0);
        world.collision.candidates(at,4096,false,candidates,false);
        check(candidates.boxes.empty(), "the Open command immediately removes the linked runtime collider");
        world.garages.process(world);
        world.collision.candidates(at,4096,false,candidates,false);
        check(candidates.boxes.size() == 1 && candidates.boxes[0]->cz == 0x2800 && world.garages.doorZ(0) == 0,
              "the first opening Process restores collision at the pre-step door position");
        for (int i=0;i<16;++i) world.garages.process(world);
        world.collision.candidates(at,4096,false,candidates,false);
        check(world.garages.state(0) == Garages::kOpen && candidates.boxes.empty() && world.garages.doorZ(0) == 0x3000,
              "an open streamed garage raises its rendered door and removes its collider");
        world.garages.close(0); world.garages.process(world);
        world.collision.candidates(at,4096,false,candidates,false);
        check(candidates.boxes.size() == 1 && candidates.boxes[0]->cz == 0x5800,
              "closing collision follows the same raised position as the rendered door");
        world.collision.setPropState(20,20,0,1); world.garages.process(world);
        world.collision.candidates(at,4096,false,candidates,false);
        check(!world.garages.controls(0,placement) && candidates.boxes.empty(), "releasing the streamed door removes the bound runtime shapes");
    }
};

struct ScriptGarageTestAccess {
    static bool locked(const ScriptGarages& s,int id) { return s.records_[id].locked; }
    static std::vector<uint8_t> table(const std::vector<std::array<int32_t,3>>& points) {
        std::vector<uint8_t> b(456);
        std::memcpy(b.data(),"CTWGAR01",8);
        for (int i=0;i<27;++i) {
            std::memcpy(b.data()+24+i*16,points[i%points.size()].data(),12);
            const int32_t type = i==1 ? 3 : i==0 || i==3 ? 0 : 2;
            std::memcpy(b.data()+36+i*16,&type,4);
        }
        return b;
    }
    static void run() {
        const std::vector<std::array<int32_t,3>> points = {{0,0,0},{100*4096,0,0},{200*4096,0,0},{300*4096,0,0}};
        Garages physical;
        check(physical.load(GarageTestAccess::records(points)), "typed garage tests have synthetic physical areas");
        ScriptGarages s;
        check(s.load(table(points),physical) && s.count()==27 && s.active_==26 && s.total_==27,
              "typed definitions add all 27 records and remove the initially locked type-three entry");
        check(s.positions_[0].id==0 && s.positions_[1].id==2 && s.positions_[2].id==3 && s.positions_[26].id==1 &&
              s.positions_[0].z==0x100 && s.records_[0].centre[1]==0x4CCC,
              "adding after removal preserves the displaced inactive position and packs Z by logical shift four");
        int32_t at[3] = {0,0x4CCC,0x1000};
        check(s.forSafehouse(at)==0 && s.closest(at,false,false,3,UINT32_MAX)==-1 &&
              s.closest(at,false,true,3,UINT32_MAX)==1,
              "typed lookup filters types and includes locked records only when requested");
        s.records_[0].handler = 0; s.records_[0].locked = true;
        check(s.closest(at,false,true,0,0xE10)==-1 && s.forSafehouse(at)==0,
              "active records require includeActive but bypass the inactive locked filter");
        const uint8_t active = s.active_;
        check(!s.setSafehouseLock(at,true) && s.active_==active && s.records_[0].handler==0 && s.records_[0].locked,
              "locking an active storage handler stops before any lock or position-list mutation");
        check(s.setSafehouseLock(at,false) && !s.records_[0].locked && s.records_[0].handler==0,
              "unlocking follows the original branch without cleaning up an active handler");
        s.records_[0].handler = -1;
        s.positions_[0].flag = 2; s.cursor_ = 9;
        check(s.setSafehouseLock(at,true) && s.records_[0].locked && s.active_==25 && s.cursor_==0 &&
              s.positions_[0].id==26 && s.positions_[25].id==0 && s.positions_[25].flag==0,
              "locking an inactive handler clears its leave flag and swaps the last active packed record into its slot");
        check(s.forSafehouse(at)==-1 && s.setSafehouseLock(at,false) && s.active_==26 && s.positions_[25].id==0,
              "unlock reinstates a locked safehouse at the active prefix's end");
        check(s.closest(at,true,true,0,0)==-1,
              "a garage exactly at the unsigned squared-distance limit is not selected");
        s.records_[3].centre[0]=0; s.records_[3].centre[1]=0x4CCC; s.records_[3].centre[2]=0x1000;
        check(s.forSafehouse(at)==0, "equal-distance typed garages retain the first entry");
        s.records_[3].centre[0]=1<<28;
        at[0]=1;
        check(s.forSafehouse(at)==0, "typed lookup retains the original unsigned truncated distance metric");
        at[0]=0; s.records_[0].centre[0]=4096;
        check(s.forSafehouse(at)==3 && s.lockTarget(at)==-1,
              "lookup narrows after the logical 24-bit shift, while the lock's full signed distance rejects that aliased far garage");
        check(s.setSafehouseLock(at,true) && !s.records_[3].locked,
              "a full-distance-rejected lock is the original no-op rather than a fabricated nearby match");
        s.records_[0].centre[0]=0; s.records_[3].centre[0]=300*4096;
        at[0]=6*4096;
        check(s.lockTarget(at)==-1, "the lock radius excludes squared distance 0x24000000");
        --at[0];
        check(s.lockTarget(at)==0, "the immediately preceding fixed coordinate is within the original lock radius");
        s.records_[21].type=0; s.records_[21].locked=false;
        check(s.lockAllSafehouses() && s.records_[0].locked && s.records_[3].locked && !s.records_[21].locked,
              "locking all safehouses changes type-zero entries only within the first 21 records");
        s.records_[0].locked=false; s.records_[3].handler=1;
        check(!s.lockAllSafehouses() && !s.records_[0].locked,
              "an unavailable active-handler dependency prevents a partially applied all-house lock");
        ScriptGarages missing;
        check(!missing.setSafehouseLock(at,false), "missing typed definitions are an explicit boundary, not successful unlocks");
    }
};

struct ScreenFadeTestAccess {
    static void run() {
        ScreenFade fade;
        check(fade.tick() == 0 && !fade.fading() && !fade.renderColour(), "a clear native fade has no process event or rendered quad");
        fade.toBlack(4);
        check(fade.tick() == 1 && fade.level() == 0x4000 && fade.renderColour() == 0x40,
              "fade rendering truncates the fixed level to an alpha byte rather than multiplying a normalized float by 255");
        check(fade.tick() == 1 && fade.renderColour() == 0x80, "a half-black fade has alpha 128");
        check(fade.tick() == 1 && fade.tick() == 3 && fade.fullyFaded() && fade.renderColour() == 0xFF,
              "reaching the fade-out endpoint returns process event three");
        fade.in(4);
        check(fade.tick() == 1 && fade.level() == 0xC000, "fade-in uses the current level and a signed truncated step");
        fade.tick(); fade.tick();
        check(fade.tick() == 2 && !fade.level() && !fade.fading(), "fade-in completion returns event two and clears the movement state");
        fade.toBlack(4,false,true);
        check(fade.tick() == 1 && fade.renderColour() == 0xFFFFFF40, "a nonblack fade draws white with the same quantized alpha");
        fade.tick(); fade.tick();
        check(fade.tick() == 3 && fade.step_ == -0x4000 && fade.target_ == 0 && fade.returnFrames_ == 0 && fade.mode_ == 0xFF,
              "an automatic return installs its negative step at the endpoint and switches to the original black mode");
        for (int i = 0; i < 3; ++i) fade.tick();
        check(fade.tick() == 2 && !fade.fading(), "an automatic return completes without a second explicit fade-in command");
        fade.in(30,true,true);
        for (int i = 0; i < 28; ++i) check(fade.tick() == 1, "the fixed fade-in remains active before its early endpoint clamp");
        check(fade.tick() == 2 && !fade.fading(), "a thirty-frame interpolation finishes on frame 29; camera callbacks must use their own timer");
        fade.fade(8,4);
        for (int i = 0; i < 3; ++i) fade.tick();
        check(fade.tick() == 3 && fade.level() == 0x8000, "general Fade reaches a partial fixed-point target");
        fade.fade(257,2);
        check(fade.target_ == 1 && fade.tick() == 3 && fade.level() == 0x1000,
              "general Fade calculates its step before truncating the stored target to a byte");
        fade.returnFrames_ = 7;
        fade.reset();
        check(fade.level() == 0x10000 && fade.step_ == -0x10000 && fade.returnFrames_ == 7 && fade.mode_ == 0xFF &&
              fade.tick() == 2 && fade.returnFrames_ == 7,
              "Reset keeps the automatic-return field and starts the original one-frame fade-in");
        fade.returnFrames_ = 0;
        fade.toBlack(0,false); fade.clear();
        check(fade.step_ == 0x10000 && fade.tick() == 3 && fade.renderColour() == 0xFFFFFFFF,
              "zero-duration commands use one frame and Clear preserves the original no-op behavior");
        fade.in(0); fade.tick();
        fade.toBlack(0x7FFFFFFF,true,true);
        check(fade.tick() == 3 && fade.step_ == -0x10000 && fade.tick() == 2,
              "a step that truncates to zero uses the full remainder, including automatic return's unsigned-division fallback");
        fade.phase_ = 1;
        check(fade.fading(), "IsFading includes the auxiliary phase byte even when the numeric step is zero");
        fade.setBlendAlpha(0,1,2,3);
        check(fade.blendAlpha_ == 0x03020140, "blend-alpha packing preserves the original shifts and forced bit six");
        fade.level_ = 0x7FFFFFFF; fade.step_ = 1; fade.target_ = 16;
        check(fade.tick() == 1 && fade.level() == (int32_t)0x80000000 && !fade.renderColour(),
              "fade stepping wraps word arithmetic before its signed endpoint comparison");
    }
};

struct DoorTestAccess {
    static std::function<void()> completion(const DoorHandler& handler) { return handler.done_; }
    static void finish(Game& game, DoorHandler& handler) { handler.finished(game); }
    static void finishNextTick(DoorHandler& handler) { handler.stop(); handler.waitThen(1,&DoorHandler::finished); }
    static void run() {
        const int32_t zero[3]{};
        DoorProp prop(zero, -69, 0x2800, 0x4000, 0);
        check(prop.fwd[0] == -3823 && prop.fwd[1] == 1468 &&
              prop.right[0] == 1468 && prop.right[1] == 3823,
              "a script door's matrix uses quantized sine for both heading components");
        const struct { uint8_t progress; int32_t fraction; } fractions[] = {
            {100,0}, {99,164}, {90,1640}, {80,3278}, {75,4096}, {74,4096},
            {51,4096}, {50,4096}, {26,4096}, {25,4096}, {24,3932}, {1,162}, {0,0}
        };
        for (const auto& sample : fractions) {
            prop.progress_ = sample.progress;
            check(prop.openFraction() == sample.fraction,
                  "door opening reaches full width at progress 75 and closes below progress 25");
        }
        DoorProp wide(zero,0,0x8001,0xFFFF,0);
        check(wide.halfWidth_ == (int16_t)0xC000 && wide.height_ == -1,
              "door dimensions sign-extend the low short before the logical right shift and short store");
        int32_t local[3] = {0x2345,-0x3456,0x4567}, separate[3];
        prop.offsetInWorld(local,separate);
        prop.offsetInWorld(local,local);
        check(std::equal(local,local+3,separate), "a door offset loads its whole input before writing an aliased result");
        DoorProp wrapped(zero,0,0x2800,0x4000,0);
        wrapped.pos[0] = 0x7FFFFFFF; wrapped.pos[1] = (int32_t)0x80000000;
        const int32_t step[3] = {1,-1,0};
        wrapped.offsetInWorld(step,separate);
        check(separate[0] == (int32_t)0x80000000 && separate[1] == 0x7FFFFFFF,
              "door world offsets wrap 32-bit position additions");

        Game g;
        DoorHandler handler;
        std::copy(zero,zero+3,g.player.pos);
        const int32_t turn[3] = {-30,-25,0};
        handler.turnTo(g,turn);
        check(g.player.fwd[0] == -3146 && g.player.fwd[1] == -2621,
              "script-door turning uses ATan2's 10430 constant and truncation before negation");

        // Approach an enter door from beyond the initial two-unit circle. A vicinity event must not also
        // consume the first frame of the one-frame FinishTurn wait it installs.
        g.player.pos[0] = 0; g.player.pos[1] = 5*4096; g.player.pos[2] = 0;
        handler.start(g,zero,0,DoorHandler::kEnter,[]{},true);
        check(handler.nearState_ == &DoorHandler::doTurn && !handler.waitState_,
              "an entry approach outside the circle waits for its one-unit vicinity callback");
        g.player.pos[1] = 2*4096;
        handler.tick(g);
        check(handler.waitState_ == &DoorHandler::finishTurn && handler.waitFrames_ == 1 && !g.scriptWalk.on,
              "a door vicinity event keeps the full newly scheduled one-frame turn wait");
        handler.tick(g);
        check(handler.waitState_ == &DoorHandler::openDoor && handler.waitFrames_ == 1,
              "facing the far side and opening the door occur on separate frames");
        handler.tick(g);
        check(handler.waitState_ == &DoorHandler::finishWalking && handler.waitFrames_ == 5 &&
              g.doors.back()->state_ == 1 && !g.player.collisionProof,
              "opening starts the five-frame wait before collision-proof walking");
        for (int i = 0; i < 4; ++i) handler.tick(g);
        check(!g.player.collisionProof && !g.scriptWalk.on, "walking through the door cannot start a frame early");
        handler.tick(g);
        check(g.player.collisionProof && g.scriptWalk.on && handler.waitFrames_ == 90,
              "the fifth frame begins walking through and the ninety-frame fallback");
        std::copy(handler.through_,handler.through_+3,g.player.pos);
        handler.waitFrames_ = 1; // both the vicinity event and the old fallback are due on this tick
        handler.tick(g);
        check(handler.waitState_ == &DoorHandler::finishClose && handler.waitFrames_ == 15 && !handler.nearState_,
              "arriving through the door replaces the fallback with a complete fifteen-frame close wait");
        bool completed = false;
        handler.done_ = [&] { completed = true; };
        for (int i = 0; i < 14; ++i) handler.tick(g);
        check(!completed && handler.active(), "a door's completion callback waits all fifteen closing frames");
        handler.tick(g);
        check(completed && !handler.active() && !g.player.collisionProof && g.doors.empty(),
              "finishing releases the door and collision flag before invoking its callback once");
        handler.tick(g);
        check(!handler.active(), "a completed handler has no surviving vicinity or timer callbacks");

        DoorHandler leave;
        leave.start(g,zero,0,DoorHandler::kLeave,[]{},true);
        check(leave.waitState_ == &DoorHandler::finishTurn && leave.waitFrames_ == 1 && !leave.nearState_ &&
              !g.scriptWalk.on && g.player.pos[1] == -3*4096,
              "a leaving player on the inclusive approach-circle boundary turns immediately");
        g.player.pos[1] = -10*4096;
        DoorHandler outside;
        outside.start(g,zero,0,DoorHandler::kLeave,[]{},false);
        check(outside.nearState_ == &DoorHandler::doTurn && !outside.waitState_ && g.scriptWalk.on &&
              g.scriptWalk.target[1] == -2*4096,
              "a leaving player outside the approach circle keeps walking until the vicinity callback");
        g.player.pos[1] = -2*4096;
        outside.tick(g);
        check(outside.waitState_ == &DoorHandler::finishTurn && outside.waitFrames_ == 1 && !g.scriptWalk.on,
              "reaching the leaving approach point starts the full one-frame turn wait");
        outside.tick(g);
        check(outside.waitState_ == &DoorHandler::openDoor && outside.waitFrames_ == 1,
              "a leaving approach turns and opens on separate timer ticks");

        Game waiting;
        waiting.player.pos[0] = 20*4096; waiting.player.pos[1] = 20*4096;
        DoorHandler timeout;
        int calls = 0;
        timeout.start(waiting,zero,0,DoorHandler::kEnter,[&] { ++calls; },true);
        timeout.finishWalking(waiting);
        for (int i = 0; i < 89; ++i) timeout.tick(waiting);
        check(timeout.waitState_ == &DoorHandler::closeDoor && timeout.waitFrames_ == 1,
              "a player who never reaches the far side keeps the entire ninety-frame fallback wait");
        timeout.tick(waiting);
        check(timeout.waitState_ == &DoorHandler::finishClose && timeout.waitFrames_ == 15 && !timeout.nearState_,
              "the timeout closes the door and invalidates its surviving vicinity callback");
        for (int i = 0; i < 16; ++i) timeout.tick(waiting);
        check(calls == 1 && waiting.doors.empty() && !timeout.active(),
              "the timeout path completes exactly once without retaining a door or callback");
    }
};

static void seedCompletionProgress(SaveGame& save, StatsData& stats, int owned) {
    auto* bytes = const_cast<uint8_t*>(save.data());
    const auto word = [&](int offset, uint32_t value) { std::memcpy(bytes+offset,&value,sizeof value); };
    for (int mission=37;mission<=98;++mission) save.setMissionPassed(mission,SaveGame::kPassed);
    for (int i=0;i<3;++i) word(0x4B0+4*i,0xFFFFFFFFu);
    word(0x4BC,0xF); word(0x4C0,0x3FFFFFFF);
    for (int i=0;i<5;++i) word(0x4C4+4*i,0x55555555u);
    word(0x4D8,0x155);
    std::fill(bytes+0xC26,bytes+0xC2E,1);
    std::fill(bytes+0xC1D,bytes+0xC25,2);
    std::fill(bytes+0xC5E,bytes+0xCAE,0);
    std::fill(bytes+0xC5E,bytes+0xC5E + 22,1);
    for (int i=0;i<21;++i) save.setSafehouseOwned(i,i<owned);
    stats.lionsCollected = 20;
    stats.unknown08 = 0;
}

static void completionPercentages() {
    SaveGame save;
    StatsData stats{};
    auto* bytes = const_cast<uint8_t*>(save.data());
    const auto reset = [&] { std::fill(bytes,bytes+SaveGame::kSize,0); stats = StatsData{}; };
    const auto word = [&](int offset, uint32_t value) { std::memcpy(bytes+offset,&value,sizeof value); };
    check(save.percentageComplete(stats) == 0, "empty completion fields contribute zero");
    save.setMissionPassed(36,3); save.setMissionPassed(99,3);
    save.setMissionPassed(37,2); save.setMissionPassed(98,1);
    check(save.percentageComplete(stats) == 0, "completion excludes adjacent missions and incomplete two-bit statuses");
    save.setMissionPassed(37,3); save.setMissionPassed(98,3);
    check(save.percentageComplete(stats) == 5500, "both inclusive mission bounds contribute ten points each");
    reset();
    word(0x4B0,0xFFFFFFFFu); word(0x4B4,0xFFFFFFFFu); word(0x4B8,0xFFFFFFFFu); word(0x4BC,0xFFFFFFFFu);
    check(save.percentageComplete(stats) == 27900, "only the first one hundred package bits count, including the final partial word");
    reset(); word(0x4C0,0xFFFFFFFFu);
    check(save.percentageComplete(stats) == 16700, "only thirty jump bits contribute two points each");
    reset();
    for (int i=0;i<6;++i) word(0x4C4+4*i,0xFFFFFFFFu);
    check(save.percentageComplete(stats) == 95000, "all eighty-five ambient pairs count once regardless of their nonzero medal value");
    reset(); std::fill(bytes+0xC26,bytes+0xC2E,0x80);
    check(save.percentageComplete(stats) == 22300, "achievement completion tests the whole unsigned byte, not its ownership bit");
    reset(); std::fill(bytes+0xC1D,bytes+0xC25,0x80);
    check(save.percentageComplete(stats) == 0, "encounter stage eighty hex is the exact excluded sentinel");
    std::fill(bytes+0xC1D,bytes+0xC25,0xFF);
    check(save.percentageComplete(stats) == 5703600, "other encounter bytes remain unsigned and multiply by ten");
    reset(); std::fill(bytes+0xC5E,bytes+0xCAE,0xFF);
    check(save.percentageComplete(stats) == 5703600, "all eighty widened counter bytes contribute without signed conversion or saturation");
    reset(); word(0x4AC,0xFFFFFFFFu);
    check(save.percentageComplete(stats) == 17600, "ownership completion includes twenty-one safehouse bits only");
    reset(); stats.lionsCollected = 65535;
    check(save.percentageComplete(stats) == 18322900, "live lion count keeps its unsigned halfword range and fixed-point truncations");
    reset(); std::fill(bytes,bytes+SaveGame::kSize,0xFF); stats.lionsCollected = 65535;
    check(save.percentageComplete(stats) == 30083300, "maximum raw contributions retain the original integer reduction and reciprocal multiply");
    reset(); seedCompletionProgress(save,stats,21); save.setMissionPassed(37,0);
    stats.totalPlayingTime = 7654;
    check(save.percentageComplete(stats) == 406800, "mission completion fixture starts ten points below one hundred percent");
    save.setMissionPassed(37,7,stats);
    check(save.isMissionPassed(37) && stats.unknown08 == 7654 && save.percentageComplete(stats) == 0x64000,
          "the live mission-status setter masks its argument then stamps the first exact completion time");
    stats.unknown08 = 0; stats.lionsCollected = 21;
    save.setMissionPassed(37,3,stats);
    check(save.percentageComplete(stats) == 409800 && stats.unknown08 == 0,
          "a score above one hundred percent does not stamp completion");
    stats.lionsCollected = 20; stats.totalPlayingTime = 0;
    save.setMissionPassed(37,3,stats);
    check(stats.unknown08 == 0, "zero playing time remains zero instead of manufacturing a completion sentinel");
    stats.totalPlayingTime = 8765;
    save.setMissionPassed(37,3,stats);
    check(stats.unknown08 == 8765, "a later exact completion check can fill a still-zero timestamp");
}

struct SafehouseTestAccess {
    static void run() {
        struct RestoreFollow {
            bool value = CameraFollowState::enabled();
            ~RestoreFollow() { CameraFollowState::set(value); }
        } restoreFollow;
        Game g;
        std::vector<uint8_t> bytes(2048);
        std::memcpy(bytes.data(),"CTWSH003",8);
        Safehouses::Info entries[21]{};
        for (int i = 0; i < 21; ++i) {
            entries[i].index = i; entries[i].status = 3;
            entries[i].marker[0] = i * 100 * 4096;
        }
        entries[0].status = entries[2].status = 2;
        entries[1].status = 1; entries[1].price = 2500;
        entries[1].sign[0] = 101*4096; entries[1].sign[1] = 2*4096; entries[1].sign[2] = 3*4096;
        entries[1].signHeading = -90;
        std::memcpy(bytes.data()+8,entries,sizeof entries);
        const int32_t offset[2] = {0,4096};
        std::memcpy(bytes.data()+2024,offset,sizeof offset);
        const int32_t doorOffset[2] = {0,10*4096};
        std::memcpy(bytes.data()+2032,doorOffset,sizeof doorOffset);
        const int32_t placementOffset[2] = {0x1001,-0x2001};
        std::memcpy(bytes.data()+2040,placementOffset,sizeof placementOffset);
        check(g.safehouses.load(bytes), "all synthetic safehouse definitions load without game data");
        {
            auto completed = std::make_unique<Game>();
            auto definitions = bytes;
            auto last = entries[20]; last.status = 1;
            std::memcpy(definitions.data()+8+20*sizeof last,&last,sizeof last);
            check(completed->safehouses.load(definitions), "completion purchase uses synthetic safehouse definitions");
            seedCompletionProgress(completed->saveGame,completed->stats.data(),20);
            auto* snapshot = const_cast<uint8_t*>(completed->saveGame.data());
            const uint32_t oldTime=99999, oldStamp=777;
            const uint16_t oldLions=50;
            std::memcpy(snapshot+SaveGame::kStats+4,&oldTime,sizeof oldTime);
            std::memcpy(snapshot+SaveGame::kStats+8,&oldStamp,sizeof oldStamp);
            std::memcpy(snapshot+SaveGame::kStats+0x6C,&oldLions,sizeof oldLions);
            completed->stats.data().totalPlayingTime = 1234;
            check(completed->saveGame.percentageComplete(completed->stats.data()) == 408700,
                  "completion reads live lions instead of the old save snapshot and retains fixed-point truncation");
            check(completed->safehouses.purchase(*completed,20,true) && completed->saveGame.safehouseOwned(20) &&
                  completed->stats.data().unknown08 == 1234,
                  "the real safehouse purchase records live playing time when its ownership store reaches exactly one hundred percent");
            completed->stats.data().totalPlayingTime = 4321;
            completed->saveGame.setSafehouseOwned(20,true,completed->stats.data());
            check(completed->stats.data().unknown08 == 1234, "repeated completion checks preserve the first nonzero timestamp");
            uint32_t untouched=0;
            std::memcpy(&untouched,snapshot+SaveGame::kStats+8,sizeof untouched);
            check(untouched == oldStamp, "completion updates live stats without prematurely replacing the save snapshot");
            namespace fs = std::filesystem;
            const auto directory = fs::temp_directory_path() /
                ("ctw_completion_"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            fs::create_directories(directory);
            OS_SetDocumentsRoot(directory.string().c_str());
            check(completed->saveGame.saveCurrent(*completed,0,false,false), "completed live stats serialize to an ordinary save slot");
            std::ifstream input(directory/"savegame0",std::ios::binary);
            std::vector<uint8_t> file((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());
            check(file.size() == SaveGame::kSize, "completion regression writes the full native save block");
            if (file.size() == SaveGame::kSize) {
                uint32_t stamp=0; std::memcpy(&stamp,file.data()+SaveGame::kStats+8,sizeof stamp);
                check(stamp == 1234, "the first completion timestamp reaches the actual file's stats section");
            }
            input.close();
            OS_SetDocumentsRoot("saves");
            std::error_code error; fs::remove_all(directory,error);
        }
        for (int index : {0,7,8}) {
            auto placed = std::make_unique<Game>();
            CollisionTestAccess::propScene(*placed,(index == 0 ? 6 : 2)*4096);
            Safehouses::Info entry = entries[index];
            entry.marker[0] = placed->player.pos[0]; entry.marker[1] = placed->player.pos[1]; entry.marker[2] = 9*4096;
            entry.heading = -69;
            auto positioning = bytes;
            std::memcpy(positioning.data()+8+index*sizeof entry,&entry,sizeof entry);
            check(placed->safehouses.load(positioning), "placement regression loads synthetic extended safehouse definitions");
            placed->safehouses.active_ = index;
            placed->player.vel[0]=7000; placed->player.vel[1]=-9000; placed->player.vel[2]=11000;
            placed->scriptWalk.on = true;
            placed->safehouses.positionAtDoor(*placed);
            check(placed->player.fwd[0] == -3823 && placed->player.fwd[1] == 1468 &&
                  placed->player.pos[0] == entry.marker[0]+9114 && placed->player.pos[1] == entry.marker[1]+886,
                  "forced placement uses quantized heading and shifts each offset product before summing");
            check(placed->player.pos[2] == 0 && !placed->player.vel[0] && !placed->player.vel[1] && !placed->player.vel[2] &&
                  !placed->scriptWalk.on,
                  "ordinary placement probes below a high roof while houses seven and eight bypass nonzero ground heights");
            placed->player.pos[2] = 4096;
            placed->player.collisionProof = true; placed->player.playerControlled = false;
            PlayerTestAccess::requireFullIntegration(placed->player);
            placed->player.advance(&placed->collision,false);
            check(placed->player.pos[2] == (index == 0 ? 0 : 4096),
                  "houses seven and eight disable force-grounding for subsequent collision-proof movement");
        }
        for (bool sea : {false,true}) {
            auto groundResult = std::make_unique<Game>();
            if (sea) { CollisionTestAccess::propScene(*groundResult); CollisionTestAccess::sea(*groundResult); }
            auto definition = bytes;
            auto entry = entries[0];
            entry.marker[0] = groundResult->player.pos[0]; entry.marker[1] = groundResult->player.pos[1];
            std::memcpy(definition.data()+8,&entry,sizeof entry);
            check(groundResult->safehouses.load(definition), "ground-result placement uses synthetic definitions");
            groundResult->safehouses.active_ = 0;
            groundResult->safehouses.positionAtDoor(*groundResult);
            check(groundResult->player.pos[2] == (sea ? -0x7800 : 0x4000),
                  "placement consumes the original ground result directly, including loaded sea and absent-sector probe height");
        }
        {
            auto old = bytes; old.resize(2040); std::memcpy(old.data(),"CTWSH002",8);
            auto unavailable = std::make_unique<Game>();
            check(unavailable->safehouses.load(old), "older definitions still support markers and sale handlers");
            unavailable->safehouses.active_ = 0;
            const int32_t at[3] = {123,456,789};
            std::copy(at,at+3,unavailable->player.pos);
            unavailable->safehouses.save(*unavailable,true);
            check(unavailable->safehouses.state_ == Safehouses::kPlacementBoundary && !unavailable->cutscene &&
                  unavailable->blips.empty() && std::equal(at,at+3,unavailable->player.pos),
                  "missing placement extraction stops forced entry before marker, control or position effects");
        }
        for (int index : {0,7,8}) {
            auto ground = std::make_unique<Game>();
            check(ground->safehouses.load(bytes), "safehouse completion uses synthetic definitions");
            CollisionTestAccess::propScene(*ground);
            const int32_t x = ground->player.pos[0], y = ground->player.pos[1];
            ground->safehouses.active_ = index;
            ground->safehouses.walkOut(*ground);
            ground->player.forcePedOnGround(false);
            ground->player.pos[0] = x; ground->player.pos[1] = y; ground->player.pos[2] = 4096;
            DoorTestAccess::finish(*ground,ground->safehouses.door_);
            check(ground->player.pos[2] == 4096, "save completion never performs an immediate grounding query");
            ground->player.playerControlled = false; ground->player.collisionProof = true;
            PlayerTestAccess::requireFullIntegration(ground->player);
            ground->player.advance(&ground->collision,false);
            check(ground->player.pos[2] == (index == 8 ? 0 : 4096),
                  "only house eight's completion reenables the force-ground flag used by subsequent movement");
        }
        {
            auto cancelled = std::make_unique<Game>();
            check(cancelled->safehouses.load(bytes), "callback cancellation uses synthetic safehouse definitions");
            Safehouses& house = cancelled->safehouses;
            house.active_ = 0;
            house.forced_ = true;
            cancelled->cutscene = cancelled->scriptCutscene = true;
            house.walkOut(*cancelled);
            cancelled->hudText.printText(u"retained",0,0,0,0,1024);
            auto retained = DoorTestAccess::completion(house.door_);
            check(retained && house.waitFrames_ > 0, "walk-out installs its retained child callback and fade countdown");
            house.cleanup(*cancelled);
            check(house.waitFrames_ == 0 && house.state_ == Safehouses::kLeaving,
                  "busy cleanup stops the parent's callbacks before reaching the control-handoff boundary");
            retained();
            DoorTestAccess::finish(*cancelled,house.door_);
            check(cancelled->cutscene && cancelled->scriptCutscene && house.forced_ &&
                  house.state_ == Safehouses::kLeaving && !house.door_.active() && cancelled->doors.empty(),
                  "a child door still releases itself after parent Stop without invoking the expired save continuation");
            check(HudText::HudInfoTestAccess::count(cancelled->hudText) == 1,
                  "an expired save continuation cannot clear a surviving info-text queue");
            house.walkOut(*cancelled);
            DoorTestAccess::finish(*cancelled,house.door_);
            check(!cancelled->cutscene && !house.forced_, "a newly bound continuation remains valid after Stop");
            check(HudText::HudInfoTestAccess::count(cancelled->hudText) == 0,
                  "a valid save-finished continuation clears the real info-text queue");
        }
        {
            namespace fs = std::filesystem;
            const fs::path saveDir = fs::temp_directory_path() /
                ("ctw_safehouse_rewards_"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            OS_SetDocumentsRoot(saveDir.string().c_str());
            auto reward = std::make_unique<Game>();
            check(reward->safehouses.load(bytes), "safehouse rewards use synthetic definitions");
            reward->safehouses.active_=0;
            std::vector<int32_t> hours(8*38*24);
            for (size_t i=0;i<hours.size();++i) hours[i]=(i%24)*4096;
            std::vector<uint8_t> colourBytes(hours.size()*sizeof(int32_t));
            std::memcpy(colourBytes.data(),hours.data(),colourBytes.size());
            TimeCycle& cycle = reward->world.timeCycle();
            check(cycle.load(colourBytes), "save-time colour test loads synthetic hourly tables");
            cycle.setWeather(0); cycle.setTime(23u<<12); cycle.day=6; cycle.evaluate();
            reward->stats.data().wordC0 = 4095ULL<<52;
            reward->player.health=12;
            reward->safehouses.doSave(*reward,false);
            check(cycle.time()==(5u<<12) && cycle.day==0 && reward->stats.daysPassed()==0 && reward->player.health==127,
                  "saving across midnight wraps the weekday and twelve-bit days-passed counter, then heals the player");
            check(cycle.value(0)==5*0x800,
                  "save time advancement rebuilds the visible colour interpolation immediately");
            uint64_t savedDays=0;
            std::memcpy(&savedDays,reward->saveGame.data()+SaveGame::kStats+offsetof(StatsData,wordC0),sizeof savedDays);
            check((savedDays>>52)==4095,
                  "the save snapshot precedes the safehouse's day and health rewards");
            cycle.setTime(12u<<12); cycle.day=2; reward->stats.data().wordC0=9ULL<<52;
            reward->safehouses.doSave(*reward,false);
            check(cycle.time()==(18u<<12) && cycle.day==2 && reward->stats.daysPassed()==9,
                  "a same-day save does not count an additional day");
            reward->safehouses.doSave(*reward,true);
            check(cycle.time()==(18u<<12) && cycle.day==2 && reward->stats.daysPassed()==9,
                  "the forced load continuation does not apply ordinary save rewards");
            reward->screenFade.toBlack(1); reward->screenFade.tick();
            reward->safehouses.save(*reward,false);
            check(!CameraFollowState::enabled(), "ordinary safehouse entry suspends camera following before its door continuation");
            DoorTestAccess::finishNextTick(reward->safehouses.door_);
            reward->safehouses.tick(*reward);
            check(reward->safehouses.state_ == Safehouses::kLeaving && reward->safehouses.waitFrames_ == 5,
                  "an entry door completion keeps all five newly scheduled walk-out delay frames");
            check(HudText::HudInfoTestAccess::count(reward->hudText) == 0,
                  "DoSave clears the entry caption before applying the ordinary save continuation");
            for (int i=0;i<4;++i) reward->safehouses.tick(*reward);
            reward->screenFade.tick();
            check(reward->safehouses.waitFrames_ == 1 && reward->screenFade.fullyFaded(),
                  "ordinary walk-out waits four full subsequent ticks without starting its fade");
            reward->safehouses.tick(*reward); reward->screenFade.tick();
            check(reward->safehouses.waitFrames_ == 0 && !reward->screenFade.fullyFaded(),
                  "ordinary walk-out starts its fade on the fifth subsequent tick");
            check(CameraFollowState::enabled(), "the walk-out delay resumes camera following when its timer fires");
            reward->safehouses.active_ = 7;
            reward->safehouses.walkOut(*reward);
            check(reward->safehouses.waitFrames_ == 0x15, "only index seven retains the twenty-one-frame walk-out delay");
            OS_SetDocumentsRoot("saves");
            std::error_code ec; fs::remove_all(saveDir,ec);
        }
        {
            auto fadeProbe = std::make_unique<Game>();
            check(fadeProbe->safehouses.load(bytes), "save-fade regression uses synthetic safehouse definitions");
            fadeProbe->safehouses.active_=0;
            fadeProbe->safehouses.save(*fadeProbe,false);
            check(HudText::HudInfoTestAccess::count(fadeProbe->hudText) == 1,
                  "normal safehouse entry creates its timed info caption before the door finishes");
            for (int frame=0;frame<10;++frame) {
                fadeProbe->screenFade.tick();
                fadeProbe->secondaryFade.tick();
                check(fadeProbe->screenFade.renderColour()==0,
                      "ordinary safehouse entry leaves the rendered world clear during its secondary-screen fade");
            }
            check(fadeProbe->secondaryFade.fullyFaded() && fadeProbe->safehouses.state_==Safehouses::kEntering,
                  "the ten-frame safehouse fade changes the secondary state while the door continuation remains active");
        }
        auto invalid = bytes; invalid[8+80+52] = 7;
        check(!g.safehouses.load(invalid), "a malformed safehouse index cannot replace valid definitions");
        g.saveGame.setSafehouseOwned(0,true); g.saveGame.setSafehouseOwned(2,true);
        g.player.pos[0] = 100*4096; g.player.pos[1] = 10*4096; g.player.pos[2] = 0;
        g.safehouses.tick(g);
        Safehouses& s = g.safehouses;
        check(s.active_ == 1 && s.saleProp_ && s.saleProp_->proofFlags == 0x294B && !s.saleProp_->targetable && s.saleMarker_ &&
              s.saleProp_->position[0] == 101*4096 && s.saleProp_->position[2] == 3*4096 && s.saleProp_->heading == -90*0xB6,
              "the nearby for-sale safehouse creates its non-targetable proofed sign and marker");
        check(s.salePos_[0] == 100*4096 && s.salePos_[1] == 4096 && s.salePos_[2] == 0,
              "the sale marker is the heading-rotated local offset from the door marker");
        check(g.pickups.list().size() == 1 && g.pickups.list()[0].type == Pickups::Generic &&
              g.pickups.list()[0].texture == 0x27 && g.pickups.list()[0].colour == 0x7FFF &&
              g.pickups.list()[0].pos[2] == 0x2000 && g.pickups.list()[0].scriptOwned,
              "the sale icon is a script-owned white generic pickup two units above the marker");
        const uint32_t pickup = s.salePickup_;
        s.setupForSaleMarker(g,true);
        check(s.salePickup_ == pickup && g.pickups.list().size() == 1, "recreating a sale marker retains its valid pickup");
        g.player.pos[0] = 10000*4096;
        g.pickups.update(g);
        check(g.pickups.list().size() == 1, "sector streaming does not discard a script-owned generic pickup");
        std::copy(s.salePos_,s.salePos_+3,g.player.pos);
        g.wanted.setLevel(2,false,true);
        s.buyCheck(g);
        check(s.saleWait_ == 10 && s.buyWait_ == 20 && s.saleMarker_ && !s.cleanupWatch_ && !s.saleVicinity_,
              "wanted BuyCheck schedules both the twenty-frame buy callback and its ten-frame Setup fall-through, cancelling watches");
        s.saleProp_->position[0]=INT32_MAX;
        g.player.pos[0]=100*4096; g.player.pos[1]=10*4096; g.player.pos[2]=0;
        for (int i=0;i<9;++i) s.tick(g);
        check(s.saleWait_==1 && s.buyWait_==11 && !s.cleanupWatch_ && s.saleProp_->position[0]==INT32_MAX,
              "the sale setup callback retains all ten frames while the older cleanup watcher is stopped");
        s.tick(g);
        check(s.saleWait_==0 && s.buyWait_==0 && s.cleanupWatch_ && s.saleVicinity_ &&
              s.saleProp_->position[0]==101*4096 && s.salePickup_==pickup,
              "the tenth-frame Setup refreshes the retained sign and pickup, and DefaultCallbacks invalidates the old buy timer");
        for (int i=0;i<10;++i) s.tick(g);
        check(s.buyWait_==0 && s.saleWait_==0 && s.state_==Safehouses::kForSale,
              "the superseded twenty-frame BuyCheck cannot fire after Setup installed a new callback generation");
        g.wanted.reset(); // the synthetic game has no wanted-rating table; reset supplies the zero-star state.
        std::copy(s.salePos_,s.salePos_+3,g.player.pos);
        g.player.pos[2] = 0x3001;
        s.buyCheck(g);
        check(s.saleWait_ == 10 && !s.buyWait_ && s.saleMarker_, "sale-marker containment checks height and schedules Setup alone on failure");
        g.player.pos[2] = 0;
        s.buyCheck(g);
        check(s.state_ == Safehouses::kBuyBoundary && !s.saleMarker_ && !s.salePickup_ && g.pickups.list().empty() &&
              !g.saveGame.safehouseOwned(1) && !g.cutscene,
              "a valid buy check removes sale icons and stops before unavailable control and sale-app dependencies");
        s.cleanup(g);
        check(!s.saleProp_ && s.active_ == -1, "handler cleanup deletes the for-sale prop");
        s.active_=1; s.setup(g);
        s.setOnMission(g,false);
        check(s.active_==1 && s.saleProp_, "clearing on-mission state leaves a supported safehouse handler intact");
        s.setOnMission(g,true);
        check(s.active_==-1 && !s.saleProp_ && !s.saleMarker_ && !s.saleWait_ && !s.buyWait_,
              "mission launch cleans up a supported active safehouse and cancels all of its pending callbacks");

        Game garageBoundary;
        auto withGarage = bytes;
        const int32_t garageX = 4096;
        std::memcpy(withGarage.data()+8+80+60,&garageX,4);
        check(garageBoundary.safehouses.load(withGarage), "synthetic safehouse with a garage loads");
        garageBoundary.player.pos[0] = 100*4096; garageBoundary.player.pos[1] = 10*4096;
        garageBoundary.safehouses.tick(garageBoundary);
        check(garageBoundary.safehouses.state_ == Safehouses::kGarageBoundary &&
              !garageBoundary.safehouses.saleProp_ && !garageBoundary.safehouses.saleMarker_ &&
              garageBoundary.pickups.list().empty(),
              "setup stops before sale props or markers when it needs an unavailable script-garage lock");

        Game connected;
        const std::vector<std::array<int32_t,3>> garagePoints = {{4096,0,0}};
        check(connected.garages.load(GarageTestAccess::records(garagePoints)) &&
              connected.scriptGarages.load(ScriptGarageTestAccess::table(garagePoints),connected.garages) &&
              connected.safehouses.load(withGarage) && connected.safehouses.initializeGarageLocks(connected),
              "safehouse initialization applies its locks to synthetic typed garage definitions");
        connected.player.pos[0]=100*4096; connected.player.pos[1]=10*4096;
        connected.safehouses.tick(connected);
        check(connected.safehouses.state_==Safehouses::kForSale && connected.safehouses.saleProp_ &&
              connected.safehouses.saleMarker_ && ScriptGarageTestAccess::locked(connected.scriptGarages,0),
              "a for-sale house with an inactive garage creates its real sign and marker after the exact lock operation");
        connected.money=10000;
        check(connected.safehouses.purchase(connected,1,false) && connected.money==7500 &&
              connected.saveGame.safehouseOwned(1) && !ScriptGarageTestAccess::locked(connected.scriptGarages,0),
              "purchasing a garage-equipped house debits its price, unlocks the garage and persists ownership");
        connected.safehouses.reset();
        check(connected.safehouses.initializeGarageLocks(connected) && ScriptGarageTestAccess::locked(connected.scriptGarages,0),
              "fresh manager initialization locks a saved owned house until LoadSaveInfo replays its purchase");
        connected.saveGame.setCurrentSafehouse(0);
        connected.safehouses.forcePlayerStart(connected);
        check(!ScriptGarageTestAccess::locked(connected.scriptGarages,0),
              "loading replays free purchases for owned houses, including their garage unlocks");
        connected.safehouses.disable(connected,true);
        check(ScriptGarageTestAccess::locked(connected.scriptGarages,0) && connected.safehouses.disabled_,
              "disabling safehouses locks the supported script garages before handler cleanup");

        g.money = 10000;
        s.info_[1].garage[0] = 4096;
        check(!s.purchase(g,1,false) && g.money == 10000 && !g.saveGame.safehouseOwned(1),
              "a purchase requiring an unported garage unlock stops before money or ownership changes");
        s.info_[1].garage[0] = 0;
        const uint32_t spent = g.stats.data().spentOnProperty;
        check(s.purchase(g,1,false) && g.money == 7500 && g.saveGame.safehouseOwned(1) &&
              g.stats.data().spentOnProperty == spent+2500,
              "a purchase without a garage debits its exact price, records property spending and persists ownership");
        check(s.purchase(g,1,true) && g.money == 7500, "a free script purchase does not debit money again");
        Game lastHouse;
        check(lastHouse.safehouses.load(bytes), "the last-house boundary uses synthetic safehouse definitions");
        for (int i=0;i<20;++i) lastHouse.saveGame.setSafehouseOwned(i,true);
        lastHouse.money=10000;
        check(!lastHouse.safehouses.purchase(lastHouse,20,false) && lastHouse.money==10000 &&
              !lastHouse.saveGame.safehouseOwned(20),
              "a purchase needing the unported final-house reward stops before charging or changing ownership");

        g.player.pos[0] = 0; g.player.pos[1] = 0; g.player.pos[2] = 0;
        s.info_[0].status = 1;
        s.setNearestSafehouseBlipped(g,true,false);
        check(s.nearest_ == 0, "nearest selection preserves the original entry-zero baseline even while it is unowned");
        s.info_[0].marker[0] = 1000*4096;
        s.info_[1].secluded = 0; s.info_[2].secluded = 1;
        s.setNearestSafehouseBlipped(g,true,true);
        check(s.nearest_ == 2, "secluded-only nearest selection excludes an owned, closer non-secluded safehouse");
        bool selected = false, other = false;
        for (const RadarBlip& b : g.blips) {
            if (b.id == 0x7202) selected = b.longRange && b.palette == 11 && b.sprite == 0x74;
            if (b.id == 0x7201) other = !b.longRange && b.palette == 11 && b.sprite == 0x74;
        }
        check(selected && other, "only the selected safehouse has a long-range blip, with the owned palette and safehouse sprite");
        g.mission = Mission_Create("kena01");
        s.updateBlips(g,true);
        check(g.blips.empty(), "the first mission hides all safehouse radar blips");
        g.mission.reset();
        s.updateBlips(g,true); s.updateBlips(g,false);
        check(g.blips.empty(), "disabling safehouse blips removes every unlocked entry's blip");

        Game retry;
        check(retry.safehouses.load(bytes), "save callback retry uses synthetic safehouse definitions");
        Safehouses& retryHome = retry.safehouses;
        retryHome.active_=0; retry.saveGame.setSafehouseOwned(0,true);
        retry.player.pos[0]=5*4096;
        retry.player.pos[1]=retry.player.pos[2]=0;
        retryHome.setupOwned(retry);
        retry.mission=Mission_Create("kena01"); // the existing Save prerequisites reject an active mission
        retry.player.pos[0]=0;
        retryHome.tick(retry);
        check(retryHome.state_==Safehouses::kSaveRetry && retryHome.checkWait_==5 && !retryHome.cleanupWatch_,
              "a failed Save cancels the old leave watcher and waits five frames for DefaultCallbacks");
        retry.player.pos[0]=100*4096;
        for (int i=0;i<4;++i) retryHome.tick(retry);
        check(retryHome.active_==0 && retryHome.checkWait_==1,
              "leaving during the stopped save retry does not invoke a cancelled cleanup callback");
        retryHome.tick(retry);
        check(retryHome.state_==Safehouses::kWatching && retryHome.cleanupWatch_,
              "the fifth-frame DefaultCallbacks retry restores the outside-player cleanup watcher");
        retryHome.tick(retry);
        check(retryHome.active_==-1, "the newly registered leave watcher can clean up after the retry");

        Game owned;
        check(owned.safehouses.load(bytes), "owned-house synthetic definitions include the extracted heading offset");
        Safehouses& home = owned.safehouses;
        home.active_ = 0;
        owned.player.pos[0] = 20*4096; owned.player.pos[1] = owned.player.pos[2] = 0;
        check(home.setupDoorMarker(owned), "owned marker setup returns true for an outside player");
        auto doorMarker = [&]() -> RadarBlip& {
            return *std::find_if(owned.blips.begin(),owned.blips.end(),[](const RadarBlip& b) { return b.id == 0x7000; });
        };
        check(doorMarker().marker == 5 && doorMarker().markerSize == 0x3000 && doorMarker().inWorld &&
              !doorMarker().onRadar && doorMarker().longRange && doorMarker().palette == 11 &&
              doorMarker().markerColour == 6 && doorMarker().spriteScale == 0x1000,
              "an owned door gets representation five, radius three, long range and green style two");
        RadarBlip& retained = doorMarker();
        retained.pos[0] = 2*4096; retained.markerAngle = 1234; retained.markerSize = 0x1001;
        retained.chevronType = 2; retained.appear = 0x2345; retained.sprite = 17;
        retained.inWorld = false; retained.onRadar = true; retained.palette = 7; retained.markerColour = 2;
        retained.spriteScale = 0;
        home.info_[0].marker[0] = 100*4096; // an already-valid marker keeps its own centre
        check(home.setupDoorMarker(owned) && doorMarker().pos[0] == 2*4096 && doorMarker().markerAngle == 1234 &&
              doorMarker().markerSize == 0x1001 && doorMarker().chevronType == 2 && doorMarker().appear == 0x2345 &&
              doorMarker().sprite == 17 && doorMarker().inWorld && !doorMarker().onRadar &&
              doorMarker().palette == 11 && doorMarker().markerColour == 6 && doorMarker().spriteScale == 0x1000,
              "refreshing a valid owned marker changes only its style and preserves its centre, angle, radius and pop-in");
        owned.player.pos[0] = 2*4096+0x1001;
        check(home.setupDoorMarker(owned), "marker containment truncates radius squared before scaling, even at the exact fractional radius");
        --owned.player.pos[0];
        check(!home.setupDoorMarker(owned), "the preceding fixed-point position is inside the retained marker's sphere");
        owned.player.pos[0] = 2*4096; owned.player.pos[2] = 0x1001;
        check(home.setupDoorMarker(owned), "owned-marker containment also checks the player's height");
        owned.removeBlip(0x7000); home.info_[0].marker[0] = 0;
        owned.saveGame.setSafehouseOwned(0,true);
        owned.player.pos[0] = owned.player.pos[1] = owned.player.pos[2] = 0;
        home.setupOwned(owned);
        auto hasDoor = [&] { return std::any_of(owned.blips.begin(),owned.blips.end(),[](const RadarBlip& b) { return b.id == 0x7000; }); };
        check(home.state_ == Safehouses::kSetupOwned && home.checkWait_ == 5 && !hasDoor(),
              "owned setup deletes the marker and waits five frames while the player is inside it");
        for (int i = 0; i < 4; ++i) home.tick(owned);
        check(home.state_ == Safehouses::kSetupOwned && home.checkWait_ == 1 && !hasDoor(),
              "owned setup cannot show its marker or start saving before the retry deadline");
        owned.player.pos[0] = 5*4096;
        home.tick(owned);
        check(home.state_ == Safehouses::kWatching && hasDoor() && doorMarker().inWorld,
              "the fifth-frame retry shows the owned marker after the player has left its sphere");

        doorMarker().inWorld = false; // Save's style three retains the Location for the later check.
        owned.player.pos[0] = 4*4096; owned.player.pos[2] = 100*4096;
        const uint32_t saves = owned.stats.timesSaved();
        home.saveCheck(owned);
        check(home.state_ == Safehouses::kSaveCheck && home.checkWait_ == 10 && !doorMarker().inWorld,
              "post-save checking includes the four-unit XY boundary, ignores height and keeps the marker hidden");
        owned.player.pos[0] = 100*4096;
        for (int i = 0; i < 9; ++i) home.tick(owned);
        check(home.state_ == Safehouses::kSaveCheck && home.checkWait_ == 1 && hasDoor() &&
              owned.stats.timesSaved() == saves,
              "post-save checking waits ten frames without saving again or running a cancelled cleanup watch");
        home.tick(owned);
        check(home.state_ == Safehouses::kWatching && doorMarker().inWorld && owned.stats.timesSaved() == saves,
              "leaving the four-unit circle rearms owned setup rather than invoking Save");
        owned.removeBlip(0x7000);
        home.saveCheck(owned);
        check(home.state_ == Safehouses::kMarkerBoundary,
              "a missing owned Location stops the check instead of inventing its position");
        auto old = bytes; old.resize(2032); std::memcpy(old.data(),"CTWSH001",8);
        check(!home.load(old), "an old table without the owned heading offset cannot masquerade as the complete format");

        Game rotated;
        auto changedOffset = bytes;
        const int32_t alongX[2] = {0x1000,0};
        std::memcpy(changedOffset.data()+2032,alongX,sizeof alongX);
        check(rotated.safehouses.load(changedOffset), "a synthetic owned heading offset loads independently of game data");
        rotated.safehouses.active_ = 0; rotated.player.pos[0] = 20*4096;
        rotated.safehouses.setupDoorMarker(rotated);
        check(rotated.blips.back().markerAngle == 16380,
              "owned marker direction uses the extracted local vector, including its X component");

        Game styles;
        const int32_t markerAt[3]{};
        const struct { int style; bool world, radar; } visibility[] = {
            {0,true,true}, {1,false,true}, {2,true,false}, {3,false,false}, {4,true,true}, {-1,true,true}
        };
        for (const auto& sample : visibility) {
            styles.addChevron(markerAt,0xFFFFFFFF,0x7000,180,0,11,sample.style,0x3000);
            check(styles.blips.back().inWorld == sample.world && styles.blips.back().onRadar == sample.radar,
                  "chevron styles control world and radar rendering independently; unsigned styles above three keep defaults");
        }

        Game generic;
        const int32_t zero[3]{};
        std::copy(zero,zero+3,generic.player.pos);
        generic.pickups.addGeneric(zero,0x27,0x7FFF);
        generic.pickups.update(generic);
        check(generic.pickups.list().size() == 1 && generic.pickups.list()[0].state == 1 &&
              generic.pickups.list()[0].timer == 0 && generic.pickups.list()[0].hidden == 1,
              "a generic pickup's collection hides it in state one with no respawn countdown");
    }
};

static void forceGrounding() {
    Player quantized;
    quantized.setHeading(-25024);
    check(quantized.fwd[0] == -2769 && quantized.fwd[1] == -3018,
          "upright heading uses the original shifted sine argument rather than an independently evaluated cosine");
    for (int mode = 0; mode < 6; ++mode) {
        auto game = std::make_unique<Game>();
        CollisionTestAccess::propScene(*game);
        if (mode == 5) CollisionTestAccess::sea(*game);
        Player& player = game->player;
        player.pos[2] = 4096;
        player.playerControlled = false;
        player.collisionProof = mode != 3;
        player.attached = mode == 4;
        PlayerTestAccess::requireFullIntegration(player);
        if (mode < 2) player.forcePedOnGround(mode == 1);
        check(player.pos[2] == 4096, "changing force-ground never performs an immediate position query");
        player.advance(&game->collision,false);
        const int32_t expected = mode == 1 || mode == 2 ? 0 : 4096;
        check(player.pos[2] == expected,
              "default or enabled force-ground snaps only unattached collision-proof full movement to the ground");
    }
    {
        auto game = std::make_unique<Game>();
        CollisionTestAccess::propScene(*game);
        game->player.pos[0] = game->player.pos[1] = 0; // no synthetic sector at the origin
        game->player.pos[2] = 4096;
        game->player.collisionProof = true;
        game->player.playerControlled = false;
        PlayerTestAccess::requireFullIntegration(game->player);
        game->player.advance(&game->collision,false);
        check(game->player.pos[2] == 4096+0x2800,
              "a missing sector preserves GetGround's input probe height, distinct from the loaded sea sentinel");
    }
}

static void sniperProjection() {
    auto game = std::make_unique<Game>();
    std::fill(game->player.pos,game->player.pos+3,0);
    game->player.setHeading(0);
    game->scope.active = true;
    game->scope.pos[0] = game->scope.pos[1] = 0;
    game->scope.pos[2] = 30*4096;
    game->scope.yaw = 0;
    WorldCamera drawn;
    const int32_t edge[3] = {0,14*4096,0};
    game->scope.fov = 0x1555;
    game->viewCamera(drawn); game->updateView();
    check(std::fabs(drawn.fovY-59.996337890625f) < 0.00001f && game->canSee(edge,0.f) && game->view.canSee(edge,0),
          "the unzoomed sniper half-angle yields a sixty-degree drawn field and admits the same world edge to game culling");
    game->scope.zoomPressed = true;
    game->scope.update(*game,0.f,0.f);
    check(game->scope.fov == 0x11C7 && game->scope.zoomed && !game->scope.zoomPressed,
          "a real scope zoom press consumes its toggle and steps the signed half-angle by thirty-eight-e hex");
    game->scope.update(*game,0.f,0.f);
    check(game->scope.fov == 0xE39, "the next zoom frame reaches the exact twenty-degree half-angle bound");
    game->viewCamera(drawn); game->updateView();
    check(std::fabs(drawn.fovY-40.001220703125f) < 0.00001f && !game->canSee(edge,0.f) && !game->view.canSee(edge,0),
          "the zoomed sniper lens narrows both the actual rendered view and fixed-point game culling");
    game->scope.zoomPressed = true;
    game->scope.update(*game,0.f,0.f); game->scope.update(*game,0.f,0.f);
    check(game->scope.fov == 0x1555 && !game->scope.zoomed, "toggling back restores the unzoomed half-angle in two original integer steps");
    game->scope.fov = 0xE39;
    game->seqCamera.active = true;
    game->seqCamera.pitch = 0xC000;
    std::copy(game->scope.pos,game->scope.pos+3,game->seqCamera.eye);
    game->updateView();
    check(game->view.canSee(edge,0), "an active sequence camera takes priority over the sniper lens for game culling");
    game->seqCamera.active = false;
    game->player.dead = true;
    game->updateView();
    CameraView ordinary;
    ordinary.set(game->view.pos,game->view.yaw,game->view.pitch,game->view.width,game->view.height,0x1555);
    check(game->view.tanV == ordinary.tanV, "a death camera keeps its own ordinary lens while a stale sniper state remains active");
}

static void cameraFollowing() {
    struct RestoreFollow {
        bool value = CameraFollowState::enabled();
        ~RestoreFollow() { CameraFollowState::set(value); }
    } restoreFollow;
    const int32_t origin[3]{}, still[3]{}, moved[3] = {40*4096,-20*4096,0};
    CameraFollowState::set(false);
    FollowPedCam frozen;
    frozen.reset(origin,0);
    int32_t before[3], after[3]; frozen.position(before);
    frozen.update(moved,0x4000,still,nullptr,true); frozen.position(after);
    check(std::equal(before,before+3,after) && frozen.yaw == 0,
          "disabled following leaves the ordinary on-foot camera fixed despite a moved target");
    for (bool cutscene : {false,true}) {
        FollowPedCam smooth; smooth.reset(origin,0); smooth.requestSmoothBehind();
        smooth.update(origin,0x4000,still,nullptr,cutscene);
        check(smooth.yaw == (cutscene ? 1638 : 910),
              "a smooth-behind request turns a stationary target while follow is disabled, with the cutscene step limit");
    }
    FollowPedCam threshold; threshold.reset(origin,0); threshold.requestSmoothBehind();
    threshold.update(moved,0xE39,still,nullptr,true);
    threshold.position(after);
    check(threshold.yaw == 0 && std::equal(before,before+3,after),
          "a behind request below the exact heading threshold keeps a disabled camera fixed");
    threshold.requestSmoothBehind(); threshold.update(moved,0xE3A,still,nullptr,true);
    check(threshold.yaw != 0, "the heading threshold itself admits the smooth-behind request");
    FollowPedCam opposite; opposite.reset(origin,0); opposite.requestSmoothBehind();
    opposite.update(origin,(int16_t)0x8000,still,nullptr,true);
    check(opposite.yaw == 60076, "an opposite heading doubles the smooth turn limit and quarters its divisor");
    FollowPedCam walking; walking.reset(origin,0); walking.requestSmoothBehind();
    walking.update(origin,0x4000,still,nullptr,false);
    const uint16_t walkingYaw = walking.yaw;
    walking.update(moved,0x4000,still,nullptr,false);
    walking.update(moved,0x7000,still,nullptr,false);
    check(walking.yaw == walkingYaw, "moving the player cancels a smooth-behind override outside a cutscene");
    FollowPedCam snapshot, control;
    snapshot.reset(origin,0); control.reset(origin,0);
    snapshot.requestSmoothBehind(); control.requestSmoothBehind();
    snapshot.update(origin,0x4000,still,nullptr,true); control.update(origin,0x4000,still,nullptr,true);
    for (int i=0;i<5;++i) {
        snapshot.update(moved,0x4000,still,nullptr,true);
        control.update(origin,0x4000,still,nullptr,true);
    }
    snapshot.position(before); control.position(after);
    check(snapshot.yaw == control.yaw && std::equal(before,before+3,after),
          "a cutscene behind turn retains its original target snapshot while ordinary following is suspended");
    FollowPedCam release; release.reset(origin,0); release.requestSmoothBehind();
    for (int i=0;i<120;++i) release.update(origin,0x4000,still,nullptr,true);
    release.position(before); const uint16_t releasedYaw = release.yaw;
    release.update(moved,0x7000,still,nullptr,true); release.position(after);
    check(release.yaw == releasedYaw && std::equal(before,before+3,after),
          "a completed behind turn releases its override and the disabled camera stays fixed again");
    CameraFollowState::set(true);
    release.update(moved,0x7000,still,nullptr,true); release.position(after);
    check(!std::equal(before,before+3,after), "reenabling following resumes the live camera position spring");

    Vehicle vehicle; vehicle.init(VehicleInfo{},0,origin,0,0);
    FollowCarCam car; car.setBehind(vehicle); car.position(before);
    vehicle.pos[0] = moved[0];
    CameraFollowState::set(false); car.update(vehicle,nullptr); car.position(after);
    check(std::equal(before,before+3,after), "the same follow flag suspends the ordinary vehicle camera");
    CameraFollowState::set(true); car.update(vehicle,nullptr); car.position(after);
    check(!std::equal(before,before+3,after), "the vehicle camera resumes when following is restored");

    Collision empty;
    MinigameCam minigame;
    const int32_t eye[3] = {0,-20*4096,30*4096}, direction[3] = {4096,0,0};
    minigame.start(empty,eye,0,55000,direction,10*4096,origin,true,0);
    minigame.position(before); const int16_t initialFov = minigame.fov();
    CameraFollowState::set(false); minigame.update(origin,nullptr); minigame.position(after);
    check(std::equal(before,before+3,after) && minigame.fov() == initialFov,
          "disabled following also suspends the minigame slide and FOV progression");
    CameraFollowState::set(true); minigame.update(origin,nullptr);
    check(minigame.fov() != initialFov, "restoring following resumes the minigame interpolation");
}

static void stoppingMovement() {
    Player player;
    const int32_t at[3] = {9*4096,-12*4096,3*4096};
    std::copy(at,at+3,player.pos);
    player.vel[0] = 7*4096; player.vel[1] = -11*4096; player.vel[2] = 5*4096;
    player.setHeading(12345);
    const int16_t heading = player.heading();
    player.inWater = player.attached = player.collisionProof = true;
    PlayerTestAccess::gait(player,0,0,false);
    player.deadStop();
    check(!player.vel[0] && !player.vel[1] && !player.vel[2] && std::equal(at,at+3,player.pos),
          "DeadStop clears all three velocity words without changing position");
    check(player.inWater && player.attached && player.collisionProof && !player.onGround() && player.heading() == heading,
          "DeadStop leaves water, attachment, collision, standing and heading state untouched");
    player.advance(nullptr,false);
    check(std::equal(at,at+3,player.pos), "a stopped mover cannot carry stale velocity into its next movement step");
}

static void appHudLayout() {
    struct Element : HudText::Element {
        explicit Element(int height, int align = 0) : height(height), align(align) {}
        int height, align, y = 0;
        void updateDimensions(int& w, int& h, int, bool) override { w=20; h=height; }
        void reposition(int, int py, int, int) override { y=py; }
        void beginCollapse() override {}
        bool hasCollapsed() override { return true; }
        void endCollapse() override {}
        int horizontalAlignment() override { return 0; }
        int verticalAlignment() override { return align; }
        int xCoordWhenNotAligned() override { return 0; }
    } first(11), second(37), explicitTop(19,1);
    HudText::Layout layout({&first,&second,&explicitTop},40);
    int appBottom = SinkingCar{}.hudBottom();
    layout.switchGlobalAlignment(1,4);
    layout.updateAndLayout(false,nullptr,&appBottom);
    layout.updateAndLayout(false,nullptr,&appBottom);
    check(first.y == 0x1AC-48 && second.y == 0x1AC-37 && layout.lastBottomY() == 0x1AC,
          "app-aligned HUD elements stack above the sinking app's recorded bottom edge");
    check(explicitTop.y == 40, "an explicitly aligned element keeps its own position and consumes no app-aligned height");
    appBottom = 500;
    layout.updateAndLayout(false,nullptr,&appBottom);
    check(first.y == 452 && second.y == 463 && layout.lastBottomY() == 500,
          "app alignment reads the current app boundary on each layout pass");
    layout.updateAndLayout(false);
    check(first.y == 40 && second.y == 51 && layout.lastBottomY() == 88,
          "an app-aligned layout falls back to its top margin when no app is running");
}

size_t HudText::HudInfoTestAccess::count(const HudText::Hud& hud) { return hud.info_.list_.size(); }
size_t HudText::HudInfoTestAccess::miscCount(const HudText::Hud& hud) { return hud.misc_.list_.size(); }
const HudText::ScriptText* HudText::HudInfoTestAccess::miscTop(HudText::Hud& hud) { return hud.misc_.top(); }
bool HudText::HudInfoTestAccess::objectivePending(const HudText::Hud& hud) { return hud.objective_.head() != nullptr; }
void HudText::HudInfoTestAccess::run() {
        Hud hud;
        hud.printText(u"first",8,20,0,1,1024);
        hud.printText(u"second",12,30,0x101,3,1024);
        check(hud.info_.list_.size() == 2 && hud.info_.top()->text == u"first",
              "info prints retain their insertion order while both entries are active");
        check(hud.info_.list_.back()->font == 1, "script text stores only the low byte of its font argument");
        hud.update(true);
        check(hud.info_.top()->frames == 1 && hud.info_.list_.back()->frames == 3,
              "paused HUD updates preserve every info-text timer");
        hud.update(false);
        check(hud.info_.list_.size() == 1 && hud.info_.top()->text == u"second" && hud.info_.top()->frames == 2,
              "info texts expire independently rather than waiting behind the head's lifetime");
        hud.printText(u"indefinite",0,0,0,0,1024);
        hud.update(false); hud.update(false);
        check(hud.info_.list_.size() == 1 && hud.info_.top()->text == u"indefinite" &&
              hud.info_.top()->total == 0 && hud.info_.top()->frames == 65534,
              "zero-duration info survives with the original wrapping sixteen-bit countdown");
        auto banner = std::make_unique<ScriptText>();
        banner->init(u"banner",0,0,10,0,false,false);
        hud.winLose_.add(std::move(banner),false);
        hud.clearAllPrintTexts();
        check(hud.info_.list_.empty() && hud.winLose_.top() && hud.winLose_.top()->text == u"banner",
              "ClearAllPrintTexts clears info text without removing the win/lose queue");
        Hud objectives;
        objectives.displayObjective(u"first objective",1000,true);
        objectives.displayObjective(u"later objective",1000,false);
        objectives.objective_.head()->keep = true;
        objectives.deleteCurrentObjective();
        check(objectives.objective_.head() && objectives.objective_.head()->text == u"later objective",
              "deleting an objective without a current entry plucks only the queue head, including a kept entry");
        int width=0,height=0;
        for (int i=0;i<30 && !objectives.objective_.current();++i)
            objectives.objective_.updateDimensions(width,height,0,false);
        check(objectives.objective_.current() != nullptr, "a synthetic objective becomes current without game fonts");
        if (auto* current = objectives.objective_.current()) {
            current->keep = true;
            objectives.deleteCurrentObjective();
            check(current->frames == 1 && current->keep,
                  "deleting the current objective expires its timer without changing its keep flag");
        }
        Hud collapsing;
        collapsing.displayObjective(u"queued",1000,true);
        collapsing.objective_.beginCollapse();
        collapsing.deleteCurrentObjective();
        check(collapsing.objective_.head() && collapsing.objective_.head()->text == u"queued",
              "objective deletion preserves a pending queue head during collapse");
        Hud empty;
        empty.deleteCurrentObjective();
        check(!empty.objective_.current() && !empty.objective_.head(), "deleting an absent objective has no effect");
        GameText::Fonts().textScale = 2.f;
        hud.printZoneText(u"zone",8,133,0,210,1024,1.5f);
        check(hud.info_.top()->ortho == 0x20 && hud.info_.top()->frames == 210 && GameText::Fonts().textScale == 1.f,
              "zone info captures its separate projection and restores the global text scale after printing");
        hud.clearAllPrintTexts();
        std::weak_ptr<Sprite> retained;
        {
            ScriptText owned;
            owned.sprite = AddImage(nullptr);
            retained = owned.sprite;
        }
        check(retained.expired(), "destroying script text also releases its sprite from the retained render list");
        for (const auto& size : {std::pair<int,int>{1024,768}, {1920,1080}, {800,1000}}) {
            float matrix[16];
            ZoneTextProjection(size.first,size.second,matrix);
            const float pixelX = matrix[0]*(size.first*0.5f), pixelY = matrix[5]*(size.second*0.5f);
            const float scale = size.first/1024.f;
            check(std::abs(pixelX-scale) < 0.00001f && std::abs(pixelY-scale) < 0.00001f,
                  "zone projection scales both screen axes uniformly from the actual screen width");
            check(std::abs(matrix[0]*512+matrix[12]) < 0.00001f &&
                  std::abs(matrix[5]*384+matrix[13]) < 0.00001f && matrix[10] == -2.f && matrix[15] == 1.f,
                  "zone projection preserves the HUD centre and original depth matrix");
        }
}

void HudText::HudInfoTestAccess::missionTitle() {   // HUDText::SetMissionTitle and UpdateText's fade
    Hud hud;
    hud.setMissionTitle(u"THE WAGES OF HSIN", 0x3B1);
    ScriptText* t = hud.missionName_.top();
    check(t && hud.isMissionTitleDisplayed() && t->font == 5 && t->frames == 0xF0 && t->ortho == 0x20 &&
          (t->x == 8 || t->x == 0x1C) && (t->y == 0x85 || t->y == 0x90),
          "a mission title is a 240-frame font 5 text at the top left, in the zone-text projection");
    auto sprite = AddImage(nullptr);
    sprite->shadow = AddImage(nullptr);
    t->sprite = sprite;
    hud.update(false);
    check(sprite->alpha == 0.f && sprite->shadow->alpha == 0.f && hud.titleFade_ == 1,
          "the title starts invisible, its shadow with it");
    hud.update(true);
    check(sprite->alpha == 0.f && t->frames == 0xEF, "a paused HUD neither fades nor ages it");
    int in = 0;
    while (hud.titleFade_ == 1 && in < 100) { hud.update(false); ++in; }
    check(in == 51 && sprite->alpha == 1.f, "it comes in by 0.02 a frame (51 float steps)");
    int out = 0;
    while (hud.titleFade_ == 2 && out < 200) { hud.update(false); ++out; }
    check(out == 101 && sprite->alpha == 0.f && hud.isMissionTitleDisplayed(), "and goes out by 0.01, still queued");
    while (hud.isMissionTitleDisplayed() && out < 400) { hud.update(false); ++out; }
    check(!hud.isMissionTitleDisplayed() && out == 0xF0 - 1 - 51, "the queue drops it after its 240 frames");
    hud.setMissionTitle(u"centred", 0x337);
    check(hud.missionName_.top()->x == 0x200 - (int16_t)hud.missionName_.top()->width / 2 || !GameText::Fonts().ok(),
          "ids 0x336, 0x337, 0x338 and 0x34A are centred by their width");
    hud.removeMissionTitle();
    check(!hud.isMissionTitleDisplayed(), "HUDText::RemoveMissionTitle clears the queue");
}

void HudText::HudInfoTestAccess::miscRegression() {
    Hud hud;
    const auto add = [&](const std::u16string& text, uint32_t width, uint32_t divisor) {
        hud.addMiscText(std::make_unique<ScriptText>(),text,width,divisor);
    };
    GameText::Fonts().textScale = 2.f;
    add(u"first",1024,768);
    auto* first = hud.misc_.top();
    check(first && first->x == 20 && first->y == 720 && first->font == 5 && first->frames == 100 &&
          first->total == 100 && first->ortho == 8 && !first->centred && !first->flashing,
          "misc captions initialize the original coordinates, font, duration and ordinary projection");
    auto shown = AddImage(nullptr);
    shown->shadow = AddImage(nullptr);
    first->sprite = shown;
    hud.updateMisc(false,0.5f,0); hud.updateMisc(false,0.5f,1);
    check(first->frames == 100 && !shown->visible && !shown->shadow->visible,
          "stationary or incoming widescreen bars hide the caption and its shadow without aging the queue");
    hud.updateMisc(true,0.5f,-1);
    check(first->frames == 100 && shown->visible && shown->shadow->visible,
          "outgoing bars show captions immediately while a paused update preserves their timers");
    hud.updateMisc(false,0.5f,-1);
    check(first->frames == 99, "outgoing bars allow caption aging even while their amount is positive");
    add(u"second",1280,720);
    check(hud.misc_.list_.size() == 2 && hud.misc_.top()->text == u"second" && hud.misc_.top()->x == -150 && !first->sprite,
          "a new misc caption interrupts the old sprite and retains its queued node at the widescreen-adjusted position");
    hud.updateMisc(false,0.f,0);
    check(hud.misc_.top()->frames == 99 && first->frames == 98,
          "visible misc updates age every node rather than granting a hidden predecessor another full lifetime");
    hud.displayMisc(u"suppressed",true);
    check(hud.misc_.list_.size() == 2 && hud.misc_.top()->text == u"second" && hud.misc_.top()->frames == 99,
          "extra colours reject a new caption without clearing or refreshing the existing queue");
    hud.printText(u"independent info",0,0,0,100,1024);
    hud.clearAllPrintTexts();
    check(hud.info_.list_.empty() && hud.misc_.list_.size() == 2,
          "clearing script info leaves the miscellaneous caption queue intact");
    add(u"small",1,1);
    check(hud.misc_.top()->x == 148, "misc X retains the signed negative-excess correction before its arithmetic shift");
    add(u"zero second height",1,0);
    check(hud.misc_.top()->x == 532, "a zero effective second height retains ARM unsigned-division-by-zero result zero");
    add(u"wrapped width",UINT32_MAX,1);
    check(hud.misc_.top()->x == 916 && GameText::Fonts().textScale == 2.f,
          "misc position retains unsigned width overflow without changing the current text scale");
    GameText::Fonts().textScale = 1.f;
    Hud lifetime;
    lifetime.displayMisc(u"ordinary caller",false);
    for (int i=0;i<99;++i) lifetime.updateMisc(false,0.f,0);
    check(lifetime.misc_.top() && lifetime.misc_.top()->frames == 1,
          "a caption survives ninety-nine visible unpaused updates through the real OS-query display path");
    lifetime.updateMisc(false,0.f,0);
    check(!lifetime.misc_.top(), "the one-hundredth visible update removes the caption and its sprite");
}

static void globalFaderFrames() {
    auto step = [](Game& game) {   // a frame: cGame::Process (the waits: cEventManager::Process), then cGame::Render (the fades)
        ++gEventManager().frameCounter;
        gEventManager().process();
        game.globalFader.tick();
        game.screenFade.tick();
        game.secondaryFade.tick();
    };
    {
        auto game = std::make_unique<Game>();
        game->money = 0;
        game->hudText.displayObjective(u"obsolete",1000,true);
        game->hudText.printText(u"old info",0,0,0,0,1024);
        int frame = 0;
        std::vector<int> events;
        game->globalFader.init(*game,[&] {
            check(!HudText::HudInfoTestAccess::objectivePending(game->hudText) &&
                  HudText::HudInfoTestAccess::count(game->hudText) == 0,
                  "the global fader clears objective and info queues before its setup callback");
            game->money = 111; events.push_back(frame);
        },[&] { game->money = 222; events.push_back(frame); },true,true,15);
        game->globalFader.setWhenFadedIn([&] { game->money = 333; events.push_back(frame); });
        auto advance = [&] { ++frame; step(*game); };
        for (int i=0;i<15;++i) advance();
        check(game->screenFade.fullyFaded() && game->secondaryFade.fullyFaded() && game->money == 0 && events.empty(),
              "both global fades reach black before the independent sixteen-frame setup callback");
        advance();
        check(game->money == 111 && events == std::vector<int>{16}, "global setup runs on frame sixteen");
        for (int i=0;i<14;++i) advance();
        check(game->money == 111, "the setup wait retains all fifteen subsequent frames");
        advance();
        check(game->money == 222 && events == std::vector<int>({16,31}), "the finished callback runs after the setup wait");
        for (int i=0;i<14;++i) advance();
        check(game->screenFade.fullyFaded() && game->secondaryFade.fullyFaded(), "the extra fade-in delay lasts fifteen frames");
        advance();
        check(!game->screenFade.fullyFaded() && !game->secondaryFade.fullyFaded(), "global fade-in begins on frame forty-six");
        while (frame<61) advance();
        check(game->screenFade.level() == 0 && game->secondaryFade.level() == 0 && game->money == 222,
              "numeric fade-in completion cannot invoke the fader's final callback early");
        advance();
        check(game->money == 333 && events == std::vector<int>({16,31,62}), "the retained final callback runs on frame sixty-two");
    }
    for (int wait : {-5,0}) {
        auto game = std::make_unique<Game>();
        game->screenFade.toBlack(1); game->screenFade.tick();
        game->money = 0;
        game->globalFader.init(*game,[&] { game->money=1; },[&] { game->money=2; },false,false,wait);
        game->globalFader.setWhenFadedIn([&] { game->money=3; });
        check(game->money == 1 && game->secondaryFade.level() == 0,
              "an already-black primary skips initial fading without forcing the secondary screen black");
        step(*game);
        check(game->money == 2, "zero and negative setup waits clamp to a real subsequent one-frame timer");
        for (int i=0;i<16;++i) step(*game);
        check(game->money == 3, "the final callback still uses its sixteen-frame camera timer when the extra delay is disabled");
    }
    {
        auto game = std::make_unique<Game>();
        int completed=0;
        game->globalFader.init(*game,[]{},[]{},false,false,1);
        game->globalFader.setWhenFadedIn([&] { ++completed; });
        for (int i=0;i<33;++i) step(*game);
        check(completed == 1 && game->screenFade.level() == 0 && game->secondaryFade.fullyFaded(),
              "the secondary flag affects fade-in only; the initial global fade still blackens both screens");
    }
    {
        auto game = std::make_unique<Game>();
        game->screenFade.toBlack(1); game->screenFade.tick();
        game->secondaryFade.toBlack(1); game->secondaryFade.tick();
        int completed=0;
        game->globalFader.init(*game,[]{},[&] { game->screenFade.fade(32,1); game->screenFade.tick(); },true,false,1);
        game->globalFader.setWhenFadedIn([&] { ++completed; });
        step(*game);
        check(completed == 1 && game->screenFade.level() == 0x20000 && game->secondaryFade.fullyFaded(),
              "unsigned brightness above fifteen skips final fading, including negative signed brightness");
    }
    {
        auto game = std::make_unique<Game>();
        int obsolete=0, current=0, completed=0;
        game->globalFader.init(*game,[&] { ++obsolete; },[&] { ++obsolete; },true,true,15);
        game->globalFader.setWhenFadedIn([&] { ++completed; });
        for (int i=0;i<5;++i) step(*game);
        game->globalFader.init(*game,[&] { ++current; },[&] { ++current; },true,false,1);
        for (int i=0;i<33;++i) step(*game);
        check(obsolete == 0 && current == 2 && completed == 1,
              "reinitializing the shared fader cancels old timers and retains the final callback");
    }
    {
        auto game = std::make_unique<Game>();
        game->money = 0;
        game->hudText.printText(u"queued",0,0,0,0,1024);
        {
            ScriptCallbackOwner external;
            game->globalFader.init(*game,external.bind([&] { game->money=1; }),
                                  external.bind([&] { game->money=2; }),true,true,1);
        }
        int completed=0;
        game->globalFader.setWhenFadedIn([&] { ++completed; });
        for (int i=0;i<48;++i) step(*game);
        check(game->money == 0 && completed == 1 && HudText::HudInfoTestAccess::count(game->hudText) == 0 &&
              game->screenFade.level() == 0 && game->secondaryFade.level() == 0,
              "destroying external script callbacks does not cancel the independent fader's HUD clears or fades");
    }
    {
        auto game = std::make_unique<Game>();
        game->screenFade.toBlack(1); game->screenFade.tick();
        int nestedSetup=0, nestedFinished=0, obsoleteFinished=0;
        game->globalFader.init(*game,[&] {
            game->screenFade.in(1); game->screenFade.tick();
            game->globalFader.init(*game,[&] { ++nestedSetup; },[&] { ++nestedFinished; },true,false,2);
        },[&] { ++obsoleteFinished; },true,true,100);
        step(*game); step(*game);
        check(nestedSetup == 0 && nestedFinished == 1 && obsoleteFinished == 0,
              "reentrant initialization preserves the original outer wait's read of the newly stored frame count");
    }
}

static void scriptCallbackLifetime() {
    int calls = 0;
    std::function<void()> retained;
    {
        ScriptProcess script;
        retained = script.callback([&] { ++calls; });
        auto copy = retained;
        retained(); copy();
        check(calls == 2, "retained script callbacks may dispatch repeatedly before invalidation");
        script.stop(); retained(); copy();
        check(calls == 2, "Stop invalidates every copy of an external callback");
        retained = script.callback([&] { ++calls; });
        retained();
        check(calls == 3, "callbacks created after Stop use a fresh live target");
    }
    retained();
    check(calls == 3, "script destruction invalidates external callbacks without retaining the script");
    ScriptProcess process;
    EventManager& events = gEventManager();
    auto frame = [&events] { ++events.frameCounter; events.process(); };   // cGame::Process
    process.wait(1,[&] { ++calls; process.stop(); process.wait(1,[&] { calls += 10; }); });
    process.wait(1,[&] { calls += 100; });
    frame();
    check(calls == 4, "Stop during dispatch invalidates other due callbacks while retaining newly scheduled work");
    frame();
    check(calls == 14, "a new callback generation starts on the following tick");
    // TimerImpl::Wait through the event manager: due on the frame the counter reaches, never earlier; Stop drops it
    process.wait(3, [&] { calls += 1000; });
    frame(); frame();
    check(calls == 14, "a three frame wait is not delivered before the third frame");
    frame();
    check(calls == 1014, "a three frame wait is delivered on the third frame");
    process.wait(2, [&] { calls += 10000; });
    frame();
    process.stop();
    frame();
    check(calls == 1014, "a wait stopped before it falls due is never delivered");
}

// cKEN_A01 after the sinking car: PlayerSurfaces (Failed when drowned; the controls stay off for the 10 frames to
// CallPlayLeavingCarSequence), EscapeCarComplete, GetToShore, LeftWater / BackInWater / OutOfWaterInHalo and the
// SetDefaultCallbacks watch on the player's death
static void kenA01Escape() {
    EventManager& events = gEventManager();
    auto frame = [&events](Mission& m, Game& g) { g.script.process(g); ++events.frameCounter; events.process(); m.tick(g); };   // cGame::Process
    auto shore = [](const RadarBlip& b) { return b.marker == 1; };   // GetToShore's Marker
    auto facing = [](int16_t heading, int degrees) { return std::abs((int)(int16_t)(heading - degrees * 0xB6)) < 0x200; };
    {   // drowned: PlayerSurfaces faces 90 degrees and Failed ends the mission and releases the forced weather
        Game g;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        g.weather.forced = 0;
        g.player.dead = true;
        g.cutscene = true;
        Mission_KenA01Enter(*m, g, KenA01Entry::PlayerSurfaces);
        check(m->finished() && g.weather.forced == 8 && !g.cutscene && facing(g.player.heading(), 0x5A),
              "drowning in the sinking car fails the mission, releases the weather and ends the cutscene");
    }
    {   // alive: facing 135 degrees, no controls for ten frames, then EscapeCarComplete and (30 frames on) GetToShore
        Game g;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        g.cutscene = true;
        g.player.inWater = true;   // (he surfaces in the water: GetToShore's WhenOutOfWater has nothing to report yet)
        TheSound().splashActive = false;
        Mission_KenA01Enter(*m, g, KenA01Entry::PlayerSurfaces);
        check(facing(g.player.heading(), 0x87) && !m->finished(), "surfacing turns Huang to face 135 degrees");
        for (int i = 0; i < 9; ++i) frame(*m, g);
        check(g.cutscene && !TheSound().splashActive, "the controls stay off until CallPlayLeavingCarSequence");
        frame(*m, g);
        check(!g.cutscene && TheSound().splashActive, "EscapeCarComplete gives the controls back and turns the splash sound on");
        bool shoreBlip = false;
        for (int i = 0; i < 29; ++i) frame(*m, g);
        for (const RadarBlip& b : g.blips) shoreBlip |= shore(b);
        check(!shoreBlip, "GetToShore is thirty frames after EscapeCarComplete");
        frame(*m, g);
        for (const RadarBlip& b : g.blips) shoreBlip |= shore(b);
        check(shoreBlip && !m->finished(), "GetToShore marks the jetty's circle");
        g.player.inWater = false;
        frame(*m, g);   // (out of the water: LeftWater's state change re-arms the watch while he is alive)
        g.player.dead = true;
        frame(*m, g);
        check(m->finished(), "the player's death after a state change is PlayerDead: Failed");
    }
    {   // on foot: out of the water is LeftWater: the shore's marker goes and the cutscene starts
        Game g;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        g.player.inWater = true;
        Mission_KenA01Enter(*m, g, KenA01Entry::GetToShore);
        auto blip = [&] { for (const RadarBlip& b : g.blips) if (shore(b)) return true; return false; };
        frame(*m, g);
        check(blip() && !g.cutscene, "swimming keeps the shore's marker and the controls");
        g.player.inWater = false;
        frame(*m, g);
        check(!blip() && g.cutscene && g.scriptCutscene,
              "climbing out on foot (LeftWater) removes the marker and starts the cutscene");
    }
    {   // in a vehicle: out of the water waits for the water again (BackInWater) or for the circle (OutOfWaterInHalo)
        Game g;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        g.cars.emplace_back();
        g.cars[0].pos[0] = g.cars[0].pos[1] = g.cars[0].pos[2] = 0;
        g.playerCar = 0;
        g.player.inWater = true;
        Mission_KenA01Enter(*m, g, KenA01Entry::GetToShore);
        auto blip = [&] { for (const RadarBlip& b : g.blips) if (shore(b)) return true; return false; };
        frame(*m, g);
        g.player.inWater = false;
        frame(*m, g);
        frame(*m, g);
        check(blip() && !g.cutscene, "out of the water in a vehicle outside the circle does nothing yet");
        g.player.inWater = true;
        frame(*m, g);
        g.player.inWater = false;
        frame(*m, g);
        frame(*m, g);
        check(blip() && !g.cutscene, "BackInWater watches for the way out of the water again");
        g.cars[0].pos[0] = -1260503;
        g.cars[0].pos[1] = -164044;
        frame(*m, g);
        check(!blip() && g.cutscene, "entering the circle in a vehicle (OutOfWaterInHalo) plays the leaving-water sequence");
    }
}

// cKEN_A01's FindACar family on cCarToSteal: IsPlayerNear (80 units), AlarmGoneOff (CheckForHotwiring then goes
// straight to GetToKennys) and Cleanup (the car dying), seen in the radar markers and the player's hotwire listener
static void kenA01CarToSteal() {
    EventManager& events = gEventManager();
    events.init();
    auto blip = [](Game& g, int id) { for (const RadarBlip& b : g.blips) if (id == 1 ? b.onEntity != 0 : b.id == id) return true; return false; };   // 1: the car's Marker
    auto setUp = [](Game& g, int playerUnits) {
        g.cars.emplace_back();
        g.cars[0].uid = 7;
        g.cars[0].setHotWireMode(1);
        g.player.pos[0] = playerUnits * 4096;
        g.player.pos[1] = g.player.pos[2] = 0;
    };
    auto frame = [&](Mission& m, Game& g) { ++events.frameCounter; events.process(); m.tick(g); };
    {   // within 80 units: the car is marked; getting in is FindACarComplete, then CheckForHotwiring waits on the outcome
        Game g;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        setUp(g, 79);
        Mission_KenA01Enter(*m, g, KenA01Entry::FindACar);
        check(blip(g, 1) && !blip(g, 2) && g.suppressHotwireTimer, "FindACar marks the car within 80 units of the player");
        g.playerCar = 0;
        frame(*m, g);
        check(!blip(g, 1) && !blip(g, 2) && g.onHotwire, "in the car to steal: its marker goes and the hotwire outcome is awaited");
        g.onHotwire(true);
        check(blip(g, 2) && !g.onHotwire && !g.suppressHotwireTimer, "a hotwired car is HotwiringComplete: GetToKennys");
    }
    {   // beyond 80 units: IsPlayerNear is false and FindACar is FindACarComplete at once, on foot GetToKennys
        Game g;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        setUp(g, 81);
        Mission_KenA01Enter(*m, g, KenA01Entry::FindACar);
        check(!blip(g, 1) && blip(g, 2), "a player further than 80 units from the car goes straight on to Kenny's");
    }
    {   // the alarm going off (AlarmGoneOff, queued by the event manager) skips the hotwire watch
        Game g;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        setUp(g, 10);
        Mission_KenA01Enter(*m, g, KenA01Entry::FindACar);
        g.cars[0].tryToTriggerAlarm(true);
        frame(*m, g);
        g.playerCar = 0;
        frame(*m, g);
        check(blip(g, 2) && !g.onHotwire, "after the alarm CheckForHotwiring is GetToKennys");
    }
    {   // a failed hotwire is FindACar again; the second time in the car is no hotwire watch (+0x28D2)
        Game g;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        setUp(g, 10);
        Mission_KenA01Enter(*m, g, KenA01Entry::FindACar);
        g.playerCar = 0;
        frame(*m, g);
        check(g.onHotwire && !blip(g, 1), "the first time in the car it waits for the hotwire");
        g.onHotwire(false);
        check(blip(g, 1) && !blip(g, 2) && !g.onHotwire, "HotwiringFailed is FindACar: the car is marked again");
        g.playerCar = 0;
        frame(*m, g);
        check(blip(g, 2) && !g.onHotwire, "after a failed hotwire the car is no longer one to hotwire");
    }
    {   // the car dying (WhenDead): Cleanup, and FindACarComplete for a player on foot
        Game g;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        setUp(g, 10);
        Mission_KenA01Enter(*m, g, KenA01Entry::FindACar);
        g.cars[0].setReplicatedHealth(0, true);
        frame(*m, g);
        check(!blip(g, 1) && blip(g, 2), "the car to steal dying sends the player on to Kenny's");
    }
}

// cKenA01Intro's ending: SequenceEnd -> DoFadeOutBeforeEnd -> FadedOutBeforeEnd -> End at once (the screen fades to
// black in no frames, the scene's cutscene is over), then DonePortIntro (SetState: the death watch of
// SetDefaultCallbacks is armed) or, after a skip with B, StartIntro directly (it is not)
static void kenA01PortIntroEnd() {
    EventManager& events = gEventManager();
    auto frame = [&events](Mission& m, Game& g) { ++events.frameCounter; events.process(); m.tick(g); };
    {
        Game g;
        g.startupScreens = false;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        g.cutscene = false;
        Mission_KenA01Enter(*m, g, KenA01Entry::PortIntroEnd);
        check(g.screenFade.fading() && g.cutscene, "the port intro's end fades the screen out and starts the movie's cutscene");
        g.player.dead = true;
        frame(*m, g);
        check(m->finished(), "DonePortIntro is SetState: the player's death then fails the mission");
    }
    {
        Game g;
        g.startupScreens = false;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        Mission_KenA01Enter(*m, g, KenA01Entry::PortIntroEndSkipped);
        check(g.screenFade.fading() && g.cutscene, "a skip with B fades out and starts the movie as well");
        g.player.dead = true;
        frame(*m, g);
        check(!m->finished(), "a skip with B reaches StartIntro without SetDefaultCallbacks");
    }
    for (bool skipped : {false, true}) {   // cPlaneLand::End, IntroEndFinished and Finish
        Game g;
        g.startupScreens = false;
        std::unique_ptr<Mission> m = Mission_Create("kena01");
        g.scriptProps.push_back({1, 8, {0, 0, 0}, 0, 0});   // (the landing plane)
        g.screenFade.toBlack(1);
        g.screenFade.tick();
        Mission_KenA01Enter(*m, g, skipped ? KenA01Entry::LandingEndSkipped : KenA01Entry::LandingEnd);
        check(g.scriptProps.empty(), "the landing's end takes the plane away at once on a black screen");
        g.player.dead = true;
        frame(*m, g);
        check(m->finished() == !skipped,
              skipped ? "a skip of everything goes to StartIntro, which sets no default callbacks"
                      : "DoneLandingIntro is SetState(WaitAfterLanding): the player's death then fails the mission");
    }
}

int main() {
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    check(Audio_Init() && Audio_Init(), "audio initialization is idempotent");
    std::vector<unsigned char> source(4096, 140);
    int voice = Audio_SfxPlay(source.data(), (unsigned)source.size(), 22050, 1, 0, true);
    source.clear(); source.shrink_to_fit(); SDL_Delay(60);
    check(voice && Audio_SfxPlaying(voice), "sound voices survive source-bank memory replacement");
    Audio_SfxStop(voice);
    check(!Audio_SfxPlaying(voice), "stopping a voice removes playback");
    Audio_SetSfxPaused(true);
    source.assign(2205, 140);
    voice = Audio_SfxPlay(source.data(), (unsigned)source.size(), 22050, 1, 0, false);
    const int hudVoice = Audio_HudSfxPlay(source.data(), (unsigned)source.size(), 22050, 1);
    SDL_Delay(180);
    check(voice && Audio_SfxPlaying(voice), "paused sound effects do not advance or finish while browsing radio");
    check(hudVoice && !Audio_SfxPlaying(hudVoice), "HUD clicks play and finish while world sound effects remain paused");
    Audio_SetSfxPaused(false);
    for (int i = 0; i < 50 && Audio_SfxPlaying(voice); ++i) SDL_Delay(20);
    check(!Audio_SfxPlaying(voice), "resumed sound effect finishes normally");
    hotwireIntro();
    HotWiringTestAccess::run();
    HotWiringTestAccess::runMedium();
    kenA01Escape();
    kenA01CarToSteal();
    kenA01PortIntroEnd();
    radarBlips();
    scriptCallbackLifetime();
    forceGrounding();
    cameraFollowing();
    sniperProjection();
    stoppingMovement();
    appHudLayout();
    HudText::HudInfoTestAccess::run();
    HudText::HudInfoTestAccess::miscRegression();
    HudText::HudInfoTestAccess::missionTitle();
    NavigationTestAccess::run();
    globalFaderFrames();
    completionPercentages();
    InteriorTestAccess::run(); GarageTestAccess::run(); ScriptGarageTestAccess::run(); ScreenFadeTestAccess::run(); DoorTestAccess::run(); SafehouseTestAccess::run(); playerFrameIntegration(); vehicleEntry();
    PlayerTestAccess::fightIdle(); SoundTestAccess::run(); CollisionTestAccess::run(); CollisionTestAccess::cameraTests(); CollisionTestAccess::minigameCamTests(); PropTestAccess::run(); PropDynamicsTestAccess::run();
    farDistance(); networkGoTo(); slats(); garbage(); VehicleTestAccess::flaps(); VehicleTestAccess::alarm(); VehicleTestAccess::lockedDoors(); VehicleTestAccess::burnouts(); VehicleTestAccess::directControl(); saveGames(); gpsRoutes(); sinkingCarHelp(); straightLineDriving(); VehicleTestAccess::knockOff(); VehicleTestAccess::debris(); WaterTestAccess::run(); randomStreams(); explosionsAndShake(); fireAndCamera(); RadioTestAccess::run();
    Audio_Shutdown();
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
