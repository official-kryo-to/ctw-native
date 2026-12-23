// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A11 (port/game/missions/kena11.cpp) from its start to passed and to each way it fails, in an empty world with
// synthetic tables: no map, no sequences, no strings of the game. People are put where they would have walked.
#define SDL_MAIN_HANDLED
#include "damage.h"
#include "game.h"
#include "lookups.h"
#include "mission.h"
#include "os/os.h"
#include "script/ped.h"
#include "script/vehicle.h"
#include "weapons.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

struct PedsTestAccess {
    static void records(Pedestrians& peds) {   // the types 1 (sub-types 0 to 4), 8 and 10
        peds.records_.clear();
        peds.firstRecord_.assign(11, 0);
        peds.firstRecord_[8] = 5;
        peds.firstRecord_[10] = 6;
        for (int i = 0; i < 7; ++i) {
            Pedestrians::Record r{};
            r.type = (uint8_t)(i < 5 ? 1 : i == 5 ? 8 : 10);
            r.subtype = (uint8_t)(i < 5 ? i : 0);
            peds.records_.push_back(r);
        }
    }
};

struct GameTestAccess {
    static void hud(Game& g) { g.updateHudText(); }
    static void text(Game& g, int id, const std::u16string& s) {
        if ((int)g.mainText_.size() <= id) g.mainText_.resize((size_t)id + 1);
        g.mainText_[(size_t)id] = s;
    }
};

namespace {
using Order = Pedestrians::Ped::Script::Order;
std::string dataDir;

VehicleInfo info() {
    VehicleInfo i{};
    const auto s16 = [&](int off, int16_t n) { std::memcpy(i.raw + off, &n, 2); };
    const auto s32 = [&](int off, int32_t n) { std::memcpy(i.raw + off, &n, 4); };
    s16(0x28, 2 * 4096); s16(0x2A, 4 * 4096); s16(0x2C, 4096); s16(0x38, 0x800);
    s32(0x50, 4096); s32(0x60, 40 * 4096); s32(0x64, 4 * 4096); s32(0x10C, 4);
    for (int seat = 0; seat < 4; ++seat) s32(0x98 + seat * 8, seat & 1 ? 0x1800 : -0x1800);   // the doors, beside it
    return i;
}

void files(const std::filesystem::path& dir) {
    static WeaponTables w{};
    for (int32_t& life : w.traceLife) life = 3;
    for (auto& weapon : w.info) weapon.scale[0] = weapon.scale[1] = 4096;   // (who holds one can walk)
    w.info[5].maxAmmo = 100; w.info[5].clip = 3; w.info[5].slot = 2;
    w.info[5].range = 30 * 4096; w.info[5].fireDelay = 6; w.info[5].reloadTime = 8;
    std::ofstream weapons(dir / "weapon_tables.bin", std::ios::binary);
    weapons.write("CTWWPN01", 8);
    weapons.write((const char*)w.info, sizeof w.info);
    weapons.write((const char*)w.defaultAmmo, sizeof w.defaultAmmo);
    weapons.write((const char*)w.traceLife, sizeof w.traceLife);
    WantedTables levels;   // (made-up thresholds, and crimes worth nothing: the level is the script's doing)
    const uint16_t thresholds[8] = {0, 1, 200, 400, 800, 1600, 3200, 6400};
    for (int i = 0; i < 8; ++i) levels.levels[i].threshold = thresholds[i];
    std::ofstream wanted(dir / "wanted_tables.bin", std::ios::binary);
    wanted.write("CTWWANT1", 8);
    wanted.write((const char*)levels.levels, sizeof levels.levels);
    wanted.write((const char*)levels.crimes, sizeof levels.crimes);
    wanted.write((const char*)levels.copCarCrimes, sizeof levels.copCarCrimes);
    const int32_t zeros[12 * 7 + 1]{};   // (cCopProperties' columns)
    wanted.write((const char*)zeros, sizeof zeros);
    SeatTables ways;   // (made up: into each front seat by its own door)
    for (auto& side : ways.plans) { side[0][0][0] = 1; side[1][0][0] = 2; }
    std::ofstream seats(dir / "seat_tables.bin", std::ios::binary);
    seats.write("CTWSEAT1", 8);
    seats.write((const char*)ways.plans, sizeof ways.plans);
    std::ofstream text(dir / "e_ken_a11.gxt", std::ios::binary);   // the mission's strings: a letter for each
    const uint16_t count = 14, length = 1;
    text.write("DS_GXT", 6);
    text.write((const char*)&count, 2);
    for (uint16_t i = 0; i < count; ++i) {
        const uint16_t letter = (uint16_t)('A' + i);
        text.write((const char*)&length, 2);
        text.write((const char*)&letter, 2);
    }
}

struct Run {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;

    explicit Run(const char* scene = nullptr) {
        PedsTestAccess::records(g.peds);
        g.vehicleInfos.assign(0x29, info());
        g.dataDir = dataDir;
        check(g.wanted.init(dataDir), "the synthetic wanted table loads");
        g.frame = 1000;
        look(1000, 1000);
        g.mission = Mission_Create("kena11");
        check(g.mission && g.mission->id() == 0x3BB, "the mission is KEN_A11");
        if (scene) check(!g.mission->testScene("nowhere") && g.mission->testScene(scene), "it knows its scenes for testing");
        g.mission->start(g);
    }
    void look(double x, double y) {
        const int32_t eye[3] = {(int32_t)(x * 4096), (int32_t)(y * 4096), 20 * 4096};
        g.view.set(eye, 0, 0xC000, 1024, 768);
    }
    void frames(int n, bool people = false) {
        while (n-- > 0) {
            ++g.frame;
            ++gEventManager().frameCounter;
            gEventManager().process();
            if (people) g.peds.update(g);
            g.mission->tick(g);
            g.script.process(g);
        }
    }
    void put(double x, double y) {
        g.player.pos[0] = (int32_t)(x * 4096); g.player.pos[1] = (int32_t)(y * 4096); g.player.pos[2] = 0;
    }
    Mission::Outcome outcome() const { return g.mission->outcome(); }
    bool says(int id) { return g.hudText.objective().findInQueue(g.mission->text(id)) != nullptr; }
    std::vector<uint32_t> people(int type) {   // the script's own, alive
        std::vector<uint32_t> out;
        for (const auto& p : g.peds.peds) if (p.type == type && p.script.on && !p.body.dead) out.push_back(p.uid);
        return out;
    }
    std::vector<uint32_t> gang() {
        std::vector<uint32_t> out;
        for (uint32_t uid : people(8)) if (g.peds.find(uid)->body.pos[1] < 450 * 4096) out.push_back(uid);
        return out;
    }
    Vehicle* gangCar() {   // with the size of a car, for them to get round
        for (Vehicle& c : g.cars) if (c.infoId == 0) { c.hx = 3686; c.hy = 9011; return &c; }
        return nullptr;
    }
    bool fights(uint32_t uid) {   // after the player wherever he goes, not from a node (cCoverPed's attack)
        const Order& o = order(uid);
        return o.kind == Order::Kill && !o.strafe && !(o.flags & 0xC00000u);
    }
    int cars(int id, bool kept = true) {
        int n = 0;
        for (const Vehicle& c : g.cars) n += c.infoId == id && c.keep == kept;
        return n;
    }
    Vehicle* car(int id) { for (Vehicle& c : g.cars) if (c.infoId == id) return &c; return nullptr; }
    int markers() {
        int n = 0;
        for (const RadarBlip& b : g.blips) n += b.marker == 4;
        return n;
    }
    void move(uint32_t uid, double x, double y) {
        const int32_t to[3] = {(int32_t)(x * 4096), (int32_t)(y * 4096), 0};
        script::Ped::Of(g, uid).SetPosition(to, false);
    }
    void hurt(uint32_t uid, int damage) {
        DamageInfo hit = DamageInfo::from(DamageInfo::LocalPlayer, 0, (uint32_t)damage, 1);
        hit.dir[1] = 4096;
        hit.weaponType = 5;
        DamageTarget target;
        target.ped = g.peds.find(uid);
        if (target.ped) Damage(g, target, hit);
    }
    void kill(uint32_t uid) {
        for (int i = 0; i < 20 && g.peds.find(uid) && !g.peds.find(uid)->body.dead; ++i) hurt(uid, 200);
        check(!g.peds.find(uid) || g.peds.find(uid)->body.dead, "he can be killed");
    }
    const Order& order(uint32_t uid) {
        static const Order none;
        const auto* p = g.peds.find(uid);
        return !p ? none : p->script.pending.kind != Order::None ? p->script.pending : p->script.cur;
    }

    void toHouse() { frames(6); }
    uint32_t toChase() {   // through the door and the scene: the runner
        toHouse();
        put(17.79, 570.87);
        frames(13);
        const auto men = people(8);
        check(men.size() == 3, "the man from the door and the two of his gang");
        for (uint32_t uid : men) if (g.peds.find(uid)->body.pos[1] > 450 * 4096) return uid;
        return 0;
    }
    std::vector<uint32_t> toBosses() {   // the runner and the gang dead
        const uint32_t runner = toChase();
        move(runner, 76, 390);
        put(80, 400);
        frames(8);
        for (uint32_t uid : people(8)) kill(uid);
        frames(4);
        const auto men = people(8);
        check(men.size() == 2 && says(0x537), "the last of them dead, two bosses come");
        return men;
    }
};

void drive() {   // the way to the house, and the accident on it
    Run r;
    Game& g = r.g;
    r.frames(2);
    check(g.scriptCutscene && g.player.pos[0] == (int32_t)(325.63 * 4096) && g.player.pos[1] < -62 * 4096,
          "it opens in Kenny's house with a scene");
    r.frames(4);
    check(!g.scriptCutscene && r.says(0x533), "after it the player is told to go to the house");
    bool marked = false;
    for (const RadarBlip& b : g.blips) marked |= b.marker == 1 && b.pos[0] == 72867 && b.pos[1] == 2338283 && b.markerSize == 0x3000;
    check(marked, "and the house is marked");

    check(g.cars.empty(), "nothing has happened on the way yet");
    r.put(300, 180);
    r.frames(4);
    check(r.cars(0x15) == 2 && r.cars(0x12) == 3 && r.cars(8) == 1 && r.cars(6) == 1 && r.people(10).size() == 3 &&
          r.people(1).size() == 2 && g.scriptProps.size() == 1,
          "120 units away two wrecks, three police cars and their men, an ambulance and a fire engine stand there");
    if (!r.car(8) || !r.car(0x15) || !r.car(6)) return;
    check(r.car(0x15)->health() == 0x78 && g.peds.find((uint32_t)r.car(8)->seatUser[0])->subtype == 4,
          "the wrecks are nearly done for, and a medic drives the ambulance");
    r.put(300, 240);
    r.frames(3);
    check(r.car(0x15)->health() == 0x14, "at 60 units the first wreck burns");
    const uint32_t cop = r.people(10)[0];
    const int before = script::Ped::Of(g, cop).GetHeading();
    r.frames(125);
    check(script::Ped::Of(g, cop).GetHeading() != before, "the policemen look about");
    check(script::Vehicle(g, *r.car(8)).AreRoofLightsActive(), "the ambulance leaves with its lights on");
    check(g.wanted.level() == 0, "nobody wants the player");
    r.hurt(cop, 5);
    r.frames(2);
    check(g.wanted.level() == 1 && r.people(10).size() == 2, "until he hurts one of them, who is then the city's");
    g.wanted.scriptSetLevel(0, false, true, true);
    r.put(-300, 240);
    r.frames(3);
    check(r.cars(8) == 0 && r.cars(8, false) == 1, "200 units away the ambulance is ordinary traffic");
    r.frames(3);
    check(r.cars(0x15) == 0 && r.cars(0x12) == 0 && r.cars(6) == 0 && r.people(10).empty() && g.scriptProps.empty(),
          "400 units away all of it is let go");

    g.cars.emplace_back();
    g.cars.back().uid = 0x7000;
    g.playerCar = (int)g.cars.size() - 1;
    g.cars.back().pos[0] = 50 * 4096; g.cars.back().pos[1] = 572 * 4096;
    r.frames(3);
    check(r.says(0x534), "by the house he is told to leave his car");
    r.put(50, 572);
    g.playerCar = -1;
    r.frames(3);
    check(g.hudText.currentHelp() || g.hudText.help().head(), "and out of it how to walk softly");
}

void chaseFails() {
    {
        Run r;
        const uint32_t runner = r.toChase();
        check(!r.g.scriptCutscene && r.says(0x536), "out of sight the player is told to keep up");
        const Order& o = r.order(runner);
        check(o.kind == Order::GoTo && o.point[0] == 154337 && o.point[1] == 2201640 && (o.flags & 0x20000000) && r.markers() == 1,
              "the man runs to the first point of his way, marked on the radar");
        r.move(runner, 37.68, 537.51);
        r.frames(3);
        check(r.order(runner).point[0] == 157040, "and from there to the next");
        r.kill(runner);
        r.frames(3);
        check(r.outcome() == Mission::kFailed, "killed before he leads the player anywhere, the mission is failed");
    }
    {
        Run r;
        r.toChase();
        r.put(17, 700);
        r.frames(8);
        check(r.outcome() == Mission::kFailed, "lost by more than 125 units: failed");
    }
    {
        Run r;
        r.toHouse();
        r.g.player.dead = true;
        r.frames(3);
        check(r.outcome() == Mission::kFailed, "the player's death fails it");
        bool marked = false;
        for (const RadarBlip& b : r.g.blips) marked |= b.marker == 1;
        check(!marked, "and takes the marker of the house away");
    }
}

void runnerFights() {
    Run r;
    const uint32_t runner = r.toChase();
    const double way[5][2] = {{37.68, 537.51}, {38.34, 511.91}, {42.39, 483.64}, {55.06, 458.51}, {75.73, 444.04}};
    for (const auto& p : way) { r.put(p[0], p[1] + 20); r.move(runner, p[0], p[1]); r.frames(3); }
    check(r.order(runner).point[1] == 1598464, "the last point is in the alley");
    r.put(75, 430);
    r.move(runner, 76.67, 390.25);
    r.frames(3);
    check(r.order(runner).kind == Order::Idle, "there he waits");
    check(r.g.peds.find(runner)->script.constraint != nullptr, "and does not leave it");
    r.put(80, 400);
    bool sidestep = false, follows = false, fights = false;
    for (int i = 0; i < 120; ++i) {
        r.frames(1);
        const Order& o = r.order(runner);
        follows |= o.kind == Order::GoTo && o.who.kind == Pedestrians::Target::OfPlayer;
        sidestep |= o.kind == Order::GoTo && o.who.kind == Pedestrians::Target::None;
        fights |= o.kind == Order::Kill && o.target == Pedestrians::kPlayerTarget;
    }
    check(fights, "he goes for him");
    check(follows && sidestep, "until the player is among them: then he comes at him from side to side");
    check(r.outcome() == Mission::kRunning, "and it goes on");
}

void gangFight() {
    Run r;
    r.toChase();
    check(r.markers() == 1, "the gang is not on the radar yet");
    uint32_t goon = 0;
    for (uint32_t uid : r.people(8)) if (r.g.peds.find(uid)->body.pos[1] < 450 * 4096) goon = uid;
    check(r.order(goon).kind == Order::LookAround, "they look about them");
    r.hurt(goon, 5);
    r.frames(3);
    r.put(92, 395);   // before the car, neither too near for its cover nor too far for a shot
    check(r.markers() == 3 && r.says(0x537), "one of them hurt, they are, and the player is to kill them all");
    const auto gang = r.gang();
    if (gang.size() != 2 || !r.gangCar()) { check(false, "there are two of them and a car"); return; }
    bool hides[2] = {}, shoots[2] = {};
    for (int i = 0; i < 600; ++i) {
        r.frames(1, true);
        for (int k = 0; k < 2; ++k) {
            const Order& o = r.order(gang[k]);
            hides[k] |= o.kind == Order::Crouch;
            shoots[k] |= hides[k] && o.kind == Order::Kill && o.target == Pedestrians::kPlayerTarget;
        }
        r.g.player.dead = false;
        r.g.player.health = 100;
    }
    check(hides[0] && hides[1], "both take cover behind the car");
    check(shoots[0] && shoots[1], "and come out of it to shoot at the player");
    r.kill(goon);
    r.frames(3);
    check(r.markers() == 2 && r.outcome() == Mission::kRunning, "a dead one's marker goes");
    const uint32_t other = gang[0] == goon ? gang[1] : gang[0];
    r.frames(30);
    check(r.order(other).kind == Order::Kill, "and their cover with him: the other goes for the player");
}

void gangLosesCar() {   // shot up, it is no cover
    Run r;
    r.toChase();
    const auto gang = r.gang();
    if (gang.size() != 2) { check(false, "there are two of them"); return; }
    Vehicle* car = r.gangCar();
    r.hurt(gang[0], 5);
    r.frames(3);
    r.put(92, 395);
    const auto hiding = [&](uint32_t uid) { return r.order(uid).kind == Order::Crouch; };
    int i = 0;
    for (; i < 600 && !(hiding(gang[0]) && hiding(gang[1])); ++i) { r.frames(1, true); r.g.player.dead = false; r.g.player.health = 100; }
    check(i < 600, "both are behind the car");
    if (!car) { check(false, "the gang's car stands there"); return; }
    const auto hit = [&](int health) {
        car->setHealth((unsigned)health, true);
        gEventManager().event(car->damagedCallbacks);
        r.frames(20);
    };
    hit(0x32);
    check(!r.fights(gang[0]) && !r.fights(gang[1]), "a car with some life in it is cover still");
    hit(0x31);
    check(r.fights(gang[0]) && r.fights(gang[1]), "one about to burn is not: they come for the player");
}

void bosses() {   // to the end, the last one going on foot
    Run r;
    Game& g = r.g;
    const auto men = r.toBosses();
    if (men.size() != 2) return;
    Vehicle* car = r.car(1);
    check(car && car->keep && g.peds.find(men[0])->vehicle == car->uid && g.peds.find(men[1])->vehicle == car->uid,
          "they come in one car");
    r.frames(0xB4 + 14);
    const auto after = [&](uint32_t uid) { return r.order(uid).kind == Order::Kill && r.order(uid).target == Pedestrians::kPlayerTarget; };
    check(after(men[0]) && r.order(men[1]).kind == Order::ExitVehicle, "after six seconds they get out, the driver to fight");
    r.frames(80, true);
    check(!g.peds.find(men[0])->vehicle && !g.peds.find(men[1])->vehicle, "and stand in the alley");
    check(after(men[0]) && after(men[1]), "both after the player");
    for (uint32_t uid : men) check(g.peds.find(uid)->script.constraint != nullptr, "from inside the alley");
    int sides = 0, stands = 0;
    for (int i = 0; i < 250; ++i) { r.frames(1); (r.order(men[1]).strafe ? sides : stands) += after(men[1]); }
    check(sides >= 20 && stands >= 0x4B, "in turns: a fight where he is, then from side to side");
    script::Ped::Of(g, men[1]).RemoveAllWeapons();
    gEventManager().event(g.peds.find(men[1])->handles.whenOutOfAmmo);
    r.frames(2);
    check(script::Ped::Of(g, men[1]).GetWeapon(2) == 5 && script::Ped::Of(g, men[1]).GetAmmo(2) == 0x32, "out of rounds he has his pistol again");
    // the player in their car, and no other left: nothing for him to take (his own would do, even a wreck)
    for (size_t i = 0; i < g.cars.size(); ++i) {
        if (g.cars[i].infoId != 1) { g.cars[i].setReplicatedHealth(0, true); continue; }
        g.cars[i].pos[0] = 80 * 4096; g.cars[i].pos[1] = 400 * 4096;
        g.playerCar = (int)i;
    }
    r.move(men[1], 76, 400);
    r.kill(men[0]);
    r.frames(3);
    check(r.outcome() == Mission::kRunning && r.says(0x538) && r.markers() == 1, "one dead, the other runs for it");
    check(!g.peds.find(men[1])->script.constraint, "the alley no longer holds him");
    check(r.order(men[1]).kind == Order::GoTo && r.order(men[1]).point[0] == 308224 && (r.order(men[1]).flags & 0x20000000),
          "out by the nearer end of the alley");
    r.move(men[1], 75.25, 411.49);
    r.frames(3);
    check(r.order(men[1]).point[1] == 1817845, "past its corner");
    r.move(men[1], 75.41, 443.81);
    r.frames(3);
    check(r.order(men[1]).kind == Order::Flee, "and then anywhere away from the player");
    g.playerCar = -1;
    r.put(75, 600);
    r.frames(3);
    check(r.says(0x539) && r.outcome() == Mission::kRunning, "at 150 units the player is told that he gets away");
    r.put(75, 500);
    r.frames(3);
    r.kill(men[1]);
    r.frames(20);
    check(r.outcome() == Mission::kRunning, "his death is not yet the end");
    r.frames(15);
    check(r.outcome() == Mission::kPassed && g.actStructure.isMissionPassed(g, 0x3BB), "a second later the mission is passed");
}

void startsAtBosses() {   // --scene boss
    Run r("boss");
    r.frames(6);
    check(r.people(8).size() == 2 && r.car(1) && !r.g.cutscene, "asked for the bosses, they are there without the chase");
    check(r.g.player.pos[0] == 81 * 4096 && r.g.player.pos[1] == 383 * 4096, "and the player waits in the alley");
}

void bossDrivesOff() {   // with a car in the alley he gets in and is off in it
    Run r;
    Game& g = r.g;
    const auto men = r.toBosses();
    if (men.size() != 2) return;
    r.frames(0xB4 + 14);
    r.frames(80, true);
    r.kill(men[0]);
    Vehicle* car = nullptr;   // the first in the alley: the gang's
    for (Vehicle& c : g.cars) if (!car && c.infoId == 0) car = &c;
    check(car, "the gang's car stands there");
    if (!car) return;
    const uint32_t uid = car->uid;
    const auto his = [&]() -> Vehicle& { for (Vehicle& c : g.cars) if (c.uid == uid) return c; return g.cars[0]; };
    r.move(men[1], his().pos[0] / 4096. - 5, his().pos[1] / 4096.);
    r.put(80, 340);
    r.frames(3);
    check(r.order(men[1]).kind == Order::EnterVehicle && r.order(men[1]).getIn.vehicle == uid &&
          his().seatBooked[0] == men[1], "the last boss is told to get in at the wheel");
    for (int i = 0; i < 300 && g.peds.find(men[1])->vehicle != uid; ++i) r.frames(1, true);
    check(his().seatUser[0] == (int)men[1], "he walks to the car and gets in");
    check(!r.says(0x539) && r.outcome() == Mission::kRunning, "and the player is still after him");
    r.frames(3);
    check(g.carGoTos.count(uid) && his().scriptSpeed == 26, "then he drives for the end of the alley");
    const auto carTo = [&](double x, double y) { his().pos[0] = (int32_t)(x * 4096); his().pos[1] = (int32_t)(y * 4096); };
    const bool north = his().fwd[1] > 0;
    r.put(80, north ? 420 : 350);
    if (north) carTo(75.25, 411.49); else carTo(74.42, 352.44);
    r.frames(4);
    check(g.carGoTos.count(uid), "past the first point he makes for the next");
    if (north) carTo(75.41, 443.81); else carTo(75.30, 327.36);
    r.frames(4);
    if (!north) { check(g.carGoTos.count(uid), "and the third"); carTo(144.32, 325.89); r.frames(4); }
    check(!g.carGoTos.count(uid) && script::Ped::Of(g, men[1]).GetDamageTakenMultiplier() == 0x78, "and then anywhere");

    const auto hit = [&](int type, int health) {
        his().setHealth((unsigned)health, true);
        his().lastDamageType = (uint8_t)type;
        gEventManager().event(his().damagedCallbacks);
        r.frames(2);
    };
    const int whole = his().health();
    hit(1, whole - 10);
    check(!g.directControls.count(uid) && his().health() == whole - 10, "a shot does not throw him");
    hit(8, whole - 20);
    check(g.directControls.count(uid) && his().health() == whole - 50, "run into, he loses hold of the car, which suffers for it");
    Vehicle::Controls yoke;
    if (g.directControls.count(uid)) g.directControls.at(uid).process(his(), 1, yoke);
    check(yoke.handbrake && (yoke.steer == 0x1000 || yoke.steer == -0x1000), "on the handbrake with the wheels hard over");
    g.directControls.clear();
    r.frames(0x30);
    hit(8, 0x78);
    check(g.directControls.count(uid) && his().health() == 0x73, "a second and a half later he can be again, never below 0x73 by it");
    g.directControls.clear();
    r.frames(0x30);
    check(!g.directControls.count(uid), "but with the car so far gone he stops for a fight instead");
    script::Vehicle(g, his()).Explode();
    check(his().dead(), "the car can be blown up");
    g.peds.releaseOccupants(g, his(), true);   // (as Game does with a car that has just died)
    r.frames(1, true);
    r.frames(40);
    check(r.outcome() == Mission::kPassed, "and he in it: the mission is passed as on foot");
}

void bossTakesCar() {   // lost on the way to it, the mission is failed
    Run r;
    const auto men = r.toBosses();
    if (men.size() != 2) return;
    r.frames(0xB4 + 14);
    r.frames(80, true);
    r.move(men[1], 76, 400);
    r.kill(men[0]);
    r.frames(3);
    check(r.g.peds.find(men[1])->script.weapons && script::Ped::Of(r.g, men[1]).GetDamageTakenMultiplier() == 0x4B,
          "the last boss is harder to kill once he makes for a car");
    r.put(76, 610);
    r.frames(3);
    check(r.outcome() == Mission::kFailed, "more than 200 units away he is lost");
}

// Launched as the game does it: its objectives are in the brief until the next launch, and after a failed chase the
// second try can skip the drive: the player is put by the house and goes on from there
void secondTry() {
    Run r;
    Game& g = r.g;
    GameTestAccess::text(g, 0x166, u"Touch here to skip");
    GameTestAccess::text(g, 0x3BB, u"name");
    const auto inBrief = [&](int id) {
        for (const BriefNode* n = g.hudText.brief.tree().head(); n; n = n->getNext(true)) if (n->text == g.mission->text(id)) return true;
        return false;
    };
    const auto until = [&](auto done, int limit) {
        for (int i = 0; i < limit && !done(); ++i) {
            r.frames(1);
            g.screenFade.tick();
            g.secondaryFade.tick();
            GameTestAccess::hud(g);
        }
        return (bool)done();
    };
    g.mission.reset();
    check(g.startMission("kena11"), "it is launched");
    r.toHouse();
    check(inBrief(0x531) && !inBrief(0x532), "the way to the house is in the brief");
    r.toChase();
    check(inBrief(0x531) && inBrief(0x532), "then the chase too");
    g.player.dead = true;
    r.frames(3);
    check(r.outcome() == Mission::kFailed, "he dies in it");
    g.player.dead = false;
    g.mission.reset();
    g.cutscene = g.scriptCutscene = true;   // (cMissionLauncher::DoLaunch, before the launch)
    check(g.startMission("kena11") && !inBrief(0x531) && !inBrief(0x532), "the next launch clears the brief");
    check(until([&] { return g.tripSkip.displaying() && g.hudText.boxTakesTouch(); }, 300), "and the drive may be skipped");
    r.put(300, 180);
    HostPad pad;
    pad.connected = pad.lb = pad.up = true;
    Host_TestPad(&pad);
    until([&] { return !g.tripSkip.displaying(); }, 3);
    Host_TestPad(nullptr);
    check(until([&] { return g.player.pos[0] == 260382 && g.player.pos[1] == 2345123; }, 40), "he is on the road by the house");
    check(g.player.heading() == (int16_t)(-90 * 0xB6) && g.screenFade.level() == 16 * 4096, "facing it, while the screen is black");
    check(until([&] { return g.screenFade.level() == 0; }, 80) && r.outcome() == Mission::kRunning, "then he sees it");
    r.put(17.79, 570.87);
    until([&] { return r.people(8).size() == 3; }, 30);
    check(r.people(8).size() == 3 && inBrief(0x532), "and at its door the chase begins");
}
}

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-kena11-synthetic";
    std::filesystem::create_directories(dir);
    files(dir);
    dataDir = dir.string();
    check(Weapons_Init(dataDir), "the synthetic weapon table loads");
    check(LoadSeatTables(dataDir), "the made-up ways into a car load");
    gEventManager().init();
    drive();
    chaseFails();
    runnerFights();
    gangFight();
    gangLosesCar();
    bosses();
    startsAtBosses();
    bossDrivesOff();
    bossTakesCar();
    secondTry();
    std::filesystem::remove_all(dir);
    SDL_Quit();
    if (!failures) std::puts("kena11_test: ok");
    return failures ? 1 : 0;
}
