// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "straightline.h"
#include "game.h"
#include <algorithm>
#include <cmath>

namespace {

int64_t sdiv(int64_t a, int64_t b) { return b ? a / b : 0; }   // (SDIV by 0 gives 0)
int32_t lsr12(int64_t v) { return (int32_t)(uint32_t)((uint64_t)v >> 12); }
uint32_t usqrt(uint64_t v) { return (uint32_t)std::sqrt((double)v); }

// ATan(cFixed): atanf x 10430, truncated, within a short
int32_t atanq(int32_t x) {
    const int32_t a = (int32_t)(std::atan((float)x * (1.f / 4096.f)) * 10430.f);
    return std::max(std::min(a, 0x7FFF), -0x8000);
}

// fastsin: sinf of a 65536-to-the-turn angle (9.587380e-05 a step), truncated to Q12
int32_t fastsin(int32_t a) { return (int32_t)(std::sin((float)a * 9.58738e-05f) * 4096.f); }

// the angle whose cosine is this ratio (Q32): 0x4000 when it rounds to nothing
int32_t acosTerm(int64_t ratio) {
    if (!(ratio & 0xFFFFFFFF00000LL)) return 0x4000;
    const int32_t c = (int32_t)(ratio >> 20);
    const uint32_t s = usqrt((uint64_t)((int64_t)0x1000000 - (int64_t)c * c));
    const int64_t tangent = sdiv((int64_t)s << 32, c);
    return atanq((int32_t)(uint32_t)((uint64_t)tangent >> 20));
}

}   // namespace

PointTarget::PointTarget(const int32_t p[3]) {
    std::copy(p, p + 3, pos_);
}

bool PointTarget::willComplete(const Vehicle& v, uint32_t frame) {
    const int32_t half = v.speed() >> 1;
    int32_t radius = (int32_t)(uint32_t)((uint64_t)((int64_t)half * 0x88) >> 12) + (half < 0xF000 ? 0x3000 : 0x1000);
    if (radius <= 0x1000) radius = 0x1000;
    const int32_t dy0 = (int32_t)((uint32_t)v.pos[1] - (uint32_t)pos_[1]), dx0 = (int32_t)((uint32_t)v.pos[0] - (uint32_t)pos_[0]);
    const uint64_t squared = (uint64_t)(uint32_t)radius * (uint32_t)radius;
    // (SBFX 44 bits, AND ~0xFFF: cFixed<40,24> of the square)
    const int64_t reach = (int64_t)(squared << 20) >> 20 & ~(int64_t)0xFFF;
    if (reach >= (int64_t)dy0 * dy0 + (int64_t)dx0 * dx0) return true;
    const uint32_t decade = frame % 10;
    if (decade == (uint32_t)(flags_ >> 11 & 0xF)) return flags_ >> 10 & 1;
    flags_ = (uint16_t)((flags_ & 0x83FF) | decade << 11);
    if (((frame + (v.uid & 0xFF)) & 7) != 7) return false;   // +0x63, time slice 0
    const int32_t px = v.pos[0], py = v.pos[1];
    const int16_t ux = (int16_t)(uint16_t)((uint32_t)px >> 12), uy = (int16_t)(uint16_t)((uint32_t)py >> 12);
    bool hit = false;
    if (lastX_ != -1 && lastY_ != -1 && lastX_ != ux && lastY_ != uy) {
        const int32_t x0 = (int32_t)((uint32_t)(int32_t)lastX_ << 12), y0 = (int32_t)((uint32_t)(int32_t)lastY_ << 12);
        const int32_t dx = px - x0, dy = py - y0;
        const uint32_t len = usqrt((uint64_t)((int64_t)dy * dy + (int64_t)dx * dx));
        if (len) {
            const int32_t tx = pos_[0] - x0, ty = pos_[1] - y0;
            const int32_t nx = (int32_t)(sdiv((int64_t)dx << 32, (int32_t)len) >> 20);
            const int32_t ny = (int32_t)(sdiv((int64_t)dy << 32, (int32_t)len) >> 20);
            const int32_t along = lsr12((int64_t)nx * tx + (int64_t)ny * ty);
            if (std::abs(along) < (int32_t)len) {
                const int32_t ex = -tx + lsr12((int64_t)along * nx), ey = -ty + lsr12((int64_t)along * ny);
                // (radius x ORBIT_SCALE, at least 20 units)
                if ((int64_t)ex * ex + (int64_t)ey * ey < (int64_t)((uint64_t)0x14000 * 0x14000)) {
                    flags_ |= 0x400;
                    hit = true;
                }
            }
        }
    }
    lastX_ = ux;
    lastY_ = uy;
    return hit;
}

DynamicAvoidance::DynamicAvoidance(const Vehicle& source, const TrafficAvoidance::Intercept& hit, const int32_t target[3]) {
    sum_ = hit.sourceRadius + hit.obstacleRadius;
    std::copy(source.pos, source.pos + 3, at_);
    for (int k = 0; k < 3; ++k) rel_[k] = (int32_t)((uint32_t)hit.obstacle[k] - (uint32_t)at_[k]);
    relLen_ = (int32_t)usqrt((uint64_t)((int64_t)rel_[1] * rel_[1] + (int64_t)rel_[0] * rel_[0] + (int64_t)rel_[2] * rel_[2]));
    int32_t unit[3] = {rel_[0], rel_[1], rel_[2]};
    if (relLen_) for (int k = 0; k < 3; ++k) unit[k] = (int32_t)(uint32_t)((uint64_t)sdiv((int64_t)rel_[k] << 32, relLen_) >> 20);
    if (relLen_ < sum_) {   // they overlap already: from far enough back for them not to
        const int32_t apart = sum_ + 0x199, back = apart - relLen_;
        relLen_ = apart;
        for (int k = 0; k < 3; ++k) {
            const int32_t d = lsr12((int64_t)unit[k] * back);
            rel_[k] += d;
            at_[k] -= d;
        }
    }
    int32_t toTarget[3];
    for (int k = 0; k < 3; ++k) toTarget[k] = (int32_t)((uint32_t)target[k] - (uint32_t)at_[k]);
    targetLen_ = (int32_t)usqrt((uint64_t)((int64_t)toTarget[1] * toTarget[1] + (int64_t)toTarget[0] * toTarget[0] +
                                           (int64_t)toTarget[2] * toTarget[2]));
    for (int k = 0; k < 3; ++k) {
        targetUnit_[k] = targetLen_ ? (int32_t)(uint32_t)((uint64_t)sdiv((int64_t)toTarget[k] << 32, targetLen_) >> 20) : toTarget[k];
        target_[k] = target[k];
    }
}

void DynamicAvoidance::calculate(int32_t out[3], bool& side) const {
    const auto straight = [&] { std::copy(target_, target_ + 3, out); };
    if (relLen_ < sum_) { straight(); return; }
    const uint32_t tangent = usqrt((uint64_t)(((int64_t)sum_ + relLen_) * ((int64_t)relLen_ - sum_)));
    const int32_t a = acosTerm(sdiv((int64_t)tangent << 32, relLen_));
    const int32_t proj = lsr12((int64_t)rel_[1] * targetUnit_[1] + (int64_t)rel_[0] * targetUnit_[0] + (int64_t)rel_[2] * targetUnit_[2]);
    if (proj < 1 || targetLen_ <= proj) { straight(); return; }
    const int32_t along = relLen_ < proj ? relLen_ : proj;
    const int32_t b = acosTerm(sdiv((int64_t)along << 32, relLen_));
    // (a given side, the first argument, is not ported: only ApplyDynamicAvoidance's second try passes one)
    side = (int64_t)rel_[0] * targetUnit_[1] + (int64_t)rel_[1] * -targetUnit_[0] >= 0;
    if ((int16_t)a < (int16_t)b) { straight(); return; }
    const int32_t angle = (int16_t)(a - b);
    int32_t base[3] = {at_[0], at_[1], at_[2]};
    int64_t offset = 0x64000000;
    if (angle < 0x4000) {
        const int32_t sine = fastsin(angle), cosine = fastsin(angle + 0x4000);
        const int32_t t = cosine ? (int32_t)(sine << 12) / cosine : 0;
        const int64_t reach = (int64_t)along * t;
        if (reach < 0x64000001) {
            offset = reach;
            for (int k = 0; k < 3; ++k) base[k] = at_[k] + lsr12((int64_t)targetUnit_[k] * along);
        }
    }
    const int32_t o = (int32_t)(offset >> 12);
    const int32_t ox = lsr12((int64_t)o * targetUnit_[1]), oy = lsr12((int64_t)o * -targetUnit_[0]);
    out[0] = side ? base[0] - ox : base[0] + ox;
    out[1] = side ? base[1] - oy : base[1] + oy;
    out[2] = base[2];
}

bool ApplyDynamicAvoidance(Game& game, const Vehicle& v, int32_t target[3]) {
    if (!((int64_t)v.vel[0] * v.vel[0] + (int64_t)v.vel[1] * v.vel[1] + (int64_t)v.vel[2] * v.vel[2])) return false;
    TrafficAvoidance& avoid = game.traffic.avoidance();
    avoid.setTarget(v.uid, target);   // (iAITask::GetTarget, which ComputeIntercepts asks)
    TrafficAvoidance::Intercept hit;
    if (!avoid.intercept(game, v, hit, true, false)) return false;   // GetIntercept(.., vehicles, no peds, nullptr)
    int64_t toHit = 0, toTarget = 0;
    for (int k = 0; k < 3; ++k) {
        const int64_t h = (int32_t)((uint32_t)hit.source[k] - (uint32_t)v.pos[k]);
        const int64_t t = (int32_t)((uint32_t)target[k] - (uint32_t)v.pos[k]);
        toHit += h * h;
        toTarget += t * t;
    }
    if (toTarget < toHit) return false;   // it gets there first
    bool side = false;
    int32_t aim[3];
    DynamicAvoidance(v, hit, target).calculate(aim, side);
    std::copy(aim, aim + 3, target);
    return true;
}

void StraightLineDriver::setGoTo(const int32_t target[3], uint32_t flags) {
    target_ = PointTarget(target);
    flags_ = flags;
    active_ = true;
    recovery_.newTask();
}

bool StraightLineDriver::process(Game& g, const Vehicle& v, int speed, Vehicle::Controls& yoke) {
    yoke = Vehicle::Controls{};
    // the process manager's stuck record for last frame's movement (cEntity +0x70 bit 3)
    stuck_.update(v, moved_, before_);
    moved_ = false;
    if (!active_ || v.dead()) {   // Process: +0x77 bit 2 clear (cEntity::SetDead), the task over
        active_ = false;
        return true;
    }
    const DrivingProps& props = g.traffic.drivingProps();
    int32_t aim[3] = {target_.pos()[0], target_.pos()[1], target_.pos()[2]};
    bool avoiding = false;
    if (flags_ & kAvoidVehicles) avoiding = ApplyDynamicAvoidance(g, v, aim);
    if (target_.willComplete(v, g.frame)) {   // at the target: on the brakes, and done (sTaskIn +0x23)
        yoke.throttle = -0x1000;
        yoke.noReverse = true;
        active_ = false;
        return true;
    }
    moved_ = true;
    std::copy(v.pos, v.pos + 3, before_);
    if (!props.ok()) return false;
    yoke.steerDirect = true;   // ComputeDrivingIK: +0xA2
    const DrivingData data(v, aim);
    if (recovery_.update(v, props, data, stuck_.stuck, yoke, v.headOnBump)) return false;
    yoke = AIDriving::towards(v, props, aim, speed << 12, nullptr, avoiding);
    return false;
}
