// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Skipping cutscenes from the keyboard and the controller. (Issue 12: the first cutscene could not be skipped.) The
// sequence is a synthetic one: a camera, a hold-to-skip point at its start and a tap point at frame 12.
#define SDL_MAIN_HANDLED
#define private public
#include "game.h"
#undef private
#include "intro.h"
#include "os/os.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

static std::unique_ptr<Sequence> makeSequence() {
    std::vector<uint8_t> d;
    auto put = [&](auto v) { const size_t at = d.size(); d.resize(at + sizeof v); std::memcpy(d.data() + at, &v, sizeof v); };
    for (int32_t v : {1, 2, 0, 0, 0, 0, 1, 0}) put(v);
    const char name[16] = "TEST";
    for (char c : name) put(c);
    for (int i = 0; i < 2; ++i) {   // two cameras: frame 0 and frame 90
        put((int32_t)(i ? 90 : 0));
        for (int k = 0; k < 3; ++k) put((int32_t)0);
        put((int32_t)(i ? 3 : 1)); put((int32_t)0); put((int32_t)0);
        put((uint16_t)0x1000); put((uint16_t)0x2000);
    }
    put((int32_t)3);
    const int32_t frames[3] = {0, 12, 60};
    const uint8_t keys[3][4] = {{0, 1, 0, 0}, {1, 1, 0, 0}, {0, 2, 0, 0}};
    for (int i = 0; i < 3; ++i) { put(frames[i]); for (uint8_t b : keys[i]) put(b); }
    auto s = std::make_unique<Sequence>();
    if (!s->parse(d, "test.seq")) return nullptr;
    s->play();
    return s;
}

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; } };
    SDL_Init(0);
    Game g;
    g.scriptedInput = true;
    HostPad pad;
    pad.connected = true;
    Host_TestPad(&pad);
    auto frames = [&](int n) { while (n-- > 0) g.updateSequence(); };
    auto start = [&] { g.sequence = makeSequence(); g.cutscene = g.scriptCutscene = true; return g.sequence != nullptr; };

    check(start(), "the synthetic sequence parses");
    if (failures) return failures;
    frames(3);
    check(g.sequence->frame() == 3, "it plays");
    check(g.key(SDL_SCANCODE_ESCAPE), "Escape is taken by the cutscene");
    frames(1);
    check(g.sequence->frame() >= 60, "Escape in the first frames goes to the end");

    // Escape before the sequence has started: the script's wait at the start of a cutscene
    g.sequence.reset();
    g.cutscene = g.scriptCutscene = true;
    check(g.key(SDL_SCANCODE_ESCAPE) && !g.pdaOpen_ && !g.pauseOpen, "Escape in a cutscene's wait opens no menu over it");
    frames(20);
    start();
    frames(1);
    check(g.sequence->frame() >= 60, "and skips the sequence when it comes");
    // but not one of a later cutscene
    g.sequence.reset();
    g.key(SDL_SCANCODE_ESCAPE);
    g.cutscene = g.scriptCutscene = false;
    frames(1);
    start();
    frames(2);
    check(g.sequence->frame() == 2, "a press in one cutscene does not skip the next");

    // the pad's face buttons are the tap, each of them, once a press
    for (bool HostPad::* button : {&HostPad::a, &HostPad::b, &HostPad::x, &HostPad::y}) {
        start();
        frames(14);
        pad.*button = true;
        Host_TestPad(&pad);
        frames(1);
        check(g.sequence->frame() >= 60, "a face button goes on to the next point");
        pad.*button = false;
        Host_TestPad(&pad);
        frames(1);
    }
    pad.a = true;   // (held since before the tap point: no press there)
    Host_TestPad(&pad);
    start();
    frames(16);
    check(g.sequence->frame() == 16, "a held button is one press");

    // the intro movie's hold: any button at all
    HostPad startButton;
    check(!IntroMovie::padHeld(startButton), "no controller holds nothing");
    startButton.connected = true;
    check(!IntroMovie::padHeld(startButton), "an idle controller holds nothing");
    startButton.any = true;
    check(IntroMovie::padHeld(startButton), "Start or the d-pad holds as well as the face buttons");
    g.sequence.reset();
    Host_TestPad(nullptr);
    return failures;
}
