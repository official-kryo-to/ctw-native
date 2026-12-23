// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Every menu from start to end with a controller alone, the keyboard alone, the mouse alone and touch alone, and the
// effect each has on the game: a setting changed, a waypoint set, a trade made, a mail opened, a page of stats chosen.
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#define private public
#include "game.h"
#include "pdacontacts.h"
#include "pdamap.h"
#include "pdasettings.h"
#undef private
#include "script/emailapp.h"
#include "script/menupad.h"
#include "script/tradeapp.h"
#include "script/tradestorageapp.h"

static int failures;
static std::string on;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL (%s): %s\n", on.c_str(), why); ++failures; }
}

enum class Use { Pad, Keys, Mouse, Touch };
static const char* const kUses[4] = {"controller", "keyboard", "mouse", "touch"};

struct Someone {   // somebody with one device
    Game& g;
    HostPad pad;
    explicit Someone(Game& game) : g(game) { pad.connected = true; }

    void frame() {   // the PDA's frame and the controller's
        g.menuPad.tick(g);
        if (!g.pdaOpen_) return;
        if (g.menuPad.pointerShown(g)) g.pda.handleTouch(g.menuPad.pointerTouch());
        g.pda.process(0, 12);
    }
    void wait(int n = 30) { while (n--) frame(); }
    void key(int k) { g.key(k); frame(); }
    // a button: the state for the frames it is down, and the key os_sdl.cpp's padKey makes of it
    void button(bool HostPad::* b, int sends = 0) {
        pad.*b = true;
        Host_TestPad(&pad);
        if (sends && !g.menuPad.swallows(g, sends)) g.key(sends);
        frame();
        pad.*b = false;
        Host_TestPad(&pad);
        frame();
    }
    void a() { button(&HostPad::a); }
    void b() { button(&HostPad::b, SDL_SCANCODE_BACKSPACE); }
    void up() { button(&HostPad::up, SDL_SCANCODE_UP); }
    void down() { button(&HostPad::down, SDL_SCANCODE_DOWN); }
    void left() { button(&HostPad::left, SDL_SCANCODE_LEFT); }
    void right() { button(&HostPad::right, SDL_SCANCODE_RIGHT); }
    void x() { button(&HostPad::x, SDL_SCANCODE_SPACE); }
    void y() { button(&HostPad::y, SDL_SCANCODE_F); }
    void lb() { button(&HostPad::lb, SDL_SCANCODE_Q); }
    void rb() { button(&HostPad::rb, SDL_SCANCODE_E); }
    void stick(float lx, float ly, int frames) {   // ly is up
        pad.lx = lx; pad.ly = ly;
        Host_TestPad(&pad);
        wait(frames);
        pad.lx = pad.ly = 0;
        Host_TestPad(&pad);
        frame();
    }
    // a mouse's click, or a finger's tap: down at a place, and up again
    void press(float px, float py) {
        g.pda.handleTouch({true, true, px, py});
        if (g.pdaOpen_) g.pda.handleTouch({false, false, px, py});
        frame();
    }
    void swipe(float x0, float y0, float x1, float y1) {
        g.pda.handleTouch({true, true, x0, y0});
        for (int i = 1; i <= 10; ++i) g.pda.handleTouch({true, false, x0 + (x1 - x0) * i / 10, y0 + (y1 - y0) * i / 10});
        g.pda.handleTouch({false, false, x1, y1});
        frame();
    }
    // the stick's pointer to a place, and A there
    void point(float px, float py) {
        for (int i = 0; i < 400; ++i) {
            const float dx = px - g.menuPad.pointer().x(), dy = py - g.menuPad.pointer().y();
            if (std::fabs(dx) < 6 && std::fabs(dy) < 6) break;
            pad.lx = std::fabs(dx) < 6 ? 0.f : (dx < 0 ? -1.f : 1.f) * (std::fabs(dx) > 60 ? 1.f : 0.35f);
            pad.ly = std::fabs(dy) < 6 ? 0.f : (dy < 0 ? 1.f : -1.f) * (std::fabs(dy) > 60 ? 1.f : 0.35f);
            Host_TestPad(&pad);
            frame();
        }
        pad.lx = pad.ly = 0;
        Host_TestPad(&pad);
        a();
    }
    void take(Use use) {
        on = kUses[(int)use];
        pad = HostPad{};
        pad.connected = use == Use::Pad;
        Host_TestPad(&pad);
        Host_TestDevice(use == Use::Pad ? InputDevice::Gamepad : use == Use::Touch ? InputDevice::Touch : InputDevice::KeyboardMouse);
        g.menuPad.tick(g);
        if (use == Use::Mouse) Menu_PointerUsed(1, 1, true);
    }
    void open(int app) { if (g.pdaOpen_) g.closePda(); g.openPda(app); wait(); }
    // out of an app and out of the PDA
    void leave(Use use) {
        for (int i = 0; i < 2 && g.pdaOpen_; ++i) {
            if (use == Use::Pad) b();
            else if (use == Use::Keys) key(SDL_SCANCODE_ESCAPE);
            else press(100, 30);
            if (i == 0) check(g.pdaOpen_ && g.pda.homeOpen(), "back from an app is the PDA's home");
        }
        check(!g.pdaOpen_ && !g.uiPaused, "and back again the game");
    }
};

static void home(Someone& p, Use use) {
    Game& g = p.g;
    g.openPda();
    p.wait(5);
    check(Menu_FocusShown() == (use == Use::Pad), "the focus shows for a controller, and for keys once one is used");
    if (use == Use::Pad) { p.right(); p.a(); }
    else if (use == Use::Keys) { p.key(SDL_SCANCODE_RIGHT); check(Menu_FocusShown(), "a key shows the focus"); p.key(SDL_SCANCODE_RETURN); }
    else {
        p.press(512 + 152, 340);   // the tile beside the middle one
    }
    p.wait();
    check(!g.pda.homeOpen() && g.pda.targetApp() == g.pda.galleryEntries()[1].appId, "the home opens the second app");
    p.leave(use);
}

static void settings(Someone& p, Use use) {
    Game& g = p.g;
    p.open(pda::kAppSettings);
    auto* s = dynamic_cast<SettingsPdaApp*>(g.pda.app());
    if (!s) { check(false, "the settings open"); return; }
    const bool vsync = g.pcSettings.vsync, aim = g.pcSettings.mouseAim;
    const auto rowY = [](int row) { return 132.f + 66.f * row + 20.f; };
    if (use == Use::Pad) { p.down(); p.down(); p.a(); p.rb(); p.down(); p.right(); }
    else if (use == Use::Keys) {
        for (int k : {SDL_SCANCODE_DOWN, SDL_SCANCODE_DOWN, SDL_SCANCODE_RETURN, SDL_SCANCODE_TAB, SDL_SCANCODE_DOWN, SDL_SCANCODE_RIGHT}) p.key(k);
    } else { p.press(900, rowY(2)); p.press(400, 90); p.press(900, rowY(1)); }
    check(g.pcSettings.vsync != vsync, "a setting is changed");
    check(s->tab() == 1 && g.pcSettings.mouseAim != aim, "and one on another page");
    if (use == Use::Touch) {   // a finger scrolls, and changes nothing
        const bool before = g.pcSettings.mouseAim;
        p.swipe(500, 600, 500, 200);
        check(g.pcSettings.mouseAim == before, "a swipe over the rows changes none");
    }
    if (use == Use::Pad) {   // a button is not bound as a key
        const int fire = g.pcSettings.keyFire;
        for (int i = 0; i < 5; ++i) p.down();
        p.a();
        check(s->capturingKey(), "a key's row waits for a key");
        p.y();
        check(g.pcSettings.keyFire == fire && s->capturingKey(), "a controller's button is no key");
        p.b();
        check(!s->capturingKey() && g.pdaOpen_ && !g.pda.homeOpen(), "back gives it up");
    }
    p.leave(use);
}

static void loadSave(Someone& p, Use use) {
    Game& g = p.g;
    p.open(pda::kAppLoadSave);
    g.quitRequested = false;
    // the last row asks again
    if (use == Use::Pad) { p.up(); p.a(); }
    else if (use == Use::Keys) { p.key(SDL_SCANCODE_UP); p.key(SDL_SCANCODE_RETURN); }
    else p.press(500, 94 + 7 * 70 + 20);
    check(!g.quitRequested, "to quit is asked first");
    if (use == Use::Pad) p.a();
    else if (use == Use::Keys) p.key(SDL_SCANCODE_RETURN);
    else p.press(500, 94 + 7 * 70 + 20);
    check(g.quitRequested, "and then done");
    g.quitRequested = false;
}

static void stats(Someone& p, Use use) {
    Game& g = p.g;
    p.open(pda::kAppStats);
    const int rows = (int)g.pdaStats.rows().size();
    if (use == Use::Pad) {
        p.x();
        check(g.menuPad.bar().open(), "X opens the bar");
        p.lb();
        p.frame();
        check(g.menuPad.bar().index() == 3, "L goes round to the last button");
        p.rb(); p.frame(); p.rb(); p.frame();
        p.a();
        check(g.pdaStats.category() == StatsCategory::Crime, "A opens the button's page");
        p.x();
        check(!g.menuPad.bar().open(), "X closes the bar");
        p.right(); p.right(); p.right();
        check(g.pdaStats.category() == StatsCategory::Money, "the D-pad turns the pages");
        p.down();
    } else if (use == Use::Keys) {
        for (int i = 0; i < 4; ++i) p.key(SDL_SCANCODE_RIGHT);
        p.key(SDL_SCANCODE_DOWN);
    } else {
        p.press(60 + 228 * 2 + 50, 640);
        if (use == Use::Touch) p.swipe(500, 500, 500, 440);
        else { Host_TestMouse(0, 0, 0, -1); g.menuPad.wheel(g); }
    }
    check(g.pdaStats.category() == StatsCategory::Money, "the money page is chosen");
    check(rows > 1 && g.pdaStats.firstVisible_ == 1, "the page scrolls");
    p.leave(use);
}

static void contacts(Someone& p, Use use) {
    Game& g = p.g;
    p.open(pda::kAppContacts);
    auto* c = dynamic_cast<pdacontacts::ContactsPdaApp*>(g.pda.app());
    if (!c || c->rows().size() < 2) { check(false, "two contacts are listed"); return; }
    using App = pdacontacts::ContactsPdaApp;
    if (use == Use::Pad) { p.down(); p.a(); }
    else if (use == Use::Keys) { p.key(SDL_SCANCODE_DOWN); p.key(SDL_SCANCODE_RETURN); }
    else p.press(App::kListX + 20, App::kListY + App::kRowHeight * 1.5f);
    check(c->selected() == c->rows()[1].contactId, "the second contact is shown");
    if (use == Use::Pad) p.b();
    else if (use == Use::Keys) p.key(SDL_SCANCODE_ESCAPE);
    else p.press(App::kListX + App::kListWidth + 100, 400);
    check(c->selected() < 0 && g.pdaOpen_ && !g.pda.homeOpen(), "and put away again");
    p.leave(use);
}

static void mails(Someone& p, Use use) {
    Game& g = p.g;
    while (g.emails.count() < 2) g.emails.send(0x3A3, 0x540, 0x541, 2, false, false, false);
    p.open(pda::kAppEmail);
    auto* a = dynamic_cast<EmailPdaApp*>(g.pda.app());
    if (!a || a->list().size() < 2) { check(false, "two mails are listed"); return; }
    const size_t before = a->list().size();
    const int second = a->list()[1];
    constexpr float u = 1024.f / 480.f;
    if (use == Use::Pad) { p.down(); p.a(); }
    else if (use == Use::Keys) { p.key(SDL_SCANCODE_DOWN); p.key(SDL_SCANCODE_RETURN); }
    else p.press(200 * u, (0x22 + 44 * 1.5f) * u);
    check(a->openMail() == second, "the second mail is opened");
    const auto erase = [&] {   // the button, and yes
        if (use == Use::Pad) { p.x(); p.rb(); p.frame(); p.a(); check(a->asking(), "the bar's second button asks"); p.a(); p.x(); }
        else if (use == Use::Keys) { p.key(SDL_SCANCODE_DELETE); p.key(SDL_SCANCODE_RETURN); }
        else { p.press(0x104 * u, 316 * u); p.press(180 * u, 195 * u); }
    };
    erase();
    check(a->list().size() == before - 1, "a mail is deleted");
    if (use == Use::Pad) { p.x(); p.a(); check(a->filter() == EmailPdaApp::kDeletedMails, "the bar's first button filters"); p.x(); }
    else if (use == Use::Keys) p.key(SDL_SCANCODE_RIGHT);
    else p.press(0xC4 * u, 316 * u);
    check(a->filter() == EmailPdaApp::kDeletedMails && a->list().size() == 1, "it is among the deleted");
    erase();
    check(a->list().empty(), "and restored");
    p.leave(use);
}

static void map(Someone& p, Use use) {
    Game& g = p.g;
    g.gps.clearPlayerDestination();
    p.open(pda::kAppMap);
    auto* m = dynamic_cast<MapPdaApp*>(g.pda.app());
    if (!m) { check(false, "the map opens"); return; }
    m->screen().viewW_ = 1024; m->screen().viewH_ = 768;   // (as its first drawing leaves it)
    RadarMap::worldToMap(m->screen().centre_, m->screen().centreMapX_, m->screen().centreMapY_);
    int32_t from[3];
    std::copy(m->screen().centre(), m->screen().centre() + 3, from);
    const float zoom = m->screen().zoom();
    if (use == Use::Pad) p.stick(1, 0, 20);
    else if (use == Use::Keys) p.key(SDL_SCANCODE_RIGHT);
    else p.swipe(600, 400, 500, 400);
    check(m->screen().centre()[0] > from[0] && std::abs(m->screen().centre()[1] - from[1]) < 0x1000, "the view moves to the east");
    p.wait();
    if (use == Use::Pad) { p.pad.rt = 1; Host_TestPad(&p.pad); p.wait(5); p.pad.rt = 0; Host_TestPad(&p.pad); }
    else if (use == Use::Keys) p.key(SDL_SCANCODE_EQUALS);
    else if (use == Use::Mouse) { Host_TestMouse(0, 0, 0, 1); g.menuPad.wheel(g); }
    else p.press(950, 120);
    check(m->screen().zoom() > zoom, "closer");
    int32_t to[3];
    std::copy(m->screen().centre(), m->screen().centre() + 3, to);
    if (use == Use::Pad) p.a();
    else if (use == Use::Keys) p.key(SDL_SCANCODE_RETURN);
    else {
        RadarMap::worldToMap(m->screen().centre_, m->screen().centreMapX_, m->screen().centreMapY_);
        p.press(512, 384);
    }
    check(g.gps.active() && std::abs(g.gps.destination()[0] - to[0]) < 0x4000, "a waypoint is set in the middle of the view");
    p.wait(20);
    if (use == Use::Pad) {   // X: to the player and back
        p.x(); p.wait(20);
        check(std::abs(m->screen().centre()[0] - from[0]) < 0x4000, "X goes to the player");
        p.x(); p.wait(20);
        check(std::abs(m->screen().centre()[0] - to[0]) < 0x4000, "and X to the destination");
        p.y();
    } else if (use == Use::Keys) p.key(SDL_SCANCODE_C);
    else p.press(950, 264);
    check(!g.gps.active(), "the waypoint is cleared");
    p.leave(use);
}

static uint32_t held(Game& g, uint32_t id) { uint32_t n; g.trade.playerInventory(id, &n, nullptr); return n; }

static void trade(Someone& p, Use use, bool focus) {   // one acid sold; the controller by its pointer, or by its D-pad
    Game& g = p.g;
    g.trade.player().empty();
    g.trade.setPlayerCapacity(50);
    g.trade.setStdPrice(TradeManager::kAcid, 200);
    g.trade.addPlayerInventory(TradeManager::kAcid, 2, 100);
    g.trade.startTrading(g, [] {}, 0x3F9, 1);
    p.wait();
    auto* a = dynamic_cast<TradePdaApp*>(g.pda.app());
    if (!a) { check(false, "the trade app opens"); return; }
    constexpr float cellX = 0x5A + 180 + 20, cellY = 0xC0 + 152 + 20, boxX = -12, boxY = 0x34;
    const int money = g.money;
    if (use == Use::Pad && focus) {
        p.down();
        check(!g.menuPad.pointerShown(g), "the D-pad puts the pointer away");
        p.right(); p.a(); p.wait(15);
        p.down(); p.a();
    } else if (use == Use::Pad) {
        check(g.menuPad.pointerShown(g), "the stick has a pointer here");
        p.point(cellX, cellY); p.wait(15);
        p.point(boxX + 278 + 30, boxY + 193 + 30);
        p.point(boxX + 103 + 40, boxY + 445 + 20);
    } else if (use == Use::Keys) {
        p.key(SDL_SCANCODE_DOWN); p.key(SDL_SCANCODE_RIGHT); p.key(SDL_SCANCODE_RETURN); p.wait(15);
        p.key(SDL_SCANCODE_DOWN); p.key(SDL_SCANCODE_RETURN);
    } else {
        p.press(cellX, cellY); p.wait(15);
        p.press(boxX + 278 + 30, boxY + 193 + 30);
        p.press(boxX + 103 + 40, boxY + 445 + 20);
    }
    p.wait(3);
    check(held(g, TradeManager::kAcid) == 1 && g.money > money, "one of the two is sold");
    if (use == Use::Pad) p.b();
    else if (use == Use::Keys) p.key(SDL_SCANCODE_ESCAPE);
    else {
        g.pda.handleTouch({true, true, 0x384, 0x2A2});
        check(a->leaving(), "the exit button");
        g.closePda();   // (Game::render, on leaving)
    }
    check(!g.pdaOpen_ && !g.trade.isTrading(), "the trade is over");
}

static void stash(Someone& p, Use use) {   // everything into the stash
    Game& g = p.g;
    g.trade.player().empty();
    g.trade.stash().empty();
    g.trade.addPlayerInventory(TradeManager::kAcid, 3, 100);
    p.open(pda::kAppTradeStorage);
    auto* a = dynamic_cast<TradeStoragePdaApp*>(g.pda.app());
    if (!a) { check(false, "the stash opens"); return; }
    if (use == Use::Pad) p.point(0x1BF + 30, 618 + 30);
    else if (use == Use::Keys) a->key(SDL_SCANCODE_T);
    else p.press(0x1BF + 30, 618 + 30);
    p.wait(10);
    check(held(g, TradeManager::kAcid) == 0 && g.trade.stash().currStorage() == 3, "the arrow empties the bag into the stash");
    g.closePda();
}

static void radio(Someone& p, Use use) {
    Game& g = p.g;
    if (use != Use::Pad && use != Use::Keys) return;   // (its buttons for the pointer: the radio's own test)
    g.cars.resize(1);
    g.playerCar = 0;
    g.radio.stations_.assign(3, {});
    for (auto& s : g.radio.stations_) { s.available = true; s.stream = 11; }
    g.radio.selected_ = 0;
    g.radio.volume_ = 5;
    g.radio.app_ = true;
    if (use == Use::Pad) { p.stick(1, 0, 3); p.stick(0, 1, 3); }
    else { p.key(SDL_SCANCODE_RIGHT); p.key(SDL_SCANCODE_UP); }
    check(g.radio.station() == 1 && g.radio.volumeLevel() == 6, "the next station, and louder");
    if (use == Use::Pad) p.b();
    else p.key(SDL_SCANCODE_ESCAPE);
    check(!g.radio.appOpen(), "and out of the app");
    if (use == Use::Pad) {   // driving: the D-pad let go to a side
        g.uiPaused = false;
        p.right();
        check(g.radio.station() == 2, "the D-pad changes the station at the wheel");
    }
    g.playerCar = -1;
    g.cars.clear();
    g.radio.stations_.clear();
    g.uiPaused = false;
}

static void pause(Someone& p, Use use) {
    Game& g = p.g;
    if (use != Use::Pad && use != Use::Keys) return;   // (drawn and clicked in pause_render_test)
    g.pauseOpen = g.uiPaused = true;
    if (use == Use::Pad) p.a();
    else p.key(SDL_SCANCODE_KP_ENTER);
    check(!g.pauseOpen, "confirm goes on with the game");
}

static void cutscene(Someone& p, Use use) {
    Game& g = p.g;
    g.cutscene = true;
    if (use == Use::Pad) p.button(&HostPad::start, SDL_SCANCODE_ESCAPE);
    else if (use == Use::Keys) p.key(SDL_SCANCODE_ESCAPE);
    if (use == Use::Pad || use == Use::Keys) check(g.seqSkipEarly_ && !g.pdaOpen_, "a cutscene is skipped");
    g.cutscene = g.seqSkipEarly_ = false;
}

static void help(Someone& p, Use use) {
    Game& g = p.g;
    p.open(pda::kAppContacts);
    g.pda.clearHelpTips();
    g.pda.addHelpTip(3, 216, 136, 0x61e, 2);
    g.pda.addHelpTip(3, 216, 136, 0x61f, 2);
    if (use == Use::Pad) { p.button(&HostPad::rsClick, SDL_SCANCODE_Z); p.right(); }
    else if (use == Use::Keys) { p.key(SDL_SCANCODE_F1); p.key(SDL_SCANCODE_RIGHT); }
    else p.press(940, 30);
    check(g.pda.helpShown() && (use == Use::Mouse || use == Use::Touch || g.pda.helpCurrentTip() == 1), "the help opens and turns");
    if (use == Use::Pad) p.b();
    else if (use == Use::Keys) p.key(SDL_SCANCODE_ESCAPE);
    else p.press(500, 600);
    check(!g.pda.helpShown() && g.pdaOpen_ && !g.pda.homeOpen(), "back closes the help alone");
    g.pda.selectHelpTip(0);
    p.leave(use);
}

static void pointer() {   // the pointer cOSWGamepad moves with the left stick
    on = "pointer";
    check(StickPointer::step(0.f) == 0 && StickPointer::step(1.f) == 29 && StickPointer::step(-1.f) == -29, "a full push: 29 a frame");
    check(StickPointer::step(0.2f) == 2 && StickPointer::step(0.5f) == 11 && StickPointer::step(-0.5f) == -11, "less for less");
    for (int app : {0x12, 0x1D, 0x22, 0x29, 0x33}) check(!StickPointer::appHasIt(app, false), "not in the lists");
    for (int app : {0x23, 0x2B, 0x34, 0x36, 0x37, 0x48}) check(StickPointer::appHasIt(app, false), "in the apps of the finger");
    check(!StickPointer::appHasIt(0x42, true), "nor where the app reads the pad");
    StickPointer s;
    s.process(0x37, false, 0, 1.f, -1.f);
    check(s.x() == 0x200 + 29 && s.y() == 0x180 - 29 && !s.touching(), "it starts in the middle");
    s.process(0x37, false, kPadA, 1.f, 0.f);
    check(s.touching() && s.x() == 0x200 + 58, "A touches, and drags");
    for (int i = 0; i < 60; ++i) s.process(0x37, false, 0, 1.f, 1.f);
    check(s.x() == 1024 && s.y() == 768 && !s.touching(), "the screen's edge holds it");
    s.process(0x48, false, 0, -1.f, 0.f);
    check(s.x() == 0x200 - 14, "another app: the middle again, and half as fast in the tattooing app");
    s.process(0x3A, false, kPadA, 1.f, 1.f);
    check(s.touching() && s.x() == 0x200 && s.y() == 0x180, "the 2D sequence's stays in the middle");
    s.process(0x22, false, kPadA, 1.f, 1.f);
    check(!s.touching(), "an app without it lets go");
}

static void repeat(Someone& p) {   // a direction held: eight frames between two rows
    Game& g = p.g;
    p.take(Use::Pad);
    p.open(pda::kAppSettings);
    auto* s = dynamic_cast<SettingsPdaApp*>(g.pda.app());
    p.stick(0, -1, 17);
    check(s && s->selected_ == 3, "the stick held goes on after eight frames");
    p.leave(Use::Pad);
}

int main() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() /
        ("ctw_menus_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    OS_SetDocumentsRoot(dir.string().c_str());
    SDL_Init(0);
    auto owner = std::make_unique<Game>();
    Game& g = *owner;
    g.pda.bodyTexture_ = 1;   // (never drawn here)
    RadarMap& m = g.gameplayHud.map_;
    m.columns_ = m.rows_ = 16;
    m.originX_ = m.originY_ = -2048;
    m.tiles_.assign(256, 0);
    for (int contact : {0, 1, 2}) g.saveGame.addContact(contact);
    const auto road = [&g](int16_t x, std::vector<uint16_t> links) {   // a straight road to the east of the player
        RoadNetwork::Node n{};
        n.first = (uint16_t)g.roads.links_.size();
        n.flags = (uint16_t)(links.size() << 2);
        n.x = x;
        g.roads.nodes_.push_back(n);
        g.roads.links_.insert(g.roads.links_.end(), links.begin(), links.end());
    };
    road(0, {1}); road(800, {0, 2}); road(1600, {1, 3}); road(2400, {2});
    pointer();
    Someone p(g);
    for (Use use : {Use::Pad, Use::Keys, Use::Mouse, Use::Touch}) {
        p.take(use);
        home(p, use);
        settings(p, use);
        loadSave(p, use);
        stats(p, use);
        contacts(p, use);
        mails(p, use);
        map(p, use);
        trade(p, use, false);
        if (use == Use::Pad) trade(p, use, true);
        stash(p, use);
        radio(p, use);
        pause(p, use);
        cutscene(p, use);
        help(p, use);
    }
    repeat(p);
    Host_TestPad(nullptr);
    g.pda.bodyTexture_ = 0;
    owner.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    if (!failures) std::puts("every menu works with each device alone");
    return failures != 0;
}
