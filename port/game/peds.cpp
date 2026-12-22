// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "peds.h"
#include "game.h"
#include "explosions.h"
#include "damage.h"
#include "plugins.h"
#include "random.h"
#include "sound.h"
#include "straightline.h"
#include "fixedmath.h"
#include "fire.h"
#include "gfx/pedsprites.h"
#include "os/gamefs.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr int32_t kSpawnRadius = 0x3C000;            // cPositionConstraints::Reset(network 1): 60 units
constexpr int64_t kRemoveDist2 = 0x1C39000000LL;     // cPed::ShouldBeDestroyed: about 85 units
constexpr int32_t kArrive = 0x1000;                  // native completion (0x6EE9B8) clamps the target radius to 1
constexpr int32_t kFleeArrive = 0x2000;              // cFleeOnFoot: cTarget::SetNode(node, 2.0)
constexpr int32_t kNearPlayer = 0x19000;             // HandleEvasiveManeuvers: 25 units
constexpr int kSectorColumns = 140;                  // cNodeId / cWorld sector grid

int16_t padAngle(int64_t x, int64_t y) { return (int16_t)(atan2f((float)x, (float)y) * 10430.f); }
int fastsinq(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }   // fastsin
int64_t dist2(const int32_t a[2], const int32_t b[2]) {
    const int64_t dx = (int64_t)a[0] - b[0], dy = (int64_t)a[1] - b[1];
    return dx * dx + dy * dy;
}
void nodePos(const Collision::PathNode& n, int32_t out[3]) {   // cBaseNode::Pos: 1/8 unit x, y; 1/2 unit z
    out[0] = n.x * 512; out[1] = n.y * 512; out[2] = n.z * 2048;
}
// cWanderPath target offset: ((Rand16Critical(101) << 12) - 50.0) x 0.75 / 50, up to +-0.75 units per axis
int32_t jitter() {
    const int32_t r = (int32_t)(Rand16Critical(101) << 12) - 0x32000;
    return (int32_t)((int64_t)r * 0xC00 / 204800);
}

// CCollision::Process2 sphere against the vehicle's oriented local box. Keep
// the contact normal in world space, including pitch/roll; do not shove feet
// to the side of an upright XY rectangle.
bool vehicleContact(Player& body, const Vehicle& car, int32_t normal[3], int32_t& depth) {
    int32_t local[3]{}, end[3]{}, atVelocity[3];
    car.velocityAtWorldPos(body.pos, atVelocity);
    const int16_t* axes[3] = {car.right, car.fwd, car.up};
    for (int i = 0; i < 3; ++i) {
        int64_t p = 0, v = 0;
        for (int k = 0; k < 3; ++k) {
            p += ((int64_t)body.pos[k] + (k == 2 ? Player::kRadius : 0) - car.pos[k]) * axes[i][k];
            v += ((int64_t)body.vel[k] - atVelocity[k]) * axes[i][k];
        }
        local[i] = (int32_t)(p >> 12);
        end[i] = local[i] + (int32_t)(((v >> 12) * 17) >> 9);
    }
    const Collision::Box box{0, 0, car.hz, car.hx, car.hy, car.hz, 0, 0};
    int32_t hit[3], n[3], time;
    depth = 0;
    if (!Collision::sphereVBox(local, Player::kRadius, box, hit, n, depth)) {
        if (!Collision::sweptSphereVBox(local, end, Player::kRadius, box, hit, time)) return false;
        double length2 = 0;
        for (int i = 0; i < 3; ++i) {
            n[i] = local[i] + (int32_t)(((int64_t)(end[i]-local[i])*time)>>12) - hit[i];
            length2 += (double)n[i]*n[i];
        }
        if (length2 <= 0) return false;
        const double factor = 4096 / std::sqrt(length2);
        for (int32_t& v : n) v = (int32_t)std::lround(v * factor);
    }
    for (int k = 0; k < 3; ++k)
        normal[k] = (int32_t)(((int64_t)n[0]*car.right[k] + (int64_t)n[1]*car.fwd[k] + (int64_t)n[2]*car.up[k]) >> 12);
    // cPedCollisionData's gentle-contact branch sets its slow-vehicle flag,
    // then still applies the relative-velocity impulse (0x8860E8 -> 0x886204).
    body.dynamicContact(normal, atVelocity, depth);
    return true;
}

bool sphereContact(const Player& a, const Player& b, int32_t normal[3]) {
    // The dynamic sphere is kRadius; only static world sweeps use kSphere.
    double rel[3], move[3], distance2 = 0, vv = 0, rv = 0;
    for (int i = 0; i < 3; ++i) {
        rel[i] = (double)a.pos[i] - b.pos[i];
        move[i] = (double)(((int64_t)a.vel[i] * 17) >> 9);
        distance2 += rel[i]*rel[i]; vv += move[i]*move[i]; rv += rel[i]*move[i];
    }
    const double radius = 2 * Player::kRadius;
    if (distance2 >= radius*radius) {
        const double disc = rv*rv - vv*(distance2-radius*radius);
        if (vv == 0 || rv >= 0 || disc < 0) return false;
        const double t = (-rv-std::sqrt(disc))/vv;
        if (t < 0 || t > 1) return false;
        distance2 = 0;
        for (int i = 0; i < 3; ++i) { rel[i] += move[i]*t; distance2 += rel[i]*rel[i]; }
    }
    const double scale = distance2 > 0 ? 4096 / std::sqrt(distance2) : 0;
    for (int i = 0; i < 3; ++i) normal[i] = (int32_t)std::lround(rel[i]*scale);
    return true;
}
}   // namespace

bool Pedestrians::init(const std::string& dataDir) {
    records_.clear();
    firstRecord_.clear();
    peds.clear();
    GameFs fs;
    std::vector<uint8_t> d;
    if (!fs.open(dataDir) || !fs.read("pedinfo.bin", d) || d.size() < 8 + 20 * 4) return false;
    // cPedInfoManager::Init: u32 at +4 = the 32-byte records; from +8 one u32 per ped type, the low half being the
    // type's first record. In a record: +8 file offset of the reactions (3 bytes each: chance, reaction, action),
    // +0xC their count, +0xD type, +0xE subtype, +0x14 / +0x15 assigned weapons (0xFF: none), +0x16 / +0x17 their
    // chances, +0x19 male only, +0x1A female only, +0x1B / +0x1C fixed legs / upper palette + 1 (0: none), +0x1D drop
    // the weapon. (In memory a record is 48 bytes: the file's +0xC.. are copied to +0x18.)
    uint32_t recOffset;
    memcpy(&recOffset, &d[4], 4);
    for (int t = 0; t < 20; ++t) {
        uint32_t v;
        memcpy(&v, &d[8 + t * 4], 4);
        firstRecord_.push_back((uint16_t)v);
    }
    for (size_t o = recOffset; o + 32 <= d.size(); o += 32) {
        Record r{d[o + 0xD], d[o + 0xE], d[o + 0x19], d[o + 0x1A], d[o + 0x1B], d[o + 0x1C], {}, {}, {},
                 {d[o + 0x14], d[o + 0x15]}, {d[o + 0x16], d[o + 0x17]}, d[o + 0x1D] != 0};
        r.burst = d[o + 0x18];
        r.fireChance = d[o + 0x1E];
        uint32_t enemies, friends;
        memcpy(&enemies,&d[o],4);memcpy(&friends,&d[o+4],4);
        if ((size_t)enemies+7<=d.size()) std::copy_n(d.data()+enemies,7,r.enemies.begin());
        if ((size_t)friends+7<=d.size()) std::copy_n(d.data()+friends,7,r.friends.begin());
        uint32_t at;
        memcpy(&at, &d[o + 8], 4);
        for (size_t k = 0; k < d[o + 0xC] && (size_t)at + 3 * k + 3 <= d.size(); ++k)
            r.reactions.push_back({d[at + 3 * k], d[at + 3 * k + 1], d[at + 3 * k + 2]});
        records_.push_back(std::move(r));
    }
    return !records_.empty();
}

const Pedestrians::Record* Pedestrians::record(int type, int subtype) const {   // cPedInfoManager::GetInfo
    if (type < 0 || type >= (int)firstRecord_.size() || subtype < 0) return nullptr;
    const size_t i = (size_t)firstRecord_[type] + subtype;
    if (i >= records_.size() || records_[i].type != type || records_[i].subtype != subtype) return nullptr;
    return &records_[i];
}

int Pedestrians::alive() const {
    int n = 0;
    for (const Ped& p : peds) n += p.deadFrames < 0;
    return n;
}

void Pedestrians::dress(Ped& p, int zoneSex, const std::function<void()>& betweenTypeAndSex) const {
    // The palette bytes as the original keeps them: u = the upper sprite's (+0x3D and +0x3E), a and l = the legs
    // sprite's +0x3E (its first layer) and +0x3D (the rest).
    int body = 0, u, a, l;
    const auto maleChoice = [&] { u = a = (int)Rand16Critical(5); l = (int)Rand16Critical(5); };          // ChooseRandomMalePalette
    const auto femaleChoice = [&] { u = a = 30 + (int)Rand16Critical(5); l = 30 + (int)Rand16Critical(5); };   // ChooseRandomFemalePalette
    const auto setMale = [&](bool male, int type, int subtype) {   // cPed::SetMale
        const Record* info = record(type, subtype);
        if (info && info->maleOnly && male) return;
        if (info && info->femaleOnly && !male) return;
        if (type == 10 || subtype == 3 || subtype == 4) return;
        body = male ? 1 : 0;
        if (!male) femaleChoice();
        else if ((unsigned)(a - 30) <= 4) maleChoice();   // only a woman's palettes are replaced
    };
    // cPed::cPed: each cPedSprite takes cPedInfoManager::RandomColour (Rand16Critical(5)); SetMale(Rand16Critical(100)
    // > 40) for a type-1 subtype-0 ped; then the legs take their first layer's colour throughout, and an upper body
    // in the player's palette 4 is given palette 5.
    u = (int)Rand16Critical(5);
    a = l = (int)Rand16Critical(5);
    setMale(Rand16Critical(100) > 40, 1, 0);
    l = a;
    if (u == 4) u = 5;
    a = u;
    Rand32Critical(8);   // cPed::cPed: +0x338 bit 6 (Rand32Critical(8) > 1)
    // cPed::SetPedType
    const int t = p.type, sub = p.subtype;
    if (t == 10) {   // cops: a uniform per subtype
        static const int cop[4] = {0x10, 0x12, 0x0C, 0x11};
        body = 1;
        u = a = l = sub >= 0 && sub < 4 ? cop[sub] : 0x10;
    } else if (t == 13 || t == 16) {   // dressed as the player: palettes 4 and 5
        body = 1;
        u = a = 4; l = 5;
    } else if (t == 1) {
        if (sub == 3 || sub == 4) { body = 1; u = a = l = sub == 3 ? 0x0D : 0x0E; }
    } else if (t != 4 && t != 9) body = 1;   // other types are men (in whatever palettes cPed::cPed chose)
    const Record* r = record(t, sub);
    if (r && r->maleOnly) body = 1;
    else if (r && r->femaleOnly) { body = 0; femaleChoice(); }
    if (r && r->upperPalette) { u = a = r->upperPalette - 1; l = r->legsPalette - 1; }
    if (r) {   // SetPedType: the assigned weapon (GiveWeapon(weapon, 999)) and dropping it
        const int w = assignedWeapon(*r);
        p.weapon = w == 0x1C ? 0 : w;
        p.dropWeapon = r->dropWeapon;
    }
    if (betweenTypeAndSex) betweenTypeAndSex();
    // cPopulationManager::CreateRandomPed: a civilian takes the zone's sex makeup
    if (t == 1 && (zoneSex == 1 || zoneSex == 2)) setMale(zoneSex == 1, t, sub);
    p.male = body != 0;
    p.body.bodySet = body;   // cPed +0x220 selects the body set (0x113 animations each)
    p.body.palUpper = u;     // (a is always u here: the legs' first layer is drawn in palUpper)
    p.body.palLegs = l;
}

int Pedestrians::assignedWeapon(const Record& r) {   // sPedSubTypeInfo::GetAssignedWeapon (cPedInfoManager)
    if (r.weapons[0] == 0xFF) return 0x1C;
    if (r.chances[0] >= Rand16Critical(100)) return r.weapons[0];
    for (int i = 0;;) {   // until a roll passes, alternating with the second weapon when there is one
        i = r.weapons[1] != 0xFF && i == 0 ? 1 : 0;
        if (r.chances[i] >= Rand16Critical(100)) return r.weapons[i];
    }
}

uint8_t Pedestrians::moneyTier(int affluence, uint8_t current) {   // cPed::AssociateWithPlayer
    const unsigned r = Rand16Critical(100);
    switch (affluence) {
    case 0: return r > 69 ? 1 : 0;
    case 1: return r <= 59 ? 0 : r <= 79 ? 1 : 2;
    case 2: return r <= 49 ? 0 : r <= 84 ? 2 : 3;
    case 3: return r <= 49 ? 0 : r <= 64 ? 2 : 3;
    default: return current;
    }
}

void Pedestrians::dropGoodies(Game& g, Ped& p) {   // cPed::DropGoodiesWhenDead
    if (g.multiplayerWorld.client()) { p.dropPending = false; return; }
    // (+0x338 bit 9, set by cPed::Reset, lets it happen in the air too) not before the body has slowed to a unit a
    // second; nothing while the player's cPlayer +0x118A is set (never, here)
    const int64_t speed2 = (int64_t)p.body.vel[0] * p.body.vel[0] + (int64_t)p.body.vel[1] * p.body.vel[1] +
                           (int64_t)p.body.vel[2] * p.body.vel[2];
    if (speed2 > 0x1000000) return;
    p.dropPending = false;
    // the primary weapon, if it is not the fists (an enforcer's is the one its task holds)
    // and that of a ped with its own weapon manager is the one in use there
    const int weapon = p.type == 10 && p.enforcer.weapon.type ? p.enforcer.weapon.type
                       : p.script.weapons ? p.script.weapons->current()->type : p.weapon;
    if (p.dropWeapon && weapon > 0) {
        g.pickups.addDroppedWeapon(weapon, p.body.pos);
        return;
    }
    // cPlayer +0x3F9, which the script's AllowMoneyPickups sets: only rampages switch it off, and back on at their end
    static const int kMoney[4] = {0, 10, 30, 60};
    if (p.dropMoney && g.pickups.allowMoney && p.moneyTier) g.pickups.addDroppedMoney(kMoney[p.moneyTier & 3], p.body.pos);
}

void Pedestrians::setTarget(Game& g, Ped& p) {   // cWanderPath::SetNext
    int32_t at[3];
    if (!nodeAt(g, p.cur, at)) return;
    p.target[0] = at[0] + jitter();
    p.target[1] = at[1] + jitter();
}

bool Pedestrians::nodeAt(Game& g, const NodeRef& n, int32_t out[3]) {
    if (n.network == 0) {
        if (!n.valid() || n.index >= g.roads.count()) return false;
        g.roads.pos(n.index, out);
        return true;
    }
    const Collision::PedPaths* paths = g.collision.pedPaths(n.cx, n.cy);
    if (!paths || n.index >= paths->nodes.size()) return false;
    nodePos(paths->nodes[n.index], out);
    return true;
}

// cSectorNodeData::ResolveBridgeNode: the bridge node of the neighbouring sector at the same point (node 0 if there
// is none), then the first node it links to - the walk continues past the sector edge.
bool Pedestrians::resolveBridge(Game& g, const NodeRef& bridge, NodeRef& out) const {
    const Collision::PedPaths* paths = g.collision.pedPaths(bridge.cx, bridge.cy);
    if (!paths || bridge.index >= paths->nodes.size()) return false;
    int nx = -1, ny = -1;
    for (auto [bridgeNode, sector] : paths->bridges)
        if (bridgeNode == bridge.index) { nx = sector % kSectorColumns; ny = sector / kSectorColumns; break; }
    if (nx < 0) return false;
    const Collision::PedPaths* other = g.collision.pedPaths(nx, ny);   // (the original needs the sector loaded)
    if (!other || other->nodes.empty()) return false;
    const int own = bridge.cy * kSectorColumns + bridge.cx;
    const Collision::PathNode& node = paths->nodes[bridge.index];
    uint16_t twin = 0;
    for (auto [otherNode, otherSector] : other->bridges)
        if (otherSector == own && otherNode < other->nodes.size() && other->nodes[otherNode].x == node.x &&
            other->nodes[otherNode].y == node.y) { twin = otherNode; break; }
    const size_t link = other->nodes[twin].first;
    if (link >= other->links.size() || other->links[link] >= other->nodes.size()) return false;
    out = {(int16_t)nx, (int16_t)ny, other->links[link]};
    return true;
}

// cSectorNodeData::GetRandomNode: the next node from `cur`, arriving from `from`. Candidates are cur's links and,
// at a bridge node, the crossing itself (resolved into the neighbouring sector). One whose direction is within
// about 20 degrees of straight back (dot < -3849 with the arrival direction) is kept only as the fallback (the last
// such). With a best direction the most aligned candidate wins (ties: the later one), otherwise
// Rand16Critical(count). A candidate that is a bridge node and was not resolved is resolved at the end.
bool Pedestrians::nextNode(Game& g, const NodeRef& cur, const int32_t from[2], const int32_t* best, NodeRef& out) const {
    if (cur.network == 0) {
        if (!cur.valid() || cur.index >= g.roads.count()) return false;
        std::vector<uint16_t> candidates;
        for (int k = 0; k < g.roads.linkCount(cur.index); ++k) {
            const int next = g.roads.link(cur.index, k);
            if (next < g.roads.count() && !(g.roads.node(next).flags & 0x803)) candidates.push_back((uint16_t)next);
        }
        if (candidates.empty()) return false;
        // Native world-node choice without previous-node/lane hints (0x6EF6D4).
        out = {0, 0, candidates[Rand16Critical((uint32_t)candidates.size())], 0};
        return true;
    }
    const Collision::PedPaths* paths = g.collision.pedPaths(cur.cx, cur.cy);
    if (!paths || cur.index >= paths->nodes.size()) return false;
    const Collision::PathNode& node = paths->nodes[cur.index];
    int32_t here[3];
    nodePos(node, here);
    int32_t arrive[2] = {here[0] - from[0], here[1] - from[1]};
    if (arrive[0] || arrive[1]) Normalise2(arrive);
    const int linkCount = node.flags >> 2 & 7, count = linkCount + (node.flags >> 7 & 1);
    struct Candidate { NodeRef id; int32_t dir[2]; bool resolved; };
    std::vector<Candidate> accepted;
    NodeRef fallback;
    for (int i = 0; i < count; ++i) {
        NodeRef cand = cur;
        if (i != linkCount) {
            const size_t li = (size_t)node.first + i;
            if (li >= paths->links.size() || paths->links[li] >= paths->nodes.size()) continue;
            cand = {cur.cx, cur.cy, paths->links[li]};
        }
        Candidate c{cand, {0, 0}, false};
        bool plain = !(paths->nodes[cand.index].flags & 0x80);
        if (!plain) {
            NodeRef across;
            int32_t at[3];
            if (resolveBridge(g, cand, across) && nodeAt(g, across, at)) {
                c.id = across;
                c.resolved = true;
                c.dir[0] = at[0] - here[0];
                c.dir[1] = at[1] - here[1];
            } else if (!(cand == cur)) {
                plain = true;   // sRandomNode +0x28: other bridge nodes count as plain ones
            } else {
                continue;       // its own crossing into a sector without nodes (no cHoldSector here)
            }
        }
        if (plain) {
            int32_t at[3];
            if (cand == cur) {   // (the crossing of an unloaded neighbour: away from the first link)
                const size_t li = node.first;
                if (li >= paths->links.size() || paths->links[li] >= paths->nodes.size()) continue;
                nodePos(paths->nodes[paths->links[li]], at);
                c.dir[0] = here[0] - at[0];
                c.dir[1] = here[1] - at[1];
            } else {
                nodePos(paths->nodes[cand.index], at);
                c.dir[0] = at[0] - here[0];
                c.dir[1] = at[1] - here[1];
            }
        }
        if (c.dir[0] || c.dir[1]) Normalise2(c.dir);
        if ((int32_t)(((int64_t)arrive[0] * c.dir[0] + (int64_t)arrive[1] * c.dir[1]) >> 12) < -3849) fallback = cand;
        else accepted.push_back(c);
    }
    if (accepted.empty()) {
        if (!fallback.valid()) return false;
        out = fallback;
        return true;
    }
    const Candidate* pick = nullptr;
    if (best) {
        int32_t top = -4096000;
        for (const Candidate& c : accepted) {
            const int32_t d = (int32_t)(((int64_t)best[0] * c.dir[0] + (int64_t)best[1] * c.dir[1]) >> 12);
            if (top <= d) { top = d; pick = &c; }
        }
    } else {
        pick = &accepted[Rand16Critical((uint32_t)accepted.size())];
    }
    out = pick->id;
    const Collision::PedPaths* outPaths = g.collision.pedPaths(out.cx, out.cy);
    if (!pick->resolved && outPaths && out.index < outPaths->nodes.size() && (outPaths->nodes[out.index].flags & 0x80)) {
        NodeRef across;
        if (resolveBridge(g, out, across)) out = across;
    }
    return true;
}

// Arrived at cur: the next node (cWanderPath::GetNextNode -> cSectorNodeData::GetRandomNode, arriving from the
// previous node), then cWanderPath::SetNext.
bool Pedestrians::advance(Game& g, Ped& p) {
    int32_t from[3];
    if (!p.prev.valid() || !nodeAt(g, p.prev, from)) nodeAt(g, p.cur, from);
    NodeRef next;
    // The native road fallback chooses from its previous global node; sector paths choose from the arrival node.
    const NodeRef source = p.prev.valid() && p.prev.network == 0 ? p.prev : p.cur;
    if (!nextNode(g, source, from, nullptr, next) || next == p.cur) return false;
    p.prev = p.cur;
    p.cur = next;
    setTarget(g, p);
    return true;
}

void Pedestrians::generate(Game& g, const Traffic::ZoneInfo& z) {
    if (records_.empty()) return;
    int fields[20];
    std::copy(z.fields, z.fields + 20, fields);
    g.population.scale(fields, 1, g.wanted.level() != 0);   // cPopulationManager::GetPedNeed's (network 1)
    int total = 0;
    for (int v : fields) total += v;
    if (!total) return;
    int r = (int)Rand32Critical((uint32_t)total), type = -1;
    for (int i = 0; i < 20; ++i) {
        if (r < fields[i]) { type = i; break; }
        r -= fields[i];
    }
    if (type >= 0) spawn(g, type, z);
}

void Pedestrians::collect(Game& g) {
    peds.erase(std::remove_if(peds.begin(), peds.end(), [&](const Ped& p) {
        if (p.handles.references > 0) return false; // it holds its sector (cEntity +0x38), as a mission's car does
        if (p.vehicle || p.puppet.on) return false; // its vehicle owns the lifetime of an occupant; a mod a puppet's
        return !g.sectors.loadedAt(p.body.pos[0], p.body.pos[1]);
    }), peds.end());
}

// cPopulationManager::GenerateRandomPed: cLocalAreaKnowledge::GetCreatePosition (pavement, 60 units around the
// player, off screen, in a loaded sector), then cWanderPath from the link's first node to its second. (The original
// sets the heading from an unwritten stack value; the port faces the first target.)
void Pedestrians::spawn(Game& g, int type, const Traffic::ZoneInfo& z) {
    int32_t pos[3];
    NodeRef from, to;
    if (!g.localArea.createPosition(g, g.populationPosition(), kSpawnRadius, pos, from, to)) return;
    Ped p;
    if (!appearance(g,p,type,z)) return;
    std::copy(pos, pos + 3, p.body.pos);
    p.body.placeOnGround(&g.collision);
    p.prev = from;
    p.cur = to;
    setTarget(g, p);
    p.body.setHeading(padAngle(p.target[0] - pos[0], p.target[1] - pos[1]));
    peds.push_back(std::move(p));
}

uint32_t Pedestrians::spawnRoadBlockCop(Game& g, const int32_t pos[3], int16_t heading) {
    // cRoadBlocks::CreateCop: CreateRandomPed(10, 0), SetForward, GiveWeapon(5, -1, false), SetPos
    const uint32_t t = g.world.timeCycle().time();
    const Traffic::ZoneInfo& z = g.traffic.zoneOrDefault(pos[0], pos[1], t - 0x14000u < 0xFFFF3000u);
    Ped p;
    if (!appearance(g, p, 10, z, 0)) return 0;
    std::copy(pos, pos + 3, p.body.pos);
    p.body.placeOnGround(&g.collision);
    p.body.setHeading(heading);
    giveWeapon(p, 5, -1, false);
    const uint32_t id = p.uid;
    peds.push_back(std::move(p));
    return id;
}

bool Pedestrians::appearance(Game& g, Ped& p, int type, const Traffic::ZoneInfo& z, int subtype) {
    p.uid = nextUid_++;
    p.type = type;
    p.subtype = 0;
    // CreateRandomPed: gangs and other ped types in mask 0xC99A9 use subtype 1; civilians roll one from the zone's
    // ped makeup (cPopInfoManager::GetSubType -> cPedInfoManager::ResolveId); cops use GetCopSubType (0 when not wanted)
    if (type >= 0 && type <= 0x13 && (0xC99A9u >> type & 1)) p.subtype = 1;
    else if (type == 10) p.subtype = subtype >= 0 ? subtype : Traffic::copSubType(g);
    else if (type == 1) {
        if (const auto* makeup = g.traffic.pedMakeup(z.pedMakeup)) {
            int total = 0;
            for (auto [id, w] : *makeup) total += w;
            int r = total ? (int)Rand16Critical((uint32_t)total) : 0;
            for (auto [id, w] : *makeup) {
                if ((r -= w) >= 0) continue;
                if (id < records_.size()) p.subtype = records_[id].subtype;
                break;
            }
        }
    }
    if (!record(p.type, p.subtype)) {   // no such ped in pedinfo.bin: use the first of its type
        p.subtype = 0;
        if (!record(p.type, 0)) return false;
    }
    dress(p, z.sex, [&] {   // CreateRandomPed: AssociateWithPlayer with the player's zone
        int32_t at[3];
        g.focus(at);
        p.moneyTier = moneyTier(g.traffic.zones().affluenceAt(at[0], at[1]), p.moneyTier);
    });
    p.body.playerControlled = false;
    p.wander.socialStart = (uint16_t)g.frame;
    p.wander.initialized = true;
    return true;
}

bool Pedestrians::createDriver(Game& g, Vehicle& car, int type, const Traffic::ZoneInfo& zone, int subtype) {
    if (!car.uid || car.dead() || car.seatUser[0] != -1) return false;
    Ped p;
    if (!appearance(g,p,type,zone,subtype)) return false;
    p.vehicle=car.uid; p.seat=0;
    car.seatOffset(0,p.seatPosition);
    car.localToWorld(p.seatPosition,p.body.pos);
    p.body.setHeading(car.heading());
    p.body.hidden=p.body.attached=true;
    car.seatUser[0]=(int)p.uid;
    car.copDriver=type==10;
    peds.push_back(std::move(p));
    return true;
}

bool Pedestrians::exitOccupant(Game& g, Vehicle& car, int seat, bool forgetTraffic) {
    if(seat<0 || seat>=4) return false;
    if(car.seatUser[seat]==-1) return true;
    if(car.seatUser[seat]<0) return false;
    for(Ped& p:peds) if(p.uid==(uint32_t)car.seatUser[seat] && p.vehicle==car.uid) {
        if (p.puppet.world) { // a host NPC replica may be jacked; the host validates the driver's claim
            int32_t door[3]; car.doorSpawnPoint(seat, door); car.localToWorld(door, p.body.pos);
            p.vehicle = p.puppet.vehicle = 0; p.seat = -1;
            p.body.hidden = p.body.attached = false; car.seatUser[seat] = -1;
            return true;
        }
        if(p.exiting || p.puppet.on) return false;   // (another player cannot be pulled out of his vehicle)
        p.exiting=true; p.body.hidden=false;
        car.seatOffset(seat,p.seatPosition); p.seatPosition[2]-=0x2800;
        car.doorSpawnPoint(seat,p.exitTarget); p.exitTarget[1]-=0x800;
        p.body.playOneShot(0xE,0xF,(seat&1)!=0);
        const int anim=0xE + p.body.bodySet*0x113;
        const uint32_t rate=(uint32_t)(g.pedSprites.rate(anim)<<4)>>12;
        const uint32_t frames=rate ? g.pedSprites.numFrames(anim)*30/rate : 0;
        const int32_t fraction=frames ? 4096/(int32_t)frames : 0;
        for(int k=0;k<3;++k) p.exitVelocity[k]=(int16_t)(((int64_t)fraction*(p.exitTarget[k]-p.seatPosition[k]))>>12);
        car.openDoor(seat);
        if (forgetTraffic) g.traffic.forget(car.uid);
        car.setToPhysics(true);
        return false;
    }
    car.seatUser[seat]=-1; // stale mod-removed pedestrian handle
    return true;
}

void Pedestrians::updateOccupant(Game& g, Ped& p) {
    for(Vehicle& car:g.cars) if(car.uid==p.vehicle) {
        bool done=false;
        if(p.exiting) {
            done=p.body.stepOneShot(&g.pedSprites);
            for(int k=0;k<3;++k) p.seatPosition[k]=done ? p.exitTarget[k] : p.seatPosition[k]+p.exitVelocity[k];
        }
        car.localToWorld(p.seatPosition,p.body.pos);
        p.body.setHeading(car.heading());
        std::copy(car.vel,car.vel+3,p.body.vel);
        if(done) {
            if(car.seatUser[p.seat]==(int)p.uid) car.seatUser[p.seat]=-1;
            p.vehicle=0; p.seat=-1; p.exiting=false;
            p.body.hidden=p.body.attached=false;
            p.body.placeOnGround(&g.collision);
            car.engineOn=false;
            if(p.exitFlee.set) {   // cFleeOnFoot from a reaction: away from the threat
                p.exitFlee.set=false;
                const int32_t from[3]={p.exitFlee.from[0],p.exitFlee.from[1],p.exitFlee.from[2]};
                react(g,p,-1,from,p.exitFlee.fromCar);
            } else if (underOrders(p)) {
                // a mission ped's exit is its order (scriptOrders): it does not flee
            } else if (p.enforcer.leavingVehicle) {
                p.enforcer.leavingVehicle = false;
                p.flee = {};
            } else {
                // Until the full carjacking reaction task is ported, a displaced driver exits then flees.
                p.flee.on=p.flee.straight=true; p.flee.fromCar=car.uid;
                std::copy(car.pos,car.pos+3,p.flee.from);
            }
        }
        return;
    }
    p.vehicle=0; p.seat=-1; p.exiting=false;
    p.body.hidden=p.body.attached=false;
    p.body.placeOnGround(&g.collision);
}

void Pedestrians::releaseOccupants(Game& g, Vehicle& car, bool killed) {
    for(Ped& p:peds) if(p.vehicle==car.uid) {
        if (p.puppet.on) killed = false;   // its own game decides whether it dies
        int32_t door[3]; car.doorSpawnPoint(p.seat,door); car.localToWorld(door,p.body.pos);
        if(car.seatUser[p.seat]==(int)p.uid) car.seatUser[p.seat]=-1;
        p.vehicle=0; p.seat=-1; p.exiting=false;
        p.body.hidden=p.body.attached=false;
        std::fill(p.body.vel,p.body.vel+3,0);
        p.body.placeOnGround(&g.collision);
        if(killed && p.body.takeDamage(p.body.health)) {
            p.deadFrames=0;
            TheSound().pedDeath(p.body.pos,p.male,false);
        }
    }
}

void Pedestrians::knockOffDriver(Game& g, Vehicle& car, const int32_t dir[3]) {
    for (Ped& p : peds) {
        if (p.vehicle != car.uid || p.seat != 0 || p.puppet.on) continue;
        if (car.seatUser[0] == (int)p.uid) car.seatUser[0] = -1;
        p.vehicle = 0; p.seat = -1; p.exiting = false;
        p.body.hidden = p.body.attached = false;
        std::copy(car.pos, car.pos + 3, p.body.pos);   // HelperWarpOutOf: at the vehicle's position
        p.body.placeOnGround(&g.collision);
        std::fill(p.body.vel, p.body.vel + 3, 0);
        if (p.body.knockedOff(dir) || p.body.dead) { p.deadFrames = 0; p.rollFrames = -1; }
        g.addBlood(p.body.pos, 1);   // type 21 bleeds one drop
        if (p.body.dead) TheSound().pedDeath(p.body.pos, p.male, false);
        else react(g, p, 0, car.pos, 0);   // ReactToDamage: GetAction(21) is action 0
        return;
    }
}

void Pedestrians::discardOccupants(Vehicle& car) {
    peds.erase(std::remove_if(peds.begin(),peds.end(),[&](const Ped& p) {
        if(p.vehicle!=car.uid) return false;
        if(p.seat>=0 && p.seat<4 && car.seatUser[p.seat]==(int)p.uid) car.seatUser[p.seat]=-1;
        return true;
    }),peds.end());
}

void Pedestrians::runOver(Game& g, Ped& p) {
    if (p.body.attached) return;   // (held to the vehicle he gets into)
    for (const Vehicle& v : g.cars) {
        int32_t normal[3], depth;
        if (!vehicleContact(p.body, v, normal, depth)) continue;
        if (p.script.getIn.vehicle == v.uid) p.script.getIn.near = true;   // cNewGetInVehicle::OnCollision
        const bool wasDead = p.body.dead;
        const int health = p.body.health;
        const bool impact = p.body.vehicleImpact(v, normal, false);
        if (p.body.health != health) {
            g.addBlood(p.body.pos, 1);   // run-over damage (types 8/9): one drop
            if (g.playerCar >= 0 && &g.cars[g.playerCar] == &v) g.pedCrime(p, 8);
        }
        if (impact) {
            p.deadFrames = 0;
            p.rollFrames = -1;
            TheSound().collision(v, std::min(127, v.speed() >> 10));
            Plugins_EmitEvent(CTW_EVENT_PED_KNOCKED_DOWN, v.uid, v.infoId, (int)p.uid);
        }
        if (!wasDead && p.body.dead) {
            TheSound().pedDeath(p.body.pos, p.male, false);
            // cPed::HandlePreDead: a kill by the player's vehicle counts as the player's
            if (g.playerCar >= 0 && &v == &g.cars[g.playerCar]) Stats_PedKilledByPlayer(g, p.type, p.subtype);
        }
    }
}

// Native evasive-handler branch at 0x722210: the scheduled interception cache chooses the vehicle.
// A nearby player in a car preserves the run limit even when there is no qualifying intercept.
bool Pedestrians::evade(Game& g, Ped& p) {
    const int64_t dz = (int64_t)p.body.pos[2] - g.player.pos[2];
    if (g.playerCar < 0 || g.playerCar >= (int)g.cars.size() ||
        dist2(p.body.pos,g.player.pos)+dz*dz > (int64_t)kNearPlayer*kNearPlayer) return false;
    if (p.evading) return true;
    TrafficAvoidance::Intercept hit;
    if (!g.traffic.pedIntercept(g,p.uid,hit) || hit.time >= 30*4096 || hit.pedestrian) return true;
    // The native handler accepts driver types 13/16 (players); ordinary NPC drivers do not trigger its roll.
    const Vehicle& car=g.cars[g.playerCar];
    if (hit.uid != car.uid) return true;
    const int64_t speed2=(int64_t)car.vel[0]*car.vel[0]+(int64_t)car.vel[1]*car.vel[1]+(int64_t)car.vel[2]*car.vel[2];
    if (speed2 < 0x64000001LL) return true;
    int64_t ahead=0;
    for (int k=0;k<3;++k) ahead+=(int64_t)car.fwd[k]*(p.body.pos[k]-car.pos[k]);
    if (ahead < 1) return true;
    const int side = Rand16Critical(2) ? -1 : 1;
    const int32_t dir[2] = {side * car.right[0], side * car.right[1]};
    startRoll(p, dir);
    p.evading = true;
    return true;
}

// On-foot roll setup (0x6fd7bc): select its native facing quadrant while the impulse keeps its own direction.
// Sprite rotation is separate from body facing, as in 0x89ac44; a side roll must not turn the NPC toward its car.
void Pedestrians::startRoll(Ped& p, const int32_t dir[2]) {
    const int16_t angle=padAngle(dir[0],dir[1]);
    const int32_t x=(int32_t)(sinf((float)angle*9.587378e-05f)*4096.f);
    const int32_t y=(int32_t)(sinf((float)(angle+0x4000)*9.587378e-05f)*4096.f);
    const int32_t forward=(int32_t)(((int64_t)x*p.body.fwd[0]+(int64_t)y*p.body.fwd[1])>>12);
    const int64_t right=(int64_t)x*p.body.fwd[1]-(int64_t)y*p.body.fwd[0];
    const int quadrant=forward>2896 ? 0 : forward < -2896 ? 3 : right < -11862016 ? 1 : 2;
    int16_t facing=angle;
    uint8_t rotation=0;
    if (quadrant==1) { facing=padAngle(y,-x);rotation=2; }
    else if (quadrant==2) { facing=padAngle(-y,x);rotation=1; }
    else if (quadrant==3) { facing=(int16_t)(angle+0x7FFF);rotation=3; }
    p.body.setHeading(facing);
    p.body.playOneShot(0x3C,0x3D,false);
    p.body.setAnimationRotation(rotation);
    p.body.vel[0]=p.body.vel[1]=p.body.vel[2]=0;
    p.rollVel[0]=x*0x14;p.rollVel[1]=y*0x14;
    p.rollFrames=0;
}

// cAnimation::ApplyPhysics while rolling on the ground: the speed drops by min(0xFAE, max(0x28, 17 v^2 / 512 x 40))
// / 4096 a frame (v^2 in units^2/s^2, Q12) and stops below 0.5 units/s. Walls stop the roll.
bool Pedestrians::roll(Game& g, Ped& p) {
    if (p.rollFrames < 0) return false;
    ++p.rollFrames;
    const int64_t speed2 = (int64_t)p.rollVel[0] * p.rollVel[0] + (int64_t)p.rollVel[1] * p.rollVel[1];
    if (speed2 < 0x400000) p.rollVel[0] = p.rollVel[1] = 0;
    else {
        const int64_t s = speed2 >> 12;
        const int64_t k = std::clamp((((s + (s << 4)) >> 9) * 40) >> 12, (int64_t)0x28, (int64_t)0xFAE);
        for (int i = 0; i < 2; ++i) p.rollVel[i] = (int32_t)(((int64_t)p.rollVel[i] * (0x1000 - k)) >> 12);
    }
    p.body.vel[0] = p.rollVel[0]; p.body.vel[1] = p.rollVel[1];
    p.movementPrepared = true;
    if (p.body.stepOneShot(&g.pedSprites)) p.rollFrames = -1;
    return true;
}

int Pedestrians::reactionFor(const Ped& p, int action, bool fromPlayer) const {
    const Record* r = record(p.type, p.subtype);
    if (!r) return None;
    int reaction = None;
    for (const Reaction& x : r->reactions) {   // records for this action or any (9); the first roll within its chance
        if (x.action != action && x.action != 9) continue;
        if (Rand32Critical(100) <= x.chance) { reaction = x.reaction; break; }
    }
    // cPed::AdjustPedInVehicleReaction
    if (reaction == VehicleReaction) {
        if (!p.vehicle) reaction = r->maleOnly ? Attack : Flee;
        else if (p.seat != 0) reaction = None;   // cVehicle::IsDriver
    } else if (reaction == Flee && p.vehicle && (action == 0 || action == 5)) {
        if (Rand16Critical(100) > 10) reaction = None;
    }
    // cPed::AdjustCopAgainstPlayerReaction
    if (p.type == 10 && fromPlayer && (action == 0 || action == 4)) reaction = None;
    // cPed::ValidateFemaleReaction (+0x220 = 0, the women's body set)
    if (p.body.bodySet == 0 && (reaction == Attack || reaction == FleeOrGetIn || reaction == Roll)) reaction = Flee;
    return reaction;
}

void Pedestrians::fleeFromVehicle(Game& g, Ped& p, Vehicle& car, const int32_t from[3], uint32_t fromCar) {
    if (p.vehicle != car.uid || p.exiting) return;
    p.exitFlee.set = true;
    std::copy(from, from + 3, p.exitFlee.from);
    p.exitFlee.fromCar = fromCar;
    exitOccupant(g, car, p.seat);
}

void Pedestrians::react(Game& g, Ped& p, int action, const int32_t from[3], uint32_t fromCar, bool fromPlayer) {
    if (p.deadFrames >= 0 || p.flee.on || p.rollFrames >= 0 || p.puppet.on) return;
    const int r = action < 0 ? Flee : reactionFor(p, action, fromPlayer);   // (action -1: the reaction is already chosen)
    if (r == Roll) {   // cRollOutOfVehicle away from the threat
        const double dx = (double)p.body.pos[0] - from[0], dy = (double)p.body.pos[1] - from[1];
        const double len = std::sqrt(dx * dx + dy * dy);
        const int32_t dir[2] = {len > 0 ? (int32_t)(dx / len * 4096) : 0, len > 0 ? (int32_t)(dy / len * 4096) : 0x1000};
        startRoll(p, dir);
        return;
    }
    if (r == Attack && fromPlayer && !g.player.dead && !g.arrested() &&
        (p.weapon == 5 || p.weapon == 8 || p.weapon == 13)) {
        // cPed::HandleReaction(2, entity): AddPedComment(3, uid, true, 100, 600), then cKill(target, 0x0204041B, false)
        TheSound().addPedComment(g, p.uid, 3, 100, 0x258);
        if (!p.script.weapons) giveWeapon(p, p.weapon, 999, true);
        p.script.on = true;
        p.script.reactiveAttack = true;
        Ped::Script::Order o;
        o.kind = Ped::Script::Order::Kill;
        o.target = kPlayerTarget;
        o.flags = 0x0204041Bu;
        p.script.pending = o;
        return;
    }
    if (r != Flee && r != FleeOrGetIn && r != Attack) return;   // unarmed Attack still flees (melee cKill not ported)
    // cFleeOnFoot::SetupFlee: on the pavement network, follow it from whichever end of its link leads away;
    // without one, run straight away
    p.flee = {};
    p.flee.on = true;
    std::copy(from, from + 3, p.flee.from);
    p.flee.fromCar = fromCar;
    p.evading = false;
    int32_t a[3], b[3];
    if (p.prev.valid() && nodeAt(g, p.prev, a) && nodeAt(g, p.cur, b)) {
        const int64_t away[2] = {(int64_t)p.body.pos[0] - from[0], (int64_t)p.body.pos[1] - from[1]};
        const int64_t toA = ((int64_t)a[0] - p.body.pos[0]) * away[0] + ((int64_t)a[1] - p.body.pos[1]) * away[1];
        const int64_t toB = ((int64_t)b[0] - p.body.pos[0]) * away[0] + ((int64_t)b[1] - p.body.pos[1]) * away[1];
        if (toA > toB) { std::swap(p.prev, p.cur); std::swap(a, b); }
        p.target[0] = b[0]; p.target[1] = b[1];
    } else {
        p.flee.straight = true;
    }
}

// cPed::Damage's switch on sDamageInfo type: how many times it calls cGeneralParticleController::AddBlood.
// 3 (taser), 4, 5, 12 and 13 bleed nothing. The chainsaw (12) would use cParticleEmitterBloodSpray, but that
// emitter is never constructed in the Android build (dead code), so type 12 makes no blood particles here.
static int bloodDrops(int type, int damage, int effect) {
    switch (type) {
        case 0: return effect == 0x1D ? 0 : 4;
        case 1: return damage >= 5 ? 15 : 0;
        case 2: return 15;
        case 3: case 4: case 5: case 12: case 13: return 0;
        default: return 1;
    }
}

void Pedestrians::meleeHit(Game& g, Ped& p, int damage, int type, const int32_t from[3], int effect, bool fromPlayer) {
    if (p.vehicle || p.deadFrames >= 0 || p.body.dead) return;   // CanBeHit: alive, not in a closed vehicle
    if (p.puppet.on) {   // another player: their own game takes the damage the player does
        if (fromPlayer) { p.puppet.damage += damage; g.addBlood(p.body.pos, 1); }
        else if (!p.puppet.world && g.multiplayerWorld.role() == CTW_MULTIPLAYER_HOST && damage > 0)
            p.puppet.worldDamage += std::min(damage, 65535 - p.puppet.worldDamage);
        return;
    }
    const int d = damage && 100 * damage < 100 ? 1 : 100 * damage / 100;   // FixDamageForArmour (cPed::Reset: 100)
    const bool killed = p.body.takeDamage(d);
    // cMeleeBasedWeapon::HitStuffHelper: the victim grunts (cAudioManager::DoFightGrunt(ped, false, false))
    TheSound().fightGrunt(p.uid, p.body.pos, p.body.bodySet != 0, false, false);
    // the hit animation (+0xEB: 2 / 16 or 102 / 116; the animation is not ported) comes before type 0's blood
    if (type == 0 && effect != 0x1D) Rand16Critical(2);
    g.addBlood(p.body.pos, bloodDrops(type, d, effect));
    if (killed) {
        p.deadFrames = 0;
        p.rollFrames = -1;
        signalDeath(p);
        TheSound().pedDeath(p.body.pos, p.male, false);
        if (fromPlayer) Stats_PedKilledByPlayer(g, p.type, p.subtype);   // cPed::HandlePreDead
        if (type == 0) Rand32Critical(100);
        if (fromPlayer) Stats_PlayerDamage(g, 0, type, effect);
        Plugins_EmitEvent(CTW_EVENT_PED_KNOCKED_DOWN, 0, -1, (int)p.uid);
        return;
    }
    react(g, p, 0, from, 0, fromPlayer);   // GetAction: types 0 and 12 are action 0
    // after HelperForRegisteringCrimesDoneToThisPed cPed::Damage rolls (and discards) Rand32Critical(100) for type 0
    if (type == 0) Rand32Critical(100);
    if (fromPlayer) Stats_PlayerDamage(g, p.body.health, type, effect);
}

// cBaseExplosion::AffectEntities for the peds: one that can be hit (CanBeHit, inside Damage), alive and visible, within
// reach, takes the blast's damage through its Damage (vtable +0x130) with the way from the blast as its direction.
void Pedestrians::explosion(Game& g, const ExplosionBlast& blast) {
    // Damage's mod callbacks may remove pedestrians or spawn new ones: the hits are gathered first, by uid
    struct Hit { uint32_t uid; int damage; int32_t direction[3]; };
    std::vector<Hit> hits;
    for (const Ped& p : peds) {
        int damage;
        if (p.vehicle || p.body.dead || p.body.hidden || !blast.pedHit(p.body.pos, false, damage)) continue;
        Hit h{p.uid, damage, {0, 0, 0}};
        for (int k = 0; k < 3; ++k) h.direction[k] = p.body.pos[k] - blast.pos[k];
        hits.push_back(h);
    }
    for (const Hit& h : hits) {
        Ped* p = find(h.uid);
        if (!p) continue;
        DamageTarget target;
        target.ped = p;
        Damage(g, target, blast.damageInfo((uint32_t)h.damage, h.direction));
    }
}

// cFleeOnFoot::Process: sprint (ConstrainWalkSpeed(3, 3)); at each node GetNextNode takes the link whose direction
// best matches the way away from the threat (it may turn back), or runs straight away off the network
// (RecomputeFleeTargetForStraightLine: 200 units from the ped, away from the threat).
void Pedestrians::fleeStep(Game& g, Ped& p) {
    for (const Vehicle& v : g.cars)
        if (p.flee.fromCar && v.uid == p.flee.fromCar) std::copy(v.pos, v.pos + 3, p.flee.from);
    const int32_t* from = p.flee.from;
    auto awayFrom = [&](const int32_t at[2], double& ux, double& uy) {
        const double dx = (double)at[0] - from[0], dy = (double)at[1] - from[1], len = std::sqrt(dx * dx + dy * dy);
        ux = len > 0 ? dx / len : 0;
        uy = len > 0 ? dy / len : 1;
    };
    if (!p.flee.straight && dist2(p.body.pos, p.target) <= (int64_t)kFleeArrive * kFleeArrive) {
        // cFleeOnFoot::GetNextNode: sRandomNode from the threat, SetBestDir(normalised node - threat)
        int32_t here[3];
        NodeRef next;
        int32_t away[2] = {0, 0};
        if (nodeAt(g, p.cur, here)) {
            away[0] = here[0] - from[0];
            away[1] = here[1] - from[1];
            if (away[0] || away[1]) Normalise2(away);
        }
        int32_t at[3];
        if (!nodeAt(g, p.cur, here) || !nextNode(g, p.cur, from, away, next) || !nodeAt(g, next, at)) p.flee.straight = true;
        else {
            p.prev = p.cur;
            p.cur = next;
            p.target[0] = at[0];
            p.target[1] = at[1];
        }
    }
    if (p.flee.straight) {
        if ((!p.flee.to[0] && !p.flee.to[1]) || dist2(p.body.pos, p.flee.to) <= (int64_t)kFleeArrive * kFleeArrive) {
            double ux, uy;
            awayFrom(p.body.pos, ux, uy);
            p.flee.to[0] = p.body.pos[0] + (int32_t)(ux * 0xC8000);
            p.flee.to[1] = p.body.pos[1] + (int32_t)(uy * 0xC8000);
        }
        p.target[0] = p.flee.to[0];
        p.target[1] = p.flee.to[1];
    }
    gotoTarget(g, p, p.target, 3, true);
}

// Native process-manager movement records (0x916498 / 0x9162E0), for the on-foot population. An entity that
// requests movement and moves less than sqrt(1509950) starts a record. It becomes stuck at tick 46 unless it
// has moved one unit from the recorded XY point, or stopped requesting movement. This is unrelated to the
// player's separate counter for hanging in the air.
void Pedestrians::updateStuck(Ped& p, const int32_t before[3]) {
    auto& s = p.stuck;
    if (!p.wantsMovement || p.body.dead || p.body.attached) { s = {}; return; }
    if (!s.tracked) {
        int64_t moved2 = 0;
        for (int k = 0; k < 3; ++k) { const int64_t d = (int64_t)p.body.pos[k] - before[k]; moved2 += d*d; }
        if (moved2 >= 1509950) return;
        s.tracked = true;
        std::copy(p.body.pos, p.body.pos + 2, s.origin);
        s.frames = 0;
    }
    if (dist2(p.body.pos, s.origin) >= 0x1000000) { s = {}; return; }
    if (++s.frames >= 46) s.stuck = true;
}

// The native on-foot goto's entity-stuck branch (0x710228) substitutes a random point ten units away for
// ten ticks, then retries the original target. It does not reverse the pavement nodes. Blocked-target and
// dynamic-contact detours need their original sensor flags; only the established entity-stuck branch is here.
void Pedestrians::gotoTarget(Game& g, Ped& p, const int32_t target[2], int maxLevel, bool sprint) {
    if (p.go.detourFrames) --p.go.detourFrames;
    if (!p.go.detourFrames && p.stuck.stuck) {
        const int16_t angle = (int16_t)(Rand32Critical(0xFFFFu) - 0x7FFF);
        p.go.target[0] = p.body.pos[0] + 10 * (int32_t)(sinf((float)angle * 9.587378e-05f) * 4096.f);
        p.go.target[1] = p.body.pos[1] + 10 * (int32_t)(sinf((float)(angle + 0x4000) * 9.587378e-05f) * 4096.f);
        p.go.detourFrames = 10;
    }
    const int32_t* aim = p.go.detourFrames ? p.go.target : target;
    if (p.go.detourFrames && dist2(p.body.pos, aim) <= (int64_t)kFleeArrive * kFleeArrive)
        p.go.detourFrames = 0;
    Player::Input in;
    in.moving = true;
    in.heading = padAngle(aim[0] - p.body.pos[0], aim[1] - p.body.pos[1]);
    in.maxLevel = (uint8_t)maxLevel;
    in.sprint = sprint;
    p.body.act(in, &g.pedSprites);
    p.wantsMovement = p.movementPrepared = true;
}

void Pedestrians::linkPoint(const int32_t a[3], const int32_t b[3], int32_t ratio, int32_t out[2]) {
    const int32_t encoded = (int16_t)(((int64_t)ratio * 10000) >> 12);
    const int32_t t = encoded * 4096 / 10000;
    for (int k = 0; k < 2; ++k)
        out[k] = (int32_t)(((int64_t)a[k] * (4096-t)) >> 12) + (int32_t)(((int64_t)b[k] * t) >> 12);
}

// Native wander state 0 (0x721E5C) / on-foot network rejoin: approach the nearest pavement link at level 1.
// Native link targets store the ratio in ten-thousandths (0x6EE1BC), then expand it back to Q12 (0x6EE498).
// The original's secondary road-network query still needs the local-area road-link cache.
bool Pedestrians::rejoin(Game& g, Ped& p) {
    auto& w = p.wander;
    auto wait = [&] {
        Player::Input in;
        in.maxLevel = 2;
        p.body.act(in, &g.pedSprites);
        p.movementPrepared = true;
    };
    if (!w.joining) {
        NodeRef a, b;
        int32_t at[3], ratio;
        if (!g.localArea.nearestNodePosition(g, p.body.pos, 1000 * 4096, a, b, at, ratio) &&
            !g.localArea.nearestNodePosition(g, p.body.pos, 1000 * 4096, a, b, at, ratio, 0)) {
            p.cur = {}; p.prev = {};
            wait();
            return false;
        }
        int32_t A[3], B[3];
        if (!nodeAt(g, a, A) || !nodeAt(g, b, B)) { wait(); return false; }
        linkPoint(A, B, ratio, w.joinTarget);
        p.prev = a; p.cur = b;
        setTarget(g, p);
        w.joining = true;
    }
    if (dist2(p.body.pos, w.joinTarget) <= (int64_t)kFleeArrive * kFleeArrive) {
        w.joining = false;
        w.phase = Ped::Wander::Walk;
        if (p.cur.network == 0) p.prev = p.cur;
        wait();
        return true;
    }
    gotoTarget(g, p, w.joinTarget, 1);
    return true;
}

// cIdle(flags 0, duration): repeat the original 172/173 one-shot until the timed task completes. Locomotion
// still decelerates and physics still integrates; the task overrides the sprite cycles supplied to cPed::Act.
bool Pedestrians::idle(Game& g, Ped& p) {
    auto& w = p.wander;
    if (!w.idleFrames || --w.idleFrames == 0) {
        w.phase = Ped::Wander::Walk;
        w.idleAnimation = false;
        Player::Input in;
        in.maxLevel = 2;
        p.body.act(in, &g.pedSprites);
        p.movementPrepared = true;
        return true;
    }
    Player::Input in;
    in.maxLevel = 2;
    in.taskAnimation = true;
    p.body.act(in, &g.pedSprites);
    if (!w.idleAnimation) {
        p.body.playOneShot(172, 173, false, true);
        w.idleAnimation = true;
    } else if (p.body.stepOneShot(&g.pedSprites)) w.idleAnimation = false;
    p.movementPrepared = true;
    return true;
}

void Pedestrians::wander(Game& g, Ped& p) {   // Native wander processing (0x721760): supported on-foot states
    if (roll(g, p)) return;
    if (p.flee.on) { fleeStep(g, p); return; }
    auto& w = p.wander;
    if (!w.initialized) { w.socialStart = (uint16_t)g.frame; w.initialized = true; }
    // Native long-frame schedule (0x8D47B8 / 0x8D47EC): the 16-bit clock handles wrap at 65536.
    int elapsed = (uint16_t)g.frame - w.socialStart;
    if (elapsed < -32767) elapsed += 65536;
    const bool socialDue = elapsed >= 150;
    if (socialDue) w.socialStart = (uint16_t)g.frame;
    if (talk(g,p)) return;
    if (w.phase == Ped::Wander::Mooch && idle(g, p)) return;
    int32_t node[3];
    if (!p.cur.valid() || !nodeAt(g, p.cur, node)) w.phase = Ped::Wander::Rejoin;
    if (w.phase == Ped::Wander::Rejoin) { rejoin(g, p); return; }
    if (socialDue) {
        const bool opportunity=Rand16Critical(100)<=10;
        if (opportunity && canTalk(p) && p.socialFriend) {
            startTalk(p);
            Player::Input in;in.maxLevel=2;p.body.act(in,&g.pedSprites);
            p.movementPrepared=true;
            return;
        }
        const auto* paths = p.cur.network == 1 ? g.collision.pedPaths(p.cur.cx, p.cur.cy) : nullptr;
        const bool moochNode = p.cur.network == 0 ? (g.roads.node(p.cur.index).flags & 0x2000) != 0 :
            paths && p.cur.index < paths->nodes.size() && (paths->nodes[p.cur.index].flags & 0x2000);
        if (p.type == 1 && p.subtype != 1 && moochNode && Rand16Critical(100) <= 74) {
            w.phase = Ped::Wander::Mooch;
            w.idleFrames = Rand32Critical(70) + 20;
            w.idleAnimation = false;
            // AddSubTask does not process the newly created idle task until the next slice.
            Player::Input in;
            in.maxLevel = 2;
            p.body.act(in, &g.pedSprites);
            p.movementPrepared = true;
            return;
        }
    }
    const bool evasive = evade(g, p);
    if (!evasive) p.evading = false;      // cWanderPath +0x6A is cleared once the player's car is gone
    if (roll(g, p)) return;
    if (!p.go.detourFrames && dist2(p.body.pos, p.target) <= (int64_t)kArrive * kArrive && !advance(g, p)) {
        w.phase = Ped::Wander::Rejoin;
        p.cur = {}; p.prev = {};
        Player::Input in;
        in.maxLevel = 2;
        p.body.act(in, &g.pedSprites);
        p.movementPrepared = true;
        return;
    }
    // Process first caps the maximum at 2. Rain/joggers raise its minimum to 2; a nearby player's car skips the
    // ordinary (1,1) walking restriction. A later (3,3) constraint cannot override that existing maximum.
    int maxLevel = 1;
    if ((p.type == 1 && p.subtype == 1) || g.world.timeCycle().value(28) >= 2048.f || evasive) maxLevel = 2;
    gotoTarget(g, p, p.target, maxLevel);
}

void Pedestrians::update(Game& g) {
    if (g.multiplayerWorld.client()) {
        for (Ped& p : peds) if (p.puppet.on) {
            puppetStep(g, p);
            if (!p.vehicle && !p.body.dead) p.body.advance(&g.collision, false);
        }
        return;
    }
    // still, upright vehicles are boxes for walking peds (as for the player in Game::tick)
    std::vector<Collision::Box> still;
    for (const Vehicle& c : g.cars) {
        if (c.vel[0] || c.vel[1] || c.vel[2] || c.up[2] < 0xFD8) continue;
        still.push_back({c.pos[0], c.pos[1], c.pos[2] + c.hz, c.hx, c.hy, c.hz, (int16_t)-c.heading(), 0});
    }
    // cPed::Process's dead-body timer (+0x34A), ahead of the ped's think (here for all the peds before the first one
    // thinks). A living ped (health +0x35F) keeps 0x258. A dead one the script does not hold (cEntity +0x77 bit 0, set by
    // cEntity::OnReferenced) counts down by 1 << time slice (0) to 0, and at 0 is held at 1 while its upper sprite has
    // not faded (cPedSprite +0x3F >= 2; the fade starts once the timer is under 2): the legs' sprite (+0x2C0) in place of
    // the upper one (+0x2B8) once the arms are off (+0x338 bit 22). At 0 the ped is destroyed:
    // cPed::OnPreDestroyFromDespawn (nothing for a ped on foot), then the vtable +0x48 Destroy, the erase here.
    // (Before the count, cPed::SetDead, vtable +0x1F0, returns at once: +0x77 bit 2 is already clear for a dead ped.)
    // After it (and cEntity::Process, sVirtYoke), a bleeding ped (+0x338 bit 10) bleeds a drop
    // (cGeneralParticleController::AddBlood). Not ported: the destruction of a dead ped in a vehicle (cPed::OnPreDestroyFromDespawn warps the driver out
    // and destroys the vehicle with it: the port keeps both).
    // (Its other removal, a timer not 0, out of view, 0x1C39000000 or more from the player, is ShouldBeDestroyed's below.)
    for (Ped& p : peds) {
        if (p.puppet.on) continue;
        if (p.body.health) p.deadTimer = 0x258;
        else if (!held(p)) {
            p.deadTimer = p.deadTimer < 1 ? 0 : (uint16_t)(p.deadTimer - 1);
            if (!p.deadTimer && p.body.spriteFade[p.body.armsOff ? 1 : 0] >= 2) p.deadTimer = 1;
        }
        if (p.body.bleeding) g.addBlood(p.body.pos, 1);
    }
    peds.erase(std::remove_if(peds.begin(), peds.end(), [](const Ped& p) {
        return !p.puppet.on && !p.deadTimer && !p.vehicle;
    }), peds.end());
    for (Ped& p : peds) {
        p.body.playerControlled = false;
        if (p.talkingCooldown) --p.talkingCooldown; // native 0x8576ac, time slice zero
        if (p.talk.role!=Ped::Talk::None && (p.body.dead || p.body.reacting() || p.vehicle || p.flee.on || p.rollFrames>=0))
            finishTalk(p);
        p.movementPrepared = false;
        p.wantsMovement = false;
        if (p.puppet.on) { p.body.obstacles = still; puppetStep(g, p); continue; }
        // (cAITaskHub::Process runs the hub's current thread: while thread 2's cDazed is it, the orders' threads 0 and 1
        // wait, their pending orders too)
        if (underOrders(p) && !p.dazed.on) scriptOrders(g, p);
        const bool getsIn = p.script.cur.kind == Ped::Script::Order::EnterVehicle && !p.body.dead;
        if (p.script.getIn.on && !getsIn) {   // (its order is gone, or he is dead)
            if (p.body.dead) p.script.cur = {};
            getInOver(g, p);
        }
        if(p.vehicle) {
            if (getsIn && !p.dazed.on && p.script.dive.state == Ped::Script::Dive::None) getInStep(g, p);
            updateOccupant(g,p);
            continue;
        }
        p.body.obstacles = still;
        bool beginDazed = false;
        if ((p.dazed.on || p.dazed.pending) && dazedThread(g, p, beginDazed)) {}
        else if (p.body.reacting()) {
            p.body.actReaction(&g.pedSprites, vehicleAbove(g, p.body), Fires_PedOnFire(g, p.uid), g.view.pos);
            p.movementPrepared = true;
        }
        else if (p.deadFrames >= 0) { p.body.stepOneShot(&g.pedSprites); p.movementPrepared = true; }
        else if (underOrders(p)) scriptStep(g, p);
        else if (!policeStep(g, p)) wander(g, p);
        if (beginDazed) {   // cAITaskThread::OnSleep for thread 0, then BeginPending on thread 2
            getInSleep(g, p);
            if (underOrders(p)) scriptSleep(p);
            p.dazed.cur = p.dazed.next;
            p.dazed.on = true;
            p.dazed.pending = false;
        }
        updateSocialSensor(g,p);
        if (!p.body.reacting() && !p.body.dead && p.deadFrames >= 0) p.deadFrames = -1;
    }
    contacts(g);
    for (Ped& p : peds) {
        if(p.vehicle) continue;
        runOver(g, p);
        if (p.deadFrames >= 0) ++p.deadFrames;
        if (!p.movementPrepared && !p.body.reacting()) continue;
        const int32_t before[3] = {p.body.pos[0], p.body.pos[1], p.body.pos[2]};
        p.body.advance(&g.collision, p.deadFrames < 0);
        updateStuck(p, before);
        if (p.rollFrames >= 0) { p.rollVel[0] = p.body.vel[0]; p.rollVel[1] = p.body.vel[1]; }
    }
    if (g.playerCar < 0 && !g.player.hidden && !g.player.attached) for (const Vehicle& car : g.cars) {
        int32_t normal[3], depth;
        if (!vehicleContact(g.player, car, normal, depth)) continue;
        const int health = g.player.health;
        g.player.vehicleImpact(car, normal, true);
        if (g.player.health != health) g.addBlood(g.player.pos, 1);
    }
    for (Ped& p : peds) {   // cPed::SetDead asks every ped but the player to drop its goodies; cPed::Process drops them
        if (p.body.dead && !p.deathSeen) p.deathSeen = p.dropPending = !p.puppet.on;
        if (p.body.dead) signalDeath(p);   // (the deaths that come from the ped's own step: run over, drowned)
        if (p.dropPending && !p.vehicle && !p.body.hidden) dropGoodies(g, p);
    }
    // cPed::ShouldBeDestroyed: about 85 units from the player and off screen
    int32_t f[3];
    g.focus(f);
    peds.erase(std::remove_if(peds.begin(), peds.end(), [&](const Ped& p) {
        return !p.vehicle && !p.puppet.on && !held(p) && dist2(p.body.pos, f) >= kRemoveDist2 &&
               !(g.multiplayerWorld.role() == CTW_MULTIPLAYER_HOST && g.multiplayerWorld.nearPlayer(g, p.body.pos, 100 * 4096)) &&
               !g.view.canSee(p.body.pos, 0x2000) && !g.multiplayerWorld.seenByOthers(g, p.body.pos, 0x2000);
    }), peds.end());
    // cSegregatedLimb::Process: cProcessManager::Process walks its lists in order, the peds' (cPed's cSimpleMover, list
    // 0) before the limbs' (cEntity::cEntity(2)): a limb thrown this frame moves this frame, and reads its ped's timer as
    // the ped's process left it
    limbs.process(g);
}

bool Pedestrians::touching(const Player& a, const Player& b) {
    int32_t n[3];
    return sphereContact(a, b, n) || sphereContact(b, a, n);
}

void Pedestrians::contacts(Game& g) {
    std::vector<Player*> bodies;
    if (g.playerCar < 0 && !g.player.hidden && !g.player.attached) bodies.push_back(&g.player);
    for (Ped& p : peds) if (!p.body.hidden && !p.body.attached) bodies.push_back(&p.body);
    for (size_t a = 0; a < bodies.size(); ++a) for (size_t b = a + 1; b < bodies.size(); ++b) {
        int32_t n[3];
        if (!sphereContact(*bodies[a], *bodies[b], n)) {
            if (!sphereContact(*bodies[b], *bodies[a], n)) continue;
            for (int32_t& v : n) v = -v;
        }
        bodies[a]->dynamicContact(n, bodies[b]->vel);
        for (int32_t& v : n) v = -v;
        bodies[b]->dynamicContact(n, bodies[a]->vel);
    }
}

bool Pedestrians::vehicleAbove(const Game& g, const Player& body) {
    for (const Vehicle& car : g.cars) {
        const int16_t* axes[3] = {car.right,car.fwd,car.up};
        int32_t p[3], hit[3], normal[3], depth;
        for (int i = 0; i < 3; ++i) {
            int64_t dot = 0;
            for (int k = 0; k < 3; ++k) dot += ((int64_t)body.pos[k]-car.pos[k])*axes[i][k];
            p[i] = (int32_t)(dot >> 12);
        }
        const Collision::Box box{0,0,car.hz,car.hx,car.hy,car.hz,0,0};
        if (Collision::sphereVBox(p,0xC00,box,hit,normal,depth)) return true;
    }
    return false;
}

void Pedestrians::render(const PedSprites* sprites, const PedLight* light, float alpha,
                         const std::vector<Vehicle>* cars, const int32_t* camera) const {
    for (const Ped& p : peds) {
        if (p.body.hidden) continue;
        auto pose=p.body.renderPose(sprites,p.uid,p.type,p.body.dead ? CTW_CHARACTER_DEAD : 0,alpha);
        if (cars && p.vehicle && p.body.attached)   // getting out: the vehicle's frame, as the player's has it
            for (const Vehicle& car : *cars) {
                if (car.uid != p.vehicle) continue;
                for (int i = 0; i < 3; ++i) {
                    pose.attachment_basis[i] = car.right[i] / 4096.f;
                    pose.attachment_basis[3 + i] = car.fwd[i] / 4096.f;
                    pose.attachment_basis[6 + i] = car.up[i] / 4096.f;
                    pose.attachment_anchor[i] = pose.position[i];
                }
                if (p.exiting && !car.isBike()) {   // (where it ends up beside the car)
                    int32_t at[3];
                    car.localToWorld(p.exitTarget, at);
                    for (int i = 0; i < 3; ++i) pose.attachment_anchor[i] = at[i] / 4096.f;
                }
                pose.flags |= CTW_CHARACTER_ATTACHMENT_FRAME;
                pose.attachment_vehicle = car.uid;
                break;
            }
        if (!Plugins_RenderCharacter(pose)) p.body.render(sprites, light, camera);
    }
}

// The frame's sprite fade counters (Player::spriteFade, stepped by the sprite's render), after the frame's camera, as the original draws
// after its processes: each sprite the port draws (Pedestrians::render's peds, a puppet on its bike, the player on foot
// or riding) that the camera sees, cBaseCam::CanSee(the point it is drawn at, 0x2000). The fading argument is
// the dead body's drawing's, for a dead ped, its timer (+0x34A) under 2; cPed::Render passes false.
// cPed::RenderDead for a cut body (+0x338 bit 21): with the legs off (bit 23) it draws no legs but sets their sprite's
// +0x3F to 1, and with the arms off too (bits 22 and 23) it stops the body (cSimpleMover::SetVelocity(0)).
// Not ported: where it draws the cut body's halves, apart at angles from the ped's slot in gGamePoolManager's ped pool
// (the port's peds keep no pool slots), the points the camera test takes here (the port tests the ped's position).
void Pedestrians::spriteFades(Game& g) {
    auto step = [&](Player& b, const int32_t upper[3], const int32_t legs[3], bool fading) {
        if (g.view.canSee(upper, 0x2000)) b.stepSpriteFade(0, fading);
        if (g.view.canSee(legs, 0x2000)) b.stepSpriteFade(1, fading);
    };
    int32_t up[3], legs[3];
    for (Ped& p : peds) {
        if (!p.body.hidden && p.body.dead) p.body.deadBodyStill();
        if (!p.body.hidden && p.body.dead && !p.body.inWater && p.body.cut && p.body.legsOff) {
            if (g.view.canSee(p.body.pos, 0x2000)) p.body.stepSpriteFade(0, p.deadTimer < 2);
            p.body.spriteFade[1] = 1;
            if (p.body.armsOff) p.body.deadStop();   // (SetVelocity: the three words, as DeadStop clears them)
            continue;
        }
        if (!p.body.hidden) { step(p.body, p.body.pos, p.body.pos, p.body.dead && p.deadTimer < 2); continue; }
        if (!p.puppet.on || !p.vehicle) continue;
        for (const Vehicle& c : g.cars)
            if (c.uid == p.vehicle && c.isBike()) { c.riderRenderPos(up, legs); step(p.body, up, legs, false); }
    }
    if (!g.player.hidden) step(g.player, g.player.pos, g.player.pos, false);
    else if (g.playerCar >= 0 && g.cars[g.playerCar].isBike()) {
        g.cars[g.playerCar].riderRenderPos(up, legs);
        step(g.player, up, legs, false);
    }
}

// ---- PC multiplayer: puppets ----------------------------------------------------------------------------------
Pedestrians::Ped* Pedestrians::find(uint32_t uid) {
    for (Ped& p : peds) if (p.uid == uid) return &p;
    return nullptr;
}

const Pedestrians::Ped* Pedestrians::find(uint32_t uid) const {
    for (const Ped& p : peds) if (p.uid == uid) return &p;
    return nullptr;
}

uint32_t Pedestrians::spawnPuppet(Game& g, const int32_t pos[3], int16_t heading, int body, int upper, int legs) {
    Ped p;
    p.uid = nextUid_++;
    p.type = 1;
    p.male = body != 0;
    p.body.bodySet = body;
    p.body.palUpper = upper;
    p.body.palLegs = legs;
    p.body.playerControlled = false;
    p.body.invulnerable = true;
    p.ambientDisabled = true;   // nobody stops it for a chat
    p.dropWeapon = p.dropMoney = false;
    p.puppet.on = true;
    std::copy(pos, pos + 3, p.body.pos);
    std::copy(pos, pos + 3, p.puppet.target);
    p.body.placeOnGround(&g.collision);
    p.body.setHeading(heading);
    p.puppet.heading = heading;
    peds.push_back(std::move(p));
    return peds.back().uid;
}

bool Pedestrians::removePuppet(Game& g, uint32_t uid) {
    for (size_t i = 0; i < peds.size(); ++i) {
        Ped& p = peds[i];
        if (p.uid != uid || !p.puppet.on) continue;
        for (Vehicle& car : g.cars)
            for (int& user : car.seatUser) if (user == (int)uid) user = -1;
        peds.erase(peds.begin() + (long)i);
        return true;
    }
    return false;
}

// ---- mission peds under script orders ---------------------------------------------------------------------------------
// WorldImpl::CreatePed(type, player) -> cPopulationManager::CreateMissionPed, cPed::SetPedType(type, 0), cIdle. The ped is
// made where the script says, as Ped::Create would be (the script sets its position or warps it into a vehicle next).
// Not ported: cPed::SetUmbrella (the port's peds hold no umbrella). The script's reference count (+0x38) is kept by the
// handles of script/ped.h (reference / dereference); a ped used by its uid alone stays until removeMissionPed.
uint32_t Pedestrians::createMissionPed(Game& g, int type, const int32_t pos[3], int subtype) {
    Ped p;
    p.uid = nextUid_++;
    p.type = type;
    p.subtype = subtype;
    dress(p, 0);   // cPed::cPed and cPed::SetPedType (the looks and the rolls they make)
    p.body.playerControlled = false;
    p.ambientDisabled = true;   // WorldImpl::CreatePed clears cPed +0xE6 (IsAmbientBehaviourAllowed): cWanderPath's chats
                                // (HasTalkingOpportunity, CanBeMasterSlave) skip it, and it runs no wander path
    p.script.on = true;
    p.handles.random = false;
    p.ownThreats = true;        // WorldImpl::CreatePed: cPed::ClearAllEnemies, cPed::ClearAllFriends
    // cPed::SetPedType: the assigned weapon (GiveWeapon(weapon, 999, false), rolled by dress), the record's fire chance
    // and burst length (a burst longer than it is cut to it)
    p.script.weapons = std::make_shared<WeaponManager>();
    if (p.weapon) p.script.weapons->give(p.weapon, 0x3E7, false);
    if (const Record* info = record(p.type, p.subtype)) {
        p.script.fire.chance = info->fireChance;
        p.script.fire.burstLength = info->burst;
        if (p.script.fire.burst > info->burst) p.script.fire.burst = info->burst;
    }
    std::copy(pos, pos + 3, p.body.pos);
    p.body.placeOnGround(&g.collision);
    peds.push_back(std::move(p));
    return peds.back().uid;
}

// Ped::GiveWeapon: types 1 to 27 go to cPed::GiveWeapon -> cWeaponManager::GiveWeapon(type, ammo, replace)
bool Pedestrians::giveWeapon(Ped& p, int type, int ammo, bool replace) {
    if ((uint32_t)(type - 1) > 0x1A) return false;
    if (!p.script.weapons) p.script.weapons = std::make_shared<WeaponManager>();
    return p.script.weapons->give(type, ammo, replace);
}

void Pedestrians::setFireChance(Ped& p, unsigned chance) { p.script.fire.chance = (uint8_t)chance; }   // cPed::SetFireChance

// Entity::SetProofs: each flag sets its bit of cEntity +0x6E or clears it (cEntity::ClearProof)
void Pedestrians::setProofs(Ped& p, bool a1, bool a2, bool a3, bool a4, bool a5, bool a6, bool a7, bool a8, bool a9) {
    const auto set = [&](bool on, uint16_t bit) { p.proofs = on ? (uint16_t)(p.proofs | bit) : (uint16_t)(p.proofs & ~bit); };
    set(a1, 0x1);
    set(a3, 0x2);
    set(a4, 0x8);
    set(a5, 0x40);
    set(a6, 0x100);
    set(a2, 0x400);
    set(a7, 0x2000);
    set(a8, 0x800);
    set(a9, 0x8000);
}

// Ped::SetKill(target, flags): cKill(cTarget::Set(target), flags | 0x41B, false) for AddOrder(task, 0, true), the pending
// order.
// Not ported: cKill for flags without 0x10000000 (it then weighs cover: cKill::SecurePosition, cKill::IsUnderFire and
// the cFindCover and CreateGoto sub-tasks) or without 0x400000 (iAITask::IsTargetBlocked then reads cWeaponManager +3,
// which the port's manager does not keep): such an order is not taken. Nor is the player as the target (cKill asks
// cPlayer::IsArrestedOrDead of him).
bool Pedestrians::setKill(Ped& p, uint32_t target, uint32_t flags) {
    flags |= 0x41B;
    if ((flags & 0x10400000u) != 0x10400000u || !p.script.weapons || !find(target)) return false;
    Ped::Script::Order o;
    o.kind = Ped::Script::Order::Kill;
    o.target = target;
    o.flags = flags;
    p.script.pending = o;
    return true;
}

void Pedestrians::attackPlayer(Ped& p) {   // cPed::HandleReaction(Attack) on the player, forced (no reaction roll).
    p.script.on = true;
    p.script.reactiveAttack = true;
    Ped::Script::Order o;
    o.kind = Ped::Script::Order::Kill;
    o.target = kPlayerTarget;
    o.flags = 0x0204041Bu;
    p.script.pending = o;
}

void Pedestrians::setMale(Ped& p, bool male) {   // cPed::SetMale
    const Record* info = record(p.type, p.subtype);
    if (info && info->maleOnly && male) return;
    if (info && info->femaleOnly && !male) return;
    if (p.type == 10 || p.subtype == 3 || p.subtype == 4) return;
    p.male = male;
    p.body.bodySet = male ? 1 : 0;
    if (!male) {   // ChooseRandomFemalePalette
        p.body.palUpper = 30 + (int)Rand16Critical(5);
        p.body.palLegs = 30 + (int)Rand16Critical(5);
    } else if ((unsigned)(p.body.palUpper - 30) <= 4) {   // ChooseRandomMalePalette: only a woman's palettes are replaced
        p.body.palUpper = (int)Rand16Critical(5);
        p.body.palLegs = (int)Rand16Critical(5);
    }
}

void Pedestrians::setColour(Ped& p, int upper, int legs) {   // cPed::SetColour: ePedPal is the palette plus one
    p.body.palUpper = upper - 1;
    p.body.palLegs = legs - 1;
}

// Ped::WarpIntoVehicle(vehicle, seat, false) -> cSeats::WarpInto: seat -1 is the first free one; a seat in use, or past the
// vehicle's seats, fails. The seat taken, the ped is in it (cSeats::WarpToSeat) as traffic's driver is.
// Not ported: cVehicle::RemovePed's other work when the ped was in a vehicle already (beyond freeing its seat), and
// cEntity::SetTimeSlice (the port steps every ped every frame).
bool Pedestrians::warpIntoVehicle(Game& g, Ped& p, Vehicle& car, int seat) {
    if (seat == -1) {
        for (seat = 0; seat < 4 && (seatHolder(g, car, seat) || seat >= car.numSeats()); ++seat) {}
        if (seat == 4) return false;
    } else if (seat < 0 || seat >= 4 || seatHolder(g, car, seat) || seat >= car.numSeats()) return false;
    takeSeat(g, p, car, seat);
    return true;
}

void Pedestrians::takeSeat(Game& g, Ped& p, Vehicle& car, int seat) {
    if (p.vehicle)
        for (Vehicle& was : g.cars)
            if (was.uid == p.vehicle && p.seat >= 0 && p.seat < 4 && was.seatUser[p.seat] == (int)p.uid) was.seatUser[p.seat] = -1;
    p.vehicle = car.uid;
    p.seat = seat;
    p.exiting = false;
    car.seatOffset(seat, p.seatPosition);
    car.localToWorld(p.seatPosition, p.body.pos);
    p.body.setHeading(car.heading());
    p.body.hidden = p.body.attached = true;
    car.seatUser[seat] = (int)p.uid;
    if (seat == 0) car.copDriver = p.type == 10;
}

// Ped::SetExitVehicle(delay, false, closeDoor): a cExitCar order (cPed::Vehicle() must be set) for AddOrder(task, 0, true);
// cAITaskThread::AddPending keeps one pending order and a later one replaces it. The constructor's roll is made now:
// Rand16Critical(0x32) for the delay (+0x38).
// Not ported: the middle argument (it picks the task flags 0x1B or 0x41B, which cExitCar's sub-tasks read), and
// cAITaskHub::Add's refusal of orders when the hub's +0x35 is clear (cAITaskHub::cAITaskHub sets it to 1; the code that
// clears it is not ported).
bool Pedestrians::setExitVehicle(Ped& p, bool delay, bool closeDoor) {
    if (!p.vehicle) return false;
    Ped::Script::Order o;
    o.kind = Ped::Script::Order::ExitVehicle;
    o.delayFrames = delay ? (int)Rand16Critical(0x32) : 0;
    o.closeDoor = closeDoor;
    p.script.pending = o;
    return true;
}

// Ped::SetGoTo(point, 0): cTargetHarness over cGotoTargetOnFootStraightLine(cTarget::Set(point)), the pending order.
void Pedestrians::setGoTo(Ped& p, const int32_t point[3]) {
    Ped::Script::Order o;
    o.kind = Ped::Script::Order::GoTo;
    std::copy(point, point + 3, o.point);
    p.script.pending = o;
}

void Pedestrians::setWalking(Ped& p, bool walking) {   // Ped::SetWalking: +0x35B is 2, or 0 when it was 2
    if (walking) p.script.moveRate = 2;
    else if (p.script.moveRate == 2) p.script.moveRate = 0;
}

namespace {
// an order for cAITaskHub's thread 0 from the script: the ped is its, whatever it was doing of its own
void giveOrder(Pedestrians::Ped& p, const Pedestrians::Ped::Script::Order& o) {
    p.script.on = true;
    p.script.reactiveAttack = false;
    p.flee = {};
    p.script.pending = o;
}
}  // namespace

// Ped::SetGoTo(entity, 0): the same goto on cTarget::Set(entity).
void Pedestrians::setGoTo(Ped& p, const Target& who) {
    Ped::Script::Order o;
    o.kind = Ped::Script::Order::GoTo;
    o.who = who;
    giveOrder(p, o);
}

// Ped::SetIdle(flags, stop): cIdle(flags | 0x41B), which stands (its eIdleFlags 0xF plays no animation) until another
// order comes; `stop` takes the ped's walk away at once (cPed::SetToHaveNoSpeed).
void Pedestrians::setIdle(Ped& p, bool stop) {
    Ped::Script::Order o;
    o.kind = Ped::Script::Order::Idle;
    giveOrder(p, o);
    if (stop) p.body.setToHaveNoSpeed();
}

// Ped::SetFlee(entity, flags): cFleeOnFoot(cTarget::Set(entity), flags | 0x41B, 100000 units), whose constructor has the
// ped cry out (cAudioManager::AddPedComment(0x16, .., true, 100, 1000)).
void Pedestrians::setFlee(Game& g, Ped& p, const Target& from, uint32_t flags) {
    TheSound().addPedComment(g, p.uid, 0x16, 100, 0x3E8);
    Ped::Script::Order o;
    o.kind = Ped::Script::Order::Flee;
    o.who = from;
    o.flags = flags | 0x41B;
    giveOrder(p, o);
}

// Ped::ClearAllOrders: cAITaskHub::RemoveAll, every task of the three threads (the script's order and the pending one, a
// dive or a hit's cAnimation, a daze), then cPed::ApplyDefaultOrders for a ped a script refers to: cIdle(4).
// Not ported: a getting out of a vehicle that has begun is not broken off (the port's exitOccupant is not a task).
bool Pedestrians::clearAllOrders(Ped& p) {
    if (p.body.dead) return false;
    auto& s = p.script;
    s.cur = {};
    s.exit = {};
    s.kill = {};
    s.dive = {};
    p.rollFrames = -1;
    p.dazed = {};
    if (p.body.reacting()) { p.body.resetReaction(); p.deadFrames = -1; }
    Ped::Script::Order idle;
    idle.kind = Ped::Script::Order::Idle;
    giveOrder(p, idle);
    s.fire.yoke.setFire(false);
    return true;
}

bool Pedestrians::targetPos(const Game& g, const Target& t, int32_t out[3]) const {
    if (t.kind == Target::OfPlayer) { g.focus(out); return true; }
    if (t.kind == Target::OfPed) {
        const Ped* p = find(t.uid);
        if (p) std::copy(p->body.pos, p->body.pos + 3, out);
        return p != nullptr;
    }
    if (t.kind == Target::OfVehicle)
        for (const Vehicle& c : g.cars)
            if (c.uid == t.uid) { std::copy(c.pos, c.pos + 3, out); return true; }
    return false;
}

// cPed::OnReferenced -> cEntity::OnReferenced: the ped is held (Pedestrians::held), it stays through distance and death and
// a hit does not make it react.
// Not ported: +0x35C (a ped of the population keeps its own pace until the script gives it an order), the sector's own
// count (it would keep the ped's sector loaded: here the ped stays without it, as a mission's car does), and the reference
// the ped's vehicle gets with it (the port's vehicles count none; Game::removeCar keeps an occupied one).
void Pedestrians::reference(Ped& p) { ++p.handles.references; }

// cPed::OnDereferenced -> cEntity::OnDereferenced, at the last reference: its callbacks go; a random ped goes back to the
// population (OnEnterRandomPopulation: it finishes its order, then takes up its wander path), any other is destroyed
// (Destroy, vtable +0x48).
// Not ported: cAISensorCone::ClearLockedTarget and the WhenGameCleansUp list; cDailyRoutine's things to do, which would
// take over a cIdle the script left (the port's ped starts on its wander path).
void Pedestrians::dereference(Game& g, uint32_t uid) {
    Ped* p = find(uid);
    if (!p || --p->handles.references > 0) return;
    p->handles.references = 0;
    p->handles.whenDead.clear();
    p->handles.whenDamaged.clear();
    p->handles.whenEntersVehicle.clear();
    if (!p->handles.random) {
        p->script.on = true;
        removeMissionPed(g, uid);
        return;
    }
    using Order = Ped::Script::Order;
    p->script.on = p->script.reactiveAttack = false;
    p->ambientDisabled = false;
    if (p->script.pending.kind == Order::Idle) p->script.pending = {};
    if (p->script.cur.kind == Order::Idle) p->script.cur = {};
    if (p->script.weapons) {
        p->weapon = p->script.weapons->current()->type;
        if (!underOrders(*p)) p->body.upperAim = false;
    }
}

void Pedestrians::leaveVehicle(Game& g, Ped& p) {
    if (!p.vehicle) return;
    for (Vehicle& car : g.cars)
        if (car.uid == p.vehicle && p.seat >= 0 && p.seat < 4 && car.seatUser[p.seat] == (int)p.uid) car.seatUser[p.seat] = -1;
    p.vehicle = 0;
    p.seat = -1;
    p.exiting = false;
    p.exitFlee.set = false;
    p.script.exit = {};
    p.body.hidden = p.body.attached = false;
}

void Pedestrians::signalDeath(Ped& p) {   // cEntity::SetDead: cEventManager::Event of the list at +0x80 +0xC
    if (p.handles.deathEvent) return;
    p.handles.deathEvent = true;
    gEventManager().event(p.handles.whenDead);
}

namespace {
int threatIndex(const std::vector<uint16_t>& first, int type, int subtype) {   // cPedInfoManager::ToIndex
    if (type < 0 || type >= (int)first.size()) return -1;
    const int index = first[type] + subtype;
    return index >= 0 && index < 56 ? index : -1;
}
bool threatSet(const std::array<uint8_t, 7>& t, int index) { return index >= 0 && (t[index >> 3] >> (index & 7) & 1); }
}  // namespace

bool Pedestrians::isFriend(const Ped& p, int type, int subtype) const {
    const Record* r = p.ownThreats ? nullptr : record(p.type, p.subtype);
    if (!p.ownThreats && !r) return false;
    return threatSet(r ? r->friends : p.friends, threatIndex(firstRecord_, type, subtype));
}

bool Pedestrians::isEnemy(const Ped& p, int type, int subtype) const {
    const Record* r = p.ownThreats ? nullptr : record(p.type, p.subtype);
    if (!p.ownThreats && !r) return false;
    return threatSet(r ? r->enemies : p.enemies, threatIndex(firstRecord_, type, subtype));
}

void Pedestrians::ownThreats(Ped& p) const {
    if (p.ownThreats) return;
    p.ownThreats = true;
    if (const Record* r = record(p.type, p.subtype)) { p.enemies = r->enemies; p.friends = r->friends; }
}

void Pedestrians::befriend(Ped& p, int type, int subtype) const {
    ownThreats(p);
    int first = subtype, last = subtype;
    if (subtype < 0) {   // cThreats::SetAll: every record of the type
        first = 0;
        last = -1;
        for (const Record& r : records_) last += r.type == type;
    }
    for (int sub = first; sub <= last; ++sub) {
        const int index = threatIndex(firstRecord_, type, sub);
        if (index >= 0) p.friends[index >> 3] |= (uint8_t)(1 << (index & 7));
    }
}

bool Pedestrians::removeMissionPed(Game& g, uint32_t uid) {
    for (size_t i = 0; i < peds.size(); ++i) {
        if (peds[i].uid != uid || !peds[i].script.on) continue;
        for (Vehicle& car : g.cars)
            for (int& user : car.seatUser) if (user == (int)uid) user = -1;
        peds.erase(peds.begin() + (long)i);
        return true;
    }
    return false;
}

// Ped::SetDive(direction, flags, entity) for a ped in a vehicle: cRollOutOfVehicle(direction, flags | 0x41B, entity,
// false) for AddOrder(task, 1, true), thread 1's pending order. (Its constructor's heading from the direction is
// replaced by HandleCarJump's before anything reads it.)
// Not ported: Ped::SetDive on foot (a cAnimation of state 0xB along the direction at strength 0x1E), a target entity
// (cRollOutOfVehicle::JumpLikeWoo then aims the yoke at it), and flag 0x80000 (state 1: the task ends with its
// animation and the sub-task's result): such an order is not taken.
bool Pedestrians::setDive(Ped& p, uint32_t flags) {
    if (!p.script.on || !p.vehicle || (flags & 0x80000)) return false;
    p.script.dive.state = Ped::Script::Dive::Pending;
    return true;
}

// cRollOutOfVehicle::HandleCarJump: the ped leaves its seat where the seat is (cVehicle::GetSeatOffsetLocalSpace in the
// world), unless that is 7.5 units or more under the sea level (then the task ends); it faces as the vehicle does
// (cEntity::SetForward) and takes 10 from the vehicle as a type 8 hit that leaves it a point of health
// (sDamageInfo +0x2C = 0x10). `dir` is the way out of the seat in the world: cVehicle::GetSeatExitDirection's x (to
// the right of an odd seat, to the left of an even one) turned by the vehicle's matrix; the task rolls that way.
// Not ported: cVehicle::JackSeat's work beyond freeing the seat and putting the ped there, the y of the exit direction
// (GetSeatExitDirection writes x alone and the listing reads the rest of the vector off the stack: taken as 0), and
// the boats' exemption from the damage (classes 0x29 to 0x2B, which the port does not have).
bool Pedestrians::handleCarJump(Game& g, Ped& p, int32_t dir[2]) {
    Vehicle* car = nullptr;
    for (Vehicle& c : g.cars) if (c.uid == p.vehicle) car = &c;
    if (!car || p.seat < 0 || p.seat >= 4) return false;
    const int seat = p.seat;
    const int32_t x = (seat & 1) ? 0x1000 : -0x1000;
    dir[0] = (int16_t)((uint32_t)(x * car->right[0]) >> 12);
    dir[1] = (int16_t)((uint32_t)(x * car->right[1]) >> 12);
    int32_t local[3], at[3];
    car->seatOffset(seat, local);
    car->localToWorld(local, at);
    if (at[2] < -0x7800) return false;
    if (car->seatUser[seat] == (int)p.uid) car->seatUser[seat] = -1;
    const uint32_t from = car->uid;
    p.vehicle = 0;
    p.seat = -1;
    p.exiting = false;
    p.body.hidden = p.body.attached = false;
    p.body.setHeading(car->heading());
    std::copy(at, at + 3, p.body.pos);
    DamageInfo info = DamageInfo::from(DamageInfo::CarSource, from, 0xA, 8);
    info.dir[0] = dir[0];
    info.weaponType = 0x1D;
    info.flags2C = 0x10;
    DamageTarget target;
    target.ped = &p;
    Damage(g, target, info);
    return true;
}

// The task hub's process for thread 0, and the exit task. With nothing running the pending order begins this frame
// (cAITaskThread::BeginPending); with one running it is told to end and is deleted (the pending order begins on the next
// frame). A cExitCar order, or the one ClearedVehicle gives a goto whose ped is in a vehicle, runs as cExitCar's process does:
// state 1 counts its delay down by one a frame, then (cVehicle::IsLawVehicle apart) the ped gets out; once out the door is
// closed when asked (state 5) and the task is done.
// Not ported: cExitCar's operation planning (SetNextOperation, GetExitOffset, CheckExitValidity), its door opening, roll out
// of a moving vehicle and AddExitCarAnimation / AddExitBikeAnimation sub-tasks, and a law vehicle's wait for a cop: the exit
// is exitOccupant's (the door, the animation and the walk out of the seat); and cAITaskThread::UpdateDailyRoutine.
void Pedestrians::scriptOrders(Game& g, Ped& p) {
    auto& s = p.script;
    if (p.body.dead) return;
    // cAITaskHub::Process runs one thread a frame, the highest with an order pending taking over from a lower one:
    // thread 1's cRollOutOfVehicle. Its Process: state 0 is HandleCarJump (false: the task is done), then state 2 with
    // a cAnimation of state 0xB as its sub-task, along the way out of the seat at strength 0x14 (the roll); state 2 is
    // JumpLikeWoo, which is done when the animation is.
    // Not ported: the yoke's +0xC8 and +0xB2 (the animation the task asks of it), +0x62, +0x7D, +0x7E and +0x8E, and a
    // bike's rider (a cAnimation of state 0xC along the bike's facing instead).
    // Not ported: cRollOutOfVehicle::JumpLikeWoo's fire while rolling, the player's (cPlayer::ControlWrapper) or at a target entity
    if (s.dive.state != Ped::Script::Dive::None) {
        if (s.dive.state == Ped::Script::Dive::Pending) {
            s.dive.state = Ped::Script::Dive::Begun;
            return;
        }
        if (s.dive.state == Ped::Script::Dive::Begun) {
            int32_t way[2] = {0, 0x1000};
            if (!p.vehicle || !handleCarJump(g, p, way)) { s.dive = {}; return; }
            if (p.body.dead) { s.dive = {}; return; }
            const int16_t heading = padAngle(way[0], way[1]);
            const int32_t dir[2] = {(int32_t)(sinf((float)heading * 9.587378e-05f) * 4096.f),                      // fastsin
                                    (int32_t)(sinf((float)(int16_t)(heading + 0x4000) * 9.587378e-05f) * 4096.f)};
            startRoll(p, dir);
            s.dive.state = Ped::Script::Dive::Rolling;
            return;
        }
        if (p.rollFrames >= 0) return;
        s.dive = {};
    }
    if (s.pending.kind != Ped::Script::Order::None) {
        if (s.cur.kind == Ped::Script::Order::None) {
            s.cur = s.pending;
            s.pending = {};
            s.exit = {};
            s.kill = {};
            s.flee = {};
            if (s.cur.kind == Ped::Script::Order::ExitVehicle) {
                s.exit.on = true;
                s.exit.delayFrames = s.cur.delayFrames;
                s.exit.closeDoor = s.cur.closeDoor;
            }
            if (s.cur.kind == Ped::Script::Order::EnterVehicle) s.getIn = s.cur.getIn;
        } else {
            s.cur = {};
            s.exit = {};
            return;
        }
    }
    if (s.cur.kind == Ped::Script::Order::Kill && killOver(g, p)) {   // the task is done
        s.cur = {};
        s.exit = {};
        s.kill = {};
        if (s.reactiveAttack && s.pending.kind == Ped::Script::Order::None) {
            s.on = false;
            s.reactiveAttack = false;
        }
        if (!underOrders(p)) {   // the ped's own ways follow: cPed::HandleWeapons lets go of the fire
            s.fire.yoke.setFire(false);
            p.body.upperAim = false;
        }
    }
    if ((s.cur.kind == Ped::Script::Order::GoTo || s.cur.kind == Ped::Script::Order::Kill ||
         s.cur.kind == Ped::Script::Order::Flee ||
         (s.cur.kind == Ped::Script::Order::EnterVehicle && s.getIn.state == 2 && s.getIn.sub)) &&
        !s.exit.on && p.vehicle) {
        // the on-foot goto's process (cNewGetInVehicle's sub-task too), cKill's and cFleeOnFoot's: a ped in a vehicle is
        // cleared out of it first, iAITask::ClearedVehicle's
        // cExitCar(vehicle, ped, ped type != 10, flags, true), its delay rolled as the constructor does
        s.exit.on = true;
        s.exit.delayFrames = p.type != 10 ? (int)Rand16Critical(0x32) : 0;
        s.exit.closeDoor = true;
    }
    if (!s.exit.on) return;
    auto& e = s.exit;
    if (!e.started) {
        if (!p.vehicle) {   // cExitCar's process: no vehicle before it is out - it ends
            s.exit = {};
            if (s.cur.kind == Ped::Script::Order::ExitVehicle) s.cur = {};
            return;
        }
        if (e.delayFrames > 0) { --e.delayFrames; return; }
        e.vehicle = p.vehicle;
        e.seat = p.seat;
        e.started = true;
        for (Vehicle& car : g.cars)
            if (car.uid == p.vehicle) exitOccupant(g, car, p.seat, false);
        return;
    }
    if (p.vehicle) return;   // still on its way out (updateOccupant)
    if (e.closeDoor)
        for (Vehicle& car : g.cars)
            if (car.uid == e.vehicle) car.closeDoor(e.seat);
    s.exit = {};
    if (s.cur.kind == Ped::Script::Order::ExitVehicle) s.cur = {};
}

// cAITaskThread::OnSleep for a mission ped's thread 0, when thread 2's cDazed takes the hub from it (cAITaskHub::Process:
// thread 2 has the highest pending order, the running thread's task has its frame with the sleep request, sTaskIn +0x22,
// which none of the orders' tasks reads). With an order pending, the running one is deleted. Otherwise the running
// order is put back as the pending one, to begin again (cAITaskThread::BeginPending, processed that frame) once the
// cDazed is done and deleted: the first task of its chain that is not auxiliary (IsAuxiliaryTask, vtable +0x50: true for
// cTargetHarness alone) is Reset (vtable +0x20) and its sub-task deleted (iAITask::DeleteSubTask): the goto's
// (cGotoTargetOnFootStraightLine::Reset does nothing; its sub-task is ClearedVehicle's cExitCar), cKill's (cKill::Reset:
// +0x38 back to 2; cStandStillAndFire deleted, its OnDelete iAITask's) and cIdle's (cIdle::Reset does nothing). An order
// the script gives meanwhile replaces the slept one (cAITaskThread::AddPending, replacing).
// Not ported: cAITaskThread::OnSleep for thread 1 (daze refuses a ped rolling out of its vehicle) and the sleep of thread
// 0 under a damage response's cAnimation (the port's mission peds keep their orders through a reaction).
void Pedestrians::scriptSleep(Ped& p) {
    auto& s = p.script;
    if (s.pending.kind == Ped::Script::Order::None) s.pending = s.cur;
    s.cur = {};
    s.exit = {};
    s.kill = {};
    s.flee = {};   // (cFleeOnFoot::Reset: its state 0)
}

// sVirtYoke::ConstrainWalkSpeed(min, max) on the yoke's rate limits: +0xAE is the least rate, +0xAD the most (the port's
// Player::Input.maxLevel; its level_ is the ePedMoveRate itself: 0 standing, 1 walk, 2 run, 3 sprint, as wander's walk
// at 1 and a jogger's run at 2 have it). A least rate of 3 asks for the sprint (+0x6B).
// Not ported: +0xAE as a floor (the on-foot controller has no least rate: it matters only to a ped told to move).
namespace {
struct YokeRates { int max, min; bool sprint; };

// cSimpleMover::ApplyDynamicAvoidance(target, nullptr, true, true, ignore, side, &obstacle) for a ped on foot: nothing
// for a ped standing still (its velocity, cSimpleMover +0xB8, all zero); otherwise cLocalAreaKnowledge::GetIntercept on
// the player's knowledge (+0x438) for the ped's entry, against vehicles and peds both. An intercept nearer than the target
// (the distances squared from the ped, the point of contact against the target) gives cDynamicAvoidance's course round
// it (cDynamicAvoidance::Calculate(nullptr, side)) as the new target. `obstaclePed`: the obstacle is a cPed or the player
// (class 0x35 or 0x36). The ignored entity is the goto's target entity (yoke +0xA6 bit 3 clear and cTarget +0x1E bit 5):
// none for a point.
bool pedDynamicAvoidance(Game& g, const Pedestrians::Ped& p, int32_t target[3], bool& obstaclePed,
                         const Pedestrians::Target& ignore) {
    const int32_t* v = p.body.vel;
    if ((int64_t)v[0] * v[0] + (int64_t)v[1] * v[1] + (int64_t)v[2] * v[2] == 0) return false;
    TrafficAvoidance::Intercept hit;
    using Avoid = TrafficAvoidance;
    using Who = Pedestrians::Target;
    const Avoid::Ref skip = ignore.kind == Who::OfPed ? Avoid::Ref{Avoid::Kind::Pedestrian, ignore.uid}
                            : ignore.kind == Who::OfVehicle ? Avoid::Ref{Avoid::Kind::Vehicle, ignore.uid}
                            : ignore.kind == Who::OfPlayer ? Avoid::Ref{Avoid::Kind::Player, 0} : Avoid::Ref{};
    if (!g.traffic.avoidance().interceptPed(g, p.uid, hit, true, true, skip)) return false;
    int64_t toHit = 0, toTarget = 0;
    for (int k = 0; k < 3; ++k) {
        const int64_t h = (int32_t)((uint32_t)hit.source[k] - (uint32_t)p.body.pos[k]);
        const int64_t t = (int32_t)((uint32_t)target[k] - (uint32_t)p.body.pos[k]);
        toHit += h * h;
        toTarget += t * t;
    }
    if (toTarget < toHit) return false;
    obstaclePed = hit.pedestrian;
    bool side = false;
    int32_t aim[3];
    DynamicAvoidance(p.body.pos, hit, target).calculate(aim, side);
    std::copy(aim, aim + 3, target);
    return true;
}
}  // namespace

// The on-foot goto's process (cGotoTargetOnFootStraightLine) between cTarget::WillComplete and the cPed +0x2F0 object:
// the ped's way round what is in its path, on the target it heads for this frame (cTarget::GetWorldPos: the goto's
// point). It is tried for a ped in view, alive and visible (cEntity +0x77 bits 1 to 3), and not while the player drives
// faster than 0x13F21B79 (the speed squared) unless the ped is a cop (cPed +0x34C 10); a ped in a vehicle (sTaskIn +8)
// never comes here. Going round a ped or the player, it says so (cAudioManager::AddPedComment(0x15, .., true, 0x46,
// 0x258)). Then cSimpleMover::ApplyWallAvoidance, which leaves the target as it is.
// In view: bit 1 is UpdateIsInViewStatus's copy of +0x64 bit 2, which the world sectors' UpdateObjectVisibility sets
// when cBaseCam::CanSee(cEntity) sees its sphere: the ped constructor's +0x5C and +0x5E, centre one unit along the
// entity's up row (+0x48: (0, 0, 1) for the port's peds, which stand upright) and radius two units; seen by the camera of
// either player (gPlayers, the second as another player's view). The port tests the camera as it is this frame.
void Pedestrians::pedAvoidance(Game& g, const Ped& p, int32_t target[3], const Target& ignore) {
    const int32_t centre[3] = {p.body.pos[0], p.body.pos[1], (int32_t)((uint32_t)p.body.pos[2] + 0x1000)};
    const bool inView = g.view.canSee(centre, 0x2000) || g.multiplayerWorld.seenByOthers(g, centre, 0x2000);
    if (!inView || p.body.dead || p.body.hidden) return;
    if (g.playerCar >= 0 && g.playerCar < (int)g.cars.size() && p.type != 10) {
        const int32_t* v = g.cars[g.playerCar].vel;
        if ((int64_t)v[0] * v[0] + (int64_t)v[1] * v[1] + (int64_t)v[2] * v[2] > 0x13F21B79) return;
    }
    bool obstaclePed = false;
    if (pedDynamicAvoidance(g, p, target, obstaclePed, ignore) && obstaclePed)
        TheSound().addPedComment(g, p.uid, 0x15, 0x46, 0x258);
}

namespace {
void constrainWalkSpeed(YokeRates& y, int least, int most) {
    if ((least | most) == 0) { y.max = y.min = 0; return; }
    const int oldMin = y.min, oldMax = y.max;
    int now = oldMin;
    if (oldMin < least && oldMax >= least) {
        y.min = now = least;
        if (least == 3) y.sprint = true;
    }
    if (oldMax > most && now <= most) y.max = most;
}
}  // namespace

// The on-foot half of the current order: the on-foot goto's process once the ped is alive (Entity::IsAlive, +0x77 bit 2,
// is the gate at its start: scriptStep returns for a dead ped) and out of any vehicle. cTarget::WillComplete ends the
// order when the ped is within the target's radius of it in x and y (a circle: dx^2 + dy^2 against the radius squared; a
// point target has no radius, so the 1 unit it is clamped to) and the ped stands (cIdle). Otherwise the yoke's rates
// start at the ped's own most (cPed +0x35C: 2, written by cPed::OnReferenced when WorldImpl::CreatePed takes the script's
// reference; the least is 0) and the goto applies, in its order:
//  - the sensor-cone flag (task flag 0x40000, clear in 0x41B), then in+0x24 (0 in every task's input, so no Constrain(2, 3));
//    Constrain(least, 2) is skipped for a ped the script holds (cEntity::OnReferenced sets +0x77 bit 0); one it has let
//    go of (cPed::OnDereferenced: +0x35C is 3) has it;
//  - cPed +0x35B (Ped::SetWalking): 3 and 4 give Constrain(2, 3), any other nonzero v gives Constrain(v - 1, v - 1);
//  - the slow-down near the target (radius * 100 / distance above 0x32): Constrain(least, 1). cTarget::GetRadius is 0
//    for a point or an entity (its flag bit 0 is clear), 2 units for cFleeOnFoot's nodes;
//  - the sprint request of the branch at loc_710AE0 needs the most rate 3: the script's reference leaves it at 2.
// An entity (cTarget::Set(entity)) is a target that moves, and the way round leaves it out of the obstacles; its radius is
// none, so the goto is done within a unit of it, and done when it is gone (cTarget::IsValid).
// Before that, the way round what is in its path (pedAvoidance): the point it heads for may be moved past an obstacle.
// The ped then goes for the point at those rates by gotoTarget (heading to the target, its stuck detour).
// Not ported: iAITask::IsTargetBlocked and StandardSlice, the stuck/blocked timers (+0x42, +0x44, +0x45), the wall-jump
// and jump animations (task flags 0x1000000 and 0x2000000, clear in a goto's 0x41B), yoke +0x84 (set within 3 units of
// the target), SetFacing (the task may always finish) and the cPed +0x2F0 object.
bool Pedestrians::scriptGoto(Game& g, Ped& p, const int32_t to[3], int32_t radius, int least, int most, const Target& ignore) {
    const auto& s = p.script;
    // cTarget::WillComplete: the radius and the ped's own half speed times 0x88 (a 30th of a second), one unit at least
    const int32_t* v = p.body.vel;
    const uint32_t speed = (uint32_t)std::sqrt((double)((int64_t)v[0] * v[0] + (int64_t)v[1] * v[1] + (int64_t)v[2] * v[2]));
    const int32_t reach = std::max(radius + (int32_t)(((int64_t)((int32_t)speed >> 1) * 0x88) >> 12), kArrive);
    if (dist2(p.body.pos, to) <= ((int64_t)reach * reach & ~(int64_t)0xFFF)) return true;
    const bool isHeld = held(p);
    YokeRates y{isHeld ? 2 : 3, 0, false};
    if (most >= 0) constrainWalkSpeed(y, least, most);   // the task above it, before its sub-tasks
    int32_t aim[3] = {to[0], to[1], to[2]};
    pedAvoidance(g, p, aim, ignore);
    if (!isHeld) constrainWalkSpeed(y, y.min, 2);
    if (s.moveRate) {
        if (s.moveRate == 3 || s.moveRate == 4) constrainWalkSpeed(y, 2, 3);
        else constrainWalkSpeed(y, s.moveRate - 1, s.moveRate - 1);
    }
    int64_t d2 = 0;
    for (int k = 0; k < 3; ++k) {
        const int64_t d = (int32_t)((uint32_t)aim[k] - (uint32_t)p.body.pos[k]);
        d2 += d * d;
    }
    const int32_t distance = (int32_t)std::sqrt((double)d2);
    if (distance && (uint32_t)((int64_t)radius * 100 / distance) > 0x32) constrainWalkSpeed(y, y.min, 1);
    gotoTarget(g, p, aim, y.max, y.sprint);
    return false;
}

// cFleeOnFoot::Process once the ped is out of any vehicle (scriptOrders): state 0 is SetupFlee, which picks the nearest
// link of the pavements within 1000 units (else of the roads) and state 1, or with neither state 3. State 1 is
// cRejoinNetworkOnFoot: a walk (ConstrainWalkSpeed(1, 1)) to the point of the link, within 2 units; then the end of the
// link further along the way from the threat to the ped is the first node. State 2 goes from node to node, within 2 units:
// GetNextNode takes the pavement link that leads most directly away from the threat (sRandomNode::SetBestDir), or on
// a road the neighbour that does. Where it finds none, state 3: RecomputeFleeTargetForStraightLine, straight for the point
// 200 units from the threat on the ped's side of it, and again from there. ConstrainWalkSpeed(3, 3) lets a ped the
// script has let go of sprint; one it holds runs. The task is done once the threat is gone, or 100000 units away. Each
// sub-task takes a frame to be made (iAITask::AddSubTask) in which the ped has no way to go.
// Not ported: the yoke's +0xA6, +0x9C and +0xBE, and cHoldSector (the port's sectors are kept by its streaming).
bool Pedestrians::scriptFlee(Game& g, Ped& p) {
    auto& s = p.script;
    auto& f = s.flee;
    int32_t threat[3];
    if (!targetPos(g, s.cur.who, threat)) { s.cur = {}; return false; }
    int64_t away2 = 0;
    for (int k = 0; k < 2; ++k) {
        const int64_t d = (int32_t)((uint32_t)p.body.pos[k] - (uint32_t)threat[k]);
        away2 += d * d;
    }
    const bool escaped = !(s.cur.flags & 0x40000000u) && (int64_t)0x186A0000 * 0x186A0000 < away2;
    auto toNode = [&](const NodeRef& n) {
        f.node = n;
        f.radius = kFleeArrive;
        return nodeAt(g, n, f.target);
    };
    auto straight = [&] {
        f.state = 3;
        f.radius = 0;
        int32_t d[3];
        int64_t l2 = 0;
        for (int k = 0; k < 3; ++k) {
            d[k] = (int32_t)((uint32_t)p.body.pos[k] - (uint32_t)threat[k]);
            l2 += (int64_t)d[k] * d[k];
        }
        const int32_t length = (int32_t)(uint32_t)std::sqrt((double)l2);
        const int32_t scale = length ? (int32_t)(((int64_t)0xC8000 << 32) / length >> 20) : 0;
        for (int k = 0; k < 3; ++k) d[k] = (int32_t)(((int64_t)scale * d[k]) >> 12);
        if (!length) d[2] = 0xC8000;
        for (int k = 0; k < 3; ++k) f.target[k] = (int32_t)((uint32_t)threat[k] + (uint32_t)d[k]);
    };
    if (!f.sub) {
        if (escaped) { s.cur = {}; return false; }
        if (f.state) { f.sub = 1; return false; }
        int32_t at[3], ratio, a[3], b[3];
        if ((g.localArea.nearestNodePosition(g, p.body.pos, 0x3E8000, f.first, f.second, at, ratio) ||
             g.localArea.nearestNodePosition(g, p.body.pos, 0x3E8000, f.first, f.second, at, ratio, 0)) &&
            nodeAt(g, f.first, a) && nodeAt(g, f.second, b)) {
            linkPoint(a, b, ratio, f.target);
            f.target[2] = at[2];
            f.radius = kFleeArrive;
            f.state = 1;
        } else straight();
        return false;
    }
    bool moved = false, done = false;
    if (f.state == 1) {
        if (f.sub == 1) f.sub = 2;
        else if (f.sub == 2) {
            moved = !scriptGoto(g, p, f.target, f.radius, 1, 1, {});
            if (!moved) f.sub = 3;
        } else done = true;
    } else {
        moved = !scriptGoto(g, p, f.target, f.radius, 3, 3, {});
        done = !moved;
    }
    if (done) {
        f.sub = 0;
        if (f.state == 1) {
            int32_t a[3], b[3];
            f.state = 2;
            if (!nodeAt(g, f.first, a) || !nodeAt(g, f.second, b)) f.state = 0;   // (its sector is no longer loaded)
            else {
                int64_t toFirst = 0, toSecond = 0;
                for (int k = 0; k < 2; ++k) {
                    const int64_t own = (int32_t)((uint32_t)p.body.pos[k] - (uint32_t)threat[k]);
                    toFirst += own * (int32_t)((uint32_t)a[k] - (uint32_t)threat[k]);
                    toSecond += own * (int32_t)((uint32_t)b[k] - (uint32_t)threat[k]);
                }
                toNode(toFirst >= toSecond ? f.first : f.second);
            }
        } else if (f.state == 2) {
            int32_t here[3];
            NodeRef next;
            bool found = false;
            if (nodeAt(g, f.node, here) && f.node.network == 1) {
                int32_t away[2] = {(int32_t)((uint32_t)here[0] - (uint32_t)threat[0]),
                                   (int32_t)((uint32_t)here[1] - (uint32_t)threat[1])};
                if (away[0] || away[1]) Normalise2(away);
                found = nextNode(g, f.node, threat, away, next);
            } else if (f.node.network == 0 && f.node.index < g.roads.count()) {
                int32_t away[3] = {(int32_t)((uint32_t)here[0] - (uint32_t)threat[0]),
                                   (int32_t)((uint32_t)here[1] - (uint32_t)threat[1]), 0};
                if (away[0] || away[1]) Normalise3(away);
                else away[0] = 0x1000;
                int32_t best = -0x1000;
                for (int i = 0; i < g.roads.linkCount(f.node.index); ++i) {
                    const NodeRef n{0, 0, (uint16_t)g.roads.link(f.node.index, i), 0};
                    int32_t at[3];
                    if (!nodeAt(g, n, at)) continue;
                    int32_t way[3], dot = -0x1000;
                    for (int k = 0; k < 3; ++k) way[k] = (int32_t)((uint32_t)at[k] - (uint32_t)here[k]);
                    if (way[0] || way[1] || way[2]) {
                        Normalise3(way);
                        dot = (int32_t)(((int64_t)way[0] * away[0] + (int64_t)way[1] * away[1]) >> 12);
                    }
                    if (dot >= best) { best = dot; next = n; found = true; }
                }
            }
            if (!found || !toNode(next)) straight();
        } else straight();
    }
    if (escaped) s.cur = {};
    return moved;
}

void Pedestrians::scriptStep(Game& g, Ped& p) {
    auto& s = p.script;
    if (p.body.dead) return;
    bool fire = false, acted = false;
    if (s.dive.state == Ped::Script::Dive::Rolling) {   // thread 1 has the ped: the roll's cAnimation
        roll(g, p);
        acted = true;
    } else if (s.cur.kind == Ped::Script::Order::Kill && !s.exit.on) {
        fire = killStep(g, p);
        acted = true;
    } else if (s.cur.kind == Ped::Script::Order::GoTo && !s.exit.on) {
        int32_t to[3] = {s.cur.point[0], s.cur.point[1], s.cur.point[2]};
        const bool there = s.cur.who.kind == Target::None || targetPos(g, s.cur.who, to);   // cTarget::IsValid
        // iAITask::ProcessSubTask: ConstrainWalkSpeed(2, 3) before the goto for a task with the flag 0x20000000
        const bool run = (s.cur.flags & 0x20000000u) != 0;
        acted = there && !scriptGoto(g, p, to, 0, run ? 2 : 0, run ? 3 : -1, s.cur.who);
        if (!acted) s.cur = {};
    } else if (s.cur.kind == Ped::Script::Order::Flee && !s.exit.on) acted = scriptFlee(g, p);
    else if (s.cur.kind == Ped::Script::Order::EnterVehicle && !s.exit.on) acted = getInStep(g, p);
    if (!acted) {
        Player::Input in;   // cIdle
        p.body.act(in, &g.pedSprites);
        p.movementPrepared = true;
    }
    if (!s.weapons) return;
    // cPed::HandleWeapons (sWeaponYoke::SetFire with the yoke's fire) and, every frame, cPed::HandleWeaponsAlways
    s.fire.yoke.setFire(fire);
    Weapons_PedFrame(g, p.body, *s.weapons, s.fire, false, p.uid);
    // (the upper body along the fire direction while a gun fires, as Weapons_NpcFrame has it for the police)
    p.body.upperAim = s.fire.yoke.held && s.weapons->current()->type >= 5;
}

// cKill::Process's tests before anything else: the task is done when its target is gone or no longer alive. (With a
// collective it would ask for a new target; the port's peds have none.)
// Not ported: the test of the target's cPed +0x348 bits 0 and 1 (cPed::SetIgnoredBy: nothing in the port clears them,
// cPed::Reset sets both), which ends the task for a target the ped is to ignore.
bool Pedestrians::killOver(const Game& g, const Ped& p) const {
    if (p.script.cur.target == kPlayerTarget) return g.player.dead || g.arrested();
    const Ped* t = find(p.script.cur.target);
    return !t || t->body.dead;
}

// cKill::Process once the ped is out of any vehicle, for the orders setKill takes (flags 0x10000000 and 0x400000), then
// what cPed::Act makes of the yoke it leaves (cPed::HandleAiming).
// The task: in the water the ped puts its weapon away (cWeaponManager::SetUseWeapon(0, false)). Without a sub-task,
// state 2 becomes 4 (6 while attached); state 4 makes cStandStillAndFire its sub-task; state 6 makes it while attached and else returns to 2; state 3 returns to 2. With
// the sub-task, cStandStillAndFire::Process first: the yoke's target is the task's (+0x58), the ped stands turned to
// it (ConstrainWalkSpeed(0, 0)), or, on the very spot of the target, runs off in a direction Rand16Critical(0xFFFF)
// picks (ConstrainWalkSpeed(3, 3)). Then state 4 says its piece (cAudioManager::AddPedComment(3, .., 100, 600)) and
// stays; state 6 turns to 2 off the attachment, and a state that changed drops the sub-task
// (iAITask::HandleStdTaskRequests).
// The aim (cPed::HandleAimAtExplicitTarget, as the yoke has a target): the fire direction is the normalised way to the
// target (on its very spot a second Rand16Critical(0xFFFF) heading), and the fire is held while the target is within
// cSensorCone::WeaponRangeForTargetDetection (40 units, or cPed +0x367) and the weapon has ammunition.
// Not ported: cKill's timer at +0x3C and its +0x3F (read only where the target is blocked or the task was made with
// its last argument set, neither of which these orders reach), the yoke's +0xA6 (cEntity::HandleAvoidanceSettings) and
// +0xB6, cKill::OutOfRange's +0xBA,
// iAITask::StandardSlice, the special sensor cone (cPed +0x348 bit 8, Ped::SetSpecialSensorCone), the yoke's aim
// heading (+0x22, +0xB0) apart from the fire direction, and cPed::HandleAiming's sensor cone when the yoke has no
// target (the fire direction is then the facing, as its last branch has it).
bool Pedestrians::killStep(Game& g, Ped& p) {
    auto& s = p.script;
    auto& k = s.kill;
    int32_t targetPos[3];
    if (s.cur.target == kPlayerTarget) {
        if (g.player.dead || g.arrested()) return false;
        g.focus(targetPos);
    } else {
        const Ped* t = find(s.cur.target);
        if (!t) return false;
        std::copy(t->body.pos, t->body.pos + 3, targetPos);
    }
    if (!s.weapons) return false;
    if (p.body.inWater) s.weapons->setUse(0, false);
    const int32_t d[3] = {(int32_t)((uint32_t)targetPos[0] - (uint32_t)p.body.pos[0]),
                          (int32_t)((uint32_t)targetPos[1] - (uint32_t)p.body.pos[1]),
                          (int32_t)((uint32_t)targetPos[2] - (uint32_t)p.body.pos[2])};
    const int64_t d2 = (int64_t)d[0] * d[0] + (int64_t)d[1] * d[1] + (int64_t)d[2] * d[2];
    bool target = false, scatter = false;
    int16_t heading = 0;
    if (k.standing) {
        target = true;
        if (d2 == 0) {
            heading = (int16_t)Rand16Critical(0xFFFF);
            scatter = true;
        } else heading = padAngle(d[0], d[1]);
        int next = k.state;
        if (k.state == 4) TheSound().addPedComment(g, p.uid, 3, 100, 0x258);
        else if (k.state == 6) {
            if (!p.body.attached) k.state = 2;
            next = 6;
        }
        if (k.state != next) {
            k.state = next;
            k.standing = false;
        }
    } else {
        switch (k.state) {
            case 2: k.state = p.body.attached ? 6 : 4; break;
            case 4: k.standing = true; break;
            case 6:
                if (p.body.attached) k.standing = true;
                else k.state = 2;
                break;
            default: k.state = 2; break;
        }
    }
    bool fire = false;
    if (target) {
        if (d2 == 0) {
            const int16_t aim = (int16_t)Rand16Critical(0xFFFF);
            p.body.fireDir[0] = (int16_t)(sinf((float)aim * 9.587378e-05f) * 4096.f);                       // fastsin
            p.body.fireDir[1] = (int16_t)(sinf((float)(int16_t)(aim + 0x4000) * 9.587378e-05f) * 4096.f);
            p.body.fireDir[2] = 0;
        } else {
            int32_t n[3] = {d[0], d[1], d[2]};
            Normalise3(n);
            for (int i = 0; i < 3; ++i) p.body.fireDir[i] = (int16_t)n[i];
        }
        const int32_t range = s.rangeOverride ? (int32_t)((uint32_t)s.rangeOverride << 12) : 0x28000;
        const int64_t r2 = ((int64_t)((uint64_t)((int64_t)range * range) << 20) >> 20) & ~(int64_t)0xFFF;
        fire = r2 >= d2 && s.weapons->current()->ammoCount() != 0;
    } else {
        for (int i = 0; i < 3; ++i) p.body.fireDir[i] = (int16_t)p.body.fwd[i];
    }
    Player::Input in;
    if (target) {
        in.moving = true;
        in.heading = heading;
        in.maxLevel = scatter ? 3 : 0;
    }
    p.body.act(in, &g.pedSprites);
    p.movementPrepared = true;
    if (scatter) p.wantsMovement = true;
    return fire;
}

void Pedestrians::puppetStep(Game& g, Ped& p) {
    Ped::Puppet& t = p.puppet;
    // A shared vehicle has one identity and independent occupants in its actual seats.
    if (p.vehicle != t.vehicle || p.seat != t.seat) {
        for (Vehicle& car : g.cars)
            if (car.uid == p.vehicle && p.seat >= 0 && p.seat < 4 && car.seatUser[p.seat] == (int)p.uid)
                car.seatUser[p.seat] = -1;
        p.vehicle = 0; p.seat = -1;
        p.body.hidden = p.body.attached = false;
        for (Vehicle& car : g.cars) {
            if (car.uid != t.vehicle || car.dead() || t.seat < 0 || t.seat >= car.numSeats() || t.seat >= 4) continue;
            if (car.seatUser[t.seat] >= 0 && car.seatUser[t.seat] != (int)p.uid && !t.world) {
                Ped* npc = find((uint32_t)car.seatUser[t.seat]);
                if (npc && (!npc->puppet.on || npc->puppet.world)) {
                    int32_t door[3]; car.doorSpawnPoint(t.seat, door); car.localToWorld(door, npc->body.pos);
                    npc->vehicle = npc->puppet.vehicle = 0; npc->seat = -1;
                    npc->body.hidden = npc->body.attached = false; npc->exiting = false;
                    car.seatUser[t.seat] = -1;
                    g.traffic.forget(car.uid);
                }
            }
            if (car.seatUser[t.seat] != -1 && car.seatUser[t.seat] != (int)p.uid) continue;
            car.seatUser[t.seat] = (int)p.uid;
            p.vehicle = car.uid; p.seat = t.seat;
            car.seatOffset(t.seat, p.seatPosition);
            p.body.hidden = p.body.attached = true;   // a rider is drawn on his bike by the game (Game::render)
            if (g.multiplayerWorld.role() == CTW_MULTIPLAYER_OFF) car.engineOn = true;
        }
        if (!p.vehicle) std::copy(t.target, t.target + 3, p.body.pos);   // out: where its game says
    }
    if (p.vehicle) {
        for (const Vehicle& car : g.cars) {
            if (car.uid != p.vehicle) continue;
            car.localToWorld(p.seatPosition, p.body.pos);
            p.body.setHeading(car.heading());
            std::copy(car.vel, car.vel + 3, p.body.vel);
            if (car.isBike()) {   // as cPed::AnimatePedInVehicle for the player
                if (car.bikeLeaning()) p.body.ride(0xA6, 0xA7, &g.pedSprites);
                else p.body.ride(0x5C, 0x5D, &g.pedSprites);
            }
        }
        return;
    }
    // dying and living again as its own game says
    if (t.dead && !p.body.dead) {
        p.body.invulnerable = false;
        p.body.takeDamage(p.body.health + p.body.armour, true);
        p.body.invulnerable = true;
        p.deadFrames = 0;
        TheSound().pedDeath(p.body.pos, p.male, false);
    } else if (!t.dead && p.body.dead) {
        p.body.resetDamageState();
        p.deadFrames = -1;
        std::copy(t.target, t.target + 3, p.body.pos);
        p.body.placeOnGround(&g.collision);
    }
    if (p.body.dead) {
        p.body.stepOneShot(&g.pedSprites);
        p.movementPrepared = true;
        return;
    }
    if (p.body.reacting()) p.body.resetReaction();
    // walk towards where it is: a little ahead along its velocity, snapping when it got too far away
    const int64_t dx = (int64_t)t.target[0] + t.velocity[0] / 10 - p.body.pos[0];
    const int64_t dy = (int64_t)t.target[1] + t.velocity[1] / 10 - p.body.pos[1];
    const int64_t dz = (int64_t)t.target[2] - p.body.pos[2];
    const int64_t d2 = dx * dx + dy * dy;
    if (d2 > (int64_t)0x6000 * 0x6000 || dz > 0x4000 || dz < -0x4000) {   // 6 units across or 4 up: it jumps there
        std::copy(t.target, t.target + 3, p.body.pos);
        std::fill(p.body.vel, p.body.vel + 3, 0);
    } else if (d2 > (int64_t)0x1000 * 0x1000) {   // over a unit off: pulled a fifth of the way back each frame
        p.body.pos[0] += (int32_t)(dx / 5);
        p.body.pos[1] += (int32_t)(dy / 5);
    }
    Player::Input in;
    const bool far = d2 > (int64_t)0x400 * 0x400;   // a quarter of a unit
    in.moving = (t.move > 0 && far) || d2 > (int64_t)0x1000 * 0x1000;
    in.maxLevel = (uint8_t)std::clamp(t.move, 1, 3);
    in.sprint = t.move >= 3;
    in.heading = in.moving ? padAngle((float)dx, (float)dy) : t.heading;
    if (!in.moving) p.body.setHeading(t.heading);
    // the weapon it holds, and its gun shooting along its facing as its own game says (harmlessly here), at the
    // weapon's rate (cWeapon::SetState's timer counts down by two a frame)
    const bool gun = t.weapon >= 5 && Weapons_Ok();
    p.body.weaponType = t.weapon;
    p.body.upperAim = t.firing && gun;
    for (int k = 0; k < 3; ++k) p.body.fireDir[k] = p.body.fwd[k];
    if (t.firing && gun) {
        if (t.cooldown > 0) --t.cooldown;
        else {
            Weapons_CosmeticShot(g, p.body, t.weapon, p.uid);
            t.cooldown = std::max(Weapons_Info(t.weapon).fireDelay / 2, 2);
        }
    } else {
        t.cooldown = 0;
    }
    p.body.act(in, &g.pedSprites);
    p.movementPrepared = true;
}

// cPed::Daze: a cDazed(0x41B, ped, damage, source) ordered through cSimpleMover::AddOrder(thread 2, replace)
// (cAITaskHub::Add, cAITaskThread::AddPending: with an order already pending the new one replaces it, or is refused).
// cDazed::cDazed: +0x1C the ped's heading (-ATan2(-x, y) of its facing), +0x1E the damage (a halfword), +0x18 1 (its entity
// is the ped, ClassId 0x35, so cDazed::Process never calls ChooseVehicleDriverReaction), +0x21 cPed::IsOnFire (vtable
// +0x1E0). Its source (+0x28) is read by nothing. A mission ped takes it as an ambient one does: thread 2 is above its
// orders' threads 0 and 1 (scriptSleep).
// Not ported: cPed::Daze for a puppet (moved by its mod) and for a mission ped rolling out of its vehicle (thread 1's
// cRollOutOfVehicle: its sleep deletes the roll's cAnimation, which the port's roll is not, and JumpLikeWoo then ends
// the task). For a dead ped (a lethal fire point), cPed::Daze's order replaces the death's cAnimation
// and the cDazed it begins ends at once: the original then draws the body by cPed::RenderDead, which the port does not
// have, so the port keeps the fall.
bool Pedestrians::daze(Game& g, Ped& p, uint32_t damage, bool replace) {
    if (p.puppet.on || p.vehicle || p.body.dead || p.script.dive.state != Ped::Script::Dive::None) return false;
    auto& d = p.dazed;
    if (d.pending && !replace) return false;
    d.next = {};
    d.next.heading = p.body.heading();
    d.next.timer = (uint16_t)damage;
    d.next.burning = Fires_PedOnFire(g, p.uid);
    d.overReaction = d.pending ? d.overReaction : p.body.reacting() && !(d.on && d.cur.sub == Ped::Dazed::Animation);
    d.pending = true;
    return true;
}

// cAITaskHub::Process for a ped with a cDazed on thread 2. A pending cDazed: the running task has this frame, the
// stopped one with the stop request (sTaskIn +0x20: a cDazed it replaces, or a cAnimation of thread 2) and then deleted,
// the sleeping one (thread 0: the wander, the police) as it is, a mission ped's order by scriptSleep; the new cDazed is processed from the next frame
// (BeginPending). Then cDazed::Process each frame until it is done; thread 0's task comes back the frame after.
// A damage response (cPed::ApplyDamageResponse orders its cAnimation on thread 2, replacing) ends the cDazed, unless
// iAITask::FindTask finds the cDazed's own cAnimation, which refuses it (Player::applyDamageResponse sees it
// reacting).
// Not ported: the frame the original gives the replaced cDazed (its last process with the stop request) and the one
// before the response's cAnimation begins (the port's responses start at once); a response in the frame between
// cDazed::ChoosePedReaction and its cAnimation's first process (FindTask finds that cAnimation, the port's body is not
// reacting yet); cAITaskThread::OnSleep's hook of the sleeping task (vtable +0x20) and the sleep request (sTaskIn +0x22)
// the wander gets on its last frame.
bool Pedestrians::dazedThread(Game& g, Ped& p, bool& begin) {
    auto& d = p.dazed;
    begin = false;
    const bool own = d.on && d.cur.sub == Ped::Dazed::Animation && d.cur.subBegun;
    if (p.body.reacting() && !own && !(d.pending && !d.on && d.overReaction)) {
        if (d.on) d.on = false;
        else d.pending = false;
        return false;
    }
    if (d.pending) {
        if (d.on) dazedStep(g, p, true);
        else if (p.body.reacting()) {
            p.body.actReaction(&g.pedSprites, vehicleAbove(g, p.body), Fires_PedOnFire(g, p.uid), g.view.pos);
            p.body.resetReaction();
            p.movementPrepared = true;
            // (thread 0 slept when the cAnimation took the hub; the port's mission ped kept its orders through the
            // reaction, so they sleep here)
            getInSleep(g, p);
            if (underOrders(p)) scriptSleep(p);
        } else {
            begin = true;
            return false;
        }
        d.cur = d.next;
        d.on = true;
        d.pending = false;
        return true;
    }
    if (!dazedStep(g, p, false)) return true;
    // done: the hub deletes thread 2's tasks; a ped standing this frame
    d.on = false;
    // Not ported: cAITaskHub's deletion of the cDazed's cAnimation when the ped has died (cDazed::Process ends before
    // processing it) and cPed::RenderDead, which then draws the body: the port's cAnimation goes on to its fall (2).
    if (p.body.reacting()) p.body.actReaction(&g.pedSprites, vehicleAbove(g, p.body), Fires_PedOnFire(g, p.uid), g.view.pos);
    else p.body.act(Player::Input{}, &g.pedSprites);
    p.movementPrepared = true;
    return true;
}

// cDazed::Process (+0x18 1: the ped's reactions). Done when the ped is dead (+0x77 bit 2), when the timer (+0x1E, one a
// frame) is out with no sub-task, or, with no sub-task, when the ped was burning (+0x21, set once cPed::IsOnFire is) and
// no longer is. With no sub-task it makes one, processed from the next frame: first a cAnimation of eEffect 9 along
// -facing (strength 1, +0x20 set), then cDazed::ChoosePedReaction's each time the last has ended. With one, the sub-task
// runs (iAITask::ProcessSubTask), then sVirtYoke::ConstrainWalkSpeed(3, 3) for a burning ped, (1, 1) otherwise, which
// change none of the rates the sub-tasks leave (cAnimation's 0 and 0, the run's 2 and 2), and
// iAITask::HandleStdTaskRequests deletes it once it has ended, when the timer is out (sTaskIn +0x20) or on the hub's stop
// request.
bool Pedestrians::dazedStep(Game& g, Ped& p, bool stop) {
    Ped::Dazed::Task& t = p.dazed.cur;
    if (p.body.dead) return true;
    const bool onFire = Fires_PedOnFire(g, p.uid);   // cPed::IsOnFire (vtable +0x1E0)
    if (onFire) t.burning = true;
    const bool counting = t.timer != 0;
    if (counting) --t.timer;
    if (t.sub == Ped::Dazed::None) {
        if (!counting || t.timer == 0 || (t.burning && !onFire)) return true;
        if (!t.started) {   // cAnimation(ped, 9, -facing, 1)
            t.sub = Ped::Dazed::Animation;
            t.subBegun = false;
            t.effect = 9;
            for (int k = 0; k < 3; ++k) t.dir[k] = -p.body.fwd[k];
            t.flip = false;
            t.started = true;
        } else chooseDazedReaction(g, p);
        p.body.act(Player::Input{}, &g.pedSprites);   // (the sub-task's first process is the next frame's)
        p.movementPrepared = true;
        return false;
    }
    bool ended;
    if (t.sub == Ped::Dazed::Animation) {
        if (!t.subBegun) {
            t.subBegun = true;
            p.body.createAnimation(t.effect, t.dir, 1);
            if (t.flip) p.body.setAnimationFlipped();
        }
        p.body.actReaction(&g.pedSprites, vehicleAbove(g, p.body), onFire, g.view.pos);
        p.movementPrepared = true;
        ended = !p.body.reacting();
    } else ended = dazedRun(g, p);
    if (ended || stop || t.timer == 0) {
        if (!ended && t.sub == Ped::Dazed::Animation) p.body.resetReaction();
        t.sub = Ped::Dazed::None;
    }
    return false;
}

// cDazed::ChoosePedReaction: +0x1C turns by Rand16Critical(0x4000) - 0x2000; Rand16Critical(6) picks, rolled again as
// Rand16Critical(2) when it is 2 to 5 and the ped is not on fire (cPed::IsOnFire). 2 to 5: the run, a cTargetHarness over
// cGotoTargetOnFootStraightLine to six units along the facing turned by +0x1C (cTarget::Set(tv2d, 0x1000)); 0: a
// cAnimation of eEffect 10 along the facing (strength 1), flipped when Rand16Critical(2) is 1; 1: one of eEffect 11.
void Pedestrians::chooseDazedReaction(Game& g, Ped& p) {
    Ped::Dazed::Task& t = p.dazed.cur;
    t.heading = (int16_t)((uint32_t)(uint16_t)t.heading + Rand16Critical(0x4000) - 0x2000);
    uint32_t pick = Rand16Critical(6);
    if (!Fires_PedOnFire(g, p.uid) && (uint16_t)(pick - 6) >= 0xFFFC) pick = Rand16Critical(2);
    pick &= 0xFFFF;
    const int16_t* f = p.body.fwd;
    t.subBegun = false;
    if (pick - 2 < 4) {
        const int32_t c = fastsinq(t.heading + 0x4000), s = fastsinq(t.heading);
        const int32_t x = (int32_t)(((int64_t)f[0] * c + (int64_t)f[1] * s) >> 12);
        const int32_t y = (int32_t)(((int64_t)f[1] * c - (int64_t)f[0] * s) >> 12);
        t.target[0] = (int32_t)((uint32_t)p.body.pos[0] + (uint32_t)(x * 6));
        t.target[1] = (int32_t)((uint32_t)p.body.pos[1] + (uint32_t)(y * 6));
        t.sub = Ped::Dazed::Run;
        return;
    }
    if (pick > 1) return;   // (Rand16Critical(6) gives 0 to 5)
    t.sub = Ped::Dazed::Animation;
    t.effect = pick == 0 ? 10 : 11;
    for (int k = 0; k < 3; ++k) t.dir[k] = f[k];
    t.flip = pick == 0 && (Rand16Critical(2) & 0xFFFF) == 1;
}

// cDazed's run: cTargetHarness::Process over cGotoTargetOnFootStraightLine(target, 0x20800000, true, false), done (both) when
// the target is reached (cTarget::WillComplete: within a unit; its z is 0, a tv2d). Its first process (+0x44) heads for
// a point 10 units off in a direction (int16)(Rand32Critical(0xFFFF) - 0x7FFF) picks (the avoidance target, +0x42 0x3C
// frames, which the next process clears: flag 0x800000 with +0x44 clear), and from then on it makes no detour. The
// rates: ProcessSubTask's ConstrainWalkSpeed(2, 3) (flag 0x20000000) on the hub's maximum of 2, which cDazed's (3, 3) or
// (1, 1) cannot move: the ped runs. On its way, the goto's pedAvoidance, as a mission ped's goto has it. At the target,
// cGotoTargetOnFootStraightLine::Complete's SetFacing leaves the facing (+0x43 0) and the ped stands.
bool Pedestrians::dazedRun(Game& g, Ped& p) {
    Ped::Dazed::Task& t = p.dazed.cur;
    int32_t aim[3] = {t.target[0], t.target[1], 0};
    if (!t.subBegun) {
        t.subBegun = true;
        const int16_t angle = (int16_t)(Rand32Critical(0xFFFF) - 0x7FFF);
        aim[0] = (int32_t)((uint32_t)p.body.pos[0] + (uint32_t)(((int64_t)fastsinq(angle) * 0xA000) >> 12));
        aim[1] = (int32_t)((uint32_t)p.body.pos[1] + (uint32_t)(((int64_t)fastsinq(angle + 0x4000) * 0xA000) >> 12));
    } else if (dist2(p.body.pos, t.target) <= (int64_t)kArrive * kArrive) {
        p.body.act(Player::Input{}, &g.pedSprites);
        p.movementPrepared = true;
        return true;
    }
    pedAvoidance(g, p, aim, {});
    Player::Input in;
    in.moving = true;
    in.heading = padAngle(aim[0] - p.body.pos[0], aim[1] - p.body.pos[1]);
    in.maxLevel = 2;
    p.body.act(in, &g.pedSprites);
    p.wantsMovement = p.movementPrepared = true;
    return false;
}
