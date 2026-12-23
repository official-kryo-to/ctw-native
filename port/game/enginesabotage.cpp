// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "enginesabotage.h"
#include "fixedmath.h"
#include "game.h"
#include "hudtext.h"
#include "random.h"
#include "gfx/assets.h"
#include "os/os.h"
#include "os/pak.h"
#include <glad/gl.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr int kAppType = 0x56;
constexpr int kPartX[3] = {482, 260, 525}, kPartY[3] = {312, 595, 599};   // the parts' centres
constexpr int kDebrisData = 4;

uint32_t nextTool = 0;   // the tool A picks next: a static the original never sets back, not even for another engine

int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }

uint16_t word(const std::vector<uint8_t>& t, int i) {
    uint16_t v = 0;
    if ((size_t)(i + 1) * 2 <= t.size()) std::memcpy(&v, t.data() + i * 2, 2);
    return v;
}

void sfx(int sample) { if (Gui::PlaySfx) Gui::PlaySfx(sample, 0x7F); }

// HUDImpl::DisplayHelp(id, font 0, 999999999, now, clear, false, none, h 3, v 2)
void help(Game& g, int id) {
    const std::u16string text = g.mainText(id);
    if (!text.empty()) g.hudText.displayHelpAligned(text, 999999999u, true, true, nullptr, 3, 2, kAppType);
}

uint32_t length(int32_t x, int32_t y) {
    return (uint32_t)std::sqrt((double)(uint64_t)((int64_t)x * x + (int64_t)y * y));
}

// ClosestPointOnLine(a, b, p), all 20.12
void closestPointOnLine(const int32_t a[2], const int32_t b[2], const int32_t p[2], int32_t out[2]) {
    int32_t dir[2] = {b[0] - a[0], b[1] - a[1]};
    const uint32_t len = length(dir[0], dir[1]);
    Normalise2(dir);
    const int64_t dot = (int64_t)dir[0] * (p[0] - a[0]) + (int64_t)dir[1] * (p[1] - a[1]);
    const float along = (float)((double)dot / 16777216.0);
    if (along < 0.f) { out[0] = a[0]; out[1] = a[1]; return; }
    if (along > (float)(int32_t)len / 4096.f) { out[0] = b[0]; out[1] = b[1]; return; }
    const int k = (int)std::fmaf(along, 4096.f, 0.5f);
    for (int i = 0; i < 2; ++i) out[i] = a[i] + (int32_t)((int64_t)dir[i] * k >> 12);
}

int32_t stick(float v) { return (int32_t)(v * 4096.f + (v >= 0.f ? 0.5f : -0.5f)); }   // cFixed(float)
}

// cPad::Update for one button: the timer runs 8 frames from the press, unless the last tap's is still on
bool PadTap::update(bool down) {
    const bool pressed = down && !down_;
    if (down && down_ && hold_) --hold_;
    down_ = down;
    if (pressed && recent_) timer_ = 0;
    else if (pressed) { timer_ = 8; hold_ = 7; }
    recent_ = false;
    if (!timer_) return false;
    recent_ = true;
    --timer_;
    if (!down || hold_ == 0) timer_ = 0;
    return !down;
}

uint32_t EngineSabotageApp::now() const { return game_->touchScreen.frontendFrame; }

EngineSabotageApp::Sprite* EngineSabotageApp::add(Set set, int data, int x, int y, bool shown, int list, bool pulse) {
    sprites_.emplace_back();
    Sprite& s = sprites_.back();
    s.set = set;
    s.order = Gui::Sprite::next();
    setData(s, data);
    s.setPos(x, y);
    s.show(shown);
    if (pulse) { s.b68 = true; s.f6C = 1.f; }
    s.setPriority((unsigned)list);
    return &s;
}

void EngineSabotageApp::setData(Sprite& s, int data) {   // cSprite::SetSpriteData
    s.data = data;
    const std::vector<SpriteDef>& d = spriteData[s.set];
    if (data >= 0 && data < (int)d.size()) { s.w = d[(size_t)data].w; s.h = d[(size_t)data].h; }
}

// From cEngineSabotageApp::InitSprites, whose order of creation is the order of drawing within a list. (The original
// also makes three frames of a swinging hammer, three of the cutters closing and two more outlines of a part, and moves
// them about; nothing in the app ever shows them.)
void EngineSabotageApp::initSprites() {
    const auto inset = [](Sprite* s, int a, int b, int c, int d) {
        const int v[4] = {a, b, c, d};
        std::copy(v, v + 4, s->inset);
    };
    cutLine_ = add(kOutlines, 9, 0x1FD, 0x4D, false, 3, true);
    cut_ = add(kEngine, 0, 0x222, 0x62, false, 4);
    partLine_[0] = add(kOutlines, 8, 0x123, 0xB6, false, 2, true);
    damage_[0] = add(kEngine, 5, 0x135, 0xCD, false, 4);
    partLine_[1] = add(kOutlines, 5, 0x99, 0x18B, false, 2, true);
    damage_[1] = add(kEngine, 9, 0xAA, 0x1B4, false, 4);
    partLine_[2] = add(kOutlines, 6, 0x139, 0x1D6, false, 2, true);
    damage_[2] = add(kEngine, 11, 0x15A, 0x1EF, false, 4);
    stab_ = add(kEngine, 2, 0x52, 0xF9, false, 4);
    stabLine_ = add(kOutlines, 1, 0x30, 0xE8, false, 3, true);
    screwdriverIn_ = add(kTools, 10, 0x7D, 0x140, false, 4);
    fishDone_ = add(kEngine, 7, 0x1C7, 0x20A, false, 3);
    inset(cut_, 2, 0, 0, 0);
    inset(damage_[0], 4, 4, -4, 0);
    inset(damage_[1], 2, 0, 0, 0);
    inset(damage_[2], 0, 2, 0, 0);
    inset(stab_, 1, 1, 0, 0);
    tool_[2] = add(kTools, 0, 0x69B, 0x11C, true, 0);
    tool_[1] = add(kTools, 9, 0x56F, 0x173, true, 0);
    tool_[0] = add(kTools, 5, 0x443, 0xEA, true, 0);
    toolLine_[2] = add(kOutlines, 2, 0x689, 0x112, true, 0, true);
    toolLine_[1] = add(kOutlines, 7, 0x560, 0x161, true, 0, true);
    toolLine_[0] = add(kOutlines, 4, 0x45C, 0x110, true, 0, true);
    fishLine_ = add(kOutlines, 3, 0x15E, 0x169, false, 0, true);
    fish_.sprite = add(kTools, 4, 0x172, 0x178, false, 0);
    fish_.limited = fish_.dragging = false;
    fish_.pos[0] = fish_.home[0] = 0x172;
    fish_.pos[1] = fish_.home[1] = 0x178;
    fish_.size[0] = 0x10E;
    fish_.size[1] = 0x88;
    for (Debris& d : debris_) {
        d = Debris{};
        d.sprite = add(kEngine, kDebrisData, 0, 0, false, 0);
    }
    fishTail_ = add(kEngine, 15, 0, 0, false, 3);
    inset(fishTail_, 2, 0, 0, 0);
    stabPrompt_ = add(kEngine, 13, 0x73, 0x140, false, 0);
    inset(stabPrompt_, 2, 2, 0, 0);
}

// The constructor, then cEngineSabotageApp::Init.
// cPdaApp::Init's hiding of the mini HUD is where the HUD is drawn (game.cpp).
// Not ported: the task bar's two calls (the port has no task bar). The vibration: the original's window for it is never made.
void EngineSabotageApp::start(Game& g, const std::vector<SpriteDef> (&sets)[kSets], const CallBack& complete) {
    sprites_.clear();
    game_ = &g;
    for (int i = 0; i < kSets; ++i) spriteData[i] = sets[i];
    complete_ = complete;
    tap_.reset(Host_Pad().connected && Host_Pad().a);
    nextTool = 0;   // PC extra: the original never sets it back, and a second time A would pick no tool any more
    unload = false;
    state_ = kChoose;
    part_ = hits_ = endTimer_ = promptTimer_ = 0;
    need_[0] = 4; need_[1] = 2; need_[2] = 3;
    std::fill(done_, done_ + 4, false);
    stickHeld_ = debrisOn_ = false;
    outlineDelay_ = 0x5A;
    fishFrame_ = 0;
    window_.children.assign(window_.children.size(), nullptr);
    window_.childCount = 0;
    g.widescreen.dir = -1;                       // cCamera::SetWideScreeneffect(false, false, -1)
    g.touchScreen.dragNeedsMove = false;         // gTouchScreen +0x3F
    initSprites();
    window_.addChildControl(&fish_);
    std::vector<uint8_t> directory, backgrounds;   // (as the dumpster's: a word of gGameDir +0x34's table)
    if (Assets_Pak().read(0, directory) && Assets_Pak().read(word(directory, 0x34 / 2), backgrounds))
        bgTexture = word(backgrounds, 0x48);
    if (!directory.empty()) Assets_Pak().read(word(directory, 23), sheetSlots);
    help(g, 0x190);
    slide_ = 1;
    slideStart_ = now();
    g.startMinigameCam(-0xA000);
    active_ = true;
    slideTools();   // (the original's first Process comes before its first picture)
}

// cEngineSabotageApp::DeInit and cPdaApp::Shutdown
void EngineSabotageApp::stop(Game& g) {
    if (!active_) return;
    active_ = unload = false;
    g.hudText.clearHelp();
    g.hudText.appFinished();
    g.widescreen.dir = 1;                        // SetWideScreeneffect(true, false, -1): a script's EndCutscene ends it
    g.touchScreen.dragNeedsMove = true;
    window_.children.assign(window_.children.size(), nullptr);
    window_.childCount = 0;
    sprites_.clear();
    g.restoreCam();
}

void EngineSabotageApp::callTaskComplete() {
    const CallBack cb = complete_;
    complete_ = CallBack{};
    if (cb.valid()) cb.fn();
}

// ---- Process ----

void EngineSabotageApp::process(Game& g, const HostPad& pad) {
    if (!active_) return;
    processing_ = true;
    const bool tap = tap_.update(pad.connected && pad.a);
    if (endTimer_ && --endTimer_ == 0) callTaskComplete();
    if (promptTimer_) {
        if (state_ != kHammering && state_ != kStabbing) promptTimer_ = 0;
        else if (--promptTimer_ == 0 && state_ == kStabbing) stabPrompt_->show(true);
    }
    // the left stick, down positive
    const int32_t x = pad.connected ? stick(pad.lx) : 0, y = pad.connected ? stick(-pad.ly) : 0;
    if (std::fabs(x / 4096.f) < 0.88f && std::fabs(y / 4096.f) < 0.88f) stickHeld_ = false;
    switch (state_) {
    case kChoose: choose(g, tap); break;
    case kPickPart: pickPart(tap, x, y); break;
    case kHammering: hammering(tap); break;
    case kStabbing: stabbing(g, tap); break;
    case kCutting: cutting(g, tap); break;
    case kFishing: fishing(tap); break;
    }
    if (debrisOn_)
        for (Debris& d : debris_) if (d.update(now())) debrisOn_ = false;
    slideTools();
    if (state_ >= kFishing && now() - fishFrame_ >= 6) {   // the fish's tail
        const std::vector<SpriteDef>& d = spriteData[kEngine];
        const int at = fishTail_->data;
        setData(*fishTail_, at < (int)d.size() && (d[(size_t)at].id & 0xFF) == 0xF ? 16 : 15);
        fishFrame_ = now();
    }
    processing_ = false;
}

void EngineSabotageApp::readyFish() {   // its LimitedDirectionInit and SetInteractionCallback
    fish_.limitedDirectionInit(30, 10, 0x1CC, 0x26C);
}

void EngineSabotageApp::choose(Game& g, bool tap) {
    for (int i = 0; i < 3; ++i)
        if (done_[i]) { tool_[i]->alpha = 0.f; toolLine_[i]->show(false); }
    fish_.sprite->alpha = done_[kFish] ? 0.f : 1.f;
    const bool all = done_[kHammer] && done_[kScrewdriver] && done_[kCutters];
    fish_.sprite->show(all);
    fishLine_->show(all);
    if (all) {
        slide_ = 0;
        tool_[2]->setPos(0x295, tool_[2]->pos[1]);
        tool_[1]->setPos(0x169, tool_[1]->pos[1]);
        tool_[0]->setPos(0x3D, tool_[0]->pos[1]);
    }
    int pick = kNoTool;
    TouchScreen& ts = g.touchScreen;
    if (ts.count) {
        static constexpr int kSize[3][2] = {{0x14A, 0x12A}, {0xF3, 0x2C}, {0xC5, 0xB3}};
        const int tx = (uint16_t)ts.last[0], ty = (uint16_t)ts.last[1];
        for (int i = 0; i < 3; ++i) {
            const int l = tool_[i]->pos[0] + tool_[i]->off[0], t = tool_[i]->pos[1] + tool_[i]->off[1];
            if (l < tx && l + kSize[i][0] > tx && t < ty && t + kSize[i][1] > ty) pick = i;
        }
        if (all && (uint32_t)(tx - 0x173) <= 0x10C && (uint32_t)(ty - 0x179) <= 0x86) {
            pick = kFish;
            readyFish();
        }
        ts.debounce();
    }
    if (tap) {
        pick = (int)(nextTool++ & 0xFF);
        if (nextTool == 3) readyFish();
    }
    if (pick > kFish || done_[pick]) return;
    sfx(pick == kFish ? 0x1EF : 0x15E);
    help(g, 0x191 + pick);
    if (pick == kFish) {
        state_ = kFishing;
        partLine_[2]->show(true);
        for (Sprite* s : tool_) s->show(false);
        return;
    }
    if (pick == kHammer) {
        part_ = 0;
        state_ = kPickPart;
        partLine_[0]->show(true);
    } else if (pick == kScrewdriver) {
        state_ = kStabbing;
        stabLine_->show(true);
    } else {
        state_ = kCutting;
        cutLine_->show(true);
    }
    slide_ = 2;
    slideStart_ = now();
    sfx(0x35C);
}

bool EngineSabotageApp::touchOnPart() const {   // (and the touch is used up, on the part or not)
    TouchScreen& ts = game_->touchScreen;
    if (!ts.count) return false;
    const int dx = (uint16_t)ts.last[0] - kPartX[part_], dy = (uint16_t)ts.last[1] - kPartY[part_];
    ts.debounce();
    return dx > -0xA0 && dx < 0xA0 && dy > -0xA0 && dy < 0xA0;
}

void EngineSabotageApp::pickPart(bool tap, int32_t sx, int32_t sy) {
    const float x = sx / 4096.f, y = sy / 4096.f;
    const int old = part_;
    if (!stickHeld_) {
        int to = -1;
        if (x >= 0.88f && part_ == 1 && need_[2]) to = 2;
        else if (x <= -0.88f && need_[1]) to = 1;
        else if (y >= 0.88f) { if (need_[2]) to = 2; }
        else if (y <= -0.88f) { if (need_[0]) to = 0; }
        if (to >= 0) { part_ = to; stickHeld_ = true; }
    }
    if (part_ != old) partLine_[old]->show(false);
    partLine_[part_]->show(true);
    if (touchOnPart() || tap) {
        partLine_[part_]->show(false);
        state_ = kHammering;
        useHammer(*game_);
    }
}

void EngineSabotageApp::hammering(bool tap) {
    if (outlineDelay_) --outlineDelay_;
    else partLine_[part_]->show(true);
    if (touchOnPart() || tap) useHammer(*game_);
}

// cEngineSabotageApp::UseHammer
void EngineSabotageApp::useHammer(Game& g) {
    static constexpr int kSfx[3] = {0x210, 0x211, 0x212};
    static constexpr int kShown[3] = {2, 1, 1}, kWorse[3] = {4, 2, 3};   // the blows that show the damage, then more of it
    promptTimer_ = 0x2D;
    partLine_[part_]->show(false);
    outlineDelay_ = 0x5A;
    ++hits_;
    sfx(kSfx[part_]);
    debrisOn_ = true;
    for (Debris& d : debris_)
        d.emit((uint16_t)g.touchScreen.last[0], (uint16_t)g.touchScreen.last[1], now());
    Sprite& damage = *damage_[part_];
    if (hits_ == kShown[part_]) damage.show(true);
    if (hits_ == kWorse[part_] && damage.data < (int)spriteData[kEngine].size())
        setData(damage, (spriteData[kEngine][(size_t)damage.data].id & 0xFF) + 1);
    if (hits_ < need_[part_]) return;
    need_[part_] = 0;
    hits_ = 0;
    if (need_[0] || need_[1] || need_[2]) {
        do part_ = part_ == 2 ? 0 : part_ + 1; while (!need_[part_]);
        partLine_[part_]->show(true);
        state_ = kPickPart;
        return;
    }
    toolDone(g, kHammer);
}

void EngineSabotageApp::toolDone(Game& g, Tool tool) {
    done_[tool] = true;
    slide_ = 1;
    state_ = kChoose;
    slideStart_ = now();
    sfx(0x35C);
    help(g, 0x190);
}

void EngineSabotageApp::stabbing(Game& g, bool tap) {
    TouchScreen& ts = g.touchScreen;
    bool stab = tap;
    if (ts.count) {
        const int tx = (uint16_t)ts.last[0], ty = (uint16_t)ts.last[1];
        ts.debounce();
        stab = stab || ((uint16_t)(tx + 0x18) <= 0x13E && ty >= 0xB9 && ty < 0x1F8);
    }
    if (!stab) return;
    stickHeld_ = true;
    stabPrompt_->show(false);
    promptTimer_ = 0x2D;
    ++hits_;
    screwdriverIn_->show(true);
    if (hits_ <= 1) stab_->show(true);
    else setData(*stab_, 3);
    sfx(0x2EB);
    if (hits_ != 2) return;
    stabLine_->show(false);
    hits_ = 0;
    toolDone(g, kScrewdriver);
    stabPrompt_->show(false);
}

void EngineSabotageApp::cutting(Game& g, bool tap) {
    TouchScreen& ts = g.touchScreen;
    bool snip = tap;
    if (ts.count) {
        const int tx = (uint16_t)ts.last[0], ty = (uint16_t)ts.last[1];
        ts.debounce();
        snip = snip || ((uint32_t)(tx - 0x1C8) <= 0x13E && ty >= -7 && ty < 0x138);
    }
    if (!snip) return;
    sfx(0x30A);
    cut_->show(true);
    cutLine_->show(false);
    toolDone(g, kCutters);
}

void EngineSabotageApp::fishing(bool tap) {
    if (!tap) return;
    fish_.sprite->show(false);
    fishLine_->show(false);
    fishSabotageComplete();
    callTaskComplete();
}

// cEngineSabotageApp::FishSabotageComplete
void EngineSabotageApp::fishSabotageComplete() {
    fishDone_->show(true);
    fishTail_->show(true);
    fishTail_->setPos(0x1D1, 0x1B8);
    state_ = kDone;
    partLine_[2]->show(false);
    sfx(0x1EF);
    endTimer_ = 0x5A;
}

// cEngineSabotageApp::SlideTools: ten frames
void EngineSabotageApp::slideTools() {
    if (slide_ != 1 && slide_ != 2) return;
    const int32_t d = (int32_t)((now() - slideStart_) << 12), t = d / 10;
    int32_t off;
    if (d >= 0xA00A) { off = slide_ == 1 ? 1000 : 0; slide_ = 0; }
    else off = (slide_ == 1 ? t : 0x1000 - t) * 1000 >> 12;
    for (int i = 0; i < 3; ++i) {
        tool_[i]->setOffset(-off, 0);
        toolLine_[i]->setOffset(-off, 0);
    }
}

// cEngineSabotageDebris::Emit
void EngineSabotageApp::Debris::emit(int x, int y, uint32_t now) {
    sprite->setPos(x, y);
    sprite->show(true);
    vel[0] = (int32_t)Rand32NonCritical(0x258000) - 0x12C000;
    vel[1] = (int32_t)Rand32NonCritical(0x258000) - 0x12C000;
    const int angle = std::max(std::min((int)(atan2f((float)-vel[0], (float)vel[1]) * 10430.f), 0x7FFF), -0x8000);
    sprite->rotation = (int16_t)(0x2000 - angle);
    start = now;
}

// cEngineSabotageDebris::Update
bool EngineSabotageApp::Debris::update(uint32_t now) {
    if (!sprite->shown) return false;
    const int32_t vy = vel[1];
    vel[1] += 0x550;
    sprite->setPos(((int32_t)((uint32_t)sprite->pos[0] << 12) + (int32_t)(((int64_t)vel[0] * 17) >> 9)) >> 12,
                   ((int32_t)((uint32_t)sprite->pos[1] << 12) + (int32_t)(((int64_t)vy * 17) >> 9)) >> 12);
    if (now - start < 3) return false;
    sprite->show(false);
    return true;
}

// ---- the fish (cInteractiveSpriteWindow) ----

void EngineSabotageApp::DragSprite::limitedDirectionInit(int activation, int within, int tx, int ty) {
    tolerance = activation;
    targetTolerance = within;
    target[0] = tx;
    target[1] = ty;
    sprite->setPriority(3);
    limited = true;
}

void EngineSabotageApp::DragSprite::moveTo(int nx, int ny) {   // cInteractiveSpriteWindow::MoveSpriteTo
    pos[0] = nx;
    pos[1] = ny;
    sprite->setPos(nx, ny);
}

// (cEngineSabotageApp has handlers of its own beside these: for a state nothing sets, and to move a sprite that is hidden
// until it is placed anew)
void EngineSabotageApp::DragSprite::onDragStart(const Gui::OnDragParams& p) {
    if (dragging) return;
    Gui::Wnd::onDragStart(p);
    if (!limited) return;
    for (int i = 0; i < 2; ++i)
        if (!(pos[i] - tolerance < p.start[i] && pos[i] + size[i] + tolerance > p.start[i])) return;
    for (int i = 0; i < 2; ++i) grab[i] = p.start[i] - pos[i];
    dragging = true;
    app.fishLine_->show(false);   // cEngineSabotageApp::InteractiveSpriteStarted
}

void EngineSabotageApp::DragSprite::onDrag(const Gui::OnDragParams& p) {
    Gui::Wnd::onDrag(p);
    if (!dragging) return;
    int32_t a[2], b[2], want[2], to[2], old[2];
    for (int i = 0; i < 2; ++i) {
        const int at = (uint16_t)p.end[i];
        if (!(pos[i] - tolerance < at && pos[i] + size[i] + tolerance > at)) return;
        a[i] = home[i] << 12;
        b[i] = target[i] << 12;
        want[i] = (at - grab[i]) << 12;
        old[i] = pos[i] << 12;
    }
    closestPointOnLine(a, b, want, to);
    // it never goes back
    if ((int32_t)length(a[0] - old[0], a[1] - old[1]) < (int32_t)length(a[0] - to[0], a[1] - to[1]))
        moveTo(to[0] >> 12, to[1] >> 12);
    for (int i = 0; i < 2; ++i)
        if (pos[i] - tolerance > target[i] + targetTolerance || pos[i] + size[i] + tolerance < target[i] - targetTolerance) return;
    moveTo(target[0], target[1]);
    dragging = false;
    sprite->show(false);          // cEngineSabotageApp::InteractiveSpriteSucceeded
    app.fishLine_->show(false);
    app.fishSabotageComplete();
}

void EngineSabotageApp::DragSprite::onDragEnd(const Gui::OnDragParams& p) {
    Gui::Wnd::onDragEnd(p);
    dragging = false;
}

// ---- the drawing: cPda::Render with the app running ----

namespace {
int roundQ12(int v) {   // to the nearest, halves away from zero
    if (v >= 1) return (v >> 12) + (v >> 11 & 1);
    const int n = -v;
    return -((n >> 12) + (n >> 11 & 1));
}

int log2Of(int v) {
    int n = 0;
    while ((1 << n) < v) ++n;
    return n;
}

void box(int x0, int y0, int x1, int y1) {   // DrawScreenRect in black
    glDisable(GL_TEXTURE_2D);
    glColor4ub(0, 0, 0, 0xFF);
    glBegin(GL_TRIANGLE_STRIP);
    glVertex2i(x0, y0);
    glVertex2i(x1, y0);
    glVertex2i(x0, y1);
    glVertex2i(x1, y1);
    glEnd();
}
}

unsigned EngineSabotageApp::texture(int id, int& w, int& h) const {
    w = h = 0;
    if (textureOf) return textureOf(id, w, h);
    const unsigned gl = Assets_Texture(id);
    return gl && Assets_TextureSize(id, &w, &h) ? gl : 0;
}

// cEngineSabotageApp::Render at cPda::Render's i, and the background on the PDA's layer 5 (cBg::Render: the whole
// texture, a unit a texel, from the top left)
void EngineSabotageApp::renderLayer(unsigned i, int W, int H) const {
    if (i == 0) {
        const int t = ((W * 3 << 8) / H - 0x400) / 2;
        box(-t, 0, 0x400 + t, 0x300);
    } else if (i == 5) {
        box(0, 0, 0x400, 0x60);
        box(0, 0x2A0, 0x400, 0x300);
    }
    if (i != 1 || bgTexture == 0 || bgTexture == 0xFFFF) return;
    int w, h;
    const unsigned gl = texture(bgTexture, w, h);
    if (!gl) return;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, gl);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(1.f, 1.f, 1.f, 1.f);
    glBegin(GL_TRIANGLE_STRIP);
    for (int k = 0; k < 4; ++k) {
        glTexCoord2f((float)(k & 1), (float)(k >> 1));
        glVertex2i(k & 1 ? w : 0, k >> 1 ? 0x300 - h : 0x300);
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// A sprite as DumpsterApp::refreshSprite draws it, and also turned (CalculateVerts) and with its texture inset
void EngineSabotageApp::refreshSprite(Sprite& s) const {
    if (s.b68) {   // the pulse, hidden or not
        const float phase = s.f6C;
        s.f6C = phase + s.f70;
        s.alpha = std::fma(std::sin(phase), 0.4f, 0.6f);
    }
    const std::vector<SpriteDef>& defs = spriteData[s.set];
    if (!s.shown || s.data < 0 || s.data >= (int)defs.size()) return;
    const SpriteDef& d = defs[(size_t)s.data];
    const float scaled = s.alpha * 255.f;
    const unsigned a = std::min(scaled > 0.f ? (unsigned)scaled : 0u, 0xFFu);
    if (a < 0xF) return;
    int tw, th;
    const int id = word(sheetSlots, d.sheetSlot + 1);
    const unsigned gl = id ? texture(id, tw, th) : 0;
    if (!gl) return;
    const int c0 = fastsin(s.rotation + 0x4000), s0 = fastsin(s.rotation);
    const int cx = c0 * s.scale[0] >> 8, sn = -(s0 * s.scale[1]) >> 8, sc = s0 * s.scale[0] >> 8, cc = c0 * s.scale[1] >> 8;
    const int X = s.pos[0] + s.off[0], Y = s.off[1] - s.pos[1] + 0x300;
    const int ox = d.offX, oy = d.offY, w1 = d.w + 1, h1 = d.h + 1;
    const int across[4] = {-ox, w1 - ox, -ox, w1 - ox}, up[4] = {oy, oy, oy - h1, oy - h1};
    const unsigned su = (unsigned)(11 - log2Of(tw)) & 31, sv = (unsigned)(11 - log2Of(th)) & 31;
    const int u0 = (d.x << su) + s.inset[0], v0 = (d.y << sv) + s.inset[1];
    const int u1 = ((d.x + w1) << su) + s.inset[2], v1 = ((d.y + h1) << sv) + s.inset[3];
    const auto k = [a](unsigned v) { return (GLubyte)(((v * a & 0xFFFF) * 0x8081u) >> 23); };
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, gl);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4ub(k(s.colour & 0xFF), k(s.colour >> 8 & 0xFF), k(s.colour >> 16 & 0xFF), (GLubyte)a);
    glBegin(GL_TRIANGLES);
    for (int i : {0, 1, 2, 1, 3, 2}) {
        glTexCoord2f((int16_t)(i & 1 ? u1 : u0) / 2048.f, (int16_t)(i >> 1 ? v1 : v0) / 2048.f);
        glVertex2i((int16_t)(roundQ12(across[i] * cx + up[i] * sn) + X), (int16_t)(roundQ12(across[i] * sc + up[i] * cc) + Y));
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// The app's ortho mode 0x20: 1024 units across the screen (less the 200 pixels of a very wide one), about the middle.
// Not ported: cSprite's screen restriction, a byte of gGame the port does not keep.
void EngineSabotageApp::render(int W, int H) {
    if (!active_ || W <= 0 || H <= 0) return;
    const double s = ((double)W - PdaExtraWidth(W, H)) / 1024.0;
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_TEXTURE_BIT | GL_CURRENT_BIT);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(512 - W / 2.0 / s, 512 + W / 2.0 / s, 384 - H / 2.0 / s, 384 + H / 2.0 / s, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glViewport(0, 0, W, H);
    glDisable(GL_CULL_FACE);
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    std::vector<Sprite*> list;
    for (unsigned i = 0; i < 7; ++i) {
        renderLayer(i, W, H);
        list.clear();
        for (Sprite& sprite : sprites_)
            if (sprite.list == 6 - i) list.push_back(&sprite);
        std::stable_sort(list.begin(), list.end(), [](const Sprite* a, const Sprite* b) { return a->order < b->order; });
        for (Sprite* sprite : list) refreshSprite(*sprite);
    }
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glPopAttrib();
}
