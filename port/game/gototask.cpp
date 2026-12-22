// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "gototask.h"
#include "game.h"
#include "gpsroute.h"
#include <algorithm>
#include <cmath>

namespace {

constexpr uint32_t kNoDeceleration = 0x20000000, kNeverComplete = 0x40000000;
constexpr int32_t kVehicleAverageLength = 0x5000;   // VEHICLE_AVERAGE_LENGTH

int64_t sdiv(int64_t a, int64_t b) { return b ? a / b : 0; }   // (SDIV by 0 gives 0)
int32_t lsr12(int64_t v) { return (int32_t)(uint32_t)((uint64_t)v >> 12); }
uint32_t usqrt(uint64_t v) { return (uint32_t)std::sqrt((double)v); }

const Vehicle* carByUid(const Game& g, uint32_t uid) {
    if (uid) for (const Vehicle& c : g.cars) if (c.uid == uid) return &c;
    return nullptr;
}

// +0x77 bit 0 (the player), or GetDriverPedType == 0xA
bool playerOrCop(const Vehicle& v) { return v.playerDriving() || v.driverIsCop(); }

// cGotoTargetInVehicleStraightLine::Process over cWheeledVehicle::ComputeDrivingIK
class StraightLineTask final : public VehicleTask {
public:
    StraightLineTask(AITarget* target, uint32_t flags) : VehicleTask(flags), target_(target) {}
    void process(const TaskIn& in, TaskOut& out) override;
private:
    AITarget* target_;   // +0x18
};

void StraightLineTask::process(const TaskIn& in, TaskOut& out) {
    Game& g = in.game;
    Vehicle& v = in.vehicle;
    if (!target_->valid(g) || v.dead()) { out.finish(false); return; }   // +0x77 bit 2 clear (cEntity::SetDead)
    Vehicle::Controls& yoke = *out.yoke;
    const Vehicle* entity = target_->isEntity() ? carByUid(g, target_->entity()) : nullptr;
    // not reversing, and the target a vehicle (or the class 0x36 player, which no port's goto targets): never reverses
    bool noReverse = !in.car.recovery.active() && entity;
    if (noReverse) yoke.noReverse = true;
    // ComputeDrivingIK
    int32_t aim[3];
    target_->worldPos(g, &v, (int)(v.uid & 0xFF), aim);
    bool avoiding = (flags_ & kNoDeceleration) != 0;   // W27: yoke +0xA7
    if ((flags_ & 1) && ApplyDynamicAvoidance(g, v, aim, entity ? entity->uid : 0)) avoiding = true;
    if (target_->willComplete(g, v, (flags_ >> 12 & 1) != 0)) {   // at the target: on the brakes
        yoke.throttle = -0x1000;
        yoke.noReverse = true;
        if (in.mayFinish) out.finish(true);
        else out.done = false;
        return;
    }
    in.car.moved = true;
    std::copy(v.pos, v.pos + 3, in.car.before);
    out.done = false;
    const DrivingProps& props = g.traffic.drivingProps();
    if (!props.ok()) return;   // the setup's table is missing: no driving at all (nothing stands in for it)
    yoke.steerDirect = true;   // +0xA2
    const int32_t* motion = entity ? entity->vel : nullptr;
    const DrivingData data(v, aim, motion);
    if (in.car.recovery.update(v, props, data, in.car.stuck.stuck, yoke, v.headOnBump && !v.driverIsCop())) return;
    yoke = AIDriving::towards(v, props, aim, in.speed << 12, motion, avoiding);
    if (noReverse) yoke.noReverse = true;
}

// cAggressiveDriving with neither of the flags for a course of action round the target: DetermineCourseOfAction gives
// +0x42 = 8 and +0x47 = 0, which nothing else then reads, and UpdateTarget copies the target every frame (so what the
// straight line samples in its own copy starts again each frame).
class AggressiveTask final : public VehicleTask {
public:
    AggressiveTask(AITarget* target, uint32_t flags) : VehicleTask(flags), target_(target) {}
    void process(const TaskIn& in, TaskOut& out) override {
        if (!target_->valid(in.game)) { out.finish(false); return; }
        if (sub_) {
            own_ = *target_;
            TaskIn sub = in;
            sub.mayFinish = false;
            processSubTask(sub, out);
            handleStdTaskRequests(sub, out);
        } else {
            addStraightLine(in, &own_, flags_);
            own_ = *target_;
        }
        out.done = false;
    }
private:
    AITarget* target_;   // +0x18
    AITarget own_;       // +0x20
};

// cRejoinNetworkInVehicle
class RejoinTask final : public VehicleTask {
public:
    RejoinTask(Game& g, const Vehicle& v, uint32_t flags) : VehicleTask(flags) {
        failed_ = !computeAimPoint(g, v);
    }
    void process(const TaskIn& in, TaskOut& out) override {
        if (done_) { out.finish(true); return; }
        if (!sub_) {
            if (failed_) { out.finish(false); return; }
            addStraightLine(in, &aim_, (flags_ & 0x9FFFFFFF) | kNoDeceleration);
            out.done = false;
            return;
        }
        TaskIn sub = in;
        if (failed_) sub.end = true;
        processSubTask(sub, out);
        const bool finished = out.done;
        handleStdTaskRequests(sub, out);
        if (!finished || failed_) return;
        if (aim_.willComplete(in.game, in.vehicle, (flags_ >> 12 & 1) != 0)) done_ = true;
        else computeAimPoint(in.game, in.vehicle);
    }
private:
    bool computeAimPoint(Game& g, const Vehicle& v) {   // ComputeAimPoint(.., flag bit 5, .., true, flags)
        AISpline spline;
        int32_t distance;
        CopyInfoTo(g, spline, v, nullptr, flags_, distance);
        if (distance == -0x1000) return false;
        const int32_t ahead = lsr12((int64_t)distance * 0x2BF4);
        spline.inc(g.roads, ahead < 0x32000 ? ahead : 0x32000, playerOrCop(v), true);
        int32_t pos[2], dir[2];
        spline.getPosAndDir(g.roads, pos, dir);
        int32_t stop;
        bool deadEnd = false;
        const bool hold = spline.tooSlowForHoldingPattern(g.roads, g.frame, stop, deadEnd);
        if (!(flags_ & 0x20) && hold) aim_.set(v.pos);   // (and yoke +0x95, which no wheeled vehicle reads)
        else aim_.set2d(pos, 0x2800);
        return true;
    }
    AITarget aim_;         // +0x18
    bool done_ = false;    // +0x38
    bool failed_ = false;  // +0x39
};

// cGotoTargetInVehicle
class GotoTask final : public VehicleTask {
public:
    GotoTask(AITarget* target, int32_t distance, int16_t factor, uint32_t flags)
        : VehicleTask(flags), target_(target), distance_(distance), factor_(factor) {}
    void process(const TaskIn& in, TaskOut& out) override {
        Game& g = in.game;
        const Vehicle& v = in.vehicle;
        if (v.dead() || !target_->valid(g)) { out.finish(false); return; }
        if (!(flags_ & kNeverComplete) && target_->willComplete(g, v, (flags_ >> 12 & 1) != 0)) { out.finish(true); return; }
        const bool good = isGoodForStraightLine(g, v);
        const uint8_t want = good ? 2 : 1;
        if (sub_) {
            TaskIn sub = in;
            if (want != state_) sub.end = true;
            processSubTask(sub, out);
            handleStdTaskRequests(sub, out);
            if (sub_) { out.done = false; return; }
        }
        state_ = want;
        if (!good) sub_ = std::make_unique<OnNetworkTask>(target_, flags_ | kNeverComplete, factor_);
        else if (target_->isEntity() && carByUid(g, target_->entity()))
            sub_ = std::make_unique<AggressiveTask>(target_, flags_ | kNeverComplete);   // (class 0x2D: a car is not 0x2C)
        else addStraightLine(in, target_, flags_);
        out.done = false;
    }
private:
    bool isGoodForStraightLine(const Game& g, const Vehicle& v) const {
        int32_t aim[3];
        target_->worldPos(g, &v, (int)(v.uid & 0xFF), aim);
        int32_t reach = distance_;
        if (!reach) return false;
        if (target_->isEntity())
            if (const Vehicle* t = carByUid(g, target_->entity())) {   // close to parallel: twice as far
                int32_t along = (v.fwd[0] * t->fwd[0] + v.fwd[1] * t->fwd[1] + v.fwd[2] * t->fwd[2]) >> 12;
                if (along < 0) along = -along;
                if ((uint32_t)along > 0xB50) reach = (int32_t)((uint32_t)reach << 1);
            }
        // once on the straight line it holds on further: 1.5 times (10 times with +0x948 bit 27 or
        // IsFakedForPursuitPurposes, +0x9A4, which no port's car sets)
        if (state_ == 2) reach = lsr12((int64_t)reach * 0x1800);
        const int64_t dx = (int32_t)((uint32_t)aim[0] - (uint32_t)v.pos[0]), dy = (int32_t)((uint32_t)aim[1] - (uint32_t)v.pos[1]),
                      dz = (int32_t)((uint32_t)aim[2] - (uint32_t)v.pos[2]);
        return dy * dy + dx * dx + dz * dz < (int64_t)reach * reach;
    }
    AITarget* target_;   // +0x18
    int32_t distance_;   // +0x20
    int16_t factor_;     // +0x24
    uint8_t state_ = 0;  // +0x26
};

struct RejoinCache { uint32_t uid = 0, frame = 0; int a = -1, b = -1; int32_t ratio = 0; } gRejoinCache;   // qword_105ADC0

}   // namespace

void ResetRejoinCache() { gRejoinCache = RejoinCache{}; }

void VehicleTask::processSubTask(const TaskIn& in, TaskOut& out) {
    TaskIn sub = in;
    sub.mayFinish = !(sub_->flags() & kNeverComplete);   // (sTaskIn(in, task): +0x23 is set, then cleared for bit 30)
    sub_->process(sub, out);
}

void VehicleTask::handleStdTaskRequests(const TaskIn& in, TaskOut& out) {
    if (out.remove || in.end) sub_.reset();
    out.remove = out.done = false;
}

void VehicleTask::addStraightLine(const TaskIn& in, AITarget* target, uint32_t flags) {
    in.car.recovery.newTask();   // its reversing fields start at zero; the vehicle's counts stay
    sub_ = std::make_unique<StraightLineTask>(target, flags);
}

bool CopyInfoTo(Game& g, AISpline& spline, const Vehicle& v, NodeProvider* provider, uint32_t flags, int32_t& distance) {
    const RoadNetwork& rn = g.roads;
    int a, b;
    int32_t ratio;
    if (g.frame <= gRejoinCache.frame + 10 && gRejoinCache.uid == v.uid) {
        a = gRejoinCache.a;
        b = gRejoinCache.b;
        ratio = gRejoinCache.ratio;
    } else {
        const Gps::Constraints c{0, (flags >> 17 & 1) != 0};   // Reset(0): +0 is 0, any network
        const int32_t dir[3] = {v.fwd[0], v.fwd[1], v.fwd[2]};
        Gps::ClosestNode n;
        if (!Gps::GetClosestNode(g, v.pos, n, dir, nullptr, false, c) &&
            !Gps::GetClosestNode(g, v.pos, n, nullptr, nullptr, false, c) &&
            !Gps::GetClosestNode(g, v.pos, n, nullptr, nullptr, true, c)) {
            distance = -0x1000;
            return false;
        }
        a = n.a;
        b = n.b;
        ratio = n.t;
    }
    int32_t pa[3], pb[3];
    rn.pos(a, pa);
    rn.pos(b, pb);
    const int64_t along = (int64_t)v.fwd[0] * (pb[0] - pa[0]) + (int64_t)v.fwd[1] * (pb[1] - pa[1]) +
                          (int64_t)v.fwd[2] * (pb[2] - pa[2]);
    spline.set(rn, a, b, (int16_t)ratio, along < 0 ? 5 : 0, 6, playerOrCop(v), (int)(v.uid & 0xFF), provider);
    gRejoinCache = RejoinCache{v.uid, g.frame, a, b, ratio};
    distance = spline.project(rn, v.pos);   // cAISpline::SetRatio
    return true;
}

int GetClosestWayPoint(const int32_t w[7][3], const int32_t p[3], int& last, const int32_t* avoid) {
    int64_t limit = 0;
    if (avoid) {
        const int64_t dx = (int32_t)((uint32_t)avoid[0] - (uint32_t)p[0]), dy = (int32_t)((uint32_t)avoid[1] - (uint32_t)p[1]),
                      dz = (int32_t)((uint32_t)avoid[2] - (uint32_t)p[2]);
        limit = dy * dy + dx * dx + dz * dz;
    }
    int64_t best = 0x3D09000000000LL;
    int found = -1;
    for (int i = 0; i < 7; ++i) {
        last = i;
        const int64_t dx = (int32_t)((uint32_t)p[0] - (uint32_t)w[i][0]), dy = (int32_t)((uint32_t)p[1] - (uint32_t)w[i][1]),
                      dz = (int32_t)((uint32_t)p[2] - (uint32_t)w[i][2]);
        const int64_t d = dy * dy + dx * dx + dz * dz;
        if (d >= best) continue;
        if (avoid) {
            const int64_t ax = (int32_t)((uint32_t)avoid[0] - (uint32_t)w[i][0]), ay = (int32_t)((uint32_t)avoid[1] - (uint32_t)w[i][1]),
                          az = (int32_t)((uint32_t)avoid[2] - (uint32_t)w[i][2]);
            if (ay * ay + ax * ax + az * az >= limit) continue;
        }
        best = d;
        found = i;
    }
    return found;
}

bool HandleFarDistance(const int32_t w[7][3], int32_t target[3], const int32_t from[3]) {
    const int64_t dx = (int32_t)((uint32_t)target[0] - (uint32_t)from[0]), dy = (int32_t)((uint32_t)target[1] - (uint32_t)from[1]),
                  dz = (int32_t)((uint32_t)target[2] - (uint32_t)from[2]);
    if (dy * dy + dx * dx + dz * dz < 0x89544000001LL) return false;
    int last = 0;
    const int nearest = GetClosestWayPoint(w, target, last, nullptr);   // (inlined in the original, W21)
    int at = GetClosestWayPoint(w, from, last, target);
    if (at == -1) at = nearest;
    int gap = nearest - at;
    if (!gap) return false;
    if (gap < 0) gap += last;
    if (gap < last / 2) at = at + 1 >= last ? 0 : at + 1;
    else at = (at == 0 ? last : at) - 1;
    std::copy(w[at], w[at] + 3, target);
    return true;
}

bool ToLinkSpace(const RoadNetwork& rn, const LinkTarget& t, const int32_t p[3], int16_t& ratio, int& lane, int& lanes) {
    int32_t a[2], b[2];
    rn.pos2d(t.a, a);
    rn.pos2d(t.b, b);
    const int32_t dx = b[0] - a[0], dy = b[1] - a[1];
    const int64_t len = (int32_t)usqrt((uint64_t)((int64_t)dy * dy + (int64_t)dx * dx));
    const int32_t rx = p[0] - a[0], ry = p[1] - a[1];
    const int64_t qx = sdiv((int64_t)dx << 32, len), qy = sdiv((int64_t)dy << 32, len);
    const int32_t ux = (int32_t)(uint32_t)((uint64_t)qx >> 20), uy = (int32_t)(qy >> 20);
    const int64_t along = (int64_t)ux * rx + (int64_t)uy * ry;
    ratio = (int16_t)(uint16_t)((uint64_t)sdiv((int64_t)((uint64_t)along << 20 & 0xFFFFFFFF00000000ULL), len) >> 20);
    const RoadMeta m = rn.meta(t.metaB ? t.b : t.a);
    const int32_t side = lsr12((int64_t)(-uy) * rx + (int64_t)ux * ry);
    const int32_t across = m.width ? side / m.width : 0;
    int64_t scaled = ((int64_t)across + 0x1000) * m.lanes;
    if (scaled < 0) ++scaled;
    lane = (int32_t)(uint32_t)((uint64_t)scaled >> 13);
    lanes = m.lanes;
    return lane >= 0 && lane < lanes && (uint16_t)ratio <= 0x1000;
}

// ---- cGotoTargetInVehicleOnNetwork --------------------------------------------------------------------------------
int32_t OnNetworkTask::linkRadius() const { return lsr12((int64_t)kVehicleAverageLength * factor_); }

void OnNetworkTask::setLinkTarget() {   // the shuffled T2 (its sampling state starts again), SetRadius
    link_.setLinkTarget(spline_.target(2));
    link_.setRadius(linkRadius());
}

void OnNetworkTask::addGoto(const TaskIn& in) {
    uint32_t flags = flags_;
    if (state_ == 1 && spline_.journeyStraight(in.game.roads)) flags |= kNoDeceleration;
    addStraightLine(in, &link_, flags & ~kNeverComplete);
}

void OnNetworkTask::process(const TaskIn& in, TaskOut& out) {
    Game& g = in.game;
    Vehicle& v = in.vehicle;
    const RoadNetwork& rn = g.roads;
    game_ = &g;
    if (v.hardHit) hit_ = true;   // OnCollision: more than 400 in cPhysical +0x110 starts it rejoining
    if ((state_ == 3 || state_ == 4) && !(flags_ & kNeverComplete)) { out.finish(true); return; }
    if (!target_->valid(g)) { out.finish(false); return; }
    network_ = 2;   // (+0x64 bit 1 clear: land)
    if (target_->willComplete(g, v, (flags_ >> 12 & 1) != 0) && !(flags_ & kNeverComplete)) { out.finish(true); return; }
    cop_ = v.keep || v.driverIsCop();   // cEntity +0x38 (a script holds the car), or GetDriverPedType == 0xA
    const auto end = [&] {
        hit_ = false;
        bool left, right;
        spline_.yokeIndicators(left, right);   // InaugerateYoke
        v.setIndicatorsFromYoke(left, right);
        out.done = false;
    };
    if (!sub_) {
        switch (state_) {
        case 0:
            sub_ = std::make_unique<RejoinTask>(g, v, flags_ & ~kNeverComplete);   // AddRejoin
            break;
        case 1:
            if (link_.willComplete(g, v, (flags_ >> 12 & 1) != 0)) {
                spline_.shuffleDownAtBaseRatio(rn, playerOrCop(v));
                setLinkTarget();
                if (state_ == 2) {   // GetNextNode found the last link: the target's place on it
                    LinkTarget& t2 = spline_.target2();
                    int16_t ratio = 0;
                    if (target_->isEntity()) {
                        if (const Vehicle* t = carByUid(g, target_->entity())) spline_.project(rn, t->pos);   // SetRatio
                        ratio = spline_.param();
                    } else {
                        int32_t p[3];
                        target_->worldPos(g, nullptr, -1, p);
                        int lane, lanes;
                        ToLinkSpace(rn, t2, p, ratio, lane, lanes);
                        ratio = ratio < 0x1000 ? ratio : (int16_t)0x1000;
                        if (ratio < 0) ratio = 0;
                    }
                    AISpline::setLink(rn, t2, t2.a, t2.b, ratio, t2.lane, true);
                    setLinkTarget();
                }
            }
            addGoto(in);
            break;
        case 2:
        case 4:
            addGoto(in);
            break;
        case 3:
            if (!wait_) wait_ = 0xF0;
            else if (!--wait_) {   // has the target left the link? then find a way again
                int32_t p[3];
                target_->worldPos(g, nullptr, -1, p);
                const Gps::Constraints c{network_, (flags_ >> 17 & 1) != 0};
                Gps::ClosestNode n;
                if (!Gps::GetClosestNode(g, p, n, nullptr, nullptr, false, c))
                    Gps::GetClosestNode(g, p, n, nullptr, nullptr, true, c);
                const LinkTarget& t2 = spline_.target(2);
                if (n.b == t2.b && n.a == t2.a) wait_ = 0xF0;
                else state_ = 0;
            }
            break;
        default:
            break;
        }
        if (!sub_) { end(); return; }
    }
    TaskIn sub = in;
    const uint8_t entered = state_;
    if ((state_ == 1 || state_ == 2) && hit_) {
        state_ = 0;
        sub.end = true;
    }
    processSubTask(sub, out);
    if (out.done) {
        if (out.success) {
            if (state_ == 2) state_ = 3;
            else if (entered == 0) {   // rejoined: the spline from where it is, on with the road
                int32_t distance;
                CopyInfoTo(g, spline_, v, this, flags_, distance);
                setLinkTarget();
                state_ = 1;
                handleStdTaskRequests(sub, out);
                if (!sub_) addGoto(in);
                end();
                return;
            }
        } else state_ = entered == 0 ? 4 : 0;
    }
    handleStdTaskRequests(sub, out);
    end();
}

int OnNetworkTask::nextNode(int a, int b, int* lane, int metaNode) {
    Game& g = *game_;
    const RoadNetwork& rn = g.roads;
    int32_t t[3];
    target_->worldPos(g, nullptr, -1, t);
    bool far = false;
    if (!recursing_ && g.traffic.drivingProps().wayPointsLoaded()) {
        int32_t from[3];
        rn.pos(a, from);
        far = HandleFarDistance(g.traffic.drivingProps().wayPoints(), t, from);
    }
    const bool restricted = (flags_ >> 17 & 1) != 0;
    const Gps::Constraints c{network_, restricted};
    Gps::ClosestNode n;
    if (!Gps::GetClosestNode(g, t, n, nullptr, nullptr, false, c) && !Gps::GetClosestNode(g, t, n, nullptr, nullptr, true, c)) {
        // (the original goes on with what is on its stack; with no road anywhere there is no way there)
        state_ = 4;
        return a;
    }
    LinkTarget closest;
    AISpline::setLink(rn, closest, n.a, n.b, 0, 0, false);
    int goal = n.a, other = n.b;
    if (rn.meta(closest.metaB ? n.b : n.a).flag5) {   // a two-way link: the end the target's side leads to
        int32_t pa[3], pb[3];
        rn.pos(n.a, pa);
        rn.pos(n.b, pb);
        int32_t u[3] = {pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]};
        Gps::Normalise3(u);
        const int32_t side = lsr12((int64_t)u[1] * (int32_t)((uint32_t)t[0] - (uint32_t)pa[0]) +
                                   (int64_t)-u[0] * (int32_t)((uint32_t)t[1] - (uint32_t)pa[1]));
        goal = side > 0 ? n.a : n.b;
        other = side > 0 ? n.b : n.a;
    }
    if (b == other && a == goal) {   // on the target's link
        if (!far) state_ = 2;
        int cur = n.b;
        AISpline::randomNode(rn, cur, n.a, lane, metaNode, cop_, restricted);
        return cur;
    }
    if (b == goal) return other;
    int attempts = 0, next = -1;
    if (Gps::NetworkAStarHelper(rn, b, goal, cop_, attempts, flags_, next)) return next;
    if (attempts == 2) {   // out of nodes three times: towards a point half way, when that is over 100 units off
        const int from = a >= 0 ? a : b;
        if (from < 0) { state_ = 4; return a; }
        int32_t p[3];
        rn.pos(from, p);
        const int64_t dx = (int32_t)((uint32_t)t[0] - (uint32_t)p[0]), dy = (int32_t)((uint32_t)t[1] - (uint32_t)p[1]),
                      dz = (int32_t)((uint32_t)t[2] - (uint32_t)p[2]);
        if (dy * dy + dx * dx + dz * dz >= 0x9C40000001LL) {
            AITarget halfWay;
            const int32_t mid[3] = {(p[0] + t[0]) >> 1, (p[1] + t[1]) >> 1, (p[2] + t[2]) >> 1};
            halfWay.set(mid);
            AITarget* saved = target_;
            target_ = &halfWay;
            recursing_ = true;
            next = nextNode(a, b, lane, metaNode);
            recursing_ = false;
            target_ = saved;
        }
    }
    if (next >= 0) return next;
    state_ = 4;
    return a;
}

// ---- Vehicle::SetGoTo ---------------------------------------------------------------------------------------------
void VehicleGoTo::apply(uint32_t flags, bool keepGoing, bool sensible, int32_t distance, int32_t factor) {   // ApplySensibleGoto
    const uint32_t f = flags | (keepGoing ? kNeverComplete : 0);
    if (sensible) task_ = std::make_unique<GotoTask>(target_.get(), distance, (int16_t)factor, f);
    else if (target_->isEntity()) task_ = std::make_unique<AggressiveTask>(target_.get(), f);
    else {
        car_.recovery.newTask();
        task_ = std::make_unique<StraightLineTask>(target_.get(), f);
    }
}

void VehicleGoTo::setGoTo(const int32_t point[3], uint32_t flags, bool keepGoing, bool sensible, int32_t distance, int32_t factor) {
    task_.reset();
    target_ = std::make_unique<AITarget>();
    target_->set(point);
    apply(flags, keepGoing, sensible, distance, factor);
}

void VehicleGoTo::setGoToEntity(uint32_t uid, uint32_t flags, bool keepGoing, bool sensible, int32_t distance, int32_t factor,
                                const int32_t* offset) {
    task_.reset();
    target_ = std::make_unique<AITarget>();
    if (offset) target_->setEntity(uid, offset);
    else target_->setEntity(uid);
    apply(flags, keepGoing, sensible, distance, factor);
}

void VehicleGoTo::clear() { task_.reset(); }

bool VehicleGoTo::process(Game& g, Vehicle& v, int speed, Vehicle::Controls& yoke) {
    yoke = Vehicle::Controls{};
    // the process manager's stuck record for last frame's movement (cEntity +0x70 bit 3)
    car_.stuck.update(v, car_.moved, car_.before);
    car_.moved = false;
    if (!task_) return true;
    TaskIn in{g, v, car_, speed};
    in.mayFinish = !(task_->flags() & kNeverComplete);
    TaskOut out{&yoke};
    task_->process(in, out);
    if (!out.remove) return false;
    task_.reset();
    return true;
}
