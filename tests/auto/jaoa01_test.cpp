// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// JAO_A01 on synthetic vehicles without a map: the car made and followed along its route, its driver gone, the theft, the
// way to the garage, the garage taking the car in, the engine sabotaged, the car brought back, the truck that takes it
// away, the deadline and each way to fail. The test moves the cars itself.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "script/vehicle.h"
#include "os/wad.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct TrafficTestAccess {
    static void stuck(Game& g, uint32_t uid) { g.carGoTos.erase(uid); g.traffic.drivers_[uid].stuck = true; }
};

namespace {
constexpr int32_t U = 0x1000;
// the route's points from the second on, when the player is west of the car
constexpr int32_t kRoute[][2] = {
    {2209955, -1753006}, {2238218, -1785282}, {2245304, -1824931}, {2246205, -2000035}, {2244239, -2117222},
    {2227732, -2153963}, {2195824, -2161704}, {2007531, -2161418}, {1846067, -2160353}, {1636597, -2162974},
    {1434542, -2160435}, {1207951, -2160148}, {1031618, -2161172}, {801996, -2161008}, {719585, -2265128},
    {717414, -2369740}, {691978, -2399027}, {645365, -2405744}, {543334, -2409308}, {393666, -2410086},
    {190136, -2408816}, {1474, -2409431}, {-31211, -2426306}, {-47022, -2464194}, {-50176, -2572451},
    {-46653, -2685050}, {-32071, -2726993}, {10240, -2750709}, {30638, -2793922}, {30228, -3003883},
    {28712, -3287654}, {31621, -3602104}, {49192, -3636428}, {88350, -3656294}, {236134, -3653632},
    {279715, -3655680}, {302243, -3696476}};
constexpr int32_t kFront[2] = {347668, 573890};

struct Run {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    std::unique_ptr<Mission> mission;
    uint32_t car = 0;

    explicit Run(const std::string& data = {}) {
        g.scriptedInput = true;
        if (!data.empty()) g.dataDir = data;
        g.vehicleInfos.resize(0x54);
        std::memset(g.vehicleInfos.data(), 0, g.vehicleInfos.size() * sizeof(VehicleInfo));
        for (VehicleInfo& v : g.vehicleInfos) {
            const auto s16 = [&](int at, int value) { const int16_t x = (int16_t)value; std::memcpy(v.raw + at, &x, 2); };
            const auto s32 = [&](int at, int32_t value) { std::memcpy(v.raw + at, &value, 4); };
            s16(0x28, 2 << 12); s16(0x2A, 4 << 12); s16(0x2C, 1 << 12); s16(0x38, 0x800);
            s32(0x50, 1 << 12); s32(0x10C, 2);
        }
        g.world.timeCycle().setTime(10 * U);
        mission = Mission_Create("jaoa01");
        check(mission && mission->id() == 0x3BF, "the mission is there under its id");
        mission->start(g);
        frames(5);
        for (const Vehicle& v : g.cars) if (v.infoId == 0x1C) car = v.uid;
    }
    void frames(int n) {
        while (n-- > 0) {
            ++g.frame;
            ++gEventManager().frameCounter;
            g.updateSequence();
            g.globalFader.tick();
            gEventManager().process();
            if (mission->finished()) return;
            mission->tick(g);
            g.processEngineSabotage();
            g.cutsceneBookend.tick();
            if (g.task.op != Game::CarTask::None) g.pullPlayerOutOfCar();   // (the time it takes him left out)
            Vehicle::moveAttached(g.cars);
            g.missionGarages.update(g);
            g.garages.process();
            g.script.process(g);
            g.screenFade.tick();
            g.secondaryFade.tick();
        }
    }
    Vehicle* target() { for (Vehicle& v : g.cars) if (v.uid == car) return &v; return nullptr; }
    void player(int32_t x, int32_t y) { g.player.pos[0] = x; g.player.pos[1] = y; g.player.pos[2] = 0; }
    void nextToCar(int units) { player(target()->pos[0] - units * U, target()->pos[1]); }
    void move(int32_t x, int32_t y) { Vehicle* v = target(); v->pos[0] = x; v->pos[1] = y; v->pos[2] = 0; }
    const RadarBlip* onCar() {
        for (const RadarBlip& b : g.blips) if (b.onEntity == script::EntityRef::kVehicle && b.entity == car) return &b;
        return nullptr;
    }
    const RadarBlip* atFront() {
        for (const RadarBlip& b : g.blips) if (!b.onEntity && b.pos[0] == kFront[0] && b.pos[1] == kFront[1]) return &b;
        return nullptr;
    }
    void sit(uint32_t uid) {
        g.playerCar = -1;
        for (size_t i = 0; i < g.cars.size(); ++i) {
            if (g.cars[i].seatUser[0] == -2) g.cars[i].seatUser[0] = -1;
            if (g.cars[i].uid == uid) { g.playerCar = (int)i; g.cars[i].seatUser[0] = -2; }
        }
        frames(3);
    }
    Pedestrians::Ped* driver() { return g.peds.peds.empty() ? nullptr : &g.peds.peds[0]; }
    bool failed() const { return mission->outcome() == Mission::kFailed; }

    void follow() {   // he comes near the car, and a second later it sets off
        frames(32);
        nextToCar(40);
        frames(3);
        frames(34);
    }
    void toTheEnd() {
        follow();
        for (const auto& p : kRoute) { move(p[0], p[1]); nextToCar(40); frames(3); }
        if (Pedestrians::Ped* p = driver()) {   // (his order to get out, carried out)
            p->vehicle = 0;
            p->seat = -1;
            target()->seatUser[0] = -1;
        }
        frames(3);
    }
};
}

static void chase() {
    Run r;
    Vehicle* v = r.target();
    check(v && v->pos[0] == 2126970 && v->pos[1] == -1711144 && v->keep && v->playerDamageOnly,
          "after the scene the car stands at its place, the script's, for the player alone to hurt");
    if (!v) return;
    check(!r.g.cutscene && r.g.player.pos[0] == 314040 && r.g.player.pos[1] == 607477, "he is outside the contact's door");
    check(r.driver() && r.driver()->vehicle == r.car && v->doorsLocked, "its driver has locked himself in");
    const Vehicle* parked = nullptr;
    for (const Vehicle& c : r.g.cars) if (c.infoId == 0x53) parked = &c;
    check(parked && parked->pos[0] == 392929 && parked->pos[1] == 617635 && parked->keep, "and a vehicle waits for the player");

    r.frames(32);
    check(r.onCar() && r.onCar()->marker == 4 && r.onCar()->palette == 7, "the car has a blip on the radar");
    r.frames(60);
    check(r.g.carGoTos.empty(), "it does not move while he is away");
    r.nextToCar(40);
    r.frames(3);
    check(r.onCar() && r.onCar()->palette == 9 && r.g.population.car == 50, "near it the blip turns and the traffic thins");
    for (const Vehicle& c : r.g.cars) if (c.infoId == 0x53) check(!c.keep, "the parked vehicle is the street's again");
    r.frames(34);
    check(r.g.carGoTos.count(r.car) && r.g.carGoTos.at(r.car).active(), "a second later it drives");
    check(r.target()->scriptSpeed == 15, "slowly for somebody on foot");
    const int32_t at[3] = {r.g.player.pos[0], r.g.player.pos[1], 0};
    const int other = r.g.spawnCar(0, at, 0, 0);
    for (int k = 0; k < 3; ++k) r.g.cars[(size_t)other].pos[k] = at[k];
    r.sit(r.g.cars[(size_t)other].uid);
    r.frames(6);
    check(r.target()->scriptSpeed == 30, "faster for one in a car");
    r.move(kRoute[0][0], kRoute[0][1]);
    Vehicle& mine = r.g.cars[(size_t)r.g.playerCar];
    mine.pos[0] = r.target()->pos[0] - 40 * U; mine.pos[1] = r.target()->pos[1];
    r.frames(8);
    check(r.target()->scriptSpeed == 15 && !r.failed(), "and slowly again at the corner after the first point");
}

static void chase_failures() {
    { Run r; r.follow(); r.nextToCar(226); r.frames(8); check(r.failed(), "beyond 225 units the car is lost"); }
    { Run r; r.follow(); r.nextToCar(224); r.frames(8); check(!r.failed(), "within them it is not"); }
    { Run r; r.follow(); r.nextToCar(7); r.frames(8); check(r.failed(), "within 8 units he is seen"); }
    { Run r; r.follow(); gEventManager().event(r.target()->damagedCallbacks); r.frames(2);
      check(r.failed(), "so he is when he hits the car"); }
    {
        Run r;
        r.follow();
        script::Vehicle(r.g, *r.target()).Explode();
        r.frames(3);
        check(r.failed() && r.g.stats.missionsFailed() == 1, "a wrecked car fails the mission");
        check(!r.onCar() && r.g.blips.empty() && !r.target()->keep, "which lets go of the car and its blip");
    }
    { Run r; r.follow(); r.g.player.dead = true; r.frames(3); check(r.failed(), "so does his death"); }
    {
        Run r;
        r.follow();
        r.g.playerCar = 0;
        r.frames(2);
        r.g.cars[0].respray();
        r.frames(100);
        check(!r.failed(), "a respray leaves him some seconds");
        r.frames(40);
        check(r.failed(), "and costs the mission");
    }
}

static void theft() {
    Run r;
    r.toTheEnd();
    if (!r.target()) { check(false, "the car is still there"); return; }
    check(!r.failed() && r.target()->hotwireClass == 3 && !r.target()->doorsLocked && !r.target()->playerDamageOnly,
          "at the last point the car is left open, to be hotwired");
    check(r.g.population.car == 100 && r.onCar() && r.onCar()->palette == 9, "the theft is on");
    const Pedestrians::Ped* p = r.driver();
    check(p && p->script.moveRate == 3, "its driver runs");
    if (p) {
        r.driver()->body.pos[0] = 341237; r.driver()->body.pos[1] = -3675258;
        r.player(0, 0);
        r.frames(3);
        r.driver()->body.pos[0] = 439214; r.driver()->body.pos[1] = -3676160;
        r.frames(3);
        r.driver()->body.pos[0] = 439664; r.driver()->body.pos[1] = -3699056;
        r.frames(3);
        check(!r.driver() && !r.failed(), "and is gone at the end of his way");
    }

    r.sit(r.car);
    check(!r.onCar() && !r.atFront() && r.g.onHotwire, "in the car he has to start it");
    if (r.g.onHotwire) r.g.onHotwire(true);
    r.frames(2);
    check(r.atFront() && r.atFront()->marker == 1, "started, the way leads to the garage");
    r.sit(0);
    check(!r.atFront() && r.onCar(), "out of it, back to the car");
    r.sit(r.car);
    check(r.atFront() && !r.onCar(), "and in again without the wires");
    r.move(kFront[0], kFront[1]);
    r.frames(3);
    check(!r.atFront() && !r.failed(), "in front of the garage the marker has done");
    r.move(kFront[0] + 60 * U, kFront[1]);
    r.frames(3);
    check(r.atFront(), "driving off brings it back");

    r.g.world.timeCycle().setTime(10 * U + 0x500);
    r.frames(35);
    r.g.world.timeCycle().setTime(13 * U - 1);
    r.frames(62);
    check(!r.failed(), "a moment before one o'clock there is time");
    r.g.world.timeCycle().setTime(13 * U);
    r.frames(32);
    check(r.failed() && !r.atFront() && !r.g.onHotwire, "two hours and three quarters after a quarter past ten there is none");
    check(r.target() && !r.target()->keep && r.target()->hotwireClass == 0 && r.g.playerCar >= 0, "he keeps the car");
}

// The contact's garage, among synthetic ones, takes the car in, and the minigame is up
static bool park(Run& r) {
    const int32_t points[3][3] = {{-900 * U, 0, 0}, {347873, 591380, 0}, {900 * U, 0, 0}};
    std::vector<uint8_t> doors(48), table(456);
    std::memcpy(table.data(), "CTWGAR01", 8);
    for (int i = 0; i < 3; ++i) std::memcpy(&doors[i * 16], points[i], 12);
    for (int i = 0; i < 27; ++i) {
        const int32_t type = i == 1 ? 3 : 0;
        std::memcpy(&table[24 + i * 16], points[i % 3], 12);
        std::memcpy(&table[36 + i * 16], &type, 4);
    }
    check(r.g.garages.load(doors) && r.g.scriptGarages.load(table, r.g.garages), "synthetic garages");
    const auto dir = std::filesystem::temp_directory_path() / "ctw_jaoa01_test";
    std::filesystem::create_directories(dir);
    {
        WantedTables levels;   // (made-up thresholds, and crimes worth nothing: the level is the script's doing)
        const uint16_t thresholds[8] = {0, 1, 200, 400, 800, 1600, 3200, 6400};
        for (int i = 0; i < 8; ++i) levels.levels[i].threshold = thresholds[i];
        const int32_t zeros[12 * 7 + 1]{};   // (cCopProperties' columns)
        std::ofstream wanted(dir / "wanted_tables.bin", std::ios::binary);
        wanted.write("CTWWANT1", 8);
        wanted.write((const char*)levels.levels, sizeof levels.levels);
        wanted.write((const char*)levels.crimes, sizeof levels.crimes);
        wanted.write((const char*)levels.copCarCrimes, sizeof levels.copCarCrimes);
        wanted.write((const char*)zeros, sizeof zeros);
    }
    check(r.g.wanted.init(dir.string()), "the synthetic wanted table loads");
    std::filesystem::remove_all(dir);
    r.toTheEnd();
    r.sit(r.car);
    if (!r.target() || !r.g.onHotwire) { check(false, "he is in the car"); return false; }
    r.g.onHotwire(true);
    r.frames(2);
    const auto drive = [&](int32_t x, int32_t y) { r.move(x, y); r.player(x, y); };
    drive(kFront[0], kFront[1]);
    r.frames(50);
    check(r.g.garages.state(1) == Garages::kOpen && !r.g.cutscene && r.g.exitCarDisabled, "the garage opens for the car");
    check(!r.g.blips.empty(), "with a mark at its door");
    r.g.wanted.scriptSetLevel(2, false, true, true);
    check(r.g.wanted.level() == 2, "the police are after him");
    script::Vehicle(r.g, *r.target()).SetHealth(100);
    r.target()->setHeading(0);   // nose first
    drive(347873, 591380 + 4 * U);
    r.frames(3);
    check(r.g.cutscene && r.g.blips.empty() && r.g.carGoTos.count(r.car) == 1, "inside, he is driven on and the mark goes");
    r.frames(20);
    check(r.g.secondaryFade.fullyFaded() && !r.g.screenFade.fullyFaded(), "the screen goes dark");
    check(r.g.wanted.level() == 2, "nothing more before the door is shut");
    r.frames(80);
    check(r.g.garages.state(1) == Garages::kShut && !r.g.cutscene && !r.failed(), "the door is shut on him");
    check(r.g.wanted.level() == 0 && r.target()->health() == 0xFF, "the police have lost him and the car is mended");
    int32_t in[3];
    r.g.garages.insidePosition(1, in);
    check(r.target()->pos[0] == in[0] && r.target()->pos[1] == in[1] && r.g.playerCar >= 0, "he sits in it on its spot");
    check(r.g.engineSabotage.active(), "with the engine in front of him");
    return true;
}

static void out_of_time() {
    Run r;
    if (!park(r)) return;
    r.g.world.timeCycle().setTime(10 * U + 0x500);
    r.frames(35);
    r.g.world.timeCycle().setTime(13 * U);
    r.frames(31);
    check(!r.failed() && r.g.cutscene && !r.g.engineSabotage.active(), "the time up, the engine goes and he is first taken out");
    r.frames(50);
    check(r.failed() && r.g.playerCar < 0 && r.g.player.pos[0] == 347873 && r.g.player.pos[1] == 570900,
          "and has failed, on foot in front of the garage");
    check(!r.g.cutscene && !r.g.screenFade.fullyFaded() && !r.g.secondaryFade.fullyFaded(), "in the light");
}

// He is through with the engine: the car leaves the garage, by itself or put outside
static bool sabotage(Run& r, bool byItself) {
    if (!park(r)) return false;
    r.g.engineSabotage.callTaskComplete();
    r.frames(2);
    check(!r.g.engineSabotage.active() && r.g.directControls.count(r.car) == 1, "the engine sabotaged, the car drives out");
    check(r.target()->pos[0] == 347873 && r.target()->pos[1] == 611860, "from the middle of the garage");
    if (byItself) r.move(351190, 559574);
    else {
        r.frames(62);
        check(r.g.cutscene && r.target()->pos[1] == 611860, "in two seconds it has not come out");
        r.frames(20);
        check(r.target()->pos[0] == 347873 && r.target()->pos[1] == 570900 && r.target()->heading() == 0, "so it is put outside");
        r.frames(30);
    }
    r.frames(4);
    check(!r.g.cutscene && !r.g.screenFade.fullyFaded() && !r.failed() && r.g.playerCar >= 0, "he is outside in the car");
    return true;
}
constexpr int32_t kBack[2] = {302243, -3696476};
static const RadarBlip* atBack(Run& r) {
    for (const RadarBlip& b : r.g.blips) if (!b.onEntity && b.pos[0] == kBack[0] && b.pos[1] == kBack[1]) return &b;
    return nullptr;
}

static void the_drive_back() {
    Run r;
    if (!sabotage(r, false)) return;
    check(atBack(r) && atBack(r)->marker == 1, "the way back is marked");
    r.g.directControls.clear();
    r.frames(125);
    check(!r.g.directControls.count(r.car), "a car that stands is left alone");
    for (int k = 0; k < 2; ++k) r.target()->vel[k] = r.target()->fwd[k] * 5;
    int waited = 0;
    while (waited < 125 && !r.g.directControls.count(r.car)) { r.frames(1); ++waited; }
    const auto pull = r.g.directControls.find(r.car);
    check(pull != r.g.directControls.end() && (pull->second.action() == DirectVehicleControl::HandbrakeLeft ||
                                               pull->second.action() == DirectVehicleControl::HandbrakeRight),
          "one that moves pulls to a side");
    r.sit(0);
    check(!atBack(r) && r.onCar() && r.onCar()->palette == 9, "out of it, back to the car");
    r.sit(r.car);
    check(atBack(r) && !r.onCar(), "and in again, back to the way");
    script::Vehicle(r.g, *r.target()).SetHealth(0xDB);
    gEventManager().event(r.target()->damagedCallbacks);
    r.frames(2);
    check(!r.failed(), "some damage is allowed");
    script::Vehicle(r.g, *r.target()).SetHealth(0x8D);
    gEventManager().event(r.target()->damagedCallbacks);
    r.frames(2);
    check(!r.failed(), "down to 141");
    script::Vehicle(r.g, *r.target()).SetHealth(0x8C);
    gEventManager().event(r.target()->damagedCallbacks);
    r.frames(2);
    check(r.failed() && !atBack(r), "but no more");
}

static void too_late_or_too_damaged() {
    {
        Run r;
        if (!sabotage(r, true)) return;
        r.sit(0);
        script::Vehicle(r.g, *r.target()).SetHealth(0x8C);
        r.sit(r.car);
        check(r.failed(), "nor may it be damaged while he is out of it");
    }
    Run r;
    if (!sabotage(r, true)) return;
    r.g.world.timeCycle().setTime(13 * U);
    r.frames(62);
    check(r.failed() && r.g.playerCar >= 0 && !atBack(r), "the deadline holds on the way back");
}

// A data folder with the outro alone: a minute's cameras, the truck's cue, the hook's and, to skip it, where it goes to
static std::string outroData() {
    std::vector<uint8_t> d;
    auto put = [&](auto v) { const size_t at = d.size(); d.resize(at + sizeof v); std::memcpy(d.data() + at, &v, sizeof v); };
    for (int32_t v : {1, 2, 2, 0, 0, 0, 1, 0}) put(v);
    const char name[16] = "TEST";
    for (char c : name) put(c);
    for (int i = 0; i < 2; ++i) {
        put((int32_t)(i ? 160 : 0));
        put((int32_t)345784); put((int32_t)-3642921); put((int32_t)(20 * U));
        put((int32_t)1); put((int32_t)0); put((int32_t)0);
        put((uint16_t)0x1000); put((uint16_t)0x2000);
    }
    for (auto [frame, id] : {std::pair<int, int>{5, 0}, {40, 1}}) { put((int32_t)frame); put((int32_t)id); }
    const uint8_t keys[2][4] = {{0, 1, 0, 0}, {0, 2, 0, 0}};
    put((int32_t)2);
    for (int i = 0; i < 2; ++i) { put((int32_t)(i ? 159 : 0)); for (uint8_t b : keys[i]) put(b); }
    const auto dir = std::filesystem::temp_directory_path() / "ctw_jaoa01_outro";
    std::filesystem::create_directories(dir);
    const uint32_t entry[3] = {Wad::hashName("CSS_JAO_A01_Outro.seq"), 0, (uint32_t)d.size()};
    std::ofstream(dir / "rom.toc", std::ios::binary).write((const char*)entry, sizeof entry);
    std::ofstream(dir / "rom.wad", std::ios::binary).write((const char*)d.data(), (std::streamsize)d.size());
    return dir.string();
}
static Vehicle* ofType(Run& r, int type) {
    for (Vehicle& v : r.g.cars) if (v.infoId == type) return &v;
    return nullptr;
}
static bool backToTheOutro(Run& r) {
    if (!sabotage(r, true)) return false;
    r.move(kBack[0], kBack[1]);
    r.player(kBack[0], kBack[1]);
    r.frames(3);
    check(r.g.cutscene && !atBack(r) && r.g.population.car == 0, "back where it stood, the last scene is on");
    for (int n = 0; n < 200 && !r.g.sequence; ++n) r.frames(1);
    check(r.g.sequence != nullptr, "its sequence plays");
    return r.g.sequence != nullptr;
}

static void passed(const std::string& data) {
    Run r(data);
    if (!backToTheOutro(r)) return;
    r.frames(3);
    check(r.g.playerCar < 0 && r.g.scriptWalk.on && !r.g.scriptWalk.walking && r.g.scriptWalk.target[1] == -3589734,
          "he leaves the car and runs");
    r.frames(5);
    Vehicle* truck = ofType(r, 0x1A);
    if (!truck) { check(false, "a truck comes"); return; }
    check(truck->seatUser[0] > 0 && r.g.carGoTos.count(truck->uid) == 1 && truck->scriptSpeed == 15, "a truck comes, driven");
    truck->pos[0] = 290447; truck->pos[1] = -3655802;
    r.frames(3);
    check(r.g.carGoTos.count(ofType(r, 0x1A)->uid) == 1, "by way of the corner");
    r.frames(50);
    truck = ofType(r, 0x1A);
    Vehicle* towed = ofType(r, 0x1C);
    check(!r.target() && towed && towed->uid != r.car, "in the dark the car is changed for another");
    if (!truck || !towed) return;
    check(towed->attachedTo() == truck->uid && truck->pos[0] == 322887 && truck->pos[1] == -3680952, "which hangs on the truck");
    check(r.g.player.pos[0] == 348651 && r.g.player.pos[1] == -3589734, "he stands and looks");
    int32_t at[3];
    const int32_t behind[3] = {0, -3 * U, 0x1800};
    truck->pos[0] += 5 * U;
    truck->setHeading((int16_t)(truck->heading() + 0x800));
    truck->vel[0] = 7 * U;
    r.frames(1);
    truck->localToWorld(behind, at);
    check(std::abs(towed->pos[0] - at[0]) < 4 && std::abs(towed->pos[1] - at[1]) < 4 && std::abs(towed->pos[2] - at[2]) < 4,
          "three units behind wherever it goes");
    // (it was turned to the truck's heading in whole degrees, so it hangs up to one off)
    check(std::abs((int16_t)(towed->heading() - truck->heading())) < 0x100 && towed->vel[0] == 7 * U, "turning with it");
    truck->setHeading((int16_t)(truck->heading() + 0x2000));
    r.frames(1);
    const int off = std::abs((int16_t)(towed->heading() - truck->heading()));
    check(off > 0x2000 - 4000 - 0x20 && off < 0x2000 - 4000 + 0x100, "but by no more than 4000 a frame");
    towed->setToPhysics(true);
    std::vector<Vehicle>& cars = r.g.cars;
    const int32_t before = truck->vel[0];
    truck->setToPhysics(true);
    Vehicle::collideCars(cars, -1, 0);
    Vehicle::collideCars(cars, -1, 1);
    check(truck->vel[0] == before, "the two do not collide");
    r.frames(20);
    check(!r.g.screenFade.fullyFaded() && r.g.carGoTos.count(truck->uid) == 1, "in the light the truck drives off");
    check(r.mission->outcome() == Mission::kRunning, "the scene goes on");
    r.frames(85);
    check(!r.g.cutscene && !ofType(r, 0x1A) && !ofType(r, 0x1C) && r.g.peds.peds.empty() && r.g.population.car == 100,
          "at its end the truck, its driver and the car are gone");
    r.frames(62);
    check(r.mission->outcome() == Mission::kPassed && r.g.stats.missionsPassed() == 1, "and the mission is passed");
}

static void passed_by_a_skip(const std::string& data) {
    Run r(data);
    if (!backToTheOutro(r)) return;
    r.frames(8);
    check(ofType(r, 0x1A) != nullptr, "the truck is on its way");
    r.g.key(SDL_SCANCODE_ESCAPE);
    r.frames(2);
    check(!r.g.sequence && ofType(r, 0x1A), "skipped, the screen first goes dark");
    r.frames(60);
    check(!ofType(r, 0x1A) && !ofType(r, 0x1C) && r.g.player.pos[0] == 348651 && r.g.player.pos[1] == -3589734 && !r.g.cutscene,
          "then he stands there with nobody else");
    r.frames(62);
    check(r.mission->outcome() == Mission::kPassed, "and has passed");
}

static void dead_in_the_outro(const std::string& data) {
    Run r(data);
    if (!backToTheOutro(r)) return;
    r.frames(8);
    r.g.player.dead = true;
    r.frames(3);
    check(r.failed() && !ofType(r, 0x1A) && !r.g.scriptWalk.on, "his death there still fails it, and the truck goes");
}

static void the_other_way() {
    Run r;
    r.frames(32);
    r.player(2126970 + 30 * U, -1711144);   // east of the car
    r.frames(37);
    r.move(1966284, -1752432);
    r.nextToCar(40);
    r.frames(3);
    TrafficTestAccess::stuck(r.g, r.car);
    r.frames(10);
    check(r.target()->pos[0] == 1966284, "a stuck car stays while the screen goes black");
    r.g.traffic.forget(r.car);
    r.frames(10);
    check(!r.failed() && r.target()->pos[0] == 1934458 && r.target()->pos[1] == -1772789,
          "then it is at its next point, which lies in the west: he waited in the east");
    r.frames(20);
    check(r.g.carGoTos.count(r.car) == 1 && !r.g.screenFade.fullyFaded(), "and it goes on in the light");
}

int main(int, char**) {
    chase();
    chase_failures();
    theft();
    out_of_time();
    the_drive_back();
    too_late_or_too_damaged();
    const std::string data = outroData();
    passed(data);
    passed_by_a_skip(data);
    dead_in_the_outro(data);
    std::filesystem::remove_all(data);
    { Run r; if (sabotage(r, true)) { r.move(kBack[0], kBack[1]); r.frames(70); check(r.mission->outcome() == Mission::kPassed, "without the scene's file it is passed too"); } }
    the_other_way();
    if (!failures) std::puts("jaoa01: ok");
    return failures ? 1 : 0;
}
