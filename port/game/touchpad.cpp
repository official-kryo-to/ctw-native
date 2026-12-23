// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "touchpad.h"
#include "fixedmath.h"
#include "game.h"
#include "gfx/spriteset.h"
#include "hud.h"
#include "os/datafile.h"
#include "os/os.h"
#include "pedyoke.h"
#include "plugins.h"
#include "radar.h"
#include "sound.h"
#include "weaponhud.h"
#include "weapons.h"
#include <glad/gl.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
using Touch = TouchScreen::Touch;

// Sprites of SS_AlwaysLoaded
enum { kPedalSprite = 3, kBrakeSprite = 6, kGlowSprite = 7, kThumbSprite = 0x1E, kStickSprite = 0x1F, kFlyKickSprite = 0x20,
       kWaterSprite = 0x34, kHomeSprite = 0x4D, kDoorSprite = 0x50, kLeftSprite = 0x51, kPauseGlowSprite = 0x68,
       kRightSprite = 0x73, kPauseSprite = 0x77, kZoomInSprite = 0x7F, kZoomOutSprite = 0x80 };

constexpr int kRunDistance2 = 0x129A;   // 69 units, squared: the stick's edge

bool inside(const int16_t at[2], int x, int y, int w, int h) {
    return (uint32_t)(at[0] - x) < (uint32_t)w && (uint32_t)(at[1] - y) < (uint32_t)h;
}

Touch* take(Touch& t, int owner, int f2C) {
    t.owner = owner;
    if (t.f2C == 0) t.f2C = f2C;
    return &t;
}

// cTouchScreen::tsIsRectPressed, tsIsRectRawOn and tsIsRectReleased: the first touch that came down this frame in the
// rectangle, that is in it, or that was let go in it, and that no other owner holds
Touch* rectPressed(TouchScreen& s, int x, int y, int w, int h, int owner, int f2C) {
    for (Touch& t : s.touches)
        if (t.down && !t.wasDown && inside(t.start, x, y, w, h) && (!t.owner || t.owner == owner)) return take(t, owner, f2C);
    return nullptr;
}
Touch* rectRawOn(TouchScreen& s, int x, int y, int w, int h, int owner, int f2C) {
    for (Touch& t : s.touches)
        if (t.down && inside(t.cur, x, y, w, h) && (!t.owner || t.owner == owner)) return take(t, owner, f2C);
    return nullptr;
}
Touch* rectReleased(TouchScreen& s, int x, int y, int w, int h, int owner, int f2C) {
    for (Touch& t : s.touches)
        if (!t.down && t.wasDown && inside(t.pos, x, y, w, h) && (!t.owner || t.owner == owner)) return take(t, owner, f2C);
    return nullptr;
}

// the weapons the secondary button sets off with a tap: the mine, the detonator, and 0x18 while it counts its ammo
bool tapped(const Weapon* w) { return w && (w->type == 0x17 || w->type == 0x19 || (w->type == 0x18 && w->ammoCount() != -1)); }

const Weapon* secondaryOf(const Game& g) {
    const WeaponManager& m = g.playerWeapons;
    return m.secondary >= 8 ? m.inSlot(m.secondary) : nullptr;
}

int32_t buttonScale(float size) { return (int32_t)(size / 42.f * 0.8f * 4096.f + 0.5f); }
}   // namespace

// The buttons' places: a byte, then twenty of an action, x and y, and a size the game sets itself.
// Not ported: the phone's size of 72.9 (IsAPhone) and iOS's notch (HasIOSNotch)
bool TouchPad::load(const std::string& dataDir) {
    ready_ = false;
    std::vector<uint8_t> file;
    if (!Data_ReadAll(dataDir + "/buttonconfig", file) || file.size() < 1 + 0xF0) return false;
    for (int i = 0; i < 20; ++i) {
        const uint8_t* p = &file[1 + (size_t)i * 12];
        int16_t at[2];
        std::memcpy(&file_[i].id, p, 4);
        std::memcpy(at, p + 4, 4);
        file_[i].x = at[0];
        file_[i].y = at[1];
    }
    screenW_ = screenH_ = 0;
    return ready_ = true;
}

void TouchPad::configure(int W, int H) {   // cIPhonePad::LoadInitialButtons
    screenW_ = W;
    screenH_ = H;
    const int32_t wide = (int32_t)(((uint32_t)W * 3u << 8) / (uint32_t)std::max(H, 1));
    extra_ = (wide - 0x400 < 0 ? wide - 0x3FF : wide - 0x400) >> 1;
    std::copy(file_, file_ + 20, config_);
    config_[15].x -= 0x19;
    config_[15].y -= 0x19;
    config_[4].y -= 0x19;
    config_[3].y -= 0x32;
    config_[17].y -= 0x19;
    for (Config& c : config_) {
        c.x += c.x >= 0x201 ? extra_ : -extra_;
        c.size = 60.75f;
    }
    config_[11].size = 150.f;
    config_[0].size = 104.f;
    const int y3 = config_[3].y, y4 = config_[4].y, y9 = config_[9].y;
    config_[9].y = y3;
    config_[5].y = y4;
    config_[6].y = y9;
    config_[3].y = y4;
    config_[4].y = y9;
    config_[18] = config_[9];
    config_[19] = config_[15];
    zone_[0] = -extra_;
    zone_[1] = 0x100;
    zone_[2] = zone_[0] + extra_ + 0x200;
    zone_[3] = zone_[1] + 0x200;
}

void TouchPad::init(Button& b, int sprite, int config) {   // cIPhoneButton::Init
    const Config& c = config_[config];
    b.sprite = Sprite{sprite, c.x, c.y, b.alphaScale * 0.25f, 0x1000};
    b.hudAlpha = true;   // (mode 5, the menus', leaves it off)
    b.touch = nullptr;
    b.half = (int)c.size;
    b.sprite.scale = buttonScale((float)b.half);
    b.enabled = true;
    b.idle = 0.5f;
    b.on = 0.9f;
    b.fade = 0.1f;
    b.press = 0.4f;
}

void TouchPad::initGlow(Button& b, int dx, int dy, int sprite) {   // cIPhoneButton::InitGlow
    b.glowAt[0] = (int16_t)dx;
    b.glowAt[1] = (int16_t)dy;
    b.glow = Sprite{sprite, b.sprite.x + dx, b.sprite.y + dy, 0.f, 0x1000};
}

void TouchPad::remove(Button& b) {   // cIPhoneButton::Delete
    b.sprite = b.glow = Sprite{};
    b.state = 0;
    b.touch = nullptr;
}

void TouchPad::setPos(Button& b, int x, int y) {
    b.sprite.x = x;
    b.sprite.y = y;
    b.glow.x = x + b.glowAt[0];
    b.glow.y = y + b.glowAt[1];
}

void TouchPad::flashButton(int button, int times) {
    if (button == kAccelerate && mode_ == 1) return;   // (the dive's, which the port has not)
    buttons_[button].flash = (uint16_t)(times * 30);
    buttons_[button].flashing = buttons_[button].flashUp = true;
}

bool TouchPad::enableButton(int button, bool on) {
    const bool was = buttons_[button].enabled;
    buttons_[button].enabled = on;
    return was;
}

void TouchPad::processButton(Button& b, float idle) {   // cIPhoneButton::Process
    b.state = 0;
    if (b.hudAlpha) {
        b.idle = b.flashing ? 0.5f : idle;
        b.on = 1.f;
    }
    if (b.flash) --b.flash;
    Sprite& s = b.sprite;
    if (s.id >= 0) {
        Touch* const had = b.touch;
        if (!b.enabled && !b.always) {
            if (s.alpha != 0.f) {
                const float diff = 0.f - s.alpha, next = s.alpha + diff * b.fade;
                s.alpha = std::fabs(diff) > 0.01f ? next : 0.f;
            }
        } else {
            int x = b.box[0], y = b.box[1], w = b.box[2], h = b.box[3];
            if (!b.fixedBox) { x = s.x - b.half; y = s.y - b.half; w = h = b.half * 2; }
            if (!b.latched) {
                b.pressed = rectPressed(screen_, x, y, w, h, b.priority, id(b)) != nullptr;
                b.latched = b.needPress ? b.pressed : true;
            }
            Touch* on = nullptr;
            if (b.latched) on = b.wholeTouch ? screen_.isRectOn(x, y, w, h, b.priority, id(b))
                                             : rectRawOn(screen_, x, y, w, h, b.priority, id(b));
            b.touch = on;
            if (on) {
                b.wasOn = true;
                ++b.held;
                b.state |= 1;
                if (b.longHold && (int16_t)b.held >= b.longHold) b.state |= 9;
            } else {
                b.pressed = b.latched = false;
                b.held = 0;
                if (b.anywhere && had) { x = -extra_; y = 0; w = 0x400 + 2 * extra_; h = 0x300; }
                b.touch = rectReleased(screen_, x, y, w, h, b.priority, id(b));
                if (b.touch) {
                    if (screen_.released && screen_.clicks == 3) b.state |= 0x1000;   // cTouchScreen::TrebleClicked
                    if (screen_.doubleClicked()) b.state |= 6;
                    else b.state |= b.touch->tap ? 0x2002 : 2;
                } else if (had && b.wasOn && b.tellLost) {
                    b.state |= 0x4000;
                }
                b.wasOn = false;
            }
            float target = b.enabled ? b.idle : 0.f, rate;
            if (b.state & 1) {
                rate = b.press;
                target = b.on;
                b.flash = 0;
            } else if (b.flashing) {
                float grown = std::clamp((s.alpha - b.idle) / (1.f - b.idle), 0.f, 1.f);
                target = b.idle;
                rate = 0.25f;
                if (b.flashUp) { target = 1.f; rate = b.idle; }
                else if (!b.flash) { grown = 0.f; b.flashing = false; }
                s.scale = (int32_t)(((float)b.half / 42.f * 0.8f + grown * 0.25f) * 4096.f);
            } else {
                rate = b.fade;
            }
            if (s.alpha != target) {
                const float diff = target - s.alpha, next = s.alpha + diff * rate;
                s.alpha = std::fabs(diff) > 0.01f ? next : target;
            }
            if (b.flashing) {
                if (b.flashUp) { if (s.alpha == 1.f) b.flashUp = false; }
                else if (s.alpha == b.idle) b.flashUp = true;
            }
        }
        s.alpha *= b.alphaScale;
    }
    if (b.glow.id >= 0) {
        if (!b.enabled || b.alphaScale == 0.f || b.on == 0.f) b.glow.alpha = 0.f;
        else b.glow.alpha = b.state & 1 ? 1.f : std::max(0.f, b.glow.alpha - 0.1f);
    }
}

void TouchPad::clearButtons() {   // cIPhonePad::ClearButtons
    for (Button& b : buttons_) remove(b);
    thumb_ = Sprite{};
    ammo_.clear();
}

void TouchPad::leave() {   // cIPhonePad::Process while a menu or an app is up
    aiming_ = released_ = false;
    secondary_ = nullptr;
    if (!away_) clearButtons();
    away_ = true;
    icons_ = 3;
    mode_ = 0;
    burnout_ = lastHandbrake_ = pressedOther_ = false;
}

void TouchPad::setupAccelerateBrakeButtons(bool inCar) {
    if (inCar) {
        init(buttons_[kAccelerate], kPedalSprite, 4);
        initGlow(buttons_[kAccelerate], -30, -30, kGlowSprite);
    } else {   // (the dive's)
        remove(buttons_[kAccelerate]);
        buttons_[kAccelerate].flashing = false;
    }
    init(buttons_[kBrake], inCar ? kBrakeSprite : kFlyKickSprite, inCar ? 3 : 5);
    initGlow(buttons_[kBrake], -30, -30, kGlowSprite);
    buttons_[kAccelerate].wholeTouch = buttons_[kBrake].wholeTouch = inCar;
}

void TouchPad::setGeneral(Game& g, bool inCar) {   // cIPhonePad::SetGeneral
    Button* b = buttons_;
    if (b[kWeapon].sprite.id >= 0) {
        const Sprite glow = b[kWeapon].glow;
        init(b[kWeapon], b[kWeapon].sprite.id, inCar ? 0x13 : 0xF);
        b[kWeapon].glow = glow;
    }
    init(b[kEnterExit], kDoorSprite, inCar ? 0x12 : 9);
    initGlow(b[kEnterExit], -30, -30, kGlowSprite);
    if (!inCar) b[kEnterExit].enabled = false;
    init(b[kPause], kPauseSprite, 0xE);
    initGlow(b[kPause], -17, -11, kPauseGlowSprite);
    b[kWeapon].anywhere = true;
    b[kSecondary].needPress = b[kSecondary].wholeTouch = b[kSecondary].anywhere = true;
    b[kSecondary].priority = 1;
    uint32_t settings;
    std::memcpy(&settings, g.saveGame.codeSection() + 0xC, sizeof settings);
    const bool arrows = settings >> 0x1B & 1;   // the settings' steering buttons
    if (arrows) {
        init(b[kLeft], kLeftSprite, 7);
        initGlow(b[kLeft], -30, -30, kGlowSprite);
        init(b[kRight], kRightSprite, 8);
        initGlow(b[kRight], -30, -30, kGlowSprite);
    }
    b[kStick].wholeTouch = true;
    if (arrows && inCar) {
        remove(b[kStick]);
        thumb_ = Sprite{};
    } else {
        b[kStick].priority = 2;
        init(b[kStick], kStickSprite, 0);
        b[kStick].fixedBox = true;
        b[kStick].box[0] = (int16_t)zone_[0];
        b[kStick].box[1] = (int16_t)zone_[1];
        b[kStick].box[2] = (int16_t)(zone_[2] - zone_[0]);
        b[kStick].box[3] = (int16_t)(zone_[3] - zone_[1]);
        if (thumb_.id < 0) thumb_ = Sprite{kThumbSprite, config_[0].x, config_[0].y, 0.f, 0x1000};
    }
    b[kLeft].enabled = b[kRight].enabled = inCar;
    if (!inCar) b[kLeft].sprite.alpha = b[kRight].sprite.alpha = 0.f;
    setupAccelerateBrakeButtons(inCar);
    if (inCar) {   // PC extra: the horn, where the weapon's button is on foot; the picture is the glow's
        Button& horn = b[kHorn];
        init(horn, kGlowSprite, 0x13);
        horn.fixedBox = true;
        horn.box[0] = (int16_t)(horn.sprite.x - horn.half);
        horn.box[1] = (int16_t)(horn.sprite.y - horn.half);
        horn.box[2] = horn.box[3] = (int16_t)(horn.half * 2);
        horn.sprite.scale = 0x1000;
        setPos(horn, horn.sprite.x - 30, horn.sprite.y - 30);
    } else {
        remove(b[kHorn]);
    }
    updateWeaponSprite(g);
}

void TouchPad::updateMode(Game& g) {   // cIPhonePad::UpdateMode
    const Weapon* w = g.playerWeapons.current();
    const bool inCar = g.playerCar >= 0;
    if (w && w->type == 0x12 && !inCar) {   // (the port's scope is up on foot only)
        if (mode_ == 4) return;
        mode_ = 4;
        for (int i : {kStick, kEnterExit, kBrake, kAccelerate, kHorn}) remove(buttons_[i]);
        thumb_ = Sprite{};
        init(buttons_[kPause], kPauseSprite, 0xE);
        initGlow(buttons_[kPause], -17, -11, kPauseGlowSprite);
        setPos(buttons_[kWeapon], config_[15].x, config_[15].y);
        init(buttons_[kZoom], kZoomInSprite, 0x11);
        zoomed_ = g.scope.zoomed;
        if (zoomed_) buttons_[kZoom].sprite.id = kZoomOutSprite;
        return;
    }
    if (mode_ != 4) remove(buttons_[kZoom]);
    const int mode = inCar ? 2 : 1;
    if (mode_ == mode) return;
    mode_ = mode;
    setGeneral(g, inCar);
}

void TouchPad::updateWeaponSprite(Game& g) {   // cIPhonePad::UpdateWeaponSprite
    Button &weapon = buttons_[kWeapon], &second = buttons_[kSecondary];
    weapon.wholeTouch = true;
    if (g.playerCar >= 0) {
        remove(weapon);   // (for the drive-by, when a weapon of slot 2 or 4 is out)
        if (!special_) {
            icons_ = 3;
            remove(second);
        } else if (icons_ == 3) {   // cIPhonePad::LoadWeaponIconAux(1), the fire truck's
            icons_ = 1;
            init(second, kWaterSprite, 0x13);
            initGlow(second, -30, -30, kGlowSprite);
            remove(buttons_[kHorn]);
        }
        buttons_[kBrake].enabled = buttons_[kAccelerate].enabled = true;
        return;
    }
    icons_ = 3;
    const Weapon *current = g.playerWeapons.current(), *secondary = secondaryOf(g);
    const Weapon* shown = secondary && (aiming_ || secondary->type == 0x19) ? secondary : current;
    const int icon = shown ? WeaponHud_SmallIcon(shown->type) : -1;
    if (icon != -1 && weapon.sprite.id != icon) {
        init(weapon, icon, 0xF);
        initGlow(weapon, -30, -30, kGlowSprite);
    }
    if (secondary && secondary->type) {
        second.enabled = true;
        const int its = WeaponHud_SmallIcon(secondary->type);
        if (its != -1 && second.sprite.id != its) {
            init(second, its, 0xB);
            second.glow = Sprite{};
            second.hudAlpha = false;
            second.sprite.alpha = second.idle = second.on = 0.f;
        }
    } else {
        second.enabled = false;
    }
    const bool can = !g.player.inWater;
    buttons_[kBrake].enabled = buttons_[kAccelerate].enabled = weapon.enabled = can;
    if (second.on == 0.f && second.sprite.id >= 0) {   // round the player
        const float at[3] = {g.player.pos[0] / 4096.f, g.player.pos[1] / 4096.f, g.player.pos[2] / 4096.f};
        float px[2];
        if (g.worldToScreen(at, screenW_, screenH_, px)) {
            int x = (int)px[0], y = (int)px[1];
            TransformTouch(-1, screenW_, screenH_, x, y);
            setPos(second, x, y);
        }
    }
}

void TouchPad::updateAmmo(Game& g) {   // cIPhonePad::UpdatePrimaryAmmo, or UpdateSecondaryAmmo while a throw is aimed
    ammo_.clear();
    if (g.playerCar >= 0) return;
    const Weapon *w = g.playerWeapons.current(), *secondary = secondaryOf(g);
    if (aiming_) {
        if (!secondary) return;
        const int ammo = secondary->ammoCount();
        if (ammo >= 1) ammo_ = Hud_Utf8To16(std::to_string(ammo));
        else if (ammo == -1 && Weapons_Info(secondary->type).maxAmmo >= 1) ammo_ = g.mainText(0x104);
        return;
    }
    if (!w || (secondary && secondary->type == 0x19)) return;
    const int ammo = w->type == 0x13 ? w->tazer.charge : w->ammoCount(), clip = w->ammoInClip();
    if (ammo == -1) {
        if (Weapons_Info(w->type).maxAmmo >= 1) ammo_ = g.mainText(0x104);
    } else if ((uint8_t)Weapons_Info(w->type).clip) {
        ammo_ = Hud_Utf8To16(std::to_string(clip) + "/" + std::to_string(ammo - clip));
    } else {
        ammo_ = Hud_Utf8To16(std::to_string(ammo - clip));
    }
}

void TouchPad::enableVirtualStick() {   // cIPhonePad::EnableVirtualStick
    Button& b = buttons_[kStick];
    if (b.touch) return;
    for (Touch& t : screen_.touches) {
        if (!t.active || zone_[0] > t.start[0] || zone_[2] <= t.start[0] || zone_[1] > t.start[1] || zone_[3] <= t.start[1])
            continue;
        const int left = (int)(config_[0].size * 0.94f + (float)-extra_), low = (int)(768.f - config_[0].size * 0.94f);
        setPos(b, std::max(left, (int)t.start[0]), std::min(low, (int)t.start[1]));
        b.touch = &t;
        b.enabled = true;
        return;
    }
    thumb_.alpha = 0.f;
    b.enabled = false;
}

int TouchPad::processVirtualStick(bool inCar) {   // cIPhonePad::ProcessVirtualStick: the direction's eighth, or -1
    Button& b = buttons_[kStick];
    b.hudAlpha = false;
    b.idle = 0.f;
    b.on = 1.f;
    if (b.state & 4) {
        aiming_ = released_ = false;
        secondary_ = nullptr;
    }
    b.sprite.scale = 0x1000;
    if (!(b.state & 1)) return -1;
    const Touch& t = *b.touch;
    const int cx = std::max((int)(config_[0].size * 0.94f + (float)-extra_), (int)t.start[0]);
    const int cy = std::min((int)(768.f - config_[0].size * 0.94f), (int)t.start[1]);
    int dx = t.pos[0] - cx, dy = inCar ? 0 : cy - t.pos[1];
    const int dead = inCar ? 0x14 : 0xA, d2 = dx * dx + dy * dy;
    int direction = -1;
    if (d2 > dead * dead) {
        int16_t angle = padAngle(dx, dy);
        if ((uint16_t)angle == 0xFFFF) angle = 0;
        direction = (uint16_t)(angle + 0x1000) >> 13;
        if (!inCar && d2 >= kRunDistance2) out_.run = true;
    }
    if (d2 >= kRunDistance2) {   // held at the edge
        const int32_t len = (int32_t)(uint32_t)std::sqrt((double)((int64_t)d2 << 24));
        dx = (int)(((int64_t)(int32_t)(((int64_t)dx * (1LL << 44) / len) >> 20) * 0x45) >> 12);
        dy = (int)(((int64_t)(int32_t)(((int64_t)dy * (1LL << 44) / len) >> 20) * 0x45) >> 12);
    }
    thumb_.x = cx + dx;
    thumb_.y = cy - dy;
    thumb_.alpha = 1.f;
    return direction;
}

// cIPhonePad::Process' pedals: one finger that slides from the accelerator to the brake (or a second one) pulls the
// handbrake, which holds while the brake is down; from the brake to the accelerator it is the burnout (gBurnoutButton),
// below 2 units a second, which holds while the accelerator is down.
void TouchPad::processHandbrake(const Game& g) {
    Touch *gas = buttons_[kAccelerate].touch, *brake = buttons_[kBrake].touch;
    const bool both = gas && brake, slid = both && gas->f2C == id(buttons_[kAccelerate]);
    bool pull = false;
    if (lastHandbrake_) {
        pull = brake && !gas;
    } else if (slid) {
        gas->f2C = 0;
        gas->start[0] = gas->cur[0];
        gas->start[1] = gas->cur[1];
        pull = true;
    }
    if (pull) {
        out_.handbrake = true;
        out_.brake = false;
    }
    const bool held = burnout_ && (buttons_[kAccelerate].state & 1);
    if (!both || slid) {
        burnout_ = held;
    } else {
        brake->f2C = 0;
        brake->start[0] = brake->cur[0];
        brake->start[1] = brake->cur[1];
        burnout_ = held || g.cars[g.playerCar].speed() < 0x2000;
    }
    if (burnout_) out_.accelerate = false;
    out_.burnout = burnout_;
}

void TouchPad::calculatePower(int x, int y, int x0, int y0) {   // cIPhonePad::CalculatePower
    dir_[0] = (int32_t)((uint32_t)(x - x0) << 12);
    dir_[1] = (int32_t)((uint32_t)(y - y0) << 12);
    power_ = 0;
    if (std::abs(dir_[0]) < 0x8000 && std::abs(dir_[1]) < 0x8000) return;
    const uint32_t len = (uint32_t)std::sqrt((double)((int64_t)dir_[0] * dir_[0] + (int64_t)dir_[1] * dir_[1]));
    if ((int32_t)(len - 0x8000) <= 0) return;
    power_ = special_ ? (int32_t)(std::min((len - 0x8000) / 3, 0xF000u) >> 0xC)
                      : (int32_t)((uint64_t)std::min(len, 0x8C000u) * 0x1D41D42 >> 0x25);
    Normalise2(dir_);
    dir_[1] = -dir_[1];
}

bool TouchPad::secondaryOnPress(const Game& g) {   // cIPhonePad::SecondaryWeapon_OnPress
    if ((g.player.hidden && !special_) || g.player.inWater) return false;
    const Weapon* w = secondaryOf(g);
    if (!special_ && (!w || !w->type || !w->ammoCount())) return false;
    if (!tapped(w) && released_) return false;
    TheSound().playHud(0x145, 0x7F);
    aiming_ = true;
    power_ = tapped(w) ? 1 : 0;
    dir_[0] = dir_[1] = 0;
    return true;
}

void TouchPad::secondaryOnClick(const Game& g) {   // cIPhonePad::SecondaryWeapon_OnClick
    if (special_) { released_ = true; return; }
    if (g.player.hidden) return;
    const Weapon* w = secondaryOf(g);
    if (tapped(w)) {
        if (!w->ammoCount()) return;
        released_ = true;
        TheSound().playHud(0x145, 0x7F);
        power_ = 1;
        dir_[0] = dir_[1] = 0;
    } else {
        aiming_ = released_ = false;
        secondary_ = nullptr;
    }
}

// Not ported: cIPhonePad::CheckSecondaryPressed's throw with the stick (cPlayer +0x1E6) and a weapon that is not thrown
//   (WeaponIsNotThrow_HELPER), both for vehicles
void TouchPad::checkSecondaryPressed(Game& g, Button& b) {   // cIPhonePad::CheckSecondaryPressed
    if (!b.touch) return;
    const bool throwing = (b.state & 2) && secondary_ == &b && aiming_;
    if (b.state & 0x2000) { secondaryOnClick(g); return; }
    const Touch& t = *b.touch;
    if (b.state & 1) {
        if (b.held == 1 && !secondary_ && secondaryOnPress(g)) secondary_ = &b;
        if (aiming_) calculatePower(t.cur[0], t.cur[1], t.start[0], t.start[1]);
    } else if (throwing) {
        calculatePower(t.pos[0], t.pos[1], t.start[0], t.start[1]);
        released_ = true;
    }
}

void TouchPad::processSniper() {   // cIPhonePad::ProcessSniper: the drag moves the scope, and carries on for a while
    if (mode_ != 4) return;
    if ((screen_.dragStarted || screen_.count) && !scopeDrag_) {
        scopeSpeed_[0] = scopeSpeed_[1] = 0;   // Gui::cScrollMomentum::Stop
        scopeDrag_ = true;
        scopeStep_[0] = scopeStep_[1] = 0;
    }
    int32_t at[2] = {scopeLast_[0], scopeLast_[1]};   // LIB_PointerGetCoordinates: the first finger, in pixels
    for (const Finger& f : fingers_)
        if (f.sent && !f.dead) { at[0] = f.x << 12; at[1] = f.y << 12; break; }
    if (screen_.isBeingDragged() && scopeDrag_) {
        scopeStep_[0] = scopeLast_[0] - at[0];
        scopeStep_[1] = scopeLast_[1] - at[1];
        if (scopeStep_[0] | scopeStep_[1]) std::copy(scopeStep_, scopeStep_ + 2, scopeSpeed_);   // ApplyForce
    }
    bool any = false;
    for (const Touch& t : screen_.touches) any |= t.active;
    if (screen_.dragEnded() && scopeDrag_ && !any) std::copy(scopeStep_, scopeStep_ + 2, scopeSpeed_);
    if ((screen_.released && !any) || !screen_.count) scopeDrag_ = false;
    scopeLast_[0] = at[0];
    scopeLast_[1] = at[1];
    auto length = [&] {
        return (int32_t)(uint32_t)std::sqrt((double)((int64_t)scopeSpeed_[0] * scopeSpeed_[0] + (int64_t)scopeSpeed_[1] * scopeSpeed_[1]));
    };
    // Gui::cScrollMomentum::Process: three quarters a frame, until it is slower than a pixel
    if (length() < 0x1000) scopeSpeed_[0] = scopeSpeed_[1] = 0;
    else for (int32_t& v : scopeSpeed_) v = (int32_t)(((int64_t)v * 3) >> 2);
    if (const int32_t len = length()) {
        const int32_t k = (int32_t)(1024.f / (float)screenW_ * 4096.f + 0.5f);
        const float speed = (float)(int32_t)(((int64_t)k * (len / 14)) >> 12) / 4096.f;
        out_.scope[0] = (float)-scopeSpeed_[0] / (float)len * speed;
        out_.scope[1] = (float)scopeSpeed_[1] / (float)len * speed;
    }
    Button& zoom = buttons_[kZoom];
    if (zoom.held == 1 && (zoom.state & 1)) {
        zoomed_ = !zoomed_;
        zoom.sprite.id = zoomed_ ? kZoomOutSprite : kZoomInSprite;
        out_.zoom = true;
    }
    setPos(buttons_[kWeapon], config_[15].x, config_[15].y);
    if (zoom.sprite.id >= 0) zoom.sprite.scale = (int32_t)(config_[17].size / 42.f * 0.8f * 1.5f * 4096.f + 0.5f);
}

// The PDA's button in the corner (Gui::cTaskBar +0x788, 50 x 50) and the radar, which opens the map.
// Not ported: the radar's double click, which switches the GPS (Gui::cTaskBar::Process)
void TouchPad::processTaskBar(int W, int H) {
    for (const Touch& t : screen_.touches) {
        if (t.down || !t.wasDown || t.f2C) continue;   // let go this frame, and no button's
        if (inside(t.start, -extra_, 0, 50, 50) && inside(t.pos, -extra_, 0, 50, 50)) out_.home = true;
        const int half = RadarProjection::kSize / 2, x = RadarProjection::radarLeft(W, H) + half, y = RadarProjection::kTop + half;
        auto onRadar = [&](const int16_t at[2]) {
            const int dx = at[0] - x, dy = at[1] - y;
            return dx * dx + dy * dy <= half * half;
        };
        if (mode_ != 4 && onRadar(t.start) && onRadar(t.pos)) out_.map = true;
    }
}

bool TouchPad::over(int px, int py) const {   // PC extra: a pixel on a button that shows
    if (screenH_ <= 0) return false;
    TransformTouch(-1, screenW_, screenH_, px, py);
    const int16_t at[2] = {(int16_t)px, (int16_t)py};
    for (const Button& b : buttons_) {
        if (b.sprite.id < 0 || !b.enabled || b.sprite.alpha <= 0.f || &b == &buttons_[kStick]) continue;
        if (b.fixedBox ? inside(at, b.box[0], b.box[1], b.box[2], b.box[3])
                       : inside(at, b.sprite.x - b.half, b.sprite.y - b.half, b.half * 2, b.half * 2)) return true;
    }
    return mode_ && inside(at, -extra_, 0, 50, 50);
}

void TouchPad::gather(bool live, int W, int H) {
    if (!ready_ || W <= 0 || H <= 0) return;
    if (W != screenW_ || H != screenH_) {
        configure(W, H);
        mode_ = 0;
    }
    std::vector<HostTouch> now = Host_Touches();
    if (now.empty() && Host_ActiveDevice() != InputDevice::Touch) {   // PC extra: the mouse on a button is a finger
        int x, y;
        Host_GetMouse(&x, &y);
        const bool down = Host_MouseDown(0);
        const bool known = std::any_of(fingers_.begin(), fingers_.end(), [](const Finger& f) { return f.id == -1 && !f.ended; });
        if (down && (known || (!mouseWas_ && live && over(x, y)))) now.push_back({-1, x, y, !known, false});
        mouseWas_ = down;
    }
    for (Finger& f : fingers_)   // one that is not there any more was lifted
        if (std::none_of(now.begin(), now.end(), [&](const HostTouch& t) { return t.id == f.id; })) {
            if (f.dead) f.id = -2;
            f.ended = true;
        }
    fingers_.erase(std::remove_if(fingers_.begin(), fingers_.end(), [](const Finger& f) { return f.id == -2; }), fingers_.end());
    for (const HostTouch& t : now) {
        Finger* known = nullptr;
        bool seen = false;
        for (Finger& f : fingers_) {
            if (f.id != t.id) continue;
            seen = true;
            if (!f.ended) known = &f;
        }
        if (!known && (t.released ? seen || !t.pressed : false)) continue;   // (its record waits for the tick, or is done)
        if (!known) {
            fingers_.push_back({t.id, ++handles_, t.x, t.y});
            known = &fingers_.back();
        }
        known->x = t.x;
        known->y = t.y;
        known->ended = t.released;
    }
    if (live) return;
    for (Finger& f : fingers_) f.dead = true;
    leave();
}

const TouchPad::Output& TouchPad::process(Game& g, bool live, int W, int H) {   // cIPhonePad::Process
    out_ = Output{};
    if (!ready_ || W <= 0 || H <= 0) return out_;
    gather(live, W, H);
    // UpdateTouch, for the fingers: each comes down, moves and lifts at the pace of the ticks
    for (Finger& f : fingers_) {
        if (f.dead && !f.sent) continue;
        int x = f.x, y = f.y;
        TransformTouch(-1, W, H, x, y);
        if (!f.sent) { f.sent = true; screen_.pointer(f.handle, 2, x, y); }
        else if (f.ended) { f.dead = true; f.sent = false; screen_.pointer(f.handle, 0, x, y); }
        else screen_.pointer(f.handle, 3, x, y);
    }
    ++screen_.frontendFrame;
    screen_.update();
    if (!live) {
        leave();
        return out_;
    }
    if (away_) {
        updateMode(g);
        for (Touch& t : screen_.touches) t.active = t.down = t.wasDown = false;   // cTouchScreen::Debounce
        away_ = false;
    }
    const bool inCar = g.playerCar >= 0;
    special_ = inCar && g.cars[g.playerCar].infoId == 6;
    uint32_t alpha;
    std::memcpy(&alpha, g.saveGame.codeSection() + 0x14, sizeof alpha);   // the settings' alpha of the buttons
    static const float kAlpha[6] = {0.f, 0.17f, 0.34f, 0.5f, 0.67f, 0.84f};
    for (Button& b : buttons_) processButton(b, alpha > 5 ? 0.5f : kAlpha[alpha]);
    updateAmmo(g);
    updateMode(g);

    Button* b = buttons_;
    const Weapon* secondary = secondaryOf(g);
    const bool detonator = !inCar && secondary && secondary->type == 0x19;
    out_.fire = (b[kWeapon].state & 1) && !detonator;
    if (b[kBrake].state & 1) {
        if (mode_ == 2) out_.brake = true;
        else if (!g.player.attached) out_.special = b[kBrake].held == 1;
    }
    if (mode_ == 2) out_.accelerate = b[kAccelerate].state & 1;
    out_.enterExit = !secondary_ && b[kEnterExit].held == 1 && (b[kEnterExit].state & 1);
    if (detonator || !secondary || secondary->type != 0x19) checkSecondaryPressed(g, b[detonator ? kWeapon : kSecondary]);
    out_.pausePanel = b[kPause].held == 1 && (b[kPause].state & 1);
    if (mode_ == 2 && inCar) {
        processHandbrake(g);
        out_.left = b[kLeft].state & 1;
        out_.right = !out_.left && (b[kRight].state & 1);
        out_.horn = b[kHorn].state & 1;
    }
    lastHandbrake_ = out_.handbrake;
    if (b[kStick].sprite.id >= 0) {
        enableVirtualStick();
        out_.direction = processVirtualStick(inCar);
        if (inCar) {   // up and down are the pedals'
            out_.left |= out_.direction == 6;
            out_.right |= out_.direction == 2;
        }
    }
    processSniper();
    if (aiming_ && !tapped(secondary) &&
        ((pressedOther_ && !special_) || (g.player.hidden && !special_) || g.player.dead || g.player.reacting())) {
        aiming_ = released_ = false;
        secondary_ = nullptr;
    }
    out_.hose = aiming_ && special_;
    if (released_) {
        aiming_ = released_ = false;
        secondary_ = nullptr;
        if (tapped(secondary)) power_ = 1;
        if (power_ && !special_) {
            out_.thrown = true;
            std::copy(dir_, dir_ + 2, out_.throwDir);
            out_.throwPower = power_;
        }
        power_ = 0x40;
    }
    pressedOther_ = (out_.fire && b[kWeapon].held == 1) || out_.enterExit;
    updateWeaponSprite(g);
    processTaskBar(W, H);
    return out_;
}

bool TouchPad::arc(const Game& g, int32_t dir[2], int32_t& power) const {
    if (!aiming_ || !power_ || special_ || tapped(secondaryOf(g))) return false;
    std::copy(dir_, dir_ + 2, dir);
    power = power_;
    return true;
}

void TouchPad::render(const Game& g, int W, int H) const {
    if (!ready_ || !mode_ || W <= 0 || H <= 0) return;
    const float k = (float)H / 768.f;
    const auto& sprites = g.gameplayHud.alwaysLoaded().sprites();
    const float tw = (float)g.gameplayHud.alwaysLoadedWidth(), th = (float)g.gameplayHud.alwaysLoadedHeight();
    auto draw = [&](const Sprite& s) {
        if (s.id < 0 || s.id >= (int)sprites.size() || s.alpha <= 0.f || tw <= 0.f || th <= 0.f) return;
        const SpriteDef& d = sprites[(size_t)s.id];
        const float scale = (float)s.scale / 4096.f * k;
        const float x0 = (float)(s.x + extra_) * k - d.offX * scale, y0 = (float)s.y * k - d.offY * scale;
        const float x1 = x0 + d.w * scale, y1 = y0 + d.h * scale;
        const float u0 = d.x * 2.f / tw, v0 = d.y * 2.f / th, u1 = (d.x + d.w) * 2.f / tw, v1 = (d.y + d.h) * 2.f / th;
        glColor4f(1.f, 1.f, 1.f, std::min(s.alpha, 1.f));
        glBegin(GL_QUADS);
        glTexCoord2f(u0, v0); glVertex2f(x0, y0);
        glTexCoord2f(u1, v0); glVertex2f(x1, y0);
        glTexCoord2f(u1, v1); glVertex2f(x1, y1);
        glTexCoord2f(u0, v1); glVertex2f(x0, y1);
        glEnd();
    };
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, g.gameplayHud.alwaysLoadedTexture());
    for (const Button& b : buttons_) { draw(b.glow); draw(b.sprite); }
    draw(thumb_);
    if (mode_ != 4) {   // the PDA's button, a sprite of 31 x 31 at 1.25 in the middle of its 50
        const int in = (int)((50.f - 31.f * 1.25f) / 2.f);
        draw(Sprite{kHomeSprite, -extra_ + in, in, 1.f, 0x1400});
    }
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.f, 1.f, 1.f, 1.f);
    auto label = [&](float x, float y, float scale, float alpha, const std::u16string& s) {
        const uint32_t a = (uint32_t)(std::min(1.f, alpha * 1.2f) * 255.f);
        if (!s.empty() && a) Hud_TextCentred16((x + (float)extra_) * k, y * k, scale * k, 0xFFFFFF00u | a, s);
    };
    const Sprite &weapon = buttons_[kWeapon].sprite, &horn = buttons_[kHorn].sprite;
    if (weapon.id >= 0) label((float)weapon.x, (float)(weapon.y + 0xA), 1.5f, weapon.alpha, ammo_);
    if (horn.id >= 0) label((float)(horn.x + 30), (float)(horn.y + 20), 1.5f, horn.alpha, u"HORN");
    if (Host_ActiveDevice() == InputDevice::Touch) return;
    for (const Button& b : buttons_) {   // PC extra: a click on a button is not a shot
        if (b.sprite.id < 0 || !b.enabled || b.sprite.alpha <= 0.f || &b == &buttons_[kStick]) continue;
        const int x = b.fixedBox ? b.box[0] : b.sprite.x - b.half, y = b.fixedBox ? b.box[1] : b.sprite.y - b.half;
        Plugins_ClaimMouseRect((float)(x + extra_) * k, (float)y * k, (float)(b.half * 2) * k, (float)(b.half * 2) * k);
    }
    Plugins_ClaimMouseRect(0.f, 0.f, 50.f * k, 50.f * k);
}
