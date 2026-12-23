// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Sabotaging an engine, on made-up sprites: played to its end by touch and with a controller, closed before that, and left
// by a player who is no longer in his car.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "minigameinput.h"
#include "script/world.h"
#include "os/os.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct EngineSabotageTestAccess {
    using App = EngineSabotageApp;
    static const App::Sprite& tool(const App& a, int i) { return *a.tool_[i]; }
    static const App::Sprite& damage(const App& a, int i) { return *a.damage_[i]; }
    static const App::Sprite& line(const App& a, int i) { return *a.partLine_[i]; }
    static const App::Sprite& fish(const App& a) { return *a.fish_.sprite; }
    static const App::Sprite& fishIn(const App& a) { return *a.fishDone_; }
    static const App::Sprite& tail(const App& a) { return *a.fishTail_; }
    static const App::Sprite& stab(const App& a) { return *a.stab_; }
    static const App::Sprite& prompt(const App& a) { return *a.stabPrompt_; }
    static const App::Sprite& cut(const App& a) { return *a.cut_; }
    static int debris(const App& a) { int n = 0; for (const auto& d : a.debris_) n += d.sprite->shown; return n; }
};
using Access = EngineSabotageTestAccess;

struct Run {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    EngineSabotageApp& app = g.engineSabotage;
    ScriptProcess script;
    int calls = 0;
    HostPad pad;

    explicit Run(bool closes = true) {
        g.vehicleInfos.resize(2);
        std::memset(g.vehicleInfos.data(), 0, g.vehicleInfos.size() * sizeof(VehicleInfo));
        const int32_t at[3] = {0, 0, 0};
        g.playerCar = g.spawnCar(0, at, 0, 0);
        std::vector<SpriteDef> sets[EngineSabotageApp::kSets];
        for (auto& set : sets)
            for (uint16_t i = 0; i < 17; ++i) set.push_back({i, 0, 0, 0, 0, 0, 20, 20});
        app.start(g, sets, script.call([this, closes] {
            ++calls;
            if (closes) g.closeMiniGamesAndLoadHud();
        }));
    }
    ~Run() { Host_TestPad(nullptr); }
    static void key(int k, bool down) { const_cast<Uint8*>(SDL_GetKeyboardState(nullptr))[k] = down; }
    void step(int state, int x, int y) {
        Host_TestPad(&pad);
        TheMinigameInput().sample(true, true);
        TheMinigameInput().step();
        g.touchScreen.pointer(1, state, x, y);
        ++g.touchScreen.frontendFrame;
        g.touchScreen.update();
        Gui::PdaProcessInput(g.touchScreen, g.pdaWindow());
        g.processEngineSabotage();
    }
    void frames(int n) { while (n-- > 0) step(1, 0, 0); }
    void touch(int x, int y) { step(2, x, y); step(3, x, y); step(0, x, y); frames(3); }
    void press(int held = 2) {
        pad.connected = pad.a = true;
        frames(held);
        pad.a = false;
        frames(2);
    }
    void threeTools() {
        frames(12);
        touch(0x443 - 1000 + 40, 0xEA + 40);
        for (int i = 0; i < 4; ++i) touch(482, 312);
        for (int i = 0; i < 2; ++i) touch(260, 595);
        for (int i = 0; i < 3; ++i) touch(525, 599);
        frames(12);
        touch(0x56F - 1000 + 40, 0x173 + 20);
        for (int i = 0; i < 2; ++i) touch(100, 300);
        frames(12);
        touch(0x69B - 1000 + 40, 0x11C + 40);
        touch(600, 100);
        frames(12);
    }
};

static void by_touch() {
    Run r;
    check(r.g.pdaAppUp() && r.g.pdaOrtho() == 0x20 && r.g.minigameCam.active() && r.g.cursorNeeded(), "the app is up");
    check(Access::tool(r.app, 0).off[0] == 0, "the tools are off the screen");
    r.frames(12);
    check(Access::tool(r.app, 0).off[0] == -1000, "and are in after ten frames");
    r.touch(500, 700);
    check(r.app.state() == EngineSabotageApp::kChoose, "a touch beside them picks none");
    r.touch(0x443 - 1000 + 40, 0xEA + 40);
    check(r.app.state() == EngineSabotageApp::kPickPart && Access::line(r.app, 0).shown, "the hammer, for the first part");
    r.frames(12);
    check(Access::tool(r.app, 0).off[0] == 0, "the tools go out again");
    r.touch(482 + 0xA0, 312);
    check(r.app.state() == EngineSabotageApp::kPickPart, "a touch beside the part does nothing");
    r.step(2, 482 + 0x9F, 312);
    check(r.app.state() == EngineSabotageApp::kHammering && !Access::damage(r.app, 0).shown, "one on it is a blow");
    check(Access::debris(r.app) == 25, "splinters fly");
    r.step(3, 482, 312);
    r.step(0, 482, 312);
    r.frames(4);
    check(Access::debris(r.app) == 0 && r.app.hitsNeeded(0) == 4, "for three frames, and holding it is one blow");
    r.touch(482, 312);
    check(Access::damage(r.app, 0).shown && Access::damage(r.app, 0).data == 5, "the second shows");
    r.frames(95);
    check(Access::line(r.app, 0).shown, "a second and a half without a blow, the outline is back");
    r.touch(482, 312);
    r.touch(482, 312);
    check(r.app.hitsNeeded(0) == 0 && Access::damage(r.app, 0).data == 6 && r.app.part() == 1 &&
          r.app.state() == EngineSabotageApp::kPickPart && Access::line(r.app, 1).shown, "the fourth smashes it: the next part");
    r.touch(260, 595);
    r.touch(260, 595);
    check(r.app.hitsNeeded(1) == 0 && r.app.part() == 2, "two for that");
    for (int i = 0; i < 3; ++i) r.touch(525, 599);
    check(r.app.done(EngineSabotageApp::kHammer) && r.app.state() == EngineSabotageApp::kChoose, "three for the last");
    r.frames(12);
    check(Access::tool(r.app, 0).alpha == 0.f && Access::tool(r.app, 1).alpha == 1.f, "the hammer is gone");
    r.touch(0x443 - 1000 + 40, 0xEA + 40);
    check(r.app.state() == EngineSabotageApp::kChoose, "and not to be had again");
    r.touch(0x56F - 1000 + 40, 0x173 + 20);
    check(r.app.state() == EngineSabotageApp::kStabbing, "the screwdriver");
    r.touch(100, 0xB8);
    check(!Access::stab(r.app).shown, "above the radiator it does nothing");
    r.touch(100, 300);
    check(Access::stab(r.app).shown && Access::stab(r.app).data == 2, "a hole");
    r.frames(50);
    check(Access::prompt(r.app).shown, "he is reminded to go on");
    r.touch(100, 300);
    check(Access::stab(r.app).data == 3 && r.app.done(EngineSabotageApp::kScrewdriver) && !Access::prompt(r.app).shown, "two");
    r.frames(12);
    r.touch(0x69B - 1000 + 40, 0x11C + 40);
    check(r.app.state() == EngineSabotageApp::kCutting, "the cutters");
    r.touch(600, 100);
    check(Access::cut(r.app).shown && r.app.done(EngineSabotageApp::kCutters), "one snip");
    r.frames(12);
    check(Access::fish(r.app).shown, "the fish lies there");
    r.touch(0x200, 0x1A0);
    check(r.app.state() == EngineSabotageApp::kFishing, "it is picked like a tool");
    r.step(2, 0x200, 0x1A0);
    r.step(3, 0x200, 0x1A0);
    r.step(3, 0x200, 0x1A0 + 100);
    const int y = Access::fish(r.app).pos[1];
    check(y > 0x178 && Access::fish(r.app).pos[0] > 0x172, "dragged down, it goes along its line");
    r.step(3, 0x200, 0x1A0 + 50);
    check(Access::fish(r.app).pos[1] == y, "and not back");
    for (int i = 100; i <= 400 && r.app.state() != EngineSabotageApp::kDone; i += 20) r.step(3, 0x200 + i / 3, 0x1A0 + i);
    check(r.app.state() == EngineSabotageApp::kDone && !Access::fish(r.app).shown && Access::fishIn(r.app).shown, "it is in");
    r.step(0, 0x240, 0x280);
    const int tail = Access::tail(r.app).data;
    r.frames(6);
    check(Access::tail(r.app).data != tail, "its tail beats");
    r.frames(75);
    check(r.calls == 0 && r.app.active(), "for ninety frames nothing more");
    r.frames(12);
    check(r.calls == 1 && !r.app.active() && !r.g.pdaAppUp() && !r.g.minigameCam.active() && r.g.pdaWindow() == nullptr,
          "then the script is told, and closes the app");
    check(r.g.touchScreen.dragNeedsMove && r.g.hudText.currentHelp() == nullptr, "which leaves the touch and the help as they were");
}

static void by_keys() {
    Host_TestDevice(InputDevice::KeyboardMouse);
    Run r;
    r.frames(12);
    const auto space = [&] {
        Run::key(SDL_SCANCODE_SPACE, true);
        r.frames(2);
        Run::key(SDL_SCANCODE_SPACE, false);
        r.frames(2);
    };
    const auto way = [&](int k) { Run::key(k, true); r.frames(1); Run::key(k, false); r.frames(1); };
    space();
    check(r.app.state() == EngineSabotageApp::kPickPart, "Space takes the hammer, after a time with the controller too");
    way(SDL_SCANCODE_A);
    check(r.app.part() == 1, "A: the left part");
    way(SDL_SCANCODE_RIGHT);
    check(r.app.part() == 2, "right: the right one");
    way(SDL_SCANCODE_W);
    check(r.app.part() == 0, "W: the upper one");
    for (int i = 0; i < 16 && r.calls == 0; ++i) space();   // as many as with the controller
    check(r.calls == 1 && !r.app.active(), "and Space alone sabotages the engine");
}

static void by_pad() {
    Host_TestDevice(InputDevice::Gamepad);
    Run r;
    r.frames(12);
    r.press(9);
    check(r.app.state() == EngineSabotageApp::kChoose, "A held for 9 frames is no tap");
    r.press();
    check(r.app.state() == EngineSabotageApp::kPickPart && r.app.part() == 0, "a tap takes the hammer");
    r.pad.lx = -1.f;
    r.frames(3);
    check(r.app.part() == 1 && Access::line(r.app, 1).shown && !Access::line(r.app, 0).shown, "the stick to the left: the left part");
    r.pad.lx = 1.f;
    r.frames(3);
    check(r.app.part() == 1, "it has to come back first");
    r.pad.lx = 0.f;
    r.frames(1);
    r.pad.lx = 1.f;
    r.frames(1);
    check(r.app.part() == 2, "then to the right");
    r.pad.lx = 0.f;
    r.pad.ly = 1.f;
    r.frames(1);
    r.pad.ly = 0.f;
    r.frames(1);
    r.pad.ly = 1.f;
    r.frames(1);
    check(r.app.part() == 0, "and up");
    r.pad.ly = 0.f;
    for (int i = 0; i < 9; ++i) r.press();
    check(r.app.done(EngineSabotageApp::kHammer), "nine blows");
    r.press();
    check(r.app.state() == EngineSabotageApp::kStabbing, "then the screwdriver");
    r.press();
    r.press();
    r.press();
    check(r.app.state() == EngineSabotageApp::kCutting, "the cutters");
    r.press();
    check(r.app.done(EngineSabotageApp::kCutters), "a snip");
    r.press();
    check(r.app.state() == EngineSabotageApp::kFishing && r.calls == 0, "the fish");
    r.press();
    check(r.calls == 1 && !r.app.active(), "and A puts it in, which ends it at once");
}

static void left() {
    Run r;
    r.threeTools();
    check(r.app.done(EngineSabotageApp::kCutters), "three tools used");
    r.script.stop();
    r.g.closeMiniGamesAndLoadHud();
    check(!r.app.active() && r.calls == 0, "a script whose time is up closes it, and is not told that it is done");
    Run out(false);
    out.frames(5);
    out.g.playerCar = -1;
    out.frames(1);
    check(!out.app.active() && out.calls == 1, "out of his car the minigame is over");
    int called = 0;
    script::ScriptPlayer{out.g}.SetEngineSabotageStart(out.script.call([&called] { ++called; }));
    check(!out.app.active() && called == 1, "and on foot there is none");
}

int main(int, char**) {
    by_pad();
    by_keys();
    by_touch();
    left();
    if (!failures) std::puts("enginesabotage: ok");
    return failures ? 1 : 0;
}
