// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The original's controller: what UpdateGamepad makes of the pad's buttons and axes, cPad's held / pressed / released
// words and cControlWrapper, which says which button each action is on. PcSettings::controllerLayout 2 ("Original") plays
// with it (padinput.h for what is held, padplay.cpp for what is pressed). It is the one configuration the original has:
// Gui::cControllerConfigApp only shows it, on three pages, and changes nothing.
//
// Not ported: cOSWGamepad::UpdateActiveConfig and cOSWGamepad::GetActiveConfigButton (nothing calls the first; the
// second gives the menus' button bits, the same 1 << n as here), cControlWrapper::DoubleTap (always false),
// cControlWrapper::SingleTap with cPad's tap windows, and cControlWrapper::GetSteering (nothing calls any of them)
// Not ported: the gamepad types 4 and 0xA, which swap some buttons (OS_GamepadIsConnected only ever gives the type 0)
// Not ported: UpdateGamepad's left stick as the D-pad in three of the PDA's apps, and the stick as their pointer (menus)
#pragma once
#include "os/os.h"
#include <cmath>
#include <cstdint>

// the bits of cPad's words
enum PadBit : uint16_t {
    kPadA = 0x1, kPadB = 0x2, kPadBack = 0x4, kPadStart = 0x8, kPadRight = 0x10, kPadLeft = 0x20, kPadUp = 0x40,
    kPadDown = 0x80, kPadR = 0x100, kPadL = 0x200, kPadX = 0x400, kPadY = 0x800,
};

// eActionButtons, by what the game's code asks each for
enum class PadAction : uint8_t {
    Run = 0, Attack = 4, EnterExit = 3, LockTarget = 0xA, NoWeaponSwitch = 0xC, Secondary = 8, ScopeZoom = 0xD,
    SpecialMelee = 0x12, Horn = 0x19, Accelerate = 0x1A, Brake = 0x1B, Handbrake = 0x1C, Siren = 0x1F, WheelBack = 0x25,
    WheelUp = 0x26, PreviousWeapon = 0x28, NextWeapon = 0x29,
};

// cControlWrapper::Mode: the button of each action (+4), the same for the modes 0 (a gamepad, set when one is first
// used) and 1. No button reaches 0x1000 and 0x2000. 0xFFFF is no button: State asks for all sixteen bits.
inline uint16_t PadActionBits(PadAction action) {
    switch (action) {
    case PadAction::Run: case PadAction::Accelerate: return kPadA;
    case PadAction::Attack: return kPadB;
    case PadAction::Brake: return kPadX;
    case PadAction::EnterExit: return kPadY;
    case PadAction::Secondary: case PadAction::ScopeZoom: return kPadL;
    case PadAction::LockTarget: case PadAction::NoWeaponSwitch: case PadAction::Handbrake: return kPadR;
    case PadAction::SpecialMelee: return 0x1000;
    case PadAction::Horn: case PadAction::Siren: return kPadDown;
    case PadAction::WheelBack: return kPadBack;
    case PadAction::WheelUp: return kPadUp;
    case PadAction::PreviousWeapon: return kPadLeft;
    case PadAction::NextWeapon: return kPadRight;
    }
    return 0xFFFF;
}

struct GamepadAxes {   // cOSWGamepad +0xC, +0x10 (the triggers) and +0x14, +0x18 (the left stick, 20.12, y down)
    float lt = 0, rt = 0;
    int32_t x = 0, y = 0;
    static int32_t fixed(float v) { return (int32_t)std::fma(4096.f, v, v < 0.f ? -0.5f : 0.5f); }
    explicit GamepadAxes(const HostPad& pad) {
        if (!pad.connected) return;
        lt = pad.lt; rt = pad.rt;
        x = fixed(pad.lx); y = fixed(-pad.ly);
    }
    float fx() const { return (float)x * 0x1p-12f; }
    float fy() const { return (float)y * 0x1p-12f; }
    bool pushed() const { return std::fabs(fx()) > 0.15f || std::fabs(fy()) > 0.15f; }
    // cOSWGamepad::GetLeftStickAngle: degrees, 0 to the right and 90 up
    float leftStickAngle() const {
        const float a = atan2f(fy(), fx()) * 180.f / 3.14159f;
        return a < 0.f ? -a : 360.f - a;
    }
};

// UpdateGamepad's word, as cIPhonePad::ManipulateOSWstate takes it. A trigger counts as a button from 0.88 on: the right
// one runs or accelerates, the left one is the handbrake.
inline uint16_t GamepadWord(const HostPad& pad, bool inVehicle) {
    if (!pad.connected) return 0;
    uint16_t w = 0;
    const auto add = [&](bool held, uint16_t bit) { if (held) w |= bit; };
    add(pad.start, kPadStart); add(pad.back, kPadBack);
    add(pad.a, kPadA); add(pad.b, kPadB); add(pad.x, kPadX); add(pad.y, kPadY);
    add(pad.rb, kPadR); add(pad.lb, kPadL);
    add(pad.left, kPadLeft); add(pad.up, kPadUp); add(pad.right, kPadRight); add(pad.down, kPadDown);
    add(pad.rt >= 0.88f, PadActionBits(inVehicle ? PadAction::Accelerate : PadAction::Run));
    add(pad.lt >= 0.88f && inVehicle, PadActionBits(PadAction::Handbrake));
    return w;   // (R with the D-pad's left or right adds the lock's button on foot, which is R itself)
}

// cPad's words (+0 held, +6 newly pressed, +0xA released) and cControlWrapper's questions about them
class GamepadButtons {
public:
    GamepadButtons() = default;
    explicit GamepadButtons(uint16_t word) : held_(word) {}   // (only what is held)
    void update(uint16_t word) {
        const uint16_t old = held_;
        held_ = word & 0x1FFF;
        pressed_ = held_ & ~old;
        released_ = old & ~held_;
    }
    bool state(PadAction a) const { const uint16_t b = PadActionBits(a); return (b & ~held_) == 0; }   // cControlWrapper::State
    bool pressed(PadAction a) const { return (pressed_ & PadActionBits(a)) && state(a); }              // cControlWrapper::Pressed
    bool released(PadAction a) const {                                                                 // cControlWrapper::Released
        const uint16_t b = PadActionBits(a);
        return (released_ & b) && !(held_ & b);
    }
private:
    uint16_t held_ = 0, pressed_ = 0, released_ = 0;
};

// cPad::PadAngle with a gamepad in use: the left stick in eight directions, clockwise from up, -1 for none. The D-pad
// does not move him.
inline int GamepadWalkAngle(const GamepadAxes& axes) {
    if (!axes.pushed()) return -1;
    const float a = axes.leftStickAngle();
    if (a > 337.5f || a < 22.5f) return 0x4000;
    if (a < 67.5f) return 0x2000;
    if (a < 112.5f) return 0;
    if (a < 157.5f) return 0xE000;
    if (a < 202.5f) return 0xC000;
    if (a < 247.5f) return 0xA000;
    if (a < 292.5f) return 0x7FFF;
    return a < 337.5f ? 0x6000 : -1;
}

// cIPhonePad::SecondaryArmed: the secondary button with the stick pushed, not in vehicle 6. vehicle: the id
// (cVehicle::VehicleID) of the one the player is in, -1 on foot.
inline bool GamepadSecondaryArmed(const GamepadButtons& buttons, const GamepadAxes& axes, int vehicle) {
    return vehicle != 6 && buttons.state(PadAction::Secondary) && axes.pushed();
}

// The throw on a gamepad (cIPhonePad::CheckSecondaryPressed's half for one, and what cIPhonePad::Process does with it):
// the secondary button and the stick aim, the attack button held charges, letting go of it throws.
struct GamepadThrow {
    bool armed = false;     // +0x632: aiming, the arc is drawn
    bool thrown = false;    // +0x633: let go this frame, with `power`
    uint32_t power = 0x40;  // +0x638: 0..0x80
    int32_t dirX = 0, dirY = 0;   // +0x61C, +0x620: y up
    void update(const GamepadButtons& buttons, const GamepadAxes& axes, bool secondaryArmed, bool hasAmmo) {
        if (thrown) { thrown = false; power = 0x40; }   // (cIPhonePad::Process, once it is thrown)
        if (!secondaryArmed) { armed = charging_ = false; frames_ = 0; return; }
        if (hasAmmo) armed = true;
        const bool attack = buttons.state(PadAction::Attack);
        if (attack) charging_ = true;
        if (armed) {
            if (charging_ && !attack) {
                charging_ = armed = false;
                thrown = true;
                frames_ = 0;
                return;
            }
            power = frames_ + power < 0x80u ? frames_ + power : 0x80u;
            if (axes.pushed()) { dirX = axes.x; dirY = -axes.y; }
        }
        frames_ = charging_ ? frames_ + 1 : 0;
    }
private:
    bool charging_ = false;   // byte_105C7E1
    uint32_t frames_ = 0;     // dword_105C7E4
};

// cPlayerOnFoot::HandleStrafe's lock button: a press locks on to the sensor's target, another lets go, and so does
// releasing it once it was held for ten frames
struct GamepadLock {
    bool on = false;
    void update(const GamepadButtons& buttons, bool hasTarget, bool firingLocked, bool mayLock) {
        const bool pressed = buttons.pressed(PadAction::LockTarget);
        if (!on) {
            held_ = 0;
            on = pressed && hasTarget && !firingLocked && mayLock;
            return;
        }
        bool keep = !pressed && hasTarget;
        if (buttons.state(PadAction::LockTarget)) { if (held_ <= 9) ++held_; }
        else if (held_ == 0xA) keep = false;
        on = keep;
    }
private:
    uint8_t held_ = 0;   // +0x50
};
