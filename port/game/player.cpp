// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "player.h"
#include "gfx/pedsprites.h"
#include "world/collision.h"
#include "vehicle.h"
#include "random.h"
#include <glad/gl.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

static int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }
static inline int32_t mulq(int64_t a, int64_t b) { return (int32_t)((a * b) >> 12); }

// ATan2(cFixed, cFixed): atan2f * 10430, clamped to a short
static int16_t atan2q(int32_t y, int32_t x) {
    int v = (int)(atan2f((float)y, (float)x) * 10430.f);
    return (int16_t)std::clamp(v, -0x8000, 0x7FFF);
}

static void normalise(int32_t v[3]) {   // Normalise(tv3d)
    double l2 = (double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2];
    if (l2 <= 0) return;
    float inv = 1.f / std::sqrt((float)l2);
    for (int i = 0; i < 3; ++i) {
        float f = inv * (float)v[i];
        v[i] = (int32_t)((f >= 0 ? 0.5f : -0.5f) + f * 4096.f);
    }
}

// PED_BASE_SPEED, the speed per level (DAT_0115f750), the player's hold-type factor (DAT_0115f770[1]),
// PED_BASE_ACCELFRAME >> 12
static const int32_t kBaseSpeed = 819;
static const int32_t kLevelMul[4] = {0, 0x1000, 0x2000, 0x3000};
static const int32_t kSwimMul[4] = {0, 0x1000, 0x2000, 0x2000};   // xmmword_105F760 (from xmmword_468EA0)
static const int32_t kHoldMul = 0x1000;
static const int kAccelFrames = 8;
static const int32_t kGravity = 0x1ED0;   // per frame, units per second

int16_t Player::heading() const { return (int16_t)-atan2q(-fwd[0], fwd[1]); }

int Player::walkFrame() const {
    // Walking-audio branch at 0x6b4cc4: weapon mask 0x3FC1E selects the legs (+0x29C),
    // since these weapons replace the upper cycle (+0x254). The taser does so only in states 1/2.
    const bool weaponLegs = (weaponType >= 0 && weaponType < 20 && ((1u << weaponType) & 0x3FC1Eu)) ||
                            (weaponType == 19 && (weaponState == 1 || weaponState == 2));
    return (weaponLegs || fightIdleFrames_ ? frameLegs_ : frameUpper_) >> 8;
}

int32_t Player::currentSpeed() const {
    if (level_ == 0) return 0;
    const int32_t base=mulq(kBaseSpeed,weaponMovementScale); // native 0x87cd44/0x87cd54, before gait rounding
    if (inWater) return mulq(kSwimMul[level_], base) * 30;   // the swim table, without the hold factor
    int32_t s = mulq(kLevelMul[level_],base);
    if (crouching) s = (int32_t)(((int64_t)s << 11) >> 12);
    if (level_ != 3) s = (int32_t)(((int64_t)s * kHoldMul) >> 12);
    return s * 30;
}

void Player::placeOnGround(Collision* col) {
    if (!col || !col->ok()) return;
    Collision::Ground g = col->ground(pos[0] / 4096.f, pos[1] / 4096.f, pos[2] / 4096.f + 100.f);
    pos[2] = (int32_t)lroundf(g.z * 4096.f);
    vel[2] = 0;
    onGround_ = true;
}

// cPed::UpdateSpeed (the player: no aiming, unarmed)
void Player::updateSpeed(const Input& in) {
    uint32_t turnLimit = (!in.sprint && exhaustion_ < 0xB) ? 19000 : 32000;
    int32_t diff = (int16_t)(heading() - in.heading);
    uint32_t absDiff = (uint32_t)std::abs(diff);
    auto slowDown = [&] {   // LAB_0097fc8c
        if (level_ == 0) slowing_ = false;
        else if (!slowing_) { slowing_ = true; counter_ = 1; }
        else if (counter_ > 2) { counter_ = 0; --level_; }
        else ++counter_;
    };
    auto rampUp = [&] {     // LAB_0097fc40
        bool resetCounter = false;
        if (in.moving && turnLimit <= absDiff) { level_ = 0; resetCounter = true; }   // turning sharply: stop
        else if (slowing_) { slowing_ = false; resetCounter = true; }
        if (resetCounter) counter_ = 0;
        if (level_ == 0) {
            if (counter_ > 1) { ++level_; counter_ = 0; } else ++counter_;
        } else if (counter_ < kAccelFrames) ++counter_;
        else if (level_ < 3) { ++level_; counter_ = 0; }
        else counter_ = 0;
        if (level_ > in.maxLevel) level_ = in.maxLevel;   // yoke +0xAD / +0xAE
    };
    if (!in.moving && !in.sprint && exhaustion_ < 0xB) slowDown();
    else if (!slowing_ || level_ <= 1) rampUp();
    else slowDown();

    // cPlayer: sprint keeps going for 10 frames after the button is released
    if (exhaustion_ == 0) {
        if (in.sprintReleased) exhaustion_ = 10;
    } else {
        int e = exhaustion_ - 1;
        exhaustion_ = (uint8_t)(e == 10 ? 0 : e);
        if (in.sprintReleased) exhaustion_ = 20;
    }
    if (level_ != 3) return;
    bool canRun = !in.sprint && exhaustion_ < 10;
    if (canRun) level_ = 2;                        // no sprint button: top speed is run
    else if (exhaustion_ <= 9) exhaustion_ = 10;
}

// cEntity::TurnTo(short, short)
void Player::turnTo(int16_t target, int16_t maxStep) {
    int16_t cur = atan2q(-fwd[0], fwd[1]);   // = -heading
    int16_t d = (int16_t)(cur + target);
    int16_t step = maxStep;                  // << time slice (0 for the player)
    if (d > step) d = step;
    if (d < -step) d = (int16_t)-step;
    int16_t h = (int16_t)(d - cur);
    fwd[0] = (int16_t)fastsin(h);
    fwd[1] = (int16_t)fastsin(h + 0x4000);
    fwd[2] = 0;
}

void Player::update(const Input& in, Collision* col, const PedSprites* sprites) {
    act(in, sprites);
    advance(col);
}

void Player::act(const Input& in, const PedSprites* sprites) {
    if (reacting()) { actReaction(sprites); return; }
    // cPed::Act
    updateSpeed(in);
    crouching = in.crouch;
    if (!in.taskAnimation) animate(sprites);
    if (onGround_ || inWater) {   // velocity from the facing, only while standing on something or swimming
        int32_t sp = (int32_t)(currentSpeed() * speedScale);
        int32_t v[3] = {mulq(sp, fwd[0]), mulq(sp, fwd[1]), vel[2] + mulq(sp, fwd[2])};
        if (groundNormal[2] != 0x1000) {   // along the slope
            int64_t dot = (int64_t)v[0] * groundNormal[0] + (int64_t)v[1] * groundNormal[1] + (int64_t)groundNormal[2] * v[2];
            int32_t k = (int32_t)(((dot >> 12) * 0xFD800000LL) >> 32);
            for (int i = 0; i < 3; ++i) v[i] -= mulq(k, groundNormal[i]);
            if ((int64_t)v[1] * v[1] + (int64_t)v[0] * v[0] + (int64_t)v[2] * v[2] > 0x640) {
                normalise(v);
                for (int i = 0; i < 3; ++i) v[i] = mulq(v[i], sp);
            }
        }
        vel[0] = v[0]; vel[1] = v[1]; vel[2] = v[2];
    }
    if (in.moving) turnTo(in.heading, 4000);   // cSimpleMover::UpdateForSimpleMovement

}

// cPed::Integrate in the water: climb out at a point ahead (the next position plus 0.7 radius along the motion, taken
// before the collision stops the move), else where it is, onto flat solid ground within 1.5 units of that height with room for a 0.7-radius sphere
void Player::climbAhead() {   // (before ConstrainByCollision, from the velocity the ped tries to move with)
    const int32_t r7 = (int32_t)(((int64_t)kRadius * 0xB33) >> 12);
    int32_t dir[3] = {vel[0], vel[1], vel[2]};
    for (int i = 0; i < 3; ++i) ahead_[i] = pos[i] + (int32_t)(((int64_t)vel[i] * 0x11) >> 9);
    if ((int64_t)dir[0] * dir[0] + (int64_t)dir[1] * dir[1] + (int64_t)dir[2] * dir[2] >= 0x641) normalise(dir);
    for (int i = 0; i < 3; ++i) ahead_[i] += mulq(dir[i], r7);
}

void Player::climbOut(Collision* col) {
    const int32_t r7 = (int32_t)(((int64_t)kRadius * 0xB33) >> 12);
    const int32_t* ahead = ahead_;
    // (the original's point is zero on the first frame in the water, when it was not swimming yet; a ped put
    // straight into the water there would be tested at the world's origin, so the port starts with its position)
    for (int attempt = aheadValid_ ? 0 : 1; attempt < 2; ++attempt) {
        const int32_t p[3] = {attempt ? pos[0] : ahead[0], attempt ? pos[1] : ahead[1], attempt ? pos[2] : ahead[2]};
        const Collision::Ground g = col->ground(p[0] / 4096.f, p[1] / 4096.f, (p[2] + 0x1800) / 4096.f);
        const int32_t gz = (int32_t)lroundf(g.z * 4096.f);
        if (std::abs(gz - p[2]) > 0x17FF || lroundf(g.normal[2] * 4096.f) < 0xFD9 || g.surface == 2) continue;
        const int32_t target[3] = {p[0], p[1], gz + 0x28};
        for (int i = 0; i < 3; ++i) vel[i] = target[i] - pos[i];   // (SetVelocity: the step)
        const int32_t centre[3] = {target[0], target[1], target[2] + r7};
        if (sphereBlocked(col, centre, r7)) continue;
        vel[2] = 0;
        onGround_ = true;
        std::copy(target, target + 3, pos);
        return;
    }
}

// CCollision::GetSphereCollision (flags 0xF00) at rest: any box, cylinder or mesh triangle overlapping the sphere
bool Player::sphereBlocked(Collision* col, const int32_t c[3], int32_t r) {
    Collision::Candidates cand;
    col->candidates(c, r, false, cand);
    int32_t contact[3], n[3], depth;
    for (const Collision::Box* b : cand.boxes) if (Collision::sphereVBox(c, r, *b, contact, n, depth)) return true;
    for (const Collision::TriRef& tr : cand.tris) if (Collision::sphereVTri(c, r, tr, contact, n, depth)) return true;
    for (const Collision::Cyl* cy : cand.cyls) if (Collision::sphereVCylinder(c, r, *cy)) return true;
    return false;
}

void Player::advance(Collision* col, bool avoidWater) {
    swims_ = !avoidWater;
    splashed = false;
    // cPed::Integrate (swimming is not ported: don't let walkers walk into water)
    int32_t before[3] = {pos[0], pos[1], pos[2]};
    integrate(col);
    blockedByWater = false;
    if (avoidWater && !reacting() && col && col->ok()) {
        Collision::Ground g = col->ground(pos[0] / 4096.f, pos[1] / 4096.f, pos[2] / 4096.f + 0.01f);
        if (g.surface == 2 && pos[2] - (int32_t)lroundf(g.z * 4096.f) < 0x999) {
            pos[0] = before[0]; pos[1] = before[1]; pos[2] = before[2];
            vel[0] = vel[1] = vel[2] = 0;
            onGround_ = true;
            blockedByWater = true;
        }
    }
}

void Player::dynamicContact(const int32_t normal[3], const int32_t otherVelocity[3], int32_t depth) {
    // cPedCollisionData::OnDynamicCollision: an impulse in relative velocity,
    // not a positional teleport. Separating contacts do not add energy.
    int64_t dot = 0;
    for (int i = 0; i < 3; ++i) dot += (int64_t)normal[i] * (vel[i] - otherVelocity[i]);
    const int32_t closing = (int32_t)(dot >> 12);
    if (closing >= 0) return;
    const int32_t impulse = (int32_t)(((int64_t)closing * 0x102800000LL) >> 32);
    for (int i = 0; i < 3; ++i) vel[i] += mulq(normal[i], depth) - mulq(normal[i], impulse);
    clearance_ = 0;
}

bool Player::vehicleImpact(const Vehicle& car, const int32_t normal[3], bool isPlayer) {
    if (dead || attached || hidden || invulnerable) return false;
    // cPed::ApplyCollisionEffect: only the vehicle's central width/front can
    // apply damage; the surrounding dynamic sphere is just contact.
    int32_t rel[3]; int64_t across = 0, along = 0, forwardVelocity = 0;
    for (int i = 0; i < 3; ++i) {
        rel[i] = pos[i] - car.pos[i];
        across += (int64_t)rel[i] * car.right[i];
        along += (int64_t)rel[i] * car.fwd[i];
        forwardVelocity += (int64_t)car.vel[i] * car.fwd[i];
    }
    across >>= 12; along >>= 12;
    if (std::abs(across) > car.hx ||
        (forwardVelocity < 0 ? -along : along) * 4096 < 0x4CC000LL - (int64_t)car.hy * 2048 ||
        (std::abs(along) < car.hy - 0x333 && std::abs(across) > (int64_t)car.hx * 3 / 4)) return false;
    int32_t velocity[3]; car.velocityAtWorldPos(pos, velocity);
    int64_t v2 = 0;
    for (int32_t v : velocity) v2 += (int64_t)v * v;
    const int64_t squared = v2 >> 12;
    if (squared <= 0x51000) return false; // 9 units/s, not gentle contact's 1.5 units/s
    const bool high = squared > 0x271000; // 25 units/s
    const int damage = high ? (isPlayer ? 15 : 255)
                            : std::clamp((int)std::sqrt((double)(v2 & ~0xFFFLL)) / 4030, 10, 50) / 2;
    health = std::max(0, health - damage);
    dead = health == 0;
    if (reacting()) return false; // ApplyDamageResponse does not replace an existing cAnimation task
    reactionAge_ = 0;
    if (dead) {
        // SetHealth(0) calls SetDead first. Its pending effect-4 animation is
        // visible to FindTask, so Damage cannot add a second impact task.
        // The default death direction is opposite the current facing.
        reactionForward_ = false;
        reactionPose(2);
        return true;
    }
    int32_t direction[3] = {normal[0], normal[1], 0}; normalise(direction);
    reactionForward_ = (int64_t)direction[0] * fwd[0] + (int64_t)direction[1] * fwd[1] > 0;
    // Damage's animation strength is 20, independently of the damage amount.
    // Physical effect 3 applies a 40-unit/s outward and 20-unit/s upward
    // impulse. In this Android build effect 2 computes a proposed impulse,
    // but returns after SetPos without SetVelocity: preserve contact velocity.
    if (high) {
        for (int i = 0; i < 2; ++i) vel[i] = direction[i] * 40;
        vel[2] = 20 * 4096;
    } else pos[2] += 2 * 4096;
    onGround_ = false; airFrames_ = 1;
    reactionPose(high ? 7 : 14);
    return true;
}

void Player::setArmour(unsigned amount) {
    armour = (int)std::min(amount, 127u);
}

void Player::giveArmour(unsigned amount) {
    // cPlayer::GiveArmour saturates the sum at 127. Keep the wider sum so callers cannot wrap a pickup.
    armour = (int)std::min(uint64_t(std::clamp(armour, 0, 127)) + amount, uint64_t(127));
}

void Player::setHasDoubleArmour(bool enabled) {
    doubleArmour_ = enabled;
    armourHalfTick_ = false; // SetHasDoubleArmour clears the one-point alternation even when re-enabled
}

void Player::setDamagePercentScale(unsigned percent) {
    damagePercentScale_ = (uint8_t)percent;
}

unsigned Player::reduceArmour(unsigned damage) {
    // cPlayer::ReduceArmour / FixDamageForArmour: double armour halves damage before absorption.
    // One-point hits alternate between zero and one, starting with zero (native flags 13 and 14).
    if (doubleArmour_) {
        if (damage >= 2) damage >>= 1;
        else {
            const bool apply = armourHalfTick_;
            armourHalfTick_ = !armourHalfTick_;
            if (!apply) return 0;
        }
    }
    const unsigned available = (unsigned)std::clamp(armour, 0, 127);
    const unsigned absorbed = std::min(damage, available);
    armour = (int)(available - absorbed);
    return damage - absorbed;
}

unsigned Player::fixDamageForArmour(unsigned damage) {
    // cPed::FixDamageForArmour uses an unsigned 32-bit product, division by 100, and a minimum of one
    // for a nonzero incoming hit. Only the cPlayer override also consumes the armour bar.
    const uint32_t product = damage * damagePercentScale_;
    const unsigned scaled = product < 100 && damage ? 1 : product / 100;
    return playerControlled ? reduceArmour(scaled) : scaled;
}

void Player::resetDamageState() {
    health = 127;
    armour = 0;
    damagePercentScale_ = 100;
    setHasDoubleArmour(false);
    dead = false;
    resetReaction();
}

bool Player::takeDamage(int damage, bool bypassArmour) {
    if (dead || attached || hidden || invulnerable) return false;
    if (damage <= 0) return false;
    if (!bypassArmour) damage = (int)fixDamageForArmour((unsigned)damage);
    setHealth((unsigned)std::max(0, health - damage));
    return dead;
}

void Player::setHealth(unsigned amount) {
    health = (int)std::min(amount, 127u);   // cPed::SetHealth stores the byte, 127 at most
    if (amount != 0 || dead) return;        // zero health is cPed::SetDead, once
    dead = true;
    if (reacting()) return;                 // ApplyDamageResponse(4): FindTask(cAnimation) refuses a second one
    reactionAge_ = 0;
    reactionForward_ = false;               // SetDead: ApplyDamageResponse(4) against the facing
    reactionPose(2);
}

bool Player::explosionHit(int damage, const int32_t direction[3]) {
    if (dead || attached || hidden || invulnerable) return false;
    const bool hadReaction = reacting();
    takeDamage(damage);
    if (hadReaction) return false;
    if (dead) return true; // SetDead's effect-4 task takes priority over the blast response
    return applyDamageResponse(2, direction, false, 20);
}

bool Player::waterHit(const int32_t direction[3]) {
    if (dead || attached || hidden || invulnerable) return false;
    return applyDamageResponse(3, direction, false, 20);
}

bool Player::knockedOff(const int32_t direction[3]) {
    if (dead || attached || hidden || invulnerable) return false;
    const bool hadReaction = reacting();
    takeDamage(1);
    if (hadReaction) return false;   // FindTask(cAnimation) refuses a second one
    if (dead) return true;           // SetDead's effect-4 task instead
    return applyDamageResponse(1, direction, false, 20);
}

bool Player::applyDamageResponse(int effect, const int32_t direction[3], bool force, uint8_t strength) {
    // cAnimation::cAnimation turns the eEffect into a state through the table at qword_481F40 (1: 6, 2: 7, 3: 14,
    // 4: 2, 5: 15, 6: 16, 7: 23, 8: 24, 9: 29, 10: 28, 11: 30, otherwise 6).
    // Not ported: the states 15, 16, 23 and 24 (the port has no sprites or physics for them), effect 4, which setHealth(0)
    // starts itself, and the effects 9, 10 and 11 here (createAnimation has their states 29, 28 and 30, for cDazed).
    if (effect < 1 || effect > 3) return false;
    if (!force && reacting()) return false;   // FindTask(cAnimation) refuses a second one
    reactionAge_ = 0;
    // +0x348 bit 4 is set when the damage direction points along the facing
    reactionForward_ = (int64_t)direction[0]*fwd[0] + (int64_t)direction[1]*fwd[1] + (int64_t)direction[2]*fwd[2] > 0;
    // (cAnimation::ApplyPhysicalEffect: (strength << 12) x sin >> 12, then x cPed::PhysicalReactionPercentage's 0x1000)
    if (effect == 1) {   // state 6: its SetupForState applies physical effect 1 along the animation's heading
        const int16_t angle = atan2q(direction[0], direction[1]);
        vel[0] = fastsin(angle) * strength;
        vel[1] = fastsin(angle + 0x4000) * strength;
        vel[2] = Rand16Critical(8) == 0 ? (int32_t)(Rand16Critical(15) << 12) : 0;
        onGround_ = false; airFrames_ = 1;
        reactionPose(6);
    } else if (effect == 2) {   // state 7: ApplyPhysicalEffect(3) uses the animation's heading, not the length or height of the vector
        const int16_t angle = atan2q(direction[0], direction[1]);
        vel[0] = fastsin(angle) * 2 * strength;   // (strength << 13)
        vel[1] = fastsin(angle + 0x4000) * 2 * strength;
        vel[2] = strength * 4096;
        onGround_ = false; airFrames_ = 1;
        reactionPose(7);
    } else {   // state 14, the low knockdown of a slow vehicle hit: its physical effect lifts the body two units, no velocity
        pos[2] += 2 * 4096;
        onGround_ = false; airFrames_ = 1;
        reactionPose(14);
    }
    return true;
}

void Player::reactionPose(int state) {
    reaction_ = state; reactionTicks_ = 0;
    // cAnimation::SetupForState's poses (+0x24 from, +0x25 to) for state 2: 0x303, the fallen pose 3 (Not ported: the
    // other states' poses here)
    if (state == 2) poseFrom_ = poseTo_ = 3;
    if (state == 5) recoveryAge_ = 0;
    // cAnimation::SetupForState: direction relative to the existing facing
    // selects front/back variants; the ped does not snap to face the car.
    int upper = 0x18;
    switch (state) {
    case 6: upper = reactionForward_ ? 0x28 : 0x2A; break;
    case 7: upper = reactionForward_ ? 0x2C : 0x2E; break;
    case 14: upper = reactionForward_ ? 0x32 : 0x30; break;
    case 2: upper = reactionForward_ ? 0x1A : 0x18; break;
    case 5: upper = reactionForward_ ? 0x1E : 0x1C; break;
    case 1: upper = 0x12; break;
    }
    playOneShot(upper, upper + 1, false);
}

bool Player::actReaction(const PedSprites* sprites, bool vehicleAbove, bool onFire, const int32_t* camera) {
    if (!reacting()) return false;
    crouching = false;
    ++reactionTicks_;
    if (reactionAge_ < UINT32_MAX) ++reactionAge_;
    if ((reaction_ == 5 || reaction_ == 1) && recoveryAge_ < UINT32_MAX) ++recoveryAge_;
    if (reaction_ >= 27) return actDaze(sprites, onFire, camera);
    const bool done = stepOneShot(sprites);
    // cAnimation::HandleFrameResets, state 7: while the thrown ped is in the air its sprite does not get past frame
    // 7 (thrown forwards, 0x2C: back four frames) or 5 (backwards, 0x2E: held there); once it is down again the
    // landing sound plays
    bool landed = false;
    if (reaction_ == 7) {
        const int last = reactionForward_ ? 0x700 : 0x500;
        if (frameUpper_ > last) {
            if (!onGround_) frameUpper_ = reactionForward_ ? frameUpper_ - 0x400 : 0x500;
            else landed = true;
        }
    }
    if ((reaction_ == 6 || reaction_ == 7 || reaction_ == 14) && done) reactionPose(2);   // NextState
    else if (reaction_ == 2 && reactionTicks_ >= 30 && !dead && onGround_ && vel[2] <= 0 && !vehicleAbove) reactionPose(5);
    else if (reaction_ == 5 && done) reactionPose(dead ? 2 : 1);
    else if (reaction_ == 1 && done) { if (dead) reactionPose(2); else { resetReaction(); return landed; } }
    dragReaction();
    return landed;
}

void Player::dragReaction() {
    // cAnimation::ApplyPhysics: low fallen sprites use flat drag. Airborne
    // impacts use quadratic drag (4 in the air, 40 on the ground).
    const int64_t v2 = (int64_t)vel[0]*vel[0] + (int64_t)vel[1]*vel[1];
    if (v2 < 0x400000) vel[0] = vel[1] = 0;
    else if (reaction_ == 2 || reaction_ == 5 || reaction_ == 1) {
        const int32_t speed = (int32_t)std::sqrt((double)v2), drag = std::min(speed, 0xAA0);
        for (int i = 0; i < 2; ++i) vel[i] -= mulq((int32_t)((int64_t)vel[i] * 4096 / speed), drag);
    } else {
        const int64_t s = v2 >> 12;
        const int64_t k = std::clamp((((s * 17) >> 9) * (onGround_ ? 40 : 4)) >> 12, (int64_t)0x28, (int64_t)0xFAE);
        for (int i = 0; i < 2; ++i) vel[i] = mulq(vel[i], 4096 - k);
    }
}

void Player::resetReaction() {
    reaction_ = -1; reactionTicks_ = 0; reactionAge_ = recoveryAge_ = 0; oneShotTicks_ = 0;
    animUpper_ = animLegs_ = -1; level_ = counter_ = 0;
    animTurn_ = 0; animFlip_ = false; poseFrom_ = poseTo_ = 0; setupPending_ = false;
}

// cAnimation::cAnimation (the eEffect, direction and strength one) for cDazed's eEffects: the state from qword_481F40
// (9: 29, 10: 28, 11: 30), +0x1E the heading of the direction, +0x21 the strength; the flip (+0x2C), the hold (+0x20) and
// the poses (+0x24) clear, +0x26 1. Its state is set up when the task first runs (cAnimation::Process).
void Player::createAnimation(int effect, const int32_t direction[3], uint8_t strength) {
    static const int kState[3] = {29, 28, 30};
    if (effect < 9 || effect > 11) return;
    reaction_ = kState[effect - 9];
    reactionTicks_ = 0;
    reactionAge_ = 0;
    animHeading_ = (int16_t)-atan2q(-direction[0], direction[1]);
    animStrength_ = strength;
    animTurn_ = 1;
    animFlip_ = false;
    poseFrom_ = poseTo_ = 0;
    setupPending_ = true;
}

// cAnimation::SetupForState for the states of cDazed's animations: ApplyPhysicalEffect(0) first, then the state's one-shot
// pair, turn mode (+0x26) and poses (+0x24 from, +0x25 to). 28 and 29 pick their pair by Rand16Critical(2) and
// cPed::IsOnFire (vtable +0x1E0); 29 also flips its one-shots when Rand16Critical(0), the generator's whole word, is odd.
// The side and quadrant SetupForState's DetermineQuadrants gives are read by none of these states.
void Player::dazePose(int state, bool onFire) {
    // cAnimation::ApplyPhysicalEffect(0): +0x21 units a second along +0x1E, times cPed::PhysicalReactionPercentage
    // ((+0x35E & 7) x 20: cPed::Reset's 5, so 100%; nothing in the port calls Ped::SetPhysicalReactionPercentage), z 0.
    // Its cPed::IsZImpulseEnabled test sets z to 0 again.
    const int64_t percent = 5 * 20;
    const int32_t scale = (int32_t)((uint64_t)((percent << 32) / 100) >> 20);
    const int64_t strength = (int64_t)animStrength_ << 12;
    const int32_t along[2] = {fastsin(animHeading_), fastsin(animHeading_ + 0x4000)};
    for (int i = 0; i < 2; ++i) vel[i] = (int32_t)(((int64_t)(int32_t)((strength * along[i]) >> 12) * scale) >> 12);
    vel[2] = 0;
    int upper = 0x38, legs = 0x39;   // 30: from pose 0 to pose 4 (+0x24 = 0x400)
    poseFrom_ = 0;
    poseTo_ = 4;
    animTurn_ = 1;
    if (state == 27) {   // +0x24 = 0x404
        upper = 0xB2;
        legs = 0xB3;
        poseFrom_ = 4;
    } else if (state == 28) {
        const uint32_t pick = Rand16Critical(2) & 0xFFFF;
        upper = pick == 1 ? (onFire ? 0x108 : 0x106) : (onFire ? 0x109 : 0x107);
        legs = 3;
        poseTo_ = 0;
    } else if (state == 29) {
        animTurn_ = 2;
        const uint32_t pick = Rand16Critical(2) & 0xFFFF;
        upper = pick == 1 ? (onFire ? 0xB8 : 0xAE) : (onFire ? 0xBA : 0xB4);
        legs = pick == 1 ? (onFire ? 0xB9 : 0xAF) : (onFire ? 0xBB : 0xB5);
        poseTo_ = 0;
        if (Rand16Critical(0) & 1) animFlip_ = true;
    }
    reaction_ = state;
    reactionTicks_ = 0;
    // cAnimation::Process: the state's cOneShotAnimationTask (not held: +0x20 is 0), flipped (SetAnimFlipped) by +0x2C
    playOneShot(upper, legs, animFlip_);
}

// cAnimation::Process for the states 27 to 30. The one-shot steps (ProcessSubTask); a finished one calls
// cAnimation::NextState: 29 ends the task, 28 ends it for a living ped (+0x77 bit 2) and becomes 2 for a dead one, 30
// becomes 27 and 27 begins again (2 when dead); a new state is set up and its one-shot stepped in the same frame. Then
// cAnimation::ApplyPhysics, and cPed::Act on the yoke the task leaves: a living ped faces +0x1E (turn mode 1) or
// +0x1E + 0x7FFF (2) at once (+0xAF with +0x84: cEntity::TurnTo(short) through UpdateForSimpleMovement), its velocity
// left to the task (+0x85), its walk rate 0 (ConstrainWalkSpeed(0, 0)). The end of the task shows as reacting() false.
// cAnimation::HandleFrameResets acts on the states 0, 2 and 7 only.
// Not ported: the yoke's +0x81..+0x83, +0x87, +0x98 (+0x2D), +0xB0 / +0x22 and +0xC1 / +0xC2 (the port's Player::Input
// has none of them).
bool Player::actDaze(const PedSprites* sprites, bool onFire, const int32_t* camera) {
    if (setupPending_) {
        setupPending_ = false;
        dazePose(reaction_, onFire);
    }
    bool ended = false;
    while (stepOneShot(sprites)) {
        if (reaction_ == 29 || (reaction_ == 28 && !dead)) {   // NextState returns 0
            ended = true;
            break;
        }
        if (dead) {   // the port's state 2 from here (its ApplyPhysics is dragReaction's)
            // SetupForState(2), DetermineQuadrants: the front variant when +0x1E points along the facing
            reactionForward_ = fastsin(animHeading_) * fwd[0] + fastsin(animHeading_ + 0x4000) * fwd[1] > 0;
            reactionPose(2);
            stepOneShot(sprites);
            dragReaction();
            return false;
        }
        dazePose(27, onFire);
        // (without sprite data the port's one-shot ends at once each time: one new state a frame)
        if (!sprites || !sprites->ok()) break;
    }
    dazePhysics(sprites, camera);
    if (!dead) setHeading(animTurn_ == 2 ? (int16_t)(animHeading_ + 0x7FFF) : animHeading_);
    if (ended) resetReaction();
    return false;
}

// cAnimation::ApplyPhysics for the states 27 to 30: a push along the facing each frame ((f x 5) << 7 >> 16 for 27, 28
// and 30, f x 0xCC0 >> 16 for 29), then the drag: none below 0x400 squared (Q12), the velocity is stopped; flat (at
// most 0xAA0, against the motion) while half the upper sprite's top (cPedSprite::Z, at most 0x1000) is 0x3FF or less;
// quadratic (17 v^2 / 512 x 4 in the air, x 40 on the ground, 0x28 to 0xFAE of 0x1000) above that. z keeps the push.
void Player::dazePhysics(const PedSprites* sprites, const int32_t* camera) {
    int32_t v[3] = {vel[0], vel[1], vel[2]};
    for (int i = 0; i < 3; ++i) v[i] += reaction_ == 29 ? (fwd[i] * 0xCC0) >> 16 : (fwd[i] * 5 * 128) >> 16;
    int32_t half = dazeZ(0, sprites, camera) >> 1;
    if (half >= 0x1000) half = 0x1000;
    if (half < 0) half = 0;
    const int64_t v2 = (int64_t)v[0] * v[0] + (int64_t)v[1] * v[1];
    int32_t out[2] = {0, 0};
    if (v2 < 0x400000) {
    } else if (half <= 0x3FF) {
        const uint32_t speed = (uint32_t)std::sqrt((double)(uint64_t)v2);
        const int32_t drag = (int32_t)speed < 0xAA0 ? (int32_t)speed : 0xAA0;
        for (int i = 0; i < 2; ++i) {
            const int32_t against = (int32_t)((int64_t)((uint64_t)(0u - (uint32_t)v[i]) << 32) / (int32_t)speed >> 20);
            out[i] = (int32_t)((uint32_t)v[i] + (uint32_t)(((int64_t)against * drag) >> 12));
        }
    } else {
        const int64_t s = (int32_t)(v2 >> 12);
        const int32_t square = (int32_t)((s * 17) >> 9);
        int32_t k = (int32_t)(((int64_t)(onGround_ ? 40 : 4) * square) >> 12);
        if (k >= 0xFAE) k = 0xFAE;
        if (k <= 0x28) k = 0x28;
        for (int i = 0; i < 2; ++i) out[i] = (int32_t)(((int64_t)v[i] * (0x1000 - k)) >> 12);
    }
    vel[0] = out[0];
    vel[1] = out[1];
    vel[2] = v[2];
}

// cPedSprite::Z(eZ, position) for the pose the cAnimation set (cPedSprite's mZPositions: per pose the upper body's top
// and bottom, then the legs'). One pose: its height, divided by 1..2 (2 - clamp((6400 - d^2) / 2800, 0, 1)) for a ped more
// than 60 units from the active camera. Two poses: from one to the other by the upper sprite's progress through its
// frames (Q12, to a multiple of 16).
int32_t Player::dazeZ(int eZ, const PedSprites* sprites, const int32_t* camera) const {
    static const int32_t kZ[24] = {0x2000, 0x1800, 0x1000, 0x800, 0x1000, 0xC00, 0x800, 0x4CC, 0x1000, 0x800, 0x199, 0xCC,
                                   0x733, 0x733, 0x733, 0x733, 0x999, 0x4CC, 0x999, 0x4CC, 0x1B33, 0x1800, 0x1800, 0x1800};
    const int32_t from = kZ[poseFrom_ * 4 + eZ], to = kZ[poseTo_ * 4 + eZ];
    if (poseFrom_ == poseTo_) {
        if (!camera) return from;
        int64_t d2 = 0;
        for (int k = 0; k < 3; ++k) {
            const int64_t d = (int32_t)((uint32_t)camera[k] - (uint32_t)pos[k]);
            d2 += d * d;
        }
        const int32_t squared = (int32_t)(uint32_t)((uint64_t)d2 >> 12);
        if (squared <= 0xE10000) return from;
        const float f = ((float)squared * -0.000244140625f + 6400.f) / 2800.f;
        const float clamped = f < 0.f ? 0.f : (f > 1.f ? 1.f : f);
        const int32_t divisor = (int32_t)((1.0 - (double)clamped + 1.0) * 4096.0);
        return (int32_t)(uint32_t)((uint64_t)(((int64_t)from << 32) / divisor) >> 20);
    }
    // (without sprite data the port has no frame count: the first pose)
    const int frames = sprites && sprites->ok() ? sprites->numFrames(animUpper_) : 0;
    int32_t t = 0;
    if (frames > 0)
        t = ((int32_t)(uint32_t)((uint64_t)((int64_t)((uint64_t)(uint16_t)frameUpper_ << 48) / (int32_t)(frames << 12)) >> 20) >> 12) & ~0xF;
    return (int32_t)(uint32_t)((uint64_t)((int64_t)to * t + (int64_t)from * (0x1000 - t)) >> 12);
}

void Player::integrate(Collision* col) {
    // Not ported: Integrate's vehicle-handle/high-altitude recovery, configurable collide masks and virtual
    // movement/standing callbacks (the existing native movement path lacks those object/dispatch interfaces).
    // The force-ground consumer below covers the supported unattached collision-proof movement path.
    int32_t speed = (int32_t)std::sqrt((double)vel[0] * vel[0] + (double)vel[1] * vel[1] + (double)vel[2] * vel[2]);
    int32_t moveLen = (int32_t)(((int64_t)speed * 0x11) >> 9);
    int32_t vz0 = vel[2], z0 = pos[2];
    auto freeMove = [&] { for (int i = 0; i < 3; ++i) pos[i] += (int32_t)(((int64_t)vel[i] * 0x11) >> 9); };
    if (!col || !col->ok()) { freeMove(); if (vz0 != 0 || !onGround_) vel[2] -= kGravity; return; }

    bool full = vz0 != 0;
    if (!full) {   // still clear of everything seen last time: move without testing
        double dx = pos[0] - lastPos_[0], dy = pos[1] - lastPos_[1], dz = pos[2] - lastPos_[2];
        full = clearance_ <= (int32_t)std::sqrt(dx * dx + dy * dy + dz * dz) + moveLen;
    }
    if (!full) {
        freeMove();
        if (!onGround_ && !inWater) vel[2] -= kGravity;   // (no gravity in the water)
    } else {
        bool walkable = false, hit = false;
        aheadValid_ = inWater;
        if (inWater) climbAhead();
        if (collisionProof) {
            freeMove(); // cSimpleMover::Integrate only (not cEntity::IsCollidable)
            // Integrate's +338 bit29 consumer follows this move, before the ordinary ground classification.
            // The attached +6C branch skips it. This is a 2.5-unit probe, not an immediate grounding command.
            if (!attached && forceGround_) {
                const int32_t probeZ = (int32_t)((uint32_t)pos[2] + 0x2800u);
                const Collision::Ground ground = col->ground(pos[0]/4096.f,pos[1]/4096.f,probeZ/4096.f);
                const int32_t groundZ = (int32_t)lroundf(ground.z*4096.f);
                if (groundZ >= (int32_t)0xFFFF8801u) pos[2] = groundZ;
            }
        } else constrainByCollision(col, moveLen, walkable, hit);
        // cPed::Integrate's vertical/full path applies gravity after the
        // constrained move. Being within 0.6 units of ground does not cancel
        // it: that distance marks standing, it is not a vertical impulse.
        const bool appliedGravity = vz0 != 0 && !inWater;
        if (appliedGravity) vel[2] -= kGravity;
        if (vz0 < 0 && hit && std::abs(z0 - pos[2]) < 0x28) walkable = true;
        Collision::Ground g = col->ground(pos[0] / 4096.f, pos[1] / 4096.f, (pos[2] + 0x28) / 4096.f);
        int32_t gz = (int32_t)lroundf(g.z * 4096.f);
        for (int i = 0; i < 3; ++i) groundNormal[i] = (int16_t)lroundf(g.normal[i] * 4096.f);
        if (swims_ && g.surface == 2 && pos[2] - gz < 0x999) {   // in the water: SetInWater(true), not on the ground
            if (!inWater && vz0 <= -0x10000) { splashed = true; vel[2] = 0; }   // fell in: Explosion type 9
            inWater = true;
            onGround_ = false;
            climbOut(col);
        } else if (!walkable || g.surface == 2) {
            inWater = false;
            if (pos[2] - gz < 0x999) onGround_ = true;
            else { if (!appliedGravity) vel[2] -= kGravity; onGround_ = false; }
        } else { inWater = false; onGround_ = true; }
    }
    if (collisionProof) vel[2] = 0;   // (cPed::Integrate: a ped that is not collidable does not fall)
    // cPed::Integrate, player part: one frame of grace when leaving the ground, and a ped hanging still in the
    // air for 10 frames counts as standing
    if (playerControlled && !reacting() && !onGround_ && !inWater) {
        if (airFrames_++ == 0) {
            int32_t v = vel[2] + kGravity;
            vel[2] = v != 0 ? v : vel[2] + 0x1EA8;
            onGround_ = true;
        }
    } else airFrames_ = 0;
    if (playerControlled && !reacting() && !onGround_ && !inWater && std::abs(vel[2]) < 0x1000) {
        if (stuckFrames_ == 10) onGround_ = true;
        else ++stuckFrames_;
        return;
    }
    stuckFrames_ = 0;
}

// cPed::ConstrainByCollision (the static world and stationary vehicles).
void Player::constrainByCollision(Collision* col, int32_t moveLen, bool& walkable, bool& hit) {
    walkable = hit = false;
    const int32_t rS = kSphere;
    int32_t C[3] = {pos[0], pos[1], pos[2] + rS};   // sphere centre
    int32_t Rq = (int32_t)(((int64_t)kRadius * 0xB33 + (int64_t)moveLen * 0x4000) >> 12) + 0x1828;
    int32_t vz0 = vel[2];
    Collision::Candidates cand;
    col->candidates(C, Rq, vz0 != 0, cand);
    for (const Collision::Box& b : obstacles) {   // (the world entity iterator: at most 32, within reach)
        if (cand.boxes.size() >= 0x40) break;
        int64_t dx = b.cx - C[0], dy = b.cy - C[1], dz = b.cz - C[2];
        int64_t rr = (int64_t)Rq + (int32_t)std::sqrt((double)b.hx * b.hx + (double)b.hy * b.hy + (double)b.hz * b.hz);
        if (dx * dx + dy * dy + dz * dz <= rr * rr) cand.boxes.insert(cand.boxes.begin(), &b);
    }

    if (cand.cyls.empty() && cand.tris.empty() && vz0 == 0) {
        bool any = false;
        for (const Collision::Box* b : cand.boxes) {
            int32_t c[3], n[3], d;
            if (Collision::sphereVBox(C, Rq, *b, c, n, d)) { any = true; break; }
        }
        if (!any) {   // nothing near: move freely and remember how much room there is
            clearance_ = Rq - rS;
            lastPos_[0] = pos[0]; lastPos_[1] = pos[1]; lastPos_[2] = pos[2];
            for (int i = 0; i < 3; ++i) pos[i] += (int32_t)(((int64_t)vel[i] * 0x11) >> 9);
            return;
        }
    }
    lastPos_[0] = lastPos_[1] = lastPos_[2] = 0;

    int32_t v[3];   // this frame's move
    for (int i = 0; i < 3; ++i) v[i] = (int32_t)(((int64_t)vel[i] * 0x11) >> 9);
    struct Contact { int32_t p[3]; };
    std::vector<Contact> contacts;
    auto sweep = [&](const int32_t* from, const int32_t* to, int order) -> int32_t {
        // order 0: boxes, cylinders, triangles (the slide loop); 1: boxes, triangles, cylinders (the step down)
        contacts.clear();
        int32_t best = 0x7FFFFFFF;
        auto add = [&](const int32_t* p, int32_t t) {
            if (t > best) return;
            if (t < best) contacts.clear();
            contacts.push_back({{p[0], p[1], p[2]}});
            best = t;
        };
        int32_t p[3], n[3], t;
        auto boxes = [&] { for (const Collision::Box* b : cand.boxes) if (Collision::sweptSphereVBox(from, to, rS, *b, p, t)) add(p, t); };
        auto cyls = [&] { for (const Collision::Cyl* c : cand.cyls) if (Collision::sweptSphereVCylinder(from, to, rS, *c, p, n, t)) add(p, t); };
        auto tris = [&] { for (const Collision::TriRef& tr : cand.tris) if (Collision::sweptSphereVTri(from, to, rS, tr, p, n, t)) add(p, t); };
        boxes();
        if (order == 0) { cyls(); tris(); } else { tris(); cyls(); }
        return best;
    };

    const int iterations = playerControlled ? 3 : 2;   // cPlayer (2 for other peds)
    int32_t frac = 0x1000;
    for (int it = 0; it < iterations; ++it) {
        int32_t E[3];
        for (int i = 0; i < 3; ++i) E[i] = C[i] + mulq(v[i], frac);
        int32_t best = sweep(C, E, 0);
        if (contacts.empty()) { C[0] = E[0]; C[1] = E[1]; C[2] = E[2]; break; }
        int64_t tt = (best > 0x27 || it != iterations - 1) ? best : 0x28;
        int32_t N[3];
        for (int i = 0; i < 3; ++i) N[i] = C[i] + (int32_t)((tt * (E[i] - C[i])) >> 12);
        for (const Contact& ct : contacts) {   // slide: remove the velocity into each contact
            int32_t n[3] = {N[0] - ct.p[0], N[1] - ct.p[1], N[2] - ct.p[2]};
            normalise(n);
            if (std::abs(n[2]) < 0x73F) { n[2] = 0; normalise(n); }   // DAT_0115f788: steep contacts are walls
            hit = true;
            if (n[2] > 0xB33) walkable = true;
            int64_t dot = (int64_t)n[0] * v[0] + (int64_t)n[2] * v[2] + (int64_t)n[1] * v[1];
            for (int i = 0; i < 3; ++i) v[i] += (int32_t)(((int64_t)n[i] * 5) >> 9);
            if (dot < 0) {
                int32_t k = (int32_t)(((dot >> 12) * 0x102800000LL) >> 32);
                for (int i = 0; i < 3; ++i) v[i] -= mulq(k, n[i]);
            }
        }
        C[0] = N[0]; C[1] = N[1]; C[2] = N[2];
        frac -= (int32_t)((tt * frac) >> 12);
    }

    // cPlayer: follow the ground down (sweep 1.5 units down; if everything hit is walkable, go there next frame)
    if (playerControlled && vz0 != 0) {
        int32_t D[3] = {C[0], C[1], C[2] - 0x1800};
        int32_t best = sweep(C, D, 1);
        if (!contacts.empty()) {
            int32_t H[3];
            for (int i = 0; i < 3; ++i) H[i] = C[i] + (int32_t)(((int64_t)(D[i] - C[i]) * best) >> 12);
            bool allWalkable = true;
            for (const Contact& ct : contacts) {
                int32_t n[3] = {H[0] - ct.p[0], H[1] - ct.p[1], H[2] - ct.p[2]};
                normalise(n);
                if (n[2] < 0xB33) { allWalkable = false; break; }
            }
            if (allWalkable) {
                v[2] = (int32_t)(((int64_t)(H[2] - C[2]) * 0x88) >> 12);
                hit = walkable = true;
            }
        }
    }
    // cPlayer: push out of anything still overlapping (a fifth of the depth per frame)
    if (playerControlled) for (const Collision::Box* b : cand.boxes) {
        int32_t c[3], n[3], d;
        if (Collision::sphereVBox(C, rS, *b, c, n, d)) {
            int32_t k = (int32_t)(((int64_t)d * 0x33300000LL) >> 32);
            for (int i = 0; i < 3; ++i) v[i] += mulq(k, n[i]);
        }
    }
    if (playerControlled) for (const Collision::TriRef& tr : cand.tris) {
        int32_t c[3], n[3], d;
        if (Collision::sphereVTri(C, rS, tr, c, n, d)) {
            int32_t k = (int32_t)(((int64_t)d * 0x33300000LL) >> 32);
            for (int i = 0; i < 3; ++i) v[i] += mulq(k, n[i]);
        }
    }
    for (int i = 0; i < 3; ++i) vel[i] = v[i] * 0x1E;
    pos[0] = C[0]; pos[1] = C[1]; pos[2] = C[2] - rS;
}

// cPed::AnimateWalkRunCycle (unarmed, no reactions)
// cPed::AnimateWalkRunCycleWeapons (the player never has +0x210 set: his fire chance is 100): the upper-body
// animation for the held weapon. hold: show its first frame (it was fired this frame); sync: it steps with the
// walk speed like the legs instead of at the fixed rate.
static int weaponUpper(int base, int up, bool moving, int type, int state, uint32_t flags, uint8_t meleeStage, bool& hold, bool& sync, uint8_t& punch) {
    hold = sync = false;
    if (type == 0) {   // fists: a punch (stages 0/1) or the stage-2 special move (roundhouse) while the swing runs
        bool swing = false, fresh = false;
        if (state) {
            const bool later = !(flags & 2) && state != 1;
            if (!(flags & 1)) { swing = true; fresh = !later; }
            else if (!later) { swing = true; fresh = true; }
        } else if (flags & 2) { swing = true; fresh = true; }
        if (!swing) return up;
        if (meleeStage == 2) {
            // cPlayer unarmed combo stage 2 (cPed+0x118D==2): the roundhouse special move plays instead of a punch.
            // Native (observed in libGame.so): cPlayerOnFoot::HandlePlayerSpecialMeele @0x0071c274 queues eState 0x13,
            // cAnimation::SetupForState maps 0x13 -> generic roundhouse anim 0x84, and cOneShotAnimationTask::Process
            // @0x006fbe5c resolves the concrete sprite id as bodySet*0x113 + generic and stores it at cPed+0x2b8->+0x38.
            // GetMeleeAnim @0x0088cf44 itself returns only base+0 at stage>=2, so the 0x197 is NOT from there. The port
            // keeps its base+generic convention (base = bodySet*0x113): generic 0x84 -> concrete 0x197 for the player's
            // body set 1, the id cPlayer::TriggerHitsObjectCallback reads as the roundhouse.
            hold = fresh;
            return base + 0x84;
        }
        if (fresh) punch = ((punch + 1) & 0xFE) ? 0 : punch + 1;
        hold = fresh;
        return base + (punch == 1 ? 243 : 233);
    }
    const bool firing = state == 1 || state == 2 || (flags & 6);
    const bool reloading = state == 4 || (flags & 0x10);
    const bool fireHold = state == 1 || ((flags >> 1) & 1);
    switch (type) {
        case 1: case 2:   // nightstick, baseball bat
            if ((state && (state == 1 || !(flags & 1))) || (flags & 2)) { hold = fireHold; return base + 256; }
            sync = true;
            return base + 257;
        case 3:   // sword
            if ((state && (state == 1 || !(flags & 1))) || (flags & 2)) { hold = fireHold; return base + 232; }
            if (moving) { sync = true; return base + 240; } // native moving hold at 0x87de2c
            return base + 214;
        case 4:   // chainsaw
            if (!state || (flags & 1)) { sync = true; return base + 229; }
            return base + 230;
        case 5: case 7: case 19:   // pistol, revolver, taser
            if (reloading) up = base + 220;
            if (!firing) { hold = (flags >> 1) & 1; return up; }
            hold = fireHold;
            return base + 234;
        case 6:   // twin pistols
            if (firing) return base + 231;
            if (reloading) return base + 221;
            return up;
        case 8: case 9:   // micro SMG, SMG
            if (firing) return base + 239;
            if (reloading) return base + 222;
            sync = true;
            return up;
        case 10: case 11: case 12: {   // shotguns
            int a = base + 238;
            if (!firing) {
                a = base + 223;
                if (!reloading) { sync = true; a = base + 236; }
            }
            hold = fireHold;
            return a;
        }
        case 13: case 14:   // assault rifle, carbine rifle
            if (firing) return base + 237;
            if (!reloading) { sync = true; return base + 236; }
            return base + 222;
        case 15:   // minigun
            if (firing) return base + 242;
            if (!reloading) { sync = true; return base + 241; }
            return base + 223;
        case 16:   // flame thrower
            if (!reloading) { sync = true; return base + 228; }
            return base + 223;
        case 17:   // RPG
            if (!reloading) { sync = true; return base + 227; }
            return base + 224;
        case 18:   // sniper rifle
            if (reloading) return base + 235;
            sync = true;
            return base + 236;
        default:   // the thrown weapons
            return up;
    }
}

bool Player::fightIdle(int& upper, int& legs) { // cPlayer::DoFightIdle
    if (upperAim) fightIdleFrames_=90;
    if (upperAim && (weaponType==5 || weaponType==7 || weaponType==8 || weaponType==9 || weaponType==6)) {
        upper=bodySet*275+(weaponType==6 ? 231 : weaponType==8 || weaponType==9 ? 239 : 234);
        fightIdleFrames_=0;
        return true;
    }
    if (level_==3 || weaponType) { fightIdleFrames_=0;return false; }
    if (!fightIdleFrames_) return false;
    --fightIdleFrames_;
    upper=bodySet*275+104;legs=bodySet*275+105;
    return true;
}

void Player::animate(const PedSprites* sprites) {
    previousUpperFrame_ = frameUpper_ >> 8;
    animationRotation_ = 0;
    oneShotTicks_ = 0;
    if (!sprites || !sprites->ok()) return;
    int base = bodySet * 0x113, up, legs;
    flip_ = false;
    if (inWater) {   // cPed::Act: AnimateSwimCycle instead of the walk cycle
        if (level_ > 3) return;
        up = base + (level_ ? 0x26 : 0xDA);
        legs = base + (level_ ? 0x27 : 0xDB);
        if (up != animUpper_ || legs != animLegs_) {   // the new pair keeps the phase
            const int nOld = animUpper_ >= 0 ? sprites->numFrames(animUpper_) : 0, nNew = sprites->numFrames(up);
            const int f = nOld ? (int)((int64_t)frameUpper_ * nNew * 16 / nOld) : 0;
            animUpper_ = up;
            frameUpper_ = f >> 4;
            const int nLegs = sprites->numFrames(legs);
            if (nNew == nLegs) frameLegs_ = f >> 4;
            else {
                const int nLo = animLegs_ >= 0 ? sprites->numFrames(animLegs_) : 0;
                frameLegs_ = nLo ? (int)((int64_t)frameLegs_ * nLegs * 16 / nLo) >> 4 : 0;
            }
            animLegs_ = legs;
        }
        frameUpper_ = sprites->advance(animUpper_, frameUpper_, 0x88 >> 4);   // (0x88 << timeslice) >> 4
        frameLegs_ = sprites->advance(animLegs_, frameLegs_, 0x88 >> 4);
        return;
    }
    switch (level_) {
        case 1: up = base + 2; legs = base + 3; break;
        case 2: up = base + 4; legs = base + 5; break;
        case 3:
            up = base + (playerControlled ? 160 : 162);
            legs = up + 1; // native class-54 player and ordinary-pedestrian sprint pairs at 0x87e8d4
            break;
        default: up = base; legs = base + 1; break;
    }
    const int locomotionUpper=up,locomotionLegs=legs;
    const bool idlePose=playerControlled && fightIdle(up,legs);
    if (level_) legs=locomotionLegs; // moving peds retain their gait's legs (0x87ea48)
    bool hold = false, sync = false;
    uint8_t punchNext = punch;
    int weaponUp = playerControlled ? weaponUpper(base, up, level_!=0, weaponType, weaponState, weaponFlags, meleeStage, hold, sync, punchNext) : up;
    punch = punchNext;
    if (weaponType==0 && (weaponUp==base+233 || weaponUp==base+243))
        fightIdleFrames_=90; // GetMeleeAnim calls cPlayer::StartFightIdle for each active unarmed swing
    // cPed::AnimateReactionAnims (after the weapons): the door's reaction restarts as 0xC9 and holds the upper body
    // on 0xF5 until that one-shot is done, then ends
    if (doorReaction_ == 0xCA) doorReaction_ = 0xC9;
    else if (doorReaction_ == 0xC9 && upperOneShotDone_) doorReaction_ = 0;
    if (doorReaction_ == 0xC9) weaponUp = base + 0xF5;
    // The fly-kick special move (cPlayerOnFoot::HandlePlayerSpecialMeele @0x0071c274, eState 0x14): a one-shot that
    // overrides the upper body and legs with the fly-kick pair. cAnimation::SetupForState @0x006fd624 maps eState
    // 0x14 -> generic 0x8a (upper) / 0x8b (legs); cOneShotAnimationTask::Process @0x006fbe5c resolves the concrete
    // id as base + generic, so for the player (base = bodySet*0x113, body set 1) the upper id is 0x113 + 0x8a = 0x19d,
    // exactly the id cPlayer::TriggerHitsObjectCallback @0x0088d8e0 reads as the fly-kick (the roundhouse's 0x84 ->
    // 0x197 counterpart). It plays until the one-shot reaches its end (upperOneShotDone_) or the frame cap lapses.
    if (flyKickFrames_) {
        if (animUpper_ == base + 0x8a && upperOneShotDone_) flyKickFrames_ = 0;   // the one-shot played through
        else { weaponUp = base + 0x8a; legs = base + 0x8b; --flyKickFrames_; }
    }
    if (weaponUp != locomotionUpper || idlePose) {   // AnimateWalkRunCycle with a weapon pose: it restarts when it changes and steps at the
        // fixed rate (0x88 >> 4) unless synced with the legs; the legs keep their own cycle
        if (weaponUp != animUpper_) { animUpper_ = weaponUp; frameUpper_ = 0; upperOneShotDone_ = false; }
        if (legs != animLegs_) { animLegs_ = legs; frameLegs_ = 0; }
        const int step = (int)(((int64_t)currentSpeed() * 0x88) >> 16);
        if (level_) frameLegs_ = sprites->advance(animLegs_, frameLegs_, step);
        else if (legs!=locomotionLegs) frameLegs_=sprites->advanceOneFrame(animLegs_,frameLegs_);
        else frameLegs_ = 0;
        // Standing resets before Animate; moving resets after it (native 0x87ed3c / 0x87ed20).
        if (hold && !level_) frameUpper_=0;
        if (!(sync && !level_)) {   // (cPedSprite::AnimateHelper: a one-shot that reaches its end stays done)
            const int upperStep = sync ? step : 0x88 >> 4;
            int end = frameUpper_;
            if (sprites->oneShot(animUpper_) && sprites->advanceOneShot(animUpper_, end, upperStep)) upperOneShotDone_ = true;
            frameUpper_ = sprites->advance(animUpper_, frameUpper_, upperStep);
        }
        if (hold && level_) frameUpper_ = 0;
        return;
    }
    if (level_ == 0) {   // standing: both sprites hold their first frame
        if (up != animUpper_) { animUpper_ = up; frameUpper_ = 0; }
        if (legs != animLegs_) { animLegs_ = legs; frameLegs_ = 0; }
        frameLegs_ = 0;
        if (hold) frameUpper_ = 0;
        return;
    }
    if (up != animUpper_ || legs != animLegs_) {   // switching gait keeps the step phase
        int nOld = animUpper_ >= 0 ? sprites->numFrames(animUpper_) : 0, nNew = sprites->numFrames(up);
        int f = nOld ? (int)((int64_t)frameUpper_ * nNew * 16 / nOld) : 0;
        animUpper_ = up;
        frameUpper_ = f >> 4;
        int nLegs = sprites->numFrames(legs);
        if (nNew == nLegs) frameLegs_ = f >> 4;
        else {
            int nLo = animLegs_ >= 0 ? sprites->numFrames(animLegs_) : 0;
            frameLegs_ = nLo ? (int)((int64_t)frameLegs_ * nLegs * 16 / nLo) >> 4 : 0;
        }
        animLegs_ = legs;
    }
    int step = (int)(((int64_t)currentSpeed() * 0x88) >> 16);
    frameUpper_ = sprites->advance(animUpper_, frameUpper_, step);
    frameLegs_ = sprites->advance(animLegs_, frameLegs_, step);
}

void Player::ride(int upper, int legs, const PedSprites* sprites) {
    animationRotation_ = 0;
    oneShotTicks_ = 0;
    upper += bodySet * 0x113;
    legs += bodySet * 0x113;
    flip_ = false;
    if (upper != animUpper_ || legs != animLegs_) {
        int nOld = animUpper_ >= 0 ? sprites->numFrames(animUpper_) : 0, nNew = sprites->numFrames(upper);
        int f = nOld ? (int)((int64_t)frameUpper_ * nNew * 16 / nOld) : 0;
        animUpper_ = upper;
        frameUpper_ = f >> 4;
        int nLegs = sprites->numFrames(legs);
        if (nNew == nLegs) frameLegs_ = f >> 4;
        else {
            int nLo = animLegs_ >= 0 ? sprites->numFrames(animLegs_) : 0;
            frameLegs_ = nLo ? (int)((int64_t)frameLegs_ * nLegs * 16 / nLo) >> 4 : 0;
        }
        animLegs_ = legs;
    }
    const int step = 0x88 >> 4;   // (0x88 << timeslice) >> 4
    frameUpper_ = sprites->advance(animUpper_, frameUpper_, step);
    frameLegs_ = sprites->advance(animLegs_, frameLegs_, step);
}

void Player::renderRiding(const PedSprites* sprites, const PedLight* light, const int32_t upper[3], const int32_t legs[3], int16_t heading) const {
    if (!sprites || !sprites->ok() || animUpper_ < 0) return;
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 8.f / 256.f);
    const int16_t spriteAngle=(int16_t)(heading+(int16_t)(spriteHeading()-this->heading()));
    float h = -spriteAngle * 3.14159265f / 32768.f;
    float pl[3] = {legs[0] / 4096.f, legs[1] / 4096.f, legs[2] / 4096.f}, pu[3] = {upper[0] / 4096.f, upper[1] / 4096.f, upper[2] / 4096.f};
    sprites->draw(pl, h, animLegs_, frameLegs_, palUpper, palLegs, 0.5f, 0.2998f, light, flip_);
    sprites->draw(pu, h, animUpper_, frameUpper_, palUpper, palUpper, 1.0f, 0.75f, light, flip_, upperParts);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

void Player::setHeading(int16_t h) {
    // Not ported: SetHeading's tilted-matrix orthonormalization and ped cached-forward copy
    // (native Player stores the upright forward vector without those matrix/cache fields).
    fwd[0] = (int16_t)fastsin(h);
    fwd[1] = (int16_t)fastsin((int)h+0x4000);
    fwd[2] = 0;
}

void Player::playOneShot(int upper, int legs, bool flip, bool preserveSpeed) {
    animationRotation_ = 0;
    animUpper_ = upper + bodySet * 0x113;
    animLegs_ = legs + bodySet * 0x113;
    frameUpper_ = frameLegs_ = 0;
    oneShotTicks_ = 0;
    doneUpper_ = doneLegs_ = false;
    flip_ = flip;
    if (!preserveSpeed) level_ = 0;
}

bool Player::stepOneShot(const PedSprites* sprites, bool rounds) {   // cOneShotAnimationTask::Process
    // A one-frame sprite can finish immediately while a replacement mesh's
    // animation still needs to run. This clock follows simulation, even once
    // the sprite holds its final frame; it never advances from rendering.
    if (oneShotTicks_ < UINT32_MAX) ++oneShotTicks_;
    if (!sprites || !sprites->ok()) return true;
    if (doneUpper_ && doneLegs_) return true;
    const int step = 0x88 >> 4;   // (0x88 << timeslice) >> 4
    const auto animate = [&](int anim, int& frame) {   // cPedSprite::AnimateHelper
        if (!rounds || sprites->oneShot(anim)) return sprites->advanceOneShot(anim, frame, step);
        frame = sprites->advance(anim, frame, step);
        return false;
    };
    if (!doneUpper_) doneUpper_ = animate(animUpper_, frameUpper_);
    if (!doneLegs_) doneLegs_ = animate(animLegs_, frameLegs_);
    return false;
}

void Player::holdPair(int upper, int legs, const PedSprites* sprites) {
    playOneShot(upper, legs, flip_, true);
    if (!sprites || !sprites->ok()) return;
    for (int i = 0; i < 2; ++i) frameUpper_ = sprites->advance(animUpper_, frameUpper_, 0x88 >> 4);
}

// The sprites' heights for the cAnimation poses the port keeps (cPedSprite::Z through dazeZ): state 2's 0x303 and the
// states 27 to 30. A dead body's are cPed::RenderDead's (uncut): the upper body's Z(0) + 0x333 for its first layers
// and Z(1) + 0x800 for the rest, the legs' Z(2) + 0x333 and Z(3) + 0x800; a living ped's are cPed::Render's, Z(0) to
// Z(3) as they are. camera: the active camera's position (nullptr: no camera, no distance scaling).
bool Player::poseHeights(const PedSprites* sprites, const int32_t* camera, int32_t z[4]) const {
    if (reaction_ != 2 && reaction_ < 27) return false;
    for (int i = 0; i < 4; ++i) z[i] = dazeZ(i, sprites, camera) + (dead ? (i & 1 ? 0x800 : 0x333) : 0);
    return true;
}

void Player::render(const PedSprites* sprites, const PedLight* light, const int32_t* camera) const {
    if (!sprites || !sprites->ok() || animUpper_ < 0 || hidden) return;
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 8.f / 256.f);
    float p[3];
    posf(p);
    float h = -spriteHeading() * 3.14159265f / 32768.f;   // PedSprites: radians, counter-clockwise
    // cAnimation selects sprite pose 3 while fallen (0x733 high), pose 0
    // for an impact's upper half, and restores the legs first in state 1.
    const int animation = animUpper_ - bodySet * 0x113;
    const bool fallen = reaction_ == 2 || reaction_ == 5 || (!reacting() && (animation == 0x18 || animation == 0x1a));
    const bool lowUpper = fallen || reaction_ == 1;
    const bool lowLegs = fallen || reaction_ == 7 || reaction_ == 14;
    const float low = 0x733 / 4096.f;
    int32_t posed[4];
    // cPed::Render hands a dead ped (+0x77 bit 2 clear) to cPed::RenderDead: the upper sprite, then the legs, both at
    // the ped's position along its facing (the sprite's rotation applied as for any sprite), each with the fade the
    // timer gives (Pedestrians::spriteFades). Not ported: the heights of a dead body in a cAnimation state whose poses
    // the port does not keep (it draws those as a living ped). (Its state, the still body's bleeding and the cut's legs
    // and velocity, is Player::deadBodyStill's and Pedestrians::spriteFades'.)
    // A cut body (bit 21, out of the water: +0x64 bit 1 skips the test) draws no legs once they are off (bit 23). The
    // upper sprite draws by its +0x3A (upperParts) wherever it is drawn (cPedSprite's render reads it).
    // Not ported: where the cut body's halves are drawn: apart at angles from the ped's slot in gGamePoolManager's
    // ped pool, (slot & 31) << 9 and << 11 (the port's peds are a vector whose order is not the pool's).
    const bool noLegs = dead && !inWater && cut && legsOff;
    if (dead && poseHeights(sprites, camera, posed)) {
        sprites->draw(p, h, animUpper_, frameUpper_, palUpper, palUpper, posed[0] / 4096.f, posed[1] / 4096.f, light, flip_,
                      upperParts);
        if (!noLegs)
            sprites->draw(p, h, animLegs_, frameLegs_, palUpper, palLegs, posed[2] / 4096.f, posed[3] / 4096.f, light, flip_);
        glDisable(GL_ALPHA_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_TEXTURE_2D);
        return;
    }
    if (crouching && !dead) {   // cPed::RenderCrouching: the legs along the facing and the upper body along the fire
        for (int i = 0; i < 4; ++i)   // direction, at their heights (cPedSprite::Z) over 2.5; the legs' top for both ends
            posed[i] = (int32_t)((((int64_t)dazeZ(std::min(i, 2), sprites, camera) << 32) / 0x2800) >> 20);
        sprites->draw(p, h, animLegs_, frameLegs_, palUpper, palLegs, posed[2] / 4096.f, posed[3] / 4096.f, light, flip_);
        sprites->draw(p, atan2f((float)-fireDir[0], (float)fireDir[1]), animUpper_, frameUpper_, palUpper, palUpper,
                      posed[0] / 4096.f, posed[1] / 4096.f, light, flip_, upperParts);
        glDisable(GL_ALPHA_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_TEXTURE_2D);
        return;
    }
    if (inWater && !reacting()) {   // AnimateSwimCycle's SetPose(5, 5): cPedSprite's mZPositions pose 5
        sprites->draw(p, h, animLegs_, frameLegs_, palUpper, palLegs, 0x1800 / 4096.f, 0x1800 / 4096.f, light, flip_);
        sprites->draw(p, h, animUpper_, frameUpper_, palUpper, palUpper, 0x1B33 / 4096.f, 0x1800 / 4096.f, light, flip_,
                      upperParts);
        glDisable(GL_ALPHA_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_TEXTURE_2D);
        return;
    }
    float z[4] = {lowUpper ? low : 2.0f, lowUpper ? low : 1.5f, lowLegs ? low : 1.0f, lowLegs ? low : 0.5f};
    // state 2 and the states 27 to 30: the cAnimation's poses
    if (poseHeights(sprites, camera, posed))
        for (int i = 0; i < 4; ++i) z[i] = posed[i] / 4096.f;
    if (!noLegs) sprites->draw(p, h, animLegs_, frameLegs_, palUpper, palLegs, z[2], z[3], light, flip_);
    const float hu = upperAim && !lowUpper ? atan2f((float)-fireDir[0], (float)fireDir[1]) : h;
    sprites->draw(p, hu, animUpper_, frameUpper_, palUpper, palUpper, z[0], z[1], light, flip_, upperParts);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

void Player::stepSpriteFade(int sprite, bool fading) {   // the sprite render's +0x3F step (the counter, not the drawing)
    uint8_t& a = spriteFade[sprite];
    if (fading) { if (a >= 2) a = a - 2 > 1 ? (uint8_t)(a - 2) : 1; }   // SUBS / B.CC, CSINC ..., HI
    else if (a <= 0x1E) a = (uint8_t)((a < 0x1D ? a : 0x1D) + 2);
}

// cPed::RenderDead, before it draws: a body out of the water (cEntity +0x64 bit 1) on the ground (+0x338 bit 9), its
// speed squared >> 12 under 0x3FE66, its upper palette (+0x2AA) not 0xF and its upper sprite's animation (+0x38, the one
// cPedSprite::Animate and SetFrame step: animUpper_) one of
// the body set's (+0x220 x 0x113) + 24, 26, 134, 136 or 0xB0, lies still; at speed 0 (that shifted square 0 or less) it
// stops bleeding (+0x338 bit 10 cleared).
// Not ported: +0x391, which it sets for such a body, for cPed::ManagedRender's immsprite3d 0xFF080068 (the port does not
// draw it); +0x31B, which lets a body off the ground pass the test too (the port has no field for it).
void Player::deadBodyStill() {
    if (inWater || !onGround_) return;
    const int64_t square = (int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2];
    const int32_t speed = (int32_t)((uint64_t)square >> 12);
    if (speed >= 0x3FE66 || palUpper == 0xF) return;
    const int base = bodySet * 0x113;
    const int anim = animUpper_ & 0xFFFF;
    if (anim != base + 24 && anim != base + 26 && anim != base + 134 && anim != base + 136 && anim != base + 0xB0) return;
    if (speed <= 0) bleeding = false;
}

CtwCharacterPose Player::renderPose(const PedSprites* sprites, uint32_t id, int type, uint32_t flags, float alpha) const {
    CtwCharacterPose p{};p.size=sizeof p;p.id=id;p.flags=flags|(attached?CTW_CHARACTER_ATTACHED:0)|(dead?CTW_CHARACTER_DEAD:0)|(flip_?CTW_CHARACTER_FLIPPED:0);
    p.ped_type=type;p.body_set=bodySet;p.speed_level=level_;posf(p.position);p.heading=-heading()*360.f/65536.f;
    p.upper_animation=animUpper_-bodySet*0x113;p.legs_animation=animLegs_-bodySet*0x113;
    const int upper=sprites?sprites->numFrames(animUpper_):0,legs=sprites?sprites->numFrames(animLegs_):0;
    p.upper_phase=upper>1?std::clamp(frameUpper_/(float)((upper-1)*256),0.f,1.f):0;
    p.legs_phase=legs>1?std::clamp(frameLegs_/(float)((legs-1)*256),0.f,1.f):0;
    p.one_shot_seconds = oneShotTicks_ ? (oneShotTicks_ - 1 + std::clamp(alpha, 0.f, 1.f)) / 30.f : 0;
    p.reaction_state = reaction_;
    p.reaction_seconds = reactionAge_ ? (reactionAge_ - 1 + std::clamp(alpha, 0.f, 1.f)) / 30.f : 0;
    if (reacting()) p.flags |= CTW_CHARACTER_KNOCKED_DOWN;
    if (reacting() && reactionForward_) p.flags |= CTW_CHARACTER_FALL_FORWARD;
    p.recovery_seconds = recoveryAge_ ? (recoveryAge_ - 1 + std::clamp(alpha, 0.f, 1.f)) / 30.f : 0;
    return p;
}
