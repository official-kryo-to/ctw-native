// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The script's ped handles (port/game/script/ped.h) on synthetic data: each method's effect on the ped in the simulation.
#define SDL_MAIN_HANDLED
#include "script/ped.h"
#include "damage.h"
#include "game.h"
#include "mission.h"
#include "weapons.h"
#include <SDL.h>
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

struct CollisionTestAccess {
    static void floor(Collision& col, int cx, int cy, const int32_t at[3], Collision::PedPaths paths) {
        if (col.world_.empty()) col.world_.assign(10000 * 4, 0);
        auto c = std::make_unique<Collision::Cell>();
        c->loaded = true;
        c->groundMap.assign(400, 0x55);
        c->boxes.push_back({at[0], at[1], -4096, 50 * 4096, 50 * 4096, 4096, 0, 0});
        c->pedPaths = std::move(paths);
        col.cells_[cx * 100 + cy] = std::move(c);
    }
};
struct PedsTestAccess {
    static void records(Pedestrians& peds, std::vector<Pedestrians::Record> records, std::vector<uint16_t> first) {
        peds.records_ = std::move(records);
        peds.firstRecord_ = std::move(first);
    }
    static void pavement(LocalArea& area, std::vector<LocalArea::Link> links) { area.links_ = std::move(links); }
    static void roads(LocalArea& area) { area.roadLinks_.clear(); }
    // a frame of a ped under orders, as Pedestrians::update runs it
    static void frame(Game& g, const script::Ped& ped) {
        Pedestrians::Ped* p = ped.AsPed();
        if (!p) return;
        g.peds.scriptOrders(g, *p);
        if (p->vehicle) return;
        g.peds.scriptStep(g, *p);
        p->body.advance(&g.collision, true);
    }
    static void drop(Game& g, Pedestrians::Ped& p) { g.peds.dropGoodies(g, p); }
};

static void tables(const std::filesystem::path& dir) {
    static WeaponTables table{};
    for (auto& weapon : table.info) weapon.scale[0] = weapon.scale[1] = 4096;
    for (int type : {0, 5, 8}) {
        auto& weapon = table.info[type];
        weapon.maxAmmo = type < 5 ? -1 : 100;
        weapon.range = (type < 5 ? 3 : 30) * 4096;
        weapon.damage = 20;
        weapon.fireDelay = 6;
        weapon.reloadTime = 8;
    }
    table.info[5].clip = 2; table.info[5].slot = 2;
    table.info[8].clip = 3; table.info[8].slot = 3;
    for (int32_t& life : table.traceLife) life = 3;
    std::ofstream weapons(dir / "weapon_tables.bin", std::ios::binary);
    weapons.write("CTWWPN01", 8);
    weapons.write((const char*)table.info, sizeof table.info);
    weapons.write((const char*)table.defaultAmmo, sizeof table.defaultAmmo);
    weapons.write((const char*)table.traceLife, sizeof table.traceLife);
}

static void hit(Game& g, const script::Ped& ped, int damage, DamageInfo::Source from = DamageInfo::LocalPlayer, uint32_t uid = 0) {
    DamageInfo info = DamageInfo::from(from, uid, (uint32_t)damage, 1);
    info.dir[1] = 4096;
    info.weaponType = 5;
    DamageTarget target;
    target.ped = ped.AsPed();
    Damage(g, target, info);
}

static double distance(const script::Entity& a, const script::Entity& b) {
    int32_t p[3], q[3];
    a.GetPosition(p);
    b.GetPosition(q);
    return std::hypot((double)p[0] - q[0], (double)p[1] - q[1]) / 4096;
}

static const int32_t kBase[3] = {-2900 * 4096, -1975 * 4096, 0};   // sector (12, 10)
static void at(int32_t out[3], int x, int y) { out[0] = kBase[0] + x * 4096; out[1] = kBase[1] + y * 4096; out[2] = 0; }
static script::Ped make(Game& g, int x, int y, int type = 1) {
    script::Ped p = script::CreatePed(g, type);
    int32_t pos[3];
    at(pos, x, y);
    p.SetPosition(pos, true);
    return p;
}

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-script-ped-synthetic";
    std::filesystem::create_directories(dir);
    tables(dir);
    Game& g = TheGame();
    check(Weapons_Init(dir.string()), "the synthetic weapon table loads");
    gEventManager().init();
    ScriptCallbackOwner owner;

    std::vector<Pedestrians::Record> records(3);
    for (int i = 0; i < 3; ++i) { records[i].type = (uint8_t)i; records[i].subtype = 0; }
    records[1].enemies[0] = 1 << 2;
    PedsTestAccess::records(g.peds, records, {0, 1, 2});
    for (int cx = 11; cx <= 13; ++cx) for (int cy = 9; cy <= 11; ++cy) CollisionTestAccess::floor(g.collision, cx, cy, kBase, {});
    std::copy(kBase, kBase + 3, g.player.pos);

    {   // Entity: the references
        script::Ped a = make(g, 5, 0);
        const uint32_t uid = a.uid();
        check(a.IsValid() && a.IsAlive() && g.peds.find(uid)->handles.references == 1, "a created ped has its one handle");
        {
            script::Ped b = a, c;
            check(b == a && c != a && g.peds.find(uid)->handles.references == 2, "a copy is the same ped with one more reference");
            c = b;
            c = script::Ped();
            check(c == a && g.peds.find(uid)->handles.references == 3, "an empty handle assigned leaves the one there");
            check(!b.Release() && !b.IsValid(), "a Release that is not the last says so, and empties the handle");
        }
        check(g.peds.find(uid)->handles.references == 1, "handles that go out of scope give their references back");
        a = make(g, 6, 0);
        check(!g.peds.find(uid) && a.IsValid(), "the last handle assigned over destroys the script's ped");
        const uint32_t second = a.uid();
        script::Ped other = a;
        a.Delete(false);
        check(g.peds.find(second) && !a.IsValid(), "Delete with another handle left keeps the ped");
        other.Delete(false);
        check(!g.peds.find(second), "the last Delete destroys it");
        script::Ped freed = make(g, 7, 0);
        const uint32_t third = freed.uid();
        check(freed.Release(), "the last Release says so");
        const Pedestrians::Ped* p = g.peds.find(third);
        check(p && !Pedestrians::held(*p) && !p->ambientDisabled && !Pedestrians::underOrders(*p),
              "a released ped stays in the world as one of the population");
        g.peds.collect(g);
        check(!g.peds.find(third), "and goes with its unloaded sector");
        script::Ped kept = make(g, 7, 0);
        g.peds.collect(g);
        check(kept.IsValid(), "a ped a script holds does not");
        const script::Ped none;
        int32_t where[3];
        check(!none.IsValid() && !none.IsAlive() && !none.GetPosition(where) && !none.SetHeading(9) && none.GetHealth() == 0 &&
              none.GetWeapon(0) == 0x1D, "an empty handle does nothing");
    }
    {   // where it is
        script::Ped a = make(g, 5, 0), b = make(g, 5, 10);
        check(a.SetHeading(90) && a.AsPed()->body.fwd[0] > 4090 && a.AsPed()->body.fireDir[0] > 4090 && std::abs(a.GetHeading() - 90) <= 1,
              "SetHeading turns the ped and its fire direction");
        check(a.TurnTo(b) && a.AsPed()->body.fwd[1] > 4090 && a.AsPed()->body.fireDir[1] > 4090, "TurnTo faces the entity");
        const int32_t offset[3] = {2 * 4096, 3 * 4096, 4096};
        int32_t out[3];
        a.GetOffsetInWorldCoords(offset, out);
        check(std::abs(out[0] - kBase[0] - 7 * 4096) < 40 && std::abs(out[1] - kBase[1] - 3 * 4096) < 40 && out[2] == 4096,
              "the offset is to the right, ahead and up");
        g.view = CameraView{};
        g.view.m[0] = g.view.m[4] = g.view.m[8] = 0x1000;
        std::copy(kBase, kBase + 3, g.view.pos);
        g.view.pos[2] = 60 * 4096;
        g.view.tanH = g.view.tanV = 0x1000;
        g.view.invCos = 0x1000;
        const bool seen = a.IsOnScreen();
        int32_t far[3];
        at(far, 900, 0);
        a.SetPosition(far);
        check(seen != a.IsOnScreen(), "IsOnScreen follows the camera's view");
        g.view = CameraView{};

        script::Area area;   // a handle is what area.h's callbacks take
        int32_t middle[3];
        at(middle, 30, 30);
        area.SetToCircularArea(g, middle, 3 * 4096);
        int entered = 0;
        script::WhenEnters(g, b, area, owner.call([&] { ++entered; }));
        g.script.process(g);
        b.SetPosition(middle);
        g.script.process(g);
        gEventManager().process();
        check(entered == 1, "WhenEnters on a ped's handle fires when the ped comes into the area");

        g.cars.resize(1);
        Vehicle& car = g.cars[0];
        car.uid = 77;
        a.AsPed()->vehicle = 77; a.AsPed()->seat = 0; a.AsPed()->body.hidden = a.AsPed()->body.attached = true;
        car.seatUser[0] = (int)a.uid();
        check(a.GetVehicle() == 77 && !a.SetHeading(10), "a ped in a vehicle");
        int32_t to[3];
        at(to, 8, 8);
        a.AsPed()->body.vel[0] = 4096;
        check(a.WarpToPosition(to, true, true) && a.GetVehicle() == 0 && car.seatUser[0] == -1 && !a.AsPed()->body.hidden &&
              a.AsPed()->body.pos[0] == to[0] && a.AsPed()->body.pos[1] == to[1] && a.AsPed()->body.vel[0] == 0,
              "WarpToPosition takes it out of its seat and stands it there");
        g.cars.clear();
    }
    {   // health, death and the callbacks
        script::Ped a = make(g, 5, 0), b = make(g, 5, 9);
        int deaths = 0, hits = 0;
        a.WhenDead(owner.call([&] { ++deaths; }));
        a.WhenDamaged(owner.call([&] { ++hits; }));
        a.SetPlayerDamageStatus(2);
        hit(g, a, 20);
        check(a.GetHealth() == 127, "damage status 2: the player does it no harm");
        a.SetPlayerDamageStatus(1);
        hit(g, a, 20, DamageInfo::PedSource, b.uid());
        check(a.GetHealth() == 127, "damage status 1: another ped does it no harm");
        a.SetPlayerDamageStatus(0);
        a.AddFriend(1);
        hit(g, a, 20, DamageInfo::PedSource, b.uid());
        check(a.GetHealth() == 127, "a friend's shot does it no harm");
        a.ClearFriends();
        hit(g, a, 20, DamageInfo::PedSource, b.uid());
        check(a.GetHealth() == 107 && a.GetLastDamageBy() == b && a.GetLastDamageType() == 1, "no friend: the shot counts, and whose it was");
        check(hits == 0, "a callback waits for the event manager");
        gEventManager().process();
        check(hits == 1 && deaths == 0, "WhenDamaged is called");
        a.SetDamageTakenMultiplier(200);
        hit(g, a, 20);
        check(a.GetHealth() == 67 && a.GetLastDamageBy().IsPlayer(), "the damage multiplier is a percentage");
        a.SetHealth(500);
        check(a.GetHealth() == 127, "127 is the most health");
        a.SetHealth(0);
        gEventManager().process();
        check(!a.IsAlive() && a.IsValid() && deaths == 1 && a.AsPed()->deadFrames == 0, "SetHealth(0) kills: WhenDead is called");
        a.WhenDead(owner.call([&] { deaths += 100; }));
        a.SetHealth(0);
        gEventManager().process();
        check(deaths == 1, "once, and none is taken for the dead");
        b.WhenDead(owner.call([&] { deaths += 10; }));
        hit(g, b, 500);
        gEventManager().process();
        check(!b.IsAlive() && deaths == 11, "a death by damage calls it too");
        check(!a.ClearAllOrders(), "ClearAllOrders is for the living");
    }
    {   // weapons, and what it drops
        script::Ped a = make(g, 5, 0);
        a.RemoveAllWeapons();
        check(a.GetWeapon(0xC) == 0 && a.GetWeapon(2) == 0x1D && a.GetAmmo(2) == 0, "unarmed, only the fists");
        check(a.GiveWeapon(5, 40, false) && a.GiveWeapon(8, 50, false) && a.GetAmmo(2) == 40 && a.GetWeapon(3) == 8, "weapons in their slots");
        a.UseWeaponInSlot(2);
        check(a.GetCurrentWeaponSlot() == 2 && a.GetWeapon(0xC) == 5, "UseWeaponInSlot takes the slot's weapon up");
        a.RemoveWeaponInSlot(2);
        check(a.GetWeapon(2) == 0x1D && a.GetCurrentWeaponSlot() != 2, "RemoveWeaponInSlot, and another is in use");
        a.AsPed()->script.fire.burst = 9;
        a.SetBurstTime(4);
        check(a.AsPed()->script.fire.burst == 4 && a.AsPed()->script.fire.burstLength == 4, "SetBurstTime cuts the burst that runs");
        a.UseWeaponInSlot(3);
        const auto dropped = [&](bool weapon, uint8_t money) {
            const size_t before = g.pickups.list().size();
            a.SetDropWeapons(weapon);
            a.SetDropMoney(money != 0);
            a.CarriesMoney(money);
            PedsTestAccess::drop(g, *a.AsPed());
            return g.pickups.list().size() - before;
        };
        g.pickups.allowMoney = true;
        check(dropped(false, 0) == 0 && dropped(true, 0) == 1 && dropped(false, 2) == 1, "SetDropWeapons and CarriesMoney decide what the dead leave");
    }
    {   // the shots: straight, or as wide as SetAccuracy says
        g.sectors.hold(kBase[0], kBase[1]);   // (a shot only meets what is in a loaded sector)
        script::Ped a = make(g, 5, 0), b = make(g, 5, 20);
        a.RemoveAllWeapons();
        a.GiveWeapon(8, -1, false);
        a.SetFireChance(100);
        b.SetDamageTakenMultiplier(10);
        const auto harm = [&] {
            b.SetHealth(127);
            check(a.SetKill(b, 0x10C00000), "SetKill is taken");
            for (int i = 0; i < 90; ++i) PedsTestAccess::frame(g, a);
            const int lost = 127 - b.GetHealth();
            a.ClearAllOrders();
            PedsTestAccess::frame(g, a);
            check(!a.AsPed()->script.fire.yoke.held, "ClearAllOrders lets the fire go");
            return lost;
        };
        const int straight = harm();
        a.SetAccuracy(0x3000);
        const int wide = harm();
        if (straight <= 5 || wide >= straight) std::fprintf(stderr, "health lost: %d straight, %d wide\n", straight, wide);
        check(straight > 5 && wide < straight, "SetAccuracy widens a ped's shots");
        check(a.SetKill(script::SimpleMover::OfPlayer(g), 0x10C00000) &&
              a.AsPed()->script.pending.target == Pedestrians::kPlayerTarget, "a kill order on the player is taken too");
    }
    {   // threats and the player's aim
        script::Ped a = make(g, 5, 0);
        g.peds.ownThreats(*a.AsPed());
        a.AsPed()->enemies = records[1].enemies;
        check(g.peds.isEnemy(*a.AsPed(), 2, 0), "a ped of type 1 has type 2 as its enemy");
        a.ClearThreats();
        check(!g.peds.isEnemy(*a.AsPed(), 2, 0), "ClearThreats: no longer");
        a.Delete();

        script::Ped near = make(g, 0, 8), far = make(g, 0, 20);
        g.player.setHeading(0);
        const auto aimed = [&] {
            g.targeting.reset();
            g.targeting.handleAiming(g, false);
            return g.targeting.target.kind == 1 ? g.targeting.target.uid : 0u;
        };
        check(aimed() == near.uid(), "the player aims at the nearer ped");
        near.SetTargetable(false);
        check(!near.IsTargetable() && aimed() == far.uid(), "SetTargetable(false) takes it out");
        near.SetTargetable(true);
        far.SetTargetPriority(0);
        check(aimed() == far.uid(), "SetTargetPriority(0) comes before everything");
    }
    {   // the orders on foot
        script::Ped a = make(g, 0, 0), b = make(g, 20, 0);
        check(!a.SetGoTo(b, 0x1000000), "a goto with flags the port lacks is not taken");
        check(a.SetGoTo(b, 0), "SetGoTo an entity");
        for (int i = 0; i < 30; ++i) PedsTestAccess::frame(g, a);
        const double then = distance(a, b);
        int32_t moved[3];
        at(moved, 0, 20);
        b.SetPosition(moved);
        for (int i = 0; i < 600; ++i) PedsTestAccess::frame(g, a);
        check(then < 19 && distance(a, b) < 3, "it follows the entity to where it has gone");

        script::Ped walker = make(g, 0, 0), runner = make(g, 0, 5);
        int32_t goal[3];
        at(goal, 40, 0);
        walker.SetGoTo(goal, 0);
        walker.SetWalking(true);
        at(goal, 40, 5);
        runner.SetGoTo(goal, 0);
        runner.SetRunning(true);
        for (int i = 0; i < 90; ++i) { PedsTestAccess::frame(g, walker); PedsTestAccess::frame(g, runner); }
        check(runner.AsPed()->body.level() == 2 && walker.AsPed()->body.level() == 1, "SetRunning runs, SetWalking walks");
        check(runner.SetIdle(0, true) && runner.AsPed()->body.level() == 0, "SetIdle with stop has no speed at once");
        for (int i = 0; i < 3; ++i) PedsTestAccess::frame(g, runner);
        const int32_t x = runner.AsPed()->body.pos[0];
        for (int i = 0; i < 30; ++i) PedsTestAccess::frame(g, runner);
        check(runner.AsPed()->body.pos[0] == x, "and stands");
    }
    {   // Ped::SetFlee off the network: straight away; and along the pavement from a threat beside it
        PedsTestAccess::pavement(g.localArea, {});
        PedsTestAccess::roads(g.localArea);
        script::Ped a = make(g, 0, 0), b = make(g, 0, -3);
        check(a.SetFlee(b, 0), "SetFlee");
        for (int i = 0; i < 120; ++i) PedsTestAccess::frame(g, a);
        int32_t p[3];
        a.GetPosition(p);
        check(p[1] - kBase[1] > 8 * 4096 && std::abs(p[0] - kBase[0]) < 4096, "it runs straight from the threat");
        b.Delete();
        PedsTestAccess::frame(g, a);
        check(a.AsPed()->script.cur.kind == Pedestrians::Ped::Script::Order::None, "with the threat gone the order is over");

        Collision::PedPaths paths;   // nodes in eighths of a unit, along x at the base's y: -10, 0, 10, 20
        const auto node = [&](int x, uint16_t first, int links) {
            return Collision::PathNode{first, (uint16_t)(links << 2), (int16_t)((kBase[0] / 4096 + x) * 8), (int16_t)(kBase[1] / 4096 * 8), 0, 0};
        };
        paths.nodes = {node(-10, 0, 1), node(0, 1, 2), node(10, 3, 2), node(20, 5, 1)};
        paths.links = {1, 0, 2, 1, 3, 2};
        CollisionTestAccess::floor(g.collision, 12, 10, kBase, paths);
        PedsTestAccess::pavement(g.localArea, {{{12, 10, 0}, {12, 10, 1}, 10 * 4096, 0, 0}, {{12, 10, 1}, {12, 10, 2}, 10 * 4096, 0, 0},
                                               {{12, 10, 2}, {12, 10, 3}, 10 * 4096, 0, 0}});
        script::Ped c = make(g, 3, 2), d = make(g, -4, 6);
        c.SetFlee(d, 0);
        bool second = false, third = false;
        for (int i = 0; i < 400 && !third; ++i) {
            PedsTestAccess::frame(g, c);
            const auto& f = c.AsPed()->script.flee;
            second |= f.state == 2 && f.node.index == 2;
            third = f.state == 2 && f.node.index == 3;
        }
        check(second && third, "it takes the pavement's nodes away from the threat one after another");
        c.GetPosition(p);
        check(std::abs(p[1] - kBase[1]) < 3 * 4096 && p[0] > kBase[0] + 7 * 4096, "and has run along the pavement");
        const uint32_t uid = c.uid();
        c.Release();
        const Pedestrians::Ped* q = g.peds.find(uid);
        check(q && Pedestrians::underOrders(*q) && !Pedestrians::held(*q), "a ped let go while it flees goes on fleeing");
    }
    g.peds.clear();
    if (failures) return 1;
    std::printf("script ped handles: ok\n");
    return 0;
}
