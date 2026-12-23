// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// One device at a time in the player's hands, for the minigame tests: synthetic input into Host_*, then the game's own
// touch step (Game::updateTouch) and the minigames' Process.
#pragma once
#define SDL_MAIN_HANDLED
#define private public
#include "game.h"
#undef private
#include "minigameinput.h"
#include "os/os.h"
#include <SDL.h>
#include <cmath>
#include <cstdio>
#include <vector>

static int failures;
static const char* deviceName = "";
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL (%s): %s\n", deviceName, why); ++failures; }
}

enum class Hand { Pad, Keys, Mouse, Touch };
constexpr Hand kHands[4] = {Hand::Pad, Hand::Keys, Hand::Mouse, Hand::Touch};

struct Hands {
    Game& g;
    Hand hand = Hand::Mouse;
    HostPad pad;
    std::vector<HostTouch> touches;
    long long id = 0;
    explicit Hands(Game& game) : g(game) { Host_TestTouches(&touches); Host_TestPad(&pad); }

    void take(Hand h) {
        static const char* const names[] = {"controller", "keyboard", "mouse", "touch"};
        hand = h;
        deviceName = names[(int)h];
        release();
        Host_TestDevice(h == Hand::Pad ? InputDevice::Gamepad : h == Hand::Touch ? InputDevice::Touch : InputDevice::KeyboardMouse);
        for (int i = 0; i < 3; ++i) frame();
    }
    bool points() const { return hand == Hand::Mouse || hand == Hand::Touch; }
    void release() {
        pad = HostPad{};
        pad.connected = hand == Hand::Pad;
        Host_TestPad(&pad);
        for (int k : {SDL_SCANCODE_SPACE, SDL_SCANCODE_Q, SDL_SCANCODE_E, SDL_SCANCODE_A, SDL_SCANCODE_D, SDL_SCANCODE_W}) key(k, false);
        Host_TestMouse(0, 0, 0, 0);
        Host_TestMouseHeld(0);
        for (HostTouch& t : touches) t.released = true;
    }
    static void key(int k, bool down) { const_cast<Uint8*>(SDL_GetKeyboardState(nullptr))[k] = down; }
    // the pointer down at a place in the running app's space
    void at(float ax, float ay) {
        const int W = (int)OS_ScreenGetWidth(), H = (int)OS_ScreenGetHeight(), extra = ((W * 768 / H - 1024) / 2) * 2;
        const int ortho = g.pdaOrtho();
        const float width = ortho == 4 ? 1024.f : 1024.f + extra, left = ortho == 2 ? -(float)extra : 0.f;
        const int x = (int)std::lround((ax - left) * W / width), y = (int)std::lround(ay * H / 768.f);
        if (hand == Hand::Mouse) { Host_TestMouse(x, y, 0, 0); Host_TestMouseHeld(1); return; }
        if (touches.empty() || touches.back().released) touches.push_back({++id, x, y, true, false});
        else { touches.back().x = x; touches.back().y = y; }
    }
    void act(bool down) { if (hand == Hand::Pad) { pad.a = down; Host_TestPad(&pad); } else key(SDL_SCANCODE_SPACE, down); }
    void left(bool down) { if (hand == Hand::Pad) { pad.lb = down; Host_TestPad(&pad); } else key(SDL_SCANCODE_Q, down); }
    void right(bool down) { if (hand == Hand::Pad) { pad.rb = down; Host_TestPad(&pad); } else key(SDL_SCANCODE_E, down); }
    void up(bool down) { if (hand == Hand::Pad) { pad.ly = down ? 1.f : 0.f; Host_TestPad(&pad); } else key(SDL_SCANCODE_W, down); }

    void frame() {
        g.updateTouch();
        g.sinkingCar.process(g.frame);
        g.processDumpsterApp();
        g.hotwiring.process(g.frame, 12.f);
        ++g.frame;
        for (size_t i = touches.size(); i--;) {   // the next Host_PumpEvents
            touches[i].pressed = false;
            if (touches[i].released) touches.erase(touches.begin() + (long)i);
        }
    }
    void frames(int n) { while (n-- > 0) frame(); }
    void tap(float x, float y) { at(x, y); frame(); release(); frames(3); }
    // turns about (cx, cy), way 1 clockwise, while more() holds
    template <class F> void turn(float cx, float cy, int way, F more) {
        float a = 0;
        for (int n = 0; n < 400 && more(); ++n) {
            if (hand == Hand::Keys) key(way > 0 ? SDL_SCANCODE_D : SDL_SCANCODE_A, true);
            else if (hand == Hand::Pad) { pad.lx = std::cos(a); pad.ly = -std::sin(a); Host_TestPad(&pad); }
            else at(cx + 50.f * std::cos(a), cy + 50.f * std::sin(a));
            a += 0.3f * (float)way;
            frame();
        }
        release();
        frame();
    }
    template <class F> void drag(float x0, float y0, float x1, float y1, F more) {
        for (int i = 0; i <= 20 && more(); ++i) { at(x0 + (x1 - x0) * i / 20.f, y0 + (y1 - y0) * i / 20.f); frame(); }
        release();
        frames(3);
    }
    template <class F> bool wait(F done, int most = 300) {
        for (int n = 0; n < most && !done(); ++n) frame();
        return done();
    }
};
