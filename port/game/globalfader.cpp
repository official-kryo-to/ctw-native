// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "globalfader.h"
#include "game.h"
#include "mission.h"
#include <algorithm>
#include <utility>

struct GlobalFader::State {
    using Method = void (State::*)();
    Game* game = nullptr;
    std::function<void()> setup, finished, whenFadedIn;
    bool secondaryFadeIn = false, delayFadeIn = false;
    int setupFrames = 0;
    ScriptProcess process;

    void change(Method method) {
        process.stop();
        (this->*method)();
    }
    void after(int frames, Method method) {
        process.wait(std::max(frames,1),[this,method] { change(method); });
    }
    int brightness() const { return (int32_t)(16u-(uint32_t)(game->screenFade.level()>>12)); }

    // FadeOutAndFadeIn::Start
    void start() {
        if (brightness() != 0) {
            game->screenFade.toBlack(15);
            game->secondaryFade.toBlack(15);
            // FadeOutAndFadeIn::DoneFadeOut selects Wait through SetState after the camera's frames+1 timer.
            after(16,&State::wait);
        } else change(&State::wait);
    }

    // FadeOutAndFadeIn::Wait
    void wait() {
        game->hudText.deleteQueue();
        game->hudText.clearAllPrintTexts();
        if (auto callback=setup) callback();
        // FadeOutAndFadeIn::DoneWaiting selects FadeBackIn. Read setupFrames after external dispatch.
        after(setupFrames,&State::fadeBackIn);
    }

    // FadeOutAndFadeIn::FadeBackIn
    void fadeBackIn() {
        if (auto callback=finished) callback();
        // FadeOutAndFadeIn::Waited selects WaitedFadeBackIn after the optional second-flag delay.
        if (delayFadeIn) after(15,&State::waitedFadeBackIn);
        else change(&State::waitedFadeBackIn);
    }

    // FadeOutAndFadeIn::WaitedFadeBackIn
    void waitedFadeBackIn() {
        if ((uint32_t)brightness() <= 15u) {
            game->screenFade.in(15);
            if (secondaryFadeIn) game->secondaryFade.in(15);
            // FadeOutAndFadeIn::DoneFadeingIn selects Finished after the separate sixteen-frame camera timer.
            after(16,&State::done);
        } else change(&State::done);
    }

    // FadeOutAndFadeIn::Finished
    void done() { if (auto callback=whenFadedIn) callback(); }
};

// cGlobalFader::cGlobalFader
GlobalFader::GlobalFader() = default;
GlobalFader::~GlobalFader() = default;

// cGlobalFader::Init
void GlobalFader::init(Game& game, std::function<void()> setup, std::function<void()> finished,
                       bool secondaryFadeIn, bool delayFadeIn, int setupFrames) {
    if (!state_) state_=std::make_unique<State>();
    state_->game=&game;
    state_->setup=std::move(setup);
    state_->finished=std::move(finished);
    state_->secondaryFadeIn=secondaryFadeIn;
    state_->delayFadeIn=delayFadeIn;
    state_->setupFrames=setupFrames;
    state_->change(&State::start);
}

// cGlobalFader::SetWhenFadedIn
void GlobalFader::setWhenFadedIn(std::function<void()> callback) { state_->whenFadedIn=std::move(callback); }

void GlobalFader::tick() { if (state_) state_->process.tick(); }
