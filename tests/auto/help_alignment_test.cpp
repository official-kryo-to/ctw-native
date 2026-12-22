// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The help box goes back to its own place when a minigame finishes. (Issues 11 and 12: from the first mission's sinking
// car on, every help stayed at the left edge of the screen, where the radar is.)
#define SDL_MAIN_HANDLED
#define private public
#define protected public
#include "game.h"
#undef private
#undef protected
#include <cstdio>

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; } };
    struct Box : HudText::Element {
        int x = -1;
        void updateDimensions(int& w, int& h, int, bool) override { w = 0x257; h = 40; }
        void reposition(int px, int, int, int) override { x = px; }
        void beginCollapse() override {}
        bool hasCollapsed() override { return true; }
        void endCollapse() override {}
        int horizontalAlignment() override { return 0; }
        int verticalAlignment() override { return 0; }
        int xCoordWhenNotAligned() override { return 0xD5; }
    } box;
    HudText::Hud hud;
    hud.layout_.elements_ = {&box};
    hud.layout_.dims_.resize(1);
    auto frames = [&] { for (int i = 0; i < 4; ++i) hud.layout_.updateAndLayout(false); };
    frames();
    check(box.x == 0xD5, "the help box starts at its own place, right of the radar");
    hud.displayHelpAligned(u"smash the window", 999999999u, true, true, nullptr, 1, 3, 0x55);
    frames();
    check(box.x < 100, "the sinking car asks for the left edge");
    hud.appFinished();
    check(!hud.currentHelp(), "its help goes with it");
    hud.displayHelp(u"later help", 90, true, true);
    frames();
    check(box.x == 0xD5, "the help after it is at the box's own place again");
    return failures;
}
