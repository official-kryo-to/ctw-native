// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The device in use follows what was touched last (Host_ActiveDevice), and prompts name its controls.
#define SDL_MAIN_HANDLED
#include "inputprompt.h"
#include <SDL.h>
#include <cstdio>

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

static void send(SDL_Event e) { SDL_PushEvent(&e); Host_PumpEvents(); }
static SDL_Event finger(unsigned type, long long id, float x, float y) {
    SDL_Event e{};
    e.type = type;
    e.tfinger.type = type; e.tfinger.fingerId = (SDL_FingerID)id; e.tfinger.x = x; e.tfinger.y = y;
    return e;
}
static SDL_Event moved(int by, unsigned which = 0) {
    SDL_Event e{};
    e.type = SDL_MOUSEMOTION;
    e.motion.which = which; e.motion.xrel = by;
    return e;
}

int main() {
    SDL_Init(SDL_INIT_EVENTS);
    check(Host_ActiveDevice() == InputDevice::KeyboardMouse, "keyboard and mouse to begin with");
    send(finger(SDL_FINGERDOWN, 7, .5f, .5f));
    check(Host_ActiveDevice() == InputDevice::Touch, "a finger is touch");
    check(Host_Touches().size() == 1 && Host_Touches()[0].pressed && Host_Touches()[0].x == 640 && Host_Touches()[0].y == 360, "and where it is");
    send(moved(500, SDL_TOUCH_MOUSEID));
    check(Host_ActiveDevice() == InputDevice::Touch, "SDL's mouse for a finger is still touch");
    send(finger(SDL_FINGERDOWN, 9, .25f, .5f));
    check(Host_Touches().size() == 2 && !Host_Touches()[0].pressed && Host_Touches()[1].pressed, "two fingers at once");
    send(finger(SDL_FINGERMOTION, 9, 1.f, .5f));
    check(Host_Touches()[1].x == 1280 && Host_Touches()[0].x == 640, "each moves by itself");
    send(finger(SDL_FINGERUP, 7, .5f, .5f));
    check(Host_Touches().size() == 2 && Host_Touches()[0].released, "one that lifts is there once more");
    send(moved(5));
    check(Host_Touches().size() == 1 && Host_ActiveDevice() == InputDevice::Touch, "then gone; a nudged mouse changes nothing");
    send(moved(40));
    check(Host_ActiveDevice() == InputDevice::KeyboardMouse, "a moved one does");
    Host_TestDevice(InputDevice::Gamepad, PadBrand::PlayStation);
    PcSettings s;
    check(InputPrompt(InputAction::Fire, s) == "R2" && InputPrompt(InputAction::EnterExit, s) == "Triangle", "a PlayStation pad's names");
    s.controllerLayout = 1;
    check(InputPrompt(InputAction::Fire, s) == "Circle", "and the classic layout's");
    s.controllerLayout = 0;
    Host_TestDevice(InputDevice::Gamepad, PadBrand::Nintendo);
    check(InputPrompt(InputAction::Confirm, s) == "B", "Nintendo's lower button is B");
    SDL_Event key{};
    key.type = SDL_KEYDOWN;
    key.key.keysym.scancode = SDL_SCANCODE_K;
    send(key);
    check(InputPrompt(InputAction::EnterExit, s) == PcSettings::keyName(s.keyEnterCar), "a key: the keyboard's, as bound");
    Host_TestDevice(InputDevice::Touch);
    for (int a = 0; a <= (int)InputAction::TouchHelpBox; ++a)
        check(!InputPrompt((InputAction)a, s).empty(), "every action has a name");
    SDL_Quit();
    if (!failures) std::puts("input_device: ok");
    return failures != 0;
}
