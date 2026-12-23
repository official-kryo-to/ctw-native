// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The scene around a sequence (port/game/script/cutscenebookend.h) on synthetic data: people to their places, the camera to
// the first key, the callback, what is in the way, the time-out, the door; then the second mission's two weapon scenes.
#define SDL_MAIN_HANDLED
#define private public
#include "game.h"
#undef private
#include "os/wad.h"
#include "script/cutscenebookend.h"
#include "script/prop.h"
#include "script/world.h"
#include "sequence.h"
#include "weapons.h"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

std::unique_ptr<Mission> KenA02_Create();

struct CollisionTestAccess {
    static void floor(Collision& col, int cx, int cy, const int32_t at[3]) {
        if (col.world_.empty()) col.world_.assign(10000 * 4, 0);
        auto c = std::make_unique<Collision::Cell>();
        c->loaded = true;
        c->groundMap.assign(400, 0x55);
        c->boxes.push_back({at[0], at[1], -4096, 100 * 4096, 100 * 4096, 4096, 0, 0});
        col.cells_[cx * 100 + cy] = std::move(c);
    }
};
struct PedsTestAccess {
    static void records(Pedestrians& peds, std::vector<Pedestrians::Record> records, std::vector<uint16_t> first) {
        peds.records_ = std::move(records);
        peds.firstRecord_ = std::move(first);
    }
    static void frame(Game& g) {
        for (auto& p : g.peds.peds) {
            if (!p.script.on || p.vehicle) continue;
            g.peds.scriptOrders(g, p);
            g.peds.scriptStep(g, p);
            p.body.advance(&g.collision, true);
        }
    }
};
namespace script {
struct CutsceneBookendTestAccess {
    static int state(const CutsceneBookend& b, int i) { return b.movers_[i].state; }
    static const int32_t* target(const CutsceneBookend& b, int i) { return b.movers_[i].target; }
};
}
using Access = script::CutsceneBookendTestAccess;

constexpr int U = 4096;
static const int32_t kBase[3] = {-2900 * U, -1975 * U, 0};   // sector (12, 10)
struct At { int32_t p[3]; operator const int32_t*() const { return p; } };
static At at(int x, int y) { return {{kBase[0] + x * U, kBase[1] + y * U, 0}}; }
static double gap(const int32_t a[3], const int32_t b[3]) { return std::hypot((double)a[0] - b[0], (double)a[1] - b[1]) / U; }

static std::vector<uint8_t> sequenceFile(std::initializer_list<std::pair<int, int>> callbacks, int length) {
    std::vector<uint8_t> d;
    auto put = [&](auto v) { const size_t n = d.size(); d.resize(n + sizeof v); std::memcpy(d.data() + n, &v, sizeof v); };
    for (int32_t v : {1, 2, (int)callbacks.size(), 0, 0, 0, 0, 0}) put(v);
    const char name[16] = "TEST";
    for (char c : name) put(c);
    for (int i = 0; i < 2; ++i) {
        put((int32_t)(i ? length : 0));
        for (int k = 0; k < 3; ++k) put((int32_t)(kBase[k] + (k == 2 ? 20 * U : 0)));
        put((int32_t)1); put((int32_t)0); put((int32_t)0);
        put((uint16_t)0x1000); put((uint16_t)0x2000);
    }
    for (auto [frame, id] : callbacks) { put((int32_t)frame); put((int32_t)id); }
    return d;
}
static std::shared_ptr<Sequence> sequence(std::initializer_list<std::pair<int, int>> callbacks = {}) {
    auto s = std::make_shared<Sequence>();
    check(s->parse(sequenceFile(callbacks, 60), "test.seq"), "the synthetic sequence parses");
    return s;
}

// a frame in the game's order, with the player's walk to scriptWalk.target as the game steers it
static bool blocked;   // something the player cannot get past
static void frame(Game& g) {
    g.updateSequence();
    g.globalFader.tick();
    g.screenFade.tick();
    g.secondaryFade.tick();
    g.cutsceneBookend.tick();
    gEventManager().frameCounter++;
    gEventManager().process();
    if (g.mission) g.mission->tick(g);
    if (g.scriptWalk.on) {
        const double d = gap(g.scriptWalk.target, g.player.pos);
        if (d < 0.5) g.scriptWalk.on = false;
        else if (!blocked) for (int k = 0; k < 2; ++k)
            g.player.pos[k] += (int32_t)((g.scriptWalk.target[k] - g.player.pos[k]) / d * (g.scriptWalk.walking ? 0.1 : 0.2));
    }
    PedsTestAccess::frame(g);
    g.script.process(g);
    ++g.frame;
}
static void frames(Game& g, int n) { while (n-- > 0) frame(g); }

static script::Ped ped(Game& g, int x, int y) {
    script::Ped p = script::CreatePed(g, 1);
    p.SetPosition(at(x, y), true);
    return p;
}
static Vehicle& car(Game& g, int x, int y, uint32_t uid) {
    g.cars.emplace_back();
    Vehicle& c = g.cars.back();
    c.uid = uid;
    const At where = at(x, y);
    std::copy(where.p, where.p + 3, c.pos);
    const int16_t rows[3][3] = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}};
    std::copy(rows[0], rows[0] + 3, c.right);
    std::copy(rows[1], rows[1] + 3, c.fwd);
    std::copy(rows[2], rows[2] + 3, c.up);
    c.hx = U; c.hy = 2 * U; c.hz = U;
    return c;
}
static void stand(Game& g, int x, int y) {
    const At where = at(x, y);
    std::copy(where.p, where.p + 3, g.player.pos);
    std::fill(g.player.vel, g.player.vel + 3, 0);
    g.scriptWalk.on = false;
    g.seqCamera = {};
    g.cars.clear();
    blocked = false;
}

static void toTheirPlaces(Game& g, ScriptCallbackOwner& owner) {
    stand(g, 0, 0);
    script::Ped p = ped(g, 0, 5);
    auto seq = sequence();
    auto& b = g.cutsceneBookend;
    int done = 0;
    b.Reset(g, seq);
    check(b.AddEntity(script::SimpleMover::OfPlayer(g), at(6, 0), at(6, 9)) == 0 && b.AddEntity(p, at(5, 5), 90) == 1, "two in the scene");
    check(Access::target(b, 0)[0] == at(7, 0).p[0] && Access::target(b, 0)[1] == at(7, 0).p[1], "the way goes a unit past the place");
    b.Start(owner.call([&] { ++done; }), 300, true, -1, false, false, true);
    check(g.scriptWalk.on && g.scriptWalk.walking && g.scriptWalk.target[0] == at(7, 0).p[0], "the player walks to his place");
    check(g.seqCamera.active && g.seqCamera.eye[2] != 20 * U, "the camera is on its way to the first key");
    frames(g, 20);
    check(!done && gap(p.AsPed()->body.pos, at(0, 5)) > 0.5, "the ped walks too");
    int n = 20;
    while (!done && n < 300) { frame(g); ++n; }
    check(done == 1 && !b.failed(), "the callback comes when they are there");
    check(n >= 45 && g.seqCamera.eye[2] == 20 * U, "and not before the camera is");
    check(gap(g.player.pos, at(7, 0)) <= 1 && gap(p.AsPed()->body.pos, at(6, 5)) <= 1.01, "both are at their places");
    check(!g.scriptWalk.on && std::abs(g.player.fwd[0]) < 40 && g.player.fwd[1] > 4000 && p.AsPed()->body.fwd[0] > 4000,
          "and look where they should");
    check(g.screenFade.level() == 0, "the screen stays clear");
    frames(g, 320);
    check(done == 1 && !b.failed(), "the time-out goes with the scene");
    b.Release();
    check(g.peds.find(p.uid())->handles.references == 1, "Release gives the handles back");
}

static void outOfTime(Game& g, ScriptCallbackOwner& owner) {
    stand(g, 0, 0);
    script::Ped p = ped(g, 0, 5);
    auto seq = sequence();
    auto& b = g.cutsceneBookend;
    int done = 0;
    b.Reset(g, seq);
    b.AddEntity(script::SimpleMover::OfPlayer(g), at(20, 0), at(20, 9));
    b.AddEntity(p, at(20, 5), 90, true);
    blocked = true;
    b.Start(owner.call([&] { ++done; }), 60, true, -1, false, true, false);
    check(!g.seqCamera.active && !g.scriptWalk.walking, "no flight asked for, and they run");
    frames(g, 59);
    check(!b.failed(), "a frame before the time is over");
    frame(g);
    check(b.failed() && !done, "after it the scene is lost");
    int n = 0;
    while (g.player.pos[0] == at(0, 0).p[0] && n < 40) { frame(g); ++n; }
    check(g.screenFade.level() == 16 * U, "they are moved while the screen is black");
    check(std::abs(gap(g.player.pos, at(20, 0)) - 6) < 0.3 && g.scriptWalk.on && g.scriptWalk.target[0] == at(20, 0).p[0] &&
          g.scriptWalk.walking, "the player walks the last six units");
    check(gap(p.AsPed()->body.pos, at(20, 5)) < 0.1, "one who is `still` is there already");
    check(g.seqCamera.active && g.seqCamera.eye[2] == 20 * U, "the camera is at the first key");
    blocked = false;
    n = 0;
    while (!done && n < 200) { frame(g); ++n; }
    check(done == 1 && n > 60 && g.screenFade.level() == 0, "the callback comes two seconds later, the screen clear again");
    check(gap(g.player.pos, at(20, 0)) < 1, "the player is at his place");
    b.Release();
}

static void inTheWay(Game& g, ScriptCallbackOwner& owner) {
    auto& b = g.cutsceneBookend;
    auto seq = sequence();
    const int32_t half[3] = {5 * U, 5 * U, 0};
    auto start = [&](int x) {
        b.Reset(g, seq);
        b.AddEntity(script::SimpleMover::OfPlayer(g), at(x, 0), at(x, 9));
        b.AddArea(at(40, 0), half);
        b.Start(owner.call([] {}), 300, true, -1, false, false, false);
        return !b.failed();
    };
    stand(g, 0, 0);
    car(g, 47, 0, 1);
    check(start(2), "a car beside the area is not in it, however near");
    g.cars[0].pos[0] = at(45, 0).p[0];
    check(!start(2), "a car over its edge is");
    g.cars[0].keep = true;
    check(start(2), "unless a script holds it");
    g.cars[0].keep = false;
    // turned by 45 degrees at the corner: boxes that overlap on the world's axes and do not meet
    const int16_t turned[2][3] = {{2896, -2896, 0}, {2896, 2896, 0}};
    std::copy(turned[0], turned[0] + 3, g.cars[0].right);
    std::copy(turned[1], turned[1] + 3, g.cars[0].fwd);
    g.cars[0].hy = 3 * U; g.cars[0].hx = U / 4;
    g.cars[0].pos[0] = at(46, 0).p[0]; g.cars[0].pos[1] = at(0, 7).p[1];
    std::swap(g.cars[0].fwd[0], g.cars[0].right[0]);
    g.cars[0].fwd[0] = -2896; g.cars[0].right[0] = 2896; g.cars[0].right[1] = 2896;
    check(start(2), "the car's own axes separate it from the corner");
    g.cars[0].pos[0] = at(44, 0).p[0]; g.cars[0].pos[1] = at(0, 5).p[1];
    check(!start(2), "nearer it cuts the corner");
    stand(g, 0, 0);
    car(g, 12, 0, 2);
    check(!start(17), "a car on the way");
    int n = 0;
    while (!g.cars.empty() && n < 40) { frame(g); ++n; }
    check(g.cars.empty() && g.screenFade.level() == 16 * U, "it is gone while the screen is black");
    frames(g, 100);
    check(g.screenFade.level() == 0 && gap(g.player.pos, at(17, 0)) < 1, "and the player there");
    b.Release();
}

static void theDoor(Game& g, ScriptCallbackOwner& owner) {
    stand(g, 0, 0);
    script::Ped p = ped(g, 30, 30);
    auto seq = sequence();
    auto& b = g.cutsceneBookend;
    int done = 0;
    b.Reset(g, seq);
    const int i = b.AddEntity(p, at(10, 0), 0, true);
    b.SetDoor(i, at(10, 10), 0, true);   // the inside is to its south
    const size_t doors = g.doors.size();
    b.Start(owner.call([&] { ++done; }), 900, true, -1, false, false, false);
    check(g.doors.size() == doors + 1 && gap(p.AsPed()->body.pos, at(10, 7)) < 0.01 && Access::state(b, i) == 1,
          "she starts three units inside the door");
    check(p.AsPed()->body.collisionProof, "and passes the wall");
    int n = 0;
    double furthest = 0;
    while (!done && n < 900) {
        frame(g);
        ++n;
        furthest = std::max(furthest, (p.AsPed()->body.pos[1] - at(10, 10).p[1]) / (double)U);
    }
    check(furthest > 1.9, "she comes out by it");
    check(done == 1 && !b.failed() && g.doors.size() == doors && !p.AsPed()->body.collisionProof, "the door goes and she is solid again");
    check(gap(p.AsPed()->body.pos, Access::target(b, i)) <= 1.2, "then she walks to her place");
    b.Release();
}

static void afterTheSequence(Game& g, ScriptCallbackOwner& owner) {
    stand(g, 0, 0);
    auto seq = sequence({{29, Sequence::kFadeOutCheck}});
    seq->setCallback(Sequence::kFadeOutCheck, [] {});
    g.playSequence(seq);
    frames(g, 10);
    const int before = seq->framesRemaining();
    auto& b = g.cutsceneBookend;
    int done = 0;
    b.Reset(g, seq);
    b.AddEntity(script::SimpleMover::OfPlayer(g), at(1, 0), at(1, 9));
    b.Start(owner.call([&] { ++done; }), 300, false, -1, false, false, true);
    check(seq->restoreComic && seq->framesRemaining() == before + 30, "the camera left out is played after all");
    frames(g, 30);
    check(!done && Access::state(b, 0) == 3, "he is there, and waits for the camera");
    frames(g, 30);
    check(done == 1 && !b.failed(), "then it goes on");
    b.Release();
    g.stopSequence();
}

static void theWater(Game& g, ScriptCallbackOwner& owner) {
    stand(g, 0, 0);
    auto seq = sequence();
    auto& b = g.cutsceneBookend;
    b.Reset(g, seq);
    b.AddEntity(script::SimpleMover::OfPlayer(g), at(12, 0), at(12, 9));
    b.Start(owner.call([] {}), 300, true, 10, false, false, true);
    check(g.seqCamera.active && g.seqCamera.eye[2] == 20 * U && !g.scriptWalk.on, "a delay: the camera is there first");
    frames(g, 11);
    check(g.scriptWalk.on && !b.failed(), "then he sets off");
    g.player.inWater = true;
    frame(g);
    check(b.failed(), "one who falls into the water has lost the scene");
    g.player.inWater = false;
    b.Stop();
    check(!g.scriptWalk.on, "a mission that ends leaves nobody walking");
    frames(g, 60);
}

struct PropTestAccess {
    static void dummy(PropLibrary& lib) {   // the prop 112, of the kinds 8 and 9
        lib.defs_.resize(113);
        PropLibrary::Kind kind{};
        kind.health = 100; kind.bulletDamage = kind.meleeDamage = true;
        lib.kinds_.assign(10, kind);
    }
};

// The second mission, from its way into the dojo to the tutorial, and its second weapon scene
static void theSecondMission(Game& g, const std::filesystem::path& dir) {
    // (callbacks: 0 and 1 early, the end after the scene's walks)
    const std::vector<uint8_t> files[2] = {sequenceFile({{5, 0}, {20, 1}, {250, 3}}, 260), sequenceFile({{5, 0}, {6, 1}, {150, 2}}, 340)};
    const char* names[2] = {"CSS_KEN_A02_WeaponIntro.seq", "CSS_KEN_A02_WeaponOutro.seq"};
    struct Entry { uint32_t hash, offset, size; } toc[2];
    std::ofstream wad(dir / "rom.wad", std::ios::binary);
    for (int i = 0; i < 2; ++i) {
        toc[i] = {Wad::hashName(names[i]), (uint32_t)(i ? files[0].size() : 0), (uint32_t)files[i].size()};
        wad.write((const char*)files[i].data(), (std::streamsize)files[i].size());
    }
    wad.close();
    std::sort(toc, toc + 2, [](const Entry& a, const Entry& b) { return a.hash < b.hash; });
    std::ofstream(dir / "rom.toc", std::ios::binary).write((const char*)toc, sizeof toc);
    g.dataDir = dir.string();
    const int32_t dojo[3] = {347 * U, -97 * U, 0};
    for (int cx = 75; cx <= 79; ++cx) for (int cy = 46; cy <= 49; ++cy) CollisionTestAccess::floor(g.collision, cx, cy, dojo);
    stand(g, 0, 0);
    g.peds.peds.clear();
    g.mission = KenA02_Create();
    PropTestAccess::dummy(g.props);
    g.mission->start(g);
    frames(g, 30);
    const int32_t inside[3] = {0x15D47A, -0x5BFD7, 0};
    std::copy(inside, inside + 3, g.player.pos);
    for (int i = 0; i < 6 && !g.sequence; ++i) frame(g);
    check(g.sequence && g.cutscene && g.scriptWalk.on, "the intro plays at once, and the player walks in it");
    const Pedestrians::Ped* ling = nullptr;
    for (const auto& p : g.peds.peds) if (p.type == 6 && p.subtype == 8) ling = &p;
    check(ling && ling->body.collisionProof, "Ling is behind her door");
    if (!ling) return;
    const uint32_t lingUid = ling->uid;
    const int32_t place[3] = {1421639, -395960, 0};
    frames(g, 100);
    check(gap(g.player.pos, place) < 2 && !g.scriptWalk.on, "the player is at his place");
    int n = 0;
    while (g.sequence && n < 300) { frame(g); ++n; }
    frames(g, 3);
    check(!g.cutscene && g.peds.find(lingUid) && g.peds.find(lingUid)->handles.references == 1, "the intro is over, Ling stays");
    check(g.mission->outcome() == Mission::kRunning, "the mission goes on");

    // the tutorial, by what hits the dummy, to the second scene
    auto hits = [&](int count, int type, script::PlayerHit how) {
        for (; count > 0; --count) {
            DamageProp(g, *g.script.props.back(), DamageInfo::from(DamageInfo::LocalPlayer, 0, 20, type), how);
            frames(g, 2);
        }
    };
    hits(8, 0, script::kPunch); frames(g, 195);
    hits(6, 0, script::kRoundhouse); frames(g, 195);
    hits(5, 0, script::kKick); frames(g, 260);
    g.giveWeapon(5, -1, false); frames(g, 65);   // (as if from the floor)
    for (const auto& p : g.pickups.list()) const_cast<Pickups::Pickup&>(p).state = 1;
    frames(g, 50); g.playerWeapons.cur = 2; frames(g, 120);
    std::copy(place, place + 3, g.player.pos);
    hits(8, 1, script::kPunch); frames(g, 3);
    uint32_t huang = 0;
    for (const auto& p : g.peds.peds) if (p.type == 6 && p.subtype == 6) huang = p.uid;
    check(huang && g.cutscene && !g.sequence, "the outro waits for Huang to come out");
    if (!huang) return;
    const int32_t his[3] = {1448345, -372736, 0};
    for (n = 0; !g.sequence && n < 400; ++n) frame(g);
    check(g.sequence && gap(g.peds.find(huang)->body.pos, his) < 2.1, "and plays once he is at his place");
    const int32_t runTo[3] = {1444659, -389898, 0}, hers[3] = {1437696, -365568, 0};
    frames(g, 8);
    check(g.scriptWalk.on && !g.scriptWalk.walking && g.scriptWalk.target[0] == runTo[0], "the player runs to him");
    frames(g, 130);
    check(gap(g.player.pos, runTo) <= 2 && !g.scriptWalk.on && g.player.fwd[1] > 3900, "and stops before him");
    frames(g, 160);
    // (two units from it she is stopped and turned, and slides on a little)
    check(gap(g.peds.find(lingUid)->body.pos, hers) <= 2.5 && g.sequence && g.peds.find(lingUid)->body.fwd[1] < -2000, "Ling has walked up to them and turned");
    for (n = 0; g.sequence && n < 300; ++n) frame(g);
    frames(g, 3);
    check(!g.cutscene && !g.peds.find(huang) && g.doors.empty(), "the outro is over: Huang and his door are gone");
    g.mission.reset();
    check(!g.peds.find(lingUid), "and Ling goes with the mission");
}

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-cutscene-bookend-synthetic";
    std::filesystem::create_directories(dir);
    {
        static WeaponTables table{};
        for (auto& weapon : table.info) weapon.scale[0] = weapon.scale[1] = 4096;
        for (int32_t& life : table.traceLife) life = 3;
        table.info[5].maxAmmo = 100; table.info[5].clip = 2; table.info[5].slot = 2;
        std::ofstream weapons(dir / "weapon_tables.bin", std::ios::binary);
        weapons.write("CTWWPN01", 8);
        weapons.write((const char*)table.info, sizeof table.info);
        weapons.write((const char*)table.defaultAmmo, sizeof table.defaultAmmo);
        weapons.write((const char*)table.traceLife, sizeof table.traceLife);
    }
    Game& g = TheGame();
    check(Weapons_Init(dir.string()), "the synthetic weapon table loads");
    g.scriptedInput = true;
    gEventManager().init();
    std::vector<Pedestrians::Record> records(3);
    for (int i = 0; i < 3; ++i) records[i].type = (uint8_t)i;
    PedsTestAccess::records(g.peds, records, {0, 1, 2});
    for (int cx = 11; cx <= 13; ++cx) for (int cy = 9; cy <= 11; ++cy) CollisionTestAccess::floor(g.collision, cx, cy, kBase);
    ScriptCallbackOwner owner;
    toTheirPlaces(g, owner);
    outOfTime(g, owner);
    inTheWay(g, owner);
    theDoor(g, owner);
    afterTheSequence(g, owner);
    theWater(g, owner);
    theSecondMission(g, dir);
    int32_t where[3];
    g.actStructure.missionTrigger(0x3B1, where);
    check(where[0] == 1368883 && where[1] == -225730, "a mission's start is its contact's place");
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
    if (!failures) std::puts("cutscene bookend: ok");
    return failures;
}
