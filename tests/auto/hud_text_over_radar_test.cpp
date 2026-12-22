// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// A text sprite lies over the radar, not under it. (Issues 11 and 12: the radar covered the help text.) A red square sprite
// is put in the middle of a radar with an empty synthetic map.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "gfx/spriteset.h"
#include "os/os.h"
#include <SDL.h>
#include <glad/gl.h>
#include <cstdio>
#include <vector>

struct GameplayHudTestAccess {
    static bool prepare(GameplayHud& hud) {
        glGenTextures(1, &hud.texture_);
        const uint8_t white[] = {255, 255, 255, 255};
        glBindTexture(GL_TEXTURE_2D, hud.texture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
        hud.textureWidth_ = hud.textureHeight_ = 1;
        const uint16_t words[] = {0, 0, 1, 1, 0xffff, 0xffff, 0xffff, 0xffff};
        const auto* bytes = reinterpret_cast<const uint8_t*>(words);
        return hud.map_.load({bytes, bytes + sizeof words});
    }
};

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; } };
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    const int W = 1024, H = 768;
    if (!Host_Init("Text over the radar", W, H)) {
        std::fprintf(stderr, "no OpenGL test context: %s\n", SDL_GetError());
        Host_Shutdown();
        return 0;
    }
    {
        Game game;
        check(GameplayHudTestAccess::prepare(game.gameplayHud), "synthetic empty radar map loads");
        game.player.health = 127;
        std::vector<uint8_t> red(64 * 64 * 4);
        for (size_t i = 0; i < red.size(); i += 4) { red[i] = 255; red[i + 3] = 255; }
        unsigned texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, red.data());
        std::vector<SpriteDef> defs(1);
        defs[0] = {0, 0, 0, 0, 0, 0, 19, 19};
        HudText::SetAlwaysLoaded(&defs, texture, 64, 64);
        auto sprite = HudText::AddImage(&defs[0]);
        sprite->ortho = 8;
        sprite->setPos(135, 75);
        auto pixel = [&](int x, int y, uint8_t out[4]) { glReadPixels(x, H - 1 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out); };
        uint8_t at[4], beside[4];
        glClearColor(1, 0, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        game.renderHudAndText(W, H, true);
        pixel(145, 85, at); pixel(145, 120, beside);
        check(at[0] > 200 && at[1] < 40 && at[2] < 40, "the sprite is over the radar");
        check(beside[0] < 40, "the radar is there around it");
        glClear(GL_COLOR_BUFFER_BIT);
        game.renderHudAndText(W, H, false);   // (a cutscene: no radar, the text all the same)
        pixel(145, 85, at); pixel(145, 120, beside);
        check(at[0] > 200 && at[2] < 40 && beside[2] > 200, "the text is drawn with the HUD hidden");
        HudText::RemoveSprite(sprite);
        HudText::SetAlwaysLoaded(nullptr, 0, 2, 2);
        glDeleteTextures(1, &texture);
    }
    Host_Shutdown();
    return failures;
}
