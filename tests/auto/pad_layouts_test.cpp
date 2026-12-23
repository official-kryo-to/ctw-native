// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Each controller layout from the pad (Host_TestPad, and the keys its buttons stand for) to what the player, his weapons,
// his car and the cameras do, over whole ticks of the game on synthetic data. Nothing of the original's is in here.
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#define private public
#define protected public
#include "game.h"
#include "inputprompt.h"
#include "padinput.h"
#include "sound.h"
#undef private
#undef protected

static int failures;
static int layoutNow;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL (layout %d): %s\n", layoutNow, why); ++failures; }
}

struct CollisionTestAccess {
    static void floor(Collision& col, int cx, int cy, const int32_t at[3]) {
        if (col.world_.empty()) col.world_.assign(10000 * 4, 0);
        auto c = std::make_unique<Collision::Cell>();
        c->loaded = true;
        c->groundMap.assign(400, 0x55);
        c->boxes.push_back({at[0], at[1], -4096, 200 * 4096, 200 * 4096, 4096, 0, 0});
        col.cells_[cx * 100 + cy] = std::move(c);
    }
};

namespace {
constexpr int32_t kBase[3] = {-2900 * 4096, -1975 * 4096, 0};
constexpr int kBat = 1, kPistol = 5, kGrenade = 21, kSniper = 18;
using Pad = std::function<void(HostPad&)>;

struct World {
    std::unique_ptr<Game> owner = std::make_unique<Game>();
    Game& g = *owner;
    HostPad pad;

    explicit World(int layout) {
        layoutNow = layout;
        gEventManager().init();
        pad.connected = true;
        Host_TestPad(&pad);
        Host_TestDevice(InputDevice::Gamepad);
        g.pcSettings.controllerLayout = layout;
        g.pcSettings.mouseAim = false;
        Host_SetControllerLayout(layout);
        g.vehicleInfos.resize(7);
        std::memset(g.vehicleInfos.data(), 0, g.vehicleInfos.size() * sizeof(VehicleInfo));
        for (VehicleInfo& v : g.vehicleInfos) {
            const auto s16 = [&](int at, int value) { const int16_t x = (int16_t)value; std::memcpy(v.raw + at, &x, 2); };
            const auto s32 = [&](int at, int32_t value) { std::memcpy(v.raw + at, &value, 4); };
            s16(0x28, 2 << 12); s16(0x2A, 4 << 12); s16(0x2C, 1 << 12); s16(0x38, 0x800);
            s32(0x50, 1 << 12); s32(0x10C, 2);
            v.raw[0x8E] = 1;   // (it has a siren)
        }
        for (int cx = 10; cx <= 14; ++cx) for (int cy = 8; cy <= 12; ++cy) CollisionTestAccess::floor(g.collision, cx, cy, kBase);
        std::copy(kBase, kBase + 3, g.player.pos);
        g.player.fwd[0] = 0; g.player.fwd[1] = 4096;
        g.playerCar = -1;
        g.playerWeapons.clearAll();
        for (int type : {kBat, kPistol, kGrenade}) check(g.playerWeapons.give(type, 20, true), "a weapon to hold");
        g.playerWeapons.setUse(0, false);
    }
    ~World() { Host_TestPad(nullptr); }

    void tick(int n = 1) {
        while (n-- > 0) {
            Host_TestPad(&pad);
            g.menuPad.tick(g);
            ++g.frame;
            g.tick();
        }
    }
    void hold(const Pad& set, int n = 1) { pad = HostPad{}; pad.connected = true; set(pad); tick(n); }
    void letGo(int n = 1) { hold([](HostPad&) {}, n); }
    // a button's press as Game::run hears of it: the key it stands for, then the pad's state for a tick
    void press(SDL_GameControllerButton button, const Pad& set) {
        if (const int k = Host_PadKey(button))
            if (!g.key(k) && (g.playKey(k) == g.pcSettings.keyEnterCar || k == SDL_SCANCODE_RETURN)) g.enterPressed = true;
        hold(set, 2);
        letGo(1);
    }
    double moved(const int32_t from[3]) const {
        return std::hypot((double)g.player.pos[0] - from[0], (double)g.player.pos[1] - from[1]) / 4096;
    }
    void drive(int info = 0) {
        g.cars.emplace_back();
        g.cars.back().init(g.vehicleInfos[info], info, kBase, 0, 0);
        g.cars.back().uid = 77;
        g.cars.back().engineOn = true;   // (as getting in leaves it)
        g.playerCar = (int)g.cars.size() - 1;
        g.playerSeat = 0;
        g.player.hidden = true;
        g.carCam.setBehind(car());
        tick(3);
    }
    Vehicle& car() { return g.cars[g.playerCar]; }
};

double run(int layout, const Pad& set, int n = 40) {
    World w(layout);
    w.hold(set, n);
    return w.moved(kBase);
}

void onFoot(int layout) {
    const double plain = run(layout, [](HostPad& p) { p.ly = 1; });
    check(plain > 1, "the stick walks him");
    check(run(layout, [](HostPad& p) { p.ly = 1; p.a = true; }) > plain * 1.1, "A runs");
    {
        World w(layout);
        w.hold([](HostPad& p) { p.lx = 1; }, 40);
        check(w.g.player.pos[0] - kBase[0] > 4096 && std::abs(w.g.player.pos[1] - kBase[1]) < 4096, "the stick to the right goes right");
    }
    {
        World w(layout);
        w.hold([](HostPad& p) { p.lx = 0.1f; p.ly = 0.1f; }, 20);
        if (layout == kPadOriginal) check(w.moved(kBase) < 0.01, "within 0.15 the stick is still");
        w.letGo(30);
        int32_t from[3];
        std::copy(w.g.player.pos, w.g.player.pos + 3, from);
        w.hold([](HostPad& p) { p.up = true; }, 20);
        check(w.moved(from) < 0.01, "the D-pad does not walk him");
    }
    {   // 30 degrees off straight ahead: the original goes by eighths of a turn
        World w(layout);
        w.hold([](HostPad& p) { p.lx = 0.5f; p.ly = 0.866f; }, 40);
        const double a = std::atan2((double)w.g.player.pos[0] - kBase[0], (double)w.g.player.pos[1] - kBase[1]) * 180 / 3.14159265;
        check(std::fabs(a - (layout == kPadOriginal ? 45 : 30)) < 4, "the way he goes for a slanted stick");
    }
}

void weapons(int layout) {
    const Pad fire = [layout](HostPad& p) { if (layout == kPadModern) p.rt = 1; else p.b = true; };
    {
        World w(layout);
        w.g.playerWeapons.setUse(kPistol, false);
        w.letGo(40);
        const int before = w.g.playerWeapons.current()->ammoCount();
        w.hold(fire, 10);
        check(w.g.playerWeapons.current()->ammoCount() < before, "the attack button fires");
    }
    {   // a throw
        World w(layout);
        w.letGo(40);
        Weapon* s = w.g.playerWeapons.inSlot(8);
        check(s && s->type == kGrenade, "the grenades are the secondary weapon");
        if (!s) return;
        const int before = s->ammoCount();
        if (layout == kPadOriginal) {
            w.hold([](HostPad& p) { p.lb = true; p.lx = 1; }, 3);
            check(w.g.padThrow_.armed && s->ammoCount() == before, "the shoulder and the stick aim");
            w.hold([](HostPad& p) { p.lb = true; p.lx = 1; p.b = true; }, 6);
            check(s->ammoCount() == before && w.g.padThrow_.power > 0x40 && !w.g.playerFiring, "the button charges, and does not attack");
            w.hold([](HostPad& p) { p.lb = true; p.lx = 1; }, 1);
            check(w.g.player.throwPower > 0x40 && w.g.player.throwPower <= 0x80, "with the power it had");
            check(w.g.padThrowDir_[0] > 4000 && std::abs(w.g.padThrowDir_[1]) < 100, "to where the stick points");
        } else {
            w.hold([layout](HostPad& p) { if (layout == kPadClassic) p.x = true; else p.lt = 1; }, 6);
            w.letGo(1);
        }
        check(s->ammoCount() == before - 1, "one is thrown");
    }
    {   // the next and the previous weapon
        World w(layout);
        w.letGo(2);
        const int first = w.g.playerWeapons.cur;
        const auto step = [&](bool next) {
            if (layout == kPadOriginal)
                w.press(next ? SDL_CONTROLLER_BUTTON_DPAD_RIGHT : SDL_CONTROLLER_BUTTON_DPAD_LEFT,
                        [next](HostPad& p) { (next ? p.right : p.left) = true; });
            else
                w.press(next ? SDL_CONTROLLER_BUTTON_RIGHTSHOULDER : SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
                        [next](HostPad& p) { (next ? p.rb : p.lb) = true; });
        };
        step(true);
        const int second = w.g.playerWeapons.cur;
        check(second != first, "the next weapon");
        step(true);
        check(w.g.playerWeapons.cur != second && w.g.playerWeapons.cur != first, "and the one after it");
        step(false);
        check(w.g.playerWeapons.cur == second, "the previous one");
        if (layout == kPadOriginal) {
            w.press(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, [](HostPad& p) { p.rb = true; });
            w.press(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, [](HostPad& p) { p.lb = true; });
            check(w.g.playerWeapons.cur == second, "the shoulders do not switch in the original's");
            w.hold([](HostPad& p) { p.rb = p.right = true; }, 2);
            w.hold([](HostPad& p) { p.rb = true; }, 1);
            check(w.g.playerWeapons.cur == second, "nor the D-pad with the right one held");
        }
    }
    {   // the scope's zoom
        World w(layout);
        w.g.playerWeapons.give(kSniper, 5, true);
        w.g.playerWeapons.setUse(kSniper, false);
        w.letGo(3);
        check(w.g.scope.active && !w.g.scope.zoomed, "the rifle is up");
        if (layout == kPadOriginal) w.press(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, [](HostPad& p) { p.lb = true; });
        else w.press(SDL_CONTROLLER_BUTTON_RIGHTSTICK, [](HostPad& p) { p.rsClick = true; });
        check(w.g.scope.zoomed, "zoomed in");
        const int32_t x = w.g.scope.pos[0], y = w.g.scope.pos[1];
        w.hold([](HostPad& p) { p.ly = 1; }, 5);
        check((w.g.scope.pos[0] != x || w.g.scope.pos[1] != y) && w.moved(kBase) < 0.5, "the stick moves the scope, not him");
    }
}

void locksOn() {   // the original's lock button
    World w(kPadOriginal);
    w.g.playerWeapons.setUse(kPistol, false);
    Pedestrians::Ped p;
    p.uid = 500;
    p.body.playerControlled = false;
    std::copy(kBase, kBase + 3, p.body.pos);
    p.body.pos[1] += 5 * 4096;
    p.body.health = 100;
    p.script.on = true;
    w.g.peds.peds.push_back(p);
    w.letGo(3);
    check((bool)w.g.targeting.target, "somebody in front of him");
    const int ammo = w.g.playerWeapons.current()->ammoCount();
    w.hold([](HostPad& q) { q.rb = true; }, 2);
    w.letGo(3);
    check(w.g.targeting.targeted.uid == 500 && w.g.playerWeapons.current()->ammoCount() == ammo, "a tap locks on, without a shot");
    w.hold([](HostPad& q) { q.rb = true; }, 2);
    w.letGo(2);
    check(!w.g.targeting.targeted, "another lets go");
    w.hold([](HostPad& q) { q.rb = true; }, 15);
    check((bool)w.g.targeting.targeted, "held, it locks as well");
    w.letGo(2);
    check(!w.g.targeting.targeted, "and lets go with the button");
}

void driving(int layout) {
    const Pad gas = [layout](HostPad& p) { if (layout == kPadModern) p.rt = 1; else p.a = true; };
    const Pad brake = [layout](HostPad& p) { if (layout == kPadModern) p.lt = 1; else p.x = true; };
    {
        World w(layout);
        w.drive();
        check(w.g.playerCar >= 0, "he is in the car");
        if (w.g.playerCar < 0) return;
        // (the made-up record has no torque and no gears: the car's own state for the frame, not how far it gets)
        w.car().tyre_[0].onGround = w.car().tyre_[1].onGround = true;   // (no gas in the air; it has no springs either)
        w.hold(gas, 1);
        check((w.car().b62_ & 1) && !(w.car().b64_ & 2) && w.car().throttleAbs_ == 0x1000, "the car has full gas");
        w.hold([](HostPad& p) { p.lx = 1; }, 2);
        check((w.car().b62_ & 8) && w.car().steerInputAbs_ == 0x1000 && !w.car().throttleAbs_, "is steered to the right");
        w.hold([](HostPad& p) { p.lx = -1; }, 2);
        check((w.car().b62_ & 4) && w.car().steerInputAbs_ == 0x1000, "and to the left");
        w.hold(brake, 2);
        check(((w.car().b64_ & 2) || (w.car().b64_ & 4)) && w.car().throttleAbs_ == 0x1000, "and brakes or reverses");
        w.letGo(2);
        check(!w.car().throttleAbs_ && !w.car().steerInputAbs_, "and is let go");
    }
    // what the pad asks of the car, one control at a time
    const auto asked = [&](const Pad& set, bool& horn) {
        HostPad p;
        p.connected = true;
        set(p);
        Vehicle::Controls c;
        PadInput_Driving(p, c, horn, layout);
        return c;
    };
    bool horn = false;
    check(asked([layout](HostPad& p) { (layout == kPadModern ? p.a : p.rb) = true; }, horn).handbrake && !horn, "the handbrake");
    if (layout == kPadOriginal) {
        check(asked([](HostPad& p) { p.lt = 0.9f; }, horn).handbrake, "and on the left trigger");
        check(asked([](HostPad& p) { p.rt = 0.9f; }, horn).throttle == 0x1000 && !asked([](HostPad& p) { p.rt = 0.8f; }, horn).throttle,
              "the right trigger is a button from 0.88");
        check(asked([](HostPad& p) { p.lx = 0.2f; }, horn).steer == 0x1000 && !asked([](HostPad& p) { p.lx = 0.15f; }, horn).steer,
              "the steering is all or nothing past 0.15");
        const Vehicle::Controls both = asked([](HostPad& p) { p.a = p.x = true; }, horn);
        check(both.burnout && !both.throttle, "both pedals burn out");
    }
    {
        World w(layout);
        w.drive();
        const bool was = w.car().siren;
        const Pad horns = [layout](HostPad& p) { (layout == kPadModern ? p.x : layout == kPadClassic ? p.lb : p.down) = true; };
        w.hold(horns, 2);
        check(TheSound().horn, "the horn sounds");
        if (layout == kPadOriginal) {
            check(w.car().siren != was, "and the siren changes with it");
            w.hold(horns, 5);
            check(w.car().siren != was, "once for a press");
        }
        w.letGo(1);
        check(!TheSound().horn, "and stops");
    }
    {   // burnout, on a car that can
        World w(layout);
        w.g.vehicleInfos[0].raw[0x8F] |= 2;
        w.drive();
        w.car().tyre_[1].onGround = true;
        w.hold([&](HostPad& p) { gas(p); brake(p); }, 3);
        check(w.car().burnout_ == 1, "accelerate and brake burn out");
    }
    {   // the radio: its app opens with a key in the other two
        World w(layout);
        w.drive();
        w.g.radio.stations_.resize(3);
        for (auto& s : w.g.radio.stations_) s.available = true;
        w.g.radio.selected_ = 0;
        if (layout == kPadOriginal) {
            w.press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, [](HostPad& p) { p.right = true; });
            check(w.g.radio.selected_ == 1 && w.car().radioStation == 1, "the D-pad's right is the next station");
            w.press(SDL_CONTROLLER_BUTTON_DPAD_LEFT, [](HostPad& p) { p.left = true; });
            check(w.g.radio.selected_ == 0, "and its left the one before");
        } else {
            if (layout == kPadClassic) w.press(SDL_CONTROLLER_BUTTON_DPAD_DOWN, [](HostPad& p) { p.down = true; });
            else w.press(SDL_CONTROLLER_BUTTON_BACK, [](HostPad& p) { p.back = true; });
            check(w.g.radio.appOpen(), "the radio app opens");
        }
    }
}

void enterAndMenus(int layout) {
    {
        World w(layout);
        w.g.cars.emplace_back();
        const int32_t at[3] = {kBase[0] + 4 * 4096, kBase[1], 0};
        w.g.cars.back().init(w.g.vehicleInfos[0], 0, at, 0, 0);
        w.g.cars.back().uid = 78;
        w.g.pcSettings.keyEnterCar = SDL_SCANCODE_J;   // the keyboard's key moved: the pad's button does not
        w.press(SDL_CONTROLLER_BUTTON_Y, [](HostPad& p) { p.y = true; });
        check(w.g.task.op != Game::CarTask::None || w.g.playerCar >= 0, "Y makes for the car");
    }
    {
        World w(layout);
        w.drive();
        w.press(SDL_CONTROLLER_BUTTON_Y, [](HostPad& p) { p.y = true; });
        check(w.g.task.op != Game::CarTask::None || w.g.playerCar < 0, "and gets out of it");
    }
    const auto opens = [&](SDL_GameControllerButton button, const Pad& set, const char* why) {
        World w(layout);
        w.g.pda.bodyTexture_ = 1;   // (never drawn here)
        w.letGo(1);
        w.press(button, set);
        check(w.g.pdaOpen_ || w.g.mapScreen.isOpen() || w.g.pauseOpen, why);
        if (w.g.pdaOpen_) w.g.closePda();
        w.g.pda.bodyTexture_ = 0;
    };
    opens(SDL_CONTROLLER_BUTTON_START, [](HostPad& p) { p.start = true; }, "Start opens the PDA");
    if (layout == kPadModern) opens(SDL_CONTROLLER_BUTTON_DPAD_DOWN, [](HostPad& p) { p.down = true; }, "the D-pad's down opens the map");
    if (layout == kPadClassic) opens(SDL_CONTROLLER_BUTTON_BACK, [](HostPad& p) { p.back = true; }, "Back opens the map");
}

void cameras(int layout) {
    const Pad behind = [layout](HostPad& p) { if (layout == kPadOriginal) p.lt = 0.5f; else p.lsClick = true; };
    const auto off = [](int yaw, int heading) { return std::abs((int16_t)(yaw - heading)); };
    {
        World w(layout);
        w.letGo(2);
        w.g.camera.yaw = (uint16_t)(w.g.player.heading() + 0x3000);
        w.letGo(20);
        const int before = off(w.g.camera.yaw, w.g.player.heading());
        w.hold(behind, 90);
        check(before > 0x2000 && off(w.g.camera.yaw, w.g.player.heading()) < 0x800, "the camera goes behind him");
    }
    {   // a car that stands still
        World w(layout);
        w.drive();
        w.g.carCam.pos_[1] = w.car().pos[1] + (w.car().pos[1] - w.g.carCam.pos_[1]);
        w.letGo(30);
        check(w.g.carCam.pos_[1] > w.car().pos[1], "the camera stays in front of a standing car");
        w.hold(behind, 150);
        check(w.g.carCam.pos_[1] < w.car().pos[1], "until it is asked behind it");
    }
}

void prompts() {   // no layout names one button for two things done at once
    PcSettings s;
    Host_TestDevice(InputDevice::Gamepad, PadBrand::Xbox);
    s.controllerLayout = kPadOriginal;
    check(InputPrompt(InputAction::Fire, s) == "B" && InputPrompt(InputAction::Accelerate, s) == "A" &&
              InputPrompt(InputAction::NextWeapon, s) == "D-pad right" && InputPrompt(InputAction::Horn, s) == "D-pad down",
          "the original's names");
    s.controllerLayout = kPadModern;
    check(InputPrompt(InputAction::Map, s) == "D-pad down" && InputPrompt(InputAction::WeaponWheel, s) == "View", "Modern's map");
    s.controllerLayout = kPadClassic;
    check(InputPrompt(InputAction::Map, s) == "View" && InputPrompt(InputAction::WeaponWheel, s) == "D-pad down", "and Classic's");
    check(PcSettings{}.controllerLayout == kPadModern, "Modern is what a new player has");
}
}   // namespace

// The flying kick, which KEN_A02 asks for, is on every layout, and once a press
static void kicks(int layout) {
    World w(layout);
    const auto frame = [&] { Host_TestPad(&w.pad); w.g.flyKickPressed = false; w.g.padPlay(0); return w.g.flyKickPressed; };
    frame();
    if (layout == kPadOriginal) { w.pad.lb = true; check(!frame(), "the shoulder alone is no kick"); }
    (layout == kPadModern ? w.pad.x : layout == kPadClassic ? w.pad.rsClick : w.pad.a) = true;
    check(frame(), "a flying kick");
    check(!frame(), "one for a press");
}

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-pad-layouts-synthetic";
    std::filesystem::create_directories(dir);
    WeaponTables table{};
    for (WeaponInfo& w : table.info) { w.scale[0] = w.scale[1] = 4096; w.maxAmmo = 100; w.slot = 6; w.range = 30 * 4096; w.fireDelay = 5; }
    table.info[0].slot = 0; table.info[0].maxAmmo = -1;
    table.info[kBat].slot = 1; table.info[kBat].maxAmmo = -1;
    table.info[kPistol].slot = 2; table.info[kPistol].clip = 10;
    table.info[kSniper].slot = 5; table.info[kSniper].clip = 1;
    for (int type = 20; type < 26; ++type) table.info[type].slot = 8;
    for (int32_t& life : table.traceLife) life = 3;
    {
        std::ofstream f(dir / "weapon_tables.bin", std::ios::binary);
        f.write("CTWWPN01", 8);
        f.write((const char*)table.info, sizeof table.info);
        f.write((const char*)table.defaultAmmo, sizeof table.defaultAmmo);
        f.write((const char*)table.traceLife, sizeof table.traceLife);
    }
    check(Weapons_Init(dir.string()), "the made-up weapons load");
    for (int layout = 0; layout < kPadLayouts; ++layout) {
        onFoot(layout);
        weapons(layout);
        driving(layout);
        enterAndMenus(layout);
        cameras(layout);
        kicks(layout);
    }
    locksOn();
    prompts();
    std::filesystem::remove_all(dir);
    SDL_Quit();
    if (!failures) std::puts("pad_layouts: ok");
    return failures != 0;
}
