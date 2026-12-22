// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The cover peds take: the places round vehicles that stand still (cDynamicNodeData in gAI), and one ped's hold on one.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

class Game;
class Vehicle;

class CoverNodes {
public:
    struct Side {   // sAICoverMetaData's sSide: the row of places along one side of a node's corner
        int32_t normal[3], base[3], dir[3];   // away from the vehicle, the first place, the way along the row
        int8_t slots;                         // bit n: the place n is taken or is not there
        void slotPos(unsigned slot, int32_t out[3]) const;
    };
    struct Node {
        int16_t x, y;
        int8_t z;
        uint8_t booked;   // bits 0 to 3 the places of the side to the next node, 4 to 7 of the one to the previous
    };
    CoverNodes();
    void turnOn(const Vehicle& car);   // cVehicle::TurnDynamicNodesOn
    void update(const Game& g);        // the nodes of a vehicle that moved, or is gone, go
    bool used(int node) const { return groups_[node >> 2].serial != 0; }
    uint32_t serial(int node) const { return groups_[node >> 2].serial; }
    uint32_t car(int node) const { return groups_[node >> 2].car; }
    void position(int node, int32_t out[3]) const;                          // cBaseNode::Pos
    void side(int node, bool previous, Side& out, int32_t otherNormal[3]) const;   // cFindCover::GetCoverInfo
    void book(int node, bool previous, unsigned slot) { at(node).booked |= bit(previous, slot); }
    void unbook(int node, bool previous, unsigned slot) { at(node).booked &= (uint8_t)~bit(previous, slot); }

private:
    struct Group {
        uint32_t car = 0, serial = 0;   // serial 0: free
        int32_t pos[3]{};
        Node nodes[4]{};
    };
    Group groups_[16];          // 64 nodes, four to a vehicle
    std::vector<int> free_;     // the last one freed goes first
    uint32_t serial_ = 0;
    static uint8_t bit(bool previous, unsigned slot) { return (uint8_t)((previous ? 0x10 : 1) << slot); }
    Node& at(int node) { return groups_[node >> 2].nodes[node & 3]; }
    const Node& at(int node) const { return groups_[node >> 2].nodes[node & 3]; }
};

// The place a ped has booked (cFindCover +0x20, +0x28, +0x41, +0x42): let go with the task that holds it.
struct CoverPlace {
    std::shared_ptr<CoverNodes> nodes;
    int node = 0;
    uint32_t serial = 0;
    bool previous = false;
    unsigned slot = 0;
    CoverPlace(std::shared_ptr<CoverNodes> n, int node, bool previous, unsigned slot);
    CoverPlace(const CoverPlace&) = delete;
    CoverPlace& operator=(const CoverPlace&) = delete;
    ~CoverPlace();
    bool valid() const { return nodes->serial(node) == serial; }
    void stepBack();   // cFindCover::DecCoverSlot
};
