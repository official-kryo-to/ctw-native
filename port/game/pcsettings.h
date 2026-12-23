// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Persistent PC settings (saves/settings.ini): Graphics, Keyboard & Mouse, Controller & Touch.
#pragma once
#include <string>

class Game;

struct PcSettings {
    // Graphics & HUD
    bool fullscreen = false;
    bool vsync = true;
    int drawDistanceMode = 1;       // 0 = Normal (140), 1 = Far (240), 2 = Very Far (360)
    bool showWeaponButton = true;   // on-foot weapon HUD icon + ammo text
    int pdaTheme = 0;               // 0 = Badger, 1 = Sprunk, 2 = Tw@t, 3 = Laptop

    // Keyboard & Mouse
    bool mouseAim = false;            // top-down mouse cursor aim on foot
    bool mouseCrosshair = true;
    bool mouseAimAssist = true;       // snap to nearby standing peds
    bool mouseWheelWeapons = true;    // cycle weapons with wheel when mouse aim is active
    int mouseSensitivity = 5;         // 1..10
    int keyFire = 44;                 // SDL_SCANCODE_SPACE
    int keyThrow = 10;                // SDL_SCANCODE_G
    int keyEnterCar = 9;              // SDL_SCANCODE_F
    int keySprint = 225;              // SDL_SCANCODE_LSHIFT
    int keyWheel = 43;                // SDL_SCANCODE_TAB
    int keyPda = 19;                  // SDL_SCANCODE_P
    int keyMap = 16;                  // SDL_SCANCODE_M
    int keyHorn = 11;                 // SDL_SCANCODE_H

    // Controller & Touch
    int controllerLayout = 0;         // 0 = Modern (Xbox/PS), 1 = PSP Classic (Xbox/PS), 2 = Original
    int stickDeadzonePct = 24;        // 10..40 (%)
    bool touchEnabled = true;         // SDL finger touch input
    bool touchControlsOverlay = false;

    bool load();
    bool save() const;
    void applyToHost(Game& game) const;
    void resetKeybinds();

    static std::string keyName(int scancode);
    static float drawDistanceMeters(int mode);
};
