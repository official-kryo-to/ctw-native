// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cCoverManager (see covermanager.h)
#include "script/covermanager.h"
#include "game.h"
#include "pedyoke.h"
#include <algorithm>

namespace script {

// cCoverManager::AddNode: into the first place from the last one used on that is free, and what faces `heading` from there
bool CoverManager::AddNode(const int32_t pos[3], const int32_t open[3], int heading, int popOut, int32_t minDistance, int32_t range) {
    if (nodeCount_ >= kNodes) return false;
    if (nextNode_ < 0) return false;   // (the original would write before its first node)
    CoverNode& n = nodes_[nextNode_];
    std::copy(pos, pos + 3, n.pos);
    std::copy(open, open + 3, n.open);
    n.angle = heading;
    n.minDistance = minDistance;
    n.range = range;
    n.popOut = popOut;
    n.state = CoverNode::kFree;
    // Math::GetLocalOffsetForHeading of (0, 10, 0): the degrees by 0xB6, turned about z
    const int16_t angle = (int16_t)((((uint32_t)heading << 12) >> 12) * 0xB6u);
    n.facing[0] = (int32_t)(((int64_t)fastsinq(angle) * 0xA000) >> 12);
    n.facing[1] = (int32_t)(((int64_t)fastsinq(angle + 0x4000) * 0xA000) >> 12);
    n.facing[2] = 0;
    if (++nodeCount_ >= kNodes) return true;
    const int from = nextNode_;
    for (nextNode_ = from; nextNode_ < kNodes; ++nextNode_) if (nodes_[nextNode_].state == CoverNode::kUnused) return true;
    for (nextNode_ = 0; nextNode_ < from; ++nextNode_) if (nodes_[nextNode_].state == CoverNode::kUnused) return true;
    nextNode_ = -1;
    return true;
}

// The peds that had it find out at their next cCoverPed::CheckCover
bool CoverManager::RemoveNode(const int32_t pos[3]) {
    for (int i = 0; i < kNodes; ++i) {
        CoverNode& n = nodes_[i];
        if (n.state == CoverNode::kUnused || !std::equal(pos, pos + 3, n.pos)) continue;
        n.state = CoverNode::kUnused;
        nextNode_ = std::min(nextNode_, i);
        --nodeCount_;
        return true;
    }
    return false;
}

int CoverManager::GetPedIndex(const Ped& ped) const {
    if (!ped.IsValid()) return -1;
    for (int i = 0; i < kPeds; ++i) if (peds_[i].ped_.IsValid() && peds_[i].ped_ == ped) return i;
    return -1;
}

bool CoverManager::AddPed(Game& g, const Ped& ped, int preset, bool withoutTarget) {
    g_ = &g;
    if (!ped.IsValid() || pedCount_ >= kPeds || IsPedInSystem(ped)) return false;
    if (nextPed_ < 0) return false;   // (the original would write before its first ped)
    CoverPed& c = peds_[nextPed_];
    c.g_ = &g;
    c.ped_ = ped;
    std::fill(c.targetNode_, c.targetNode_ + 3, -0x1000);
    c.run = true;
    c.preset_ = preset;
    c.toldNoCover_ = false;
    c.threatCount_ = 0;
    c.hasNode_ = c.inCover_ = false;
    c.withoutTarget_ = withoutTarget;
    c.gone_ = false;
    c.waits = {};
    c.to(&CoverPed::idle);
    c.flags = flags;   // (after the state, whose callbacks still went by the flags the place had)
    if (++pedCount_ >= kPeds) return true;
    const int from = nextPed_;
    for (nextPed_ = from; nextPed_ < kPeds; ++nextPed_) if (!peds_[nextPed_].fit()) return true;
    for (nextPed_ = 0; nextPed_ < from; ++nextPed_) if (!peds_[nextPed_].fit()) return true;
    nextPed_ = -1;
    return true;
}

bool CoverManager::RemovePed(const Ped& ped) {
    const int i = GetPedIndex(ped);
    if (i < 0) return false;
    peds_[i].to(&CoverPed::finished);
    nextPed_ = std::min(nextPed_, i);
    --pedCount_;
    return true;
}

bool CoverManager::SetTarget(const SimpleMover& target) {
    if (!target.IsValid()) return false;
    for (CoverPed& c : peds_) if (c.fit()) c.SetTarget(target);
    return true;
}

// (For a ped who is not here the original goes on with the index -1, before its first ped: these three leave him out.)
bool CoverManager::SetTarget(const Ped& ped, const SimpleMover& target) {
    const int i = GetPedIndex(ped);
    if (i < 0 || !target.IsValid()) return false;
    peds_[i].SetTarget(target);
    return true;
}

bool CoverManager::SetTargetNode(const Ped& ped, const int32_t pos[3]) {
    const int i = GetPedIndex(ped);
    if (i < 0) return false;
    for (const CoverNode& n : nodes_) {
        if (n.state == CoverNode::kUnused || !std::equal(pos, pos + 3, n.pos)) continue;
        std::copy(pos, pos + 3, peds_[i].targetNode_);
        return true;
    }
    return false;
}

void CoverManager::SetThreat(const Ped& ped, int type) {
    const int i = GetPedIndex(ped);
    if (i < 0 || !peds_[i].fit() || peds_[i].threatCount_ > 2) return;
    peds_[i].ped_.AddThreat(type);
    peds_[i].threats_[peds_[i].threatCount_++] = type;
}

void CoverManager::Suspend(bool on) {
    for (CoverPed& c : peds_) {
        if (!c.fit()) continue;
        c.stop();
        if (c.target_.IsValid()) c.target_.Release();
        c.Reset(on);
    }
    if (on) stop();
    else if (g_) update();
}

void CoverManager::End() {
    for (CoverPed& c : peds_) c.to(&CoverPed::finished);
    setState([this] {   // State_Finished
        for (CoverNode& n : nodes_) n.state = CoverNode::kUnused;
        nodeCount_ = nextNode_ = 0;
        pedCount_ = nextPed_ = 0;
    });
}

void CoverManager::start(Game& g) {
    g_ = &g;
    setState([this] { update(); });
}

void CoverManager::tick(Game& g) {
    g_ = &g;
    poll();
    for (CoverPed& c : peds_) { c.g_ = &g; c.poll(); }
}

void CoverManager::update() {   // State_Update, again every seven frames (Callback_Update)
    updateNodes();
    updatePeds();
    wait(7, [this] { start(*g_); });
}

void CoverManager::updateNodes() {   // UpdateNodes
    if (!switchFarNodes) return;
    const SimpleMover player = SimpleMover::OfPlayer(*g_);
    for (CoverNode& n : nodes_) {
        if (n.state == CoverNode::kUnused) continue;
        if (CoverDistance(player, n.pos) < farDistance) {
            if (n.state == CoverNode::kFar) n.state = CoverNode::kFree;
        } else if (n.state <= CoverNode::kTaken) n.state = CoverNode::kFar;
    }
}

void CoverManager::updatePeds() {   // UpdatePeds: who is dead makes room, who has no node gets one
    for (int i = 0; i < kPeds; ++i) {
        CoverPed& c = peds_[i];
        if (!c.fit()) {
            if (!c.gone_) continue;
            c.to(&CoverPed::finished);
            nextPed_ = std::min(nextPed_, i);
            --pedCount_;
            continue;
        }
        if (!c.target_.IsValid() && !c.withoutTarget_) continue;
        if (c.hasNode_) {
            if (switchFarNodes && c.node_ && c.node_->state == CoverNode::kFar) c.to(&CoverPed::hasLostCover);
            continue;
        }
        const int n = getNode(i);
        if (n < 0) {
            if (!c.toldNoCover_) c.to(&CoverPed::noCoverFound);
            continue;
        }
        nodes_[n].state = CoverNode::kTaken;
        c.hasNode_ = true;
        c.node_ = &nodes_[n];
        int32_t at[3];
        const bool behind = c.ped_.GetPosition(at) && BehindNode(nodes_[n], at);
        c.toldNoCover_ = false;
        c.to(behind ? &CoverPed::moveToCover : &CoverPed::moveToOpen);
    }
}

int CoverManager::getNode(int ped) const {   // GetNode: the one he is to take, or the nearest
    const CoverPed& c = peds_[ped];
    const int32_t* want = c.targetNode_;
    if (want[0] != -0x1000 || want[1] != -0x1000 || want[2] != -0x1000) {
        int n = 0;
        while (n < kNodes && (nodes_[n].state == CoverNode::kUnused || !std::equal(want, want + 3, nodes_[n].pos))) ++n;
        if (n < kNodes && isNodeAvailable(ped, n)) return n;
    }
    int best = -1;
    int32_t nearest = 0;
    for (int n = 0; n < kNodes; ++n) {
        if (!isNodeAvailable(ped, n)) continue;
        const int32_t away = CoverDistance(c.ped_, nodes_[n].pos);
        if (best < 0 || away < nearest) { best = n; nearest = away; }
    }
    return best;
}

bool CoverManager::isNodeAvailable(int ped, int node) const {   // IsNodeAvailable
    const CoverNode& n = nodes_[node];
    if (n.state != CoverNode::kFree) return false;
    const CoverPed& c = peds_[ped];
    if (!c.target_.IsValid()) return true;
    const int32_t his = CoverDistance(c.ped_, n.pos), targets = CoverDistance(c.target_, n.pos);
    int32_t at[3];
    if (n.minDistance >= targets || (c.target_.GetPosition(at) && BehindNode(n, at))) return false;
    return his < targets;
}

}   // namespace script
