// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "pcsettings.h"
#include "game.h"
#include "os/os.h"
#include <SDL_keyboard.h>
#include <SDL_scancode.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <sstream>

static_assert(SDL_SCANCODE_SPACE == 44 && SDL_SCANCODE_G == 10 && SDL_SCANCODE_F == 9 &&
                  SDL_SCANCODE_LSHIFT == 225 && SDL_SCANCODE_TAB == 43 && SDL_SCANCODE_P == 19 &&
                  SDL_SCANCODE_M == 16 && SDL_SCANCODE_H == 11,
              "PcSettings default key scancodes must match SDL_Scancode values");

namespace {
int parseInt(const std::string& val, int fallback) {
    char* end = nullptr;
    const long v = std::strtol(val.c_str(), &end, 10);
    return (end && end != val.c_str()) ? (int)v : fallback;
}

int clampKey(int sc, int fallback) {
    return (sc > 0 && sc < SDL_NUM_SCANCODES) ? sc : fallback;
}
}  // namespace

void PcSettings::resetKeybinds() {
    keyFire = SDL_SCANCODE_SPACE;
    keyThrow = SDL_SCANCODE_G;
    keyEnterCar = SDL_SCANCODE_F;
    keySprint = SDL_SCANCODE_LSHIFT;
    keyWheel = SDL_SCANCODE_TAB;
    keyPda = SDL_SCANCODE_P;
    keyMap = SDL_SCANCODE_M;
    keyHorn = SDL_SCANCODE_H;
}

float PcSettings::drawDistanceMeters(int mode) {
    switch (std::clamp(mode, 0, 2)) {
    case 0: return 140.f;
    case 1: return 240.f;
    default: return 360.f;
    }
}

std::string PcSettings::keyName(int scancode) {
    if (scancode <= 0 || scancode >= SDL_NUM_SCANCODES) return "Unbound";
    const char* name = SDL_GetScancodeName((SDL_Scancode)scancode);
    return (name && *name) ? std::string(name) : ("Key " + std::to_string(scancode));
}

bool PcSettings::load() {
    void* f = nullptr;
    if (OS_FileOpen(OS_AREA_DOCUMENTS, &f, "settings.ini", OS_FILE_READ) != OS_OK || !f) return false;
    const int sz = OS_FileSize(f);
    std::string text;
    if (sz > 0 && sz < 65536) {
        text.resize((size_t)sz);
        if (OS_FileRead(f, text.data(), sz) != OS_OK) text.clear();
    }
    OS_FileClose(f);
    if (text.empty()) return false;

    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq);
        const std::string v = line.substr(eq + 1);
        if (k == "fullscreen") fullscreen = parseInt(v, 0) != 0;
        else if (k == "vsync") vsync = parseInt(v, 1) != 0;
        else if (k == "drawDistanceMode") drawDistanceMode = std::clamp(parseInt(v, 1), 0, 2);
        else if (k == "showWeaponButton") showWeaponButton = parseInt(v, 1) != 0;
        else if (k == "pdaTheme") pdaTheme = std::clamp(parseInt(v, 0), 0, 3);
        else if (k == "mouseAim") mouseAim = parseInt(v, 0) != 0;
        else if (k == "mouseCrosshair") mouseCrosshair = parseInt(v, 1) != 0;
        else if (k == "mouseAimAssist") mouseAimAssist = parseInt(v, 1) != 0;
        else if (k == "mouseWheelWeapons") mouseWheelWeapons = parseInt(v, 1) != 0;
        else if (k == "mouseSensitivity") mouseSensitivity = std::clamp(parseInt(v, 5), 1, 10);
        else if (k == "keyFire") keyFire = clampKey(parseInt(v, SDL_SCANCODE_SPACE), SDL_SCANCODE_SPACE);
        else if (k == "keyThrow") keyThrow = clampKey(parseInt(v, SDL_SCANCODE_G), SDL_SCANCODE_G);
        else if (k == "keyEnterCar") keyEnterCar = clampKey(parseInt(v, SDL_SCANCODE_F), SDL_SCANCODE_F);
        else if (k == "keySprint") keySprint = clampKey(parseInt(v, SDL_SCANCODE_LSHIFT), SDL_SCANCODE_LSHIFT);
        else if (k == "keyWheel") keyWheel = clampKey(parseInt(v, SDL_SCANCODE_TAB), SDL_SCANCODE_TAB);
        else if (k == "keyPda") keyPda = clampKey(parseInt(v, SDL_SCANCODE_P), SDL_SCANCODE_P);
        else if (k == "keyMap") keyMap = clampKey(parseInt(v, SDL_SCANCODE_M), SDL_SCANCODE_M);
        else if (k == "keyHorn") keyHorn = clampKey(parseInt(v, SDL_SCANCODE_H), SDL_SCANCODE_H);
        else if (k == "controllerLayout") controllerLayout = std::clamp(parseInt(v, 0), 0, 1);
        else if (k == "stickDeadzonePct") stickDeadzonePct = std::clamp(parseInt(v, 24), 10, 40);
        else if (k == "touchEnabled") touchEnabled = parseInt(v, 1) != 0;
        else if (k == "touchControlsOverlay") touchControlsOverlay = parseInt(v, 0) != 0;
    }
    return true;
}

bool PcSettings::save() const {
    std::ostringstream out;
    out << "fullscreen=" << (fullscreen ? 1 : 0) << "\n"
        << "vsync=" << (vsync ? 1 : 0) << "\n"
        << "drawDistanceMode=" << std::clamp(drawDistanceMode, 0, 2) << "\n"
        << "showWeaponButton=" << (showWeaponButton ? 1 : 0) << "\n"
        << "pdaTheme=" << std::clamp(pdaTheme, 0, 3) << "\n"
        << "mouseAim=" << (mouseAim ? 1 : 0) << "\n"
        << "mouseCrosshair=" << (mouseCrosshair ? 1 : 0) << "\n"
        << "mouseAimAssist=" << (mouseAimAssist ? 1 : 0) << "\n"
        << "mouseWheelWeapons=" << (mouseWheelWeapons ? 1 : 0) << "\n"
        << "mouseSensitivity=" << std::clamp(mouseSensitivity, 1, 10) << "\n"
        << "keyFire=" << keyFire << "\n"
        << "keyThrow=" << keyThrow << "\n"
        << "keyEnterCar=" << keyEnterCar << "\n"
        << "keySprint=" << keySprint << "\n"
        << "keyWheel=" << keyWheel << "\n"
        << "keyPda=" << keyPda << "\n"
        << "keyMap=" << keyMap << "\n"
        << "keyHorn=" << keyHorn << "\n"
        << "controllerLayout=" << std::clamp(controllerLayout, 0, 1) << "\n"
        << "stickDeadzonePct=" << std::clamp(stickDeadzonePct, 10, 40) << "\n"
        << "touchEnabled=" << (touchEnabled ? 1 : 0) << "\n"
        << "touchControlsOverlay=" << (touchControlsOverlay ? 1 : 0) << "\n";
    const std::string data = out.str();
    void* f = nullptr;
    if (OS_FileOpen(OS_AREA_DOCUMENTS, &f, "settings.ini", OS_FILE_WRITE) != OS_OK || !f) return false;
    const bool ok = OS_FileWrite(f, (void*)data.data(), (int)data.size()) == OS_OK;
    OS_FileClose(f);
    return ok;
}

void PcSettings::applyToHost(Game& game) const {
    if (Host_IsFullscreen() != fullscreen) Host_SetFullscreen(fullscreen);
    Host_SetVSync(vsync);
    game.setRenderDistance(drawDistanceMeters(drawDistanceMode));
    Host_SetControllerLayout(controllerLayout);
    Host_SetStickDeadzone((float)std::clamp(stickDeadzonePct, 10, 40) / 100.f);
    Host_SetTouchEnabled(touchEnabled);
}
