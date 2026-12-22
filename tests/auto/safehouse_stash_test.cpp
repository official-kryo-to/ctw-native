// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// On a mission a safehouse opens the player's stash (Gui::cTradeStorageApp) instead of the save page, goods move both
// ways there, and the mission hears him walk out (cSafehouseManager::SetLeaveSafehouseCallback).
#define SDL_MAIN_HANDLED
#define private public
#define protected public
#include "game.h"
#include "script/tradestorageapp.h"
#undef private
#undef protected
#include <SDL.h>
#include <cstdio>
#include <memory>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct Errand : Mission {
    void start(Game&) override {}
    int id() const override { return 0x3B3; }
};

static uint32_t held(Game& g, uint32_t id) { uint32_t n; g.trade.playerInventory(id, &n, nullptr); return n; }
static uint32_t stashed(Game& g, uint32_t id) { uint32_t n; g.trade.stashInventory(id, &n, nullptr); return n; }
static TradeStoragePdaApp* app(Game& g) {
    for (int i = 0; i < 30; ++i) g.pda.process(0, 12);
    return dynamic_cast<TradeStoragePdaApp*>(g.pda.app());
}
static void frames(TradeStoragePdaApp& a, int n) { while (n--) a.onProcess(); }
static constexpr int kCokeCell = 1, kAcidCell = 3;

int main() {
    SDL_Init(0);
    auto owner = std::make_unique<Game>();
    Game& g = *owner;
    Safehouses& house = g.safehouses;
    house.count_ = 1;
    house.loaded_ = true;
    house.info_[0].status = 2;
    g.pda.bodyTexture_ = 1;   // (never drawn here)
    g.mission = std::make_unique<Errand>();
    g.trade.setPlayerCapacity(10);
    g.trade.setActivePdaTutorial(0);
    g.trade.addStashInventory(TradeManager::kAcid, 5, 20);

    int left = 0;
    ScriptCallbackOwner script;
    house.setLeaveCallback(script.call([&] { ++left; }));
    check(!house.left_.valid(), "no safehouse near: nothing to leave");
    house.active_ = 0;
    house.setLeaveCallback(script.call([&] { ++left; g.cutscene = true; }));

    // he may come in on a mission
    std::copy(house.current().marker, house.current().marker + 3, g.player.pos);
    g.player.setHeading((int16_t)((house.current().heading - 180) * 0xB6));
    check(house.saveConditions(g), "a mission does not keep him out");
    g.player.health = 12;
    const uint32_t time = g.world.timeCycle().time();
    house.doSave(g, false);
    check(g.pdaOpen_ && g.pda.targetApp() == pda::kAppTradeStorage && house.atStash(), "he is at his stash");
    check(g.trade.activePdaTutorial() == 7, "and the tutorial has gone in with him");
    TradeStoragePdaApp* a = app(g);
    check(a != nullptr, "the PDA runs the storage app");
    if (!a) return 1;

    a->key(SDL_SCANCODE_T);
    frames(*a, 8);
    check(!a->arrowShown() && stashed(g, TradeManager::kAcid) == 5, "the tutorial has no arrows");
    a->key(SDL_SCANCODE_TAB);
    a->click(kAcidCell);
    check(a->boxOpen() && a->quantity() == 5, "the box starts at all of it");
    frames(*a, 11);
    a->step(-1);
    a->confirm();
    frames(*a, 1);
    uint32_t paid = 0;
    g.trade.playerInventory(TradeManager::kAcid, nullptr, &paid);
    check(held(g, TradeManager::kAcid) == 4 && stashed(g, TradeManager::kAcid) == 1 && paid == 20, "four are his, at their price");
    check(g.money == 0, "for nothing");

    // everything at once, no more than he can carry, a kind of goods a frame from the last slot down
    g.trade.setActivePdaTutorial(3);
    g.trade.addStashInventory(TradeManager::kCoke, 9, 300);
    a->key(SDL_SCANCODE_T);
    frames(*a, 6);
    check(held(g, TradeManager::kAcid) == 5 && held(g, TradeManager::kCoke) == 5 && stashed(g, TradeManager::kCoke) == 4,
          "all that fits is his");
    a->key(SDL_SCANCODE_T);
    check(a->message() == 0x3F1, "he can carry no more");
    a->key(SDL_SCANCODE_RETURN);
    a->click(kCokeCell);
    check(!a->message() && a->boxOpen() && a->quantity() == 0, "the box has none to give him");
    frames(*a, 11);
    a->key(SDL_SCANCODE_ESCAPE);
    frames(*a, 1);
    a->key(SDL_SCANCODE_TAB);
    g.trade.setStashCapacity(4);
    a->click(kCokeCell);
    check(a->message() == 0x4A8 && !a->boxOpen(), "a full stash says so");
    a->key(SDL_SCANCODE_RETURN);
    g.trade.setStashCapacity(100);
    a->key(SDL_SCANCODE_T);
    frames(*a, 6);
    check(held(g, TradeManager::kAcid) == 0 && held(g, TradeManager::kCoke) == 0 && stashed(g, TradeManager::kCoke) == 9,
          "and back into the stash");

    check(g.key(SDL_SCANCODE_ESCAPE) && !g.pdaOpen_, "Escape leaves it");
    g.trade.loadInventory();
    check(stashed(g, TradeManager::kCoke) == 18, "with both bags saved");   // (Load adds what is saved)
    house.tick(g);
    check(house.state_ == Safehouses::kLeaving && !house.atStash() && !left, "he walks out");
    check(g.player.health == 12 && g.world.timeCycle().time() == time, "nothing was saved on the mission");
    house.door_.done_();
    check(left == 1 && g.cutscene, "and the mission hears it, with the last word on the controls");
    script.invalidate();
    check(!house.left_.valid(), "a script that has stopped hears nothing more");

    // off the mission it is the save page again
    g.mission.reset();
    house.active_ = 0;
    house.doSave(g, false);
    check(g.pda.targetApp() == pda::kAppLoadSave && !house.atStash(), "without a mission he can save");
    g.closePda();
    g.pda.bodyTexture_ = 0;
    owner.reset();
    if (!failures) std::puts("safehouse_stash_test: ok");
    return failures;
}
