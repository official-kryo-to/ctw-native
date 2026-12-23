// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The dumpster search on synthetic data: the GUI's buttons and throwable items (cButton, cThrowableItem) driven by
// touches through the window layer, and the search app (Gui::cDumpsterWeaponStashApp) on a synthetic dumpster.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "guiwnd.h"
#include "random.h"
#include "os/os.h"
#include <SDL.h>
#include "lookups.h"
#include "weapons.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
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

// ---- taking what the dumpster holds (Pickup_OnClick, Pickup_Click, GivePickupToPlayer, SwapWeapon, RejectWeapon) ----

static DumpsterTables syntheticTables() {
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
    return t;
}

// a dumpster placed in front of the player, launched, its app started, the lid opened and every bag thrown away
static uint32_t searchOpen(Game& g, TouchScreen& ts, DumpsterApp& app, const DumpsterTables& t,
                           const Collision::PickupPlacement& d, uint32_t randomStuff = 0) {
    static const std::vector<SpriteDef> data(40, SpriteDef{0, 0, 0, 0, 0, 0, 60, 40});
    g.pickups.reset();
    g.dumpsters.reset();
    g.hudText.clearHelp();
    PickupsTestAccess::place(g, d);
    Pickups::Pickup* box = g.pickups.find(g.pickups.list()[0].uid);
    box->randomStuff = randomStuff;
    const uint32_t uid = box->uid;
    g.dumpsters.launch(g.pickups, 0, uid, box->pos, g.player.pos, g.frame);
    app.hasTask = true;
    app.start(g, data, t, (d.flags & 0x7F) == 0x21);
    while (app.pdaState() == 1) appFrame(g, ts, app);
    drag(g, ts, app, app.randomStuff() ? 700 : 300, 600, 480);
    g.pickups.update(g);   // (the dumpster's state 3: opened)
    for (int n = 0; n < 5 && app.trashCount() > 0; ++n) {
        Gui::ThrowableItem* it = app.trash(0);
        const int x = it->x + 30, y = it->y + 30, before = app.trashCount();
        appFrame(g, ts, app, 2, x, y);
        for (int k = 1; k <= 3 && app.trashCount() == before; ++k) appFrame(g, ts, app, 3, x, y - 6 * k);
        appFrame(g, ts, app, 0, x, y - 18);
        appFrame(g, ts, app);
        appFrame(g, ts, app);
    }
    for (int i = 0; i < 60; ++i) appFrame(g, ts, app);
    return uid;
}

// a tap on the pickup's button (through the window layer: its press calls Pickup_OnClick)
static void tapPickup(Game& g, TouchScreen& ts, DumpsterApp& app) {
    const int x = app.pickupButton()->x + 48, y = app.pickupButton()->y + 48;
    appFrame(g, ts, app, 2, x, y);
    appFrame(g, ts, app, 0, x, y);
    appFrame(g, ts, app);
    appFrame(g, ts, app);
}

static void take() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "ctw-dumpster-test";
    fs::create_directories(dir);
    WeaponTables w{};
    for (int32_t& life : w.traceLife) life = 3;
    for (int i = 0; i < 28; ++i) {
        w.info[i].maxAmmo = i <= 4 ? -1 : 500;
        w.info[i].slot = i == 0 ? 0 : i <= 4 ? 1 : i <= 7 ? 2 : 3;
        w.info[i].clip = i <= 4 ? 0 : 3;
        w.info[i].pickupAmmo = 4;
        w.info[i].textId = 0x300 + i;
    }
    {
        std::ofstream f(dir / "weapon_tables.bin", std::ios::binary);
        f.write("CTWWPN01", 8);
        f.write((const char*)w.info, sizeof w.info);
        f.write((const char*)w.defaultAmmo, sizeof w.defaultAmmo);
        f.write((const char*)w.traceLife, sizeof w.traceLife);   // (each 1 .. 127)
    }
    check(Weapons_Init(dir.string()), "a synthetic weapon table");
    Game& g = TheGame();
    RandInit(11);
    g.money = 0;
    g.player.dead = false;
    g.player.pos[0] = 4 * 4096;
    g.player.pos[1] = -4096;
    g.player.pos[2] = 0;
    GameTestAccess::text(g, 0x1AB, u"You found \xFEFF!");
    GameTestAccess::text(g, 0x1AF, u"$10");
    GameTestAccess::text(g, 0x1B1, u"a first aid kit");
    GameTestAccess::text(g, 0x126, u"Swap \xFEFF for \xFEFF?");
    GameTestAccess::text(g, 0x305, u"Pistol");
    GameTestAccess::text(g, 0x306, u"SMG");
    std::vector<std::pair<int, int>> sfx;
    Gui::PlaySfx = [&](int s, int v) { sfx.push_back({s, v}); };
    const DumpsterTables t = syntheticTables();
    TouchScreen ts;
    DumpsterApp app;
    int completes = 0;
    app.taskComplete = [&] { ++completes; };

    // random stuff 3: $10, what it was shown, the dumpster searched; the pickup glides away, then finished
    uint32_t uid = searchOpen(g, ts, app, t, {0, 0x21, 0, 4 * 4096, 0, 0}, 3);
    check(app.state() == 2 && app.trashCount() == 0 && app.pickupButton()->x == 800, "the bags thrown, the pickup bare");
    sfx.clear();
    tapPickup(g, ts, app);
    check(g.money == 10 && app.found() && app.found()->text == u"You found $10!" && app.state() == 3 &&
          app.brightPalette() && !app.outline()->shown, "GivePickupToPlayer: $10, the text 0x1AB with 0x1AF, state 3");
    check(sfx.size() >= 2 && sfx[0] == std::make_pair(0x354, 0x7F) && sfx[1] == std::make_pair(0x140, 0x14),
          "the money's sample, then the found one");
    g.pickups.update(g);
    const Pickups::Pickup* box = g.pickups.find(uid);
    check(box && box->state == 1 && box->timer == 0x4650, "CollectPickUp: the random stuff collected, to come back");
    int frames = 0;
    while (!app.isFinished() && frames < 200) { appFrame(g, ts, app); ++frames; }
    check(app.pickupButton()->x == 0x2B2 && app.pickupButton()->y == 0x1C2 && completes == 1 && app.finishCode(),
          "the pickup glides to (0x2B2, 0x1C2), then finished: the task's callback");
    app.stop(g);
    check(!g.dumpsters.launched && g.money == 10, "the search over");

    // random stuff 5: health to at most 0x5F, then 0x20 more
    g.player.health = 0x70;
    searchOpen(g, ts, app, t, {0, 0x21, 0, 4 * 4096, 0, 0}, 5);
    sfx.clear();
    tapPickup(g, ts, app);
    check(g.player.health == 0x7F && app.found() && app.found()->text == u"You found a first aid kit!" && !sfx.empty() &&
          sfx[0] == std::make_pair(0x22A, 0x7F) && app.state() == 3, "health: min(0x70, 0x5F) + 0x20, sample 0x22A");
    app.stop(g);

    // random stuff 9, the drugs: one or two of a commodity in the player's bag for nothing, as there is room
    for (int id : {TradeManager::kEcstasy, TradeManager::kAcid, TradeManager::kWeed, TradeManager::kDowners})
        GameTestAccess::text(g, id, u"drugs");
    GameTestAccess::text(g, 0x198, u"\xFEFE x \xFEFF");
    g.trade.setPlayerCapacity(1);
    searchOpen(g, ts, app, t, {0, 0x21, 0, 4 * 4096, 0, 0}, 9);
    sfx.clear();
    tapPickup(g, ts, app);
    check(app.found() && app.found()->text == u"1 x drugs" && !sfx.empty() && sfx[0] == std::make_pair(0x354, 0x7F) &&
          app.state() == 3 && g.money == 10 && g.trade.player().currStorage() == 1, "drugs: in the bag, no more than fit");
    app.stop(g);
    g.trade.player().empty();

    // a pistol (pickup type 7, weapon 5) with no ammo of its own: twice its pickup ammo, the weapon unloaded
    g.playerWeapons = WeaponManager{};
    uid = searchOpen(g, ts, app, t, {0, 0x80 | 7, 0, 4 * 4096, 0, 0});
    check(app.pickupButton()->x == 100 && app.pickupButton()->y == 0x92, "the weapon layout's pickup");
    sfx.clear();
    tapPickup(g, ts, app);
    const Weapon* pistol = g.playerWeapons.inSlot(2);
    check(pistol && pistol->type == 5 && pistol->ammo == 8 && pistol->clip == 0 && pistol->state == 3 &&
          app.state() == 3 && !sfx.empty() && sfx[0] == std::make_pair(0x140, 0x14),
          "the pistol given with 2 x 4 rounds, unloaded; state 3");
    app.stop(g);
    check(propOf(g, *g.pickups.find(uid)) == 0x50, "a searched dumpster stays open");

    // a bat (type 4, weapon 2) carried already: a melee weapon is rejected, the search over and the dumpster closed
    completes = 0;
    g.playerWeapons = WeaponManager{};
    g.playerWeapons.give(2, 1, true);
    uid = searchOpen(g, ts, app, t, {0, 0x80 | 4, 0, 4 * 4096, 0, 0});
    tapPickup(g, ts, app);
    check(app.isFinished() && completes == 1 && propOf(g, *g.pickups.find(uid)) == 0x3F, "RejectWeapon: finished, closed");
    app.stop(g);

    // an SMG (type 9, weapon 6) with a pistol in its slot: the swap's help box; touched, the SMG takes its place
    g.playerWeapons = WeaponManager{};
    g.playerWeapons.give(5, 20, true);
    searchOpen(g, ts, app, t, {30, 0x80 | 9, 0, 4 * 4096, 0, 0});
    tapPickup(g, ts, app);
    check(app.state() == 6 && g.hudText.help().findInQueue(u"Swap SMG for Pistol?") &&
          g.playerWeapons.inSlot(2)->type == 5, "SwapWeapon: help 0x126 with both names, state 6");
    appFrame(g, ts, app);   // (state 6: a touch on the help box required)
    for (int y = 0; y < 768 && !g.hudText.isTextBoxBeingTouched(); y += 8)
        for (int x = 0; x < 1024 && !g.hudText.isTextBoxBeingTouched(); x += 8) {
            const int touch[2] = {x, y};
            g.hudText.update(false, touch);
        }
    appFrame(g, ts, app);
    const Weapon* smg = g.playerWeapons.inSlot(2);
    check(smg && smg->type == 6 && smg->ammo == 30 + 20 && app.state() == 3,
          "the help box touched: the SMG replaces it (GiveWeapon with replace keeps the pistol's 20 rounds)");
    app.stop(g);
    g.playerWeapons = WeaponManager{};
    g.pickups.reset();
    g.dumpsters.reset();
    g.hudText.clearHelp();
    Gui::PlaySfx = nullptr;
}

// ---- the wiring: the help box's touch starts the search on the PDA; searched, what was in it is the player's ----

// a frame of Game::tick's PDA part: the pointer in the running app's space, the touch screen, the app's input, the app
static void gameFrame(Game& g, int state = 1, int x = 0, int y = 0) {
    g.touchScreen.pointer(1, state, x, y);
    ++g.touchScreen.frontendFrame;
    g.touchScreen.update();
    Gui::PdaProcessInput(g.touchScreen, g.pdaWindow());
    g.processDumpsterApp();
}

static void gameTap(Game& g, int x, int y) {
    gameFrame(g, 2, x, y);
    gameFrame(g, 0, x, y);
    gameFrame(g);
    gameFrame(g);
}

static void wired() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "ctw-dumpster-wired";
    fs::create_directories(dir);
    const DumpsterTables t = syntheticTables();
    {
        std::ofstream f(dir / "dumpster_tables.bin", std::ios::binary);
        f.write("CTWDUMP1", 8);
        f.write((const char*)t.stuffPalette, sizeof t.stuffPalette);
        f.write((const char*)t.trashSprite, sizeof t.trashSprite);
        f.write((const char*)t.pickupX, sizeof t.pickupX);
        f.write((const char*)t.itemX, sizeof t.itemX);
        f.write((const char*)t.itemY, sizeof t.itemY);
        f.write((const char*)t.pickupSprite, sizeof t.pickupSprite);
        f.write((const char*)t.pickupPalette, sizeof t.pickupPalette);
        f.write((const char*)t.outlineSprite, sizeof t.outlineSprite);
        f.write((const char*)t.stuffType, sizeof t.stuffType);
        f.write((const char*)t.stuffOutline, sizeof t.stuffOutline);
    }
    check(LoadDumpsterTables(dir.string()), "synthetic dumpster tables");
    Game& g = TheGame();
    g.initDumpsters();
    g.dumpsterSprites.assign(40, SpriteDef{0, 0, 0, 0, 0, 0, 60, 40});
    RandInit(5);
    g.pickups.reset();
    g.dumpsters.reset();
    g.hudText.clearHelp();
    g.money = 0;
    g.cutscene = false;
    g.player.dead = false;
    g.player.pos[0] = 4 * 4096;
    g.player.pos[1] = -4096;
    g.player.pos[2] = 0;
    GameTestAccess::text(g, 0x36E, u"search the dumpster");
    g.saveGame.setMissionPassed(ActStructure::kMission3B2, SaveGame::kPassed);
    g.actStructure.update(g);
    PickupsTestAccess::place(g, {50, 0x80, 0, 4 * 4096, 0, 0});   // $50 in a dumpster, the player one unit south
    const uint32_t uid = g.pickups.list()[0].uid;
    g.hudText.update(false, nullptr);   // (a frame with no press: the help box not being touched)
    g.pickups.update(g);
    check(!g.dumpsterApp.active() && g.pdaOrtho() == -1, "no search before the help box is touched");
    for (int y = 0; y < 768 && !g.dumpsterApp.active(); y += 8)
        for (int x = 0; x < 1024 && !g.dumpsterApp.active(); x += 8) {
            const int touch[2] = {x, y};
            g.hudText.update(false, touch);
            g.pickups.update(g);
        }
    check(g.dumpsters.launched && g.dumpsterApp.active() && g.dumpsterApp.pdaState() == 1 && g.pdaOrtho() == 4 &&
          !g.pdaWindow() && g.minigameCam.active() && !g.dumpsterApp.randomStuff(),
          "the help box touched: the search starts on the PDA (ortho 4, its intro), the minigame camera");
    for (int i = 0; i < 100 && g.dumpsterApp.pdaState() == 1; ++i) gameFrame(g);
    check(g.pdaWindow() == g.dumpsterApp.window() && g.pdaWindow(), "the intro over: its window takes the touches");
    gameFrame(g, 2, 300, 600);   // the lid (on the left for a weapon dumpster) dragged up
    for (int y = 580; y >= 480; y -= 20) gameFrame(g, 3, 300, y);
    gameFrame(g, 0, 300, 480);
    gameFrame(g);
    gameFrame(g);
    g.pickups.update(g);
    check(g.dumpsterApp.state() == 2 && propOf(g, *g.pickups.find(uid)) == 0x50, "the lid dragged open");
    DumpsterApp& app = g.dumpsterApp;
    // a point of the pickup's button under a bag
    int px = -1, py = -1;
    const Gui::Button* pb = app.pickupButton();
    for (int y = pb->y + 2; y < pb->y + pb->h && px < 0; y += 4)
        for (int x = pb->x + 2; x < pb->x + pb->w && px < 0; x += 4)
            for (int i = 0; i < app.trashCount(); ++i) {
                const Gui::ThrowableItem* it = app.trash(i);
                if (it->x <= x && it->x + it->w > x && it->y <= y && it->y + it->h > y) { px = x; py = y; }
            }
    check(px >= 0, "a bag covers part of the money");
    gameTap(g, px, py);
    check(app.state() == 2 && g.money == 0, "under a bag the money cannot be taken");
    for (int n = 0; n < 5 && app.trashCount() > 0; ++n) {   // the trash thrown aside
        Gui::ThrowableItem* it = app.trash(0);
        const int x = it->x + 30, y = it->y + 30;
        gameFrame(g, 2, x, y);
        for (int k = 1; k <= 3; ++k) gameFrame(g, 3, x, y - 6 * k);
        gameFrame(g, 0, x, y - 18);
        gameFrame(g);
        gameFrame(g);
    }
    check(app.trashCount() == 0 && app.active(), "every bag thrown aside: the money bare");
    gameTap(g, px, py);
    g.pickups.update(g);
    check(g.money == 50 && app.state() == 3, "taken: CollectPickUp gives the player the $50");
    for (int i = 0; i < 200 && app.active(); ++i) gameFrame(g);
    const Pickups::Pickup* box = g.pickups.find(uid);
    check(!app.active() && !g.dumpsters.launched && !g.minigameCam.active() && g.pdaOrtho() == -1 && !g.pdaWindow() &&
          (!box || box->state != 0) && g.money == 50,
          "finished: the task ends, the app goes (DeInit, Shutdown), the search over and the camera the player's");
    g.pickups.reset();
    g.dumpsters.reset();
    g.hudText.clearHelp();
    g.dumpsters.setDumpsterStart = nullptr;
    Gui::PlaySfx = nullptr;
    Gui::PlayHudSfx = nullptr;
}

int main() {
    SDL_Init(0);
    Host_TestDevice(InputDevice::Touch);   // (the original's own help texts)
    buttons();
    throwable();
    rectOn();
    search();
    take();
    wired();
    if (failures) return 1;
    std::printf("dumpster: ok\n");
    return 0;
}
