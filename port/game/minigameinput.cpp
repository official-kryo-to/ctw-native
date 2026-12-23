// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "minigameinput.h"
#include "inputprompt.h"
#include <SDL.h>
#include <algorithm>

MinigameInput& TheMinigameInput() {
    static MinigameInput input;
    return input;
}

static uint16_t keyBits(int k) {
    switch (k) {
    case SDL_SCANCODE_SPACE: case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return MinigameInput::kAct;
    case SDL_SCANCODE_Q: case SDL_SCANCODE_A: case SDL_SCANCODE_LEFT: return MinigameInput::kLeft;
    case SDL_SCANCODE_E: case SDL_SCANCODE_D: case SDL_SCANCODE_RIGHT: return MinigameInput::kRight;
    }
    return 0;
}

void MinigameInput::sample(bool live, bool keyboard) {
    uint16_t now = 0;
    const HostPad& pad = Host_Pad();
    if (pad.connected) now = (uint16_t)((pad.a ? kAct : 0) | (pad.lb ? kLeft : 0) | (pad.rb ? kRight : 0));
    bool act = false;
    up_ = false;
    turnNow_ = 0;
    if (keyboard) {
        const Uint8* ks = SDL_GetKeyboardState(nullptr);
        for (int k : {SDL_SCANCODE_SPACE, SDL_SCANCODE_RETURN, SDL_SCANCODE_KP_ENTER, SDL_SCANCODE_Q, SDL_SCANCODE_A,
                      SDL_SCANCODE_LEFT, SDL_SCANCODE_E, SDL_SCANCODE_D, SDL_SCANCODE_RIGHT})
            if (ks[k]) { now |= keyBits(k); act = act || keyBits(k) == kAct; }
        up_ = ks[SDL_SCANCODE_W] || ks[SDL_SCANCODE_UP];
        turnNow_ = (ks[SDL_SCANCODE_D] || ks[SDL_SCANCODE_RIGHT]) - (ks[SDL_SCANCODE_A] || ks[SDL_SCANCODE_LEFT]);
    }
    latched_ |= now & ~now_;
    actLatched_ = actLatched_ || (act && !actNow_);
    now_ = now;
    actNow_ = act;
    if (!live) { latched_ = 0; actLatched_ = false; }

    const std::vector<HostTouch>& touches = Host_Touches();
    for (Finger& f : fingers_) {
        const auto t = std::find_if(touches.begin(), touches.end(), [&](const HostTouch& h) { return h.id == f.id; });
        if (t == touches.end() || !live) { f.ended = true; if (t == touches.end() && f.done) f.id = -1; continue; }
        if (f.done && t->pressed && !t->released) { f.id = -1; continue; }   // (the same id down again: a new finger)
        if (f.ended) continue;
        f.x = t->x; f.y = t->y;
        f.ended = t->released;
    }
    fingers_.erase(std::remove_if(fingers_.begin(), fingers_.end(), [](const Finger& f) { return f.done && f.id == -1; }), fingers_.end());
    if (!live) return;
    for (const HostTouch& t : touches) {
        if (!t.pressed || std::any_of(fingers_.begin(), fingers_.end(), [&](const Finger& f) { return f.id == t.id; })) continue;
        int slot = 0;
        while (std::any_of(fingers_.begin(), fingers_.end(), [&](const Finger& f) { return !f.done && f.slot == slot; })) ++slot;
        if (slot < 5) fingers_.push_back({t.id, slot, t.x, t.y, false, t.released, false});
    }
}

void MinigameInput::key(int scancode) {
    if (Host_ActiveDevice() == InputDevice::Gamepad) return;
    latched_ |= keyBits(scancode);
    actLatched_ = actLatched_ || keyBits(scancode) == kAct;
}

void MinigameInput::step() {
    pressed = latched_;
    held = now_ | latched_;
    keyAct = actLatched_;
    latched_ = 0;
    actLatched_ = false;
    gamepad = Host_ActiveDevice() == InputDevice::Gamepad;
    turn = gamepad ? 0 : turnNow_;
    const HostPad& pad = Host_Pad();
    const auto fixed = [](float v) { return (int32_t)(v * 4096.f + (v > 0 ? 0.5f : -0.5f)); };
    stick[0] = pad.connected ? fixed(pad.lx) : 0;
    stick[1] = pad.connected ? fixed(-pad.ly) : 0;
    if (!gamepad && up_) stick[1] = -0x1000;
    pointers.clear();
    for (Finger& f : fingers_) {
        if (f.done) continue;
        const int state = !f.begun ? 2 : f.ended ? 0 : 3;
        f.begun = true;
        f.done = state == 0;
        pointers.push_back({f.slot, state, f.x, f.y});
    }
}

std::u16string MinigameText(const char* pad, const char* keys) {
    const InputDevice device = Host_ActiveDevice();
    if (device == InputDevice::Touch) return {};
    static const struct { const char* name; InputAction action; } kNames[] = {
        {"{act}", InputAction::Confirm}, {"{left}", InputAction::PreviousWeapon}, {"{right}", InputAction::NextWeapon},
        {"{stick}", InputAction::Move}, {"{leave}", InputAction::Back}, {"{help}", InputAction::TouchHelpBox}};
    std::string text = device == InputDevice::Gamepad ? pad : keys;
    for (const auto& n : kNames)
        for (size_t at; (at = text.find(n.name)) != std::string::npos;)
            text.replace(at, std::string(n.name).size(), InputPrompt(n.action, PcSettings{}));
    return std::u16string(text.begin(), text.end());
}
