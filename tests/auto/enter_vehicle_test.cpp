// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// A script's ped told to get into a vehicle (port/game/getinvehicle.cpp), on synthetic data with a made-up table of plans:
// the walk to the door, the seat he ends in, and what stops him.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "lookups.h"
#include "script/ped.h"
#include "script/vehicle.h"
#include <SDL.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct CollisionTestAccess {
    static void floor(Collision& col, int cx, int cy, const int32_t at[3]) {
        if (col.world_.empty()) col.world_.assign(10000 * 4, 0);
        auto c = std::make_unique<Collision::Cell>();
        c->loaded = true;
        c->groundMap.assign(400, 0x55);
        c->boxes.push_back({at[0], at[1], -4096, 50 * 4096, 50 * 4096, 4096, 0, 0});
        col.cells_[cx * 100 + cy] = std::move(c);
    }
};
struct PedsTestAccess {
    static void records(Pedestrians& peds) {
        peds.records_.assign(3, {});
        for (int i = 0; i < 3; ++i) { peds.records_[i].type = (uint8_t)i; peds.records_[i].subtype = 0; }
        peds.firstRecord_ = {0, 1, 2};
    }
};

namespace {
constexpr int32_t kBase[3] = {-2900 * 4096, -1975 * 4096, 0};   // sector (12, 10)
using Order = Pedestrians::Ped::Script::Order;

void seatTable(const std::filesystem::path& dir) {   // by the seat's own door, else by the other one and across
    SeatTables t;
    for (int side = 0; side < 2; ++side) {
        t.plans[side][0][0][0] = side ? 6 : 1;   // (through the empty seat 1 ...
        t.plans[side][0][0][1] = side ? 1 : 0;   // ... into seat 0)
        t.plans[side][0][1][0] = 1;
        t.plans[side][1][0][0] = 2;
        t.plans[side][2][0][0] = 0x64;           // (straight in)
        t.plans[side][3][0][0] = 4;
    }
    std::ofstream f(dir / "seat_tables.bin", std::ios::binary);
    f.write("CTWSEAT1", 8);
    f.write((const char*)t.plans, sizeof t.plans);
}

struct World {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    script::Vehicle car;
    int entered = 0;
    ScriptCallbackOwner owner;

    World() {
        PedsTestAccess::records(g.peds);
        g.vehicleInfos.resize(1);
        VehicleInfo& v = g.vehicleInfos[0];
        std::memset(&v, 0, sizeof v);
        const auto s16 = [&](int at, int value) { const int16_t x = (int16_t)value; std::memcpy(v.raw + at, &x, 2); };
        const auto s32 = [&](int at, int32_t value) { std::memcpy(v.raw + at, &value, 4); };
        s16(0x28, 2 << 12); s16(0x2A, 4 << 12); s16(0x2C, 1 << 12); s16(0x38, 0x800);
        s32(0x50, 1 << 12);
        s32(0x10C, 4);
        for (int seat = 0; seat < 4; ++seat) {   // the doors a unit and a half out, the seats half a unit
            const int side = seat & 1 ? 1 : -1, back = seat < 2 ? 1 : -1;
            v.raw[0x94 + seat] = (uint8_t)(seat + 1);   // (the model's node for it)
            s32(0x98 + seat * 8, side * 0x1800);
            s32(0x9C + seat * 8, back * 0x800);
            s32(0xDC + seat * 12, side * 0x800);
            s32(0xE0 + seat * 12, back * 0x800);
        }
        for (int cx = 11; cx <= 13; ++cx) for (int cy = 9; cy <= 11; ++cy) CollisionTestAccess::floor(g.collision, cx, cy, kBase);
        std::copy(kBase, kBase + 3, g.player.pos);
        g.player.pos[1] += 40 * 4096;
        script::VehicleType type;
        type.Load(g, 0);
        car = script::CreateVehicle(g, type);
        car.SetPosition(kBase);
        car.get()->carGenerated = true;
    }
    script::Ped ped(int x, int y, int type = 1) {
        script::Ped p = script::CreatePed(g, type);
        const int32_t at[3] = {kBase[0] + x * 4096, kBase[1] + y * 4096, 0};
        p.SetPosition(at, true);
        p.WhenEntersVehicle(owner.call([this] { ++entered; }));
        return p;
    }
    void frame() {
        ++g.frame;
        ++gEventManager().frameCounter;
        gEventManager().process();
        g.peds.update(g);
        for (Vehicle& c : g.cars) c.processAlways(g.frame, g.frame);   // (the doors swing)
    }
    // until he sits in it or has no order any more
    int run(const script::Ped& p, int most = 400) {
        int n = 0;
        while (n < most && p.AsPed() && (p.AsPed()->script.pending.kind != Order::None || p.AsPed()->script.cur.kind != Order::None)) {
            frame();
            ++n;
        }
        frame();
        return n;
    }
    int in(int seat) { return car.get()->seatUser[seat]; }
};

void walksIn() {
    for (int seat = 0; seat < 2; ++seat) {   // the driver's seat, then the passenger's, each from its own side
        World w;
        const script::Ped p = w.ped(seat ? 8 : -8, 1);
        check(p.SetEnterVehicle(w.car.uid(), seat, true, false, false, false), "the order is taken");
        check(w.car.get()->seatBooked[seat] == p.uid() && w.car.GetNumberOfFreeSeats() == 3, "the seat is his from then on");
        check(!w.car.SetDoorsLocked(true), "and the doors are not locked on a man on his way in");
        w.frame(); w.frame(); w.frame();
        check(!p.GetVehicle() && w.in(seat) == -1, "he is not in it at once");
        bool opened = false;
        for (int i = 0; i < 300 && !p.GetVehicle(); ++i) { w.frame(); opened |= w.car.get()->doorOpen(seat); }
        check(opened, "he opens the door of the seat");
        check(p.GetVehicle() == w.car.uid() && w.in(seat) == (int)p.uid() && p.AsPed()->seat == seat && p.AsPed()->body.hidden,
              "and sits in it");
        check(!w.car.get()->seatBooked[seat] && w.car.GetNumberOfFreeSeats() == 3, "the seat is taken, not booked");
        w.frame();
        w.frame();
        check(w.entered == 1 && !w.car.get()->doorOpen(seat) && !w.car.get()->carGenerated,
              "the script hears of it once, the door is shut and the car is nobody's traffic");
        check(p.AsPed()->script.cur.kind == Order::None && w.car.HasDriver() == (seat == 0), "his order is done");
        check(p.SetEnterVehicle(w.car.uid(), seat, true, false, false, false) && p.AsPed()->script.pending.kind == Order::None,
              "told again, he is there already");
    }
}

void across() {   // from the passenger's side: in by that door and over to the wheel
    World w;
    const script::Ped p = w.ped(8, 1);
    p.SetEnterVehicle(w.car.uid(), 0, false, false, true, false);
    bool left = false, right = false;
    for (int i = 0; i < 400 && !w.car.HasDriver(); ++i) {
        w.frame();
        left |= w.car.get()->doorOpen(0);
        right |= w.car.get()->doorOpen(1);
    }
    w.frame();
    check(right && !left && w.in(0) == (int)p.uid() && w.in(1) == -1, "he gets in by the near door and moves across to the wheel");
    check(w.entered == 1, "and is in the car once");

    // not allowed a seat in use he may not take the way across, his own booking of the wheel being in it: he makes for the
    // other door, and held up by the car on the way there he is put into the seat
    World r;
    const script::Ped o = r.ped(8, 1);
    o.SetEnterVehicle(r.car.uid(), 0, false, false, false, false);
    right = false;
    for (int i = 0; i < 600 && !r.car.HasDriver(); ++i) {
        r.frame();
        right |= r.car.get()->doorOpen(1);
    }
    check(!right && r.in(0) == (int)o.uid(), "else he gets to the wheel without the near door");

    World s;
    const script::Ped q = s.ped(-6, 1);
    q.SetEnterVehicle(s.car.uid(), 2, true, false, false, false);
    s.run(q);
    check(s.in(2) == (int)q.uid() && !s.car.get()->doorOpen(2), "a plan may put him straight into the seat");
}

void lockedDoor() {
    World w;
    check(w.car.SetDoorsLocked(true), "the doors are locked");
    const script::Ped p = w.ped(-8, 1);
    check(p.SetEnterVehicle(w.car.uid(), 0, true, false, true, true), "he is told all the same");
    double nearest = 100;
    bool tried = false;
    for (int i = 0; i < 400 && p.AsPed()->script.cur.kind + p.AsPed()->script.pending.kind; ++i) {
        w.frame();
        const auto& b = p.AsPed()->body;
        nearest = std::min(nearest, std::hypot((double)b.pos[0] - kBase[0], (double)b.pos[1] - kBase[1]) / 4096);
        tried |= p.AsPed()->script.getIn.state == 6;
    }
    w.frame();
    check(nearest < 3 && tried, "he walks to the door and tries it");
    check(!p.GetVehicle() && w.in(0) == -1 && !w.car.get()->doorOpen(0) && !w.entered, "it stays shut, and he outside");
    check(!w.car.get()->seatBooked[0] && w.car.GetNumberOfFreeSeats() == 4 && !p.AsPed()->body.attached,
          "his order is over and the seat free again");
}

void takenSeat() {
    {
        World w;
        const uint32_t other = script::CreatePedInVehicle(w.g, 1, w.car, 0);
        const script::Ped p = w.ped(-8, 1);
        check(p.SetEnterVehicle(w.car.uid(), 0, true, false, false, false), "the order is taken");
        w.run(p);
        check(w.in(0) == (int)other && !p.GetVehicle() && !w.entered, "with nobody to be pulled out, there is no way into a taken seat");
        check(p.SetEnterVehicle(w.car.uid(), -1, true, false, false, false), "but a seat of the vehicle's choice");
        w.run(p);
        check(p.GetVehicle() == w.car.uid() && p.AsPed()->seat > 0, "is one of the others");
    }
    {   // two for one seat: the first booked it
        World w;
        const script::Ped a = w.ped(-8, 1), b = w.ped(-9, 3);
        a.SetEnterVehicle(w.car.uid(), 0, true, false, false, false);
        b.SetEnterVehicle(w.car.uid(), 0, true, false, false, false);
        w.run(b);
        w.run(a);
        check(w.in(0) == (int)a.uid() && !b.GetVehicle(), "the second man for a seat leaves it to the first");
        for (int seat = 1; seat < 4; ++seat) script::CreatePedInVehicle(w.g, 1, w.car, seat);
        check(!b.SetEnterVehicle(w.car.uid(), -2, true, false, false, false), "a full car takes no order for its first free seat");
        check(!b.SetEnterVehicle(0x7777, 0, true, false, false, false), "nor does one that is gone");
    }
    {   // the seat given up: another order, death
        World w;
        const script::Ped a = w.ped(-20, 1), b = w.ped(-20, 4);
        a.SetEnterVehicle(w.car.uid(), 0, true, false, false, false);
        b.SetEnterVehicle(w.car.uid(), 1, true, false, false, false);
        for (int i = 0; i < 4; ++i) w.frame();
        check(w.car.GetNumberOfFreeSeats() == 2, "two on their way");
        a.SetIdle(0, false);
        b.AsPed()->body.dead = true;
        for (int i = 0; i < 4; ++i) w.frame();
        check(w.car.GetNumberOfFreeSeats() == 4, "told otherwise or dead, they leave the seats free");
    }
}
}

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-enter-vehicle-synthetic";
    std::filesystem::create_directories(dir);
    gEventManager().init();
    {   // without the table there is no way in
        World w;
        const script::Ped p = w.ped(-8, 1);
        p.SetEnterVehicle(w.car.uid(), 0, true, false, false, false);
        w.run(p);
        check(!p.GetVehicle() && w.car.GetNumberOfFreeSeats() == 4, "no plan, no way in");
    }
    seatTable(dir);
    check(LoadSeatTables(dir.string()), "the made-up plans load");
    walksIn();
    across();
    lockedDoor();
    takenSeat();
    std::filesystem::remove_all(dir);
    SDL_Quit();
    if (!failures) std::puts("enter_vehicle_test: ok");
    return failures ? 1 : 0;
}
