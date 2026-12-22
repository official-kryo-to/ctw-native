// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// PC extra: a game controller (Host_Pad) on top of the keyboard controls. The keyboard wins where both give a value.
// Supports Modern Xbox/PS (layout 0) and PSP Classic Xbox/PS (layout 1):
//   Layout 0 (Modern):
//     On foot: left stick moves (a light push walks), A sprints, RT fires, LT throws.
//     Driving: RT accelerates, LT brakes/reverses, left stick steers, A handbrake, X horn.
//   Layout 1 (PSP Classic):
//     On foot: left stick moves (a light push walks), A (Cross) sprints, B (Circle) / RT fires, X (Square) / LT throws.
//     Driving: A (Cross) / RT accelerates, X (Square) / LT brakes/reverses, RB (R1) handbrake, LB (L1) horn.
#pragma once
#include "vehicle.h"
#include "os/os.h"
#include <cmath>
#include <cstdint>

inline void PadInput_OnFoot(const HostPad& pad, float& mx, float& my, bool& walk, bool& sprint, int layout = 0) {
    (void)layout;
    if (!pad.connected) return;
    if (mx == 0 && my == 0 && (pad.lx != 0 || pad.ly != 0)) {
        mx = pad.lx;
        my = pad.ly;
        walk = walk || std::sqrt(pad.lx * pad.lx + pad.ly * pad.ly) < 0.5f;
    }
    sprint = sprint || pad.a;
}

inline void PadInput_Weapons(const HostPad& pad, bool& fire, bool& throwing, int layout = 0) {
    if (!pad.connected) return;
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

inline void PadInput_Driving(const HostPad& pad, Vehicle::Controls& dc, bool& horn, int layout = 0) {
    if (!pad.connected) return;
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
