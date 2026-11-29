// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <functional>
#include <memory>

class Game;

// The game's shared gFader. Its timer ownership is independent of the script callbacks it dispatches.
// Callers bind those external callbacks to their actual script owner before passing them here.
class GlobalFader {
public:
    GlobalFader();
    ~GlobalFader();
    GlobalFader(const GlobalFader&) = delete;
    GlobalFader& operator=(const GlobalFader&) = delete;
    void init(Game& game, std::function<void()> setup, std::function<void()> finished,
              bool secondaryFadeIn, bool delayFadeIn, int setupFrames);
    // The original requires Init before SetWhenFadedIn. A subsequent Init retains this callback.
    void setWhenFadedIn(std::function<void()> callback);
    void tick();
private:
    struct State;
    std::unique_ptr<State> state_;
};
