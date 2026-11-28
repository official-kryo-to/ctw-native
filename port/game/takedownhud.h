// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Cop car takedown HUD: ports of Gui::cTdElemtent and Gui::cTakedownHud (owned by cMiniHud / GameplayHud).
//
// Shows up to six cop car icons (SS_AlwaysLoaded 0x7A) below the wanted stars, in rows of three. When a cop car is
// taken down (cMiniHud::OnTakedown -> Pop), a red cross (SS_AlwaysLoaded 0x79) appears over the car on screen at 3x
// scale, shrinks to 2x while tracking it, holds for 19 frames, then flies in 15 frames to the next uncrossed icon,
// crossing it out and flashing it for 45 frames (or forever while on one-star dimmed probation). While the last car's
// cross is flying or flashing, ShouldOneMoreStarBeLit keeps the star lit and ShouldLastStarBeInvisibleDueToFlashing
// blinks it in sync with the cross.
#pragma once
#include "wanted.h"
#include <cstdint>

class TakedownHud : public WantedManager::TakedownListener {
public:
    // Gfx2d::cSprite subset needed for cTdElemtent and the flying cross
    struct Sprite {
        int x = 0, y = 0;            // +0x28, +0x2A
        int16_t scale = 0x1000;      // Q12
        bool shown = false;          // +0x18
        bool flashing = false;       // +0x19 bit 7
        uint8_t flashSpeed = 2;      // +0x1A (cSprite::cSprite default: 2 -> 4 frames a phase)
        uint8_t flashCounter = 0;    // +0x1B

        void setFlashing(bool on);   // Gfx2d::cSprite::SetFlashing(bool)
        void refresh();              // Gfx2d::cSprite::RefreshSprite
    };

    // Gui::cTdElemtent (0x20 bytes in original)
    struct Element {
        Sprite car;                  // +0x00: SS_AlwaysLoaded 0x7A (122)
        Sprite carCrossed;           // +0x08: SS_AlwaysLoaded 0x7A (122)
        Sprite cross;                // +0x10: SS_AlwaysLoaded 0x79 (121)
        bool visible = false;        // +0x18
        bool crossedOut = false;     // +0x19
        uint8_t index = 0;           // +0x1A
        int16_t flashTimer = 0;      // +0x1C: 0x2D (45 frames) or -1 (forever)

        void create(uint8_t idx);
        void setPosition(int16_t x, int16_t y);
        void setVisible(bool v);
        void crossOut(bool crossed, bool forever);
        void setFlashing(bool on, bool forever);
        void process();
    };

    // Screen projection callback for WorldCoordToScreenCoordWithinLimits: given vehicle uid, reports whether the
    // vehicle is Missing (destroyed/despawned), OffScreen (alive but behind camera), or Projected (writes virtual-HUD
    // coords into sx, sy in virtualWidth x 768 space).
    enum class ProjectResult { Missing, OffScreen, Projected };
    using ProjectVehicleFn = ProjectResult (*)(uint32_t uid, int& sx, int& sy, void* ctx);

    TakedownHud();

    void reset();                                                 // Gui::cTakedownHud::Reset
    void clearAndHide();                                          // Gui::cTakedownHud::ClearAndHide
    void resetPositions(float wantedStarsPosX, bool hideHud = false);   // Gui::cTakedownHud::ResetPositions
    void startNewTakedown(WantedManager& wanted);                 // Gui::cTakedownHud::StartNewTakedown
    void pop(uint32_t vehicleUid);                                // Gui::cTakedownHud::Pop
    void show(bool visible);                                      // Gui::cTakedownHud::Show
    void tdVisible(bool visible, WantedManager* wanted = nullptr);// Gui::cTakedownHud::TDVisible
    void tdSetEnabled(bool enabled);                              // Gui::cTakedownHud::TDSetEnabled
    void processAfterMiniHud(WantedManager& wanted, float wantedStarsPosX, int virtualWidth,
                             ProjectVehicleFn projectFn, void* projectCtx, bool hideHud = false);
    void refreshSprites();                                        // Gfx2d::cSprite::RefreshSprite (after cMiniHud::Process)

    bool shouldOneMoreStarBeLit() const;                          // Gui::cTakedownHud::ShouldOneMoreStarBeLit
    bool shouldLastStarBeInvisibleDueToFlashing() const;          // Gui::cTakedownHud::ShouldLastStarBeInvisibleDueToFlashing
    bool isNewTakeDownOnVehicleStack() const;                     // Gui::cTakedownHud::IsNewTakeDownOnVehicleStack

    // WantedManager::TakedownListener
    void onTakedownMechanicStart(WantedManager& wanted) override { startNewTakedown(wanted); }
    bool isTakeDownHudDisplayingCars() const override { return remaining_ != 0; }   // cMiniHud::IsTakeDownHudDisplayingCars

    // Read-only state for GameplayHud::render and tests
    int state() const { return state_; }
    uint8_t remaining() const { return remaining_; }
    uint8_t totalElements() const { return totalElements_; }
    uint8_t delayedCount() const { return delayedCount_; }
    uint16_t animTimer() const { return animTimer_; }
    const Element& element(int i) const { return elements_[i]; }
    const Sprite& flyCross() const { return flyCross_; }

private:
    void decrementStack(const WantedManager& wanted);             // Gui::cTakedownHud::DecrementStack
    void transition(const WantedManager& wanted);                 // Gui::cTakedownHud::Transition
    void decreaseDelayedVehicles(WantedManager* wanted);          // Gui::cTakedownHud::DecreaseDelayedVehicles
    void clampScreenCoords(int& sx, int& sy) const;               // WorldCoordToScreenCoordWithinLimits clamp

    int state_ = 1;                       // +0x24: 0 disabled, 1 idle, 2 visible, 3 flying, 4 transition
    Element elements_[6];                 // +0x28..+0xE7
    uint32_t delayedVehicles_[12] = {};   // +0xE8..+0x147 (0 = StartNewTakedown sentinel)
    uint32_t popVehicle_ = 0;             // +0x148
    uint8_t queuedCount_ = 0;             // +0x150
    uint8_t queuedCounts_[6] = {};        // +0x151..+0x156
    uint8_t remaining_ = 0;               // +0x157
    uint8_t totalElements_ = 0;           // +0x158
    uint8_t delayedCount_ = 0;            // +0x159
    uint16_t animTimer_ = 0;              // +0x15A
    bool pendingHide_ = false;            // +0x15C
    bool skipDecrement_ = false;          // +0x15D
    int32_t flyVelQ12_[2] = {0, 0};       // +0x160
    int32_t flyPosQ12_[2] = {0, 0};       // +0x168
    Sprite flyCross_;                     // +0x170: SS_AlwaysLoaded 0x79 (121)
    int16_t flyScale_ = 0x2000;           // +0x178
    float starsPosX_ = 764.f;
    int virtualWidth_ = 1024;
    bool hideHud_ = false;
};
