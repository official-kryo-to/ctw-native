// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The mission structure and the contacts' launchers, without game data: which mission opens which, the halo at the
// contact's door, walking into it, the reward paid once, and what the save keeps. The missions are synthetic.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "script/world.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct GameTestAccess {
    static void text(Game& g, int id, const std::u16string& s) {
        if ((int)g.mainText_.size() <= id) g.mainText_.resize((size_t)id + 1);
        g.mainText_[(size_t)id] = s;
    }
};

namespace {
int started, starts;
enum { kRun, kPass, kFail } order = kRun;

struct Script : Mission {
    explicit Script(int id) : id_(id) {}
    void start(Game&) override { started = id_; ++starts; }
    void onFrame(Game& g) override {
        if (order == kPass) missionPassed(g);
        else if (order == kFail) missionFailed(g);
    }
    int id() const override { return id_; }
    int id_;
};
template <int ID> std::unique_ptr<Mission> make() { return std::make_unique<Script>(ID); }

// the part of Game::tick the structure and a mission's script run in
void frame(Game& g) {
    gEventManager().frameCounter++;
    gEventManager().process();
    g.actStructure.update(g);
    if (!g.mission) return;
    g.mission->tick(g);
    if (g.mission->finished()) {
        g.mission.reset();
        g.actStructure.setOnMission(g, false);
    }
}
void frames(Game& g, int n) { while (n-- > 0) frame(g); }

const RadarBlip* halo(const Game& g) {
    for (const RadarBlip& b : g.blips) if (b.id == 0x7F02) return &b;
    return nullptr;
}
int offered(const Game& g) { return g.actStructure.launcherCount() ? g.actStructure.launcher(0).mission() : 0; }
void put(Game& g, const int32_t pos[3], int degrees) {
    for (int k = 0; k < 3; ++k) g.player.pos[k] = pos[k];
    g.player.setHeading((int16_t)(degrees * 0xB6));
}
// a car exactly there (without a map there is no ground for spawnCar to rest it on)
int carAt(Game& g, const int32_t pos[3]) {
    g.vehicleInfos.resize(1);
    const int car = g.spawnCar(0, pos, 0, 0);
    if (car >= 0) for (int k = 0; k < 3; ++k) g.cars[(size_t)car].pos[k] = pos[k];
    return car;
}
// the halos placed again, as after a mission
void again(Game& g) {
    g.actStructure.setOnMission(g, true);
    g.actStructure.setOnMission(g, false);
    frame(g);
}
const int32_t kInside[3] = {1335214, -232652, 0}, kStreet[3] = {1368883, -225730, 0}, kDoor[3] = {1333780, -244121, 0};
const int32_t kAway[3] = {0, 0, 0};
}

static void order_of_missions() {
    auto game = std::make_unique<Game>();
    Game& g = *game;
    ActStructure& a = g.actStructure;
    check(ActStructure::slotOf(0x3B1) == 37 && ActStructure::slotOf(0x3B2) == 38 && ActStructure::slotOf(0x3EF) == 98 &&
          ActStructure::slotOf(0x337) == 0 && ActStructure::slotOf(0x123) == -1, "a mission's slot is its place in the table");
    check(ActStructure::nameOf(0x3BA) == "kena10" && ActStructure::nameOf(0x3CB) == "jaoc02b" &&
          ActStructure::nameOf(0x337).empty(), "a story mission is named after its script");
    a.initialise(g, false);
    put(g, kAway, 0);
    frame(g);
    check(a.launcherCount() == 1 && offered(g) == 0x3B1 && a.state() == 4, "a new game offers KEN_A01 alone");
    check(halo(g) && halo(g)->marker == 1 && halo(g)->pos[0] == kStreet[0] && halo(g)->pos[1] == kStreet[1],
          "a mission that starts in the street has a marker at the contact's first position");
    check(g.saveGame.contactsEncountered() == 1u << 1, "a contact with a halo is one the player has met");

    a.passMission(g, 0x3B1);
    check(a.isMissionAvailable(0x3BA) && !a.isMissionAvailable(0x3B2) && a.isMissionPassed(g, 0x3B1),
          "KEN_A01 opens KEN_A10 and not yet KEN_A02");
    again(g);
    check(a.launcherCount() == Mission_Has("kena10"), "an available mission gets a halo only when the port has its script");
    Mission_Register("kena10", make<0x3BA>);
    again(g);
    check(offered(g) == 0x3BA && halo(g), "KEN_A10 is offered once there is a mission of that name");
    a.passMission(g, 0x3BA);
    again(g);
    check(a.launcherCount() == 1 && offered(g) == 0x3B2, "KEN_A02 follows KEN_A10");
    const RadarBlip* b = halo(g);
    check(b && b->marker == 5 && b->pos[0] == kInside[0] && b->pos[1] == kInside[1] && b->sprite == 13 &&
          b->markerSize == 0x3000, "its chevron stands in front of Kenny's door with his radar sprite");

    a.passMission(g, 0x3B2);
    check(!g.pickups.dumpstersLocked, "KEN_A02 unlocks the dumpsters");
    a.passMission(g, 0x3BB);
    a.passMission(g, 0x3BC);
    again(g);
    check(a.isMissionAvailable(0x3B3) && a.launcherCount() == Mission_Has("kena03"), "KEN_A03 waits for its script");
    Mission_Register("kena03", make<0x3B3>);
    again(g);
    check(offered(g) == 0x3B3, "KEN_A03 is offered after KEN_A12");

    put(g, kInside, 180);
    again(g);
    frame(g);
    check(!halo(g) && a.state() == 1, "no halo appears around a player who stands at its place");
    put(g, kAway, 180);
    frame(g);
    check(halo(g) && a.state() == 4, "it does once he has walked away");
}

static void launch_on_foot() {
    auto game = std::make_unique<Game>();
    Game& g = *game;
    ActStructure& a = g.actStructure;
    Mission_Register("kena02", make<0x3B2>);
    GameTestAccess::text(g, 0x3B2, u"Pursuit Farce");
    a.initialise(g, false);
    a.passMission(g, 0x3B1);
    a.passMission(g, 0x3BA);
    put(g, kAway, 0);
    order = kRun;
    started = starts = 0;
    frame(g);
    put(g, kInside, 0);
    frames(g, 90);
    check(!started && !g.mission && halo(g) && !a.onMission(), "with his back to the door nothing starts");
    check(carAt(g, kDoor) >= 0, "a car at the door");
    put(g, kInside, 180);
    frames(g, 90);
    check(!a.onMission() && halo(g), "a vehicle in front of the door keeps it shut");
    g.cars.clear();
    g.player.health = 40;
    frames(g, 31);
    check(a.onMission() && !g.mission && !halo(g) && g.cutscene && g.doors.size() == 1,
          "facing it he is taken through the door: no halo, no controls");
    frames(g, 125);
    check(g.mission && started == 0x3B2 && starts == 1, "and the mission is launched");
    check(g.doors.empty() && !g.player.collisionProof, "the door is gone and he collides again");
    check(g.player.health == 127, "he starts it in full health");
    check(g.saveGame.missionStatus(38) == ActStructure::kLaunched && g.stats.missionRetries() == 1,
          "it is launched, not passed");
    script::EndCutscene(g, 0, true);
    check(!g.cutscene && !g.scriptCutscene, "EndCutscene gives the controls back");
    frames(g, 20);
    check(g.hudText.isMissionTitleDisplayed() || !GameText::Fonts().ok(), "its name is shown");
    check(a.launcherCount() == 0, "a mission has no halos beside it");

    const int64_t before = g.money;
    order = kPass;
    frame(g);
    order = kRun;
    check(!g.mission && g.money == before + 50, "KEN_A02 pays its 50 dollars");
    check(g.saveGame.isMissionPassed(38) && g.stats.missionsPassed() == 1 && a.isMissionAvailable(0x3BB),
          "it is passed, counted, and opens KEN_A11");
    g.startMission("kena02");
    check(a.replay() && g.saveGame.isMissionPassed(38), "launched again it stays passed");
    order = kPass;
    frame(g);
    order = kRun;
    check(!g.mission && g.money == before + 50 && !a.replay(), "a replay pays nothing");
}

static void launch_from_a_car() {
    auto game = std::make_unique<Game>();
    Game& g = *game;
    ActStructure& a = g.actStructure;
    Mission_Register("kena04", make<0x3B4>);
    a.initialise(g, false);
    a.passMission(g, 0x3B3);   // and all before it
    check(a.isMissionPassed(g, 0x3B1) && a.isMissionPassed(g, 0x3BC), "a passed mission passes the ones it needs");
    put(g, kAway, 0);
    frame(g);
    check(offered(g) == 0x3B4, "KEN_A04 is offered");
    started = 0;
    g.playerCar = carAt(g, kStreet);
    if (g.playerCar < 0) { check(false, "a car"); return; }
    frame(g);
    check(a.onMission() && !g.mission && !halo(g), "driven into, the marker stops the car first");
    g.playerCar = -1;          // (he has got out)
    g.task.op = Game::CarTask::None;
    put(g, kStreet, 0);
    frame(g);
    check(started == 0x3B4 && g.mission && g.doors.empty(), "out of it, the mission starts without a door");
}

static void story() {
    auto game = std::make_unique<Game>();
    Game& g = *game;
    Mission_Register("kena01", make<0x3B1>);
    g.actStructure.initialise(g, true);
    order = kRun;
    started = starts = 0;
    frame(g);
    check(started == 0x3B1 && starts == 1, "the story starts with KEN_A01");
    order = kFail;
    frame(g);
    order = kRun;
    check(!g.mission && g.stats.missionsFailed() == 1 && !g.saveGame.isMissionPassed(37), "a failure is counted");
    frame(g);
    check(starts == 2 && g.mission, "and KEN_A01 starts again");
    const int64_t before = g.money;
    order = kPass;
    frame(g);
    order = kRun;
    put(g, kAway, 0);
    frames(g, 3);
    check(starts == 2 && !g.mission && g.money == before + 50, "until it is passed, for 50 dollars");
    check(offered(g) == 0x3BA && g.actStructure.state() == 4, "then Kenny offers KEN_A10");
}

// The second contact, 0x3A5: his door, and where he goes as his missions are passed
static void second_contact() {
    auto game = std::make_unique<Game>();
    Game& g = *game;
    ActStructure& a = g.actStructure;
    Mission_Register("jaoa01", make<0x3BF>);
    Mission_Register("jaoa02", make<0x3C0>);
    Mission_Register("jaoa03", make<0x3C1>);
    Mission_Register("jaoa04", make<0x3C2>);
    Mission_Register("jaob01", make<0x3C4>);
    Mission_Register("jaob03", make<0x3C6>);
    Mission_Register("jaob06", make<0x3C9>);
    Mission_Register("jaoc02", make<0x3CA>);
    // the launcher of that mission's halo, and its marker
    const auto haloOf = [&](int id) -> const RadarBlip* {
        for (int i = 0; i < a.launcherCount(); ++i) {
            if (a.launcher(i).mission() != id) continue;
            for (const RadarBlip& b : g.blips) if (b.id == 0x7F02 + i) return &b;
        }
        return nullptr;
    };
    const auto at = [](const RadarBlip* b, int marker, int32_t x, int32_t y) {
        return b && b->marker == marker && b->pos[0] == x && b->pos[1] == y && b->pos[2] == 0 && b->sprite == 8;
    };
    a.initialise(g, false);
    put(g, kAway, 0);
    a.passMission(g, 0x3BC);
    again(g);
    check(!haloOf(0x3BF), "JAO_A01 waits for KEN_A03");
    a.passMission(g, 0x3B3);
    again(g);
    check(at(haloOf(0x3BF), 5, 313958, 584499), "then its chevron stands in front of the contact's door");

    const int32_t inside[3] = {313958, 584499, 0};
    order = kRun;
    started = starts = 0;
    put(g, inside, 180);
    frames(g, 90);
    check(!started && !a.onMission(), "with his back to that door nothing starts");
    put(g, inside, 0);
    frames(g, 160);
    check(started == 0x3BF && starts == 1 && g.mission, "facing it he goes in and JAO_A01 starts");
    const int64_t before = g.money;
    order = kPass;
    frame(g);
    order = kRun;
    check(!g.mission && g.money == before + 50 && a.isMissionAvailable(0x3C0), "it pays 50 dollars and opens JAO_A02");

    put(g, kAway, 0);
    again(g);
    check(at(haloOf(0x3C0), 5, 313958, 584499), "JAO_A02 is behind the same door");
    a.passMission(g, 0x3C0);
    again(g);
    check(at(haloOf(0x3C1), 1, 274309, 563814), "JAO_A03 starts in the street by it");
    a.passMission(g, 0x3C1);
    a.passMission(g, 0x3B5);
    again(g);
    check(at(haloOf(0x3C2), 1, -5993922, 4085022), "after JAO_A03 he has moved");
    a.passMission(g, 0x3C2);
    a.passMission(g, 0x3BD);
    again(g);
    check(at(haloOf(0x3C4), 1, -7904501, -4892426), "and again after JAO_A04");
    a.passMission(g, 0x3C4);
    a.passMission(g, 0x3C8);
    again(g);
    check(at(haloOf(0x3C6), 1, 274309, 563814), "JAO_B01 brings him back");
    a.passMission(g, 0x3C6);
    again(g);
    check(at(haloOf(0x3C9), 5, -5411840, -3921100), "JAO_B06 is behind his fifth door");
    a.passMission(g, 0x3C9);
    a.passMission(g, 0x3BE);
    again(g);
    check(at(haloOf(0x3CA), 1, -1047715, -3382272), "and JAO_C02 at his last place");
}

static void saves() {
    auto game = std::make_unique<Game>();
    Game& g = *game;
    ActStructure& a = g.actStructure;
    a.initialise(g, false);
    a.passMission(g, 0x3B1);
    a.passMission(g, 0x3BA);
    put(g, kAway, 0);
    frame(g);
    uint16_t ids[3];
    check(g.saveGame.missionPreReqs(38, ids) == 0 && ids[0] == 0xFFFF, "the save has KEN_A02 waiting for nothing");
    check(g.saveGame.missionPreReqs(41, ids) == 3 && ids[0] == 0x3B6 && ids[1] == 0x3C1 && ids[2] == 0x3CD,
          "and KEN_A05 for its three");
    a.initialise(g, false);
    check(!a.isMissionAvailable(0x3B2), "a new structure waits again");
    a.loadSaveInfo(g);
    frame(g);
    check(a.isMissionAvailable(0x3B2) && offered(g) == 0x3B2, "a loaded save goes on where it was");

    auto older = std::make_unique<Game>();   // a save from before the table: statuses alone
    Game& o = *older;
    o.saveGame.setMissionPassed(37, SaveGame::kPassed);
    o.saveGame.setMissionPassed(38, SaveGame::kPassed);
    o.actStructure.initialise(o, true);
    o.actStructure.loadSaveInfo(o);
    put(o, kAway, 0);
    frame(o);
    check(o.actStructure.isMissionAvailable(0x3BA) && o.actStructure.isMissionAvailable(0x3BB) &&
          !o.actStructure.isMissionAvailable(0x3BC) && !o.saveGame.isMissionPassed(46),
          "an older save keeps what it passed and nothing more");
    check(offered(o) == 0x3BA && !o.mission, "it offers the mission it never had");
}

int main(int, char**) {
    order_of_missions();
    launch_on_foot();
    launch_from_a_car();
    story();
    saves();
    second_contact();
    if (!failures) std::puts("actstructure: ok");
    return failures ? 1 : 0;
}
