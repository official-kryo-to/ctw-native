// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// A safehouse opens its save page and keeps the player in until it is closed. (Issue 12: after the first mission he
// walked into the apartment and straight back out.)
#define SDL_MAIN_HANDLED
#define private public
#include "game.h"
#undef private
#include "pdasettings.h"
#include "os/os.h"
#include <SDL.h>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; } };
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() /
        ("ctw_safehouse_app_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    OS_SetDocumentsRoot(dir.string().c_str());
    SDL_Init(0);
    auto game = std::make_unique<Game>();
    Game& g = *game;
    Safehouses& house = g.safehouses;
    house.count_ = 1;
    house.loaded_ = true;
    house.active_ = 0;
    house.info_[0].status = 2;
    g.saveGame.setCurrentSafehouse(0);
    TimeCycle& tc = g.world.timeCycle();
    auto enter = [&] {   // the door's completion, in the cutscene Save starts
        g.cutscene = g.scriptCutscene = true;
        CameraFollowState::set(false);
        g.player.health = 12;
        tc.setTime(8u << 12);
        house.doSave(g, false);
    };

    // without the PDA's art there is no page: saved and out again, as before
    enter();
    check(!g.pdaOpen_ && house.state_ == Safehouses::kLeaving && g.player.health == 0x7F, "without the page he saves and leaves");

    g.pda.bodyTexture_ = 1;   // (never drawn here)
    enter();
    check(g.pdaOpen_ && g.uiPaused && g.pda.targetApp() == pda::kAppLoadSave, "the safehouse opens the save page");
    check(house.state_ == Safehouses::kSaving && g.player.health == 12 && tc.time() == (8u << 12), "nothing is saved by itself");
    for (int i = 0; i < 100; ++i) house.tick(g);
    check(house.state_ == Safehouses::kSaving && house.waitFrames_ == 0, "he stays in while it is open");

    LoadSavePdaApp page(g);
    page.key(SDL_SCANCODE_RETURN);   // Save Slot 1
    check(g.player.health == 0x7F && tc.time() == (14u << 12), "a save heals him and takes six hours");
    check(house.state_ == Safehouses::kSaving && g.pdaOpen_, "and the page stays");
    check(g.key(SDL_SCANCODE_ESCAPE) && !g.pdaOpen_ && !g.uiPaused, "Escape closes it, without the PDA's home first");
    house.tick(g);
    check(house.state_ == Safehouses::kLeaving && house.waitFrames_ == 5, "then he walks out");

    // closed without a save: out, with nothing changed
    enter();
    g.key(SDL_SCANCODE_ESCAPE);
    house.tick(g);
    check(house.state_ == Safehouses::kLeaving && g.player.health == 12 && tc.time() == (8u << 12), "no save, no reward");

    // a new game from the page: nobody is left to walk out of the old one
    enter();
    house.leaveForNewGame(g);
    g.closePda();
    for (int i = 0; i < 10; ++i) house.tick(g);
    check(!house.busy() && !g.cutscene && CameraFollowState::enabled(), "a new game leaves no walk-out behind");

    // the same page from the PDA in the street gives no rewards
    g.player.health = 12;
    page.key(SDL_SCANCODE_RETURN);
    check(g.player.health == 12, "saving outside a safehouse does not heal");

    g.pda.bodyTexture_ = 0;
    game.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    return failures;
}
