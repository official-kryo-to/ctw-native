// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The on-screen touch controls (port/game/touchpad.cpp) through the game's own ticks, with several fingers at once, on
// synthetic data and a made-up layout of the buttons.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "lookups.h"
#include "os/os.h"
#include <SDL.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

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

namespace {
constexpr int32_t kBase[3] = {-2900 * 4096, -1975 * 4096, 0};   // sector (12, 10)

void layout(const std::filesystem::path& dir) {
    static const int16_t at[20][2] = {{100, 600}, {980, 680}, {980, 600}, {950, 480}, {950, 590}, {950, 480}, {950, 590},
        {70, 610}, {190, 610}, {950, 700}, {50, 180}, {510, 380}, {930, 650}, {240, 320}, {940, 60}, {840, 590},
        {930, 460}, {950, 340}, {0, 0}, {0, 0}};
    std::ofstream f(dir / "buttonconfig", std::ios::binary);
    std::vector<char> out(1 + 21 * 12, 0);
    for (int i = 0; i < 20; ++i) std::memcpy(&out[1 + (size_t)i * 12 + 4], at[i], 4);
    f.write(out.data(), (std::streamsize)out.size());
}

struct World {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    std::vector<HostTouch> fingers;

    explicit World(const std::string& dir) {
        g.vehicleInfos.resize(1);
        VehicleInfo& v = g.vehicleInfos[0];
        std::memset(&v, 0, sizeof v);
        const auto s16 = [&](int at, int value) { const int16_t x = (int16_t)value; std::memcpy(v.raw + at, &x, 2); };
        const auto s32 = [&](int at, int32_t value) { std::memcpy(v.raw + at, &value, 4); };
        s16(0x28, 2 << 12); s16(0x2A, 4 << 12); s16(0x2C, 1 << 12); s16(0x38, 0x800);
        s32(0x50, 1 << 12);
        s32(0x10C, 4);
        // made-up handling: rear wheels driven, axles 1.25 either side of the middle, four gears
        s16(0x32, 0x400); s16(0x34, 0); s16(0x36, 0x800); s16(0x3A, 0x1400); s16(0x3C, -0x1400);
        for (int at : {0x40, 0x42, 0x44, 0x46, 0x48}) s16(at, 0x1000);
        s32(0x54, 4 << 12); s32(0x58, 0x1000); s32(0x5C, 0x1000);
        s32(0x60, 40 << 12); s32(0x64, 90 << 12);
        s32(0x6C, 0x1000); s32(0x70, 6000 << 12);
        v.raw[0x4C] = 4; s16(0x4E, 120);
        GameplayTables& gears = const_cast<GameplayTables&>(TheGameplayTables());
        for (int i = 0; i < 6; ++i) gears.topRatio[i] = 0x1000;
        const int ratios[8] = {-3, 0, 3, 2, 1, 1, 1, 1};
        for (int i = 0; i < 8; ++i) gears.gearRatio[i] = (int64_t)ratios[i] * (1LL << 32);
        for (int seat = 0; seat < 4; ++seat) {   // the doors a unit and a half out, the seats half a unit
            const int side = seat & 1 ? 1 : -1, back = seat < 2 ? 1 : -1;
            v.raw[0x94 + seat] = (uint8_t)(seat + 1);
            s32(0x98 + seat * 8, side * 0x1800);
            s32(0x9C + seat * 8, back * 0x800);
            s32(0xDC + seat * 12, side * 0x800);
            s32(0xE0 + seat * 12, back * 0x800);
        }
        for (int cx = 11; cx <= 13; ++cx) for (int cy = 9; cy <= 11; ++cy) CollisionTestAccess::floor(g.collision, cx, cy, kBase);
        std::copy(kBase, kBase + 3, g.player.pos);
        g.pcSettings.touchEnabled = true;
        check(g.touchPad.load(dir), "the layout loads");
        Host_TestTouches(&fingers);
        Host_TestDevice(InputDevice::Touch);
        ticks(4);
    }
    ~World() { Host_TestTouches(nullptr); }

    void ticks(int n) {
        while (n-- > 0) {
            g.tick();
            for (size_t i = 0; i < fingers.size();) {   // what the next pump does
                fingers[i].pressed = false;
                if (fingers[i].released) fingers.erase(fingers.begin() + (std::ptrdiff_t)i);
                else ++i;
            }
        }
    }
    static void pixels(int& x, int& y) {   // the HUD's 768 high space on the window
        const int W = (int)OS_ScreenGetWidth(), H = (int)OS_ScreenGetHeight();
        x = (int)std::lround((x + (768 * W / H - 1024) / 2) * (H / 768.0));
        y = (int)std::lround(y * (H / 768.0));
    }
    void down(long long id, int x, int y) { pixels(x, y); fingers.push_back({id, x, y, true, false}); }
    void move(long long id, int x, int y) { pixels(x, y); for (HostTouch& t : fingers) if (t.id == id) { t.x = x; t.y = y; } }
    void up(long long id) { for (HostTouch& t : fingers) if (t.id == id) t.released = true; }
    void press(long long id, int button) {
        const TouchPad::Button& b = g.touchPad.button(button);
        if (b.fixedBox) down(id, b.box[0] + b.box[2] / 2, b.box[1] + b.box[3] / 2);
        else down(id, b.sprite.x, b.sprite.y);
    }
    const TouchPad::Output& out() const { return g.touchPad.output(); }
};
}   // namespace

int main() {
    SDL_Init(SDL_INIT_EVENTS);
    const auto dir = std::filesystem::temp_directory_path() / "ctw_touchpad_test";
    std::filesystem::create_directories(dir);
    layout(dir);

    World w(dir.string());
    Game& g = w.g;
    check(g.touchPad.mode() == 1, "on foot");
    check(g.touchPad.button(TouchPad::kWeapon).sprite.id >= 0, "the weapon's button is there");

    // the stick: up to the right, then fire with a second finger while he walks
    const int32_t from[2] = {g.player.pos[0], g.player.pos[1]};
    w.down(1, 0, 600);
    w.ticks(2);
    w.move(1, 30, 570);
    w.ticks(10);
    check(w.out().direction == 1 && !w.out().run, "a short drag walks to the upper right");
    check(g.player.pos[0] > from[0] && g.player.pos[1] > from[1], "and he moves that way");
    w.press(2, TouchPad::kWeapon);
    w.ticks(2);
    check(g.playerFiring && w.out().direction == 1, "the second finger fires, the first still walks");
    const int32_t firing[2] = {g.player.pos[0], g.player.pos[1]};
    w.ticks(10);
    check(g.player.pos[0] > firing[0], "he moves while he fires");
    w.move(1, 160, 600);
    w.ticks(2);
    check(w.out().direction == 2 && w.out().run && g.playerFiring, "to the edge: he runs, and still fires");
    w.up(2);
    w.ticks(2);
    check(!g.playerFiring && w.out().direction == 2, "the fire lifts, the stick stays");
    w.up(1);
    w.ticks(3);
    check(w.out().direction == -1, "and lifts");

    // a quick tap that came and went between two ticks counts; a finger down in a menu does not
    const int W = (int)OS_ScreenGetWidth(), H = (int)OS_ScreenGetHeight();
    w.press(3, TouchPad::kWeapon);
    g.touchPad.gather(true, W, H);
    w.fingers.clear();
    g.touchPad.gather(true, W, H);
    w.ticks(1);
    check(g.playerFiring, "the tap fires");
    w.ticks(2);
    check(!g.playerFiring, "once");
    g.uiPaused = true;
    w.press(4, TouchPad::kWeapon);
    g.touchPad.gather(false, W, H);
    g.uiPaused = false;
    w.ticks(3);
    check(g.touchPad.mode() == 1 && !g.playerFiring, "a finger that came down in the menu does nothing");
    w.up(4);
    w.ticks(2);

    // a flashing button grows bright and stops by itself
    g.flashButton(TouchPad::kWeapon, 1);
    float brightest = 0.f;
    for (int i = 0; i < 40; ++i) { w.ticks(1); brightest = std::max(brightest, g.touchPad.button(TouchPad::kWeapon).sprite.alpha); }
    check(brightest == 1.f, "it flashes");
    w.ticks(60);
    check(!g.touchPad.button(TouchPad::kWeapon).flashing, "and stops");

    // into a car with its button
    check(!g.touchPad.button(TouchPad::kEnterExit).enabled, "no vehicle near: no button");
    const int32_t beside[3] = {g.player.pos[0] + 5 * 4096, g.player.pos[1], g.player.pos[2]};
    g.spawnCar(0, beside, 0);
    check(g.cars.size() == 1, "a car");
    w.ticks(2);
    check(g.touchPad.button(TouchPad::kEnterExit).enabled, "a car near: the button");
    w.press(5, TouchPad::kEnterExit);
    w.ticks(2);
    w.up(5);
    for (int i = 0; i < 400 && g.playerCar < 0; ++i) w.ticks(1);
    check(g.playerCar == 0, "he gets in");
    if (g.playerCar != 0) std::fprintf(stderr, "task %d, %d %d from the car\n", (int)g.task.op, g.player.pos[0] - g.cars[0].pos[0], g.player.pos[1] - g.cars[0].pos[1]);
    if (g.playerCar == 0) {
        for (int i = 0; i < 60; ++i) w.ticks(1);
        check(g.touchPad.mode() == 2 && g.touchPad.button(TouchPad::kWeapon).sprite.id < 0, "the pedals now");
        w.press(6, TouchPad::kAccelerate);
        w.ticks(30);
        check(w.out().accelerate && g.cars[0].speed() > 0x1000, "the accelerator drives off");
        if (g.cars[0].speed() <= 0x1000) std::fprintf(stderr, "speed %d, engine %d, accelerator %d\n", g.cars[0].speed(), (int)g.cars[0].engineOn, (int)w.out().accelerate);
        w.down(7, 0, 600);
        w.ticks(1);
        w.move(7, 80, 600);
        w.ticks(3);
        check(w.out().right && w.out().accelerate, "the stick steers meanwhile");
        const TouchPad::Button& brake = g.touchPad.button(TouchPad::kBrake);
        w.move(6, brake.sprite.x, brake.sprite.y);
        w.ticks(1);
        check(w.out().handbrake && !w.out().brake, "one finger from the accelerator to the brake: the handbrake");
        w.ticks(3);
        check(w.out().handbrake, "held while the brake is");
        w.up(6);
        w.up(7);
        w.ticks(2);
        check(!w.out().handbrake && !w.out().right, "let go");
        w.press(8, TouchPad::kHorn);
        w.ticks(2);
        check(w.out().horn, "the horn");
        w.up(8);
        w.ticks(2);
    }
    Host_TestDevice(InputDevice::KeyboardMouse);
    w.ticks(1);
    check(g.touchPad.mode() == 0, "another device in use: no pad");
    std::filesystem::remove_all(dir);
    return failures ? 1 : 0;
}
