// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The dumpster search on synthetic data: the GUI's buttons and throwable items (cButton, cThrowableItem) driven by
// touches through the window layer, and the search app (Gui::cDumpsterWeaponStashApp) on a synthetic dumpster.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "guiwnd.h"
#include "random.h"
#include <SDL.h>
#include <algorithm>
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

// ---- the search itself: Gui::cDumpsterWeaponStashApp on a synthetic dumpster, its touches through the window layer ----

struct GameTestAccess {
    static void text(Game& g, int id, const std::u16string& s) {   // a global text string
        if ((int)g.mainText_.size() <= id) g.mainText_.resize((size_t)id + 1);
        g.mainText_[(size_t)id] = s;
    }
};
struct PickupsTestAccess {
    static void place(Game& g, const Collision::PickupPlacement& d) {   // a placement of the player's sector
        int cx, cy;
        Collision::cellOfPos(d.x, d.y, cx, cy);
        g.pickups.loadPlacement(g, d, cx * 100 + cy, 0);
    }
};

static void appFrame(Game& g, TouchScreen& ts, DumpsterApp& app, int state = 1, int x = 0, int y = 0) {
    ts.pointer(1, state, x, y);
    ++ts.frontendFrame;
    ts.update();
    Gui::PdaProcessInput(ts, app.window());
    app.process(g);
}

static int propOf(Game& g, const Pickups::Pickup& p) {
    for (const Pickups::DumpsterProp& d : g.pickups.dumpsterProps())
        if (d.key == p.prop) return (int)d.prop.prop;
    return -1;
}

// a drag from (x, y0) to (x, y1) in steps of 20, then the touch up; two frames more free its touch (inputRead: the
// handle cleared the frame after the release, the touch the frame after that), so the next one takes touch 0 again
static void drag(Game& g, TouchScreen& ts, DumpsterApp& app, int x, int y0, int y1) {
    appFrame(g, ts, app, 2, x, y0);
    for (int y = y0; y != y1;) {
        y += y1 > y0 ? std::min(20, y1 - y) : std::max(-20, y1 - y);
        appFrame(g, ts, app, 3, x, y);
    }
    appFrame(g, ts, app, 0, x, y1);
    appFrame(g, ts, app);
    appFrame(g, ts, app);
}

static void search() {
    Game& g = TheGame();
    RandInit(7);
    g.pickups.reset();
    g.dumpsters.reset();
    g.hudText.clearHelp();
    g.money = 0;
    g.player.dead = false;
    g.player.pos[0] = 4 * 4096;
    g.player.pos[1] = -4096;
    g.player.pos[2] = 0;
    GameTestAccess::text(g, 0x1A7, u"move the trash");
    std::vector<std::pair<int, int>> sfx;
    Gui::PlaySfx = [&](int s, int v) { sfx.push_back({s, v}); };
    std::vector<SpriteDef> data(40, SpriteDef{0, 0, 0, 0, 0, 0, 60, 40});
    DumpsterTables t;
    const int32_t trash[3] = {17, 16, 15};
    std::copy(trash, trash + 3, t.trashSprite);
    for (int r = 0; r < 10; ++r) {
        t.pickupX[r] = 100;
        t.stuffPalette[r] = 3;
        for (int i = 0; i < 5; ++i) { t.itemX[r][i] = 20 + 40 * i; t.itemY[r][i] = 40 + 10 * i; }
    }
    for (int i = 0; i < 36; ++i) { t.pickupSprite[i] = 20; t.pickupPalette[i] = 5; }
    for (int i = 0; i < 29; ++i) { t.outlineSprite[i] = 21; t.stuffType[i] = i - 4; t.stuffOutline[i] = 22; }

    // random stuff (type 33): its layout on the right
    PickupsTestAccess::place(g, {0, 0x21, 0, 4 * 4096, 0, 0});
    Pickups::Pickup* box = g.pickups.list().size() ? g.pickups.find(g.pickups.list()[0].uid) : nullptr;
    check(box && box->type == Pickups::Dumpster && propOf(g, *box) == 0xC8, "a closed dumpster with random stuff");
    if (!box) return;
    const uint32_t uid = box->uid;
    g.dumpsters.launch(g.pickups, 0, uid, box->pos, g.player.pos, g.frame);
    DumpsterApp app;
    int completes = 0;
    app.hasTask = true;
    app.taskComplete = [&] { ++completes; };
    app.start(g, data, t, true);
    check(app.active() && app.pdaState() == 1 && app.trashCount() == 5 && app.pickupType() == 0x21 &&
          app.stuff() == (int)g.pickups.find(uid)->randomStuff && app.slide() == 0x200 && g.minigameCam.active(),
          "Init: five bags, what the random stuff holds, the screen to slide in");
    TouchScreen ts;
    int frames = 0;
    while (app.pdaState() == 1 && frames < 100) { appFrame(g, ts, app); ++frames; }
    check(frames == 26 && app.slide() == 0 && app.window(), "ProcessIntro: 0x200 down by 20 a frame, then the app runs");
    drag(g, ts, app, 300, 600, 480);
    check(app.state() == 0, "a drag up on the left half does not open the random stuff's lid");
    drag(g, ts, app, 700, 600, 480);
    check(app.state() == 2 && app.hudBottom() == 0x124 && g.dumpsters.firstHelpSeen &&
          g.hudText.help().findInQueue(u"move the trash"), "a drag up on the right half opens it: help 0x1A7, the contents");
    check(sfx.size() == 1 && sfx[0].first == 0x27E && sfx[0].second == 100, "the lid's sample");
    g.pickups.update(g);
    box = g.pickups.find(uid);
    check(box && propOf(g, *box) == 0xC9, "the dumpster is open (the pickup's state 3: the open prop)");
    for (int i = 0; i < 5; ++i) {
        const Gui::ThrowableItem* it = app.trash(i);
        check(it->x == 640 + 80 * i && it->y == (int)(490.f + 17.5f * (float)i) && it->sprite->shown && it->w == 60,
              "BuildDumpster: the bags at the table's places x 2 + 600, x 1.75 + 420");
    }
    check(app.pickupButton()->x == 800 && app.pickupButton()->y == 0x1F0 && app.pickupButton()->w == 0x60,
          "the pickup at the table's x + 0x2BC, 0x1F0, 96 square");
    // a press on the pickup under a bag: nothing
    appFrame(g, ts, app, 2, 810, 530);
    appFrame(g, ts, app, 0, 810, 530);
    appFrame(g, ts, app);
    appFrame(g, ts, app);
    check(app.state() == 2 && g.money == 0, "the pickup under a bag cannot be taken");
    // each bag: pressed, then dragged up past 8 inside it, thrown
    while (app.trashCount() > 0) {
        const int before = app.trashCount();
        Gui::ThrowableItem* it = app.trash(0);
        const int x = it->x + 30, y = it->y + 30;
        appFrame(g, ts, app, 2, x, y);
        for (int k = 1; k <= 3 && app.trashCount() == before; ++k) appFrame(g, ts, app, 3, x, y - 6 * k);
        appFrame(g, ts, app, 0, x, y - 18);
        appFrame(g, ts, app);
        appFrame(g, ts, app);
        check(app.trashCount() == before - 1 && app.trash(4) == it && it->state == 2, "a bag thrown: one less");
        if (app.trashCount() == before) break;
    }
    for (int i = 0; i < 60; ++i) appFrame(g, ts, app);
    check(!app.trash(0)->sprite->shown && !app.trash(4)->sprite->shown, "the thrown bags fly away");
    // the exit button: finished; the task gone, the HUD again; DeInit closes the dumpster it did not search
    appFrame(g, ts, app, 2, 0x3D0, 0x2D0);
    appFrame(g, ts, app, 0, 0x3D0, 0x2D0);
    check(app.isFinished() && app.finishCode() && completes == 0, "the exit button: finished, no callback");
    app.hasTask = false;
    appFrame(g, ts, app);
    check(app.unload, "the task gone: the PDA goes back to the HUD");
    app.stop(g);
    box = g.pickups.find(uid);
    check(!app.active() && !g.dumpsters.launched && !g.minigameCam.active() && box && propOf(g, *box) == 0xC8 &&
          g.money == 0, "DeInit / Shutdown: the search over, the dumpster closed, nothing given");

    // a weapon dumpster (money, flag 0x80) left by its exit button: closed again, nothing given
    g.pickups.reset();
    g.dumpsters.reset();
    PickupsTestAccess::place(g, {50, 0x80, 0, 4 * 4096, 0, 0});
    box = g.pickups.list().size() ? g.pickups.find(g.pickups.list()[0].uid) : nullptr;
    check(box && propOf(g, *box) == 0x3F, "a closed dumpster with money");
    if (!box) return;
    const uint32_t money = box->uid;
    g.dumpsters.launch(g.pickups, 0, money, box->pos, g.player.pos, g.frame);
    app.hasTask = true;
    app.start(g, data, t, false);
    while (app.pdaState() == 1) appFrame(g, ts, app);
    drag(g, ts, app, 700, 600, 480);
    check(app.state() == 0, "the weapon lid is on the left");
    drag(g, ts, app, 300, 600, 480);
    check(app.state() == 2 && app.hudBottom() == 40 && app.trash(0)->x == 15, "opened: its bags at x 2 - 25");
    g.pickups.update(g);
    check(propOf(g, *g.pickups.find(money)) == 0x50, "the open dumpster");
    appFrame(g, ts, app, 2, 0x16C, 0x168);
    appFrame(g, ts, app, 0, 0x16C, 0x168);
    check(app.isFinished() && app.finishCode() && completes == 0, "the exit button: finished, no callback");
    app.stop(g);
    check(propOf(g, *g.pickups.find(money)) == 0x3F && g.money == 0 && !g.dumpsters.launched,
          "DeInit closes the dumpster it did not search; the money is still in it");
    g.pickups.reset();
    g.dumpsters.reset();
    g.hudText.clearHelp();
    Gui::PlaySfx = nullptr;
}

int main() {
    SDL_Init(0);
    buttons();
    throwable();
    rectOn();
    search();
    if (failures) return 1;
    std::printf("dumpster: ok\n");
    return 0;
}
