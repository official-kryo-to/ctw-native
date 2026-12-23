// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// What the minigames read of the controller, the keyboard and the fingers, a 30 Hz step at a time.
//
// The controller as the original's minigames have it: the player's pad (cPlayer::GetPad), its buttons held (+0xC) and
// newly pressed (+0xE), of which they read three, and gOSWGamepad's left stick (+0x14, +0x18: 20.12, y down) and
// whether it is the device in use (+1; here Host_ActiveDevice).
// Not ported: UpdateGamepad's triggers and right stick, which press the buttons of the control scheme too
// (cPlayer::ControlWrapper: the port's pad has no such scheme)
// PC extra: the keyboard gives the same buttons and stick: Space or Enter the first, Q, A or left the left shoulder,
// E, D or right the right one, W or up the stick pushed up.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

class MinigameInput {
public:
    static constexpr uint16_t kAct = 1, kRight = 0x100, kLeft = 0x200;   // the lower button, the shoulders

    // after each Host_PumpEvents: a press between two steps is kept for the next one. live: the game runs (what is
    // pressed in a menu is not the minigame's); keyboard: the keys are the game's
    void sample(bool live, bool keyboard);
    void key(int scancode);   // a key as it arrives (a script's too); a controller's buttons that come as keys do not count
    void step();              // the next 30 Hz step: held, pressed, the stick and the pointers below

    uint16_t held = 0, pressed = 0;
    int32_t stick[2] = {0, 0};
    bool gamepad = false;     // the controller is the device in use
    int turn = 0;             // PC extra: A or left held -1, D or right 1 (what turning the stick does)
    bool keyAct = false;      // PC extra: Space or Enter newly pressed

    // the fingers as UpdateTouch has the OS's pointers: 2 came down in this step, 3 held, 0 lifted
    struct Pointer { int slot, state, x, y; };   // slot 0 to 4; window pixels
    std::vector<Pointer> pointers;               // the one down the longest first

private:
    struct Finger { long long id; int slot, x, y; bool begun, ended, done; };
    std::vector<Finger> fingers_;
    uint16_t now_ = 0, latched_ = 0;
    bool actNow_ = false, actLatched_ = false, up_ = false;
    int turnNow_ = 0;
};
MinigameInput& TheMinigameInput();

// PC extra: what to press, for the device in use: pad's or keys' text with the names of the controls in it ({act},
// {left}, {right}, {stick}, {leave}, {help}); empty on touch, where the original's own text says it
std::u16string MinigameText(const char* pad, const char* keys);
