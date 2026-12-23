// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// script::CoverManager and script::CoverPed on made-up nodes and weapon tables in an empty world: who gets which node, his
// way to it, his turns in and out of cover, and what makes him leave it.
#define SDL_MAIN_HANDLED
#include "damage.h"
#include "fire.h"
#include "game.h"
#include "script/covermanager.h"
#include "weapons.h"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>

static int failures;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}
struct PedsTestAccess {
    static void records(Pedestrians& peds) {   // the types 0 and 1
        peds.records_.clear();
        peds.firstRecord_ = {0, 1};
        for (int i = 0; i < 2; ++i) {
            Pedestrians::Record r{};
            r.type = (uint8_t)i;
            peds.records_.push_back(r);
        }
    }
};
struct PedSpritesTestAccess {
    static void twentyFrames(PedSprites& sprites) {   // every animation the same made-up one, of forty ticks
        std::vector<uint8_t> all(1120 + 8, 0);
        for (size_t i = 2; i < 1104; i += 2) { all[i] = 1120 / 4 & 0xFF; all[i + 1] = 1120 / 4 >> 8; }
        all[1120] = 20;
        all[1123] = 0x10;   // (its rate 0x1000)
        sprites.anims_ = std::move(all);
    }
};

namespace {
using Order = Pedestrians::Ped::Script::Order;
using script::CoverNode;
constexpr int32_t u(double v) { return (int32_t)(v * 4096); }

void tables(const std::filesystem::path& dir) {
    static WeaponTables table{};
    for (auto& weapon : table.info) weapon.scale[0] = weapon.scale[1] = 4096;
    for (int type : {0, 5}) {
        auto& weapon = table.info[type];
        weapon.maxAmmo = type ? 1000 : -1;
        weapon.range = (type ? 30 : 3) * 4096;
        weapon.damage = 1;
        weapon.fireDelay = 6;
        weapon.reloadTime = 8;
    }
    table.info[5].clip = 10;
    table.info[5].slot = 2;
    for (int32_t& life : table.traceLife) life = 3;
    std::ofstream weapons(dir / "weapon_tables.bin", std::ios::binary);
    weapons.write("CTWWPN01", 8);
    weapons.write((const char*)table.info, sizeof table.info);
    weapons.write((const char*)table.defaultAmmo, sizeof table.defaultAmmo);
    weapons.write((const char*)table.traceLife, sizeof table.traceLife);
}

struct Scene {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    script::CoverManager cover;

    Scene() {   // the nodes look along +y, the player stands twenty units that way
        PedsTestAccess::records(g.peds);
        g.playerCar = -1;
        put(0, 20);
        g.sectors.reset();
        for (int x : {-20, 20}) for (int y : {-20, 20, 70}) g.sectors.hold(x * 4096, y * 4096);
        cover.flags = script::CoverPed::kTargetMustStand;
    }
    void put(double x, double y) { g.player.pos[0] = u(x); g.player.pos[1] = u(y); g.player.pos[2] = 0; }
    script::Ped person(double x, double y) {
        const int32_t at[3] = {u(x), u(y), 0};
        const uint32_t uid = g.peds.createMissionPed(g, 1, at);
        auto& p = *g.peds.find(uid);
        std::copy(at, at + 3, p.body.pos);
        p.body.health = 127;
        p.body.setHeading(0);
        g.peds.giveWeapon(p, 5, 900, false);
        return script::Ped::Of(g, uid);
    }
    bool node(double x, double y, int popOut = script::kPopOutOpen, int heading = 0) {   // its open point 3 to the right
        const int32_t at[3] = {u(x), u(y), 0}, open[3] = {u(x + 3), u(y), 0};
        return cover.AddNode(at, open, heading, popOut, u(5), u(25));
    }
    void begin() {
        cover.SetTarget(script::SimpleMover::OfPlayer(g));
        cover.start(g);
    }
    void frames(int n) {
        while (n-- > 0) {
            ++g.frame;
            ++gEventManager().frameCounter;
            gEventManager().process();
            g.peds.update(g);
            cover.tick(g);
            g.script.process(g);
            g.player.dead = false;
            g.player.health = 100;
        }
    }
    bool until(int most, const std::function<bool()>& test) {
        while (most-- > 0) { if (test()) return true; frames(1); }
        return test();
    }
    static const Order& order(const script::Ped& ped) {
        static const Order none;
        const auto* p = ped.AsPed();
        return !p ? none : p->script.pending.kind != Order::None ? p->script.pending : p->script.cur;
    }
    static bool attacks(const script::Ped& ped) {   // cCoverPed's own attack, not from a node
        const Order& o = order(ped);
        return o.kind == Order::Kill && !o.strafe && !(o.flags & 0xC00000u);
    }
    static double from(const script::Ped& ped, double x, double y) {
        const auto* p = ped.AsPed();
        return p ? std::hypot(p->body.pos[0] / 4096. - x, p->body.pos[1] / 4096. - y) : 1e9;
    }
    void hit(const script::Ped& ped, int damage, DamageInfo::Source by = DamageInfo::LocalPlayer, uint32_t uid = 0) {
        DamageInfo info = DamageInfo::from(by, uid, (uint32_t)damage, 1);
        info.dir[1] = 4096;
        info.weaponType = 5;
        DamageTarget target;
        target.ped = ped.AsPed();
        if (target.ped) Damage(g, target, info);
    }
};

void bookkeeping() {
    Scene s;
    for (int i = 0; i < 32; ++i) check(s.node(i, 0), "32 nodes fit");
    check(!s.node(40, 0) && s.cover.nodeCount() == 32, "and no more");
    const int32_t fifth[3] = {u(5), 0, 0}, none[3] = {u(5), 1, 0};
    check(!s.cover.RemoveNode(none) && s.cover.RemoveNode(fifth) && s.cover.nodeCount() == 31, "one is taken away by its place");
    std::vector<script::Ped> people;
    for (int i = 0; i < 13; ++i) people.push_back(s.person(i, -10));
    for (int i = 0; i < 12; ++i) check(s.cover.AddPed(s.g, people[i], script::kPresetIdle, true), "twelve peds fit");
    check(!s.cover.AddPed(s.g, people[12], script::kPresetIdle, true), "and no more");
    check(s.cover.RemovePed(people[3]) && !s.cover.IsPedInSystem(people[3]) && !s.cover.RemovePed(people[3]), "one is let go");
    check(!s.cover.AddPed(s.g, people[4], script::kPresetIdle, true), "nobody is there twice");
    check(s.cover.AddPed(s.g, people[12], script::kPresetIdle, true) && s.cover.GetPedIndex(people[12]) == 3, "another has his place");
    s.frames(2);
    check(Scene::order(people[0]).kind == Order::LookAround, "till it starts they look about them");
    s.cover.End();
    check(!s.cover.pedCount() && !s.cover.nodeCount() && !s.cover.IsPedInSystem(people[0]), "at the end all of it is gone");
    check(s.node(50, 0) && s.cover.node(0).pos[0] == u(50), "and it can begin anew");
    check(s.cover.AddPed(s.g, people[0], script::kPresetIdle, true) && s.cover.GetPedIndex(people[0]) == 0, "with the peds too");
}

void turns() {   // to the node, in cover, out to shoot, and back
    Scene s;
    s.node(0, 0);
    s.node(30, 0);
    const script::Ped ped = s.person(2, -8);
    s.cover.AddPed(s.g, ped, script::kPresetAttack, false);
    s.cover.start(s.g);
    s.frames(20);
    check(!s.cover.ped(0).node() && Scene::order(ped).kind == Order::LookAround, "without a target he has no need of a node");
    s.begin();
    check(s.cover.ped(0).node() == &s.cover.node(0) && s.cover.node(0).state == CoverNode::kTaken &&
          s.cover.node(1).state == CoverNode::kFree, "with one he has the nearest");
    const Order way = Scene::order(ped);
    check(way.kind == Order::Kill && way.strafe && way.point[0] == 0 && way.point[1] == 0, "and goes there shooting, as he sees the player");
    check(s.until(300, [&] { return s.cover.ped(0).inCover(); }), "he gets there");
    check(Scene::order(ped).kind == Order::Crouch && Scene::from(ped, 0, 0) < 0.5, "and crouches at the place");
    check(s.until(70, [&] { return !s.cover.ped(0).inCover() || Scene::order(ped).kind == Order::Kill; }), "in a second or two he comes out");
    check(Scene::order(ped).point[0] == u(3), "to the open point");
    check(s.until(200, [&] { return Scene::order(ped).kind == Order::Kill && !Scene::order(ped).strafe; }), "there he shoots");
    check(!s.cover.ped(0).inCover() && Scene::from(ped, 3, 0) < 1.3 && Scene::order(ped).target == Pedestrians::kPlayerTarget,
          "at the player, from the open");
    check(s.until(200, [&] { return s.cover.ped(0).inCover(); }), "and goes back");
}

void roundTheNode() {   // from before a node he goes by its open point
    Scene s;
    s.node(0, 0);
    const script::Ped ped = s.person(0, 6);
    s.cover.AddPed(s.g, ped, script::kPresetAttack, false);
    s.begin();
    check(Scene::order(ped).point[0] == u(3), "he makes for the open point first");
    check(s.until(400, [&] { return s.cover.ped(0).inCover(); }), "and then into cover");
}

void choice() {
    Scene s;
    s.node(0, 0);
    s.node(4, 0);
    s.node(8, 0, script::kPopOutOpen, 180);   // it looks away from the player
    const script::Ped a = s.person(3, -3), b = s.person(5, -3), c = s.person(8, -3);
    const int32_t first[3] = {0, 0, 0}, nowhere[3] = {1, 0, 0};
    for (const script::Ped* p : {&a, &b, &c}) s.cover.AddPed(s.g, *p, script::kPresetAttack, false);
    check(!s.cover.SetTargetNode(a, nowhere) && s.cover.SetTargetNode(a, first), "a ped can be sent to a node");
    int there = 0, none = 0;
    s.cover.ped(0).onTargetNode = [&] { ++there; };
    s.cover.ped(2).onNoCover = [&] { ++none; };
    s.begin();
    check(s.cover.ped(0).node() == &s.cover.node(0), "he takes it though another is nearer");
    check(s.cover.ped(1).node() == &s.cover.node(1), "the next one has what is left");
    check(!s.cover.ped(2).node() && none == 1 && s.cover.node(2).state == CoverNode::kFree && Scene::attacks(c),
          "a node that looks the wrong way is for nobody: the third attacks as he is");
    s.until(300, [&] { return there > 0; });
    check(there == 1 && s.cover.ped(0).inCover(), "the first is told of at his node");
    s.frames(60);
    check(there == 1 && none == 1, "once each");
}

void presets() {
    const Order::Kind expected[4] = {Order::LookAround, Order::Flee, Order::Kill, Order::Kill};
    for (int preset = 0; preset < 4; ++preset) {
        Scene s;
        const script::Ped ped = s.person(0, 0);
        s.cover.AddPed(s.g, ped, preset, false);
        s.begin();
        check(Scene::order(ped).kind == expected[preset], "without a node he does what he was told to");
        if (preset == script::kPresetKill) check((Scene::order(ped).flags & 0x10C00000u) == 0x10C00000u, "and stands to kill");
    }
}

void leaves() {   // what costs him the node
    for (int how = 0; how < 3; ++how) {
        Scene s;
        s.node(0, 0);
        const script::Ped ped = s.person(1, -3);
        int lost = 0;
        s.cover.AddPed(s.g, ped, script::kPresetAttack, false);
        s.cover.ped(0).onLostCover = [&] { ++lost; };
        s.begin();
        check(s.until(300, [&] { return s.cover.ped(0).inCover(); }), "he is in cover");
        const int32_t at[3] = {0, 0, 0};
        if (how == 0) s.put(-6, -12);
        else if (how == 1) s.put(0, 4);
        else check(s.cover.RemoveNode(at), "the node is taken away");
        s.frames(18);
        check(lost == 1 && !s.cover.ped(0).node() && !s.cover.ped(0).inCover(),
              how == 0 ? "the player behind the node, he leaves it" : how == 1 ? "the player upon him too" : "and without it he has none");
        check(s.cover.node(0).state == (how == 2 ? CoverNode::kUnused : CoverNode::kFree), "nobody has it now");
        check(Scene::attacks(ped), "he attacks in the open");
        if (how != 2) {
            s.put(0, 20);
            s.frames(10);
            check(s.cover.ped(0).node() == &s.cover.node(0), "and takes it again when it is good again");
        }
    }
}

void dies() {
    Scene s;
    s.node(0, 0);
    const script::Ped a = s.person(0, -2), b = s.person(6, -2);
    s.cover.AddPed(s.g, a, script::kPresetAttack, false);
    s.cover.AddPed(s.g, b, script::kPresetAttack, false);
    s.begin();
    check(s.cover.ped(0).node() && !s.cover.ped(1).node(), "one node, one ped in it");
    for (int i = 0; i < 40 && !a.AsPed()->body.dead; ++i) s.hit(a, 200);
    check(!a.IsAlive(), "he dies");
    s.frames(20);
    check(s.cover.pedCount() == 1 && !s.cover.IsPedInSystem(a), "a dead ped is let go");
    check(s.cover.ped(1).node() == &s.cover.node(0), "and his node is the other's");
}

void targetDies() {
    Scene s;
    s.node(0, 0);
    const script::Ped ped = s.person(0, -2), victim = s.person(0, 15);
    s.cover.AddPed(s.g, ped, script::kPresetAttack, false);
    check(s.cover.SetTarget(ped, script::SimpleMover(victim)), "a ped can have a target of his own");
    s.cover.start(s.g);
    check(s.cover.ped(0).node(), "he takes cover from a ped too");
    for (int i = 0; i < 40 && !victim.AsPed()->body.dead; ++i) s.hit(victim, 200);
    s.frames(12);
    check(!s.cover.ped(0).target().IsValid() && !s.cover.ped(0).node() && s.cover.node(0).state == CoverNode::kFree &&
          Scene::order(ped).kind == Order::LookAround, "with the target dead he gives the node up and looks about him");
}

void threat() {   // hurt by one of the type he was told of, he turns on him
    Scene s;
    const script::Ped ped = s.person(0, 0), foe = s.person(0, 10);
    s.cover.AddPed(s.g, ped, script::kPresetAttack, false);
    s.cover.start(s.g);
    s.hit(ped, 1, DamageInfo::PedSource, foe.uid());
    s.frames(12);
    check(!s.cover.ped(0).target().IsValid(), "a stranger who hurts him is nothing to him");
    s.cover.SetThreat(ped, 1);
    s.hit(ped, 1, DamageInfo::PedSource, foe.uid());
    s.frames(12);
    check(s.cover.ped(0).target() == foe && Scene::order(ped).kind == Order::Kill && Scene::order(ped).target == foe.uid(),
          "one of his threats is his target");
}

void suspended() {
    Scene s;
    s.node(0, 0);
    const script::Ped ped = s.person(0, -2);
    s.cover.AddPed(s.g, ped, script::kPresetAttack, false);
    s.begin();
    s.cover.Suspend(true);
    s.frames(20);
    check(!s.cover.ped(0).node() && s.cover.node(0).state == CoverNode::kFree && Scene::order(ped).kind != Order::Kill,
          "suspended, he has neither node nor target");
    s.cover.SetTarget(script::SimpleMover::OfPlayer(s.g));
    s.frames(20);
    check(!s.cover.ped(0).node(), "and gets none");
    s.cover.Suspend(false);
    s.cover.SetTarget(script::SimpleMover::OfPlayer(s.g));
    s.frames(10);
    check(s.cover.ped(0).node(), "until it goes on");
}

void farNodes() {
    Scene s;
    s.node(0, 0);
    const script::Ped ped = s.person(0, -2);
    s.cover.AddPed(s.g, ped, script::kPresetAttack, false);
    s.cover.switchFarNodes = true;
    s.begin();
    check(s.cover.ped(0).node(), "a node near the player is good");
    s.put(0, 60);
    s.frames(20);
    check(s.cover.node(0).state == CoverNode::kFar && !s.cover.ped(0).node(), "50 units from the player it is switched off");
    s.put(0, 20);
    s.frames(20);
    check(s.cover.node(0).state == CoverNode::kTaken && s.cover.ped(0).node(), "and on again when the player is back");
}

void reactions() {
    Scene s;
    s.node(0, 0);
    PedSpritesTestAccess::twentyFrames(s.g.pedSprites);
    s.cover.flags = script::CoverPed::kAlwaysDiveFromExplosions | script::CoverPed::kPanicOnFire;
    const script::Ped ped = s.person(0, -2);
    s.cover.AddPed(s.g, ped, script::kPresetAttack, false);
    s.begin();
    check(s.until(300, [&] { return s.cover.ped(0).inCover(); }), "he is in cover");
    gEventManager().event(ped.AsPed()->handles.whenExplosionImminent);
    s.frames(4);
    check(ped.AsPed()->rollFrames >= 0 && !ped.IsStanding(), "from an explosion to come he dives");
    check(s.until(120, [&] { return ped.IsStanding(); }), "gets up");
    s.frames(12);
    check(s.cover.ped(0).node(), "and has a node again");
    Fires_SetPedOnFire(s.g, ped.uid());
    s.frames(3);
    const Order& o = Scene::order(ped);
    check(o.kind == Order::GoTo && (o.flags & 0x60000000u) == 0x60000000u, "on fire he runs about");
}
}  // namespace

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-covermanager-test";
    std::filesystem::create_directories(dir);
    tables(dir);
    check(Weapons_Init(dir.string()), "the synthetic weapon tables load");
    gEventManager().init();
    bookkeeping();
    turns();
    roundTheNode();
    choice();
    presets();
    leaves();
    dies();
    targetDies();
    threat();
    suspended();
    farNodes();
    reactions();
    std::filesystem::remove_all(dir);
    SDL_Quit();
    if (!failures) std::puts("covermanager_test: ok");
    return failures ? 1 : 0;
}
