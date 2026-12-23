// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/area.h"
#include "fixedmath.h"
#include "script/prop.h"
#include "game.h"
#include <algorithm>
#include <cmath>

namespace script {

namespace {
int32_t sub(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
int32_t add32(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
int32_t magnitude(int32_t v) { return v < 0 ? (int32_t)(0u - (uint32_t)v) : v; }
constexpr int32_t kMargin = 0x2000;   // IsFullyInArea's and IsFullyOutOfArea's
}

bool EntityRef::position(const Game& g, int32_t out[3]) const {
    const int32_t* at = nullptr;
    uint32_t vehicle = kind == kVehicle ? uid : 0;
    if (kind == kPlayer) {
        g.focus(out);
        return true;
    }
    if (kind == kPed) {
        const Pedestrians::Ped* p = g.peds.find(uid);
        if (!p) return false;
        at = p->body.pos;
        vehicle = p->vehicle;
    } else if (kind == kPickup) {
        const Pickups::Pickup* p = g.pickups.find(uid);
        if (p) at = p->pos;
    } else if (kind == kProp) {
        for (const auto& p : g.script.props) if (p->uid == uid) at = p->pos;
    }
    if (vehicle)
        for (const ::Vehicle& c : g.cars) if (c.uid == vehicle) { at = c.pos; break; }
    if (!at) return false;
    std::copy(at, at + 3, out);
    return true;
}

void Location::Position(int32_t out[3]) const {
    if (place_) place_->centre(out);
    else std::fill(out, out + 3, 0);
}

bool Location::Contains(const int32_t pos[3], int32_t scale) const { return place_ && place_->isInArea(pos, scale); }

bool Location::Contains(const Game& g, EntityRef entity, int32_t scale) const {
    int32_t at[3];
    return entity.position(g, at) && Contains(at, scale);
}

struct AreaPrimitive : Place {   // sAreaPrimitive
    enum Shape : uint8_t { kCircle, kRectangle, kSphere, kCuboid };   // +0x68, bits 0 and 1
    AreaPrimitive(Game& game, Shape s, const int32_t c[3], int32_t x, int32_t y, int32_t z)
        : g(&game), life(game.script.life()), shape(s), pos{c[0], c[1], c[2]}, half{x, y, z} {}
    ~AreaPrimitive() override {   // (a mission can outlive the game's roads and sectors: nothing is left to give back)
        if (life.expired()) return;
        setRoadNodesOff(false);
        setCarSpawnersOff(false);
        setPedNodesOff(false);
    }
    void centre(int32_t out[3]) const override { std::copy(pos, pos + 3, out); }

    // In a circle or sphere: the radius by the scale (>> 12, kept to 32 bits) by the radius against the squared
    // distance, both 64-bit; in a rectangle or cuboid the scale is not looked at
    bool isInArea(const int32_t p[3], int32_t scale) const override {
        const int32_t d[3] = {sub(p[0], pos[0]), sub(p[1], pos[1]), sub(p[2], pos[2])};
        if (shape == kCircle || shape == kSphere) {
            const int64_t r = (int64_t)(int32_t)(((int64_t)scale * half[0]) >> 12) * half[0];
            return r >= squared(d);
        }
        if (shape == kCuboid && (d[2] < -half[2] || d[2] > half[2])) return false;
        return d[0] >= -half[0] && d[0] <= half[0] && d[1] >= -half[1] && d[1] <= half[1];
    }
    bool isFullyInArea(const int32_t p[3]) const override {
        const int32_t d[3] = {sub(p[0], pos[0]), sub(p[1], pos[1]), sub(p[2], pos[2])};
        if (shape == kCircle || shape == kSphere) {
            const int32_t r = sub(half[0], kMargin);
            return (int64_t)r * r >= squared(d);
        }
        if (shape == kCuboid && (d[2] < sub(kMargin, half[2]) || d[2] > sub(half[2], kMargin))) return false;
        return d[0] >= sub(kMargin, half[0]) && d[0] <= sub(half[0], kMargin) && d[1] >= sub(kMargin, half[1]) &&
               d[1] <= sub(half[1], kMargin);
    }
    bool isFullyOutOfArea(const int32_t p[3]) const override {
        const int32_t d[3] = {sub(p[0], pos[0]), sub(p[1], pos[1]), sub(p[2], pos[2])};
        if (shape == kCircle || shape == kSphere) {
            const int32_t r = add32(half[0], kMargin);
            return (int64_t)r * r < squared(d);
        }
        if (shape == kCuboid && (d[2] < sub(-kMargin, half[2]) || d[2] > add32(half[2], kMargin))) return true;
        return d[0] < sub(-kMargin, half[0]) || d[0] > add32(half[0], kMargin) || d[1] < sub(-kMargin, half[1]) ||
               d[1] > add32(half[1], kMargin);
    }

    // sAreaPrimitive::Constrain: a sphere brings pos in along the way to its centre; so does a cuboid, by its x half size
    // for the radius. A circle and a rectangle cut x and y to the square or the rectangle around the centre.
    bool constrain(int32_t p[3]) const override {
        if (shape == kSphere || shape == kCuboid) {
            int32_t d[3] = {sub(p[0], pos[0]), sub(p[1], pos[1]), sub(p[2], pos[2])};
            if ((int64_t)half[0] * half[0] >= (int64_t)d[0] * d[0] + (int64_t)d[1] * d[1] + (int64_t)d[2] * d[2]) return false;
            Normalise3(d);
            for (int k = 0; k < 3; ++k) p[k] = add32(pos[k], (int32_t)(uint32_t)((uint64_t)((int64_t)d[k] * half[0]) >> 12));
            return true;
        }
        bool moved = false;
        for (int k = 0; k < 2; ++k) {
            const int32_t least = sub(pos[k], half[k]), most = add32(half[k], pos[k]);
            if (p[k] >= least && most >= p[k]) continue;
            p[k] = p[k] < least ? least : most;
            moved = true;
        }
        return moved;
    }

    // sAreaPrimitive::SetRoadNodesOff: every road node in the area, counted
    void setRoadNodesOff(bool off) {
        if (roadsOff == off) return;
        roadsOff = off;
        for (int i = 0; i < g->roads.count(); ++i) {
            int32_t at[3];
            g->roads.pos(i, at);
            if (!isInArea(at, 0x1000)) continue;
            if (off) g->roads.incOffRef(i);
            else g->roads.decOffRef(i);
        }
    }
    // sAreaPrimitive::SetCarSpawnersOff and sAreaPrimitive::SetPedNodesOff: nothing when the area is that way already;
    // else its bit, and the world's count for the kind stepped in every sector of the square around the centre
    // (GetCentre) that reaches the area's radius each way (GetXYRadius: the larger half size of a rectangle),
    // the far corner's sector not included. The corners wrap as 32-bit sums.
    void setCarSpawnersOff(bool off) { setSectorsOff(carGensOff, WorldSectors::kCarSpawnersOff, off); }
    void setPedNodesOff(bool off) { setSectorsOff(pedNodesOff, WorldSectors::kPedNodesOff, off); }

    Game* g;
    std::weak_ptr<const void> life;
    Shape shape;
    int32_t pos[3];    // +0x50
    int32_t half[3];   // +0x5C: the half sizes, or the radius in each
    bool roadsOff = false, carGensOff = false, pedNodesOff = false;   // +0x68 bits 2, 3 and 4

private:
    int64_t squared(const int32_t d[3]) const {
        const int64_t flat = (int64_t)d[0] * d[0] + (int64_t)d[1] * d[1];
        return shape == kSphere ? flat + (int64_t)d[2] * d[2] : flat;
    }
    void setSectorsOff(bool& flag, WorldSectors::OffKind kind, bool off) {
        if (flag == off) return;
        flag = off;
        const int32_t r = shape == kCircle || shape == kSphere ? half[0] : std::max(half[0], half[1]);
        int lo[2], hi[2];
        WorldSectors::sectorOf(sub(pos[0], r), sub(pos[1], r), lo[0], lo[1]);
        WorldSectors::sectorOf(add32(pos[0], r), add32(pos[1], r), hi[0], hi[1]);
        if (off) g->sectors.incOff(kind, lo, hi);
        else g->sectors.decOff(kind, lo, hi);
    }
};

AreaPrimitive* Area::area() const { return static_cast<AreaPrimitive*>(place_.get()); }

void Area::SetToCircularArea(Game& g, const int32_t centre[3], int32_t radius) {
    place_ = std::make_shared<AreaPrimitive>(g, AreaPrimitive::kCircle, centre, radius, radius, radius);
}
void Area::SetToSphere(Game& g, const int32_t centre[3], int32_t radius) {
    place_ = std::make_shared<AreaPrimitive>(g, AreaPrimitive::kSphere, centre, radius, radius, radius);
}
void Area::SetToRectangularArea(Game& g, const int32_t centre[3], const int32_t half[3]) {
    place_ = std::make_shared<AreaPrimitive>(g, AreaPrimitive::kRectangle, centre, magnitude(half[0]), magnitude(half[1]), 0);
}
void Area::SetToCuboid(Game& g, const int32_t centre[3], const int32_t half[3]) {
    place_ = std::make_shared<AreaPrimitive>(g, AreaPrimitive::kCuboid, centre, magnitude(half[0]), magnitude(half[1]),
                                             magnitude(half[2]));
}
void Area::SetRoadNodesOff(bool off) { if (AreaPrimitive* a = area()) a->setRoadNodesOff(off); }
void Area::SetCarGensOff(bool off) { if (AreaPrimitive* a = area()) a->setCarSpawnersOff(off); }
void Area::SetPedNodesOff(bool off) { if (AreaPrimitive* a = area()) a->setPedNodesOff(off); }

// Area::ClearEntities(vehicles, peds, pickups, .., ..): iPosition::ClearEntities goes over the sectors of the area's square
// and, in each, the vehicles (the sector's list 4) and the peds (list 0); sClearPositionInArea::operator() destroys
// each one that is inside the area (sAreaPrimitive::IsInArea) and does not hold its sector (cEntity +0x38: the player,
// and the vehicle he is in).
// Not ported: of iPosition::ClearEntities, the sector's list 5, which the first flag selects with the vehicles (no
// constructor in the listing puts an entity on it); cEntity::Destroy for an entity a script holds (it leaves the
// process list and is deleted when the script lets go): the port leaves a script's cars, peds and pickups and the
// multiplayer mod's puppets as they are; the props of the fourth flag (the port's props of the map are its sectors' own);
// the ped type of iPosition::ClearEntities and sClearVirtualPeds of the fifth, which no caller here asks for.
void Area::ClearEntities(bool vehicles, bool peds, bool pickups) {
    AreaPrimitive* a = area();
    if (!a) return;
    Game& g = *a->g;
    if (g.multiplayerWorld.client()) return;   // (the world's cars and people are the host's)
    if (vehicles)
        for (int i = (int)g.cars.size() - 1; i >= 0; --i) {
            ::Vehicle& c = g.cars[i];
            if (i == g.playerCar || c.keep || !a->isInArea(c.pos, 0x1000)) continue;
            g.peds.discardOccupants(c);   // (its people are on the peds' list and inside the area with it)
            g.removeCar(i);
        }
    if (pickups) g.pickups.clear([a](const int32_t* pos) { return a->isInArea(pos, 0x1000); });
    if (!peds) return;
    auto& list = g.peds.peds;
    for (size_t i = list.size(); i-- > 0;) {
        const Pedestrians::Ped& p = list[i];
        if (p.puppet.on || p.script.on || !a->isInArea(p.body.pos, 0x1000)) continue;
        for (::Vehicle& c : g.cars)
            for (int& user : c.seatUser) if (user == (int)p.uid) user = -1;
        list.erase(list.begin() + (long)i);
    }
}

namespace {
// The answer of CCollision::BoxIntersectBox for a box along the world's axes: a separating axis among the first box's
// three, the second's three and their nine products. `box`: the second's axes, Q12, half sizes `b` along them.
// Not ported: the contact it also gives (normal and point), which its caller here drops.
bool boxesMeet(const int32_t centre[3], const int32_t a[3], const int32_t at[3], const int16_t* const box[3], const int32_t b[3]) {
    int64_t t[3], r[3][3];
    for (int k = 0; k < 3; ++k) t[k] = sub(centre[k], at[k]);
    for (int i = 0; i < 3; ++i) for (int k = 0; k < 3; ++k) r[i][k] = box[i][k];
    const auto size = [](int64_t v) { return v < 0 ? -v : v; };
    for (int k = 0; k < 3; ++k) {
        int64_t reach = (int64_t)a[k] * 4096;
        for (int i = 0; i < 3; ++i) reach += b[i] * size(r[i][k]);
        if (reach < size(t[k]) * 4096) return false;
    }
    for (int i = 0; i < 3; ++i) {
        int64_t reach = (int64_t)b[i] * 4096, along = 0;
        for (int k = 0; k < 3; ++k) { reach += a[k] * size(r[i][k]); along += t[k] * r[i][k]; }
        if (reach < size(along)) return false;
    }
    for (int k = 0; k < 3; ++k) {
        const int k1 = (k + 1) % 3, k2 = (k + 2) % 3;
        for (int i = 0; i < 3; ++i) {
            const int i1 = (i + 1) % 3, i2 = (i + 2) % 3;
            const int64_t reach = a[k1] * size(r[i][k2]) + a[k2] * size(r[i][k1]) + b[i1] * size(r[i2][k]) + b[i2] * size(r[i1][k]);
            if (reach < size(t[k2] * r[i][k1] - t[k1] * r[i][k2])) return false;
        }
    }
    return true;
}
}

// From Area::IsAreaOccupied, as called with (false, true, false, .., false): cWorld::IsPositionSafe for a sphere or a
// cuboid (within the larger half size: sAreaPrimitive::GetXYRadius), cWorld::IsPositionSafeRectangle for a rectangle, each
// over the sectors' vehicles. One that a script holds does not count.
// Not ported: the peds, the props and the world's collision that the other flags ask for (no caller here does).
// Not ported: the props of the fourth flag (cCutsceneBookend::Start's fifth argument, which one mission outside the port gives).
bool Area::IsAreaOccupied() const {
    const AreaPrimitive* a = area();
    if (!a || a->shape == AreaPrimitive::kCircle) return false;
    const bool flat = a->shape == AreaPrimitive::kRectangle;
    // the rectangle is a box at height 0: its half sizes halved for the search's radius and doubled for the box
    const int32_t half[2] = {a->half[0] >> 1, a->half[1] >> 1};
    const int32_t centre[3] = {a->pos[0], a->pos[1], flat ? 0 : a->pos[2]};
    const int32_t box[3] = {half[0] * 2, half[1] * 2, 0x32000 * 2};
    const int32_t radius = !flat ? a->shape == AreaPrimitive::kSphere ? a->half[0] : std::max(a->half[0], a->half[1])
        : (int32_t)(uint32_t)std::sqrt((double)((int64_t)half[0] * half[0] + (int64_t)half[1] * half[1] + 0x9C4000000ll));
    for (const ::Vehicle& c : a->g->cars) {
        if (c.keep || c.scriptRefs) continue;
        int64_t apart = 0;
        for (int k = 0; k < 3; ++k) { const int64_t d = sub(centre[k], c.pos[k]); apart += d * d; }
        const int64_t reach = add32(radius, c.boundRadius());   // sCheckPositionSafeSphere::Test
        if (apart >= reach * reach) continue;
        if (!flat) return true;
        int32_t at[3];
        c.collisionCentre(at);   // cPhysical::GetWorldCollisionPos
        const int16_t* const axes[3] = {c.right, c.fwd, c.up};
        const int32_t size[3] = {c.hx, c.hy, c.hz};
        if (boxesMeet(centre, box, at, axes, size)) return true;   // sCheckPositionSafeBox::Test
    }
    return false;
}

bool AreaCallback::holds(const int32_t pos[3]) const {
    const std::shared_ptr<Place> p = where.lock();
    if (!p) return false;
    if (action & 3) return p->isInArea(pos, 0x1000);
    return action == kFullyIn ? p->isFullyInArea(pos) : p->isFullyOutOfArea(pos);
}

// cAreaCallback::Update: queued on the step from outside to inside, or for WhenLeaves from inside to outside
bool AreaCallback::update(const int32_t pos[3]) {
    list.processList(false);
    if (list.empty() || where.expired()) return false;
    const bool now = holds(pos);
    if (now != inside && now == (action != kLeaves)) gEventManager().event(list);
    inside = now;
    return true;
}

// cVicinityCallback::Update: the squared distance on x and y against the squared radius, both Q24
bool VicinityCallback::update(const Game& g, const int32_t pos[3]) {
    list.processList(false);
    if (list.empty()) return false;
    int32_t at[3] = {point[0], point[1], 0};
    if (!usePoint && !other.position(g, at)) return false;
    const int64_t dx = sub(pos[0], at[0]), dy = sub(pos[1], at[1]);
    const int64_t d = dx * dx + dy * dy, r = (int64_t)radius2 * 0x1000;
    if (action == kLeaves ? r < d : r >= d) gEventManager().event(list);
    return true;
}

State::Listener& State::listener(EntityRef entity) {
    for (Listener& l : listeners_) if (l.entity == entity) return l;
    listeners_.push_back({entity, {}, {}});
    return listeners_.back();
}
void State::add(EntityRef entity, AreaCallback cb) { listener(entity).areas.push_back(std::move(cb)); }
void State::add(EntityRef entity, VicinityCallback cb) { listener(entity).vicinities.push_back(std::move(cb)); }

int State::callbacks() const {
    size_t n = 0;
    for (const Listener& l : listeners_) n += l.areas.size() + l.vicinities.size();
    return (int)n;
}

void State::process(Game& g) {
    ProcessProps(g);
    for (size_t i = 0; i < listeners_.size();) {   // cPed::UpdateListener and cEntity::UpdateListener
        Listener& l = listeners_[i];
        int32_t at[3];
        if (!l.entity.position(g, at)) {   // (the listener goes with its entity)
            listeners_.erase(listeners_.begin() + (long)i);
            continue;
        }
        for (size_t k = l.areas.size(); k-- > 0;)        // cEntityListener::OnEntityMoved
            if (!l.areas[k].update(at)) l.areas.erase(l.areas.begin() + (long)k);
        for (size_t k = l.vicinities.size(); k-- > 0;)   // cEntityListener::DoVicinityChecks
            if (!l.vicinities[k].update(g, at)) l.vicinities.erase(l.vicinities.begin() + (long)k);
        ++i;
    }
    for (RadarBlip& b : g.blips)   // cTarget::GetWorldPos of a marker on an entity; the origin once that is gone
        if (b.onEntity && !EntityRef{(EntityRef::Kind)b.onEntity, b.entity}.position(g, b.pos))
            std::fill(b.pos, b.pos + 3, 0);
}

namespace {
void whenArea(Game& g, EntityRef entity, const Location& where, const CallBack& cb, uint8_t action) {
    int32_t at[3];
    if (!where.IsValid() || !entity.position(g, at)) return;
    AreaCallback c;
    c.where = where.place();
    c.action = action;
    c.inside = c.holds(at);
    c.list.add(cb);
    g.script.add(entity, std::move(c));
}
void whenVicinity(Game& g, EntityRef entity, const int32_t* point, EntityRef other, int32_t radius, const CallBack& cb,
                  uint8_t action) {
    int32_t at[3];
    if (!entity.position(g, at)) return;
    VicinityCallback c;
    c.usePoint = point != nullptr;
    if (point) { c.point[0] = point[0]; c.point[1] = point[1]; }
    else c.other = other;
    c.radius2 = (int32_t)(uint32_t)((uint64_t)((int64_t)radius * radius) >> 12);
    c.action = action;
    c.list.add(cb);
    g.script.add(entity, std::move(c));
}
}

void WhenEnters(Game& g, EntityRef e, const Location& w, const CallBack& cb) { whenArea(g, e, w, cb, kEnters); }
void WhenLeaves(Game& g, EntityRef e, const Location& w, const CallBack& cb) { whenArea(g, e, w, cb, kLeaves); }
void WhenFullyInside(Game& g, EntityRef e, const Location& w, const CallBack& cb) { whenArea(g, e, w, cb, kFullyIn); }
void WhenFullyOutside(Game& g, EntityRef e, const Location& w, const CallBack& cb) { whenArea(g, e, w, cb, kFullyOut); }
void WhenEntersVicinityOf(Game& g, EntityRef e, const int32_t point[3], int32_t radius, const CallBack& cb) {
    whenVicinity(g, e, point, {}, radius, cb, kEnters);
}
void WhenLeavesVicinityOf(Game& g, EntityRef e, const int32_t point[3], int32_t radius, const CallBack& cb) {
    whenVicinity(g, e, point, {}, radius, cb, kLeaves);
}
void WhenEntersVicinityOf(Game& g, EntityRef e, EntityRef other, int32_t radius, const CallBack& cb) {
    whenVicinity(g, e, nullptr, other, radius, cb, kEnters);
}
void WhenLeavesVicinityOf(Game& g, EntityRef e, EntityRef other, int32_t radius, const CallBack& cb) {
    whenVicinity(g, e, nullptr, other, radius, cb, kLeaves);
}

}   // namespace script
