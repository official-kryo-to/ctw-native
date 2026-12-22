// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "doors.h"
#include "fixedmath.h"
#include "game.h"
#include "particles.h"
#include "sound.h"
#include "gfx/assets.h"
#include <algorithm>
#include <cstddef>
#include <glad/gl.h>
#include <cmath>

namespace {
// cPropEffectRenderable: the effect list's entry for a prop that draws itself (ManagedRender), in the ordinary
// alpha pass; it goes once the prop has
class PropEffectRenderable : public Emitter {
public:
    explicit PropEffectRenderable(std::weak_ptr<const DoorProp> prop)
        : Emitter(prop.lock()->pos, 0, 0, 0, false), prop_(std::move(prop)) {}
    void process(uint32_t) override { if (prop_.expired()) dying = true; }
    void render(const WorldCamera&) const override {
        if (auto p = prop_.lock()) p->render();
    }
private:
    std::weak_ptr<const DoorProp> prop_;
};

int32_t mul12(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 12); }
int32_t add32(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
int32_t sub32(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
int16_t halfDimension(int32_t value) { return (int16_t)((uint32_t)(int32_t)(int16_t)value >> 1); }
int16_t sine(int angle) { return (int16_t)(sinf((float)angle * 9.587378e-05f) * 4096.f); }
}

std::shared_ptr<DoorProp> DoorProp::create(const int32_t pos[3], int heading, int32_t width, int32_t height, uint8_t hold,
                                           bool open) {
    // Not ported: shared dynamic-prop pool allocation/type checks (native typed shared storage owns script doors).
    auto door = std::make_shared<DoorProp>(pos, heading, width, height, hold);
    TheParticles().add<PropEffectRenderable>(std::weak_ptr<const DoorProp>(door));
    if (open) door->open(true);
    return door;
}

DoorProp::DoorProp(const int32_t p[3], int heading, int32_t width, int32_t height, uint8_t hold)
    : halfWidth_(halfDimension(width)), height_(halfDimension(height)), hold_(hold) {
    for (int k = 0; k < 3; ++k) pos[k] = p[k];
    // The horizontal SetHeading path calls fastsin twice; the cosine argument stays 32 bits after the add.
    const int a = (int16_t)((uint32_t)heading * 0xB6);
    fwd[0] = sine(a);
    fwd[1] = sine(a + 0x4000);
    fwd[2] = 0;
    right[0] = fwd[1];
    right[1] = (int16_t)-fwd[0];
    right[2] = 0;
}

void DoorProp::offsetInWorld(const int32_t l[3], int32_t out[3]) const {
    // the right / forward / up rows, each product >> 12 on its own (up is +z here)
    const int32_t x = l[0], y = l[1], z = l[2]; // the original loads every component before storing the result
    const int32_t px = pos[0], py = pos[1], pz = pos[2];
    out[0] = add32(px, add32(mul12(x, right[0]), mul12(y, fwd[0])));
    out[1] = add32(py, add32(mul12(x, right[1]), mul12(y, fwd[1])));
    out[2] = add32(pz, z);
}

void DoorProp::open(bool autoClose) {
    if (state_ == 3) progress_ = (uint8_t)(100 - progress_);   // turned round while closing
    state_ = 1;
    autoClose_ = autoClose;
}

void DoorProp::close(bool autoClose) {
    if (state_ == 1) progress_ = (uint8_t)(100 - progress_);
    state_ = 3;
    autoClose_ = autoClose;
}

void DoorProp::process() {
    // Not ported: generic prop activation, world-view/time-slice updates and removal flags (native script ownership).
    const uint8_t c = progress_;
    if (c == 0xFF) return;
    if (c == 0) {
        if (autoClose_) state_ = 4;
        else { state_ = 0; progress_ = 100; }
        return;
    }
    if (c <= 50 && state_ == 1) {   // open: hold it, or close by itself
        if (hold_ == 0) {
            if (!autoClose_) { state_ = 2; return; }
        } else {
            state_ = 2;
            if (hold_ - 1 != 0) { hold_ = (uint8_t)(hold_ - 1); return; }
            if (autoClose_) state_ = 3;   // ("auto closing")
            return;
        }
    } else if ((state_ | 2) != 3) return;
    progress_ = c > speed_ ? (uint8_t)(c - speed_) : 0;
}

int32_t DoorProp::openFraction() const {
    const unsigned c = progress_;
    // Both reciprocal-multiply branches join before LSL 1, SXTH and the signed upper clamp.
    uint32_t fraction;
    if (c >= 0x33) fraction = 0x1000u - (uint32_t)(((uint64_t)((c << 12) - 0x32000) * 0x51EB851Fu) >> 36);
    else fraction = (uint32_t)(((uint64_t)(c << 12) * 0x51EB852u) >> 32);
    return std::min((int32_t)(int16_t)(fraction << 1), 0x1000);
}

void DoorProp::render() const {
    if (progress_ == 0 || progress_ == 100) return;
    const int32_t open = openFraction();
    int32_t d[3] = {fwd[0], fwd[1], fwd[2]};
    Normalise3(d);
    const int32_t w = halfWidth_, h = height_;
    const int32_t a = mul12(d[1], 0x266), e = mul12(d[0], 0x266);   // 0.15 along the facing
    const int32_t b = mul12(w, -d[0]), f = mul12(d[1], w);           // half the width to the left
    const int32_t hx = e - f + pos[0], hy = a - b + pos[1];          // the hinge
    const int32_t fx = hx + mul12(2 * f, open), fy = hy + mul12(2 * b, open);   // the free edge
    const int32_t px = e + f + pos[0], py = a + b + pos[1];          // the far side of the doorway
    const float top = (float)((int64_t)h << 5) / 65536.f;            // (z is not the prop's own)
    const float openTop = (float)((((int64_t)h * open) >> 7) & ~0xFLL) / 65536.f;
    int texture = 0;
    uint16_t quad[4], tri[4];
    if (!Assets_EffectSprite(20, texture, quad) || !Assets_EffectSprite(11, texture, tri)) return;
    int tw = 256, th = 256;
    Assets_TextureSize(texture, &tw, &th);
    const GLuint tex = Assets_Texture(texture);
    if (tex) { glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, tex); } else glDisable(GL_TEXTURE_2D);
    glColor4ub(0, 0, 0, 0xFF);   // vertex colour 0xFF000000
    auto vtx = [&](int32_t x, int32_t y, float z, int u, int v) {
        glTexCoord2f(u / (float)tw, v / (float)th);
        glVertex3f(x / 4096.f, y / 4096.f, z);
    };
    glBegin(GL_TRIANGLE_STRIP);   // the opening: the rect turned so its u runs down the door
    vtx(hx, hy, top, quad[0], quad[1]);
    vtx(hx, hy, 0.f, quad[0] + quad[2], quad[1]);
    vtx(fx, fy, top, quad[0], quad[1] + quad[3]);
    vtx(fx, fy, 0.f, quad[0] + quad[2], quad[1] + quad[3]);
    glEnd();
    const int tu = (uint16_t)(tri[0] + (tri[2] >> 1)), tv = (uint16_t)(tri[1] + (tri[3] >> 1));
    glBegin(GL_TRIANGLE_STRIP);
    vtx(px, py, 0.f, tu, tv);
    vtx(hx, hy, 0.f, tu, tv);
    vtx(hx, hy, openTop, tu, tv);
    glEnd();
}

// ---------------------------------------------------------------------------------------------- cDoorHandler

void DoorHandler::start(Game& g, const int32_t pos[3], int heading, Action action, std::function<void()> done,
                        bool placeInside, int32_t height) {
    onPed_ = false;
    ped_ = script::Ped();
    createDoor(g, pos, heading, std::move(done), height);
    doMainStuff(g, action, placeInside);
}

void DoorHandler::start(Game& g, const script::Ped& who, const int32_t pos[3], int heading, Action action,
                        std::function<void()> done, bool placeInside, int32_t height) {
    onPed_ = true;
    ped_ = who;
    createDoor(g, pos, heading, std::move(done), height);
    doMainStuff(g, action, placeInside);
}

bool DoorHandler::where(Game& g, int32_t out[3]) const {
    if (onPed_) return ped_.GetPosition(out);
    std::copy(g.player.pos, g.player.pos + 3, out);
    return true;
}

void DoorHandler::setCollision(Game& g, bool on) {
    if (!onPed_) g.player.collisionProof = !on;
    else if (Pedestrians::Ped* p = ped_.AsPed()) p->body.collisionProof = !on;
}

void DoorHandler::walkTo(Game& g, const int32_t at[3]) {
    if (onPed_) {
        ped_.SetGoTo(at, 0);
        ped_.SetWalking(true);
        return;
    }
    g.scriptWalk.on = true;
    for (int k = 0; k < 3; ++k) g.scriptWalk.target[k] = at[k];
    g.scriptWalk.walking = true;
}

void DoorHandler::createDoor(Game& g, const int32_t pos[3], int heading, std::function<void()> done, int32_t height) {
    // CreateDoor: WorldImpl::CreateDoor(0, false, 2.5 wide, 4 high unless asked otherwise, no hold) (cDoorHandler's +0xF8 / +0xFC / +0x100);
    // it cannot be harmed or targeted, and nothing collides with it
    auto door = DoorProp::create(pos, heading, 0x2800, height, 0, false);
    g.doors.push_back(door);
    door_ = door.get();
    done_ = std::move(done);
}

// cDoorHandler::DoMainStuff: pick the approach point (kFront/kBehind) and the far point (kIn/kOut), make a circular
// area of the enter/leave radius (0x2000 entering, 0x1000 leaving), walk the player to it, and either turn now
// (Location::Contains) or when he next enters a 1-unit vicinity of it.
void DoorHandler::doMainStuff(Game& g, Action action, bool placeInside) {
    // Not ported: DoMainStuff's full SetGoTo/SetIdle AI-order machinery (scriptWalk is the existing native movement path).
    static const int32_t kFront[3] = {0, 0x2000, 0}, kBehind[3] = {0, -0x2000, 0};   // qword_479EF8, qword_47CAB8
    static const int32_t kOut[3] = {0, 0x3000, 0}, kIn[3] = {0, -0x3000, 0};        // qword_478B50, qword_479B00
    int32_t to[3];
    door_->offsetInWorld(action == kEnter ? kFront : kBehind, to);
    door_->offsetInWorld(action == kEnter ? kIn : kOut, through_);
    int32_t area = 0x1000;
    if (action == kEnter) area = 0x2000;
    else if (placeInside) {   // put him inside, facing out (Ped::SetPosition(.., true): the point as it is, at the
        int32_t in[3];                      // door's height)
        door_->offsetInWorld(kIn, in);
        if (onPed_) ped_.SetPosition(in, true);
        else {
            std::copy(in, in + 3, g.player.pos);
            std::fill(g.player.vel, g.player.vel + 3, 0);
        }
        turnTo(g, through_);
    }
    // Ped::SetGoTo + SetWalking (the leaving player also stops colliding), then DoTurn now if he is already in the
    // circle (Area::SetToCircularArea, Location::Contains), else once he is within 1 unit
    walkTo(g, to);
    if (action == kLeave) setCollision(g, false);
    int32_t at[3] = {0, 0, 0};
    where(g, at);
    const int32_t dx = sub32(at[0], to[0]), dy = sub32(at[1], to[1]);
    const int64_t squared = (int64_t)((uint64_t)((int64_t)dx * dx) + (uint64_t)((int64_t)dy * dy));
    const bool contains = squared <= (int64_t)mul12(area, 0x1000) * area;
    // Entry's TBNZ and leave's TBZ both reach DoTurn when contained; leave's taken TBZ goes to the vicinity wait.
    if (contains) {
        stop();
        doTurn(g);
    } else {
        whenNear(to, 0x1000, &DoorHandler::doTurn);
    }
}

void DoorHandler::stop() {
    waitState_ = nullptr;
    nearState_ = nullptr;
}

void DoorHandler::whenNear(const int32_t at[3], int32_t radius, State s) {
    near_[0] = at[0];
    near_[1] = at[1];
    nearR_ = radius;
    nearState_ = s;
}

void DoorHandler::tick(Game& g) {
    // Timed events use an absolute frame deadline. A vicinity callback runs before that frame's timer pass,
    // so a wait it creates must keep its full duration. Stop also invalidates the previous timed callback.
    const bool timed = waitState_ && --waitFrames_ <= 0;
    // cVicinityCallback::Update: inside once r^2 (r x r >> 12, << 12) is at least the 2D distance squared
    int32_t at[3];
    if (nearState_ && where(g, at)) {
        const int64_t dx = sub32(at[0], near_[0]), dy = sub32(at[1], near_[1]);
        const int64_t squared = (int64_t)((uint64_t)(dx * dx) + (uint64_t)(dy * dy));
        if ((int64_t)(int32_t)(((int64_t)nearR_ * nearR_) >> 12) * 0x1000 >= squared) {
            State s = nearState_;
            nearState_ = nullptr;
            (this->*s)(g);
            return;
        }
    }
    if (timed) {
        State s = waitState_;
        waitState_ = nullptr;
        (this->*s)(g);
    }
}

void DoorHandler::turnTo(Game& g, const int32_t at[3]) {   // heading -ATan2(x - tx, ty - y)
    if (onPed_) { ped_.TurnTo(at); return; }
    const int32_t dx = sub32(g.player.pos[0], at[0]), dy = sub32(at[1], g.player.pos[1]);
    const int angle = std::clamp((int)(atan2f((float)dx, (float)dy) * 10430.f), -32768, 32767);
    g.player.setHeading((int16_t)-angle);
}

void DoorHandler::doTurn(Game& g) {   // cDoorHandler::DoTurn: Ped::SetIdle, a frame
    stop();
    state_ = &DoorHandler::doTurn;
    if (onPed_) ped_.SetIdle(0, false);
    else g.scriptWalk.on = false;
    waitThen(1, &DoorHandler::finishTurn);
}

void DoorHandler::finishTurn(Game& g) {   // cDoorHandler::FinishTurn: face the far side, a frame
    stop();
    turnTo(g, through_);
    waitThen(1, &DoorHandler::openDoor);
}

// cDoorHandler::OpenDoor: the open-door animation (only if the ped is male), the door opened at move-speed 2, sfx
// 0x27F, then 5 frames before walking through. (The binary guards the anim with Ped::IsMale; the port's player is
// always male, so startOpenDoorAnim is called unconditionally.)
void DoorHandler::openDoor(Game& g) {
    stop();
    if (!onPed_) g.player.startOpenDoorAnim();
    else if (ped_.IsMale()) ped_.AsPed()->body.startOpenDoorAnim();
    if (door_) {
        door_->open(false);
        TheSound().playResident(0x27F, 0x3C);   // SoundImpl::PlaySimpleSFX(0x27F, 0x3C, ..)
        door_->setSpeed(2);
    }
    waitThen(5, &DoorHandler::finishWalking);
}

void DoorHandler::finishWalking(Game& g) {
    // cDoorHandler::FinishWalking: through the wall to the far side (Ped::SetGoTo flags 0xC00000), closing the door
    // once within 1 unit of it or after 90 frames, whichever comes first. (The binary also calls Ped::SetStopAnim
    // here when the ped is male to end the open-door reaction; the port has no stop-anim hook on Player, so the
    // reaction simply plays through. Cross-file: a Player::setStopAnim hook in player.h would match exactly.)
    // Not ported: the goto's flags 0xC00000 for a script's ped (iAITask's blocked-target branches, see Ped::SetGoTo).
    setCollision(g, false);
    walkTo(g, through_);
    whenNear(through_, 0x1000, &DoorHandler::closeDoor);
    waitThen(0x5A, &DoorHandler::closeDoor);
}

void DoorHandler::closeDoor(Game&) {   // cDoorHandler::CloseDoor: close at move-speed 2, then 15 frames
    stop();
    if (door_) {
        door_->close(false);
        door_->setSpeed(2);
    }
    waitThen(0xF, &DoorHandler::finishClose);
}

void DoorHandler::finishClose(Game& g) {   // cDoorHandler::FinishClose: sfx 0x189, then Finished
    TheSound().playResident(0x189, 0x3C);
    stop();
    finished(g);
}

void DoorHandler::release(Game& g) {
    done_ = nullptr;
    if (active()) finished(g);
}

void DoorHandler::finished(Game& g) {
    // cDoorHandler::Finished: the door is released (and goes), the player collidable again and released, then the
    // callback
    stop();
    state_ = nullptr;
    for (size_t i = 0; i < g.doors.size(); ++i)
        if (g.doors[i].get() == door_) { g.doors.erase(g.doors.begin() + (long)i); break; }
    door_ = nullptr;
    setCollision(g, true);
    ped_.Release();
    onPed_ = false;
    if (auto fn = std::move(done_)) { done_ = nullptr; fn(); }
}
