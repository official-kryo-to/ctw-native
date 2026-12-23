// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cCoverPed (see coverped.h)
#include "script/coverped.h"
#include "game.h"
#include <algorithm>
#include <cmath>

namespace script {

namespace {
int32_t less(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
bool same(const int32_t a[3], const int32_t b[3]) { return std::equal(a, a + 3, b); }
void none(int32_t point[3]) { std::fill(point, point + 3, -0x1000); }
constexpr int32_t kArrive = 0x1000, kNear = 0xF000;
}

int32_t CoverDistance(const Entity& entity, const int32_t point[3]) {
    int32_t at[3];
    if (!entity.IsValid() || !entity.GetPosition(at)) return -0x1000;
    uint64_t sum = 0;
    for (int k = 0; k < 3; ++k) { const int64_t d = less(at[k], point[k]); sum += (uint64_t)(d * d); }
    const double root = std::sqrt((double)sum);   // FCVTZU: unsigned, at most 32 bits
    return (int32_t)(root >= 4294967295. ? 0xFFFFFFFFu : (uint32_t)root);
}

bool BehindNode(const CoverNode& node, const int32_t at[3]) {
    uint64_t dot = 0;
    for (int k = 0; k < 3; ++k) dot += (uint64_t)((int64_t)less(at[k], node.pos[k]) * node.facing[k]);
    return dot >> 43 & 1;   // the sign of the Q12 result
}

// cCoverPed::SetTarget: a ped or the player; anything else leaves the target he has
void CoverPed::SetTarget(const SimpleMover& target) {
    if (target.IsValid() && (target.IsPed() || target.IsPlayer())) target_ = target;
}

bool CoverPed::targetDown() const { return (flags & kTargetMustStand) && !target_.IsStanding() && !target_.InVehicle(); }

// cCoverPed::TargetInRange
bool CoverPed::targetInRange(int32_t range) const {
    int32_t at[3];
    if (!fit() || !target_.IsValid() || !ped_.GetPosition(at)) return false;
    Area area;
    area.SetToCircularArea(*g_, at, range);
    return area.Contains(*g_, target_, 0x1000);
}

// cCoverPed::HasBeenFlanked
bool CoverPed::flanked() const {
    if (!target_.IsValid()) return false;
    if (targetInRange(node_->minDistance)) return true;
    int32_t at[3];
    return target_.GetPosition(at) && BehindNode(*node_, at);
}

// cCoverPed::MoveTo: shooting on the way when he sees the target and it is worth a shot
void CoverPed::moveTo(const int32_t point[3]) {
    if (!fit()) return;
    if (target_.IsValid()) {
        const bool spotted = ped_.HasSpottedEntity(target_);
        if (!targetDown() && spotted) {
            ped_.SetKillStrafe(target_, point, running() | 0x40000 | killFlags());
            return;
        }
    }
    ped_.SetGoTo(point, running());
}

void CoverPed::freeNode() {
    if (node_ && node_->state == CoverNode::kTaken) node_->state = CoverNode::kFree;
    node_ = nullptr;
}

void CoverPed::letGo() {
    stop();
    freeNode();
    if (target_.IsValid()) target_.Release();
    if (ped_.IsValid()) ped_.Release();
}

// cCoverPed::SetDefaultCallbacks, before each state
void CoverPed::setDefaultCallbacks() {
    if (!fit()) return;
    if (target_.IsValid() && target_.IsAlive()) {
        if (hasNode_) later(7, &CoverPed::checkCover);
        if (target_.IsPed()) Ped::Of(*g_, target_.uid()).WhenDead(call(&CoverPed::targetDead));
        else listen([this, told = false]() mutable {   // Entity::WhenDead on the player, for whom the port has no list
            const bool now = !told && g_->player.dead;
            told |= now;
            return now;
        }, [this] { targetDead(); }, 3);
    }
    if (flags & (kDiveFromCars | kAlwaysDiveFromCars)) ped_.WhenCollisionImminent(call(&CoverPed::diveFromCar));
    if (flags & (kDiveFromExplosions | kAlwaysDiveFromExplosions)) ped_.WhenExplosionImminent(call(&CoverPed::diveFromExplosion));
    if (flags & kPanicOnFire) ped_.WhenSetOnFire(call(&CoverPed::panic));
    ped_.WhenDamaged(call(&CoverPed::damaged));
    ped_.WhenDead(call(&CoverPed::died));
}

// ---- the states

void CoverPed::idle() {   // State_Idle
    if (fit()) ped_.SetLookAround(0xFF, 0x40000000, 0);
}

void CoverPed::hasTarget() {   // State_HasTarget
    if (!fit()) return;
    if (!target_.IsValid()) to(&CoverPed::idle);
    else if (node_) to(inCover_ ? &CoverPed::moveFromCover : &CoverPed::outInOpen);
}

void CoverPed::moveFromCover() {   // State_MoveFromCover
    if (!fit() || !node_) return;
    const int type = node_->popOut;
    if (type == kPopOutStand || ((type == kPopOutStandOrOpen || type == kPopOutAny) && RandomInt(0, 100) < 50)) {
        ped_.SetCrouching(false);
        atOpen();
        return;
    }
    int32_t point[3];
    std::copy(node_->open, node_->open + 3, point);
    if ((type == kPopOutBothSides || type == kPopOutAny) && RandomInt(0, 100) < 50)
        for (int k = 0; k < 3; ++k) point[k] = (int32_t)((uint32_t)node_->pos[k] * 2u - (uint32_t)node_->open[k]);
    moveTo(point);
    WhenEntersVicinityOf(*g_, ped_, point, kArrive, call(&CoverPed::atOpen));
}

void CoverPed::outInOpen() {   // State_OutInOpen
    if (!fit()) return;
    if (!target_.IsValid()) {
        ped_.SetLookAround(0xFF, 0x40000000, 0);
        later(0x5A, &CoverPed::goToCover);
        return;
    }
    if (targetDown()) to(&CoverPed::moveToCover);   // (and the time to go back counts all the same)
    else ped_.SetKill(target_, running() | 0x10000000 | killFlags());
    later(RandomInt(waits.inOpen[0], waits.inOpen[1]), &CoverPed::goToCover);
}

void CoverPed::moveToCover() {   // State_MoveToCover
    if (!fit() || !node_) return;
    moveTo(node_->pos);
    WhenEntersVicinityOf(*g_, ped_, node_->pos, kArrive, call(&CoverPed::atCover));
}

void CoverPed::moveToOpen() {   // State_MoveToOpen: the node is before him, so round by its open point
    if (!fit() || !node_) return;
    moveTo(node_->open);
    WhenEntersVicinityOf(*g_, ped_, node_->open, kArrive, call(&CoverPed::goToCover));
}

void CoverPed::waitInCover() {   // State_WaitInCover
    if (!fit() || !node_) return;
    if (!target_.IsValid()) later(0x5A, &CoverPed::goFromCover);
    else if (targetInRange(node_->range)) later(RandomInt(waits.inCover[0], waits.inCover[1]), &CoverPed::goFromCover);
    else WhenEntersVicinityOf(*g_, target_, ped_, node_->range, call(&CoverPed::goFromCover));
}

void CoverPed::hasLostCover() {   // State_HasLostCover: the manager finds him another
    if (!fit()) return;
    hasNode_ = inCover_ = false;
    freeNode();
    if (const auto told = onLostCover) told();
}

void CoverPed::noCoverFound() {   // State_NoCoverFound
    if (!fit()) return;
    hasNode_ = inCover_ = false;
    toldNoCover_ = true;
    node_ = nullptr;
    if (const auto told = onNoCover) told();
    if (!target_.IsValid() || preset_ == kPresetIdle) to(&CoverPed::idle);
    else if (preset_ == kPresetFlee) ped_.SetFlee(target_, 0);
    else if (preset_ == kPresetAttack) to(&CoverPed::attack);
    else if (preset_ == kPresetKill) ped_.SetKill(target_, running() | 0x10000000);
}

void CoverPed::attack() {   // State_Attack: after the target, to stand and fire within 15 units
    if (!fit() || !target_.IsValid()) return;
    if (targetDown()) { later(0x1E, &CoverPed::attack); return; }
    ped_.SetKill(target_, 0x40000 | killFlags());
    if (targetInRange(kNear)) nearTarget();
    else WhenEntersVicinityOf(*g_, ped_, target_, kNear, call(&CoverPed::nearTarget));
}

void CoverPed::dead() {   // State_Dead
    letGo();
    gone_ = true;
}

void CoverPed::finished() {   // State_Finished
    letGo();
    gone_ = false;
}

// ---- the callbacks

void CoverPed::atOpen() {   // Callback_OutInOpen
    if (!fit()) return;
    inCover_ = false;
    if (target_.IsValid()) ped_.TurnTo(target_);
    else if (node_) ped_.SetHeading(node_->angle);
    to(&CoverPed::outInOpen);
}

void CoverPed::atCover() {   // Callback_WaitInCover
    if (!fit() || !node_) return;
    stop();
    ped_.SetPosition(node_->pos, true);
    ped_.SetHeading(node_->angle);
    ped_.SetCrouching(true);
    inCover_ = true;
    if (same(node_->pos, targetNode_)) {
        none(targetNode_);
        if (const auto told = onTargetNode) told();
    }
    to(&CoverPed::waitInCover);
}

void CoverPed::goToCover() { if (fit()) to(&CoverPed::moveToCover); }       // Callback_MoveToCover
void CoverPed::goFromCover() { if (fit()) to(&CoverPed::moveFromCover); }   // Callback_MoveFromCover
void CoverPed::findTarget() { if (fit()) to(&CoverPed::attack); }           // Callback_FindTarget

void CoverPed::nearTarget() {   // Callback_NearTarget
    if (!fit()) return;
    stop();
    setDefaultCallbacks();
    if (!target_.IsValid()) return;
    if (targetDown()) { later(0x1E, &CoverPed::nearTarget); return; }
    ped_.SetKill(target_, 0x10000000);
    WhenLeavesVicinityOf(*g_, ped_, target_, kNear, call(&CoverPed::findTarget));
}

void CoverPed::checkCover() {   // CheckCover, every seven frames with a node
    if (!fit()) return;
    if (!node_ || node_->state == CoverNode::kUnused) { to(&CoverPed::hasLostCover); return; }
    if (flanked()) {
        if (node_->state == CoverNode::kTaken) node_->state = CoverNode::kFree;
        to(&CoverPed::hasLostCover);
        return;
    }
    later(7, &CoverPed::checkCover);
}

void CoverPed::targetDead() {   // Callback_Reset
    if (target_.IsValid()) target_.Release();
    later(1, &CoverPed::resetIdle);
}

void CoverPed::Reset(bool clearOrders) {
    if (!fit()) return;
    toldNoCover_ = hasNode_ = false;
    freeNode();
    for (int i = 0; i < threatCount_; ++i) ped_.AddThreat(threats_[i]);
    if (clearOrders) ped_.ClearAllOrders();
    else to(&CoverPed::idle);
}

void CoverPed::resume() {   // Callback_Resume
    if (!fit()) return;
    if (target_.IsValid()) ped_.TurnTo(target_);
    Reset(false);
}

void CoverPed::panic() {   // CoverPanic (Callback_OnFire): here and there while he burns
    if (!fit()) return;
    stop();
    if (ped_.IsOnFire()) {
        int32_t offset[3] = {0, 0, 0}, point[3];
        offset[0] = RandomInt(-4, 4) * 0x1000;
        offset[1] = RandomInt(-4, 4) * 0x1000;
        if (ped_.GetOffsetInWorldCoords(offset, point)) ped_.SetGoTo(point, 0x60000000);
        later(RandomInt(0x14, 0x1E), &CoverPed::panic);
    } else resume();
    ped_.WhenDead(call(&CoverPed::died));
}

void CoverPed::dive() {   // CoverDive: to one side or the other
    if (!fit()) return;
    stop();
    const bool right = RandomInt(0, 2) != 0;
    int32_t way[3];
    if (ped_.GetRight(way)) {
        if (!right) for (int32_t& w : way) w = -w;
        ped_.SetDive(way, 0);
    }
    ped_.WhenStanding(call(&CoverPed::resume));
    ped_.WhenDead(call(&CoverPed::died));
}

void CoverPed::diveFromCar() {   // Callback_DiveCol
    if (fit() && ((flags & kAlwaysDiveFromCars) || RandomInt(1, 0x65) <= 0x27)) dive();
}

void CoverPed::diveFromExplosion() {   // Callback_DiveExp
    if (fit() && ((flags & kAlwaysDiveFromExplosions) || RandomInt(1, 0x65) <= 0x18)) dive();
}

void CoverPed::damaged() {   // Callback_Damaged: one of his threats who hurts him is his target from then on
    if (!ped_.IsValid()) return;
    if (ped_.GetHealth() < 1) { later(1, &CoverPed::dead); return; }
    if (threatCount_ < 1) return;
    const Entity by = ped_.GetLastDamageBy();
    if (!by.IsValid() || !(by.IsPed() || by.IsPlayer()) || by == target_) return;
    const Pedestrians::Ped* p = by.IsPed() ? g_->peds.find(by.uid()) : nullptr;
    const int type = p ? p->type : 0xD;   // (cWorld::AddPlayer makes the first player's ped type 0xD)
    if (std::find(threats_, threats_ + threatCount_, type) == threats_ + threatCount_) return;
    target_ = SimpleMover(by);
    ped_.ClearThreats();
}

void CoverPed::died() { later(1, &CoverPed::dead); }   // Callback_Dead

}   // namespace script
