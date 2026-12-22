// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "gpsroute.h"
#include "game.h"
#include "os/datafile.h"
#include "radar.h"
#include "weaponhud.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Gps {

// cNodeId::operator==: the same type and index; sector nodes (type 1) also the same sector
bool same(uint32_t a, uint32_t b) {
    const uint32_t ta = a >> 16 & 3;
    if (ta != (b >> 16 & 3) || (uint16_t)a != (uint16_t)b) return false;
    return ta != 1 || ((a ^ b) >> 16) < 4;
}

namespace {

struct ResolveEntry { int32_t x, y, x0, x1, y0, y1; };
std::vector<ResolveEntry> gResolve;
uint8_t gPaletteMap[13];                                     // SetupSpritePalettes (qword_483518)
float gRed[12] = {}, gGreen[12] = {}, gBlue[12] = {};        // Render (qword_483528, 483558, 483588)
constexpr size_t kTablesHeader = 8 + 13 + 3 * 48;

int64_t sdiv(int64_t a, int64_t b) { return b ? a / b : 0; }   // (SDIV by 0 gives 0)
uint32_t lengthOf(int64_t square) { return (uint32_t)std::sqrt((double)(uint64_t)square); }

bool valid(uint32_t id) { return (id >> 16 & 3) != 3; }   // cNodeId::IsValid

void pos(const RoadNetwork& rn, uint32_t id, int32_t out[3]) { rn.pos((int)(uint16_t)id, out); }
void pos2d(const RoadNetwork& rn, uint32_t id, int32_t out[2]) { rn.pos2d((int)(uint16_t)id, out); }

// cTarget::SetLink: the link's metadata comes from b when only a is flagged (sNodeMetaData +0x10), a when only b
// is, else from b when it is the narrower
int linkMetaNode(const RoadNetwork& rn, int a, int b) {
    const RoadMeta ma = rn.meta(a), mb = rn.meta(b);
    bool second;
    if (ma.flag5 && !mb.flag5) second = true;
    else if (!ma.flag5 && mb.flag5) second = false;
    else second = mb.width < ma.width;
    return second ? b : a;
}

// ---- iAStarPathControl ------------------------------------------------------------------------------------------
struct ChildInfo { uint32_t id; uint16_t cost; };

enum class Control { Gps, Manhattan, World };   // cGPSNodePathControl, cGPSNodeManhattenPathControl, cWorldNodePathControl

class PathControl {
public:
    PathControl(const RoadNetwork& rn, Control control) : rn_(rn), control_(control) {}
    // GetCost: the 2D length in whole units (cGPSNodePathControl, cWorldNodePathControl)
    uint16_t cost(uint32_t a, uint32_t b) const {
        int32_t p[2], q[2];
        pos2d(rn_, a, p);
        pos2d(rn_, b, q);
        const int32_t dx = p[0] - q[0], dy = p[1] - q[1];
        return (uint16_t)(lengthOf((int64_t)dy * dy + (int64_t)dx * dx) >> 12);
    }
    uint16_t estimate(uint32_t from, uint32_t cur, uint32_t goal) const {
        int32_t c[2], g[2];
        pos2d(rn_, cur, c);
        pos2d(rn_, goal, g);
        if (control_ != Control::Gps) {   // cWorldNodePathControl::GetEstimatedCost
            const int32_t dx = std::abs((c[0] - g[0]) >> 12), dy = std::abs((c[1] - g[1]) >> 12);
            return (uint16_t)(dx + dy);
        }
        // cGPSNodePathControl::GetEstimatedCost
        const int32_t ddx = c[0] - g[0], ddy = c[1] - g[1];
        uint32_t d = lengthOf((int64_t)ddy * ddy + (int64_t)ddx * ddx);
        if (!same(from, cur) && !same(cur, goal)) {
            int32_t f[2];
            pos2d(rn_, from, f);
            int32_t in[2] = {c[0] - f[0], c[1] - f[1]}, out[2] = {g[0] - c[0], g[1] - c[1]};
            Normalise2(in);
            Normalise2(out);
            int32_t dot = (int32_t)(((int64_t)out[0] * in[0] + (int64_t)out[1] * in[1]) >> 12);
            dot = std::max(std::min(dot, 0x1000), 0);
            const int32_t factor = (int32_t)((((int64_t)0x800 << 32) + ((int64_t)(0x1000 - dot) << 31)) >> 32);
            d = (uint32_t)(((int64_t)factor * (int32_t)d) >> 12);
        }
        return (uint16_t)(d >> 12);
    }
    void children(uint32_t id, std::vector<ChildInfo>& out, bool all) const {   // GetChildInfo
        out.clear();
        const int n = (int)(uint16_t)id;
        for (int k = 0; k < rn_.linkCount(n); ++k) {
            const uint32_t child = (uint32_t)rn_.link(n, k);   // cNodeId::NeighbourIndex
            if (control_ != Control::Gps && !all && (rn_.node((int)child).flags & 3)) continue;
            if (control_ == Control::World && (rn_.node((int)child).flags >> 11 & 1)) continue;
            out.push_back({child, cost(id, child)});
        }
    }
private:
    const RoadNetwork& rn_;
    Control control_;
};

// ---- cAStarEngine -------------------------------------------------------------------------------------------------
struct Node { uint32_t id = 0; uint16_t parent = 0, next = 0, g = 0, h = 0; };   // cAStarNode
constexpr int kRepository = 0x352;

struct Request {   // cAStarRequest
    uint32_t start, goal;
    int status = 0;          // +8: 1 found, 2 no way, 3 out of nodes
    uint16_t goalCost = 0;   // +0x20
    bool b22 = true, b23 = false;
};

class Engine {
public:
    Engine(std::vector<Node>& repo, const PathControl* control) : r_(repo), control_(control) {}

    void end() {   // End: both lists back on the free list
        for (uint16_t* list : {open_, closed_})
            for (int b = 0; b < 10; ++b) {
                if (!list[b]) continue;
                uint16_t last = list[b];
                while (r_[last].next) last = r_[last].next;   // cAStarNode::FindLast
                r_[last].next = r_[0].next;
                r_[0].next = list[b];
                list[b] = 0;
            }
    }
    void begin(Request& q) {
        end();
        q.status = 0;
        const uint16_t n = allocate();
        if (!n) { q.status = 3; return; }
        r_[n].g = 0;
        r_[n].id = q.start;
        r_[n].h = control_->estimate(q.start, q.start, q.goal);
        r_[n].parent = 0;
        insert(open_, n);
    }
    bool update(Request& q) {   // true when done
        const uint16_t best = removeFittest();
        if (!best) { q.status = 2; return true; }
        q.goalCost = r_[best].g;
        if (same(r_[best].id, q.goal)) { q.status = 1; insert(open_, best); return true; }
        control_->children(r_[best].id, kids_, q.b22 || !q.b23);
        for (const ChildInfo& c : kids_) {
            const uint16_t n = allocate();
            if (!n) { q.status = 3; insert(open_, best); return true; }
            r_[n].id = c.id;
            r_[n].g = (uint16_t)(c.cost + r_[best].g);
            const int b = (int)((uint16_t)c.id % 10);
            if (replace(open_, b, n, best, false) || replace(closed_, b, n, best, true)) continue;
            r_[n].parent = best;
            r_[n].h = control_->estimate(r_[best].id, r_[n].id, q.goal);
            insert(open_, n);
        }
        insert(closed_, best);
        return false;
    }
    void beginRecordPath() {   // BeginRecordPath: the fittest open node (the goal), put back
        cursor_ = removeFittest();
        insert(open_, cursor_);
    }
    uint32_t pathCurrent() const { return cursor_ ? r_[cursor_].id : kInvalid; }   // GetPathCurrent
    void moveToNextInPath() { cursor_ = r_[cursor_].parent; }

private:
    uint16_t allocate() {
        const uint16_t w = r_[0].next;
        if (!w) return 0;
        r_[0].next = r_[w].next;
        r_[w].next = 0;
        r_[w].id = (r_[w].id & 0xFFFF0000u) | 0x30000u;   // (the low half cleared, the type made 3)
        return w;
    }
    void release(uint16_t n) { r_[n].next = r_[0].next; r_[0].next = n; }   // Free
    void insert(uint16_t* list, uint16_t n) {
        const int b = (int)((uint16_t)r_[n].id % 10);
        if (list[b]) r_[n].next = list[b];
        list[b] = n;
    }
    uint16_t removeFittest() {   // cAStarHashList<10>::RemoveFittestNode
        uint16_t best = 0, bestPrev = 0;
        int bestBucket = 0;
        uint16_t fit = 0x7FFF;
        for (int b = 0; b < 10; ++b) {
            uint16_t prev = 0;
            for (uint16_t n = open_[b]; n; prev = n, n = r_[n].next) {
                const uint16_t f = (uint16_t)(r_[n].g + r_[n].h);
                if (f < fit) { fit = f; best = n; bestPrev = prev; bestBucket = b; }
            }
        }
        if (!best) return 0;
        if (bestPrev) r_[bestPrev].next = r_[best].next;
        else open_[bestBucket] = r_[best].next;
        r_[best].next = 0;
        return best;
    }
    // a child already on a list: kept when no dearer than the new way (the new node freed); else the new way wins,
    // the open one replaced by it, the closed one reopened with the new cost
    bool replace(uint16_t* list, int b, uint16_t n, uint16_t best, bool closed) {
        uint16_t prev = 0;
        for (uint16_t m = list[b]; m; prev = m, m = r_[m].next) {
            if (!same(r_[m].id, r_[n].id)) continue;
            if (r_[m].g <= r_[n].g) { release(n); return true; }
            if (prev) r_[prev].next = r_[m].next;
            else list[b] = r_[m].next;
            r_[m].next = 0;
            if (!closed) {
                r_[n].parent = best;
                r_[n].h = r_[m].h;
                release(m);
                insert(open_, n);
            } else {
                r_[m].parent = best;
                r_[m].g = r_[n].g;
                release(n);
                insert(open_, m);
            }
            return true;
        }
        return false;
    }

    std::vector<Node>& r_;
    const PathControl* control_;
    uint16_t open_[10] = {}, closed_[10] = {};
    uint16_t cursor_ = 0;
    std::vector<ChildInfo> kids_;
};

std::vector<Node> gRepository;

void resetRepository() {   // cAStarNodeRepository::SetRepository
    gRepository.assign(kRepository, Node{});
    for (int i = 0; i < kRepository; ++i) gRepository[(size_t)i].next = (uint16_t)((i + 1) % kRepository);
}

}   // namespace

// Normalise(tv2d &, tv2d const &)
void Normalise2(int32_t v[2]) {
    const int64_t sq = (int64_t)v[0] * v[0] + (int64_t)v[1] * v[1];
    const int64_t q = sdiv((int64_t)1 << 56, sq);
    const int64_t s = (int64_t)(uint32_t)std::sqrt((double)(uint64_t)(sq << 2));
    const int64_t f = q * s;
    v[0] = (int32_t)((f * v[0] + ((int64_t)1 << 44)) >> 45);
    v[1] = (int32_t)((f * v[1] + ((int64_t)1 << 44)) >> 45);
}

// Normalise(tv3d &, tv3d const &): in floats, rounded half away from zero
void Normalise3(int32_t v[3]) {
    const int64_t sq = (int64_t)v[0] * v[0] + (int64_t)v[1] * v[1] + (int64_t)v[2] * v[2];
    const float inv = 1.f / std::sqrt((float)sq);
    for (int k = 0; k < 3; ++k) {
        const float f = inv * (float)v[k];
        v[k] = (int32_t)(f * 4096.f + (f < 0.f ? -0.5f : 0.5f));
    }
}

void Target::setLink(const RoadNetwork& rn, int na, int nb, int32_t t) {
    linked = true;
    a = na;
    b = nb;
    ratio = (int16_t)(uint16_t)((uint32_t)(t * 10000) >> 12);
    second = linkMetaNode(rn, na, nb) == nb;
}

void Target::worldPos(const RoadNetwork& rn, int32_t out[3]) const {
    if (!linked) { out[0] = out[1] = out[2] = 0; return; }
    if (a == b) { rn.pos(a, out); return; }
    int32_t pa[3], pb[3];
    rn.pos(a, pa);
    rn.pos(b, pb);
    const int64_t m = (int64_t)((int32_t)ratio << 12) * 0x68DB8BAD;   // / 10000, towards zero
    const int32_t r = (int32_t)(m >> 44) + (int32_t)((uint64_t)m >> 63);
    for (int k = 0; k < 3; ++k)
        out[k] = (int32_t)((uint64_t)((int64_t)pa[k] * (0x1000 - r)) >> 12) + (int32_t)((uint64_t)((int64_t)pb[k] * r) >> 12);
}

bool LoadTables(const std::string& dataDir) {
    gResolve.clear();
    std::vector<uint8_t> t;
    if (!Data_ReadAll(dataDir + "/gps_tables.bin", t) || t.size() < kTablesHeader ||
        std::memcmp(t.data(), "CTWGPS01", 8) || (t.size() - kTablesHeader) % sizeof(ResolveEntry))
        return false;
    std::memcpy(gPaletteMap, t.data() + 8, 13);
    std::memcpy(gRed, t.data() + 21, 48);
    std::memcpy(gGreen, t.data() + 69, 48);
    std::memcpy(gBlue, t.data() + 117, 48);
    gResolve.resize((t.size() - kTablesHeader) / sizeof(ResolveEntry));
    std::memcpy(gResolve.data(), t.data() + kTablesHeader, gResolve.size() * sizeof(ResolveEntry));
    return true;
}

uint8_t PaletteMap(int i) { return i >= 0 && i < 13 ? gPaletteMap[i] : 0; }
void RouteColour(int i, float rgb[3]) { rgb[0] = gRed[i]; rgb[1] = gGreen[i]; rgb[2] = gBlue[i]; }

namespace {
PolyVert gWorldPoly[5][4] = {};   // dword_105BE68: five strips of four cGlVtx2dPC
}

const PolyVert (&WorldPolyVerts())[5][4] { return gWorldPoly; }

void GenerateWorldPolyVerts() {
    // the two outer edges' directions (qword_47F7B8 and qword_47AB38), normalised
    int32_t left[2] = {-39312, -57344}, right[2] = {39312, -57344};
    Normalise2(left);
    Normalise2(right);
    // their outer corners, 0.7 (0xB33) out from the arrow's two back corners, in whole units
    const int16_t lx = (int16_t)(uint16_t)((uint64_t)((int64_t)left[0] * 0xB33 + 0xFFFB338000) >> 24);
    const int16_t ly = (int16_t)(uint16_t)((uint64_t)((int64_t)left[1] * 0xB33) >> 24);
    const int16_t rx = (int16_t)(uint16_t)((uint64_t)((int64_t)right[0] * 0xB33 + 0x4CC8000) >> 24);
    const int16_t ry = (int16_t)(uint16_t)((uint64_t)((int64_t)right[1] * 0xB33) >> 24);
    auto set = [](PolyVert& v, int16_t x, int16_t y, int alpha) {
        v.x = x;
        v.y = y;
        if (alpha >= 0) v.rgba[3] = (uint8_t)alpha;
    };
    PolyVert (&s)[5][4] = gWorldPoly;
    // the arrowhead (its alpha is DrawWorldMarkersBetweenPoints')
    set(s[0][0], 4, 0, -1); set(s[0][1], 0, 12, -1); set(s[0][2], 0, 2, -1); set(s[0][3], -5, 0, -1);
    // its four edges, opaque on the arrow and clear outside it
    set(s[1][0], -5, 0, 0xFF); set(s[1][1], lx, ly, 0); set(s[1][2], 0, 12, 0xFF); set(s[1][3], 0, 14, 0);
    set(s[2][0], 4, 0, 0xFF); set(s[2][1], rx, ry, 0); set(s[2][2], 0, 12, 0xFF); set(s[2][3], 0, 14, 0);
    set(s[3][0], 0, 2, 0xFF); set(s[3][1], 0, 0, 0); set(s[3][2], -5, 0, 0xFF); set(s[3][3], lx, ly, 0);
    set(s[4][0], 0, 2, 0xFF); set(s[4][1], 0, 0, 0); set(s[4][2], 4, 0, 0xFF); set(s[4][3], rx, ry, 0);
}

void ResolvePos(int32_t p[3]) {
    for (const ResolveEntry& e : gResolve)
        if (p[0] >= e.x0 && p[0] < e.x1 && p[1] >= e.y0 && p[1] < e.y1) { p[0] = e.x; p[1] = e.y; return; }
}

bool GetClosestNode(Game& g, const int32_t p[3], ClosestNode& out, const int32_t* dir, const int32_t* minDist,
                    bool far) {
    return GetClosestNode(g, p, out, dir, minDist, far, Constraints{});
}

bool GetClosestNode(Game& g, const int32_t p[3], ClosestNode& out, const int32_t* dir, const int32_t* minDist,
                    bool far, const Constraints& c) {
    const RoadNetwork& rn = g.roads;
    out.point[0] = out.point[1] = out.point[2] = 0;
    // cPositionConstraints::IsNodesValid: not restricted roads unless allowed, and the network from the first node
    const auto nodesValid = [&](int a, int b) {
        if (!c.restricted && ((rn.node(a).flags | rn.node(b).flags) >> 11 & 1)) return false;
        if (c.network == 0) return true;
        return c.network == 1 ? rn.node(a).z < -4 : rn.node(a).z >= -4;
    };
    if (!dir && !far) {   // cLocalAreaKnowledge::GetNearestNodePosition within 25 units
        LocalArea::NodeRef a, b;
        if (g.localArea.nearestNodePosition(g, p, 25 << 12, a, b, out.point, out.t, 0, c.restricted, c.network == 2)) {
            out.a = a.index;
            out.b = b.index;
            return true;
        }
    }
    const std::vector<uint16_t>* list = nullptr;
    if (!far) {
        int sx, sy;
        WorldSectors::sectorOf(p[0], p[1], sx, sy);
        if (g.sectors.loaded(sx, sy)) list = g.collision.roadNodes(sx, sy);
        if (list && list->empty()) list = nullptr;
    }
    const int32_t extent = far ? 0xFA0000 : 0x12C000;
    out.dist = 0xFA0000;
    bool found = false;
    const int count = list ? (int)list->size() : rn.count();
    for (int idx = 0; idx < count; ++idx) {
        const int n = list ? (int)(*list)[(size_t)idx] : idx;
        if (n >= rn.count()) continue;
        if (!nodesValid(n, n)) continue;
        int32_t A[3];
        rn.pos(n, A);
        if (std::abs(A[0] - p[0]) >= extent || std::abs(A[1] - p[1]) >= extent) continue;
        for (int k = 0; k < rn.linkCount(n); ++k) {
            const int m = rn.link(n, k);
            if (m >= rn.count() || !nodesValid(n, m)) continue;
            int32_t B[3];
            rn.pos(m, B);
            if (dir && (int64_t)dir[0] * (B[0] - p[0]) + (int64_t)dir[1] * (B[1] - p[1]) +
                       (int64_t)dir[2] * (B[2] - p[2]) < 1) continue;
            const int32_t d[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]};
            const int64_t len = (int32_t)lengthOf((int64_t)d[1] * d[1] + (int64_t)d[0] * d[0] + (int64_t)d[2] * d[2]);
            int32_t u[3];
            for (int c = 0; c < 3; ++c) u[c] = (int32_t)(sdiv((int64_t)d[c] << 32, len) >> 20);
            const int32_t proj = (int32_t)(((int64_t)u[0] * (p[0] - A[0]) + (int64_t)u[1] * (p[1] - A[1]) +
                                            (int64_t)u[2] * (p[2] - A[2])) >> 12);
            const int32_t along = proj < 0 ? 0 : ((int32_t)len < proj ? (int32_t)len : proj);
            int32_t at[3];
            for (int c = 0; c < 3; ++c) at[c] = A[c] + (int32_t)(((int64_t)u[c] * along) >> 12);
            const int32_t metric = std::max(std::abs(at[0] - p[0]), std::abs(at[1] - p[1]));
            if (metric >= out.dist) continue;
            if (minDist && *minDist >= metric) continue;
            out.dist = metric;
            std::copy(at, at + 3, out.point);
            out.a = n;
            out.b = m;
            out.t = (int32_t)(sdiv((int64_t)along << 32, len) >> 20);
            found = true;
        }
    }
    return found;
}

bool CalculateRoute(Game& g, const int32_t startIn[3], const int32_t destIn[3], RouteResult& r) {
    const RoadNetwork& rn = g.roads;
    int32_t start[3] = {startIn[0], startIn[1], startIn[2]}, dest[3] = {destIn[0], destIn[1], destIn[2]};
    ResolvePos(start);
    ResolvePos(dest);
    r = RouteResult{};
    ClosestNode s;
    bool found = false;
    if (g.playerCar >= 0) {   // in a vehicle (cPed::Vehicle): a link ahead of it
        const Vehicle& v = g.cars[(size_t)g.playerCar];
        const int32_t dir[3] = {v.fwd[0], v.fwd[1], v.fwd[2]};
        found = GetClosestNode(g, start, s, dir, nullptr, false);
    }
    if (!found) found = GetClosestNode(g, start, s, nullptr, nullptr, false) ||
                        GetClosestNode(g, start, s, nullptr, nullptr, true);
    if (!found) return false;
    resetRepository();
    const PathControl gps(rn, Control::Gps), manhattan(rn, Control::Manhattan);
    std::vector<uint32_t>& out = r.nodes;
    bool retried = false, firstPass = true;
    int32_t minDist = 0;
    const int32_t* minPtr = nullptr;
    int status = 0;
    int count = 0;
    const uint32_t sa = (uint32_t)s.a, sb = (uint32_t)s.b;
    while (true) {
        Engine engine(gRepository, firstPass ? &gps : &manhattan);
        if (!firstPass) minPtr = nullptr;
        for (int attempt = 0;; ++attempt) {
            ClosestNode d;
            if (!GetClosestNode(g, dest, d, nullptr, minPtr, false) && !GetClosestNode(g, dest, d, nullptr, minPtr, true))
                return false;
            r.start.setLink(rn, s.a, s.b, s.t);
            r.dest.setLink(rn, d.a, d.b, d.t);
            r.linked = true;
            r.direct = false;
            if ((s.a == d.a && s.b == d.b) || (s.a == d.b && s.b == d.a)) {   // "DRAWING DIRECTLY BETWEEN POINTS"
                r.direct = true;
                r.dest.worldPos(rn, r.destPoint);
                r.destPointSet = true;
                out.resize((size_t)count);
                return true;
            }
            // the goal: the end the destination is beside when its link is one-way (the metadata's flag)
            uint32_t goal = (uint32_t)d.a;
            if (rn.meta(r.dest.second ? d.b : d.a).flag5) {
                int32_t pa[3], pb[3];
                rn.pos(d.a, pa);
                rn.pos(d.b, pb);
                int32_t u[3] = {pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]};
                Normalise3(u);
                const int32_t side =
                    (int32_t)(((int64_t)u[1] * (dest[0] - pa[0]) + (int64_t)(dest[1] - pa[1]) * -u[0]) >> 12);
                goal = (uint32_t)(side > 0 ? d.a : d.b);
            }
            Request q{sb, goal};
            engine.begin(q);
            while (!engine.update(q)) {}
            status = q.status;
            if (status == 2) { engine.end(); return false; }
            if (status == 3) {   // out of nodes: again, past the point found
                engine.end();
                if (attempt == 3 && retried) return false;
                minDist = d.dist;
                minPtr = &minDist;
                if (attempt <= 2) continue;
                break;
            }
            // found: the path from the goal back to the start's link (at most 100 nodes), then turned round
            engine.beginRecordPath();
            out.assign(102, 0);
            if (!same(engine.pathCurrent(), goal)) { out[0] = goal; count = 1; }
            const int cap = std::max(count, 100);
            for (uint32_t cur = engine.pathCurrent(); valid(cur); cur = engine.pathCurrent()) {
                if (same(cur, sa)) break;
                if (count == cap) break;
                out[(size_t)count++] = cur;
                engine.moveToNextInPath();
            }
            if (count) {
                const auto atStart = [&](uint32_t id) { return same(id, sa) || same(id, sb); };
                int last = count - 1;
                bool fix = true;
                if (!same(out[(size_t)last], sa) && count <= 99) {   // the start's first node closes it
                    out[(size_t)count] = sa;
                    last = count++;
                } else if (count < 2) {
                    count = 1;
                    fix = false;
                }
                if (fix) {
                    if (atStart(out[(size_t)last]) && atStart(out[(size_t)count - 2])) count = last;
                    if (count >= 2) {
                        std::reverse(out.begin(), out.begin() + count);
                        const auto atDest = [&](uint32_t id) { return same(id, (uint32_t)d.a) || same(id, (uint32_t)d.b); };
                        if (atDest(out[(size_t)count - 1]) && atDest(out[(size_t)count - 2])) --count;
                    }
                }
            }
            engine.end();
            std::copy(d.point, d.point + 3, r.destPoint);
            r.destPointSet = true;
            break;
        }
        // a second try with the Manhattan control when the first ran out of nodes
        if (status != 3 || retried) break;
        retried = true;
        firstPass = false;
    }
    out.resize((size_t)count);
    return true;
}

bool NetworkAStarHelper(const RoadNetwork& rn, int from, int goal, bool cop, int& attempts, uint32_t flags, int& next) {
    attempts = -1;
    next = -1;
    std::vector<Node> stack(0xFF);   // cAStarNodeRepository over its stack
    for (int i = 0; i < 0xFF; ++i) stack[(size_t)i].next = (uint16_t)((i + 1) % 0xFF);
    const PathControl gps(rn, Control::Gps), world(rn, Control::World);
    Engine engine(stack, (flags & 0x20000) ? &gps : &world);
    Request q{(uint32_t)from, (uint32_t)goal};
    q.b22 = cop;
    q.b23 = true;
    while (true) {
        ++attempts;
        engine.begin(q);
        while (!engine.update(q)) {}
        if (q.status == 3) {   // out of nodes: again with the GPS's (cGPS::NodeStore, NodeCount)
            engine.end();
            stack.assign(kRepository, Node{});
            for (int i = 0; i < kRepository; ++i) stack[(size_t)i].next = (uint16_t)((i + 1) % kRepository);
            if (attempts >= 2) return false;
            continue;
        }
        if (q.status == 2) { engine.end(); return false; }
        break;
    }
    attempts = 3;
    engine.beginRecordPath();
    for (uint32_t cur = engine.pathCurrent(); valid(cur) && !same(cur, (uint32_t)from); cur = engine.pathCurrent()) {
        next = (int)(uint16_t)cur;
        engine.moveToNextInPath();
    }
    engine.end();
    return next >= 0;
}

}   // namespace Gps

// ---- cGPS ---------------------------------------------------------------------------------------------------------
namespace {

// the player (cPlayer +0x50): where his car is while he drives
void playerPos(const Game& g, int32_t out[3]) {
    const int32_t* p = g.playerCar >= 0 ? g.cars[(size_t)g.playerCar].pos : g.player.pos;
    out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
}

uint32_t distance(const int32_t a[3], const int32_t b[3]) {
    const int64_t dx = (int32_t)(a[0] - b[0]), dy = (int32_t)(a[1] - b[1]), dz = (int32_t)(a[2] - b[2]);
    return (uint32_t)std::sqrt((double)(uint64_t)(dy * dy + dx * dx + dz * dz));
}

bool samePos(const int32_t a[3], const int32_t b[3]) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; }

int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }   // fastsin

int ATan2(int32_t y, int32_t x) {   // ATan2(cFixed, cFixed): atan2f x 10430, clamped to a short
    const int v = (int)(atan2f((float)y, (float)x) * 10430.f);
    return std::max(std::min(v, 0x7FFF), -0x8000);
}

int32_t abs32(int32_t v) { return v < 0 ? (int32_t)(0u - (uint32_t)v) : v; }   // (ABS / CNEG: INT_MIN stays)

// a marker's model matrix: turned by (c, s) in Q12, a quarter the size, at (x, y, z) in floats
GpsRoute::WorldMarker markerAt(int c, int s, float x, float y, float z) {
    const float cf = (float)c * (1.f / 4096.f), sf = (float)s * (1.f / 4096.f);
    return {{cf * 0.25f, sf * -0.25f, 0.f, 0.f, sf * 0.25f, cf * 0.25f, 0.f, 0.f, 0.f, 0.f, 0.25f, 0.f, x, y,
             z + 0.3f, 1.f}};
}

}   // namespace

void GpsRoute::nodePos(const Game& g, int i, int32_t out[3]) const { g.roads.pos((int)(uint16_t)nodes_[i], out); }

void GpsRoute::addScriptedDestination(const int32_t pos[3], uint32_t text, uint32_t palette, const int32_t marker[3]) {
    if (scriptedCount_ >= 5) return;   // (the original has room for five and does not check)
    Destination& d = scripted_[scriptedCount_++];
    std::copy(pos, pos + 3, d.pos);
    std::copy(marker, marker + 3, d.marker);
    d.text = text;
    d.palette = (uint8_t)palette;
}

void GpsRoute::plot(Game& g, const int32_t dest[3], bool keepRoute, uint32_t text, uint32_t palette, const int32_t* markerPos) {
    // PlotGPSRoute -> PlotGPSRouteWithStart(the player, dest, keepRoute, text, palette 7, an empty Marker, whose
    // position is zero), unless the script gives them
    int32_t start[3];
    playerPos(g, start);
    const int32_t marker[3] = {0, 0, 0};
    addScriptedDestination(dest, text, palette, markerPos ? markerPos : marker);
    if (keepRoute) return;
    scriptedRoute_ = scriptedCount_ - 1;   // SetIsAScripteGPSRoute
    setupSpritePalettes();
    planRoute(g, start, dest, false);
    // (cRadar +0xA90 = dest and +0xAA0 = -1: the PDA map's target, not ported)
}

void GpsRoute::clearScripted(bool removeDestinations) {
    if (scriptedRoute_ != -1) clearRoute();
    if (removeDestinations) {   // RemoveAllScriptedGPSDestination
        scriptedCount_ = 0;
        scriptedRoute_ = -1;
    }
}

// The destination at the same x and y (the last of them) is taken out and those after it move up; the route goes with it
// when it is the one shown. With none left no scripted route is shown.
void GpsRoute::removeScripted(const int32_t pos[3]) {
    if (scriptedCount_) {
        int at = -1;
        for (int i = 0; i < (int)scriptedCount_; ++i)
            if (scripted_[i].pos[0] == pos[0] && scripted_[i].pos[1] == pos[1]) at = i;
        if (at < 0) return;
        if (scriptedRoute_ == at) clearRoute();
        for (int i = at; i + 1 < (int)scriptedCount_; ++i) scripted_[i] = scripted_[i + 1];
        if (--scriptedCount_) return;
    }
    scriptedRoute_ = -1;
}

void GpsRoute::showRoute(bool show) {
    shown_ = show;
    for (uint32_t i = 0; i < entryCount_; ++i) entries_[i].show = show;
}

void GpsRoute::clearRoute() {
    count_ = 0;
    showRoute(false);
    active_ = false;
    planned_ = 0;
    std::fill(destPoint_, destPoint_ + 3, 0);
    cleared_ = false;
    turn_ = 0;
}

bool GpsRoute::setPlayerDestination(Game& g, const int32_t dest[3]) {
    int32_t start[3];
    playerPos(g, start);
    scriptedRoute_ = -1;
    planned_ = 0;
    setupSpritePalettes();
    return planRoute(g, start, dest, false);
}

void GpsRoute::clearPlayerDestination() {
    if (scriptedRoute_ == -1) clearRoute();
}

void GpsRoute::routePoints(const Game& g, std::vector<std::array<int32_t, 3>>& out) const {
    out.clear();
    if (!active_) return;
    int32_t p[3];
    playerPos(g, p);
    out.push_back({p[0], p[1], p[2]});
    if (!direct_ && count_ > 0) {
        const int from = current_ > 0 ? current_ : 0;
        for (int i = from; i < count_; ++i) {
            int32_t n[3];
            nodePos(g, i, n);
            out.push_back({n[0], n[1], n[2]});
        }
    }
    out.push_back({finalDest_[0], finalDest_[1], finalDest_[2]});
}

void GpsRoute::setupSpritePalettes() {
    int pal;
    if (taxi_) pal = 7;
    else {
        const int s = scriptedRoute_;
        if (s != -1 && s < scriptedCount_) pal = scripted_[s].palette;
        else if (!direct_ && cleared_) pal = 0xB;
        else {
            pal = playerPalette_;
            if (pal > 0xF) pal = 0xB;
        }
        if (pal <= 0xC && (0x1FEF >> pal & 1)) pal = Gps::PaletteMap(pal);
    }
    palette_ = (uint8_t)pal;
}

bool GpsRoute::planRoute(Game& g, const int32_t start[3], const int32_t dest[3], bool append) {
    const RoadNetwork& rn = g.roads;
    Gps::RouteResult r;
    if (append) {   // from the player to a node of the route: its rest kept, and its destination
        const Gps::Target keptDest = dest_;
        int32_t keptPoint[3];
        std::copy(destPoint_, destPoint_ + 3, keptPoint);
        const bool ok = Gps::CalculateRoute(g, start, dest, r);
        if (r.linked) { start_ = r.start; dest_ = r.dest; direct_ = r.direct; }
        std::copy(keptPoint, keptPoint + 3, destPoint_);
        int added = ok ? (int)r.nodes.size() : 0;
        int kept = 0;
        if ((uint32_t)(int32_t)current_ < count_) {
            for (int i = 0; current_ + i < count_; ++i) { nodes_[i] = nodes_[current_ + i]; kept = i + 1; }
            count_ = (uint8_t)kept;
            if (added && kept && Gps::same(r.nodes[(size_t)added - 1], nodes_[0])) --added;
            if (added + kept >= 0x65) return false;
            for (int i = kept - 1; i >= 0; --i) nodes_[i + added] = nodes_[i];
        } else {
            count_ = 0;
            if (added >= 0x65) return false;
        }
        for (int i = 0; i < added; ++i) nodes_[i] = r.nodes[(size_t)i];
        direct_ = false;
        dest_ = keptDest;
        count_ = (uint8_t)(count_ + added);
        // a node that comes again: the loop between is cut out
        int n = count_;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                if (!Gps::same(nodes_[j], nodes_[i])) continue;
                for (int k = 0; j + k < count_; ++k) nodes_[i + k] = nodes_[j + k];
                n -= j - i;
                count_ = (uint8_t)n;
            }
        int32_t s[3], p[3];
        start_.worldPos(rn, s);
        playerPos(g, p);
        if ((int32_t)distance(s, p) > 0x14000) rerouteDelay_ = 0x96;
    } else {
        count_ = 0;
        std::fill(destPoint_, destPoint_ + 3, 0);
        std::copy(dest, dest + 3, finalDest_);
        const bool ok = Gps::CalculateRoute(g, start, dest, r);
        if (r.linked) { start_ = r.start; dest_ = r.dest; direct_ = r.direct; }
        if (r.destPointSet) std::copy(r.destPoint, r.destPoint + 3, destPoint_);
        const int n = ok ? (int)r.nodes.size() : 0;
        for (int i = 0; i < n; ++i) nodes_[i] = r.nodes[(size_t)i];
        count_ = (uint8_t)n;
    }
    if (planned_ == 0) {
        showRoute(true);
        active_ = true;
        planned_ = 1;
        std::fill(destPoint_, destPoint_ + 3, 0);   // (+0x9F0: the PDA map's destination, not ported)
    }
    setupSpritePalettes();
    spacing_[0] = 0;
    if (!direct_ && count_ >= 2) {   // the world markers' spacing along the route
        int32_t carry = 0;
        for (int i = 1; i < count_; ++i) {
            int32_t a[2], b[2];
            rn.pos2d((int)(uint16_t)nodes_[i - 1], a);
            rn.pos2d((int)(uint16_t)nodes_[i], b);
            const int32_t dx = b[0] - a[0], dy = b[1] - a[1];
            const int32_t s = (int32_t)Gps::lengthOf((int64_t)dy * dy + (int64_t)dx * dx) + carry;
            const uint32_t v = (uint32_t)s * 0x111u >> 12 & 0xFFF;
            const int32_t fifteen = (int32_t)(v * 15);
            spacing_[i] = v > 0x666 ? 0xF000 - fifteen : 0;
            carry = v > 0x666 ? s : s - fifteen;
        }
    }
    turn_ = 0;
    current_ = -1;
    if (count_) {
        int32_t first[3], s[3];
        nodePos(g, 0, first);
        start_.worldPos(rn, s);
        if (samePos(first, s)) current_ = 0;
    }
    start_.worldPos(rn, onRoute_);
    return true;
}

void GpsRoute::processRouteNodes(Game& g) {
    if (!active_) return;
    if (rerouteDelay_) { --rerouteDelay_; return; }
    const RoadNetwork& rn = g.roads;
    int32_t a[3], b[3];
    if (count_ == 0 && planned_ == 1) {   // no route: planned again every 10 frames
        int32_t p[3];
        playerPos(g, p);
        planRoute(g, p, finalDest_, false);
        rerouteDelay_ = 10;
        current_ = -1;
    }
    if (count_ == 0) {
        start_.worldPos(rn, a);
        dest_.worldPos(rn, b);
    } else if (current_ == -1) {
        start_.worldPos(rn, a);
        nodePos(g, 0, b);
    } else if (count_ - 1 > current_) {
        nodePos(g, current_, a);
        nodePos(g, current_ + 1, b);
    } else {
        nodePos(g, count_ - 1, a);
        dest_.worldPos(rn, b);
    }
    int32_t p[3];
    playerPos(g, p);
    if ((int32_t)distance(p, b) < 0x14000 && count_ - 1 > current_) {   // at the segment's end: the next one
        current_ = (int16_t)(current_ + 1);
        if (count_ - 1 > current_) {
            std::copy(b, b + 3, a);
            nodePos(g, current_ + 1, b);
        }
        turn_ = 0;
    }
    int32_t d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const uint32_t len = (uint32_t)std::sqrt((double)(uint64_t)((int64_t)d[1] * d[1] + (int64_t)d[0] * d[0] +
                                                                 (int64_t)d[2] * d[2]));
    if (len) Gps::Normalise3(d);
    const int64_t t = (int64_t)d[0] * (p[0] - a[0]) + (int64_t)d[1] * (p[1] - a[1]) + (int64_t)d[2] * (p[2] - a[2]);
    const int32_t along = (int32_t)(t >> 12);
    for (int k = 0; k < 3; ++k) onRoute_[k] = a[k] + (int32_t)((uint64_t)((int64_t)along * d[k]) >> 12);
    remaining_ = (int32_t)len - along;
    if ((int32_t)len + 0x14000 >= along && along >= -0x14000 && distance(p, onRoute_) - 0x32001u >= 0xFFF9BFFFu)
        return;   // on the route: within 50 units of it, and not 20 past either end
    // off it: to the closest node at least five on (within 885 units), the rest of the route kept
    const int old = current_, n = count_;
    int32_t target[3];
    dest_.worldPos(rn, target);
    current_ = (int16_t)n;
    if (old + 5 < n) {
        int32_t best = 0x3750000;
        for (int k = old + 5; k < n; ++k) {
            int32_t q[3];
            nodePos(g, k, q);
            const int32_t dq = (int32_t)distance(q, p);
            if (dq >= best) continue;
            best = dq;
            std::copy(q, q + 3, target);
            current_ = (int16_t)k;
        }
    }
    if (!planRoute(g, p, target, true)) planRoute(g, p, finalDest_, false);
}

void GpsRoute::processEndOfRoute(Game& g, const int32_t dest[3]) {
    if (scriptedRoute_ != -1) return;   // a script's route stays until it is cleared
    int32_t p[3];
    playerPos(g, p);
    if ((int32_t)distance(p, dest) >= 0xF000) return;
    showRoute(false);
    active_ = false;
    planned_ = 0;
    std::fill(destPoint_, destPoint_ + 3, 0);
}

void GpsRoute::drawSpritesBetweenPoints(const Game& g, const int32_t a[3], const int32_t b[3], uint32_t keyA,
                                        uint32_t keyB) {
    if (samePos(a, b)) return;
    int32_t focus[3];
    g.focus(focus);
    const RadarProjection projection(g.gameplayHud.rotation() ? g.cameraYaw() : 0);
    int32_t ra[2], rb[2];
    const bool inA = projection.radarSpace(a, focus, ra), inB = projection.radarSpace(b, focus, rb);
    if (!inA && !inB) return;
    onRadar_ = true;
    RadarProjection::screenSpace(ra);
    RadarProjection::screenSpace(rb);
    if (entryCount_ > 0x93) return;
    for (int k = 0; k < 2; ++k) {
        Entry& e = entries_[entryCount_++];
        const int32_t* r = k ? rb : ra;
        e.show = 1;
        e.x = (int16_t)(uint16_t)((uint32_t)r[0] >> 12);
        e.y = (int16_t)(uint16_t)((uint32_t)r[1] >> 12);
        e.key = (uint16_t)(k ? keyB : keyA);
    }
}

// cGPS::DrawWorldMarkersBetweenPoints (spacing is a copy: Process passes a local, so what the first segment's rule
// writes to it is lost, as the original's). The strips are drawn later, by Game::render, from the matrices pushed
// here; where the original returns early (a segment under 0x800 long, an arrow-less one) it leaves Cull(0) and the
// last arrow's matrix loaded, which nothing in the port draws with.
// Not ported: cRadar mode 1 (the PDA map: Process passes remaining 0 and draws these in the map's own pass), which
// needs cPda and cMapApp; the GL blend state cGame::Render has here is not read (Game::render blends by the
// vertices' alpha).
void GpsRoute::drawWorldMarkersBetweenPoints(int32_t spacing, const int32_t a[3], const int32_t b[3], int32_t remaining,
                                             int route) {
    // the colour: a taxi's yellow, else the shown destination's palette (5..10: red, yellow, blue), else green
    uint8_t r = 0x2C, gr = 0xCD, bl = 0x12;
    int pal = -1;
    if (taxi_) { r = 0xCD; gr = 0xCB; bl = 0x12; }
    else if (scriptedRoute_ == -1) { if (!cleared_ && palette_ <= 0xF) pal = palette_; }
    else if (scriptedRoute_ < count_ || direct_ || !cleared_) pal = scripted_[scriptedRoute_].palette;
    if (pal >= 0 && (uint32_t)(pal - 5) <= 5) {
        const unsigned shift = (unsigned)((pal - 5) & 0x1F) << 3;
        r = (uint8_t)(0x00001212CDCDCDCDULL >> shift);
        gr = (uint8_t)(0x00008D8DCBCB1212ULL >> shift);
        bl = (uint8_t)(0x0000CDCD12121212ULL >> shift);
    }
    Gps::PolyVert (&s)[5][4] = Gps::gWorldPoly;
    for (auto& shape : s)
        for (Gps::PolyVert& v : shape) { v.rgba[0] = r; v.rgba[1] = gr; v.rgba[2] = bl; }
    for (Gps::PolyVert& v : s[0]) v.rgba[3] = 0xD8;
    // (gGl->Color4f(1, 1, 1, 1) and Cull(0) before, LoadIdentityModelMatrix and Cull(1) after: Game::render's)
    if ((route | 2) == 3 && (scriptedRoute_ != -1 || !cleared_)) {   // the last arrow, turned to the destination
        const int32_t dx = (int32_t)((uint32_t)finalDest_[0] - (uint32_t)b[0]);
        const int32_t dy = (int32_t)((uint32_t)finalDest_[1] - (uint32_t)b[1]);
        const int16_t angle = (int16_t)(0 - ATan2((int32_t)(0u - (uint32_t)dx), dy));
        const int sn = fastsin(angle), cs = fastsin(angle + 0x4000);
        if (abs32(dx) > 0x4000 || abs32(dy) > 0x4000)   // (it also normalises the difference, for nothing)
            markers_.push_back(markerAt(cs, sn, (float)b[0] * (1.f / 4096.f), (float)b[1] * (1.f / 4096.f),
                                        (float)b[2] * (1.f / 4096.f)));
    }
    const int32_t dx = (int32_t)((uint32_t)b[0] - (uint32_t)a[0]), dy = (int32_t)((uint32_t)b[1] - (uint32_t)a[1]);
    const int32_t adx = abs32(dx), ady = abs32(dy);
    int32_t dir[3] = {dx, dy, 0};
    uint32_t len;
    if (adx <= 0x198) {   // along y
        dir[0] = 0;
        dir[1] = dy > 0 ? 0x1000 : -0x1000;
        len = (uint32_t)ady;
    } else if (ady <= 0x198) {   // along x
        dir[0] = dx > 0 ? 0x1000 : -0x1000;
        dir[1] = 0;
        len = (uint32_t)adx;
    } else {
        if ((int32_t)((uint32_t)ady + (uint32_t)adx) < 0x800) return;
        len = (uint32_t)std::sqrt((double)((uint64_t)((int64_t)dy * dy) + (uint64_t)((int64_t)dx * dx)));
        Gps::Normalise3(dir);
    }
    if (route == 0 || route == 3) {   // the route's first segment: what is over 15s is left at its start
        const int64_t x = (int64_t)((uint64_t)len << 32);
        const int64_t q = (int64_t)((uint64_t)(int64_t)(((__int128)x * (int64_t)0x8888888888888889) >> 64) +
                                    (uint64_t)x);
        const int64_t q2 = (q >> 15) + (int64_t)((uint64_t)q >> 63);
        const int32_t steps = (int32_t)(uint32_t)((uint64_t)q2 >> 20);   // len / 15 (Q12)
        if (steps < 0x1000) return;
        spacing = (steps & 0xFFF) * 15;
    }
    int32_t left = (int32_t)(len - (uint32_t)spacing);
    const int32_t step[3] = {(int32_t)((uint32_t)dir[0] * 15u), (int32_t)((uint32_t)dir[1] * 15u),
                             (int32_t)((uint32_t)dir[2] * 15u)};
    const int16_t angle = (int16_t)(0 - ATan2((int32_t)(0u - (uint32_t)step[0]), step[1]));
    const int sn = fastsin(angle), cs = fastsin(angle + 0x4000);
    if (left < 0x6000) return;
    const auto along = [&](int k) { return (uint32_t)((uint64_t)((int64_t)dir[k] * spacing) >> 12); };
    int32_t px = (int32_t)((uint32_t)a[0] + along(0));
    int32_t py = (int32_t)((uint32_t)a[1] + along(1));
    int32_t pz = (int32_t)((uint32_t)a[2] + 0x800 + along(2));   // half a unit up
    for (;;) {   // every 15 units to the end; on his own segment only those ahead of him
        if (remaining == 0 || left < remaining)
            markers_.push_back(markerAt(cs, sn, (float)px * (1.f / 4096.f), (float)py * (1.f / 4096.f),
                                        (float)pz * (1.f / 4096.f)));
        const int32_t was = left;
        left = (int32_t)((uint32_t)left - 0xF000);
        px = (int32_t)((uint32_t)px + (uint32_t)step[0]);
        py = (int32_t)((uint32_t)py + (uint32_t)step[1]);
        pz = (int32_t)((uint32_t)pz + (uint32_t)step[2]);
        if (was <= 0x15000) break;
    }
}

void GpsRoute::process(Game& g) {
    const RoadNetwork& rn = g.roads;
    markers_.clear();   // (what this frame draws)
    processRouteNodes(g);   // (cRadar mode 0: the normal radar)
    // shown with a route; hidden while cPda's message box is up (the port has none) or the weapon wheel is open
    if (!active_ || (!direct_ && !count_) || WeaponHud_WheelOpen()) {
        showRoute(false);
        return;
    }
    // the settings (code section +0xC), bit 24: the GPS markers on the road
    uint64_t settings;
    std::memcpy(&settings, g.saveGame.codeSection() + 0xC, sizeof settings);
    const bool markers = settings >> 24 & 1;
    if (direct_) {   // straight between the two points
        entryCount_ = 0;
        onRadar_ = false;
        int32_t s[3], d[3];
        start_.worldPos(rn, s);
        dest_.worldPos(rn, d);
        drawSpritesBetweenPoints(g, s, d, 0xFFFFFFFFu, 0xFFFFFFFFu);
        if (markers) drawWorldMarkersBetweenPoints(0, s, d, 0, 3);
        showRoute(true);
        processEndOfRoute(g, d);
        return;
    }
    int32_t p[3];
    playerPos(g, p);
    const int32_t px = p[0] & ~0xFFF, py = p[1] >> 12;
    const int32_t x0 = px - 0x96000, x1 = px + 0x96000, y0 = (py - 150) << 12, y1 = (py + 150) << 12;
    const auto near = [&](const int32_t q[3]) { return x0 < q[0] && q[0] < x1 && y0 < q[1] && q[1] < y1; };
    int32_t s[3], n0[3], nl[3], d[3];
    start_.worldPos(rn, s);
    nodePos(g, 0, n0);
    nodePos(g, count_ - 1, nl);
    dest_.worldPos(rn, d);
    const bool inS = near(s), inN0 = near(n0), inNL = near(nl), inD = near(d);
    if (turn_ == 0) {   // the segments with an end near him
        visibleCount_ = 0;
        const int from = current_ != -1 ? current_ : 0, last = count_ - 1;
        onRadar_ = false;
        if ((inS || inN0) && current_ == -1 && markers) drawWorldMarkersBetweenPoints(spacing_[0], s, n0, remaining_, 0);
        if (last > from) {
            int32_t A[3], B[3];
            nodePos(g, from, A);
            bool inA = near(A);
            for (int j = from; j < last; ++j) {
                nodePos(g, j + 1, B);
                const bool inB = near(B);
                if (inA || inB) {
                    visible_[visibleCount_++] = (uint8_t)j;
                    if (markers) drawWorldMarkersBetweenPoints(spacing_[j], A, B, j == current_ ? remaining_ : 0, 2);
                }
                std::copy(B, B + 3, A);
                inA = inB;
            }
        }
        if ((inNL || inD) && markers)
            drawWorldMarkersBetweenPoints(spacing_[count_ - 1], nl, d, count_ - 1 == current_ ? remaining_ : 0, 1);
        showRoute(inD || inNL || inN0 || (visibleCount_ == 0 ? inS : true));
    }
    const bool any = inS || inNL || inN0 || inD;
    if (turn_ == 1) {   // and their ends on the radar
        entryCount_ = 0;
        if ((inS || inN0) && current_ == -1) {
            drawSpritesBetweenPoints(g, onRoute_, n0, 0xFFFFFFFFu, 0);
            if (markers) drawWorldMarkersBetweenPoints(spacing_[0], s, n0, remaining_, 0);
        }
        for (int k = 0; k < visibleCount_; ++k) {
            const int j = visible_[k];
            int32_t A[3], B[3];
            nodePos(g, j, A);
            nodePos(g, j + 1, B);
            drawSpritesBetweenPoints(g, j == current_ ? onRoute_ : A, B, (uint32_t)j, (uint32_t)j + 1);
            if (markers) drawWorldMarkersBetweenPoints(spacing_[j], A, B, j == current_ ? remaining_ : 0, 2);
        }
        if (inNL || inD) {
            const int last = count_ - 1;
            drawSpritesBetweenPoints(g, last == current_ ? onRoute_ : nl, d, (uint32_t)last, 0xFFFFFFFFu);
            if (markers) drawWorldMarkersBetweenPoints(spacing_[last], nl, d, last == current_ ? remaining_ : 0, 1);
        }
        processEndOfRoute(g, d);
    }
    turn_ = (visibleCount_ == 0 && !any) || turn_ != 0 ? 0 : 1;
}

void GpsRoute::render(std::vector<std::vector<Vertex>>& strips, float rgba[4]) const {
    strips.clear();
    if (!active_ || !entryCount_ || !shown_) return;
    // the PDA's fade (Gui::cPda +0x1798) is 1 in the port
    const uint32_t alpha = (uint32_t)(1.f * alpha_ * 255.f) & 0xFF;
    float rgb[3] = {44.f, 205.f, 18.f};
    if ((uint8_t)(palette_ - 1) <= 0xB) Gps::RouteColour(palette_ - 1, rgb);
    const float a = (float)alpha / 255.f;
    rgba[0] = a * (rgb[0] / 255.f);
    rgba[1] = a * (rgb[1] / 255.f);
    rgba[2] = a * (rgb[2] / 255.f);
    rgba[3] = a;
    if (entryCount_ == 1) return;
    int32_t prevDir[2] = {0, 0};
    bool gap = false, had = false;
    int32_t endL[2] = {0, 0}, endR[2] = {0, 0};
    const auto vtx = [](int32_t x, int32_t y) { return Vertex{(int16_t)(uint16_t)((uint32_t)x >> 12),
                                                              (int16_t)(uint16_t)((uint32_t)y >> 12)}; };
    for (uint32_t i = 0; i + 1 < entryCount_; ++i) {
        const Entry& e0 = entries_[i];
        const Entry& e1 = entries_[i + 1];
        const int diff = std::abs((int)(int16_t)e0.key - (int)(int16_t)e1.key);
        if (diff >= 2 && e0.key != 0xFFFF && e1.key != 0xFFFF) { gap = true; continue; }   // not joined
        const int32_t X0 = (int32_t)((uint32_t)e0.x << 12), Y0 = 0x300000 - (int32_t)((uint32_t)e0.y << 12);
        const int64_t X1 = (int64_t)e1.x << 12, Y1 = 0x300000 - ((int64_t)e1.y << 12);
        const int64_t dx = X1 - X0, dy = Y1 - Y0;
        if (((dx * dx + dy * dy) & 0xFFFFFFFF000) == 0) continue;
        int32_t dir[2] = {(int32_t)dx, (int32_t)dy};
        Gps::Normalise2(dir);
        int32_t bis[2] = {dir[0] + prevDir[0], dir[1] + prevDir[1]};
        if ((((int64_t)bis[1] * bis[1] + (int64_t)bis[0] * bis[0]) & 0xFFFFFFFF000) != 0) Gps::Normalise2(bis);
        std::vector<Vertex> v;
        if (!gap && had) { v.push_back(vtx(endL[0], endL[1])); v.push_back(vtx(endR[0], endR[1])); }
        // the start across the bend, two pixels in along the segment and two short of its end, two pixels each side
        const int32_t ox = bis[1] * -2, oy = bis[0] * 2, nx = -2 * dir[1], ny = 2 * dir[0];
        const int32_t x1 = (int32_t)X1, y1 = (int32_t)Y1;
        v.push_back(vtx(X0 + ox, Y0 + oy));
        v.push_back(vtx(X0 - ox, Y0 - oy));
        v.push_back(vtx(X0 + 2 * dir[0] + nx, Y0 + 2 * dir[1] + ny));
        v.push_back(vtx(X0 + 2 * dir[0] - nx, Y0 + 2 * dir[1] - ny));
        endL[0] = x1 - 2 * dir[0] + nx; endL[1] = y1 - 2 * dir[1] + ny;
        endR[0] = x1 - 2 * dir[0] - nx; endR[1] = y1 - 2 * dir[1] - ny;
        v.push_back(vtx(endL[0], endL[1]));
        v.push_back(vtx(endR[0], endR[1]));
        strips.push_back(std::move(v));
        prevDir[0] = dir[0];
        prevDir[1] = dir[1];
        gap = false;
        had = true;
    }
}
