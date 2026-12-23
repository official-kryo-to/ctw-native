// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "inputprompt.h"

namespace {
enum Button { South, East, West, North, LeftShoulder, RightShoulder, LeftTrigger, RightTrigger, Back, Start, RightClick,
              LeftStick, RightStick, DPad, ShoulderAndUp, DPadUp, DPadDown, DPadLeft, DPadRight, DPadSides,
              ShoulderStickAttack, ShoulderAndRun };

// by place on the pad, as SDL has them: South is Xbox's A, PlayStation's Cross and Nintendo's B
const char* buttonName(Button b, PadBrand brand) {
    static const char* const kNames[3][22] = {
        {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "View", "Menu", "RS", "left stick", "right stick", "D-pad", "LB + D-pad up",
         "D-pad up", "D-pad down", "D-pad left", "D-pad right", "D-pad left or right", "LB + left stick + B", "LB + A"},
        {"Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "Share", "Options", "R3", "left stick", "right stick",
         "D-pad", "L1 + D-pad up", "D-pad up", "D-pad down", "D-pad left", "D-pad right", "D-pad left or right",
         "L1 + left stick + Circle", "L1 + Cross"},
        {"B", "A", "Y", "X", "L", "R", "ZL", "ZR", "-", "+", "right stick click", "left stick", "right stick", "D-pad", "L + D-pad up",
         "D-pad up", "D-pad down", "D-pad left", "D-pad right", "D-pad left or right", "L + left stick + A", "L + B"},
    };
    return kNames[(int)brand][b];
}

// as padKey (os_sdl.cpp), padinput.h and padplay.cpp have them
Button padButton(InputAction action, int layout) {
    if (layout == 2) switch (action) {   // the original's, as Gui::cControllerConfigApp's pages name them
        case InputAction::Aim: return RightShoulder;   // (it locks on)
        case InputAction::Fire: return East;
        case InputAction::Throw: return ShoulderStickAttack;
        case InputAction::FlyKick: return ShoulderAndRun;
        case InputAction::PreviousWeapon: return DPadLeft;
        case InputAction::NextWeapon: return DPadRight;
        case InputAction::ScopeZoom: return LeftShoulder;
        case InputAction::Accelerate: return South;
        case InputAction::Brake: return West;
        case InputAction::Handbrake: return RightShoulder;
        case InputAction::Horn: return DPadDown;
        case InputAction::Radio: return DPadSides;
        case InputAction::Map: return Start;   // (the PDA has it)
        default: break;
    }
    const bool classic = layout == 1;
    switch (action) {
    case InputAction::Move: case InputAction::Steer: return LeftStick;
    case InputAction::Aim: return RightStick;
    case InputAction::Sprint: case InputAction::Confirm: case InputAction::SkipLine: return South;
    case InputAction::Fire: return classic ? East : RightTrigger;
    case InputAction::Throw: return classic ? West : LeftTrigger;
    case InputAction::FlyKick: return classic ? RightClick : West;
    case InputAction::EnterExit: return North;
    case InputAction::PreviousWeapon: return LeftShoulder;
    case InputAction::NextWeapon: return RightShoulder;
    case InputAction::WeaponWheel: case InputAction::Radio: return classic ? DPadDown : Back;
    case InputAction::Map: return classic ? Back : DPadDown;
    case InputAction::ScopeZoom: return RightClick;
    case InputAction::Accelerate: return classic ? South : RightTrigger;
    case InputAction::Brake: return classic ? West : LeftTrigger;
    case InputAction::Handbrake: return classic ? RightShoulder : South;
    case InputAction::Horn: return classic ? LeftShoulder : West;
    case InputAction::Pda: case InputAction::SkipScene: return Start;
    case InputAction::Back: return East;
    case InputAction::Navigate: return DPad;
    case InputAction::TouchHelpBox: return ShoulderAndUp;
    }
    return South;
}

std::string keyboardName(InputAction action, const PcSettings& s) {
    const auto key = [](int scancode) { return PcSettings::keyName(scancode); };
    switch (action) {
    case InputAction::Move: return "W A S D";
    case InputAction::Steer: return "A and D";
    case InputAction::Aim: return "the mouse";
    case InputAction::Sprint: return key(s.keySprint);
    case InputAction::Fire: return key(s.keyFire);
    case InputAction::Throw: return key(s.keyThrow);
    case InputAction::FlyKick: return "C";
    case InputAction::EnterExit: return key(s.keyEnterCar);
    case InputAction::PreviousWeapon: return "Q";
    case InputAction::NextWeapon: return "E";
    case InputAction::WeaponWheel: return key(s.keyWheel);
    case InputAction::Radio: return "Tab";
    case InputAction::ScopeZoom: return "Z";
    case InputAction::Accelerate: return "W";
    case InputAction::Brake: return "S";
    case InputAction::Handbrake: return "Space";
    case InputAction::Horn: return key(s.keyHorn);
    case InputAction::Pda: return key(s.keyPda);
    case InputAction::Map: return key(s.keyMap);
    case InputAction::Confirm: return "Enter";
    case InputAction::Back: case InputAction::SkipScene: return "Esc";
    case InputAction::Navigate: return "the arrow keys";
    case InputAction::SkipLine: return "Space";
    case InputAction::TouchHelpBox: return "T";   // (or a click on it)
    }
    return {};
}

const char* touchName(InputAction action) {
    switch (action) {
    case InputAction::Move: case InputAction::Steer: return "the virtual stick";
    case InputAction::Aim: case InputAction::Fire: return "the attack button";
    case InputAction::Sprint: return "the sprint button";
    case InputAction::Throw: return "the throw button";
    case InputAction::FlyKick: return "the kick button";
    case InputAction::EnterExit: return "the vehicle button";
    case InputAction::PreviousWeapon: case InputAction::NextWeapon: case InputAction::WeaponWheel: return "the weapon icon";
    case InputAction::ScopeZoom: return "the zoom button";
    case InputAction::Accelerate: return "the accelerate button";
    case InputAction::Brake: return "the brake button";
    case InputAction::Handbrake: return "the handbrake";
    case InputAction::Horn: return "the horn button";
    case InputAction::Radio: return "the radio";
    case InputAction::Pda: return "the PDA button";
    case InputAction::Map: return "the radar";
    case InputAction::Navigate: return "a swipe";
    case InputAction::TouchHelpBox: return "this box";
    case InputAction::Confirm: case InputAction::Back: case InputAction::SkipLine: case InputAction::SkipScene: return "a tap";
    }
    return "";
}
}   // namespace

std::string InputPrompt(InputAction action, const PcSettings& settings, const InputNames& names) {
    if (names.device == InputDevice::Touch) return touchName(action);
    if (names.device == InputDevice::Gamepad) return buttonName(padButton(action, names.layout), names.brand);
    return keyboardName(action, settings);
}

std::string InputPrompt(InputAction action, const PcSettings& settings) {
    InputNames names;
    names.layout = settings.controllerLayout;
    return InputPrompt(action, settings, names);
}
