// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// PC extra: a game controller (Host_Pad) on top of the keyboard controls. The keyboard wins where both give a value.
// Supports Modern Xbox/PS (layout 0), PSP Classic Xbox/PS (layout 1) and the original's own controls (layout 2):
//   Layout 0 (Modern):
//     On foot: left stick moves (a light push walks), A sprints, RT fires, LT throws, X is the flying kick.
//     Driving: RT accelerates, LT brakes/reverses, left stick steers, A handbrake, X horn.
//   Layout 1 (PSP Classic):
//     On foot: left stick moves (a light push walks), A (Cross) sprints, B (Circle) / RT fires, X (Square) / LT throws,
//       the right stick pressed in is the flying kick.
//     Driving: A (Cross) / RT accelerates, X (Square) / LT brakes/reverses, RB (R1) handbrake, LB (L1) horn.
//   Layout 2 (Original): controlwrapper.h.
//     On foot: left stick moves in eight directions, A / RT run, B attacks, LB with the stick aims a throw and B
//     throws it, RB locks on, LT turns the camera behind him, D-pad left / right switch weapons.
//     Driving: left stick steers, A / RT accelerate, X brakes/reverses, RB / LT handbrake, D-pad down horn and siren,
//     D-pad left / right change the station.
#pragma once
#include "controlwrapper.h"
#include "vehicle.h"
#include "os/os.h"
#include <cmath>
#include <cstdint>

enum PadLayout { kPadModern = 0, kPadClassic = 1, kPadOriginal = 2, kPadLayouts = 3 };   // PcSettings::controllerLayout

// angle: the original's walk angle (GamepadWalkAngle) when the stick gave the direction in its layout, else left alone
inline void PadInput_OnFoot(const HostPad& pad, float& mx, float& my, bool& walk, bool& sprint, int layout = 0,
                            int* angle = nullptr) {
    if (!pad.connected) return;
    if (layout == kPadOriginal) {
        const int a = GamepadWalkAngle(GamepadAxes(pad));
        if (mx == 0 && my == 0 && a != -1) {
            mx = std::sin((float)a * 9.587378e-05f);
            my = std::cos((float)a * 9.587378e-05f);
            if (angle) *angle = a;
        }
        sprint = sprint || GamepadButtons(GamepadWord(pad, false)).state(PadAction::Run);
        return;
    }
    if (mx == 0 && my == 0 && (pad.lx != 0 || pad.ly != 0)) {
        mx = pad.lx;
        my = pad.ly;
        walk = walk || std::sqrt(pad.lx * pad.lx + pad.ly * pad.ly) < 0.5f;
    }
    sprint = sprint || pad.a;
}

// vehicle: as in PadInput_TouchesHud (the fire engine's water is the attack button too)
inline void PadInput_Weapons(const HostPad& pad, bool& fire, bool& throwing, int layout = 0, int vehicle = -1) {
    if (!pad.connected) return;
    if (layout == kPadOriginal) {   // (its throw is GamepadThrow's; while that is aimed the button does not attack)
        const GamepadButtons buttons(GamepadWord(pad, false));
        fire = fire || (buttons.state(PadAction::Attack) && !GamepadSecondaryArmed(buttons, GamepadAxes(pad), vehicle));
        return;
    }
    if (layout == 1) {
        fire = fire || pad.b || pad.rt > 0.5f;
        throwing = throwing || pad.x || pad.lt > 0.5f;
        return;
    }
    fire = fire || pad.rt > 0.5f;
    throwing = throwing || pad.lt > 0.5f;
}

// cDynamicHudLayout::PerfomTouchScreenCheck's gamepad half: the actions 0xD and 0x26 held together (cControlWrapper::
// Mode: the left shoulder, 0x200, and the D-pad's up, 0x40) touch the box that is up, but not from the vehicles 8 and
// 0xD. vehicle: the id (cVehicle::VehicleID) of the one the player is in, -1 on foot.
// Not ported: the left stick pushed up in place of the D-pad, for the gamepad types 4 and 0xA (OS_GamepadIsConnected
// only ever gives the type 0)
// Not ported: UpdateKeyboard's keys for the two (nothing in the original's library passes it a keyboard's keys)
inline bool PadInput_TouchesHud(const HostPad& pad, int vehicle) {
    return pad.connected && pad.lb && pad.up && vehicle != 8 && vehicle != 0xD;
}

// cPlayer::FillInDrivingYoke's controls for a car or a bike, from a gamepad in layout 2
// Not ported: the yoke's +0x40, +0x44 and +0x48 (steering on the spot and the other vehicle types' own axes), and its
// +0x8C / +0x8D, a bike's lean on the stick's up and down (Vehicle::Controls has none of them)
inline void PadInput_Driving(const HostPad& pad, Vehicle::Controls& dc, bool& horn, int layout = 0) {
    if (!pad.connected) return;
    if (layout == kPadOriginal) {
        const GamepadButtons buttons(GamepadWord(pad, true));
        const GamepadAxes axes(pad);
        const bool gas = buttons.state(PadAction::Accelerate), brake = buttons.state(PadAction::Brake);
        if (dc.throttle == 0 && !dc.burnout) {
            if (gas != brake) dc.throttle = gas ? 0x1000 : -0x1000;
            dc.burnout = gas && brake;   // gBurnoutButton
        }
        if (dc.steer == 0) dc.steer = axes.fx() < -0.15f ? -0x1000 : axes.fx() > 0.15f ? 0x1000 : 0;
        dc.handbrake = dc.handbrake || buttons.state(PadAction::Handbrake);
        horn = horn || buttons.state(PadAction::Horn);
        return;
    }
    if (layout == 1) {
        if (dc.throttle == 0) {
            if (pad.a || pad.rt > 0.f) dc.throttle = pad.a ? 0x1000 : (int32_t)(pad.rt * 0x1000);
            if (pad.x || pad.lt > 0.f) {
                const int32_t br = pad.x ? 0x1000 : (int32_t)(pad.lt * 0x1000);
                if (dc.throttle > 0 && br > 0) dc.burnout = true;
                else if (dc.throttle == 0) dc.throttle = -br;
            }
        }
        if (dc.steer == 0 && pad.lx != 0) dc.steer = (int32_t)(pad.lx * 0x1000);
        dc.handbrake = dc.handbrake || pad.rb;
        horn = horn || pad.lb;
        return;
    }
    if (dc.throttle == 0 && (pad.rt > 0 || pad.lt > 0))
        dc.throttle = pad.rt >= pad.lt ? (int32_t)(pad.rt * 0x1000) : -(int32_t)(pad.lt * 0x1000);
    if (dc.steer == 0 && pad.lx != 0) dc.steer = (int32_t)(pad.lx * 0x1000);
    dc.handbrake = dc.handbrake || pad.a;
    horn = horn || pad.x;
}
