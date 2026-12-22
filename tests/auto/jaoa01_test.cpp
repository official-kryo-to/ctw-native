// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// JAO_A01 up to the garage, on synthetic vehicles without a map: the car made and followed along its route, its driver
// gone, the theft, the way to the garage, the garage taking the car in, the deadline and each way to fail. The test moves
// the cars itself.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "script/vehicle.h"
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

    Run() {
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
            gEventManager().process();
            if (mission->finished()) return;
            mission->tick(g);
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
        for (size_t i = 0; i < g.cars.size(); ++i) if (g.cars[i].uid == uid) g.playerCar = (int)i;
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

// The contact's garage, among synthetic ones, takes the car in; the time runs out where the sabotage would be
static void the_garage() {
    Run r;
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
    if (!r.target() || !r.g.onHotwire) { check(false, "he is in the car"); return; }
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

    r.g.world.timeCycle().setTime(10 * U + 0x500);
    r.frames(35);
    r.g.world.timeCycle().setTime(13 * U);
    r.frames(31);
    check(!r.failed() && r.g.cutscene, "the time up, he is first taken out");
    r.frames(50);
    check(r.failed() && r.g.playerCar < 0 && r.g.player.pos[0] == 347873 && r.g.player.pos[1] == 570900,
          "and has failed, on foot in front of the garage");
    check(!r.g.cutscene && !r.g.screenFade.fullyFaded() && !r.g.secondaryFade.fullyFaded(), "in the light");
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
    the_garage();
    the_other_way();
    if (!failures) std::puts("jaoa01: ok");
    return failures ? 1 : 0;
}
