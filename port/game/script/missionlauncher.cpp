// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "missionlauncher.h"
#include "camerafollow.h"
#include "game.h"
#include "script/world.h"
#include <cstdlib>

namespace {
int32_t sub(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
int64_t squared(int32_t v) { return (int64_t)v * v; }
}

void MissionTitler::show(Game& g, int id) {
    script_.stop();
    script_.wait(0xF, [this, &g, id] { doTitle(g, id); });
}

// From cMissionTitler::DoTitle: with a mission active and its id not 0x347, its name from the global text; while the
// screen is fading or black it looks again each frame.
// Not ported: cMissionTitler::CheckForSkip, the state it goes on to (the trip skip: the port has none)
void MissionTitler::doTitle(Game& g, int id) {
    script_.stop();
    if (id == 0x347 || !(g.mission || g.actStructure.onMission())) return;
    if (g.screenFade.fading() || g.screenFade.fullyFaded()) {
        script_.wait(1, [this, &g, id] { doTitle(g, id); });
        return;
    }
    g.hudText.setMissionTitle(g.mainText(id), (unsigned)id);
}

int MissionLauncher::contactSprite(int contact) {
    switch (contact) {
    case 0x3A4: case 0x3AC: return 0xB;
    case 0x3A5: return 8;
    case 0x3A6: return 0x10;
    case 0x3A7: return 0xA;
    case 0x3A8: return 0xE;
    case 0x3AA: return 9;
    case 0x3ED: return 0xF;
    default: return 0xD;
    }
}

int MissionLauncher::contactId(int contact) {
    switch (contact) {
    case 0x3A4: return 2;
    case 0x3A5: return 3;
    case 0x3A6: return 4;
    case 0x3A7: return 5;
    case 0x3A8: return 6;
    case 0x3AA: return 7;
    case 0x3AC: return 8;
    case 0x3ED: return 9;
    default: return 1;
    }
}

void MissionLauncher::define(int blip, const Place& at, const Place& door, int mission, int contact, bool interior) {
    blip_ = blip;
    at_ = at;
    exit_ = door;
    mission_ = mission;
    contact_ = contact;
    interior_ = interior;
}

// From cMissionLauncher::Setup: off, its callbacks and marker go. On, the contact is one the player has met
// (PDAImpl::AddContact), the marker is placed (CreateChevron type 1, palette 7, style 0, or HUDImpl::AddBlip's
// marker 1 kept at the radar's edge) with the contact's sprite and a radius of 3, and he is waited for.
// Not ported: WorldImpl::SetSeenBuyIn (read by the buy-in help the port does not have)
void MissionLauncher::setup(Game& g, bool on, bool buyIn) {
    on_ = on;
    if (!on) {
        script_.stop();
        door_.release(g);
        if (blip_) g.removeBlip(blip_);
        return;
    }
    g.saveGame.addContact(contactId(contact_));
    if (interior_) g.addChevron(at_.pos, 0xFFC040FF, blip_, at_.heading, 1, 7, 0, 0x3000);
    else g.addBlip(at_.pos, 0xFFC040FF, blip_, 1);
    buyIn_ = buyIn;
    RadarBlip& b = g.blips.back();
    b.sprite = (int16_t)contactSprite(contact_);
    b.markerSize = 0x3000;   // Marker::SetRadius
    if (buyIn) {             // HUDImpl::ChangeBlipStyle(marker, 9, 0, 1, false)
        b.palette = 9;
        b.markerColour = 9 - 5;
        b.inWorld = b.onRadar = b.topScreen = true;
    }
    setupEnterCallback(g);
}

// The marker's sPosPrimitive::IsInArea: a sphere of its radius around it
bool MissionLauncher::contains(const Game& g) const {
    int32_t p[3];
    g.focus(p);
    return squared(sub(p[0], at_.pos[0])) + squared(sub(p[1], at_.pos[1])) + squared(sub(p[2], at_.pos[2])) <=
           (int64_t)(0x3000 * 0x3000 >> 12) * 0x1000;
}

// cMissionLauncher::SetupEnterCallback and WhenInVicinity: LaunchMission at once if he is in it, else as he enters
void MissionLauncher::setupEnterCallback(Game& g) {
    script_.stop();
    if (contains(g)) launchMission(g);
    else script_.when([this, &g] { return contains(g); }, [this, &g] { launchMission(g); });
}

void MissionLauncher::retry(Game& g) { script_.wait(0x1E, [this, &g] { setupEnterCallback(g); }); }

// IsPlayerFacingCorrectWayOnChevron
bool MissionLauncher::facing(const Game& g) const {
    const int want = at_.heading < 0 ? at_.heading + 0x168 : at_.heading;
    // (SimpleMover::GetHeading: 0 to 359 degrees)
    const int have = (int)((((uint32_t)(uint16_t)g.player.heading() >> 1) * 0x2D03u) >> 20);
    const unsigned d = (unsigned)std::abs(have - want);
    return d < 0x3C || d - 0x12D < 0x3C;
}

// From Area::IsAreaOccupied(false, true, false, false, true) on a sphere of radius 1 at the door: a vehicle whose
// bounding sphere reaches it (cWorld::IsPositionSafe with only the vehicles' lists asked for)
bool MissionLauncher::doorOccupied(const Game& g) const {
    for (const Vehicle& c : g.cars)
        if (squared(sub(c.pos[0], exit_.pos[0])) + squared(sub(c.pos[1], exit_.pos[1])) +
            squared(sub(c.pos[2], exit_.pos[2])) < squared(0x1000 + c.boundRadius())) return true;
    return false;
}

// From cMissionLauncher::LaunchMission: he is in the marker. A passenger, a vehicle at a door, a death or arrest being
// shown, an active mission or a player neither standing nor in a vehicle: looked at again in 30 frames; so is one on
// foot at a door who does not face it or whose door a vehicle blocks.
// (Ped::IsStanding: on the ground; a player getting in or out, or falling over, is held by the port's own task)
// Not ported: the rest of cMissionLauncher::LaunchMission (cTradePreReq::Start, the goods or cash a contact wants
// first, and the trade app they are handed over in: such a launcher keeps its marker and starts nothing)
void MissionLauncher::launchMission(Game& g) {
    script_.stop();
    const bool driving = g.playerCar >= 0;
    if (driving && (g.playerSeat != 0 || interior_)) { retry(g); return; }
    if (g.deathArrestExecuted() || g.mission || g.actStructure.onMission()) { retry(g); return; }
    if (g.task.op != Game::CarTask::None ||
        (!driving && (g.player.dead || !g.player.onGround() || g.player.reacting()))) { retry(g); return; }
    if (buyIn_) { retry(g); return; }
    if (!driving && interior_ && (!facing(g) || doorOccupied(g))) { retry(g); return; }
    g.actStructure.setMissionActive(true);
    doLaunch(g);
}

// From cMissionLauncher::DoLaunch: the marker goes, the controls are off and the cutscene's state is on
// (StartCutscene(true)); in a vehicle he stops it and gets out first.
// Not ported: the rest of cMissionLauncher::DoLaunch (SetIgnoredBy(true, true) and PDAImpl::SetControl(false): the port
// has no such switches)
void MissionLauncher::doLaunch(Game& g) {
    script_.stop();
    g.removeBlip(blip_);
    on_ = false;
    script::StartCutscene(g, true);   // (MakeSafeForCutscene, DeleteQueue and EnableControls(false) with it)
    if (g.playerCar < 0) { launchingLeftVehicle(g); return; }
    g.setStop(g.cars[(size_t)g.playerCar], true);
    g.startExit();
    script_.when([&g] { return g.playerCar < 0 && g.task.op == Game::CarTask::None; },   // Ped::WhenExitsVehicle
                 [this, &g] { launchingLeftVehicle(g); });
}

// From cMissionLauncher::LaunchingLeftVehicle: outdoors the mission is set up at once. At a door the camera stays, and
// he goes in through a door 2.5 wide and 4 high (5 for missions 0x3BE, 0x3C9, 0x3E4, 0x3E5 and 0x3E6), for 120 frames
// at the most; mission 0x3D4's has no door of its own: he walks to 3 units behind its place for 30 frames.
// Not ported: the rest of cMissionLauncher::LaunchingLeftVehicle (RestoreCamera(30, true, door - 180) when
// IsCameraPointingAwayFromDoor: the on-foot camera takes no heading to turn to)
void MissionLauncher::launchingLeftVehicle(Game& g) {
    script_.stop();
    if (!interior_) { setupForLaunch(g); return; }
    CameraFollowState::set(false);
    if (mission_ == 0x3D4) {
        const int32_t behind[3] = {0, -0x3000, 0};
        DoorProp(exit_.pos, exit_.heading, 0, 0, 0).offsetInWorld(behind, g.scriptWalk.target);   // GetLocalOffsetForHeading
        g.scriptWalk.on = g.scriptWalk.walking = true;
        script_.wait(0x1E, [this, &g] { setupForLaunch(g); });
        return;
    }
    const unsigned k = (unsigned)mission_ - 0x3BEu;
    const int32_t height = k <= 0x28 && (0x1C000000801ULL >> k & 1) ? 0x5000 : 0x4000;
    door_.start(g, exit_.pos, exit_.heading, DoorHandler::kEnter, [this, &g] { setupForLaunch(g); }, true, height);
    script_.wait(0x78, [this, &g] { setupForLaunch(g); });
}

// From cMissionLauncher::SetupForLaunch: the door is let go, he collides again and has no orders, then Launch.
// (Its WhenDead and WhenBusted, DeathArrest, last only until Launch's own Stop, which here is the next line.)
void MissionLauncher::setupForLaunch(Game& g) {
    script_.stop();
    door_.release(g);
    g.scriptWalk.on = false;
    launch(g);
}

// From cMissionLauncher::Launch: WorldImpl::LaunchMission(id, false) and the mission's name 15 frames on
// Not ported: gNextSeqUnskippableTime (the 60 frames the mission's first sequence cannot be skipped in)
void MissionLauncher::launch(Game& g) {
    script_.stop();
    g.actStructure.requestMission(g, mission_);
    g.actStructure.setMissionActive(false);
    g.actStructure.showTitle(g, mission_);
}

void MissionLauncher::tick(Game& g) {
    door_.tick(g);
    script_.tick();
}
