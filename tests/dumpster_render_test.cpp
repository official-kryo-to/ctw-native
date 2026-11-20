// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The dumpster search drawn (Gui::cDumpsterWeaponStashApp's Render, RenderBg and RenderSpriteMask through the PDA's
// layers) on synthetic textures: a background whose texel (x, y) is the colour (x, y, 0), a blue sprite sheet and a
// magenta SS_AlwaysLoaded sheet for the exit button. A 1024 x 768 window: one pixel a unit of the app's space.
#define SDL_MAIN_HANDLED
#include "dumpsterapp.h"
#include "game.h"
#include "hudtext.h"
#include "lookups.h"
#include "os/os.h"
#include <SDL.h>
#include <glad/gl.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct DumpsterAppTestAccess {
    static void open(DumpsterApp& a) { a.state_ = 2; }   // the lid open (Top_OnDrag's state)
    static Gui::Sprite* add(DumpsterApp& a, int data, int x, int y, unsigned list) {
        Gui::Sprite* s = a.addSprite(data, x, y);
        s->setPriority(list);
        return s;
    }
};

static int failures;
static void check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}

static unsigned makeTexture(int w, int h, bool gradient, uint32_t rgba) {
    std::vector<uint8_t> px((size_t)w * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &px[((size_t)y * w + x) * 4];
            const uint32_t c = gradient ? (uint32_t)x | (uint32_t)y << 8 | 0xFF000000u : rgba;
            p[0] = (uint8_t)c; p[1] = (uint8_t)(c >> 8); p[2] = (uint8_t)(c >> 16); p[3] = (uint8_t)(c >> 24);
        }
    unsigned t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    return t;
}

static void frame(DumpsterApp& app) {
    glViewport(0, 0, 1024, 768);
    glClearColor(64 / 255.f, 64 / 255.f, 64 / 255.f, 1.f);
    glClearDepth(1.0);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    app.render(1024, 768);
}

// the colour at a point of the app's space (y up, as the app draws)
static void at(int x, int y, uint8_t out[4]) { glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out); }

static bool texel(int x, int y, int u, int v) {   // the background's texel (u, v) (mod 256) at that point
    uint8_t c[4];
    at(x, y, c);
    const bool ok = std::abs(c[0] - (u & 0xFF)) <= 2 && std::abs(c[1] - (v & 0xFF)) <= 2 && c[2] == 0;
    if (!ok) std::fprintf(stderr, "  at (%d, %d): %u %u %u, expected texel %d %d\n", x, y, c[0], c[1], c[2], u & 0xFF, v & 0xFF);
    return ok;
}

static bool grey(int x, int y) {
    uint8_t c[4];
    at(x, y, c);
    return c[0] == 64 && c[1] == 64 && c[2] == 64;
}

int main() {
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    if (!Host_Init("Dumpster rendering regression", 1024, 768)) {
        std::fprintf(stderr, "SKIP: no OpenGL test context: %s\n", SDL_GetError());
        Host_Shutdown();
        return 77;
    }
    const unsigned bg = makeTexture(256, 256, true, 0), sheet = makeTexture(64, 64, false, 0xFFFF0000u),
                   always = makeTexture(64, 64, false, 0xFFFF00FFu);
    static std::vector<SpriteDef> alwaysDefs(94, SpriteDef{0, 0, 0, 0, 0, 0, 31, 31});
    HudText::SetAlwaysLoaded(&alwaysDefs, always, 128, 128);
    Game& g = TheGame();
    g.dumpsters.reset();
    const std::vector<SpriteDef> data(40, SpriteDef{0, 0, 0, 0, 0, 0, 60, 40});
    DumpsterTables t{};
    for (int i = 0; i < 36; ++i) { t.pickupSprite[i] = 20; t.pickupPalette[i] = 5; }
    auto textures = [&](int id, int& w, int& h) -> unsigned {
        w = h = id == 100 ? 256 : 64;
        return id == 100 ? bg : id == 200 ? sheet : 0;
    };

    // the random stuff's layout, its lid shut (state 0), the intro over
    DumpsterApp app;
    app.start(g, data, t, true);
    app.bgTexture = 100;
    app.sheetSlots = {0, 0, 200, 0};   // slot 0: texture 200
    app.textureOf = textures;
    while (app.pdaState() == 1) app.process(g);
    check(app.slide() == 0 && app.exitSprite() && app.exitSprite()->alpha == 0.f && app.exitSprite()->scale[0] == 0x100,
          "Init: the exit sprite at alpha 0, its scale 1 on a 4:3 screen");
    frame(app);
    // Render(0): (0x263, 0x1DC) 0x1A1 x 0x1E1 of the texels (0x1A8, 0) .. (0x34A, 0x1E1)
    check(texel(620, 450, 0x1A8 + 9, 476 - 450), "Render(0): the random stuff's background, its texels across");
    // Render(5), the shut lid over it: (0x271, 0x190) 0x195 x 0x115 of (0xF, 0x11D) .. (0x1A4, 0x232)
    check(texel(800, 300, 800 - 0x271 + 0xF, 0x11D + 400 - 300), "Render(5): the lid while state 0");
    // Render(4): (0x28C, 0x96) 0x17D x 0x96 of (0xF, 0x7A) .. (0x18C, 0x110)
    check(texel(800, 60, 800 - 0x28C + 0xF, 0x7A + 150 - 60), "Render(4): the front");
    check(grey(300, 300), "nothing of the app on the screen's left");
    // the flash (sprite 0 at (0x339, 0x1AE), list 1): its pulse from phase 1.0, sin(1) x 0.4 + 0.6, drawn over the lid
    const Gui::Sprite* f = app.flash();
    check(f && f->f6C == 1.2f && f->alpha == std::fma(std::sin(1.f), 0.4f, 0.6f), "the flash's pulse moves as it is drawn");
    uint8_t c[4];
    at(850, 320, c);
    check(c[2] > 200 && c[0] < 40, "the flash: the blue sheet over the lid");
    // the exit button (SS_AlwaysLoaded 0x5D, list 0): fades in by 0.2 a frame, drawn at (0x3D0, 0x2D0) down
    check(app.exitSprite()->alpha == 0.2f, "the exit sprite at 0.2 after a frame");
    for (int i = 0; i < 4; ++i) frame(app);
    check(app.exitSprite()->alpha == 1.f && !app.exitSprite()->fading, "the exit sprite faded in after five frames");
    at(990, 30, c);
    check(c[0] > 250 && c[1] < 5 && c[2] > 250, "the exit button drawn over the front");

    // the lid open (state 2): Render(5) no more, Render(3) the inside; a list 3 sprite shows only inside the mask
    DumpsterAppTestAccess::open(app);
    DumpsterAppTestAccess::add(app, 0, 620, 0x300 - 220, 3);
    frame(app);
    check(texel(800, 300, 0x1A8 + 800 - 611, 476 - 300), "state 2: no lid, Render(0)'s background there");
    check(texel(800, 420, 800 - 0x271, 0x1DB - 420), "Render(3): (0x271, 0x1DB) 0x19F x 0x73 of 0 .. (0x19F, 0x73)");
    at(670, 200, c);
    check(c[2] == 255 && c[0] == 0, "a list 3 sprite inside RenderSpriteMask's outline");
    check(texel(630, 200, 0x1A8 + 630 - 611, 476 - 200), "the same sprite outside the outline: the background shows");
    check(!glIsEnabled(GL_DEPTH_TEST), "the GL state is the HUD's again after the app");

    // the weapon's layout (on the left): Render(0) at (0, 0x300), Render(5) the lid
    DumpsterApp weapon;
    weapon.start(g, data, t, false);
    weapon.bgTexture = 100;
    weapon.sheetSlots = {0, 0, 200, 0};
    weapon.textureOf = textures;
    while (weapon.pdaState() == 1) weapon.process(g);
    frame(weapon);
    check(texel(420, 300, 420, 768 - 300), "the weapon's Render(0): (0, 0x300) 0x1AC x 0x1E4 of 0 .. (0x1AC, 0x1E4)");
    check(texel(200, 600, 0x1CE + 204, 0x152 + 716 - 600), "the weapon's Render(5): (-4, 0x2CC) of (0x1CE, 0x152) ..");
    check(grey(700, 300), "nothing of the weapon's app on the right");

    Host_Shutdown();
    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::printf("dumpster rendering: ok\n");
    return 0;
}
