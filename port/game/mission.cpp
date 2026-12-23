// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include <cstddef>
#include <algorithm>
#include "mission.h"
#include "devicetext.h"
#include "text/gxt.h"
#include <cctype>

std::function<void()> ScriptCallbackOwner::bind(std::function<void()> fn) const {
    if (!fn) return {};
    return [proxy=std::weak_ptr<const Proxy>(proxy_), fn=std::move(fn)] {
        if (!proxy.expired()) fn();
    };
}

void ScriptCallbackOwner::invalidate() {
    proxy_.reset();
    proxy_ = std::make_shared<const Proxy>();
}

CallBack ScriptCallbackOwner::call(std::function<void()> fn, uint32_t priority) const {
    CallBack cb;
    cb.proxy = proxy_;
    cb.fn = std::move(fn);
    cb.priority = priority & 3;
    return cb;
}

// TimerImpl::Wait: cEventManager::Event(callback, frames); cEventManager::Process in cGame::Process delivers it
void Mission::wait(int frames, std::function<void()> fn) { gEventManager().wait(frames, callbacks_.call(std::move(fn))); }

void Mission::when(std::function<bool()> test, std::function<void()> fn) {
    whens_.push_back({std::move(test), callback(std::move(fn))});
}

void Mission::cancelAll() {
    callbacks_.invalidate();
    whens_.clear();
    ++generation_;
}

void Mission::tick(Game& game) {
    if (finished_) return;
    onFrame(game);
    if (finished_) return;
    const unsigned gen = generation_;
    // the callbacks may add or cancel watches: run the due ones from copies
    std::vector<std::function<void()>> due;
    // the mission clock counts with the frame (TimerImpl::Wait style): due the frame it reaches zero, then dropped.
    // (Timed waits themselves are now delivered by gEventManager, so our old per-mission waits_ vector is gone.)
    if (timerFrames_ >= 0 && --timerFrames_ <= 0) {
        if (onTimer_) due.push_back(std::move(onTimer_));
        timerFrames_ = -1;
        onTimer_ = nullptr;
    }
    for (size_t i = 0; i < whens_.size();) {
        if (whens_[i].test()) { due.push_back(std::move(whens_[i].fn)); whens_.erase(whens_.begin() + i); }
        else ++i;
    }
    for (auto& fn : due) {
        if (generation_ != gen || finished_) break;
        fn();
    }
}

void ScriptProcess::wait(int frames, std::function<void()> fn) { gEventManager().wait(frames, callbacks_.call(std::move(fn))); }

void ScriptProcess::when(std::function<bool()> test, std::function<void()> fn) {
    whens_.push_back({std::move(test), callback(std::move(fn))});
}

void ScriptProcess::stop() {
    callbacks_.invalidate();
    whens_.clear();
    ++generation_;
}

void ScriptProcess::tick() {   // as Mission::tick: the due watches from copies, until one stops the process
    const unsigned gen = generation_;
    std::vector<std::function<void()>> due;
    for (size_t i = 0; i < whens_.size();) {
        if (whens_[i].test()) { due.push_back(std::move(whens_[i].fn)); whens_.erase(whens_.begin() + i); }
        else ++i;
    }
    for (auto& fn : due) {
        if (generation_ != gen) break;
        fn();
    }
}

bool Mission::loadText(const std::string& dataDir, const std::string& name) {
    GxtFile gxt;
    std::string file = name;
    for (char& c : file) c = (char)std::tolower((unsigned char)c);
    if (!gxt.load(dataDir + "/e_" + file + ".gxt")) return false;
    text_.clear();
    for (size_t i = 0; i < gxt.count(); ++i) text_.push_back(gxt.get(i));
    DeviceText::Add(file, text_);
    return true;
}

std::u16string Mission::text(int id) const {
    const int i = id - 0x52F;   // the mission's strings follow e_main.gxt's
    if (i < 0 || i >= (int)text_.size()) return {};
    std::u16string s = text_[i];
    while (!s.empty() && s.back() == 0) s.pop_back();
    return s;
}

// MERGE-FLAG: our fork's toBlack took a completion callback and a `white` flag for the flash-bang daze. Upstream
// replaced these with the (black, returnAfter) form; a white fade is now mode_ 0xBF via black=false, so renderColour
// draws it white. Taking upstream (the shared tail below needs its `step`/`returnAfter`); the white-daze path is
// preserved through the black=false argument.
void ScreenFade::toBlack(int frames, bool black, bool returnAfter) {
    mode_ = black ? 0xFF : 0xBF;
    const int32_t rest = (int32_t)(0x10000u - (uint32_t)level_);
    const int32_t step = rest / std::max(frames, 1);
    target_ = 0x10;
    step_ = step ? step : rest;
    if (returnAfter) returnFrames_ = frames;
    alpha = level_ / 65536.f;
}

void ScreenFade::in(int frames, bool black, bool fromBlack) {
    mode_ = black ? 0xFF : 0xBF;
    if (fromBlack) level_ = 0x10000;
    const int32_t rest = (int32_t)(0u - (uint32_t)level_);
    const int32_t step = rest / std::max(frames, 1);
    target_ = 0;
    step_ = step ? step : rest;
    alpha = level_ / 65536.f;
}

void ScreenFade::fade(int target, int frames) {
    const int32_t rest = (int32_t)(((uint32_t)target << 12) - (uint32_t)level_);
    const int32_t step = rest / std::max(frames, 1);
    target_ = (uint8_t)target;
    step_ = step ? step : rest;
}

void ScreenFade::reset() {
    phase_ = target_ = 0;
    level_ = 0x10000; step_ = -0x10000;
    mode_ = 0xFF;
    alpha = 1.f;
}

void ScreenFade::setBlendAlpha(int a, int b, int c, int d) {
    blendAlpha_ = (uint32_t)a | (uint32_t)b << 8 | (uint32_t)c << 16 | (uint32_t)d << 24 | 0x40u;
}

uint32_t ScreenFade::renderColour() const {
    const int a = std::clamp(level_ >> 8, 0, 255);
    if (!a) return 0;
    return ((mode_ & 0xC0) == 0xC0 ? 0u : 0xFFFFFF00u) | (unsigned)a;
}

int ScreenFade::tick() {
    if (!step_) return 0;
    const int32_t step = step_, end = (int32_t)target_ << 12;
    level_ = (int32_t)((uint32_t)level_ + (uint32_t)step);
    if (step >= 0) {
        const int32_t beforeEnd = (int32_t)((uint32_t)end - (uint32_t)step);
        if ((level_ >> 12) < target_ && beforeEnd >= level_) { alpha = level_ / 65536.f; return 1; }
        level_ = end;
        step_ = 0; phase_ = 0;
        if (returnFrames_) {
            const uint32_t duration = (uint32_t)std::max(returnFrames_, 1);
            target_ = 0; returnFrames_ = 0; mode_ = 0xFF;
            const uint32_t amount = duration > (uint32_t)end ? (uint32_t)end : (uint32_t)end / duration;
            step_ = (int32_t)(0u - amount);
        }
        alpha = level_ / 65536.f;
        return 3;
    }
    const int32_t afterEnd = (int32_t)((uint32_t)end + (uint32_t)step);
    if ((level_ >> 12) > target_ && level_ >= afterEnd) { alpha = level_ / 65536.f; return 1; }
    level_ = end; step_ = 0; phase_ = 0;
    alpha = level_ / 65536.f;
    return 2;
}
