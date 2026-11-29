// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "traffic.h"
#include "fixedmath.h"
#include "game.h"
#include "gototask.h"
#include "os/gamefs.h"
#include "lookups.h"
#include "sound.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace {
bool tdbg() { static int d = getenv("CTW_TRAFFICDBG") ? 1 : 0; return d; }
inline int32_t mulq(int64_t a, int64_t b) { return (int32_t)((a * b) >> 12); }
inline int32_t isqrt64(int64_t v) { return v <= 0 ? 0 : (int32_t)std::sqrt((double)v); }

}   // namespace

bool Traffic::init(const std::string& dataDir) {
    zones_.clear();
    lists_.clear(); makeups_.clear(); drivers_.clear();
    linkCursor_ = 0;
    spawnFallback_ = 0;
    avoidance_.reset();
    ResetRejoinCache();
    if (!drivingProps_.load(dataDir + "/driving_props.bin"))
        fprintf(stderr,"driving_props.bin missing or invalid: traffic rejoining needs scripts/setup_game.py\n");
    if (!zones_.init(dataDir)) return false;
    GameFs fs;
    std::vector<uint8_t> pi;
    if (!fs.open(dataDir) || !fs.read("popinfo.bin", pi) || pi.size() < 14) return false;
    // popinfo.bin (cPopInfoManager::Init): u32 listTable, u32 pedMakeups, u32 vehicleMakeups, u16 listCount;
    // list = {u32 offset, u8 count, ...} -> count vehicle ids; vehicle makeup (8) = {u32 offset, u16 n, u8 sea, u8 land}
    // -> n x {u16 list, u16 weight}
    uint32_t off0, off1, off2;
    uint16_t cnt;
    memcpy(&off0, &pi[0], 4); memcpy(&off1, &pi[4], 4); memcpy(&off2, &pi[8], 4); memcpy(&cnt, &pi[12], 2);
    // ped makeups (8 bytes each up to the vehicle makeups) = {u32 offset, u16 n} -> n x {u16 pedinfo record, u16 weight}
    pedMakeups_.clear();
    for (uint32_t m = off1; m + 8 <= off2 && m + 8 <= pi.size(); m += 8) {
        uint32_t o;
        uint16_t n;
        memcpy(&o, &pi[m], 4); memcpy(&n, &pi[m + 4], 2);
        std::vector<std::pair<uint16_t, uint16_t>> entries;
        for (uint16_t j = 0; j < n && o + j * 4 + 4 <= pi.size(); ++j) {
            uint16_t id, w;
            memcpy(&id, &pi[o + j * 4], 2); memcpy(&w, &pi[o + j * 4 + 2], 2);
            entries.push_back({id, w});
        }
        pedMakeups_.push_back(entries);
    }
    for (uint16_t i = 0; i < cnt && off0 + i * 8 + 8 <= pi.size(); ++i) {
        uint32_t o;
        memcpy(&o, &pi[off0 + i * 8], 4);
        uint8_t c = pi[off0 + i * 8 + 4];
        std::vector<uint8_t> ids;
        for (uint8_t k = 0; k < c && o + k < pi.size(); ++k) ids.push_back(pi[o + k]);
        lists_.push_back(ids);
    }
    for (int k = 0; k < 8 && off2 + k * 8 + 8 <= pi.size(); ++k) {
        Makeup m;
        uint32_t o;
        uint16_t n;
        memcpy(&o, &pi[off2 + k * 8], 4); memcpy(&n, &pi[off2 + k * 8 + 4], 2);
        m.sea = pi[off2 + k * 8 + 6]; m.land = pi[off2 + k * 8 + 7];
        for (uint16_t j = 0; j < n && o + j * 4 + 4 <= pi.size(); ++j) {
            uint16_t l, w;
            memcpy(&l, &pi[o + j * 4], 2); memcpy(&w, &pi[o + j * 4 + 2], 2);
            m.entries.push_back({l, w});
        }
        makeups_.push_back(m);
    }
    return true;
}

const Traffic::ZoneInfo* Traffic::zoneAt(int32_t x, int32_t y, bool night) const {
    return zones_.populationAt(x, y, night);
}

const Traffic::ZoneInfo& Traffic::zoneOrDefault(int32_t x, int32_t y, bool night) const {
    return zones_.populationOrDefault(x, y, night);
}

std::string Traffic::zoneName(int32_t x, int32_t y) const {
    return zones_.populationName(x, y);
}

int Traffic::vehicleFromMakeup(const Game& g, int makeup, int limit) const {   // cPopInfoManager::GetVehicleId
    if (makeup < 0 || makeup >= (int)makeups_.size()) return 0x7F;
    std::vector<std::pair<int, int>> cand;
    int total = 0;
    for (auto [l, w] : makeups_[makeup].entries) {
        if (l >= lists_.size() || lists_[l].empty()) continue;
        int per = std::max(1, (int)(w / lists_[l].size()));
        for (uint8_t id : lists_[l]) {
            if (id >= g.vehicleInfos.size()) continue;
            bool notBoat = (g.vehicleInfos[id].type() & 0xFFFE) != 2;
            if (notBoat != (limit != 0)) { cand.push_back({id, per}); total += per; }
        }
    }
    if (cand.empty()) return 0x7F;
    int r = (uint16_t)Rand16Critical(total);
    for (auto [id, w] : cand) {
        r -= w;
        if (r < 0) return id;
    }
    return cand.back().first;
}

// Road-cache branch of the native spawn search (0x9133d0), with ordinary population constraints.
// The approaching-traffic preference retains its best candidate even outside the early-accept ten-unit band.
bool Traffic::createPos(Game& g, int network, int& a, int& b, int32_t pos[3], int& lane, int32_t& ratio) {
    const auto& links = g.localArea.roads();
    const int count = (int)links.size();
    if (!count) return false;
    if (linkCursor_ > (uint32_t)count) linkCursor_ %= count;
    const uint32_t savedCursor = linkCursor_;
    const bool preferApproaching = spawnFallback_ == 0;
    const int64_t playerSpeed2 = (int64_t)g.player.vel[0]*g.player.vel[0] +
        (int64_t)g.player.vel[1]*g.player.vel[1] + (int64_t)g.player.vel[2]*g.player.vel[2];
    const bool slowPlayer = playerSpeed2 < (int64_t)(20*4096)*(20*4096);
    const int32_t* population = g.populationPosition();
    int32_t centre[3]; g.focus(centre);
    struct Candidate { int a = -1, b = -1; int32_t pos[3]{}; } best;
    int64_t bestDistance = 0xF4240000000LL;
    for (int tries = 1;; ++tries) {
        linkCursor_ = count > linkCursor_ + 1 ? linkCursor_ + 1 : 0;
        const auto& link = links[linkCursor_];
        const int from = link.a.index, to = link.b.index;
        bool accepted = false;
        if (from < g.roads.count() && to < g.roads.count()) {
            const auto& na = g.roads.node(from);
            const auto& nb = g.roads.node(to);
            if (!((na.flags | nb.flags) & 0x800) &&
                !(network == 1 && na.z >= -4) && !(network == 2 && na.z < -4)) {
                int32_t A[3], B[3], length;
                uint16_t lo, hi;
                g.roads.pos(from,A); g.roads.pos(to,B);
                if (ChordCircle(A,B,centre,0x45000,lo,hi,length) && !(lo == 0 && hi == 4096)) {
                    int32_t direction[3] = {B[0]-A[0],B[1]-A[1],B[2]-A[2]};
                    Normalise3(direction);
                    auto position = [&](int t, int32_t out[3]) {
                        for (int k=0;k<3;++k) {
                            const int32_t span = (int32_t)(((int64_t)link.length*direction[k])>>12);
                            out[k] = A[k] + mulq(span,t);
                        }
                    };
                    bool useLo = lo != 0, useHi = hi != 4096;
                    if (preferApproaching) {
                        int32_t low[3], high[3]; position(lo,low);position(hi,high);
                        int64_t along=0, lowForward=0, highForward=0;
                        for (int k=0;k<3;++k) {
                            along += (int64_t)g.player.fwd[k]*direction[k];
                            lowForward += (int64_t)g.player.fwd[k]*(low[k]-population[k]);
                            highForward += (int64_t)g.player.fwd[k]*(high[k]-population[k]);
                        }
                        if (lowForward > 0) useLo = useLo && (along < 0 ? slowPlayer : !slowPlayer);
                        if (highForward > 0 && (along < 0 ? !slowPlayer : slowPlayer)) useHi = false;
                    }
                    if (useLo || useHi) {
                        const int t = useLo ? (useHi && Rand16Critical(2) ? hi : lo) : hi;
                        int32_t point[3];position(t,point);
                        bool clear = !g.view.canSee(point,0x5000) && !g.multiplayerWorld.seenByOthers(g,point,0x5000);
                        for (const auto& car : g.cars) {
                            const int64_t dx=(int64_t)car.pos[0]-point[0],dy=(int64_t)car.pos[1]-point[1];
                            if (dx*dx+dy*dy < (int64_t)0x5000*0x5000) { clear=false;break; }
                        }
                        if (clear) {
                            int64_t metric=0, projection=0;
                            for (int k=0;k<3;++k) {
                                const int64_t d=(int64_t)population[k]-A[k];
                                metric += d*d; projection += direction[k]*d;
                            }
                            projection >>= 12;
                            metric -= projection*projection;
                            if (!preferApproaching || metric < bestDistance) {
                                best.a=from;best.b=to;std::copy(point,point+3,best.pos);
                                bestDistance=metric;
                            }
                            accepted = !preferApproaching || bestDistance <= 1677721600;
                        }
                    }
                }
            }
        }
        const int limit = preferApproaching && best.a >= 0 ? count/2 : count;
        if (accepted || tries >= limit) break;
    }
    if (preferApproaching) linkCursor_ = savedCursor;
    if (best.a < 0) return false;
    a=best.a;b=best.b;std::copy(best.pos,best.pos+3,pos);
    const int lanes = preferApproaching && g.roads.meta(a).flag5 ? 3 : 6;
    lane = Rand16Critical(lanes);
    int32_t A[3],B[3];g.roads.pos(a,A);g.roads.pos(b,B);
    const int32_t dx=B[0]-A[0],dy=B[1]-A[1];
    const int32_t length=isqrt64((int64_t)dx*dx+(int64_t)dy*dy);
    const int32_t ux=length ? (int32_t)(((int64_t)dx*4294967296LL/length)>>20) : 0;
    const int32_t uy=length ? (int32_t)(((int64_t)dy*4294967296LL/length)>>20) : 0;
    ratio=length ? (int32_t)(((int64_t)ux*(pos[0]-A[0])+(int64_t)uy*(pos[1]-A[1]))/length) : 0;
    return true;
}

void Traffic::generate(Game& g, int pedType, const ZoneInfo& z) {   // cPopulationManager::GenerateRandomVehicle
    const int subtype = pedType == 10 ? copSubType(g) : -1;   // before anything else for a cop
    int limit = 0;   // eRandVehicleLimit: 0 land, 1 sea, 2 either
    if (pedType == 1 && z.vehMakeup >= 0 && z.vehMakeup < (int)makeups_.size()) {
        const Makeup& m = makeups_[z.vehMakeup];   // cPopInfoManager::GetRandVehicleLimitStatus
        limit = m.land == 0 ? 2 : 0;
        if (m.sea) limit = m.land == 0 ? 1 : 2;
    }
    int network = limit == 1 ? 1 : limit == 0 ? 2 : 0;
    int a, b, lane;
    int32_t pos[3], ratio;
    if (!createPos(g, network, a, b, pos, lane, ratio)) {
        spawnFallback_ = 4; // native ordinary-population failure path at 0x892298
        if (tdbg()) printf("traffic: no create pos (type %d network %d)\n",pedType,network);
        return;
    }
    limit = g.roads.node(a).z < -4 ? 1 : 0;
    int vid = 0x7F;
    if (pedType == 1) vid = vehicleFromMakeup(g, z.vehMakeup, limit);
    else if (pedType == 10) vid = copsVehicleId(g, subtype, limit);
    if (tdbg()) printf("traffic: type %d vehicle %d at %.1f %.1f link %d->%d lane %d ratio %d\n", pedType, vid, pos[0] / 4096.f, pos[1] / 4096.f, a, b, lane, ratio);
    if (vid == 0x7F || vid >= (int)g.vehicleInfos.size() || g.vehicleInfos[vid].type() != 0) {
        if (tdbg()) printf("traffic: unsupported vehicle %d (type %d)\n",vid,vid>=0 && vid<(int)g.vehicleInfos.size() ? g.vehicleInfos[vid].type() : -1);
        return;   // cars only
    }
    int idx = g.spawnCar(vid, pos, 0);
    if (idx < 0) { if (tdbg()) printf("traffic: vehicle spawn failed\n");return; }
    // Native positioning destroys an ordinary entity outside available sectors (0x90ce48).
    // GenerateRandomVehicle then switches to fallback attempts when it sees that destruction flag.
    if (!g.sectors.loadedAt(pos[0],pos[1])) spawnFallback_ = 4;
    Vehicle& v = g.cars[idx];
    v.generated = true;
    v.engineOn = true;
    v.setToPhysics(false);
    Driver d;   // cWanderRoads::cWanderRoads(vehicle, a, b, lane, 6 lanes, ratio)
    d.cop = pedType == 10;
    d.lastFrame = g.frame;
    d.spline.set(g.roads, a, b, (int16_t)ratio, lane, 6, d.cop, (int)(v.uid & 0xFF));
    int32_t p[2], dir[2];
    d.spline.getPosAndDir(g.roads, p, dir);
    v.placeOnRail(p[0], p[1], d.spline.z(), dir, d.speed);
    if (!g.peds.createDriver(g,v,pedType,z,subtype)) { if (tdbg()) printf("traffic: driver appearance failed (ped type %d)\n",pedType);g.removeCar(idx);return; }
    drivers_[v.uid] = d;
    if (spawnFallback_) --spawnFallback_;
    if (tdbg()) printf("traffic: created uid %u at %.1f %.1f loaded %d\n",v.uid,v.pos[0]/4096.f,v.pos[1]/4096.f,g.sectors.loadedAt(v.pos[0],v.pos[1]));
}

// cPhysicalIntegrator::DoSimpleProximityBoxesIntersect: 2D oriented boxes (forward / right axes, half sizes x = across,
// y = along) separated by d
static bool boxesIntersect(const int32_t a1[2], const int32_t b1[2], const int32_t e1[2], const int32_t a2[2],
                           const int32_t b2[2], const int32_t e2[2], const int32_t d[2]) {
    auto dot = [](const int32_t* u, const int32_t* v) { return (int32_t)((((int64_t)u[0] * v[0] + (int64_t)u[1] * v[1]) * 0x100000) >> 32); };
    auto adot = [](const int32_t* u, const int32_t* v) { return std::abs((int32_t)(((int64_t)u[0] * v[0] + (int64_t)u[1] * v[1]) >> 12)); };
    int32_t a2a1 = dot(a2, a1), b2a1 = dot(b2, a1), b1a2 = dot(b1, a2), b1b2 = dot(b1, b2);
    auto sum = [](int64_t x, int64_t y) { return (int32_t)((std::llabs(x) + std::llabs(y)) >> 12); };
    if (adot(d, a1) >= e1[1] + sum((int64_t)a2a1 * e2[1], (int64_t)b2a1 * e2[0])) return false;
    if (adot(d, b1) >= e1[0] + sum((int64_t)b1a2 * e2[1], (int64_t)b1b2 * e2[0])) return false;
    if (adot(a2, d) >= e2[1] + sum((int64_t)a2a1 * e1[1], (int64_t)b1a2 * e1[0])) return false;
    return adot(b2, d) < e2[0] + sum((int64_t)b2a1 * e1[1], (int64_t)b1b2 * e1[0]);
}

void Traffic::proximity(Game& g) {   // cPhysicalIntegrator::VehicleSimpleProximityProcess
    std::vector<Vehicle>& cars = g.cars;
    for (Vehicle& v : cars) { v.blocked = false; v.leastCollide = 0x3E8000; }
    for (size_t i = 0; i < cars.size(); ++i) {
        Vehicle& vi = cars[i];
        if (vi.physicsActive()) continue;
        int32_t R = vi.lookAhead + vi.boundRadius();   // GetRailIntersectRadius
        int32_t fi[2] = {vi.fwd[0], vi.fwd[1]}, ri[2] = {vi.right[0], vi.right[1]};
        for (size_t j = 0; j < cars.size(); ++j) {
            if (j == i) continue;
            const Vehicle& vj = cars[j];
            int32_t d[2] = {vi.pos[0] - vj.pos[0], vi.pos[1] - vj.pos[1]};
            if ((int64_t)d[0] * d[0] + (int64_t)d[1] * d[1] >= (int64_t)R * R) continue;
            int64_t sp2 = (int64_t)vj.vel[0] * vj.vel[0] + (int64_t)vj.vel[1] * vj.vel[1] + (int64_t)vj.vel[2] * vj.vel[2];
            if (vj.physicsActive() && sp2 >= 0xA000001) continue;
            if ((int64_t)fi[0] * d[0] + (int64_t)fi[1] * d[1] >= 1) continue;   // only what is in front
            int32_t fj[2] = {vj.fwd[0], vj.fwd[1]}, rj[2] = {vj.right[0], vj.right[1]};
            int32_t ext = (int32_t)(((int64_t)R * 0x4CC) >> 12);
            int32_t ei[2] = {vi.hx + 0x800, vi.hy + ext}, ej[2] = {vj.hx + 0x800, vj.hy + 0x800};
            int64_t same = (int64_t)fj[0] * fi[0] + (int64_t)fj[1] * fi[1];
            if (same >= 0) {   // going the same way: look further along its direction
                int32_t k = (int32_t)(same >> 12);
                d[0] += mulq(k, mulq(ext, fj[0]));
                d[1] += mulq(k, mulq(ext, fj[1]));
            }
            if (!boxesIntersect(fi, ri, ei, fj, rj, ej, d)) continue;
            int32_t dist = isqrt64((int64_t)d[1] * d[1] + (int64_t)d[0] * d[0]) -
                           (isqrt64((int64_t)vj.hy * vj.hy + (int64_t)vj.hx * vj.hx) + isqrt64((int64_t)vi.hy * vi.hy + (int64_t)vi.hx * vi.hx));
            vi.setLeastCollideDistance(dist, false);
        }
        // peds on foot (the player and pedestrians) in its path
        auto pedAhead = [&](const int32_t* pos) {
            int32_t d[2] = {pos[0] - vi.pos[0], pos[1] - vi.pos[1]};
            if ((int64_t)d[0] * d[0] + (int64_t)d[1] * d[1] < (int64_t)R * R && (int64_t)fi[0] * d[0] + (int64_t)fi[1] * d[1] > 0) {
                int64_t side = (int64_t)ri[0] * d[0] + (int64_t)ri[1] * d[1];
                if (std::llabs(side) < (int64_t)(vi.hx + 0x1000) * 0x1000) {
                    int32_t dist = isqrt64((int64_t)d[0] * d[0] + (int64_t)d[1] * d[1]) - isqrt64((int64_t)vi.hx * vi.hx + (int64_t)vi.hy * vi.hy);
                    vi.setLeastCollideDistance(dist, false);
                }
            }
        };
        if (g.playerCar < 0 && !g.player.hidden && g.player.pos[2] < 0x5000) pedAhead(g.player.pos);
        // The native pedestrian prepass excludes occupants and every body at or above five units.
        for (const Pedestrians::Ped& p : g.peds.peds)
            if (!p.vehicle && p.body.pos[2]<0x5000) pedAhead(p.body.pos);
    }
}

int32_t Traffic::roadSpeed(Game& g, const Vehicle& v, const Driver& d) const {
    // iAITask::GetRoadSpeed: 6 + (id & 15) x 0x66 - 0x2CA; x2 on two-lane roads (x2.5 in the outer lane)
    int32_t target = ((int32_t)((v.uid & 0xF) * 0x66) | (6 << 12)) - 0x2CA;
    const LinkTarget& t2 = d.spline.target(2);
    if (t2.valid()) {
        RoadMeta m = g.roads.meta(t2.metaB ? t2.b : t2.a);
        if (!m.flag5 && m.lanes > 1) target = t2.lane ? mulq(target, 0x2800) : target * 2;
    }
    return target;
}

void Traffic::forwardSpeed(Game& g, Vehicle& v, Driver& d) {   // cWanderRoads::FindForwardSpeed
    int32_t holdDist = 0x3E8000;
    bool deadEnd = false;
    bool hold = d.spline.tooSlowForHoldingPattern(g.roads, g.frame, holdDist, deadEnd);
    if (!hold) holdDist = holdDist ? holdDist : 0x3E8000;
    int counter;
    if (d.holdCounter > 1) counter = --d.holdCounter;
    else {
        d.holdCounter = 0;
        counter = 0;
        if (deadEnd) { counter = 0x5A; d.holdCounter = 0x5A; }
    }
    int32_t target;
    bool stopping;
    if (!d.noNext) {
        bool stop = counter > 50 || hold;
        if (v.blocked || stop) {
            if (!stop && d.horn == 0) d.horn = (uint8_t)(Rand16Critical(10) + 5);
            target = 0;
            stopping = stop;
        } else {
            target = roadSpeed(g, v, d);
            stopping = false;
            d.horn = 0;
        }
    } else {
        target = 0;
        stopping = true;
    }
    int32_t sp = d.speed;
    if (target < sp) {   // brake towards the obstacle / stop line: dv = (v^2 - target^2) / d x 17 / 256
        int32_t dist = v.leastCollide;
        if (stopping && holdDist < dist) dist = holdDist;
        if (!stopping) dist = v.leastCollide;
        int32_t dec;
        if (dist < 0x64000) {
            if (dist < 0x1000) dec = -0x64000;
            else {
                int32_t q = (int32_t)(((int64_t)(target + sp) * (int64_t)(target - sp)) / dist);
                dec = (int32_t)(((int64_t)q + (int64_t)q * 0x10) >> 8) & ~1;
                if (dec > -0x4CF) dec = -0x4CE;
            }
        } else dec = -0x4CE;
        d.speed = sp - target < -dec ? target : sp + dec;
        return;
    }
    int32_t diff;
    if (sp == 0) {
        if (target == 0) { d.startDelay = 0; return; }
        if (d.startDelay == 0) d.startDelay = (uint8_t)Rand16Critical(10);   // a moment before pulling away
        d.startDelay = (uint8_t)(d.startDelay - 1);
        if (d.startDelay != 0) target = 0;
        diff = target;
        if (diff <= 0) return;
    } else {
        diff = target - sp;
        if (diff <= 0) return;
    }
    d.speed = diff < 0x4CE ? target : sp + 0x4CE;
}

void Traffic::wander(Game& g, Vehicle& v, Driver& d) {   // On-rail state at 0x722f50
    // cWanderRoads::Process, once every 32 frames (the process bucket): a blocked driver's horn counter (+0xF5) runs
    // down, sounding the horn while its bit 2 is set (cAudioManager::SoundHorn); when it runs out, one
    // time in four, if the car is on screen ((+0x77 & 3) == 2), it goes under physics with speed value 3 (cVehicle::SpeedValue: 15) and the road task is
    // restarted, so the driver pulls out round the obstruction and rejoins the road. The counter is re-armed with
    // Rand16Critical(10) + 5.
    if (((g.frame + (v.uid & 255)) & 31) == 31 && d.horn) {
        if (d.horn & 4) TheSound().soundHorn(g, v);   // cAudioManager::SoundHorn
        if (--d.horn == 0) {
            if (Rand16Critical(100) <= 24 && v.screenTimer == 0xFF) {
                v.setToPhysics(true);
                d.speedValue = 15;
                d.rejoining = d.aimValid = d.rejoinFailed = false;
            }
            d.horn = (uint8_t)(Rand16Critical(10) + 5);
            if (v.physicsActive()) { d.lastFrame = g.frame; return; }
        }
    }
    int32_t dir[2] = {0, 0x1000};   // DAT_0057ec70 when standing still
    int32_t p[2] = {v.pos[0], v.pos[1]};
    if (d.speed != 0) {
        int32_t dist = (int32_t)(((int64_t)(int32_t)(g.frame - d.lastFrame) * d.speed * 0x88) >> 12);
        d.spline.inc(g.roads, dist, d.cop);
        d.spline.getPosAndDir(g.roads, p, dir);
        v.placeOnRail(p[0], p[1], d.spline.z(), dir, d.speed);
    }
    int32_t before = d.speed;
    forwardSpeed(g, v, d);
    // the driver's yoke: slowing down is the brake (Act: b64 |= 2); cAISpline::InaugerateYoke gives the indicators,
    // which cVehicle::CommonActToSimpleAndPhysics copies to +0x948 bits 7 / 8
    v.railBraking = d.speed < before;
    bool left, right;
    d.spline.yokeIndicators(left, right);
    v.setIndicatorsFromYoke(left, right);
    v.vel[0] = mulq(d.speed, dir[0]);
    v.vel[1] = mulq(d.speed, dir[1]);
    v.vel[2] = 0;
    d.lastFrame = g.frame;
}

// cRoadBlocks::AddRoadBlock lane geometry (0x8f68a0..0x8f69ac): right = (dir.y, -dir.x); the lane step is right*8
// (the normalised Q12 direction shifted left by three), the cars are centred on the create position, and each car's
// two cops sit 2*dir behind it (toward nodeA), flanking it by +-right (one unit).
Traffic::RoadBlockUnit Traffic::roadBlockUnit(const int32_t centre[3], const int32_t dir[3], int lanes, int lane) {
    RoadBlockUnit u;
    const int32_t stepX = dir[1] << 3, stepY = (-dir[0]) << 3;   // right * 8
    const int32_t startX = centre[0] - ((stepX * (lanes - 1)) >> 1);
    const int32_t startY = centre[1] - ((stepY * (lanes - 1)) >> 1);
    u.car[0] = startX + stepX * lane;
    u.car[1] = startY + stepY * lane;
    u.car[2] = centre[2];
    const int32_t base0 = u.car[0] - (dir[0] << 1), base1 = u.car[1] - (dir[1] << 1), base2 = u.car[2] - (dir[2] << 1);
    u.copA[0] = base0 + dir[1]; u.copA[1] = base1 - dir[0]; u.copA[2] = base2;   // base + right
    u.copB[0] = base0 - dir[1]; u.copB[1] = base1 + dir[0]; u.copB[2] = base2;   // base - right
    return u;
}

bool Traffic::isAreaClearForRoadBlock(Game& g, const int32_t centre[3], int32_t side) {
    // CCollision::GetGround: reject a create position over water (surface type 2).
    if (g.collision.ground(centre[0] / 4096.f, centre[1] / 4096.f, centre[2] / 4096.f).surface == 2) return false;
    // cWorldEntityIterator over the radius: reject if a cop ped (class 0xD) or a police vehicle (class 0xC with
    // VehicleID 0x12) is already within it. The native Q12 squared-distance compare truncates the radius squared.
    const int64_t radius2 = ((int64_t)side * side) & ~0xfffLL;
    for (const Vehicle& v : g.cars)
        if (v.infoId == 0x12) {
            int64_t d2 = 0; for (int k = 0; k < 3; ++k) { const int64_t d = (int64_t)v.pos[k] - centre[k]; d2 += d * d; }
            if (radius2 >= d2) return false;
        }
    for (const Pedestrians::Ped& p : g.peds.peds)
        if (!p.vehicle && p.type == 10) {   // an on-foot cop
            int64_t d2 = 0; for (int k = 0; k < 3; ++k) { const int64_t d = (int64_t)p.body.pos[k] - centre[k]; d2 += d * d; }
            if (radius2 >= d2) return false;
        }
    return true;
}

bool Traffic::spawnRoadBlock(Game& g, const int32_t playerPos[3]) {
    if (!g.roads.ok()) return false;
    const RoadNetwork& rn = g.roads;
    auto headingOf = [](int32_t x, int32_t y) {
        return (int16_t)std::lround(std::atan2((double)x, (double)y) * 10430.37835047);
    };
    // cLocalAreaKnowledge::GetCreatePosition(dist 20.0 Q12, network 2): a point ~20 units from the player on a
    // ground road link (network 2 excludes underwater nodes, z < -4). APPROXIMATION: the port does not have the
    // road-block variant of GetCreatePosition (its createPos is the ordinary-population search: a 69-unit chord
    // circle returning a random lane index, not the 20-unit constrained search returning the link's lane count), so
    // the create position is found here as the link whose nearest point to the player is closest to 20 units. The
    // exact cPositionConstraints visibility / in-sector gating is not reproduced.
    const int64_t want = 0x14000;   // 20.0 (Q12)
    int bestA = -1, bestB = -1; int64_t bestErr = INT64_MAX; int32_t centre[3]{};
    for (int i = 0; i < rn.count(); ++i) {
        const auto& na = rn.node(i);
        if ((na.flags & 0x800) || na.z < -4) continue;
        int32_t A[3]; rn.pos(i, A);
        if (std::llabs((int64_t)A[0] - playerPos[0]) > 0x40000 || std::llabs((int64_t)A[1] - playerPos[1]) > 0x40000)
            continue;   // a ~64-unit box around the player
        for (int k = 0; k < rn.linkCount(i); ++k) {
            const int j = rn.link(i, k);
            if (j < 0 || j >= rn.count()) continue;
            const auto& nb = rn.node(j);
            if ((nb.flags & 0x800) || nb.z < -4) continue;
            int32_t B[3]; rn.pos(j, B);
            const int64_t abx = B[0] - A[0], aby = B[1] - A[1], abz = B[2] - A[2];
            const int64_t len2 = abx * abx + aby * aby + abz * abz;
            if (!len2) continue;
            double f = (double)((int64_t)(playerPos[0] - A[0]) * abx + (int64_t)(playerPos[1] - A[1]) * aby +
                                (int64_t)(playerPos[2] - A[2]) * abz) / (double)len2;
            f = std::clamp(f, 0.0, 1.0);
            const int32_t P[3] = {(int32_t)(A[0] + f * abx), (int32_t)(A[1] + f * aby), (int32_t)(A[2] + f * abz)};
            int64_t d2 = 0; for (int t = 0; t < 3; ++t) { const int64_t d = (int64_t)P[t] - playerPos[t]; d2 += d * d; }
            const int64_t err = std::llabs((int64_t)std::sqrt((double)d2) - want);
            if (err < bestErr) { bestErr = err; bestA = i; bestB = j; std::copy(P, P + 3, centre); }
        }
    }
    if (bestA < 0 || bestErr > want) return false;   // no road ~20 units ahead (within a 0..40-unit band)

    int32_t A[3], B[3]; rn.pos(bestA, A); rn.pos(bestB, B);
    int32_t dir[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]};
    Normalise3(dir);
    if (!isAreaClearForRoadBlock(g, centre, 0x8000)) return false;   // side 8.0 (Q12)

    const int lanes = std::max(1, rn.meta(bestA).lanes);   // sNodeMetaData lane count (1 or 2)
    const uint32_t t = g.world.timeCycle().time();
    const ZoneInfo& z = zoneOrDefault(centre[0], centre[1], t - 0x14000u < 0xFFFF3000u);
    const int driverSubtype = copSubType(g);
    const int16_t carHeading = headingOf(dir[1], -dir[0]);   // the car sits across the road (facing right)
    const int16_t copHeading = headingOf(dir[0], dir[1]);    // the cops face along the road
    bool placed = false;
    for (int lane = 0; lane < lanes; ++lane) {
        const RoadBlockUnit u = roadBlockUnit(centre, dir, lanes, lane);
        if (g.cars.size() < 1024) {
            // cPopulationManager::CreateRandomCar(0x12) + cVehicle::SetVehiclePedType(0xA): a police car with a cop
            // driver, placed across the road. Its enforcer AI (Traffic::enforce) drives it once registered here.
            const int idx = g.spawnCar(0x12, u.car, carHeading, -1);
            if (idx >= 0) {
                Vehicle& v = g.cars[idx];
                v.generated = true;
                v.engineOn = true;
                v.setToPhysics(false);
                if (g.peds.createDriver(g, v, 10, z, driverSubtype)) {
                    Driver d;
                    d.cop = true;
                    d.speed = 0;   // holds position until enforce() takes it under physical pursuit
                    d.lastFrame = g.frame;
                    d.spline.set(rn, bestA, bestB, 0, std::min(lane, 5), 6, true, (int)(v.uid & 0xFF));
                    drivers_[v.uid] = d;
                    placed = true;
                } else {
                    g.removeCar(idx);
                }
            }
        }
        // cRoadBlocks::CreateCop twice: two cops on foot, behind the car and flanking it.
        g.peds.spawnRoadBlockCop(g, z, u.copA, copHeading, 0);
        g.peds.spawnRoadBlockCop(g, z, u.copB, copHeading, 0);
    }
    return placed;
}

void Traffic::updateRoadBlocks(Game& g) {
    if (roadBlockCooldown_) --roadBlockCooldown_;
    // ASSUMPTION: the wanted threshold that dispatches cRoadBlocks::AddRoadBlock is reached through indirect dispatch
    // and was not statically verifiable. Road blocks are a higher-wanted police unit and (per cWantedManager::Process)
    // only occur while the player drives, so the port gates on wanted level >= 3 in a vehicle. The cadence is likewise
    // an approximation (a fixed cooldown), not a confirmed constant.
    if (roadBlockCooldown_ || g.playerCar < 0 || g.wanted.level() < 3 || !g.roads.ok()) return;
    int32_t playerPos[3];
    g.focus(playerPos);
    if (spawnRoadBlock(g, playerPos)) roadBlockCooldown_ = 900;   // ~30 s at 30 fps (assumption)
}

void Traffic::update(Game& g) {
    updateRoadBlocks(g);   // may add cop cars / peds before the per-car work below
    // Physics activation starts rejoining; it does not remove the seated driver's road task.
    for (auto it = drivers_.begin(); it != drivers_.end();) {
        bool keep = false;
        Vehicle* owned = nullptr;
        for (int i = 0; i < (int)g.cars.size(); ++i)
            if (g.cars[i].uid == it->first) {
                owned=&g.cars[i];keep = !g.cars[i].dead() && g.cars[i].seatUser[0] > 0 &&
                    i != g.playerCar && i != g.task.car;break;
            }
        if (!keep && owned) owned->pursuing=false;
        it = keep ? std::next(it) : drivers_.erase(it);
    }
    avoidance_.update(g);
    proximity(g);
    for (Vehicle& v : g.cars) {
        auto it = drivers_.find(v.uid);
        if (it != drivers_.end()) {
            Driver& d=it->second;
            d.controls={};
            d.movementRequested=false;
            std::copy(v.pos,v.pos+3,d.beforePhysics);
            if (enforce(g,v,d)) continue;
            if (!d.underPhysics && (v.physicsActive() || d.rejoining)) {
                // cWanderRoads::Process gives up on a physics car that is not frozen; CreateWanderRoads makes it a
                // cWanderRoadsUnderPhysics, which starts with its rejoin
                d.underPhysics = true;
                d.following = false;
                d.rejoining = d.aimValid = d.rejoinFailed = false;
            }
            if (d.underPhysics) wanderUnderPhysics(g,v,d);
            else wander(g,v,d);
        }
    }
}

void Traffic::afterPhysics(Game& g) {
    // Moving-car branch of the native process manager's stuck records (0x916498 / 0x9162e0).
    for (const Vehicle& v:g.cars) {
        auto it=drivers_.find(v.uid);
        if (it==drivers_.end()) continue;
        Driver& d=it->second;
        DrivingStuck record{d.trackingStuck,d.stuck,d.stuckFrames,{d.stuckOrigin[0],d.stuckOrigin[1]}};
        record.update(v,d.movementRequested,d.beforePhysics);
        d.trackingStuck=record.tracking;d.stuck=record.stuck;d.stuckFrames=record.frames;
        d.stuckOrigin[0]=record.origin[0];d.stuckOrigin[1]=record.origin[1];
    }
}

Vehicle::Controls Traffic::controls(uint32_t uid) const {
    const auto it=drivers_.find(uid);
    return it==drivers_.end() ? Vehicle::Controls{} : it->second.controls;
}

// cRejoinNetworkInVehicle::CopyInfoTo with the task's flags (iAITask +0xC): the spline from the link the car is on,
// with its parameter there. The link is remembered for ten frames (see CopyInfoTo).
bool Traffic::copyRoadPosition(Game& g,const Vehicle& v,Driver& d,int32_t& distance) {
    return CopyInfoTo(g,d.spline,v,nullptr,d.flags,distance);
}

bool Traffic::computeAim(Game& g,const Vehicle& v,Driver& d) {
    int32_t distance;
    if (!copyRoadPosition(g,v,d,distance)) return false;
    d.spline.inc(g.roads,std::min(mulq(distance,11252),0x32000),d.cop,true);
    int32_t direction[2];
    d.spline.getPosAndDir(g.roads,d.aim,direction);
    d.aim[2]=0;
    int32_t stop; bool deadEnd;
    if (d.spline.tooSlowForHoldingPattern(g.roads,g.frame,stop,deadEnd))
        std::copy(v.pos,v.pos+3,d.aim);
    d.previousTargetCheck[0]=d.previousTargetCheck[1]=-1;
    d.completionFrame=0;d.cachedCompletion=false;
    return true;
}

bool Traffic::completedAim(const Game& g,const Vehicle& v,Driver& d) {
    // Fixed-position completion branch at 0x6ee9b8: target radius plus speed-dependent lead.
    const int32_t speed=v.speed();
    const int32_t radius=10240+mulq(136,speed>>1)+((speed>>1)>=61440 ? 4096 : 12288);
    const int64_t dx=(int64_t)v.pos[0]-d.aim[0],dy=(int64_t)v.pos[1]-d.aim[1];
    if (dx*dx+dy*dy<=((int64_t)radius*radius & ~4095LL)) return true;
    if (g.frame%10==d.completionFrame) return d.cachedCompletion;
    d.completionFrame=(uint8_t)(g.frame%10);d.cachedCompletion=false;
    if (((g.frame+(v.uid&255))&7)!=7) return false;
    const int16_t x=(int16_t)(v.pos[0]>>12),y=(int16_t)(v.pos[1]>>12);
    if (d.previousTargetCheck[0]!=-1 && d.previousTargetCheck[1]!=-1 &&
        x!=d.previousTargetCheck[0] && y!=d.previousTargetCheck[1]) {
        const int32_t old[2]={d.previousTargetCheck[0]*4096,d.previousTargetCheck[1]*4096};
        const int32_t delta[2]={v.pos[0]-old[0],v.pos[1]-old[1]};
        const int32_t length=isqrt64((int64_t)delta[0]*delta[0]+(int64_t)delta[1]*delta[1]);
        if (length) {
            int32_t unit[2];
            for (int k=0;k<2;++k) unit[k]=(int32_t)(((int64_t)delta[k]*4294967296LL/length)>>20);
            const int32_t along=(int32_t)(((int64_t)unit[0]*(d.aim[0]-old[0])+(int64_t)unit[1]*(d.aim[1]-old[1]))>>12);
            if (std::abs((int64_t)along)<length) {
                const int64_t px=(int64_t)old[0]-d.aim[0]+mulq(unit[0],along);
                const int64_t py=(int64_t)old[1]-d.aim[1]+mulq(unit[1],along);
                d.cachedCompletion=px*px+py*py<0x190000000LL; // max(3*2.5,20)^2 units
            }
        }
    }
    d.previousTargetCheck[0]=x;d.previousTargetCheck[1]=y;
    return d.cachedCompletion;
}

void Traffic::rejoin(Game& g,Vehicle& v,Driver& d) {
    d.rejoining=true;
    // A missing table disables the physical driving branch without fabricating vehicle-specific data.
    if (!drivingProps_.ok() || d.rejoinFailed) { d.lastFrame=g.frame; return; }
    if (!d.aimValid) {
        d.aimValid=computeAim(g,v,d);
        d.rejoinFailed=!d.aimValid;
    }
    if (!d.aimValid) { d.lastFrame=g.frame; return; }
    if (completedAim(g,v,d)) {
        int32_t distance;
        if (copyRoadPosition(g,v,d,distance)) {
            int32_t p[2],dir[2];d.spline.getPosAndDir(g.roads,p,dir);
            v.setToPhysics(false);
            v.placeOnRail(p[0],p[1],d.spline.z(),dir,d.speed);
            d.rejoining=d.aimValid=false;
        }
    } else {
        d.movementRequested=true;
        int32_t aim[3];std::copy(d.aim,d.aim+3,aim);
        avoidance_.queue(g,v,aim);
        d.controls=AIDriving::towards(v,drivingProps_,aim,(int32_t)d.speedValue<<12); // the vehicle's +0x955
        const DrivingData data(v,aim);
        d.recovery.update(v,drivingProps_,data,d.stuck,d.controls,v.headOnBump && !d.cop);
    }
    d.lastFrame=g.frame;
}

bool Traffic::driveAway(Game& g, Vehicle& v) {   // cVehicle::HandleReaction, reaction 3
    (void)g;
    auto it = drivers_.find(v.uid);
    if (it == drivers_.end()) return false;
    Driver& d = it->second;
    v.setToPhysics(true);
    d.flags = 0x221;   // HandleReaction: cWanderRoadsUnderPhysics(vehicle, 0x221, target)
    d.speedValue = 0x78;
    d.reacting = true;
    if (d.underPhysics) return true;
    d.underPhysics = true;
    d.following = false;
    d.rejoining = d.aimValid = d.rejoinFailed = false;   // its first subtask: cRejoinNetworkInVehicle
    return true;
}

bool Traffic::setWandering(Game& g, Vehicle& v, uint32_t flags, int32_t factor, int speed, const DrivingRecovery& recovery) {
    if (v.seatUser[0] <= 0) return false;   // +0x8E0 & 0x110: no driver
    v.setToPhysics(true);
    Driver d;
    d.cop = v.driverIsCop();
    d.lastFrame = g.frame;
    d.speedValue = (uint8_t)speed;
    d.underPhysics = true;
    d.dynamicAvoidance = flags & 1;
    d.factor = factor;
    d.flags = flags;
    d.recovery = recovery;
    d.recovery.newTask();
    drivers_[v.uid] = d;
    return true;
}

// Each target's radius is clamp(speed / 2, 0x2800, 0xA000) x factor, from the spline's target (SetRadius).
// Not ported: cWanderRoadsUnderPhysics::AddRejoin's pending rejoin (+0xF3): only Reset sets it, and nothing here
// calls Reset. GetNextNode's branch for a task target (+0x18, with the bit 17 clear): the port's wander has no
// target. The +0xF2 finish: GetNextNode never finds no node here. cAISpline::Extract: the rails start from the spline's
// position and direction. The helicopter radius limits (0x5000, 0x1400: ClassId 0x2C is cHeli's): no AI helicopters.
// iAITask::HandleDriveBy (+0x98): no drive-by.
void Traffic::wanderUnderPhysics(Game& g, Vehicle& v, Driver& d) {   // cWanderRoadsUnderPhysics::Process
    d.cop = v.playerDriving() || v.driverIsCop();   // +0xF4, read each frame: the player drives it, or a cop does
    if (!drivingProps_.ok()) { d.lastFrame = g.frame; return; }
    int32_t aim[3];
    if (!d.following) {   // the rejoin subtask
        if (!d.aimValid && !d.rejoinFailed) {
            d.aimValid = computeAim(g, v, d);
            d.rejoinFailed = !d.aimValid;
        }
        if (!d.aimValid) { d.lastFrame = g.frame; return; }
        int32_t distance;
        if (completedAim(g, v, d) && copyRoadPosition(g, v, d, distance)) {   // CopyInfoTo
            d.following = true;
            // the rejoin is over: no subtask, so this frame's AddGoto below starts the straight line
            d.lineActive = false;
        }
        else std::copy(d.aim, d.aim + 3, aim);
    }
    if (d.following) {
        // the target is the spline's T2; SetRadius(0x1000 x clamp(speed / 2, 2.5, 10)); WillComplete moves it on
        const int32_t half = v.speed() >> 1;
        const int32_t radius = (int32_t)(((int64_t)std::clamp(half, 0x2800, 0xA000) * d.factor) >> 12);
        bool shuffled = false;
        for (int guard = 0; guard < 4; ++guard) {
            AISpline::worldPos(g.roads, d.spline.target(2), v.uid & 255, aim);
            const int64_t dx = (int64_t)aim[0] - v.pos[0], dy = (int64_t)aim[1] - v.pos[1];
            if (dx * dx + dy * dy > (int64_t)radius * radius) break;
            d.spline.shuffleDownAtBaseRatio(g.roads, d.cop);
            shuffled = true;
        }
        aim[2] = 0;
        // Process runs its snap and AddGoto only when no subtask is present (sub == null): the straight line ends in
        // the frame its target is reached, and the next frame then takes the branch below.
        if (d.lineActive) {
            if (shuffled) d.lineActive = false;
        } else {
            // off screen ((+0x77 & 3) == 0) with a straight road ahead and no target: SetToPhysics(false) and a
            // cWanderRoads on rails from the spline (CreateWanderRoads), unseen
            if (!d.reacting && !v.playerDriving() && v.screenTimer != 0xFF && d.spline.journeyStraight(g.roads)) {
                int32_t p[2], dir[2];
                d.spline.getPosAndDir(g.roads, p, dir);
                v.setToPhysics(false);
                d.speed = 0;   // the new cWanderRoads' +0xE8
                v.placeOnRail(p[0], p[1], d.spline.z(), dir, d.speed);
                d.underPhysics = d.following = false;
                d.lastFrame = g.frame;
                return;
            }
            // cWanderRoadsUnderPhysics::AddGoto: a straight line to the spline's target; flags bit 29 when the journey
            // ahead is a straight line (cAISpline::IsJourneyStraightLine): no slowing for its target
            d.noSlowing = d.spline.journeyStraight(g.roads);
            d.lineActive = true;
        }
        if (!d.reacting) d.speedValue = (uint8_t)(roadSpeed(g, v, d) >> 12);   // +0x955 = GetRoadSpeed (flag bit 29 clear)
        bool left, right;
        d.spline.yokeIndicators(left, right);   // cAISpline::InaugerateYoke
        v.setIndicatorsFromYoke(left, right);
    }
    d.movementRequested = true;
    // cGotoTargetInVehicleStraightLine: avoiding (no slowing for the target) is its flags bit 29, or a dynamic way round
    // (the rejoin's own straight line always has it: cRejoinNetworkInVehicle::Process ORs 0x20000000)
    bool avoiding = d.following ? d.noSlowing : true;
    if (d.dynamicAvoidance) avoiding = ApplyDynamicAvoidance(g, v, aim) || avoiding;
    else avoidance_.queue(g, v, aim);
    d.controls = AIDriving::towards(v, drivingProps_, aim, (int32_t)d.speedValue << 12, nullptr, avoiding);
    const DrivingData data(v, aim);
    d.recovery.update(v, drivingProps_, data, d.stuck, d.controls, v.headOnBump && !d.cop);
    d.lastFrame = g.frame;
}

int Traffic::copSubType(const Game& g) {   // cPopulationManager::GetCopSubType
    switch (g.wanted.level()) {
    case 3: return Rand16Critical(100) < 21 ? 3 : 0;
    case 4: { const uint32_t r = Rand16Critical(100); return r < 31 ? 3 : r < 41 ? 2 : 0; }
    case 5: { const uint32_t r = Rand16Critical(100); return r < 41 ? 3 : r < 56 ? 2 : 0; }
    case 6: { const uint32_t r = Rand16Critical(100); return r < 41 ? 3 : r < 61 ? 2 : r > 70 ? 1 : 0; }
    default: return 0;
    }
}

int Traffic::copsVehicleId(const Game& g, int subtype, int limit) {   // cPopulationManager::GetCopsVehicleId
    if (limit == 1) return 0x25;   // the police boat
    if (g.wanted.level() >= 3 && !heliActive_ && !heliTimer_ && !(g.wanted.actualLevel() > 0 && g.wanted.starsLit() < 2)) {
        heliTimer_ = 60;
        if (Rand16Critical(100) <= 49) return 3;   // "Helictoper spawned in"
        return 0x12;
    }
    switch (subtype) {
    case 1: return 7;
    case 2: return 0x22;
    case 3: return 4;
    default: return 0x12;
    }
}

void Traffic::wantedModifier(const Game& g, int fields[20], const int current[20], int cap) const {
    // cPopulationManager::WantedModifier(stats, population, cap, true)
    const WantedManager& w = g.wanted;
    const int level = w.level();
    if (!level) return;
    const WantedTables& t = w.tables();
    const bool inCar = g.playerCar >= 0;
    bool copVehicle = false;   // the player drives a police vehicle
    if (inCar)
        for (int id : {0x12, 0x22, 4, 7, 3, 0x25}) copVehicle |= g.cars[g.playerCar].infoId == id;
    uint32_t cops = (uint32_t)(((uint64_t)((uint32_t)t.copMultiplierInCar[level] * (uint32_t)fields[10]) * 0xCCCCCCCDull) >> 35);
    cops = (uint32_t)(((uint64_t)(cops * 100u) * 0x51EB851Full) >> 37);   // the population manager's cop percentage (+0x43: 100)
    if (w.actualLevel() > 0 && w.starsLit() < 2)   // IsOnOneStarDimmedProbationary
        cops = (uint32_t)(((uint64_t)((uint32_t)t.probationaryHidePercent[level] * cops) * 0x51EB851Full) >> 37);
    if (copVehicle) ++cops;
    if (cops >= 21) {   // too many: everything scaled to twenty cops
        for (int i = 0; i < 20; ++i) fields[i] = (int)((uint32_t)(fields[i] * 20) / cops) & 0x7F;
        fields[10] = 20;
    } else fields[10] = (int)cops & 0x7F;
    int total = 0;
    for (int i = 0; i < 20; ++i) total += fields[i];
    const uint32_t half = (uint32_t)total >> 1;
    uint32_t shared = 0;
    int last = 1, excess = 0;
    for (int i = 0; i < 20; ++i) {
        const uint32_t v = (uint32_t)fields[i] * (uint32_t)cap;
        const uint32_t q = total ? v / (uint32_t)total : 0;
        if ((uint32_t)total > v && i != 10 && v) last = i;
        const uint32_t rounded = q + (v - q * (uint32_t)total >= half ? 1u : 0u);
        uint32_t target = rounded;
        if (i == 10) {   // never more cop cars than the level allows
            uint32_t most = (uint32_t)(inCar ? t.copMaxCarsInCar[level] : t.copMaxCarsOnFoot[level]) + (copVehicle ? 1 : 0);
            if (most >= 4) most = (most - 3) * (uint32_t)w.starsLit() / (uint32_t)std::max(1, w.actualLevel()) + 3;
            if (rounded > most) { excess = (int)(rounded - most); target = most; }
        }
        shared += rounded;
        fields[i] = std::max(0, (int)target - current[i]) & 0x7F;
    }
    if ((uint32_t)cap > shared) fields[last] = (fields[last] + (int)((uint32_t)cap - shared)) & 0x7F;
    if (excess) fields[1] = (fields[1] + excess) & 0x7F;   // the cops over the limit become civilians
}

// The vehicle part of cPopulationManager::Update when the vehicle schedule fired: the zone's profile through
// WantedModifier (ScaleForIndividualSettings' per-type percentages are all 100: no change), then from two stars on
// a cop (freeing a vehicle when full), otherwise a ped type rolled from the stats, generated if there is room (a
// cop frees one) (GenerateRandomVehicle).
void Traffic::generateRandom(Game& g, const ZoneInfo& z, bool room) {
    (void)room;
    if (!g.roads.ok()) return;
    if (heliTimer_) --heliTimer_;   // (the top of Update)
    int fields[20], current[20];
    std::copy(z.fields, z.fields + 20, fields);
    int population = g.carPopulationByType(current);
    wantedModifier(g, fields, current, maxCars);
    const WantedManager& w = g.wanted;
    if (w.level() >= 2 && !(w.actualLevel() > 0 && w.starsLit() < 2) && fields[10]) {
        if (population >= maxCars && !g.forceFreeVehicle()) return;
        generate(g, 10, z);
        return;
    }
    int total = 0;
    for (int v : fields) total += v;
    // (made even for a total of 0: Rand32Critical(0) advances the generator and returns its whole value, which no
    // field then takes; the compare is unsigned, SUBS / B.CC)
    uint32_t r = Rand32Critical((uint32_t)total);
    int type = -1;
    for (int i = 0; i < 20; ++i) {
        if (r < (uint32_t)fields[i]) { type = i; break; }
        r -= (uint32_t)fields[i];
    }
    if (tdbg()) printf("traffic: roll type %d (count %d max %d)\n", type, population, maxCars);
    if (type < 0) return;   // (type 20, a vehicle without a driver type, is not ported)
    if (population < maxCars) generate(g, type, z);
    else if (type == 10 && g.forceFreeVehicle()) generate(g, 10, z);
}
