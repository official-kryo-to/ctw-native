// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cCoverManager: up to twelve peds of a mission who fight from cover, and up to 32 nodes for it. A mission keeps one as a
// member, calls its tick(game) from its onFrame, and then
//
//     cover_.AddNode(pos, open, heading, script::kPopOutOpen, 0x5000, 0x19000);
//     cover_.AddPed(game, ped, script::kPresetAttack, true);
//     cover_.SetTarget(script::SimpleMover::OfPlayer(game));
//     cover_.start(game);
//
// Each ped takes the nearest free node that has the target in front of it and farther off than he is; without one he does
// his preset action. End lets the peds go and clears the nodes. Positions and distances are Q12.
#pragma once
#include "script/coverped.h"
#include <cstdint>

namespace script {

class CoverManager : public Process {
public:
    static constexpr int kPeds = 12, kNodes = 32;

    // `open` is where he comes out to; minDistance and range as CoverNode has them. False: no room
    bool AddNode(const int32_t pos[3], const int32_t open[3], int heading, int popOut, int32_t minDistance, int32_t range);
    bool RemoveNode(const int32_t pos[3]);   // (no function of the original: its callers have it inline)
    // withoutTarget: he takes a node before he has a target too. False: gone, here already, or no room
    bool AddPed(Game& g, const Ped& ped, int preset, bool withoutTarget);
    bool RemovePed(const Ped& ped);
    bool IsPedInSystem(const Ped& ped) const { return GetPedIndex(ped) >= 0; }
    int GetPedIndex(const Ped& ped) const;                       // -1: he is not here
    bool SetTarget(const SimpleMover& target);                   // for all of them
    bool SetTarget(const Ped& ped, const SimpleMover& target);
    bool SetTargetNode(const Ped& ped, const int32_t pos[3]);    // the node at that place first, if he can have it
    void SetThreat(const Ped& ped, int type);                    // up to three
    void Suspend(bool on);                                       // off: they start again, without a target
    void End();
    void start(Game& g);                                         // SetState(State_Update)
    void tick(Game& g);

    CoverPed& ped(int i) { return peds_[i]; }
    const CoverNode& node(int i) const { return nodes_[i]; }
    int pedCount() const { return pedCount_; }
    int nodeCount() const { return nodeCount_; }

    CoverPed::Waits waits;           // +0x19F8 (kept for the scripts: AddPed gives a ped the same constants)
    bool switchFarNodes = false;     // +0x1A08: the nodes at farDistance from the player or more are not for use
    int32_t farDistance = 0x32000;   // +0x1A0C
    // +0x1A10, what AddPed gives a ped. (The original leaves the bits from 0x80 up as the memory was: clear here.)
    uint32_t flags = 0x75;

private:
    void update();
    void updateNodes();
    void updatePeds();
    int getNode(int ped) const;
    bool isNodeAvailable(int ped, int node) const;
    CoverPed peds_[kPeds];           // +0xE8
    int pedCount_ = 0;               // +0x12E8
    int nextPed_ = 0;                // +0x12EC: -1 when there is no room
    CoverNode nodes_[kNodes];        // +0x12F0
    int nodeCount_ = 0;              // +0x19F0
    int nextNode_ = 0;               // +0x19F4
};

}   // namespace script
