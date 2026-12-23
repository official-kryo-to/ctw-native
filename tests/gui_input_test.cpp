// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The GUI's touch input on synthetic touches: cTouchScreen's frames (taps, drags, swipes), TransformTouches,
// cContainerWnd::WindowProcessInput's messages, and the sinking car's and the hotwiring app's windows through them.
#include "guiwnd.h"
#include "hotwiring.h"
#include "random.h"
#include "sinkingcar.h"
#include <cstdio>
#include <vector>

static int failures;
static void check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}

// cGame::Process's order: the OS's pointer event, then the counter, then Update
static void frame(TouchScreen& ts, int state = 1, int x = 0, int y = 0) {
    ts.pointer(1, state, x, y);
    ++ts.frontendFrame;
    ts.update();
}

struct SinkingCarTestAccess {
    static void arm(SinkingCar& c, std::vector<int>* fades) {
        c.active_ = true;
        c.state_ = 2;
        c.style_ = 0;
        c.hits_ = 0;
        c.needed_ = 4;
        c.off_[0] = -0x28000; c.off_[1] = 0x184000;   // (-40, 388)
        c.fade = [fades](bool toBlack, int frames) { if (toBlack) fades->push_back(frames); };
    }
    static void ready(SinkingCar& c) { c.shakeLeft_ = 0; c.tapsLeft_ = 1; }   // (no shake, the next tap cracks)
    static int hits(const SinkingCar& c) { return c.hits_; }
    static int state(const SinkingCar& c) { return c.state_; }
    static bool crackAt(const SinkingCar& c, int i, int x, int y) {
        return (int)c.crackList_.size() > i && c.crackList_[i].pos[0] == x && c.crackList_[i].pos[1] == y;
    }
};

struct HotWiringTestAccess {   // hard mode without data: its exit button (0x29E, 392) on the layer
    static void run() {
        HotWiring app;
        HudText::Hud hud;
        int result = -1;
        app.hud = &hud;
        app.done_ = [&](bool success, bool quit) { result = !success && quit ? 1 : 0; };
        app.mode_ = 3;
        check(app.startHard({}), "hard mode starts");
        app.active_ = true;
        TouchScreen ts;
        uint32_t f = 0;
        auto step = [&](int state, int x, int y) {
            frame(ts, state, x, y);
            Gui::PdaProcessInput(ts, app.window());
            app.process(f++, 0.f);
        };
        check(app.window() == nullptr, "no input during the intro");
        int frames = 0;
        while (!app.window() && frames < 60) { step(1, 0, 0); ++frames; }
        check(app.window() && app.app_.x == 0 && app.app_.y == 0 && app.exitWnd_.x == 0x29E - 0x2A &&
              app.exitWnd_.y == 392 - 0x2A, "after the intro the app is at rest and its exit button 84 square about it");
        step(2, 600, 300);
        step(0, 600, 300);
        step(1, 0, 0);
        step(1, 0, 0);
        check(result == -1, "a tap off the exit button does nothing");
        step(2, 0x29E, 392);
        for (int i = 0; i < 0x16; ++i) step(3, 0x29E, 392);
        step(0, 0x29E, 392);
        step(1, 0, 0);
        step(1, 0, 0);
        check(result == -1 && app.active_, "a long press on it is no click");
        for (int i = 0; i < 15; ++i) step(1, 0, 0);   // (the tap window, from that release, closes)
        hud.displayHelp(u"help", 0, false, true);
        step(2, 0x29E - 41, 392 + 41);
        check(result == -1, "pressing it does not quit yet");
        step(0, 0x29E - 41, 392 + 41);
        check(result == 1 && !app.active_ && hud.currentHelp() == nullptr,
              "a tap released on it: OnExitButtonPress, the help gone, the app given up");
        check(app.window() == nullptr, "a finished app takes no touches");
    }
};

int main() {
    RandInit(1);
    {   // a tap: down the frame after the event, up the frame after the release; freed one frame later
        TouchScreen ts;
        ts.frontendFrame = 100;
        frame(ts, 2, 300, 400);
        const TouchScreen::Touch& t = ts.touches[0];
        check(t.active && t.down && !t.wasDown && ts.dragStarted, "a touch is down the frame after it began");
        check(ts.dragStart[0] == 300 && ts.dragStart[1] == 400 && ts.count == 1 && ts.held == 1 && ts.newest == &t,
              "the drag starts where the touch came down");
        frame(ts, 3, 300, 400);
        check(t.down && t.wasDown && !ts.dragStarted && !ts.isBeingDragged(), "held still: no drag");
        frame(ts, 0, 310, 395);
        check(t.tap && ts.clicks == 1 && ts.clickTimer == 14 && !t.down && t.wasDown && ts.released,
              "released within 31: a tap, the frame it comes up");
        check(t.handle == 1 && ts.held == 0 && ts.count == 1, "the released touch keeps its pointer one frame");
        frame(ts);
        check(t.active && t.handle == 0 && !t.down && !t.wasDown, "then lets it go");
        frame(ts);
        check(!t.active && ts.count == 0, "and is off the frame after");
        for (int i = 0; i < 12; ++i) frame(ts);
        check(ts.clicks == 0 && ts.dragStart[0] == 0 && ts.dragEnd[0] == 0, "15 frames on the taps and the drag are gone");
    }
    {   // a drag: start less end, in 20.12; a quick wide touch is a swipe
        TouchScreen ts;
        frame(ts, 2, 100, 100);
        frame(ts, 3, 130, 140);
        check(ts.isBeingDragged() && ts.dragEnd[0] == 130 && ts.dragEnd[1] == 140, "a moved touch is dragged");
        int32_t v[2], d[2];
        ts.dragVector(v);
        ts.dragDirection(d);
        check(v[0] == -30 * 4096 && v[1] == -40 * 4096 && ts.dragMagnitude() == 50, "the drag's vector and length");
        check(d[0] == -0x99A && d[1] == -0xCCD, "the drag's direction, normalised");
        frame(ts, 0, 140, 100);
        check(ts.touches[0].swipe == 2 && ts.swipe == 2 && ts.dragEnded(), "40 right in 3 frames: a swipe right");
    }
    {   // TransformTouches on a 1280 x 720 screen: the HUD's, mode 4 stretched, 2 aligned right, 1 aligned left
        int x = 640, y = 360;
        check(TransformTouch(-1, 1280, 720, x, y) && x == 512 && y == 384, "no app: the HUD's middle is (512, 384)");
        x = 640; y = 360;
        check(TransformTouch(4, 1280, 720, x, y) && x == 512 && y == 384, "mode 4: (512, 384)");
        x = 640; y = 360;
        check(TransformTouch(2, 1280, 720, x, y) && x == 342 && y == 384, "mode 2: the extra width on the left");
        x = 640; y = 360;
        check(TransformTouch(1, 1280, 720, x, y) && x == 682, "mode 1: from the left");
        x = 0; y = 0;
        check(TransformTouch(0x20, 1280, 720, x, y) && x == 0 && y == 95, "mode 0x20: 1024 across, about the middle, a hair under 96 cut");
        x = 1480; y = 420;
        check(TransformTouch(0x20, 1960, 840, x, y) && x == 802 && y == 384, "less 200 pixels on a very wide screen");
        check(!TransformTouch(0x40, 1280, 720, x, y), "a mode not on the layer feeds no touch");
    }
    {   // the messages: in both rectangles, in the window's client space, the container's own first
        Gui::ContainerWnd app(nullptr, 0, 0, 0x400, 0x300, 2);
        Gui::Wnd button(&app, 100, 200, 84, 84);
        app.children[1] = &button;
        std::vector<int> got;
        int px = -1, py = -1;
        for (int m = 0; m < Gui::MsgCount; ++m)
            button.setMessageCallback((Gui::WndMsg)m, [&, m](const Gui::MessageParams& p) {
                got.push_back(m);
                if (m <= Gui::MsgHold) {
                    px = static_cast<const Gui::OnClickParams&>(p).x;
                    py = static_cast<const Gui::OnClickParams&>(p).y;
                }
            });
        int appPresses = 0;
        app.setMessageCallback(Gui::MsgPress, [&](const Gui::MessageParams&) { ++appPresses; });
        TouchScreen ts;
        auto step = [&](int state, int x, int y) { frame(ts, state, x, y); Gui::PdaProcessInput(ts, &app); };
        step(2, 110, 230);
        check(appPresses == 1, "the app (no parent) gets the touch too");
        check(got.size() == 2 && got[0] == Gui::MsgPress && got[1] == Gui::MsgDragStart && px == 10 && py == 30,
              "a touch coming down presses the button at (10, 30) and starts a drag on it");
        got.clear();
        step(0, 112, 232);
        check(got.size() == 2 && got[0] == Gui::MsgClick && got[1] == Gui::MsgRelease, "a tap released: click, release");
        got.clear();
        step(1, 0, 0);
        step(2, 110, 230);
        // (DoubleClicked needs the release frame: a second touch coming down is a press)
        check(!got.empty() && got[0] == Gui::MsgPress, "a second touch: a press, no double click");
        got.clear();
        for (int i = 0; i < 0x15; ++i) step(3, 110, 230);
        check(got.size() == 1 && got[0] == Gui::MsgHold, "held 0x15 frames: one hold");
        got.clear();
        step(0, 110, 230);
        check(got.size() == 1 && got[0] == Gui::MsgRelease, "a long touch released: no click");
        got.clear();
        for (int i = 0; i < 20; ++i) step(1, 0, 0);
        step(2, 600, 700);
        step(3, 610, 700);
        check(got.empty(), "a touch off the button reaches it not");
        Gui::Wnd wide(&app, 0, 0, 0x400, 0x300);
        app.children[0] = &wide;
        bool swiped = false;
        wide.setMessageCallback(Gui::MsgSwipeRight, [&](const Gui::MessageParams&) { swiped = true; });
        step(3, 700, 700);
        check(swiped && app.swiped, "a drag 100 right and no higher: a swipe right, once");
        swiped = false;
        step(3, 720, 700);
        check(!swiped, "one swipe a drag");
    }
    {   // the sinking car's OnPress through the layer: each touch coming down on its window cracks it
        SinkingCar car;
        std::vector<int> fades;
        SinkingCarTestAccess::arm(car, &fades);
        TouchScreen ts;
        auto step = [&](int state, int x, int y) { frame(ts, state, x, y); Gui::PdaProcessInput(ts, car.window()); };
        for (int i = 0; i < 4; ++i) {
            SinkingCarTestAccess::ready(car);
            step(2, 200 + i * 10, 560);
            step(3, 200 + i * 10, 560);
            SinkingCarTestAccess::ready(car);
            step(3, 200 + i * 10, 560);
            check(SinkingCarTestAccess::hits(car) == i + 1, "a press cracks the window once, holding does not");
            step(0, 200 + i * 10, 560);
            step(1, 0, 0);
            step(1, 0, 0);
        }
        check(SinkingCarTestAccess::crackAt(car, 0, 240, 172), "the crack where the touch came down, from the offset");
        check(SinkingCarTestAccess::state(car) == 3 && fades.size() == 1 && fades[0] == 2,
              "the fourth crack smashes it: the 2-frame fade and the next state");
        car.stop();
        check(car.window() == nullptr, "a stopped app takes no touches");
    }
    HotWiringTestAccess::run();
    if (failures) return 1;
    std::puts("gui input: ok");
    return 0;
}
