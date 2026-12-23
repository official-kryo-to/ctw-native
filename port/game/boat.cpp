// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "boat.h"
#include "vehicle.h"
#include "lookups.h"
#include "gfx/assets.h"
#include "gfx/model.h"
#include "world/collision.h"
#include "random.h"
#include <glad/gl.h>
#include <algorithm>
#include <cmath>
#include <cstring>

static int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }
static inline int32_t mulq(int64_t a, int64_t b) { return (int32_t)((a * b) >> 12); }
static inline int64_t isqrt(int64_t v) { return v <= 0 ? 0 : (int64_t)std::sqrt((double)v); }
static int16_t atan2q(int32_t y, int32_t x) { return (int16_t)std::clamp((int)(atan2f((float)y, (float)x) * 10430.f), -0x8000, 0x7FFF); }

static const int32_t kGravityZ = -0x1D000;   // GravityVector (cPhysical static init), as vehicle.cpp

// The binary's fixed-point products: a 64-bit product, shifted right 12, its low word kept.
static inline int32_t lo12(int64_t p) { return (int32_t)((uint64_t)p >> 12); }
static inline int32_t neg32(int32_t v) { return (int32_t)(0u - (uint32_t)v); }
static inline int64_t smulh(int64_t a, int64_t b) { return (int64_t)(((__int128)a * b) >> 64); }
// A speed (Q12 units a second) in mph (Q12), as GetSteeringLockForCurrentSpeed and HandleFreeze compute it: km/h by
// * 0x3999 << 20 with the low word cleared, then / 1.609 by the high word of * 0x04F8EE0D84C734C1, shifted 7 (with the
// sign bit added back) and 20 more. HandleFreeze's shift by 7 is logical, the steering lock's arithmetic.
static uint64_t mphOf(int32_t speed, bool arithmetic) {
    const int64_t kmh = (int64_t)(((uint64_t)(int64_t)speed * 0x399900000ULL) & 0xFFFFFFFF00000000ULL);
    const int64_t h = smulh(kmh, 0x04F8EE0D84C734C1LL);
    const int64_t q = (arithmetic ? (h >> 7) : (int64_t)((uint64_t)h >> 7)) + (int64_t)((uint64_t)h >> 63);
    return (uint64_t)q >> 20;
}

// cBoat::SetPropertiesFromVehicleInfo: resource 1994, 0x138-byte record. The boat fields overlay the wheeled-car
// byte positions (a union by vehicle type); the offsets come from the cVehicleInfo::Boat* accessors.
void Boat::setPropertiesFromVehicleInfo(const VehicleInfo& info) {
    // cSimpleMover::SetCollisionPrimitiveBox((width, length, height) * 2): it halves, so the half extents are the raw
    // width/length/height.
    hx = info.s16(0x28);
    hy = info.s16(0x2A);
    hz = info.s16(0x2C);
    mass_ = info.s32(0x50);
    // centre of gravity (record +0x2E/+0x30/+0x32) and the collision-box centre (0, 0, height).
    cgLocal_[0] = info.s16(0x2E); cgLocal_[1] = info.s16(0x30); cgLocal_[2] = info.s16(0x32);
    collOffset_[0] = 0; collOffset_[1] = 0; collOffset_[2] = info.s16(0x2C);
    springStiffness_ = info.s16(0x34);   // cVehicleInfo::BoatSpringStiffness
    springDamp_ = info.s16(0x36);        // cVehicleInfo::BoatSpringDamp
    frontLong_ = info.s16(0x40);         // cVehicleInfo::BoatFrontLong
    frontLat_ = info.s16(0x42);          // cVehicleInfo::BoatFrontLat
    backLong_ = info.s16(0x44);          // cVehicleInfo::BoatBackLong
    backLat_ = info.s16(0x46);           // cVehicleInfo::BoatBackLat
    propellerForce_ = info.s32(0x58);    // cVehicleInfo::BoatPropellerForce
    engine_.maxRpm = info.s32(0x70);
    engine_.timeToMaxRpm = info.s32(0x6C);   // cVehicleInfo::BoatTimeToGetToMaxRPM
    drag_ = info.s16(0x3E);              // cVehicleInfo::BoatDrag
    // the steering lock, its rate and its shrink per mph: degrees to radians, value * 0x3244 / (180 * 4096) (the
    // binary divides by multiplying with 0x2D82D82D82D82D83 and shifting 17: the same truncating division)
    steerLock_ = (int32_t)((int64_t)info.s32(0x60) * 0x3244 / 737280);
    steerRate_ = (int32_t)((int64_t)info.s32(0x64) * 0x3244 / 737280);
    steerReduce_ = (int32_t)((int64_t)info.s32(0x68) * 0x3244 / 737280);
    hbFrontLong_ = info.s16(0x38);       // cVehicleInfo::BoatHandBrakeFrontLong
    hbFrontLat_ = info.s32(0x54);        // cVehicleInfo::BoatHandBrakeFrontLat
    hbBackLong_ = info.s32(0x5C);        // cVehicleInfo::BoatHandBrakeBackLong
    hbBackLat_ = info.s16(0x48);         // cVehicleInfo::BoatHandBrakeBackLat
    // Not ported: +0xA20/+0xA24 (record +0x3A/+0x3C; no cBoat routine reads them), the hull-sway coefficients
    // +0xA54..+0xA68 (record +0x74..+0x88, read by cBoat::UpdateSuspension, the model sway: cosmetic card) and
    // cVehicle +0x944 |= 6 for ids 0x24, 0x27, 0x2C, 0x63 and 0xB (bits the port's Boat does not model).

    // cPhysical::LockPhysicalProperites: inverse mass and the box inverse inertia (mass/6; boats, unlike bikes, with
    // no x2). Same arithmetic as Vehicle::init.
    invMass_ = mass_ ? (int32_t)((0x100000000000LL / mass_) >> 20) : 0;
    const int64_t m12 = ((int64_t)mass_ << 32) / 0x6000 >> 20;
    const int32_t xx = (int32_t)(((int64_t)(hx * 2) * (hx * 2)) >> 12), yy = (int32_t)(((int64_t)(hy * 2) * (hy * 2)) >> 12),
                  zz = (int32_t)(((int64_t)(hz * 2) * (hz * 2)) >> 12);
    const int64_t ix = ((yy + zz) * m12) >> 12, iy = ((xx + zz) * m12) >> 12, iz = ((xx + yy) * m12) >> 12;
    invInertia_[0] = ix ? (int32_t)((0x100000000000LL / ix) >> 20) : 0;
    invInertia_[1] = iy ? (int32_t)((0x100000000000LL / iy) >> 20) : 0;
    invInertia_[2] = iz ? (int32_t)((0x100000000000LL / iz) >> 20) : 0;
    for (int i = 0; i < 3; ++i) if (invInertia_[i] > 0x2000) invInertia_[i] = 0x1FD7;

    // cPhysical::CalcSpheres (spheres of radius hx along the length), as Vehicle::init. Unused by the open-water
    // float, kept for parity with the shared base.
    const int32_t r = std::max(hx, 0x800);
    sphereR_ = r;
    const int32_t den = (int32_t)(((uint64_t)(uint32_t)r * 0x1A6700000ULL) >> 32);
    const int32_t cnt = den ? (int32_t)(((int64_t)r * -0x599 + (int64_t)hy * 0x2000) / den) : 0;
    sphereCount_ = std::clamp((cnt + 0x1000) >> 12, 2, 6);
    sphereStep_[0] = 0; sphereStep_[1] = (int32_t)((r - hy) - (hy - r)) / (sphereCount_ - 1); sphereStep_[2] = 0;
    sphereFirst_[0] = collOffset_[0];
    sphereFirst_[1] = hy - r + collOffset_[1];
    sphereFirst_[2] = r;
    // the propeller at the stern: {0, -length, -1.0} (+0xA38..+0xA40); CalcForces and the in-water test use z -0.1
    propLocal_[0] = 0;
    propLocal_[1] = -hy;
}

void Boat::init(const VehicleInfo& info, int id, const int32_t p[3], int16_t h) {
    infoId = id;
    setPropertiesFromVehicleInfo(info);
    placeUpright(p, h);
    physics_ = false;
    simple_ = false;
    // cBoat::cBoat: SetInWater(true), the engine {0, max, time, gear 1}, the just-placed flag +0xA84 set (Boat::init
    // places through placeUpright, not cBoat::SetPos/SetHeading, which clear and set it)
    inWater = true;
    justPlaced_ = true;
    // cVehicle::SetPropertiesFromVehicleInfo's seats and doors (the same record fields Vehicle::init reads)
    type_ = info.type();
    numSeats_ = info.s32(0x10C);
    infoFlags8e_ = (uint16_t)info.s16(0x8E);
    for (int i = 0; i < 4; ++i) {
        doorOff_[i][0] = info.s32(0x98 + i * 8); doorOff_[i][1] = info.s32(0x9C + i * 8);
        for (int k = 0; k < 3; ++k) seatOff_[i][k] = info.s32(0xDC + i * 12 + k * 4);
    }
}

// cVehicle::GetDoorSpawnPointLocalPosition: the door's offset plus the spawn offset by side (forward of it too unless
// the vehicle is open-topped). A boat's door inside 1.5 of its hull side moves out to 1.5 beyond the side.
void Boat::doorSpawnPoint(int seat, int32_t o[3]) const {
    seat &= 3;
    o[0] = doorOff_[seat][0] + TheGameplayTables().spawnOffset[seat & 1][0];
    o[1] = doorOff_[seat][1] + (!openTop() ? TheGameplayTables().spawnOffset[seat & 1][1] : 0);
    const int32_t side = hx + 0x1800;
    if ((o[0] < 0 ? -o[0] : o[0]) < side) o[0] = o[0] < 0 ? -0x1800 - hx : side;
    o[2] = 0;
}

int16_t Boat::heading() const { return (int16_t)-atan2q(-fwd[0], fwd[1]); }

// cBoat::GetGroundForBoat over the port's flat water surface: the water Z under a world point (-2.5 lake / -7.5 sea);
// false when the point is over solid land (the boat is grounded, no buoyancy there).
bool Boat::waterSurfaceZ(Collision* col, const int32_t worldPos[3], int32_t& surfaceZ) const {
    if (!col || !col->ok()) { surfaceZ = (int32_t)0xFFFF8800; return true; }   // default sea, -7.5
    const Collision::Ground g = col->ground(worldPos[0] / 4096.f, worldPos[1] / 4096.f, worldPos[2] / 4096.f);
    if (g.surface != 2) return false;
    surfaceZ = (int32_t)std::lround(g.z * 4096.f);
    return true;
}

// cBoat::IsBoatInWater: true when the hull box straddles the water, i.e. a box corner lies below the water surface
// and the water is at or above the ground beneath the boat.
bool Boat::isBoatInWater(int32_t& waterZ, Collision* col) const {
    if (!col || !col->ok()) { waterZ = (int32_t)0xFFFF8800; }
    else {
        const Collision::Ground g = col->ground(pos[0] / 4096.f, pos[1] / 4096.f, pos[2] / 4096.f);
        waterZ = g.lake ? (int32_t)0xFFFFD800 : (int32_t)0xFFFF8800;
        const int32_t groundZ = (int32_t)std::lround(g.z * 4096.f);
        if (g.surface != 2 && waterZ < groundZ) return false;   // solid ground stands above the water here
    }
    int32_t v[8][3];
    bboxVerts(v);
    for (int i = 0; i < 8; ++i)
        if (v[i][2] < waterZ) return true;
    return false;
}

void Boat::worldPosition(const int32_t l[3], int32_t o[3]) const {   // cPhysical::GetWorldPosition
    for (int k = 0; k < 3; ++k)
        o[k] = pos[k] + (int32_t)(((int64_t)l[0] * right[k] + (int64_t)l[1] * fwd[k] + (int64_t)l[2] * up[k]) >> 12);
}

void Boat::transformNormal(const int32_t l[3], int32_t o[3]) const {   // TransformNormals(v, v, 1, entity matrix)
    for (int k = 0; k < 3; ++k)
        o[k] = (int32_t)(((int64_t)l[0] * right[k] + (int64_t)l[1] * fwd[k] + (int64_t)l[2] * up[k]) >> 12);
}

// The rudder as a local direction: +0xA34 (radians) * 0x028BE630, >> 8, then the low word >> 16 is the 16-bit angle;
// {fastsin(-angle), fastsin(angle + 0x4000), 0}.
void Boat::propellerDirectionLocal(int32_t o[3]) const {
    const int32_t a = (int32_t)(uint32_t)((uint64_t)((int64_t)steer_ * 0x028BE630) >> 8) >> 16;
    o[0] = fastsin(neg32(a));
    o[1] = fastsin(a + 0x4000);
    o[2] = 0;
}

void Boat::worldPropellerDirection(int32_t o[3]) const {   // cBoat::GetWorldPropellerDirection (CalcForces inlines it)
    int32_t l[3];
    propellerDirectionLocal(l);
    transformNormal(l, o);
    o[2] = 0;
}

void Boat::worldWaterPropellerPos(int32_t o[3]) const {   // cBoat::GetWorldWaterPropellerPos: the propeller, z -0.1
    const int32_t l[3] = {propLocal_[0], propLocal_[1], -0x199};
    worldPosition(l, o);
}

// cBoat::IsPropellerInWater (CalcForces inlines it twice): the water under the propeller, reaching up to the wave height
// over its surface, covers it.
bool Boat::isPropellerInWater(Collision* col) const {
    int32_t w[3];
    worldWaterPropellerPos(w);
    int32_t surfaceZ;
    return waterSurfaceZ(col, w, surfaceZ) && surfaceZ + kBoatWaveHeight >= w[2];
}

// cBoat::GetWaterHeight: the buoyancy at one hull-box corner (local, z = 0). The corner is in reach of the water when
// it is no higher than the surface plus the wave height; the surface there is raised by
// (waveHeight / 2) * (fastsin(phase) + 1.0) * waveScale. A corner under it takes an upward spring force
// 30 * (BoatSpringStiffness * depth >> 12) and a damper 30 * (BoatSpringDamp * -velocityZ >> 12), at the corner, so
// the torque self-levels the hull. (The binary asks GetGroundForBoat twice for the same point; one answer serves.)
void Boat::applyBuoyancyAt(Collision* col, const int32_t localSample[3], int32_t phase, int32_t waveScale) {
    int32_t world[3];
    worldPosition(localSample, world);
    int32_t surfaceZ;
    if (!waterSurfaceZ(col, world, surfaceZ) || surfaceZ + kBoatWaveHeight < world[2]) return;
    const int32_t half = (kBoatWaveHeight + (kBoatWaveHeight < 0)) >> 1;
    int32_t wave = (int32_t)(((int64_t)half * (fastsin(phase & 0xFFFF) + 0x1000)) >> 12);
    wave = lo12((int64_t)wave * waveScale);
    const int32_t depth = (world[2] - surfaceZ) - wave;   // < 0 when the corner is under the wave
    if (depth >= 0) return;
    int32_t vel3[3];
    velocityAt(world, vel3);
    const int32_t sf = mulq(springStiffness_, neg32(depth));
    int32_t springForce[3] = {0, 0, (sf << 5) - (sf << 1)};   // 30 * sf
    applyWorldForce(world, springForce, 1);
    const int32_t df = mulq(springDamp_, neg32(vel3[2]));
    int32_t dampForce[3] = {0, 0, (df << 5) - (df << 1)};     // 30 * df
    applyWorldForce(world, dampForce, 1);
}

// cBoat::CalcDragMagnitude, as CalcDragFromWater inlines it: -(v * v) * coef against the velocity's sign (bit 43 of the
// 64-bit dot product), then times the hand-brake factor while the hand-brake is on.
static int32_t dragMagnitude(int64_t dot, int32_t coef, int32_t hbCoef, bool handbrake) {
    const int32_t v = (int32_t)(dot >> 12);
    const uint64_t sq = ((uint64_t)(int64_t)v << 20) * (uint64_t)(int64_t)v;
    int32_t m = lo12((int64_t)neg32((int32_t)(uint32_t)(sq >> 32)) * coef);
    if (dot & 0x80000000000LL) m = neg32(m);
    return handbrake ? lo12((int64_t)hbCoef * m) : m;
}

// cBoat::CalcDragFromWater: at a hull point, a drag along the hull (fwd) and one across it (right), each quadratic in
// that part of the point's velocity.
void Boat::calcDragFromWater(const int32_t local[3], int32_t longCoef, int32_t latCoef, int32_t hbLongCoef,
                             int32_t hbLatCoef) {
    int32_t w[3], v[3];
    worldPosition(local, w);
    velocityAt(w, v);   // cPhysical::GetVelocityAtWorldPos
    const bool hb = (flags_ & 0x10) != 0;
    const int32_t ml = dragMagnitude((int64_t)v[0] * fwd[0] + (int64_t)v[1] * fwd[1] + (int64_t)v[2] * fwd[2],
                                     longCoef, hbLongCoef, hb);
    const int32_t mt = dragMagnitude((int64_t)v[0] * right[0] + (int64_t)v[1] * right[1] + (int64_t)v[2] * right[2],
                                     latCoef, hbLatCoef, hb);
    int32_t fl[3], ft[3];
    for (int k = 0; k < 3; ++k) { fl[k] = lo12((int64_t)fwd[k] * ml); ft[k] = lo12((int64_t)right[k] * mt); }
    applyWorldForce(w, fl, 2);
    applyWorldForce(w, ft, 2);
}

void Boat::calcForces(Collision* col) {   // cBoat::CalcForces
    const int32_t spd = speed();   // cSimpleMover::GetSpeed
    int32_t waterZ = 0;
    const bool wet = isBoatInWater(waterZ, col);
    if (wet) {
        // entering the water falling faster than 6.0 a second: Explosion::AddExplosion(this, pos, 8, 1.0, vel) - the
        // game loop raises it (Game::addWaterSplash) before the integrator moves the boat
        if (!inWater && vel[2] <= -0x6001) waterSplashed = true;
        if (isPropellerInWater(col)) {
            if (engine_.inGear()) {
                // the propeller pushes along the rudder, unless the bow is pitched past 0x732 (forward.z)
                const int16_t pitch = (int16_t)(fwd[2] < 0 ? -fwd[2] : fwd[2]);
                if (pitch <= 0x732) {
                    const bool ahead = engine_.gear > 0;
                    const int64_t revs = ahead ? (int64_t)(uint32_t)engine_.rpm : (int64_t)neg32(engine_.rpm);
                    const int32_t thrust = (int32_t)(((uint64_t)revs * (uint64_t)(int64_t)propellerForce_) >> (ahead ? 12 : 13));
                    int32_t at[3], dir[3];
                    worldWaterPropellerPos(at);
                    worldPropellerDirection(dir);
                    const int32_t f[3] = {lo12((int64_t)thrust * dir[0]), lo12((int64_t)thrust * dir[1]), 0};
                    applyWorldForce(at, f, 2);
                    // Not ported: the rudder's push at the middle of the bow (30 * mass * rudder, along right), which the
                    // binary applies only when the last integrator pass hit the static world (cEntity +0x70 bit 7, set by
                    // cPhysicalIntegrator::CalcImpactEnv): a boat runs no static-world collision in the port (process()).
                }
            } else {
                // coasting: a hull moving along itself faster than 0.8 with the rudder over is pushed across at the stern
                const int32_t lv = lo12((int64_t)vel[0] * fwd[0] + (int64_t)vel[1] * fwd[1] + (int64_t)vel[2] * fwd[2]);
                if ((lv < 0 ? neg32(lv) : lv) >= 0xCCD) {
                    int32_t l[3], d[3], at[3];
                    propellerDirectionLocal(l);
                    transformNormal(l, d);
                    const uint64_t p = ((uint64_t)(int64_t)lv << 20) * (uint64_t)(int64_t)mass_;
                    const uint64_t b = (uint64_t)((int64_t)p >> 13) & 0xFFFFFFFFFFF00000ULL;
                    const int32_t fx = (int32_t)((int64_t)(b * (uint64_t)(int64_t)d[0]) >> 32);
                    const int32_t fy = (int32_t)((int64_t)(b * (uint64_t)(int64_t)d[1]) >> 32);
                    const int32_t lat = (int32_t)(((int64_t)fx * right[0] + (int64_t)fy * right[1]) >> 12);
                    worldWaterPropellerPos(at);
                    const int32_t f[3] = {lo12((int64_t)lat * right[0]), lo12((int64_t)lat * right[1]),
                                          lo12((int64_t)lat * right[2])};
                    applyWorldForce(at, f, 2);
                }
            }
        }
        // the water drags the bow and the stern point (BoatFront*/BoatBack*, the BoatHandBrake* factors with 0x10)
        const int32_t bow[3] = {0, hy, 0}, stern[3] = {0, neg32(hy), 0};
        calcDragFromWater(bow, frontLong_, frontLat_, hbFrontLong_, hbFrontLat_);
        calcDragFromWater(stern, backLong_, backLat_, hbBackLong_, hbBackLat_);
        // and the whole hull along its velocity: BoatDrag * speed^2 at the centre of gravity
        if (spd > 0x1000) {
            const uint64_t inv = (0x100000000000ULL / (uint32_t)spd) & 0x1FFFFFF00000ULL;
            const uint64_t s2 = ((uint64_t)(uint32_t)spd * (uint32_t)spd) >> 12;
            const uint64_t t = (uint64_t)((int64_t)(0 - (s2 << 32)) >> 12) * (uint64_t)(int64_t)drag_;
            const int32_t m = neg32((int32_t)(uint32_t)(t >> 32));
            int32_t cg[3], f[3];
            worldCG(cg);   // cPhysical::GetWorldCGPos
            for (int k = 0; k < 3; ++k) f[k] = lo12((int64_t)m * (int32_t)((int64_t)(inv * (uint64_t)(int64_t)vel[k]) >> 32));
            applyWorldForce(cg, f, 1);
        }
        // the buoyancy, the wave fading from full at 5.0 a second to none at about 13.3
        int32_t fade = lo12((int64_t)(int32_t)((uint32_t)spd - 0x5000u) * 0x7C);
        if (!(fade < 0x1000)) fade = 0x1000;
        if (fade < 0) fade = 0;
        const int32_t waveScale = (int32_t)(((uint64_t)(uint32_t)(0x1000 - fade) * (uint32_t)(0x1000 - fade)) >> 12);
        const int32_t phase = (int16_t)wavePhase_;
        const int32_t c0[3] = {hx, hy, 0}, c1[3] = {neg32(hx), hy, 0}, c2[3] = {hx, neg32(hy), 0},
                      c3[3] = {neg32(hx), neg32(hy), 0};
        applyBuoyancyAt(col, c0, phase, waveScale);
        applyBuoyancyAt(col, c1, phase + 0x2000, waveScale);
        applyBuoyancyAt(col, c2, phase + 0x4000, waveScale);
        applyBuoyancyAt(col, c3, phase + 0x8000, waveScale);
        wavePhase_ = (uint16_t)(wavePhase_ + (((uint32_t)spd * 60u) >> 12) + 0x500);
        // Not ported: the hull bob +0xA6E/+0xA70 (two fastsin terms over the tables at 0xDD1A68/0xDD1A70 picked by
        // +0xA74, times the wave fade): only cBoat::GetBounceZOffset, UpdateModelMatrix and the wake emitter read it
        // (the model's bounce: cosmetic card). Its random table pick is kept, so Rand32Critical's sequence is the game's.
        if (--bobTimer_ < 0) { bobTimer_ = 10; bobIndex_ = (int32_t)Rand32Critical(4); }
        // a weight 10.0 under the keel, (1.0 - up.z) / 2 of the boat's, rights it: only its torque is kept
        const int32_t keel = (0x1000 - up[2]) >> 1;
        const int32_t saved[3] = {force_[0], force_[1], force_[2]};
        const int32_t under[3] = {0, 0, -0xA000};
        const int32_t gravityVector[3] = {0, 0, kGravityZ};
        int32_t at[3], f[3];
        worldPosition(under, at);
        for (int k = 0; k < 3; ++k)
            f[k] = lo12((int64_t)(int32_t)((int64_t)(((uint64_t)(int64_t)mass_ << 20) * (uint64_t)(int64_t)gravityVector[k]) >> 32) * keel);
        applyWorldForce(at, f, 1);
        force_[0] = saved[0]; force_[1] = saved[1]; force_[2] = saved[2];
    } else {
        // Not ported: out of the water, a boat the player drives flying up faster than 8.0 within 15.0 of an entity of
        // ClassId 4..0x50 (cProcessIterator over the process lists, +0xAA0) is pushed on along its heading and lifted;
        // the port has no process iterator over entity class ids.
    }
    // gravity, always: mass * GravityVector at the centre of gravity
    int32_t cg[3];
    worldCG(cg);
    int32_t gravity[3] = {0, 0, mulq(kGravityZ, mass_)};
    applyWorldForce(cg, gravity, 1);
    setToSimple(false);   // cVehicle::SetToSimplePhysics(false) (its collide-against flags: the port keeps none)
    // cEntity::SetInWater: the hull, the propeller, or the boat sunk below -6.8
    const bool propWet = isPropellerInWater(col);
    inWater = wet || propWet || pos[2] < -0x6CCD;
    // Not ported: SetInWater's change callbacks (cVehicle::OnEnteringWater: SignalPossibleTakeDown and the model
    // alpha; OnLeavingWater: the alpha) - nothing changes a boat's in-water state on the open sea the port models.
    if (!collided_ && collidedPrev_) {
        // the frame after a collision: the spin keeps a tenth, plus its part about the right axis less 0.1. The port
        // keeps angular velocity negated against the game's (physical.h), so this works in the game's sign.
        const int32_t g[3] = {neg32(angVel[0]), neg32(angVel[1]), neg32(angVel[2])};
        const int64_t d = (int64_t)g[0] * right[0] + (int64_t)g[1] * right[1] + (int64_t)g[2] * right[2];
        const int32_t c = (int32_t)((int64_t)(((uint64_t)d << 20) + 0xFFFFFE6700000000ULL) >> 32);
        for (int k = 0; k < 3; ++k) angVel[k] = neg32(lo12((int64_t)c * right[k]) + lo12((int64_t)g[k] * 0x199));
    }
    collidedPrev_ = collided_;
}

// cBoatEngine::Update (cBoat::UpdatePhysics inlines it; cBoat::UpdateEngine is the same code): the revs a frame are
// maxRpm / timeToMaxRpm (Q12) * 17 >> 9. Ahead (flag 1) they rise to the top speed, the first time from the idle
// speed; flag 2 shifts gear and drops to idle; otherwise they fall back to idle.
void BoatEngine::update(uint32_t flags) {
    const int64_t q = timeToMaxRpm ? (int64_t)((uint64_t)(uint32_t)maxRpm << 32) / timeToMaxRpm : 0;   // (sdiv x/0 = 0)
    const int64_t r = (int32_t)(q >> 20);
    const int32_t step = (int32_t)((uint64_t)(r * 17) >> 9);
    if (flags & 1) {
        const int32_t base = started ? rpm : kBoatIdleRpm;
        started = true;
        const int32_t next = base + step;
        rpm = maxRpm < next ? maxRpm : next;
    } else if (flags & 2) {
        gear = neg32(gear);
        rpm = kBoatIdleRpm;
    } else {
        const int32_t next = rpm - step;
        rpm = next > kBoatIdleRpm ? next : kBoatIdleRpm;
    }
}

int32_t Boat::steeringLockForCurrentSpeed(const Controls& c) const {   // cBoat::GetSteeringLockForCurrentSpeed
    const int32_t half = (steerLock_ + (steerLock_ < 0)) >> 1;
    if (c.fullLock) return half;
    const uint64_t r = ((uint64_t)(uint32_t)half << 12) - mphOf(speed(), true) * (uint64_t)(int64_t)steerReduce_;
    const int32_t lim = (int32_t)(uint32_t)(r >> 12);
    return lim < 0 ? 0 : lim;
}

// cBoat::UpdateSteering: the rudder swings BoatSteeringRate a frame towards the side held (from the middle when it was
// on the other side), straightens at once when let go, follows the analog steer, and stays inside the lock for the
// current speed (GetSteeringLockForCurrentSpeed, inlined).
void Boat::updateSteering(const Controls& c) {
    int32_t s = 0;
    if (flags_ & 0x20) s = lo12((int64_t)analogSteer_ * ((steerLock_ + (steerLock_ < 0)) >> 1));
    else if (flags_ & 4) s = std::min(steer_, 0) - steerRate_;
    else if (flags_ & 8) s = std::max(steer_, 0) + steerRate_;
    steer_ = s;
    const int32_t lim = steeringLockForCurrentSpeed(c);
    if (lim < steer_) steer_ = lim;
    else if (steer_ < neg32(lim)) steer_ = neg32(lim);
}

// cBoat::HandleFreeze: let go of the throttle under 7 mph and the boat drifts to a stop (speed x 0.8 a frame, no
// horizontal force); let go of the rudder and, once it turns slower than 0xA0D, it holds that heading.
void Boat::handleFreeze() {
    if (justPlaced_) {
        justPlaced_ = false;
        heldHeading_ = heading();   // cEntity::Heading
        freezeHold_ = headingHeld_ = true;
    }
    if (placeTimer_) { freezeHold_ = headingHeld_ = false; return; }
    bool spinFree;
    if ((flags_ & 0xC) || ((flags_ & 0x20) && analogSteer_)) { spinFree = true; headingHeld_ = false; }
    else if (headingHeld_) spinFree = false;
    else {
        spinFree = true;
        const uint64_t w2 = (uint64_t)((int64_t)angVel[0] * angVel[0] + (int64_t)angVel[1] * angVel[1] + (int64_t)angVel[2] * angVel[2]);
        if ((int32_t)(uint32_t)std::sqrt((double)w2) <= 0xA0D) { heldHeading_ = heading(); headingHeld_ = true; spinFree = false; }
    }
    if (flags_ & 3) freezeHold_ = false;
    else {
        if (!freezeHold_) {
            const uint64_t v2 = (uint64_t)((int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1]);
            const int32_t flat = (int32_t)(uint32_t)std::sqrt((double)v2);
            if ((int32_t)(uint32_t)mphOf(flat, false) < 0x7000) freezeHold_ = true;
        }
        if (freezeHold_) {
            vel[0] = lo12((int64_t)vel[0] * 0xCCD);
            vel[1] = lo12((int64_t)vel[1] * 0xCCD);
            force_[0] = force_[1] = 0;
        }
    }
    if (spinFree) return;
    torque_[2] = 0;
    // the heading error (16-bit) to radians a second: << 12, * 0x6488 (2 pi), >> 12, low word >> 16 - in the game's
    // sign, negated for the port's angular velocity
    const int32_t e = (int32_t)((uint32_t)(int32_t)(int16_t)(uint16_t)((uint16_t)heldHeading_ - (uint16_t)heading()) << 12);
    angVel[2] = neg32((int32_t)(uint32_t)((uint64_t)((int64_t)e * 0x6488) >> 12) >> 16);
}

void Boat::updatePhysics(Collision* col, const Controls& c) {   // cBoat::UpdatePhysics
    if (placeTimer_) --placeTimer_;
    updateSteering(c);
    engine_.update(flags_);
    calcForces(col);
    handleFreeze();
}

// cBoat::Act: the yoke to the control flags, then UpdatePhysics. (cEntity::SetTimeSlice(0): the port runs every boat
// every frame.)
void Boat::act(Collision* col, const Controls& c) {
    flags_ = 0;
    // Not ported: the hull sway +0xA44/+0xA48 for hulls shorter than 8.0, from the speed and the yoke; only
    // cBoat::UpdateSuspension, UpdateModelMatrix and GetBounceZOffset read it (the model's sway: cosmetic card).
    if (c.analogSteer) { flags_ |= 0x20; analogSteer_ = c.steer; }
    else if (c.steer < 0) flags_ |= 4;
    else if (c.steer > 0) flags_ |= 8;
    if (engine_.gear >= 1) {
        if (c.throttle > 0) flags_ |= 1;
        else if (c.throttle < 0) flags_ |= 2;
    } else if (c.throttle > 0) flags_ |= 2;
    else if (c.throttle < 0 && !c.holdReverse) flags_ |= 1;
    if (c.handbrake) flags_ |= 0x10;
    updatePhysics(col, c);
}

void Boat::process(Collision* /*col*/) {
    // cPhysicalIntegrator::Process for a boat on open water: recalcKinematics + integrateStep. cBoat::UseSpringCollision
    // is false, so no car spring collision runs; the static-world collision sweep near a shore is Not ported (Bateaux B).
    // Not ported: cBoat::Process's wake (cBoatWakeEmitter) and spray (cWaterSpray::Update) above 2.0 a second
    // (cosmetic card); the rest of it is cVehicle::Process -> Act, which the game loop calls as act().
    integrate(nullptr);
}

void Boat::modelMatrix(float M[16]) const {
    M[0] = right[0] / 4096.f; M[1] = right[1] / 4096.f; M[2] = right[2] / 4096.f; M[3] = 0;
    M[4] = fwd[0] / 4096.f;   M[5] = fwd[1] / 4096.f;   M[6] = fwd[2] / 4096.f;   M[7] = 0;
    M[8] = up[0] / 4096.f;    M[9] = up[1] / 4096.f;    M[10] = up[2] / 4096.f;   M[11] = 0;
    M[12] = pos[0] / 4096.f;  M[13] = pos[1] / 4096.f;  M[14] = pos[2] / 4096.f;  M[15] = 1;
    // Not ported: cBoat::UpdateModelMatrix's bounce / hull sway (cosmetic; Bateaux C/D).
}

void Boat::render(const Model* m) const {
    if (!m || m->verts.empty()) return;
    float M[16];
    modelMatrix(M);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glMultMatrixf(M);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glCullFace(GL_BACK);
    glEnable(GL_NORMALIZE);
    const float s = m->scale;
    const uint32_t inst = 1u << palette;
    const std::vector<NodeMatrix>& W = m->world;
    for (int pass = 0; pass < 2; ++pass)
        for (const ModelBatch& b : m->batches) {
            if (!(b.mask & inst)) continue;
            if (((b.flags & 0x08) != 0) != (pass == 1)) continue;
            if (b.flags & 0x10) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE);
            if (b.flags & 0x07) glEnable(GL_LIGHTING); else glDisable(GL_LIGHTING);
            glDepthMask((b.flags & 0x20) ? GL_FALSE : GL_TRUE);
            if (pass == 1) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glEnable(GL_ALPHA_TEST); }
            else { glDisable(GL_BLEND); glDisable(GL_ALPHA_TEST); }
            GLuint tex = Assets_Texture(b.texture);
            if (tex) { glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, tex); } else glDisable(GL_TEXTURE_2D);
            const float alpha = (float)((b.alpha + b.alpha * 31) >> 8) / 31.f;
            glColor4f(1, 1, 1, alpha);
            const NodeMatrix& nm = W[b.node < W.size() ? b.node : 0];
            glBegin(GL_TRIANGLES);
            for (uint32_t i = 2; i < b.count; ++i) {
                const ModelVertex* v[3] = {&m->verts[b.firstVertex + i - 2], &m->verts[b.firstVertex + i - 1], &m->verts[b.firstVertex + i]};
                if (i & 1) std::swap(v[1], v[2]);
                if (v[0]->x == v[1]->x && v[0]->y == v[1]->y && v[0]->z == v[1]->z) continue;
                if (v[1]->x == v[2]->x && v[1]->y == v[2]->y && v[1]->z == v[2]->z) continue;
                if (v[0]->x == v[2]->x && v[0]->y == v[2]->y && v[0]->z == v[2]->z) continue;
                for (int k = 0; k < 3; ++k) {
                    float p[3] = {v[k]->x * s, v[k]->y * s, v[k]->z * s};
                    float n0[3] = {v[k]->nx / 32767.f, v[k]->ny / 32767.f, v[k]->nz / 32767.f};
                    float pp[3], nn[3];
                    for (int r = 0; r < 3; ++r) {
                        pp[r] = nm.r[r][0] * p[0] + nm.r[r][1] * p[1] + nm.r[r][2] * p[2] + nm.t[r];
                        nn[r] = nm.r[r][0] * n0[0] + nm.r[r][1] * n0[1] + nm.r[r][2] * n0[2];
                    }
                    glTexCoord2f(v[k]->u / 2048.f, v[k]->v / 2048.f);
                    glNormal3fv(nn);
                    glVertex3fv(pp);
                }
            }
            glEnd();
        }
    glDepthMask(GL_TRUE);
    glPopMatrix();
}
