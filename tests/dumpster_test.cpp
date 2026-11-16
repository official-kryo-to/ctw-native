// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The dumpster search on synthetic data: the GUI's buttons and throwable items (cButton, cThrowableItem) driven by
// touches through the window layer.
#include "guiwnd.h"
#include <cstdio>
#include <vector>

static int failures;
static void check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}

// cGame::Process's order: the OS's pointer event, the counter, Update; then the PDA's input and the app's Process
static void frame(TouchScreen& ts, Gui::ContainerWnd& app, int state = 1, int x = 0, int y = 0) {
    ts.pointer(1, state, x, y);
    ++ts.frontendFrame;
    ts.update();
    Gui::PdaProcessInput(ts, &app);
    app.process();
}

static void buttons() {
    std::vector<std::pair<int, int>> hud;
    Gui::PlayHudSfx = [&](int s, int v) { hud.push_back({s, v}); };
    TouchScreen ts;
    Gui::ContainerWnd app(nullptr, 0, 0, 0x400, 0x300, 8);
    Gui::Button b(&app, 0, 0, 0, 0, 0x145, 0x146);
    b.setPosition(100, 200);
    b.w = 50; b.h = 40;
    Gui::Sprite s;
    s.w = 50; s.h = 40;
    b.setSprite(&s, true);
    check(s.pos[0] == 100 && s.pos[1] == 200 && s.b1F == 6 && b.w == 50 && b.h == 40, "SetSprite: at the window, sized");
    int clicks = 0;
    b.useCooldown = true;
    b.setMessageCallback(Gui::MsgClick, [&](const Gui::MessageParams&) { ++clicks; });
    app.addChildControl(&b);
    check(app.childCount == 1 && app.children[0] == &b, "AddChildControl takes the first slot");
    frame(ts, app, 2, 120, 220);
    check(b.pressed && hud.size() == 1 && hud[0].first == 0x146 && hud[0].second == 0x7F, "a press: pressed, its sample");
    frame(ts, app, 3, 120, 220);
    check(b.pressed && b.holdFrames == 2, "held on it: the hold counts");
    frame(ts, app, 0, 120, 220);
    check(clicks == 1 && b.cooldown == 0x13 && b.clickFrame == ts.frontendFrame && hud.back().first == 0x145,
          "a tap: the click callback, the cooldown, the click frame and sample");
    frame(ts, app);
    check(!b.pressed && b.holdFrames == 0, "no touch on it: not pressed");
    check(app.removeChildControl(&b) && app.childCount == 0 && !app.children[0], "RemoveChildControl frees its slot");
    Gui::PlayHudSfx = nullptr;
}

static void throwable() {
    std::vector<std::pair<int, int>> sfx;
    Gui::PlaySfx = [&](int s, int v) { sfx.push_back({s, v}); };
    TouchScreen ts;
    Gui::ContainerWnd app(nullptr, 0, 0, 0x400, 0x300, 8);
    Gui::ThrowableItem item(&app, 400, 500, 0, 0x1D8, 0x26D);
    check(item.lift == 0x3000 && item.threshold == 8 && item.state == 0 && item.x == 400, "the item's constructor");
    Gui::Sprite s;
    s.w = 100; s.h = 60;
    item.setSprite(&s, true);
    std::vector<Gui::ThrowableItem*> list{&item};
    item.list = &list;
    int thrown = 0;
    item.setMessageCallback(Gui::MsgThrown, [&](const Gui::MessageParams& m) { thrown += m.wnd == &item; });
    app.addChildControl(&item);
    frame(ts, app, 2, 420, 520);
    check(item.held && item.state == 1 && sfx.size() == 1 && sfx[0].first == 0x1D8 && sfx[0].second == 100,
          "pressed: it wobbles, the move sample");
    check(s.off[0] == 50 - 1 && s.off[1] == -30, "the first wobble: half its width less one");
    item.selected = true;   // (the app's Process picks the nearest held item)
    frame(ts, app, 3, 410, 510);   // 10 left, 10 up: magnitude 14 > 8
    check(item.state == 2 && thrown == 1 && sfx.back().first == 0x26D,
          "dragged past its threshold: it flies left and up, the throw message and sample");
    // its flight: (0x4000 x 5) >> 11 = 40 up less 11, (0x1000 x 5) >> 11 = 10 left; then x 0xF9A, y x 0xE66
    check(s.pos[0] == 400 - 10 && s.pos[1] == 500 - 40 + 11, "the first frame's step");
    check(item.vel[0] == 0xF9A && item.vel[1] == 0x3998, "from 1.0 left and 4.0 up the speed slows");
    for (int i = 0; i < 200 && item.state == 2; ++i) frame(ts, app, 3, 410, 510);
    check(item.state == 0 && !s.shown && s.list == 2, "it falls behind and away, hidden");
    Gui::PlaySfx = nullptr;
}

static void rectOn() {
    TouchScreen ts;
    ts.touches[1].down = true;
    ts.touches[1].start[0] = 5; ts.touches[1].start[1] = 5;
    ts.touches[1].pos[0] = 50; ts.touches[1].pos[1] = 60;
    check(ts.isRectOn(40, 50, 20, 20, 3, 7) == &ts.touches[1] && ts.touches[1].owner == 3 && ts.touches[1].f2C == 7,
          "tsIsRectOn: the position in the rectangle, owned");
    check(!ts.isRectOn(40, 50, 20, 20, 4, 0), "another owner's touch is not on it");
    check(!ts.isRectOn(51, 50, 20, 20, 3, 0), "left of the rectangle: off");
}

int main() {
    buttons();
    throwable();
    rectOn();
    if (failures) return 1;
    std::printf("dumpster: ok\n");
    return 0;
}
