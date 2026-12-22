// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The comic cutscenes' page against their subtitle: at every window size a panel half and the line under it have the
// same middle, and the line is on the screen. (Issue 12: the panels were drawn at the 4:3 page's size on a wide screen.)
#define SDL_MAIN_HANDLED
#include "game.h"
#include <cmath>
#include <cstdio>

int main() {
    int failures = 0;
    const int sizes[][2] = {{1024, 768}, {1280, 720}, {1366, 768}, {1920, 1080}, {1920, 1200}, {2560, 1080}, {3440, 1440}, {3840, 2160}};
    for (const auto& size : sizes) {
        const int W = size[0], H = size[1];
        const ComicScreen::Page page(W, H);
        const float unit = H / 768.f;                          // the subtitle's space: 768 high, 1024 in the middle
        const float subtitleLeft = 512.f - W * 0.5f / unit;
        auto check = [&](bool ok, const char* what) {
            if (!ok) { std::fprintf(stderr, "FAIL %dx%d: %s\n", W, H, what); ++failures; }
        };
        // the strip (units 133 to 645 up the page) covers the page's width and is no higher than the screen
        const float left = (0.f - page.left) * page.scale, right = (1024.f - page.left) * page.scale;
        const float stripTop = H - (645.f - page.bottom) * page.scale, stripBottom = H - (133.f - page.bottom) * page.scale;
        check(std::fabs(left + right - W) < 1.f, "the page is in the middle");
        check(W > 2 * H || std::fabs(right - left - W) < 1.f, "the page is as wide as the screen");
        check(stripTop > -6.f * page.scale && stripBottom < H + 1.f, "the strip is on the screen");   // (its middle is 389, not 384)
        const float middles[3] = {256.f, 512.f, 768.f};        // justify 0, 1, 2: the left half, the page, the right half
        const int spriteH = 40, fontH = 20;
        for (int justify = 0; justify < 3; ++justify) {
            const ComicScreen::SubtitleBox b = ComicScreen::subtitleBox(W, H, 0, justify, spriteH, fontH);
            const float text = (b.x + b.width * 0.5f - subtitleLeft) * unit;
            const float panel = (middles[justify] - page.left) * page.scale;
            // (the original counts the margin twice for the right half: the line is that much further right)
            const float margin = justify == 2 ? ComicScreen::Page::width(W, H) * 10 / 1024.f : 0.f;
            check(std::fabs(text - panel - margin * unit) < 3.f * unit, "the line is under the middle of its panel");
            check((b.x - subtitleLeft) * unit > left - 2.f && (b.x + (float)b.width - subtitleLeft) * unit < right + 2.f,
                  "the line is no wider than the page");
            check(b.y >= 0 && b.y + spriteH <= 768, "the line is on the screen");
        }
    }
    return failures;
}
