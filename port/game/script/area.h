// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The script's places: Location (a counted handle on an iPosition) and Area (one whose iPosition is an
// sAreaPrimitive), and what an entity's cEntityListener does with them: WhenEnters, WhenLeaves, WhenFullyInside,
// WhenFullyOutside and the vicinity callbacks. Positions and lengths are Q12.
//
// A mission hands over its ScriptProcess::call(fn), so Stop ends the callback; until then an area callback fires at
// each crossing, and a vicinity callback at every frame it holds. They are queued on gEventManager like any event, and
// so run at the start of the next frame.
#pragma once
#include "events.h"
#include <cstdint>
#include <memory>
#include <vector>

class Game;

namespace script {

struct PropBody;

// The script's handle on an entity (Entity +8): what it is and its uid (peds and vehicles count theirs apart)
struct EntityRef {
    enum Kind : uint8_t { kNone, kPlayer, kPed, kVehicle, kPickup, kProp };
    Kind kind = kNone;
    uint32_t uid = 0;
    static EntityRef player() { return {kPlayer, 0}; }
    static EntityRef ped(uint32_t uid) { return {kPed, uid}; }
    static EntityRef vehicle(uint32_t uid) { return {kVehicle, uid}; }
    static EntityRef pickup(uint32_t uid) { return {kPickup, uid}; }
    static EntityRef prop(uint32_t uid) { return {kProp, uid}; }   // (prop.h)
    bool operator==(const EntityRef& o) const { return kind == o.kind && uid == o.uid; }
    // where it is, someone in a vehicle where the vehicle is (cPed::ResolvedForTransport); false: it is gone
    bool position(const Game& g, int32_t out[3]) const;
};

struct Place {   // iPosition: what a Location counts references to
    virtual ~Place() = default;
    virtual void centre(int32_t out[3]) const = 0;                              // GetCentre
    virtual bool isInArea(const int32_t pos[3], int32_t scale) const = 0;       // IsInArea
    virtual bool isFullyInArea(const int32_t pos[3]) const = 0;                 // IsFullyInArea
    virtual bool isFullyOutOfArea(const int32_t pos[3]) const = 0;              // IsFullyOutOfArea
    virtual bool constrain(int32_t pos[3]) const = 0;   // Constrain: pos back to the edge, true when it was outside
};

class Location {
public:
    bool IsValid() const { return place_ != nullptr; }
    void Delete() { place_.reset(); }   // (the iPosition goes with its last handle)
    void Position(int32_t out[3]) const;                                        // the origin for an invalid one
    bool Contains(const int32_t pos[3], int32_t scale = 0x1000) const;
    bool Contains(const Game& g, EntityRef entity, int32_t scale = 0x1000) const;
    const std::shared_ptr<Place>& place() const { return place_; }
protected:
    std::shared_ptr<Place> place_;   // +8
};

struct AreaPrimitive;

class Area : public Location {
public:
    // Each makes a new area in the handle. The rectangle and the cuboid take the half sizes' absolute values; the
    // circle and the rectangle look at x and y only.
    void SetToCircularArea(Game& g, const int32_t centre[3], int32_t radius);
    void SetToSphere(Game& g, const int32_t centre[3], int32_t radius);
    void SetToRectangularArea(Game& g, const int32_t centre[3], const int32_t half[3]);
    void SetToCuboid(Game& g, const int32_t centre[3], const int32_t half[3]);
    // What is switched off in the area comes back when it is switched on again or its last handle goes
    void SetRoadNodesOff(bool off);
    void SetCarGensOff(bool off);
    void SetPedNodesOff(bool off);
    void ClearEntities(bool vehicles, bool peds, bool pickups = false);
    bool IsAreaOccupied() const;   // by a vehicle no script holds: a sphere, a cuboid or a rectangle (a circle never is)
private:
    AreaPrimitive* area() const;
};

// cEntity::WhenEnters .. on the entity's listener: whether it is inside is noted now, and only a change counts
void WhenEnters(Game& g, EntityRef entity, const Location& where, const CallBack& cb);
void WhenLeaves(Game& g, EntityRef entity, const Location& where, const CallBack& cb);
void WhenFullyInside(Game& g, EntityRef entity, const Location& where, const CallBack& cb);    // two units inside
void WhenFullyOutside(Game& g, EntityRef entity, const Location& where, const CallBack& cb);   // two units outside
// Within a distance on x and y, and beyond it, of a point or of another entity: every frame it is so
void WhenEntersVicinityOf(Game& g, EntityRef entity, const int32_t point[3], int32_t radius, const CallBack& cb);
void WhenLeavesVicinityOf(Game& g, EntityRef entity, const int32_t point[3], int32_t radius, const CallBack& cb);
void WhenEntersVicinityOf(Game& g, EntityRef entity, EntityRef other, int32_t radius, const CallBack& cb);
void WhenLeavesVicinityOf(Game& g, EntityRef entity, EntityRef other, int32_t radius, const CallBack& cb);

enum AreaAction : uint8_t { kEnters = 1, kLeaves = 2, kFullyIn = 4, kFullyOut = 0x10 };   // eAreaCallbackAction

struct AreaCallback {        // cAreaCallback
    CallBackList list;       // +0
    std::weak_ptr<Place> where;   // +8
    bool inside = false;     // +0x11
    uint8_t action = 0;      // +0x12
    bool holds(const int32_t pos[3]) const;
    bool update(const int32_t pos[3]);   // false: its callback or its area is gone
};

struct VicinityCallback {    // cVicinityCallback
    CallBackList list;       // +0
    EntityRef other;         // +8, when not usePoint
    int32_t point[2] = {0, 0};   // +0x10
    int32_t radius2 = 0;     // +0x18: the radius squared, Q12
    uint8_t action = 0;      // +0x1C
    bool usePoint = false;   // +0x1D
    bool update(const Game& g, const int32_t pos[3]);
};

// What the scripts keep in the game (Game::script)
class State {
public:
    // Every entity's listener looks at where it is, once a frame when they have all moved (each entity's own
    // ProcessAlways in the original, so there another entity's position may still be last frame's); the markers on an
    // entity follow it
    void process(Game& g);
    void add(EntityRef entity, AreaCallback cb);
    void add(EntityRef entity, VicinityCallback cb);
    int callbacks() const;   // (tests)
    std::weak_ptr<const void> life() const { return life_; }   // expired: the game this belongs to is gone
    int nextMarker() { return ++markers_; }
    bool timeFrozen = false;   // gTimeCycle +0x1E10 (WorldImpl::FreezeTime)
    std::vector<std::shared_ptr<PropBody>> props;   // the scripts' dynamic props (prop.h)
    CallBackList hitsObject[3];   // the player's listener +0x2E6, +0x2E2 and +0x2DE (prop.h: PlayerHit)
private:
    struct Listener {          // cEntityListener
        EntityRef entity;
        std::vector<AreaCallback> areas;           // +0x4C: the one added last is looked at first
        std::vector<VicinityCallback> vicinities;  // +0x4D
    };
    Listener& listener(EntityRef entity);
    std::vector<Listener> listeners_;
    int markers_ = 0x10000000;   // the ids of the scripts' markers among Game::blips (below the plugins')
    std::shared_ptr<const void> life_ = std::make_shared<int>(0);
};

}   // namespace script
