// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "takedownhud.h"
#include <algorithm>

void TakedownHud::Sprite::setFlashing(bool on) {   // Gfx2d::cSprite::SetFlashing(bool)
    if (flashing == on) return;
    flashCounter = 0;
    flashing = on;
}

void TakedownHud::Sprite::refresh() {   // Gfx2d::cSprite::RefreshSprite
    if (!flashing) return;
    const uint8_t prev = flashCounter;
    flashCounter = (uint8_t)(prev + 1);
    if (prev > flashSpeed) {
        flashCounter = 0;
        shown = !shown;
    }
}

void TakedownHud::Element::create(uint8_t idx) {   // Gui::cTdElemtent::Create
    car = Sprite{};
    carCrossed = Sprite{};
    cross = Sprite{};
    cross.scale = 0x1000;
    visible = false;
    crossedOut = false;
    index = idx;
    flashTimer = 0;
}

void TakedownHud::Element::setPosition(int16_t x, int16_t y) {   // Gui::cTdElemtent::SetPosition
    car.x = x;
    car.y = y;
    carCrossed.x = x;
    carCrossed.y = y;
    cross.x = x + 9;
    cross.y = y + 4;
}

void TakedownHud::Element::setVisible(bool v) {   // Gui::cTdElemtent::Visible
    visible = v;
    if (v) {
        car.shown = !crossedOut;
        carCrossed.shown = crossedOut;
        cross.shown = crossedOut;
    } else {
        car.shown = false;
        carCrossed.shown = false;
        cross.shown = false;
    }
}

void TakedownHud::Element::crossOut(bool crossed, bool forever) {   // Gui::cTdElemtent::CrossOut
    if (crossed) {
        cross.shown = visible;
        cross.setFlashing(visible);
        crossedOut = true;
        flashTimer = forever ? (int16_t)-1 : (int16_t)0x2D;
        if (visible) {
            car.shown = false;
            carCrossed.shown = true;
        }
    } else {
        cross.shown = false;
        cross.setFlashing(false);
        crossedOut = false;
        flashTimer = 0;
        if (visible) {
            car.shown = true;
            carCrossed.shown = false;
        }
    }
}

void TakedownHud::Element::setFlashing(bool on, bool forever) {   // Gui::cTdElemtent::SetFlashing
    if (on && visible) {
        flashTimer = forever ? (int16_t)-1 : (int16_t)0x2D;
        cross.setFlashing(true);
    } else {
        flashTimer = 0;
        cross.setFlashing(false);
    }
}

void TakedownHud::Element::process() {   // Gui::cTdElemtent::Process
    if (!cross.flashing) return;
    if (flashTimer >= 1) --flashTimer;
    if (!visible || flashTimer == 0) {
        flashTimer = 0;
        cross.setFlashing(false);
        cross.shown = visible;
    }
}

TakedownHud::TakedownHud() {   // Gui::cTakedownHud::cTakedownHud + Create
    for (uint8_t i = 0; i < 6; ++i) elements_[i].create(i);
    flyCross_ = Sprite{};
    flyCross_.scale = 0x2000;
    flyScale_ = 0x2000;
    resetPositions(starsPosX_, false);
}

void TakedownHud::reset() {   // Gui::cTakedownHud::Reset
    for (uint32_t& v : delayedVehicles_) v = 0;
    popVehicle_ = 0;
    queuedCount_ = 0;
    for (uint8_t& c : queuedCounts_) c = 0;
    clearAndHide();
    resetPositions(starsPosX_, hideHud_);
}

void TakedownHud::clearAndHide() {   // Gui::cTakedownHud::ClearAndHide
    remaining_ = 0;
    totalElements_ = 0;
    for (Element& e : elements_) {
        e.visible = false;
        e.car.shown = false;
        e.carCrossed.shown = false;
        e.cross.shown = false;
        e.flashTimer = 0;
        e.cross.setFlashing(false);
        e.crossedOut = false;
    }
    flyCross_.shown = false;
    if (state_ != 0) state_ = 1;
}

// Gui::cTakedownHud::ResetPositions
// Not ported: gMiniHud mode 3/4 y-offset 0x45 (the port only renders normal gameplay mode, y0 = 0x2C)
void TakedownHud::resetPositions(float wantedStarsPosX, bool hideHud) {
    starsPosX_ = wantedStarsPosX;
    hideHud_ = hideHud;
    if (hideHud) {
        for (Element& e : elements_) e.setPosition(0, -16);
        return;
    }
    constexpr int y0 = 0x2C;
    for (int i = 0; i < (int)totalElements_; ++i) {
        const int slot = (int)totalElements_ - 1 - i;
        const int row = i / 3;
        const int colX = i * 40 - row * 120;
        const int16_t y = (int16_t)(y0 + row * 0x18);
        const float xf = wantedStarsPosX + 52.f + (float)colX - 50.f;
        const int xi = std::clamp((int)xf, -32768, 32767);
        elements_[slot].setPosition((int16_t)xi, y);
    }
}

void TakedownHud::startNewTakedown(WantedManager& wanted) {   // Gui::cTakedownHud::StartNewTakedown
    if (state_ == 0) return;
    if ((state_ == 3 || state_ == 4) && elements_[0].flashTimer != (int16_t)-1) {
        if (delayedCount_ < 12) delayedVehicles_[delayedCount_++] = 0;
        if (queuedCount_ < 6) queuedCounts_[queuedCount_++] = (uint8_t)wanted.takeDownsPerStarAtCurrentWantedLevel();
        return;
    }
    wanted.forceFlashing();
    remaining_ = 0;
    int count = 0;
    if (queuedCount_ != 0) {
        --queuedCount_;
        count = queuedCounts_[queuedCount_];
        for (int i = 0; i < 5; ++i) queuedCounts_[i] = queuedCounts_[i + 1];
    } else {
        count = wanted.takeDownsPerStarAtCurrentWantedLevel();
    }
    for (int i = 0; i < 6; ++i) {
        if (i < count) {
            elements_[i].crossOut(false, false);
            elements_[i].setFlashing(false, false);
            ++remaining_;
        } else {
            elements_[i].visible = false;
            elements_[i].car.shown = false;
            elements_[i].carCrossed.shown = false;
            elements_[i].cross.shown = false;
            elements_[i].crossOut(false, false);
            elements_[i].setFlashing(false, false);
        }
    }
    totalElements_ = remaining_;
    tdVisible(true, &wanted);
    if (delayedCount_ != 0) decreaseDelayedVehicles(&wanted);
}

void TakedownHud::pop(uint32_t vehicleUid) {   // Gui::cTakedownHud::Pop
    if (state_ == 3 || state_ == 4) {
        if (vehicleUid != 0 && delayedCount_ < 12) delayedVehicles_[delayedCount_++] = vehicleUid;
        return;
    }
    if (state_ == 0) return;
    popVehicle_ = vehicleUid;
    if (state_ != 2) skipDecrement_ = true;
    animTimer_ = 0;
    state_ = 3;
}

void TakedownHud::show(bool visible) {   // Gui::cTakedownHud::Show
    for (int i = 0; i < (int)totalElements_; ++i) elements_[i].setVisible(visible);
}

void TakedownHud::tdVisible(bool visible, WantedManager* wanted) {   // Gui::cTakedownHud::TDVisible
    if (state_ == 0) return;
    if (!visible) {
        if (state_ == 3 || state_ == 4) {
            pendingHide_ = true;
            return;
        }
        for (Element& e : elements_) {
            e.visible = false;
            e.car.shown = false;
            e.carCrossed.shown = false;
            e.cross.shown = false;
        }
        state_ = 1;
        return;
    }
    if (pendingHide_) {
        pendingHide_ = false;
        return;
    }
    for (int i = 0; i < (int)totalElements_; ++i) {
        Element& e = elements_[i];
        e.visible = true;
        e.car.shown = !e.crossedOut;
        e.carCrossed.shown = e.crossedOut;
        e.cross.shown = e.crossedOut;
    }
    state_ = 2;
    resetPositions(starsPosX_, hideHud_);
    if (delayedCount_ != 0) decreaseDelayedVehicles(wanted);
}

void TakedownHud::tdSetEnabled(bool enabled) {   // Gui::cTakedownHud::TDSetEnabled
    if (enabled) {
        if (state_ == 0) state_ = 1;
        return;
    }
    clearAndHide();
    state_ = 0;
}

void TakedownHud::decrementStack(const WantedManager& wanted) {   // Gui::cTakedownHud::DecrementStack
    if (remaining_ == 0) return;
    --remaining_;
    const bool forever = wanted.isOnOneStarDimmedProbationary();
    elements_[remaining_].crossOut(true, forever);
    if (remaining_ != 0) return;
    if (state_ == 2) transition(wanted);
    else clearAndHide();
}

void TakedownHud::transition(const WantedManager& wanted) {   // Gui::cTakedownHud::Transition
    if (state_ == 0) return;
    const bool forever = wanted.isOnOneStarDimmedProbationary();
    for (Element& e : elements_) {
        if (e.visible) e.setFlashing(true, forever);
    }
    state_ = 4;
}

void TakedownHud::decreaseDelayedVehicles(WantedManager* wanted) {   // Gui::cTakedownHud::DecreaseDelayedVehicles
    if (delayedCount_ == 0) return;
    const uint32_t v = delayedVehicles_[0];
    --delayedCount_;
    for (int i = 0; i < 11; ++i) delayedVehicles_[i] = delayedVehicles_[i + 1];
    delayedVehicles_[11] = 0;
    if (v == 0) {
        if (wanted) startNewTakedown(*wanted);
        return;
    }
    if (state_ == 3 || state_ == 4) {
        if (delayedCount_ < 12) delayedVehicles_[delayedCount_++] = v;
        return;
    }
    if (state_ == 0) return;
    popVehicle_ = v;
    if (state_ != 2) skipDecrement_ = true;
    animTimer_ = 0;
    state_ = 3;
}

void TakedownHud::clampScreenCoords(int& sx, int& sy) const {   // WorldCoordToScreenCoordWithinLimits clamp
    const int maxX = virtualWidth_ - 0x10;
    if (sx < 0x10) sx = 0x10;
    else if (sx > maxX) sx = maxX;
    if (sy < 0x10) sy = 0x10;
    else if (sy > 0x2F0) sy = 0x2F0;
}

bool TakedownHud::shouldOneMoreStarBeLit() const {   // Gui::cTakedownHud::ShouldOneMoreStarBeLit
    if (state_ == 3 && remaining_ < 2) return true;
    return state_ == 4;
}

bool TakedownHud::shouldLastStarBeInvisibleDueToFlashing() const {   // Gui::cTakedownHud::ShouldLastStarBeInvisibleDueToFlashing
    if (state_ < 2) return false;
    if (!elements_[0].visible || elements_[0].flashTimer == 0) return false;
    return !elements_[0].cross.shown;
}

bool TakedownHud::isNewTakeDownOnVehicleStack() const {   // Gui::cTakedownHud::IsNewTakeDownOnVehicleStack
    return delayedCount_ != 0 && delayedVehicles_[0] == 0;
}

void TakedownHud::refreshSprites() {   // Gfx2d::cSprite::RefreshSprite (run by cGlobalSpriteManager after cMiniHud::Process)
    for (Element& e : elements_) e.cross.refresh();
}

void TakedownHud::processAfterMiniHud(WantedManager& wanted, float wantedStarsPosX, int virtualWidth,
                                      ProjectVehicleFn projectFn, void* projectCtx, bool hideHud) {
    // Gui::cTakedownHud::ProcessAfterMiniHud
    virtualWidth_ = virtualWidth > 0 ? virtualWidth : 1024;
    for (Element& e : elements_) e.process();

    auto processState4 = [&]() {
        const bool onProb = wanted.onProbation();
        if (elements_[0].flashTimer != 0 && !onProb && wanted.level() <= 1) {
            if (wanted.isOnOneStarDimmedProbationary() || elements_[0].flashTimer != (int16_t)-1) return;
        }
        if (totalElements_ == 1 && !onProb && !isNewTakeDownOnVehicleStack() && !pendingHide_) {
            if (wanted.isOnOneStarDimmedProbationary() || elements_[0].flashTimer != (int16_t)-1) return;
        }
        clearAndHide();
        if (isNewTakeDownOnVehicleStack()) decreaseDelayedVehicles(&wanted);
        if (pendingHide_) {
            pendingHide_ = false;
            tdVisible(false, &wanted);
        }
    };

    if (state_ == 4) {
        processState4();
        return;
    }

    resetPositions(wantedStarsPosX, hideHud);
    if (state_ == 1 || state_ == 2) {
        if (wanted.level() <= 0 && totalElements_ != 0) clearAndHide();
        return;
    }
    if (state_ != 3) return;

    // state_ == 3: flying cross animation
    if (!flyCross_.shown) {
        flyScale_ = 0x3000;
        flyCross_.x = virtualWidth_ / 2;
        flyCross_.y = 0x180;
        int sx = 0, sy = 0;
        if (popVehicle_ != 0 && projectFn && projectFn(popVehicle_, sx, sy, projectCtx) == ProjectResult::Projected) {
            clampScreenCoords(sx, sy);
            flyCross_.x = sx;
            flyCross_.y = sy;
        }
        flyCross_.scale = flyScale_;
        flyCross_.shown = true;
        animTimer_ = 0;
        return;
    }

    if (flyScale_ > 0x2000) {
        flyScale_ = (int16_t)((flyScale_ > 0x20CC ? flyScale_ : 0x20CC) - 0xCC);
        flyCross_.scale = flyScale_;
        int sx = 0, sy = 0;
        if (popVehicle_ != 0 && projectFn && projectFn(popVehicle_, sx, sy, projectCtx) == ProjectResult::Projected) {
            clampScreenCoords(sx, sy);
            flyCross_.x = sx;
            flyCross_.y = sy;
        }
        return;
    }

    if (animTimer_ < 0x13) {
        int sx = 0, sy = 0;
        const ProjectResult res = (popVehicle_ != 0 && projectFn)
            ? projectFn(popVehicle_, sx, sy, projectCtx)
            : ProjectResult::Missing;
        if (res == ProjectResult::Projected) {
            clampScreenCoords(sx, sy);
            flyCross_.x = sx;
            flyCross_.y = sy;
        } else if (res == ProjectResult::Missing) {
            animTimer_ = 0x12;
        }
        ++animTimer_;
        return;
    }

    if (flyScale_ == 0x2000) {
        flyPosQ12_[0] = flyCross_.x << 12;
        flyPosQ12_[1] = flyCross_.y << 12;
        const int targetSlot = remaining_ > 0 ? (int)remaining_ - 1 : 0;
        const int tx = elements_[targetSlot].car.x;
        const int ty = elements_[targetSlot].car.y;
        auto stepVel = [](int32_t target, int32_t cur) -> int32_t {
            const int64_t diff = (int64_t)(target - cur);
            const int64_t num = (int64_t)((uint64_t)diff << 44) + (int64_t)0x800000000000LL;
            return (int32_t)((num / 0xF000LL) >> 20);
        };
        flyVelQ12_[0] = stepVel(tx, flyCross_.x);
        flyVelQ12_[1] = stepVel(ty, flyCross_.y);
    }

    flyScale_ = (int16_t)(flyScale_ - 0x111);
    flyCross_.scale = flyScale_;
    flyPosQ12_[0] += flyVelQ12_[0];
    flyPosQ12_[1] += flyVelQ12_[1];
    flyCross_.x = flyPosQ12_[0] >> 12;
    flyCross_.y = flyPosQ12_[1] >> 12;

    if (skipDecrement_ || flyScale_ <= 0x1000 || animTimer_ >= 0x22) {
        flyCross_.shown = false;
        state_ = 2;
        if (!skipDecrement_) {
            decrementStack(wanted);
            if (state_ != 2) {
                ++animTimer_;
                return;
            }
        }
        skipDecrement_ = false;
        if (delayedCount_ != 0) {
            decreaseDelayedVehicles(&wanted);
        } else if (pendingHide_) {
            pendingHide_ = false;
            tdVisible(false, &wanted);
        }
    }
    ++animTimer_;
}
