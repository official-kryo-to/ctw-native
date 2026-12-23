// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cMapApp hosted inside the PDA shell. See pdamap.h for the per-routine evidence. This is a thin adapter: the
// map rendering and the cMapApp coordinate core live in MapScreen; here we reproduce the app lifecycle and the
// drag-to-pan + fling touch behaviour on top of it.
#include "pdamap.h"
#include "game.h"
#include "hud.h"
#include "script/menupad.h"
#include <algorithm>
#include "sound.h"
#include "os/os.h"   // OS_ScreenGetWidth/Height: render the PDA map stretched over the real window (full screen)
#include <cmath>

MapPdaApp::MapPdaApp(const RadarMap& map, const Game& game, int appId)
    : pda::PdaApp(appId), map_(map), game_(&game) {}

MapPdaApp::MapPdaApp(const RadarMap& map, Game& game, int appId)
    : pda::PdaApp(appId), map_(map), game_(&game), mutableGame_(&game) {}

void MapPdaApp::clearWaypoint() {
    if (mutableGame_) {
        mutableGame_->gps.clearPlayerDestination();
        TheSound().playHud(0x19d, 0x7F);
    }
}

// cMapApp::SetupWaypoint: the route from the player to there, and the view goes to it (or with no route to the player)
void MapPdaApp::plot(const int32_t pos[3]) {
    if (!mutableGame_) return;
    mutableGame_->gps.setPlayerDestination(*mutableGame_, pos);
    TheSound().playHud(0x19D, 0x7F);
    goTo(mutableGame_->gps.active());
}

void MapPdaApp::goTo(bool destination) {
    atDestination_ = destination;
    std::copy(screen_.centre(), screen_.centre() + 3, goFrom_);
    if (destination) std::copy(mutableGame_->gps.destination(), mutableGame_->gps.destination() + 3, goTo_);
    else game_->focus(goTo_);
    goFrame_ = 0;
}

// cMapApp::ProcessMapButtonGamepadPresses: A let go with nothing chosen plots a way to the middle of the screen, X goes
// to the destination there is and back
// Not ported: cMapApp::PlotRouteFromDoubleClick (the blip the stick stops at, its route, its place among the favourites
//   and its taxi: the port's map has no blips to choose)
void MapPdaApp::setWaypoint() {
    if (!screen_.built()) return;
    int32_t at[3];
    std::copy(screen_.centre(), screen_.centre() + 3, at);
    plot(at);
}

void MapPdaApp::toggleCentre() {
    if (mutableGame_) goTo(!atDestination_ && mutableGame_->gps.active());
}

// cMapApp::Process's part for the stick, the momentum's frame, and cMapApp::ProcessMapTargetTransition
void MapPdaApp::padFrame(float x, float y) {
    const int32_t side = x < -0.42f ? -0xA000 : x > 0.42f ? 0xA000 : 0;
    if (side) stick_.applyForce(side / 2, 0);
    if (y < -0.42f) stick_.applyForce(side, -0x5000);
    else if (y > 0.42f) stick_.applyForce(side, 0x5000);
    if (side || std::fabs(y) > 0.42f) momentum_.stop();
    if (stick_.process()) screen_.pan(-(float)(stick_.vxQ12() >> 12) * screen_.zoom(), -(float)(stick_.vyQ12() >> 12) * screen_.zoom());
    if (goFrame_ < 0) return;
    const int32_t t = ++goFrame_ << 12, k = std::min(t / 15, 0x1000);
    int32_t at[3];
    for (int i = 0; i < 3; ++i) at[i] = (int32_t)(((int64_t)goFrom_[i] * (0x1000 - k) + (int64_t)goTo_[i] * k) >> 12);
    screen_.centreOn(at);
    if (t >= 0xF00F || k == 0x1000) goFrame_ = -1;
}

// PC extra: three buttons at the right edge for what has neither wheel nor keys: closer, farther, the waypoint cleared
namespace { constexpr float kToolX = 920.f, kToolY = 90.f, kToolSize = 60.f, kToolPitch = 72.f; }
bool MapPdaApp::padButton(float x, float y) {
    const int i = (int)std::floor((y - kToolY) / kToolPitch);
    if (Host_ActiveDevice() == InputDevice::Gamepad || x < kToolX || x > kToolX + kToolSize || i < 0 || i > 2 ||
        y > kToolY + i * kToolPitch + kToolSize) return false;
    if (i == 2) clearWaypoint();
    else zoom(i ? 0.8f : 1.25f);
    return true;
}

// cMapApp::Init (0x78f014) + InitMap (0x78f2c4): the real routine hooks the map into cRadar
// (StartupFromPDA, full-screen mode 1, Rotate(0) -> north-up, fixed scale) once its resources are ready. The port's
// equivalent is to build the MapScreen from the radar overview tiles and centre it on the player. onLoad returns
// true once the tiles are adopted (the "resources ready" gate); if no RadarMap was supplied it keeps waiting.
bool MapPdaApp::onLoad() {
    if (!screen_.built()) {
        if (map_.columns() <= 0) return false;   // resources not ready yet (cResourceManager::IsStreaming)
        if (!screen_.build(map_)) return false;
    }
    if (game_) screen_.open(*game_);              // Init's recentre-on-player (cRadar offset from the player pos)
    return true;
}

// cMapApp::ProcessIntro (0x78f190): after InitMap the app fades cRadar's alpha from 0 to 1 by 0.1 each frame
// (constant 0x3dcccccd) and only then sets its state to Running (+0x138 = 2). We reproduce the ~10-frame fade so the
// app settles into Running on the same cadence; MapScreen draws at full alpha, so the value is timing only.
bool MapPdaApp::onAppear() {
    introAlpha_ += 0.1f;                          // 0x3dcccccd
    if (introAlpha_ < 1.0f) return false;
    introAlpha_ = 1.0f;
    return true;
}

// cMapApp::Process (0x790898) -> the cScrollMomentum step and the scrolled-offset apply, then ProcessMap. While a
// drag is active the velocity is zero (Stop was called), so the momentum step is a no-op and the drag itself pans in
// onInput; after release the seeded velocity flings the map here and decays to rest.
void MapPdaApp::onProcess() {
    if (dragging_) return;
    if (momentum_.process()) {
        // cMapApp::ProcessMap: originX/Y += velocity >> 12 (Q12 -> whole pixels) each frame. MapScreen::pan moves the
        // centre the opposite way, i.e. the content follows the fling, matching the binary's offset add.
        screen_.pan((float)(momentum_.vxQ12() >> 12), (float)(momentum_.vyQ12() >> 12));
    }
}

// cMapApp::ProcessMap (0x791794) touch handling. The binary reads gTouchScreen (DragStarted / IsBeingDragged /
// DragEnded). The PDA shell hands us a per-frame Touch already clipped to the content area, so we derive the same
// three edges from it: press = DragStarted, held = IsBeingDragged, release = DragEnded.
//   drag:    pan by (current - previous) touch pixels  (binary adds (prev - current) to the scroll origin, i.e. the
//            same content-follows-finger motion; MapScreen::pan takes the content delta).
//   release: ApplyForce(last frame's delta) -> the fling, decayed in onProcess (cScrollMomentum).
// A near-stationary single click sets a GPS waypoint (plot).
void MapPdaApp::onInput(const pda::Touch& t) {
    const bool down = t.down;
    const bool press = down && !prevDown_;        // cTouchScreen::DragStarted edge

    if (press && padButton(t.x, t.y)) {
    } else if (press) {
        momentum_.stop();                         // DragStarted stops any running fling
        dragging_ = true;
        dragMoved_ = false;
        pressX_ = prevX_ = t.x;
        pressY_ = prevY_ = t.y;
        lastDxQ12_ = lastDyQ12_ = 0;
    } else if (down && dragging_) {               // cTouchScreen::IsBeingDragged
        const float dx = t.x - prevX_;
        const float dy = t.y - prevY_;
        if (std::hypot(t.x - pressX_, t.y - pressY_) > 8.f) dragMoved_ = true;
        screen_.pan(dx, dy);
        lastDxQ12_ = (int32_t)std::lround(dx) << 12;   // stored at +0x1ac/+0x1b0 (Q12) for ApplyForce
        lastDyQ12_ = (int32_t)std::lround(dy) << 12;
        prevX_ = t.x;
        prevY_ = t.y;
    } else if (!down && dragging_) {              // cTouchScreen::DragEnded
        dragging_ = false;
        if (!dragMoved_ && mutableGame_ && screen_.built() && pressY_ > 64.f && pressY_ < 732.f) {
            int32_t wp[3]{};
            if (screen_.screenToWorld(pressX_, pressY_, wp)) plot(wp);
        } else {
            momentum_.applyForce(lastDxQ12_, lastDyQ12_);
        }
    }

    prevDown_ = down;
}

// cMapApp::ProcessOutro (0x790868): the base shutdown then the app's gone state. Nothing map-specific survives the
// close in the port, so the outro completes immediately.
bool MapPdaApp::onLeave() {
    return true;
}

// Draw the map into the PDA content area. cMapApp::Render draws the radar/blips through cRadar; the port reuses
// MapScreen::render, which sets up its own full-screen ortho and runs Lane B's blip/legend hooks.
void MapPdaApp::onRender(int w, int h) const {
    // Render the map's w x h ortho STRETCHED over the full window (vpW/vpH), so it fills the PDA screen like the other
    // apps (the shell set Hud_BeginOrtho for them; MapScreen sets its own ortho, so it needs the real window size too).
    if (game_ && screen_.built())
        screen_.render(*game_, w, h, (int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());
    if (Host_ActiveDevice() == InputDevice::Gamepad) {   // the middle, where A plots to
        Hud_Rect(w * 0.5f - 14.f, h * 0.5f - 1.f, 28.f, 2.f, 0xFFFFFFC0u);
        Hud_Rect(w * 0.5f - 1.f, h * 0.5f - 14.f, 2.f, 28.f, 0xFFFFFFC0u);
        return;
    }
    static const char* const kSigns[3] = {"+", "-", "X"};
    for (int i = 0; i < 3; ++i) {
        const float y = kToolY + i * kToolPitch;
        Hud_Rect(kToolX, y, kToolSize, kToolSize, 0x0A0E14D8u);
        Hud_Text(kToolX + (kToolSize - Hud_TextWidth(kSigns[i], 1.8f)) * 0.5f, y + 12.f, 1.8f, 0xDCE2E8FFu, kSigns[i]);
    }
}
