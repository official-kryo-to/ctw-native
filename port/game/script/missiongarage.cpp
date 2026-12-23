// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/missiongarage.h"
#include "camerafollow.h"
#include "game.h"
#include "script/vehicle.h"
#include "script/world.h"

namespace script {

// GarageHandler for a mission garage.
// Not ported: the handler of the other types (GarageHandler::SetupForSafeHouseGarage's stored cars, and the bomb and spray
// shops' states): the port's safehouse garages and Pay 'n' Sprays do not go through a handler.
struct MissionGarages::Handler {
    Handler(Game& game, int garage) : g(game), door(garage) {
        int32_t half[3];
        g.garages.frontArea(door, centre, half);
        front.SetToRectangularArea(g, centre, half);
        g.garages.insideArea(door, inside_, half);
        inside.SetToRectangularArea(g, inside_, half);
        heading = (int)((((uint32_t)(uint16_t)g.garages.heading(door) >> 1) * 0x2D03u) >> 20);   // Garage::GetHeading
    }

    Game& g;
    int door;                  // +0x140, among Garages
    int heading = 0;           // degrees
    int32_t centre[3], inside_[3];
    Area front, inside;
    ScriptProcess process;
    CallBack done, closing;    // +0x100, +0x110
    Vehicle vehicle;           // +0x130: the one car the script takes
    bool cutscene = false;     // +0x17E
    bool open = false;         // +0x17F
    bool soundPlayed = false;  // +0x17D: the door has had its sound, opening or closing, since this was last cleared

    ::Vehicle* car() const { return g.playerCar >= 0 ? &g.cars[g.playerCar] : nullptr; }
    static void run(const CallBack& cb) { const CallBack f = cb; if (f.valid()) f.fn(); }
    void setState(void (Handler::*state)()) { process.stop(); (this->*state)(); }
    void wait(int frames, void (Handler::*state)()) { process.wait(frames, [this, state] { (this->*state)(); }); }
    CallBack call(void (Handler::*state)()) { return process.call([this, state] { (this->*state)(); }); }

    // GarageHandler::PlayerOpenSFX, then Garage::Open or Garage::Close
    void moveDoor(bool up) {
        if (!soundPlayed) g.garages.playOpenClose(door, up);
        soundPlayed = true;
        if (up) g.garages.open(door);
        else g.garages.close(door);
    }

    // GarageHandler::GetInsidePosOfGarage and GetFrontPosToRunTo: five units on from the inside, five back from the front
    void along(const int32_t from[3], int32_t units, int32_t out[3]) const {
        const int32_t local[3] = {0, units, 0}, zero[3] = {0, 0, 0};
        int32_t off[3];
        DoorProp(zero, heading, 0, 0, 0).offsetInWorld(local, off);
        for (int k = 0; k < 3; ++k) out[k] = (int32_t)((uint32_t)from[k] + (uint32_t)off[k]);
    }
    // GarageHandler::IsCarForward: the point deep inside is ahead of the car
    bool carForward(const ::Vehicle& c) const {
        int32_t to[3];
        along(inside_, 5 << 12, to);
        int64_t dot = 0;
        for (int k = 0; k < 3; ++k) dot += (int64_t)c.fwd[k] * (int32_t)((uint32_t)to[k] - (uint32_t)c.pos[k]);
        return !(dot & 0x80000000000LL);
    }

    // GarageHandler::InitGarageCam. A cutscene of somebody else's is left alone.
    // Not ported: CameraImpl::RestoreCamera(30, true, the garage's heading, false) (the car's camera stays as it was instead
    // of turning to the garage first)
    // Not ported: PDAImpl::SetControl (the port's PDA keys stay live)
    void garageCam(bool on) {
        if (g.cutscene && !cutscene) return;
        if (on) {
            g.cutscene = g.scriptCutscene = true;   // CameraImpl::SetCutsceneRunning; the player's controls go with it
            g.widescreen.set(true);
            CameraFollowState::set(false);
            cutscene = true;
        } else if (cutscene) {
            g.scriptCutscene = false;
            g.cutscene = g.sequence != nullptr;
            g.widescreen.set(false);
            ScriptPlayer{g}.MakeSafeForCutscene(false);
            CameraFollowState::set(true);
            cutscene = false;
        }
    }

    // GarageHandler::SetupInitialStuff
    void setupInitialStuff() {
        process.stop();
        garageCam(false);
        soundPlayed = false;
        setupClosedGarage();
    }

    // GarageHandler::SetupClosedGarage: shut, waiting for him in front. (The 10 frame wait it starts when he is inside is
    // dropped by the state it goes on to, here as there.)
    // Not ported: WorldImpl::SuspendOJs, here and wherever the handler gives the odd jobs back or holds them (no odd jobs)
    void setupClosedGarage() {
        process.stop();
        g.exitCarDisabled = false;
        if (::Vehicle* c = car()) c->autoLevel = false;
        if (inside.Contains(g, EntityRef::player())) {
            const Garages::State s = g.garages.state(door);
            if (s == Garages::kShut || s == Garages::kClosing) g.garages.open(door);
        }
        if (g.garages.state(door) != Garages::kShut) {
            moveDoor(false);
            soundPlayed = false;
        }
        setState(&Handler::inFrontOfGarage);
    }

    // GarageHandler::Special_InFrontOfGarage
    void inFrontOfGarage() {
        process.stop();
        if (front.Contains(g, EntityRef::player())) openDoor();
        else WhenEnters(g, EntityRef::player(), front, call(&Handler::openDoor));
    }

    // GarageHandler::IsTooBigForGarage
    static bool tooBig(int id) { return ((unsigned)id <= 0x38 && (0x1F00502040884C0ULL >> id & 1)) || id == 0x64; }

    // GarageHandler::Special_OpenDoor (Special_CheckForGarageInvalidate for type 3: on foot, or too big a car)
    void openDoor() {
        process.stop();
        ::Vehicle* c = car();
        if (!c || tooBig(c->infoId)) {
            if (c) HUD(g).DisplayObjective(0x72, 0xD2, true);
            wait(10, &Handler::setupInitialStuff);
            return;
        }
        g.exitCarDisabled = true;
        c->autoLevel = true;
        if (g.garages.state(door) != Garages::kOpen) {
            moveDoor(true);
            wait(5, &Handler::openDoor);
            return;
        }
        if (inside.Contains(g, EntityRef::player())) insideGarage();
        else WhenEnters(g, EntityRef::player(), inside, call(&Handler::insideGarage));
        if (front.Contains(g, EntityRef::player())) WhenFullyOutside(g, EntityRef::player(), front, call(&Handler::setupClosedGarage));
        else setupClosedGarage();
    }

    void setProperties(::Vehicle& c, int id) {
        if ((size_t)id < g.vehicleInfos.size()) c.setProperties(g.vehicleInfos[id], id);
    }

    // GarageHandler::Special_InsideGarage
    // Not ported: Vehicle::EnableSmoke (the port's exhausts have no switch) and the mission restarter's Stop (no restarter)
    void insideGarage() {
        process.stop();
        garageCam(true);
        if (::Vehicle* c = car()) setProperties(*c, 0xD);
        run(closing);
        if (car()) driveIn();
        else setState(&Handler::invalidate);
    }

    // GarageHandler::DriveIntoGarageHelper, on to GarageHandler::Special_InsideGarage_Delay
    void driveIn() {
        ::Vehicle& c = *car();
        if (c.dead()) return;
        if (c.health() <= 0x1E) c.setHealth(0x23, true);
        c.setHeadLights(false);
        ScriptPlayer{g}.SetIgnoredBy(true, true);
        if (carForward(c)) {
            int32_t to[3];
            along(inside_, 5 << 12, to);
            g.newCarGoTo(c).setGoTo(to, 0, false, false, 0x28000, 0x1000);
            c.scriptSpeed = 6;
            g.scriptDrive = c.uid;
        } else g.setTempAction(c, DirectVehicleControl::Reverse, 30);
        wait(60, &Handler::insideDelay);
    }

    // GarageHandler::Special_InsideGarage_Delay: the car stands on its spot, if it is the one the script takes
    void insideDelay() {
        process.stop();
        ::Vehicle* c = car();
        if (!c) { setState(&Handler::invalidate); return; }
        c->deadStop();   // Vehicle::SetStop(true)
        g.clearCarOrders(*c);
        if (vehicle.IsValid()) {
            if (vehicle.uid() != c->uid) { setState(&Handler::invalidate); return; }
            const int32_t at[3] = {inside_[0], inside_[1], 0};
            vehicle.SetPosition(at);
            vehicle.SetHeading(carForward(*c) ? heading : heading - 0xB4);
        }
        setState(open ? &Handler::missionDoorClosed : &Handler::closeDoor);
    }

    // GarageHandler::Special_CloseDoor
    void closeDoor() {
        process.stop();
        if (g.garages.state(door) == Garages::kShut) { setState(&Handler::missionDoorClosed); return; }
        moveDoor(false);
        wait(5, &Handler::closeDoor);
    }

    // GarageHandler::Mission_DoorClosed, with ClearInsideArea
    void missionDoorClosed() {
        soundPlayed = false;
        Area area;
        area.SetToCircularArea(g, inside_, 0x6000);
        area.ClearEntities(true, true);
        if (vehicle.IsValid()) vehicle.Release();
        if (cutscene) ScriptPlayer{g}.SetIgnoredBy(false, false);
        garageCam(false);
        run(done);
    }

    // GarageHandler::InvalidateGarageAction: out again, the way he came
    void invalidate() {
        process.stop();
        if (::Vehicle* c = car()) {
            setProperties(*c, 0xD);
            g.setTempAction(*c, carForward(*c) ? DirectVehicleControl::Reverse : DirectVehicleControl::Forward, 30);
        } else {
            int32_t to[3];
            along(centre, -5 << 12, to);
            g.scriptWalk.on = true;
            g.scriptWalk.walking = false;
            for (int k = 0; k < 3; ++k) g.scriptWalk.target[k] = to[k];
        }
        wait(0x19, &Handler::driveCarOut);
    }

    // GarageHandler::Normal_DriveCarOut. (+0xF0, +0x120: a stored car's, which a mission garage has not)
    // Not ported: the props it clears within ten units of the door (Area::ClearEntities has no props)
    void driveCarOut() {
        process.stop();
        if (cutscene) ScriptPlayer{g}.SetIgnoredBy(false, false);
        garageCam(false);
        g.scriptWalk.on = false;   // (cPlayer::ApplyDefaultOrders, with his controls: the walk out gives way)
        g.exitCarDisabled = false;
        if (::Vehicle* c = car()) {
            c->autoLevel = false;
            setProperties(*c, c->infoId);
        }
        g.player.collisionProof = false;   // Entity::Set(0)
        setState(&Handler::setupInitialStuff);
    }

    // GarageHandler::Cleanup for type 3 (+0x16C is 0x7F: the door is left as it is)
    void cleanup() {
        process.stop();
        if (vehicle.IsValid()) vehicle.Release();
        g.exitCarDisabled = false;
        cutscene = open = false;
        done = closing = {};
    }
};

MissionGarages::MissionGarages() = default;
MissionGarages::~MissionGarages() = default;

// GarageManager::CheckGarages, for the mission garages: 5 frames on it looks again.
// Not ported: GarageManager::UpdateBlips (the utility garages' blips)
// Not ported: the 20 frames between two looks while two garages have a handler, and the farthest of three giving way: only
// the mission garages have one here, and the scripts unlock one at a time
void MissionGarages::update(Game& g) {
    gone_.clear();
    if (--wait_ > 0) return;
    wait_ = 5;
    if (!g.scriptGarages.ready()) return;
    int32_t at[3];
    if (!EntityRef::player().position(g, at)) return;
    g.scriptGarages.updateMission(at, [&](int id) { enters(g, id); }, [&](int id) { leaves(g, id); });
}

void MissionGarages::enters(Game& g, int id) {   // GarageManager::GarageEntersArea
    auto h = std::make_unique<Handler>(g, g.scriptGarages.physicalOf(id));
    Handler& handler = *h;
    handlers_[id] = std::move(h);
    g.scriptGarages.setHandler(id, id);
    handler.garageCam(false);
    handler.setupClosedGarage();
}

void MissionGarages::leaves(Game& g, int id) {   // GarageManager::GarageLeavesArea
    const auto it = handlers_.find(id);
    if (it == handlers_.end()) return;
    it->second->cleanup();
    g.scriptGarages.setHandler(id, -1);
    gone_.push_back(std::move(it->second));
    handlers_.erase(it);
}

// GarageManager::SetMissionGarageLocked. (A garage taken off the list of those to look at loses its handler, so the
// GarageHandler LockGarage would be for is gone by then.)
bool MissionGarages::setLocked(Game& g, const int32_t by[3], bool locked) {
    const int id = g.scriptGarages.missionGarage(by, 3);
    if (id < 0) return false;
    if (locked) leaves(g, id);
    g.scriptGarages.setMissionLock(by, locked);
    if (const auto it = handlers_.find(id); it != handlers_.end()) it->second->setupClosedGarage();
    return true;
}

void MissionGarages::lockAll(Game& g) {   // GarageManager::LockAllMissionGarages
    while (!handlers_.empty()) leaves(g, handlers_.begin()->first);
    g.scriptGarages.lockAllMission();
}

void MissionGarages::setOpenForCutscene(Game& g, const int32_t by[3], bool open) {   // GarageManager::SetGarageOpenForCutscene
    const int id = g.scriptGarages.missionGarage(by, 4);
    if (id < 0) return;
    if (open) g.garages.open(g.scriptGarages.physicalOf(id));
    else g.garages.close(g.scriptGarages.physicalOf(id));
    if (const auto it = handlers_.find(id); it != handlers_.end()) it->second->open = open;
}

// GarageManager::SetMissionGarageCallBack (GarageHandler::SetMissionStuff)
bool MissionGarages::setCallBack(Game& g, const int32_t by[3], const CallBack& done, const Vehicle& vehicle, const CallBack& closing) {
    const auto it = handlers_.find(g.scriptGarages.missionGarage(by, 3));
    if (it == handlers_.end()) return false;
    it->second->done = done;
    it->second->vehicle = vehicle;
    it->second->closing = closing;
    return true;
}

}   // namespace script
