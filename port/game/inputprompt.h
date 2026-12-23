// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// PC extra: what to call the control for an action on the device in use (Host_ActiveDevice), for every text that tells
// the player what to press. docs/controls-design.md has the whole design.
#pragma once
#include "os/os.h"
#include "pcsettings.h"
#include <string>

enum class InputAction {
    Move, Aim, Sprint, Fire, FlyKick, Throw, EnterExit, PreviousWeapon, NextWeapon, WeaponWheel, ScopeZoom,
    Accelerate, Brake, Steer, Handbrake, Horn, Radio,
    Pda, Map, Confirm, Back, Navigate, SkipLine, SkipScene, TouchHelpBox,
};

struct InputNames {   // whose names: the device in use, its brand and its layout
    InputDevice device = Host_ActiveDevice();
    PadBrand brand = Host_PadBrand();
    int layout = 0;   // PcSettings::controllerLayout
};
// "RT", "Cross", "Space", "the fire button"
std::string InputPrompt(InputAction action, const PcSettings& settings, const InputNames& names);
std::string InputPrompt(InputAction action, const PcSettings& settings);   // for the device in use
