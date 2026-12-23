// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// What a controller's presses do while playing, layout by layout (padinput.h has what is held). The original's are the
// layout 2; the other two layouts are a PC extra, and here are the actions they have no key for: the camera behind him
// (left stick pressed in), Modern's map and PSP Classic's weapon wheel and radio (D-pad down).
#include "game.h"
#include "padinput.h"
#include "radio.h"
#include "sound.h"
#include "weaponhud.h"
#include <SDL_scancode.h>
#include <cmath>

namespace {
int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }

// cHudWeaponSelect::ProcessGamepad's walk over the eight primary slots from the one in use: the next one that has a
// weapon, and in a vehicle one that can be used there (the slots 2 and 4)
int stepWeapon(const WeaponManager& m, int from, int step, bool inVehicle) {
    int slot = from;
    for (int n = 0;; ++n) {
        slot = step > 0 ? (((slot + 1) & 0xF8) ? 0 : slot + 1) : slot ? slot - 1 : 7;
        const Weapon* w = m.inSlot(slot);
        if (w && !m.locked && (!inVehicle || ((Weapons_Info(w->type).slot - 2) & 0xFD) == 0)) return slot;
        if (n > 6) return slot;
    }
}
}   // namespace

int Game::playKey(int k) const {   // a controller's keys keep their meaning when the keyboard's are bound to others
    if (Host_ActiveDevice() != InputDevice::Gamepad) return k;
    if (k == SDL_SCANCODE_F) return pcSettings.keyEnterCar;
    if (k == SDL_SCANCODE_TAB && playerCar < 0) return pcSettings.keyWheel;
    if (k == SDL_SCANCODE_M) return pcSettings.keyMap;
    return k;
}

// In layout 2 the shoulders and Back are the original's own buttons in play, read from the pad: the keys they stand for
// (padKey, for the menus and minigames) do nothing here
bool Game::padOwnsKey(int k) const {
    return pcSettings.controllerLayout == kPadOriginal && Host_ActiveDevice() == InputDevice::Gamepad &&
           (k == SDL_SCANCODE_Q || k == SDL_SCANCODE_E || k == SDL_SCANCODE_TAB || k == pcSettings.keyWheel);
}

// cIPhonePad::CheckForToggleWeaponSelect's half for a gamepad: Back or the D-pad's up, without the left shoulder, opens
// the wheel when it is let go, and closes it the same way. Runs on every tick, and from the wheel while that has the
// game paused.
// Not ported: the wheel in a vehicle (WeaponHud_SetWheel opens it on foot only)
void Game::padWheelButton() {
    const HostPad& pad = Host_Pad();
    const GamepadButtons buttons(GamepadWord(pad, playerCar >= 0));
    bool down = false;
    if (pcSettings.controllerLayout == kPadOriginal)
        down = (buttons.state(PadAction::WheelBack) || buttons.state(PadAction::WheelUp)) && !buttons.state(PadAction::ScopeZoom);
    else if (pcSettings.controllerLayout == kPadClassic) down = pad.connected && pad.down;   // PC extra
    if (down) { padWheelHeld_ = true; return; }
    if (!padWheelHeld_) return;
    padWheelHeld_ = false;
    if (playerCar < 0) WeaponHud_SetWheel(*this, !WeaponHud_WheelOpen());
    else if (pcSettings.controllerLayout == kPadClassic) radio.key(SDL_SCANCODE_TAB, *this);
}

// cHudWeaponSelect::ProcessGamepad with the wheel open: the left stick past 0.69 picks the weapon it points at, slot 0
// up and on clockwise. The seventh place is the thrown weapon's, which is not picked.
// Not ported: cHudWeaponSelect::ProcessGamepad's stations and siren on the shoulders (the wheel does not open in a
// vehicle), and its Y button, which ends a rampage, a replay or an odd job (the wheel has no such button)
void Game::padWheelStick() {
    const GamepadAxes axes(Host_Pad());
    if (!(std::fabs(axes.fx()) > 0.69f || std::fabs(axes.fy()) > 0.69f)) return;
    const float a = axes.leftStickAngle();
    int slot = 3;
    if (a > 337.5f || a < 22.5f) slot = 2;
    else if (a < 67.5f) slot = 1;
    else if (a < 112.5f) slot = 0;
    else if (a < 157.5f) slot = 7;
    else if (a < 202.5f) slot = 6;
    else if (a < 247.5f) slot = 5;
    else if (a < 292.5f) slot = 4;
    else if (a >= 337.5f) return;
    if (slot == 7 || slot == playerWeapons.cur) return;
    const Weapon* w = playerWeapons.inSlot(slot);
    if (w && w->ammoCount()) playerWeapons.setUse(w->type, false);
}

// Not ported: cPlayerOnFoot::HandleStrafe's change of target (the left shoulder with the D-pad's left or right while
// locked on: PlayerTargeting has the sensor's one target), and the dive on X (the player has no such move)
// Not ported: cPlayerInVehicle::Process's shooting and throwing from the seat (the port has neither yet)
void Game::padPlay(int16_t inputYaw) {
    const HostPad& pad = Host_Pad();
    const GamepadAxes axes(pad);
    const bool inVehicle = playerCar >= 0, wasMapDown = padMapHeld_;
    padButtons_.update(GamepadWord(pad, inVehicle));
    padMapHeld_ = pad.connected && pad.down;
    padBehind_ = 0;
    padStops_ = false;
    const bool playing = pad.connected && gameKeyboard() && !scriptedInput && !cutscene && !dumpsterApp.active() &&
                         !hotwiring.active() && !sinkingCar.active() && !player.dead && !arrested_ && !arrestGrabbed;
    if (!playing || pcSettings.controllerLayout != kPadOriginal) {
        padThrow_ = GamepadThrow{};
        padLock_ = GamepadLock{};
        targeting.lockOn = false;
    }
    if (!playing) { padWheelHeld_ = false; return; }
    padWheelButton();
    if (pcSettings.controllerLayout != kPadOriginal) {   // PC extra
        if (pad.lsClick) padBehind_ = 2;
        if (pcSettings.controllerLayout == kPadModern && padMapHeld_ && !wasMapDown) key(pcSettings.keyMap);
        return;
    }

    // cPlayerOnFoot::HandleStrafe and cPlayerInVehicle::Process: the left trigger puts the camera behind him (the
    // yoke's +0xC6), on foot not while he is locked on
    if (axes.lt > 0.15f && (inVehicle || !targeting.targeted)) padBehind_ = 2;

    WeaponManager& weapons = playerWeapons;
    const bool armed = !inVehicle && GamepadSecondaryArmed(padButtons_, axes, -1);
    const Weapon* thrown = weapons.inSlot(8);
    padThrow_.update(padButtons_, axes, armed, thrown && thrown->ammoCount());
    if (padThrow_.dirX || padThrow_.dirY) {   // cPda::ProcessTouchScreenVirtualCommand's fourth: along the camera's heading
        const int16_t a = (int16_t)(inputYaw + (int16_t)(atan2f((float)padThrow_.dirX, (float)padThrow_.dirY) * 10430.f));
        padThrowDir_[0] = fastsin(a);
        padThrowDir_[1] = fastsin(a + 0x4000);
    }
    // cControlWrapper::GetWalkAngle: no direction in the frame the attack button starts the charge
    padStops_ = armed && padButtons_.pressed(PadAction::Attack);

    if (!inVehicle) {
        // cPlayerOnFoot::HandlePlayerSpecialMeele: the left shoulder held and a press of the run button
        if (padButtons_.state(PadAction::ScopeZoom) && padButtons_.pressed(PadAction::Run)) flyKickPressed = true;
        if (scope.active && padButtons_.pressed(PadAction::ScopeZoom)) scope.zoomPressed = true;   // cIPhonePad::ProcessSniper
        padLock_.update(padButtons_, (bool)targeting.target, (bool)targeting.targeted && !targeting.lockOn, targeting.enabled);
        targeting.lockOn = padLock_.on;
    } else {
        padLock_ = GamepadLock{};
        targeting.lockOn = false;
        Vehicle& car = cars[playerCar];
        if (playerSeat == 0 && padButtons_.pressed(PadAction::Siren) && car.hasSiren()) car.siren = !car.siren;   // yoke +0xAC
    }

    // cHudWeaponSelect::ProcessGamepad with the wheel closed: the stations where there is a radio, else the weapons, when
    // the button is let go
    const bool next = padButtons_.released(PadAction::NextWeapon), previous = padButtons_.released(PadAction::PreviousWeapon);
    // cAudioManager::CarHasGotARadio: the type's first station is not 0x20
    const size_t info = inVehicle ? (size_t)cars[playerCar].infoId : vehicleInfos.size();
    if (info < vehicleInfos.size() && vehicleInfos[info].raw[0x8D] != 0x20) {
        if (next) radio.changeStation(1, *this);
        if (previous) radio.changeStation(-1, *this);
    } else if (!padButtons_.state(PadAction::NoWeaponSwitch)) {
        int slot = weapons.cur;
        for (const int step : {next ? 1 : 0, previous ? -1 : 0}) {
            if (!step) continue;
            slot = stepWeapon(weapons, slot, step, inVehicle);
            if (const Weapon* w = weapons.inSlot(slot)) weapons.setUse(w->type, false);
        }
    }
}
