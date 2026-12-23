// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "vehicle.h"
#include "world/props.h"
#include "lookups.h"
#include "gfx/assets.h"
#include "gfx/model.h"
#include "os/pak.h"
#include "world/collision.h"
#include "particles.h"
#include "sound.h"
#include "world/worldrenderer.h"
#include "cargens.h"
#include "random.h"
#include "fixedmath.h"
#include <glad/gl.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>

static int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }
static inline int32_t mulq(int64_t a, int64_t b) { return (int32_t)((a * b) >> 12); }
static inline int64_t isqrt(int64_t v) { return v <= 0 ? 0 : (int64_t)std::sqrt((double)v); }
static int16_t atan2q(int32_t y, int32_t x) { return (int16_t)std::clamp((int)(atan2f((float)y, (float)x) * 10430.f), -0x8000, 0x7FFF); }
static void normalise(int32_t v[3]) {
    double l2 = (double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2];
    if (l2 <= 0) return;
    float inv = 1.f / std::sqrt((float)l2);
    for (int i = 0; i < 3; ++i) { float f = inv * (float)v[i]; v[i] = (int32_t)((f >= 0 ? 0.5f : -0.5f) + f * 4096.f); }
}

static const int32_t kGravityZ = -0x1D000;   // GravityVector (cPhysical static init)
static bool dbg() { static int d = getenv("CTW_CARDBG") ? 1 : 0; return d; }
#define DBG(...) do { if (dbg()) printf(__VA_ARGS__); } while (0)

std::string VehicleInfo::name() const {
    const char* p = (const char*)raw + 8;
    return std::string(p, strnlen(p, 0x20));
}

bool LoadVehicleInfos(std::vector<VehicleInfo>& out) {
    std::vector<uint8_t> dir, d;
    uint16_t gd[28];
    if (!Assets_Pak().read(0, dir) || dir.size() < sizeof gd) return false;
    memcpy(gd, dir.data(), sizeof gd);
    if (!Assets_Pak().read(gd[4], d) || d.size() < 4) return false;   // gGameDir[4] = 1994
    uint32_t n;
    memcpy(&n, d.data(), 4);
    if (n > (d.size() - 4) / 0x138) return false;
    out.resize(n);
    for (uint32_t i = 0; i < n; ++i) memcpy(out[i].raw, &d[4 + i * 0x138], 0x138);
    return true;
}

bool LoadVehiclePalettes(std::vector<uint8_t>& out) {   // cVehicleInfoManager::Init: Load(gGameDir[5])
    std::vector<uint8_t> dir;
    uint16_t gd[28];
    out.clear();
    if (!Assets_Pak().read(0, dir) || dir.size() < sizeof gd) return false;
    memcpy(gd, dir.data(), sizeof gd);
    return Assets_Pak().read(gd[5], out) && !out.empty();
}

// speed (units/s, 20.12) -> the engine code's km/h-like value (x 3.6, / 51.4)
static int32_t speedUnits(int32_t speed) {
    int64_t t = ((int64_t)speed * 0x399900000LL) & (int64_t)0xFFFFFFFF00000000ULL;
    __int128 m = (__int128)t * 0x4F8EE0D84C734C1LL;
    int64_t u = (int64_t)(m >> 64);
    return (int32_t)(((u >> 7) - (u >> 63)) >> 20);
}

// The head lamp model of a vehicle (+0x608): the asset manager's LoadAssets puts the 8 bytes of resource gGameDir[21]
// at gGlobalAssetMgr +0x252; the cCar constructor takes +0x254, the cBike one +0x256. (The port's resources are not
// reference counted: the constructors' AddRef and Release have nothing to count.) Without the game data both stay
// 0xFFFF, and UpdateHeadLights does nothing.
static uint32_t LampResource(bool bike) {
    static uint32_t ids[2] = {0xFFFF, 0xFFFF};
    static bool loaded = false;
    if (!loaded) {
        std::vector<uint8_t> dir, d;
        if (Assets_Pak().read(0, dir) && dir.size() >= 44 && Assets_Pak().read(dir[42] | dir[43] << 8, d) && d.size() >= 8) {
            ids[0] = (uint32_t)(d[2] | d[3] << 8);
            ids[1] = (uint32_t)(d[4] | d[5] << 8);
            loaded = true;
        }
    }
    return ids[bike ? 1 : 0];
}

// ============================================================================================== setup
void Vehicle::init(const VehicleInfo& info, int id, const int32_t p[3], int16_t h, int pal) {
    infoId = handlingId = id;
    bike_ = info.type() == 1;   // cPopulationManager: type 1 -> cBike
    hotwireClass = ((uint16_t)info.s16(0x8E) >> 3) & 3;   // cVehicle::cVehicle: +0x944 bits 12-13
    carGenerated = immobiliserFired = false;
    // +0x957 is never initialised by the constructors and only scripts change it; a free-roam bike throws its rider
    // in a crash, so riders may fall off bikes (an assumption) and never out of other vehicles
    canFallOff = bike_;
    palette = pal;
    // cVehicle::cVehicle: +0x9A8 = 0xFFFF0000, then the first of the 54 vehicle ids (dword_4870EC) that is this one
    // gives its shrapnel colour (word_487122)
    shrapnelColour = 0xFFFF;
    {
        const VehicleTables& t = TheVehicleTables();
        for (int i = 0; t.loaded && i < 54; ++i)   // (the game does not start without the table)
            if (t.shrapnelVehicle[i] == (uint32_t)id) { shrapnelColour = t.shrapnelColour[i]; break; }
    }
    // cWheeledVehicle::SetPropertiesFromVehicleInfo
    hx = (info.s16(0x28) * 0x2332 >> 12) >> 1;
    hy = (info.s16(0x2A) * 0x2332 >> 12) >> 1;
    hz = (info.s16(0x2C) * 2) >> 1;
    canBurnout_ = ((info.raw[0x8E] | info.raw[0x8F] << 8) >> 9 & 1) != 0;
    neverFallOut_ = ((info.raw[0x8E] | info.raw[0x8F] << 8) >> 10 & 1) != 0;
    collOffset_[0] = 0; collOffset_[1] = 0; collOffset_[2] = info.s16(0x2C);
    for (int i = 0; i < 2; ++i) {
        tyre_[i] = Tyre{};
        tyre_[i].front = i == 0;
        tyre_[i].onGround = true;   // spawned resting on its wheels
    }
    setHandling(info);
    for (int i = 0; i < 6; ++i) info_[i] = info.s32(0xC4 + i * 4);   // +0xC4 rear lamps, +0xD0 headlamps
    for (int i = 0; i < 3; ++i) roof_[i] = info.s32(0xB8 + i * 4);   // +0xB8 the roof light
    for (int i = 0; i < 4; ++i) {
        doorNode_[i] = (int8_t)info.raw[0x94 + i];
        doorOff_[i][0] = info.s32(0x98 + i * 8); doorOff_[i][1] = info.s32(0x9C + i * 8);
        for (int k = 0; k < 3; ++k) seatOff_[i][k] = info.s32(0xDC + i * 12 + k * 4);
    }
    doorNode_[4] = (int8_t)info.raw[0x110];
    infoFlags8e_ = (uint16_t)info.s16(0x8E);
    headLights_ = false;
    lampResource_ = LampResource(bike_);   // (the cVehicle constructor's 0xFFFF, then the cCar or cBike one's)
    numSeats_ = info.s32(0x10C);
    siren = false;
    pursuing = false;
    for (Door& d : doors_) d = Door{};
    for (Debris& d : debris_) d = Debris{};
    std::fill(std::begin(pendingDebris_),std::end(pendingDebris_),0);
    flapBits_ = 0;
    std::fill(std::begin(flapPreviousVelocity_),std::end(flapPreviousVelocity_),0);
    bootReverse_ = false;
    doorOpenBits_ = 0;
    for (int& u : seatUser) u = -1;
    // cPhysical::CalcSpheres (vehicles: spheres of radius hx along the length)
    int32_t r = std::max(hx, 0x800);
    sphereR_ = r;
    int32_t den = (int32_t)(((uint64_t)(uint32_t)r * 0x1A6700000ULL) >> 32);
    int32_t cnt = den ? (int32_t)(((int64_t)r * -0x599 + (int64_t)hy * 0x2000) / den) : 0;
    int n = (cnt + 0x1000) >> 12;
    n = std::clamp(n, 2, 6);
    sphereCount_ = n;
    sphereStep_[0] = 0; sphereStep_[1] = (int32_t)((r - hy) - (hy - r)) / (n - 1); sphereStep_[2] = 0;
    sphereFirst_[0] = collOffset_[0];
    sphereFirst_[1] = hy - r + collOffset_[1];
    sphereFirst_[2] = r - collOffset_[2] + collOffset_[2];
    placeUpright(p, h);
    physics_ = false;
    simple_ = false;
    gear_ = 1;
    inWater = false;
    waterSplashed = false;
    waterKillPending = false;
    diedInWater = false;
    waterTimer_ = 0;
}

// cWheeledVehicle::SetPropertiesFromVehicleInfo without the collision box: the mass, centre of gravity, axles, steering,
// tyres, sway, engine and gears of a vehicle's record, and cPhysical::LockPhysicalProperites with the box in hx, hy, hz
void Vehicle::setHandling(const VehicleInfo& info) {
    mass_ = info.s32(0x50);
    int16_t cgx = info.s16(0x2E), cgy = info.s16(0x30), cgz = info.s16(0x32);
    if (cgx == 0 && cgy == 0 && cgz == 0) { cgLocal_[0] = 0; cgLocal_[1] = 0x1000; cgLocal_[2] = (int32_t)(((int64_t)info.s16(0x2C) * 0x332) >> 12); }
    else { cgLocal_[0] = cgx; cgLocal_[1] = cgy; cgLocal_[2] = cgz; }
    driveSplit_ = info.s16(0x34);
    brakeSplit_ = info.s16(0x36);
    wheelRadius_ = info.s16(0x38);
    drag_ = info.s16(0x3E);
    brakeForce_ = info.s32(0x54);
    auto deg = [](int32_t v) { return (int32_t)((int64_t)v * 0x3244 / 0xB4000); };   // degrees -> radians (x pi/180)
    steerLock_ = deg(info.s32(0x60));
    steerRate_ = deg(info.s32(0x64));
    steerSpeedRed_ = deg(info.s32(0x68));
    for (int i = 0; i < 2; ++i) {
        Tyre& t = tyre_[i];
        t.axleY = info.s16(i == 0 ? 0x3A : 0x3C);
        t.k0 = info.s16(i == 0 ? 0x40 : 0x44);
        t.k4 = info.s16(i == 0 ? 0x42 : 0x46);
        t.gripMax = t.grip = info.s16(0x48);
        t.k18 = info.s32(i == 0 ? 0x58 : 0x5C);
    }
    gripBase_ = info.s16(0x48);
    for (int i = 0; i < 6; ++i) swayK_[i] = info.s32(0x74 + i * 4);
    maxRpm_ = info.s32(0x70);
    maxTorque_ = info.s32(0x6C);
    engK10_ = info.s16(0x4A);
    numGears_ = info.raw[0x4C];
    topSpeed_ = (int32_t)((uint32_t)(info.raw[0x4E] | info.raw[0x4F] << 8) << 12);
    // final drive ratio (the top gear reaches the top speed at max rpm)
    int32_t ratio = numGears_ >= 1 && numGears_ <= 6 ? TheGameplayTables().topRatio[numGears_ - 1] : 0;
    finalDrive_ = 0;
    if (ratio && topSpeed_) {
        int64_t a = ((int64_t)maxRpm_ << 32) / ratio;
        int32_t b = (int32_t)(a >> 20) / 30;
        int32_t w = (int32_t)(((int64_t)b * 0x324400000LL) >> 32);
        int64_t c = ((int64_t)wheelRadius_ * w * 0x100000) >> 32;
        int64_t d = (c * 0x399900000LL) & (int64_t)0xFFFFFFFF00000000ULL;
        __int128 m = (__int128)d * 0x4F8EE0D84C734C1LL;
        int64_t u = (int64_t)(m >> 64);
        int64_t e = (((u >> 7) - (u >> 63)) & 0xFFFFFFFF00000LL) << 12;
        finalDrive_ = (int32_t)((e / topSpeed_) >> 20);
    }
    int32_t fa = std::abs(tyre_[0].axleY - cgLocal_[1]), ra = std::abs(tyre_[1].axleY - cgLocal_[1]);
    weightFront_ = 0x1000 - (fa + ra ? (int32_t)((((int64_t)fa << 32) / (fa + ra)) >> 20) : 0);
    // cPhysical::LockPhysicalProperites: inverse mass and the inverse inertia of a box (cars: x2)
    invMass_ = mass_ ? (int32_t)((0x100000000000LL / mass_) >> 20) : 0;
    int64_t m12 = ((int64_t)mass_ << 32) / 0x6000 >> 20;
    int32_t xx = (int32_t)(((int64_t)(hx * 2) * (hx * 2)) >> 12), yy = (int32_t)(((int64_t)(hy * 2) * (hy * 2)) >> 12),
            zz = (int32_t)(((int64_t)(hz * 2) * (hz * 2)) >> 12);
    // (the x2 is only for class 0x2E - bikes - not cars)
    int sh = bike_ ? 1 : 0;
    int64_t ix = (int32_t)((((yy + zz) * m12) >> 12) << sh), iy = (int32_t)((((xx + zz) * m12) >> 12) << sh), iz = (int32_t)((((xx + yy) * m12) >> 12) << sh);
    invInertia_[0] = ix ? (int32_t)((0x100000000000LL / ix) >> 20) : 0;
    invInertia_[1] = iy ? (int32_t)((0x100000000000LL / iy) >> 20) : 0;
    invInertia_[2] = iz ? (int32_t)((0x100000000000LL / iz) >> 20) : 0;
    for (int i = 0; i < 3; ++i) if (invInertia_[i] > 0x2000) invInertia_[i] = 0x1FD7;
}

// Vehicle::SetProperties, cWheeledVehicle::SetPropertiesFromVehicleInfo(false, id): another vehicle's handling, and
// nothing when it has that one already. The new box gives the inertia, then the vehicle's own box comes
// back (its offset, +0x198, is half that box's height, as it was) and CalcSpheres finds what it had.
void Vehicle::setProperties(const VehicleInfo& info, int id) {
    if (handlingId == id) return;
    handlingId = id;
    const int32_t box[3] = {hx, hy, hz};
    hx = (info.s16(0x28) * 0x2332 >> 12) >> 1;
    hy = (info.s16(0x2A) * 0x2332 >> 12) >> 1;
    hz = (info.s16(0x2C) * 2) >> 1;
    setHandling(info);
    hx = box[0]; hy = box[1]; hz = box[2];
    for (int i = 0; i < 3; ++i)   // LockPhysicalProperites: +0x170, the inverse inertia in the world
        for (int j = 0; j < 3; ++j) {
            float sum = 0;
            for (int k = 0; k < 3; ++k) sum += rot_[k][i] * (invInertia_[k] / 4096.f) * rot_[k][j];
            invIWorld_[i][j] = sum;
        }
}

void Vehicle::makeWheelsSameSpeedAsGround() {
    if (!wheelRadius_) return;
    const int64_t along = ((int64_t)vel[0] * fwd[0] + (int64_t)vel[1] * fwd[1] + (int64_t)vel[2] * fwd[2]) * 0x100000;
    tyre_[0].spin = (int32_t)(((along & (int64_t)0xFFFFFFFF00000000ULL) / wheelRadius_) >> 20);   // (both its writes go to this one)
}

void Vehicle::placeUpright(const int32_t p[3], int16_t h) {
    int s = fastsin(h), c = fastsin(h + 0x4000);
    right[0] = (int16_t)c; right[1] = (int16_t)-s; right[2] = 0;
    fwd[0] = (int16_t)s; fwd[1] = (int16_t)c; fwd[2] = 0;
    up[0] = 0; up[1] = 0; up[2] = 0x1000;
    pos[0] = p[0]; pos[1] = p[1]; pos[2] = p[2];
    float hh = h * 9.587378e-05f;   // quaternion: rotation about z by -h (headings are clockwise)
    q_[0] = 0; q_[1] = 0; q_[2] = sinf(-hh * 0.5f); q_[3] = cosf(-hh * 0.5f);
    syncFromIntegrator();
}

void Vehicle::placeOnRail(int32_t x, int32_t y, int32_t z, const int32_t dir[2], int32_t sp) {
    int32_t p[3] = {x, y, z};
    placeUpright(p, atan2q(dir[0], dir[1]));   // heading = -ATan2(-dx, dy)
    vel[0] = mulq(sp, dir[0]); vel[1] = mulq(sp, dir[1]); vel[2] = 0;
    angVel[0] = angVel[1] = angVel[2] = 0;
}

void Vehicle::teleport(const int32_t p[3], int16_t heading) {
    // placeUpright must run with physics off, otherwise syncFromIntegrator restores the old centre of gravity.
    setToPhysics(false);
    simple_ = false;
    for (int k = 0; k < 3; ++k) vel[k] = angVel[k] = force_[k] = torque_[k] = 0;
    placeUpright(p, heading);
    setToPhysics(true);
}

void Vehicle::setPose(const int32_t p[3], const float q[4], const int32_t velocity[3]) {
    float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(n > 1e-6f)) n = 1.f;
    setToPhysics(false);   // as teleport: the centre of gravity follows the new transform
    simple_ = false;
    for (int k = 0; k < 3; ++k) angVel[k] = force_[k] = torque_[k] = 0;
    for (int k = 0; k < 4; ++k) q_[k] = q[k] / n;
    std::copy(p, p + 3, pos);
    syncFromIntegrator();
    setToPhysics(true);
    std::copy(velocity, velocity + 3, vel);
}

// cPhysical::DeadStop (no speed, acceleration, force or torque), then no spin, the front wheels at the ground's speed
// (none), first gear and 1000 rpm. The listing stores the rear wheels' speed over the front ones' (+0xA14 twice), so the
// rear tyre keeps its spin.
// Not ported: the engine flag +0x9FF going down (the port's engineOn also cuts the gas, which the original's does not)
void Vehicle::deadStop() {
    vel[0] = vel[1] = vel[2] = 0;
    for (int k = 0; k < 3; ++k) accel_[k] = force_[k] = torque_[k] = 0;   // +0xF8..+0x11B
    angVel[0] = angVel[1] = angVel[2] = 0;
    tyre_[0].spin = 0;
    gear_ = 1;
    rpm_ = 0x3E8000;
}

void Vehicle::rebase(bool fromMatrix) {
    if (fromMatrix) {   // Quat::FromMatrix of the rows right, fwd, up
        float m[3][3];
        for (int k = 0; k < 3; ++k) { m[k][0] = right[k] / 4096.f; m[k][1] = fwd[k] / 4096.f; m[k][2] = up[k] / 4096.f; }
        const float trace = m[0][0] + m[1][1] + m[2][2];
        if (trace > 0) {
            const float t = std::sqrt(trace + 1.f) * 2.f;
            q_[3] = t / 4.f;
            q_[0] = (m[2][1] - m[1][2]) / t; q_[1] = (m[0][2] - m[2][0]) / t; q_[2] = (m[1][0] - m[0][1]) / t;
        } else {
            int i = m[1][1] > m[0][0] ? 1 : 0;
            if (m[2][2] > m[i][i]) i = 2;
            const int j = (i + 1) % 3, k = (i + 2) % 3;
            const float t = std::sqrt(std::max(0.f, m[i][i] - m[j][j] - m[k][k] + 1.f)) * 2.f;
            if (t > 0) {
                q_[i] = t / 4.f;
                q_[j] = (m[j][i] + m[i][j]) / t; q_[k] = (m[k][i] + m[i][k]) / t;
                q_[3] = (m[k][j] - m[j][k]) / t;
            }
        }
        const float n = std::sqrt(q_[0] * q_[0] + q_[1] * q_[1] + q_[2] * q_[2] + q_[3] * q_[3]);
        if (n > 0) for (float& v : q_) v /= n;
    }
    const bool on = physics_;   // the centre of gravity follows the entity, not the entity it
    physics_ = false;
    syncFromIntegrator();
    physics_ = on;
}

// Entity::SetPosition: cVehicle::SetPos, the flat matrix when asked for, DeadStop. For `upright` the listing calls
// SetForward, then SetRight, then SetUp; cEntity::SetRight writes the forward row as SetForward does, so what is left is
// the right vector as the forward one: the vehicle stands a quarter turn clockwise of where it pointed.
// Not ported: cWorld::IsPositionSafe (its answer is dropped)
void Vehicle::setPosition(const int32_t p[3], bool upright) {
    std::copy(p, p + 3, pos);
    if (upright) {
        const bool down = fwd[2] == -0x1000;
        const int32_t f[3] = {down ? -right[0] : fwd[1], down ? -right[1] : -fwd[0], 0};
        const int32_t u[3] = {up[0], up[1], up[2]};
        right[0] = (int16_t)((f[1] * u[2] - f[2] * u[1]) >> 12);
        right[1] = (int16_t)((f[2] * u[0] - f[0] * u[2]) >> 12);
        right[2] = (int16_t)((f[0] * u[1] - f[1] * u[0]) >> 12);
        for (int k = 0; k < 3; ++k) fwd[k] = (int16_t)f[k];
        up[0] = up[1] = 0; up[2] = 0x1000;
    }
    rebase(upright);
    deadStop();
}

void Vehicle::moveTo(const int32_t p[3]) {
    std::copy(p, p + 3, pos);
    rebase(false);
}

// Entity::Attach: cPhysical::AttachToWithOwner (the physics go), then cAttachedManager::AddLink with the angle between the two
void Vehicle::attach(const Vehicle& to, const int32_t offset[3]) {
    if (!attachedTo_) setToPhysics(false);
    attachedTo_ = to.uid;
    std::copy(offset, offset + 3, attachOffset_);
    const int64_t across = (int64_t)fwd[0] * to.fwd[1] - (int64_t)fwd[1] * to.fwd[0];
    const int64_t along = (int64_t)fwd[0] * to.fwd[0] + (int64_t)fwd[1] * to.fwd[1];
    attachHeading_ = atan2q((int32_t)(across >> 12), (int32_t)(along >> 12));   // maths::GetAngleBetweenLines
}

void Vehicle::detach(const Vehicle* from) {   // cPhysical::Detach
    if (from) std::copy(from->vel, from->vel + 3, vel);
    attachedTo_ = 0;
    setToPhysics(true);
}

void Vehicle::moveAttached(std::vector<Vehicle>& cars) {
    for (Vehicle& c : cars) {
        if (!c.attachedTo_) continue;
        const auto to = std::find_if(cars.begin(), cars.end(), [&](const Vehicle& o) { return o.uid == c.attachedTo_; });
        if (to == cars.end()) c.attachedTo_ = 0;   // cEntity::AttachLinkRemoved
        else c.followAttached(*to);
    }
}

// From cSimpleMover::ProcessAttached and cEntity::ProcessAttachedAlways, for eAttachSettings 1. (Timeslicing would allow the
// turn of several frames at once: the port steps every vehicle every frame.)
// Not ported: in cEntity::ProcessAttachedAlways, the other eAttachSettings (0 keeps the heading, 2 takes the other's whole
// matrix, 3 its position alone; no script of the port asks for them) and what is attached to a boat (it rocks with the
// boat's model)
void Vehicle::followAttached(const Vehicle& to) {
    std::copy(to.vel, to.vel + 3, vel);
    const int own = atan2q(-fwd[0], fwd[1]), other = atan2q(-to.fwd[0], to.fwd[1]);
    const int turn = std::clamp((int)(int16_t)(own + (attachHeading_ - other)), -0xFA0, 0xFA0);
    const int16_t h = (int16_t)(turn - own);
    fwd[0] = (int16_t)fastsin(h); fwd[1] = (int16_t)fastsin(h + 0x4000); fwd[2] = 0;   // cEntity::SetForward
    right[0] = fwd[1]; right[1] = (int16_t)-fwd[0]; right[2] = 0;
    up[0] = up[1] = 0; up[2] = 0x1000;
    int32_t at[3];
    for (int k = 0; k < 3; ++k) {   // MatrixMultiply's last row
        const int64_t sum = (int64_t)attachOffset_[0] * to.right[k] + (int64_t)attachOffset_[1] * to.fwd[k] +
                            (int64_t)attachOffset_[2] * to.up[k];
        at[k] = (int32_t)((sum + ((int64_t)to.pos[k] << 12)) >> 12);
    }
    std::copy(at, at + 3, pos);
    rebase(true);
}

// cEntity::SetHeading: a level nose is turned flat (the up row stays); a pitched one keeps its pitch (SetForward, then
// CMatrix43::OrthoNormalise, which straightens the columns x and y and rebuilds z). The motion is kept.
void Vehicle::setHeading(int16_t h) {
    const int s = fastsin(h), c = fastsin(h + 0x4000);
    if (fwd[2] == 0) {
        fwd[0] = (int16_t)s; fwd[1] = (int16_t)c; fwd[2] = 0;
        right[0] = (int16_t)c; right[1] = (int16_t)-s; right[2] = 0;
    } else {
        const int32_t len = (int32_t)isqrt((int64_t)fwd[0] * fwd[0] + (int64_t)fwd[1] * fwd[1]);
        const int32_t f[3] = {(int16_t)((uint32_t)(len * s) >> 12), (int16_t)((uint32_t)(len * c) >> 12), fwd[2]};
        const int32_t u[3] = {up[0], up[1], up[2]};
        const int32_t w[3] = {(int16_t)((f[1] * u[2] - f[2] * u[1]) >> 12), (int16_t)((f[2] * u[0] - f[0] * u[2]) >> 12),
                              (int16_t)((f[0] * u[1] - f[1] * u[0]) >> 12)};
        if (!u[0] && !u[1] && u[2] == 0x1000) {
            int32_t n[3] = {f[0], f[1], f[2]};
            Normalise3(n);
            for (int k = 0; k < 3; ++k) fwd[k] = (int16_t)n[k];
            right[0] = (int16_t)n[1]; right[1] = (int16_t)-n[0]; right[2] = (int16_t)n[2];
        } else {
            int32_t x[3] = {w[0], f[0], u[0]};
            const int32_t y[3] = {w[1], f[1], u[1]};
            Normalise3(x);
            int32_t z[3] = {(int32_t)(((int64_t)x[1] * y[2] - (int64_t)x[2] * y[1]) >> 12),
                            (int32_t)(((int64_t)x[2] * y[0] - (int64_t)x[0] * y[2]) >> 12),
                            (int32_t)(((int64_t)x[0] * y[1] - (int64_t)x[1] * y[0]) >> 12)};
            Normalise3(z);
            const int32_t yy[3] = {(z[1] * x[2] - z[2] * x[1]) >> 12, (z[2] * x[0] - z[0] * x[2]) >> 12,
                                   (z[0] * x[1] - z[1] * x[0]) >> 12};
            right[0] = (int16_t)x[0]; right[1] = (int16_t)yy[0]; right[2] = (int16_t)z[0];
            fwd[0] = (int16_t)x[1]; fwd[1] = (int16_t)yy[1]; fwd[2] = (int16_t)z[1];
            up[0] = (int16_t)x[2]; up[1] = (int16_t)yy[2]; up[2] = (int16_t)z[2];
        }
    }
    rebase(true);
}

// cWheeledVehicle::MakeWheelsSameSpeedAsGround writes the front tyre alone (+0xA14 twice), as DeadStop does
void Vehicle::setVelocity(const int32_t v[3]) {
    std::copy(v, v + 3, vel);
    if (!wheelRadius_) return;
    const int64_t along = ((int64_t)vel[0] * fwd[0] + (int64_t)vel[1] * fwd[1] + (int64_t)vel[2] * fwd[2]) * 0x100000;
    tyre_[0].spin = (int32_t)(((along & (int64_t)0xFFFFFFFF00000000ULL) / wheelRadius_) >> 20);
}

// cVehicle::BlowDoorsOff: the doors from 0 up to `which` (1..3), from -which (-1..-3) to the boot, or all five; each
// with 254 chances in 255
void Vehicle::blowDoorsOff(int which) {
    const int end = (uint32_t)(which - 1) < 3u ? which : 5;
    const int start = which >= -3 && which <= -1 ? -which : 0;
    for (int slot = start; slot < end; ++slot)
        if (Rand16Critical(0xFF) & 0xFFFF) pendingDebris_[slot] = 0x4000;
}

void Vehicle::clearCallbacks() {
    for (CallBackList* list : {&alarmCallbacks, &damagedCallbacks, &deadCallbacks, &inWaterCallbacks, &outOfWaterCallbacks,
                               &resprayedCallbacks, &setOnFireCallbacks})
        list->clear();
}

int16_t Vehicle::heading() const { return (int16_t)-atan2q(-fwd[0], fwd[1]); }
int32_t Vehicle::speed() const { return (int32_t)isqrt((int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2]); }

// ============================================================================================== cPhysical
void Vehicle::syncFromIntegrator() {
    // Quat::ToMatrix + cEntity::SetMatrixFromIntegrator: rows of the entity matrix = local axes in world
    float x = q_[0], y = q_[1], z = q_[2], w = q_[3];
    float R[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
                     {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
                     {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}};
    for (int k = 0; k < 3; ++k) {   // columns of R = local axes
        right[k] = (int16_t)lroundf(R[k][0] * 4096.f);
        fwd[k] = (int16_t)lroundf(R[k][1] * 4096.f);
        up[k] = (int16_t)lroundf(R[k][2] * 4096.f);
        rot_[0][k] = R[k][0]; rot_[1][k] = R[k][1]; rot_[2][k] = R[k][2];
    }
    // invIWorld = R diag R^T
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            float s = 0;
            for (int k = 0; k < 3; ++k) s += R[i][k] * (invInertia_[k] / 4096.f) * R[j][k];
            invIWorld_[i][j] = s;
        }
    if (!physics_) {   // cgWorld follows the entity
        for (int k = 0; k < 3; ++k) cgWorld_[k] = pos[k] + mulq(cgLocal_[0], right[k]) + mulq(cgLocal_[1], fwd[k]) + mulq(cgLocal_[2], up[k]);
    } else {
        for (int k = 0; k < 3; ++k) pos[k] = cgWorld_[k] - (mulq(cgLocal_[0], right[k]) + mulq(cgLocal_[1], fwd[k]) + mulq(cgLocal_[2], up[k]));
    }
}

void Vehicle::worldCG(int32_t o[3]) const {
    if (physics_) { o[0] = cgWorld_[0]; o[1] = cgWorld_[1]; o[2] = cgWorld_[2]; return; }
    for (int k = 0; k < 3; ++k) o[k] = pos[k] + mulq(cgLocal_[0], right[k]) + mulq(cgLocal_[1], fwd[k]) + mulq(cgLocal_[2], up[k]);
}

void Vehicle::velocityAt(const int32_t p[3], int32_t o[3]) const {   // cPhysical::GetVelocityAtWorldPos
    int32_t cg[3];
    worldCG(cg);
    int32_t r[3] = {p[0] - cg[0], p[1] - cg[1], p[2] - cg[2]};
    o[0] = vel[0] + (int32_t)(((int64_t)angVel[1] * r[2] - (int64_t)angVel[2] * r[1]) >> 12);
    o[1] = vel[1] + (int32_t)(((int64_t)angVel[2] * r[0] - (int64_t)angVel[0] * r[2]) >> 12);
    o[2] = vel[2] + (int32_t)(((int64_t)angVel[0] * r[1] - (int64_t)angVel[1] * r[0]) >> 12);
}

void Vehicle::setToPhysics(bool on) {   // cPhysical::SetToPhysics
    if (attachedTo_) return;
    if (on && !physics_) {
        physics_ = true;
        for (int k = 0; k < 3; ++k) cgWorld_[k] = pos[k] + mulq(cgLocal_[0], right[k]) + mulq(cgLocal_[1], fwd[k]) + mulq(cgLocal_[2], up[k]);
    } else if (!on && physics_) {
        for (int k = 0; k < 3; ++k) { vel[k] = angVel[k] = force_[k] = torque_[k] = 0; }
        physics_ = false;
    }
}

void Vehicle::setToSimple(bool on) { simple_ = on; }   // cVehicle::SetToSimplePhysics

bool Vehicle::velocityBelow(int32_t tol) const {   // cPhysical::IsVelocityBelowTolerance
    int64_t t2 = ((int64_t)tol * tol) >> 12;
    int64_t s2 = (int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2];
    int32_t ry = hz - cgLocal_[2], rx = hx - cgLocal_[0], rz = hy - cgLocal_[1];
    int32_t v1 = vel[1] + (int32_t)(((int64_t)angVel[0] * ry - (int64_t)angVel[2] * rx) >> 12);
    int32_t v0 = vel[0] + (int32_t)(((int64_t)angVel[2] * rz - (int64_t)angVel[1] * ry) >> 12);
    int32_t v2 = vel[2] + (int32_t)(((int64_t)angVel[1] * rx - (int64_t)angVel[0] * rz) >> 12);
    return (((int64_t)v1 * v1 + (int64_t)v0 * v0 + (int64_t)v2 * v2) >> 12) <= t2 && s2 <= t2 * 0x1000;
}

void Vehicle::applyWorldForce(const int32_t pIn[3], const int32_t fIn[3], int type) {
    // cWheeledVehicle::ApplyWorldForce: in simple physics, tyre/impact forces are flat and act at the CG height
    int32_t p[3] = {pIn[0], pIn[1], pIn[2]}, f[3] = {fIn[0], fIn[1], fIn[2]};
    if (simple_) {
        if (type == 2 || type == 4 || type == 8) {
            f[2] = 0;
            int32_t cg[3];
            worldCG(cg);
            p[2] = cg[2];
        } else setToSimple(false);
    }
    // cVehicle::ApplyWorldForce -> cPhysical::ApplyWorldForce
    setToPhysics(true);
    if (!mass_) return;
    int32_t cg[3];
    worldCG(cg);
    int32_t r[3] = {p[0] - cg[0], p[1] - cg[1], p[2] - cg[2]};
    if (r[0] || r[1] || r[2]) {
        // (the game keeps torque and angular velocity negated - F x r and v + r x w; this port uses the usual
        // r x F and v + w x r throughout)
        torque_[0] += (int32_t)(((int64_t)r[1] * f[2] - (int64_t)r[2] * f[1]) >> 12);
        torque_[1] += (int32_t)(((int64_t)r[2] * f[0] - (int64_t)r[0] * f[2]) >> 12);
        torque_[2] += (int32_t)(((int64_t)r[0] * f[1] - (int64_t)r[1] * f[0]) >> 12);
    }
    for (int k = 0; k < 3; ++k) force_[k] += f[k];
}

void Vehicle::recalcKinematics() {   // cPhysical::RecalcKinematics
    if (!mass_) return;
    if (torque_[0] || torque_[1] || torque_[2]) {
        for (int i = 0; i < 3; ++i) {
            float a = invIWorld_[i][0] * torque_[0] + invIWorld_[i][1] * torque_[1] + invIWorld_[i][2] * torque_[2];
            angVel[i] += (int32_t)(((int64_t)lroundf(a) * 0x11) >> 9);
        }
        torque_[0] = torque_[1] = torque_[2] = 0;
    }
    if (force_[0] || force_[1] || force_[2]) {
        for (int i = 0; i < 3; ++i) {
            int64_t a = (int64_t)invMass_ * force_[i];
            int32_t ai = (int32_t)(a >> 12);
            accel_[i] = ai;
            vel[i] += (int32_t)((((a * 0x100000) >> 32) + (int64_t)ai * 0x10) >> 9);
            force_[i] = 0;
        }
    }
    // cVehicle::RecalcKinematics (+0x9A3, Vehicle::SetAutoLevel): tilted (up z 0xF32 or less), it spins back upright.
    // The original's spin is the port's negated (see applyWorldForce).
    if (autoLevel && up[2] <= 0xF32) {
        const int32_t a = (int32_t)(((int64_t)(int16_t)-up[1] * 0xFCD00000LL) >> 32), b = (int32_t)(((int64_t)up[0] * 0xFCD00000LL) >> 32);
        const int32_t wx = -angVel[0], wy = -angVel[1];
        const int32_t dot = (int32_t)(((int64_t)a * wx + (int64_t)b * wy) >> 12);
        const int32_t t = (int32_t)((0x100000000000LL - (int64_t)dot * 0xD0000000LL) >> 32);
        angVel[0] = -(wx + (int32_t)(((int64_t)t * a) >> 12));
        angVel[1] = -(wy + (int32_t)(((int64_t)t * b) >> 12));
    }
}

void Vehicle::integrateStep(int32_t dt) {   // cPhysical::Integrate
    float h = (float)((dt * 0x11) >> 9) / 4096.f;
    float wx = angVel[0] / 4096.f, wy = angVel[1] / 4096.f, wz = angVel[2] / 4096.f;
    float x = q_[0], y = q_[1], z = q_[2], w = q_[3];
    // q += 0.5 * (0, omega) * q * dt
    q_[0] += 0.5f * h * (wx * w + wy * z - wz * y);
    q_[1] += 0.5f * h * (wy * w + wz * x - wx * z);
    q_[2] += 0.5f * h * (wz * w + wx * y - wy * x);
    q_[3] += 0.5f * h * (-wx * x - wy * y - wz * z);
    int32_t k = (int32_t)(((int64_t)dt * 0x88) >> 12);
    for (int i = 0; i < 3; ++i) cgWorld_[i] += mulq(k, vel[i]);
    if (simple_) { q_[0] = 0; q_[1] = 0; }
    float l = std::sqrt(q_[0] * q_[0] + q_[1] * q_[1] + q_[2] * q_[2] + q_[3] * q_[3]);
    if (l > 0) for (float& v : q_) v /= l;
    syncFromIntegrator();
}

void Vehicle::spheres(int32_t (*out)[4], int& n) const {   // cPhysical::CalcSpheres(SSphere*)
    n = sphereCount_;
    int32_t p[3], st[3];
    for (int k = 0; k < 3; ++k) {
        p[k] = pos[k] + mulq(sphereFirst_[0], right[k]) + mulq(sphereFirst_[1], fwd[k]) + mulq(sphereFirst_[2], up[k]);
        st[k] = mulq(sphereStep_[0], right[k]) + mulq(sphereStep_[1], fwd[k]) + mulq(sphereStep_[2], up[k]);
    }
    for (int i = 0; i < n; ++i) {
        out[i][0] = p[0]; out[i][1] = p[1]; out[i][2] = p[2]; out[i][3] = sphereR_;
        for (int k = 0; k < 3; ++k) p[k] += st[k];
    }
}

void Vehicle::bboxVerts(int32_t o[8][3]) const {   // cPhysical::GetWorldBBoxVertices
    int32_t c[3];
    for (int k = 0; k < 3; ++k) c[k] = pos[k] + mulq(collOffset_[0], right[k]) + mulq(collOffset_[1], fwd[k]) + mulq(collOffset_[2], up[k]);
    static const int sg[8][3] = {{1, 1, 1}, {-1, 1, 1}, {-1, -1, 1}, {1, -1, 1}, {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}};
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 3; ++k)
            o[i][k] = c[k] + sg[i][0] * mulq(hx, right[k]) + sg[i][1] * mulq(hy, fwd[k]) + sg[i][2] * mulq(hz, up[k]);
}

int32_t Vehicle::impactTerm(const int32_t n[3], const int32_t r[3]) const {   // cPhysical::CalcImpactTerm
    if (!mass_) return 0;
    float rn[3] = {((int64_t)r[1] * n[2] - (int64_t)r[2] * n[1]) / 4096.f, ((int64_t)n[0] * r[2] - (int64_t)r[0] * n[2]) / 4096.f,
                   ((int64_t)r[0] * n[1] - (int64_t)n[0] * r[1]) / 4096.f};
    float a[3];
    for (int i = 0; i < 3; ++i) a[i] = invIWorld_[i][0] * rn[0] + invIWorld_[i][1] * rn[1] + invIWorld_[i][2] * rn[2];
    float c[3] = {(a[1] * r[2] - a[2] * r[1]) / 4096.f, (a[2] * r[0] - a[0] * r[2]) / 4096.f, (a[0] * r[1] - a[1] * r[0]) / 4096.f};
    return (int32_t)((c[0] * n[0] + c[1] * n[1] + c[2] * n[2]) / 4096.f);
}

// ============================================================================================== driving
void Vehicle::act(const Controls& yIn, bool playerDriving, Collision* col) {
    visualFrameOffset_ = 0;
    visualSource_ = 0;
    playerDriving_ = playerDriving;
    Controls y = dead_ ? Controls{} : yIn;   // a wreck does not drive
    // Engine-off mods retain steering and braking, but cannot apply propulsion in either gear direction.
    if (!engineOn && ((gear_ >= 1 && y.throttle > 0) || (gear_ < 1 && y.throttle < 0))) y.throttle = 0;
    b64_ &= 0xFFF9;   // this frame's brake / reverse
    if (physicsActive()) railBraking = false;   // (a simulated car is not on rails any more)
    if (hazards) indicators = 3;               // CommonActToSimpleAndPhysics: bit 9 sets both every frame
    rockOnSide(y, col);
    // cWheeledVehicle::Act (the driver's controls)
    b62_ = 0;
    b64_ = (uint16_t)((b64_ & 0xFFFE) | (y.noReverse ? 1 : 0));
    steerInputAbs_ = std::abs(y.steer);
    throttleAbs_ = std::abs(y.throttle);
    if (y.steerDirect) {
        b62_ = 0x20;
        steerDirect_ = y.steer;
    } else if (y.steer < 0) b62_ = 4;
    else if (y.steer > 0) b62_ = 8;
    if (y.handbrake) {
        ++handbrakeTimerHb_;
        if (std::abs(y.steer) < 0x801) b62_ |= 0x40;
        else { b62_ |= 0x10; traction_ = 0x1000; }
    } else handbrakeTimerHb_ = 0;
    if (y.burnout) {
        // the button starts one on a vehicle that allows it, slower than 2.5 units a second with its back wheels on
        // the ground and not burst (nor a stunned driver, +0x948 bit 14, which nothing sets here)
        if (canBurnout_ && velocityBelow(0x2800) && tyre_[1].onGround && !tyre_[1].burst) {
            burnout_ = 1;
            setToPhysics(true);
        }
    } else if (burnout_ == 1) {
        burnout_ = 2;   // let go: the launch window opens
    } else if (burnout_ == 2) {
        if (y.throttle > 0) {   // launched: a 12-unit kick forward, flaming tyres and cAudioManager::StartBurnout
            for (int k = 0; k < 3; ++k) vel[k] += fwd[k] * 12;
            TheSound().startBurnout(*this);
            burnout_ = 3;
            burnoutWindow_ = 0;
            tyre_[1].grip = tyre_[1].gripMax;
        } else {
            burnoutWindow_ -= 0x88;
            if (burnoutWindow_ < 0) { burnout_ = 0; burnoutPower_ = 0; }
            tyre_[1].grip = tyre_[1].gripMax;
        }
    } else if (burnout_ == 3 && y.throttle <= 0) {
        burnout_ = 0;
        burnoutPower_ = 0;
    }
    int32_t th = y.throttle;
    if (gear_ < 1) {
        if (th < 1) {
            if (th < 0 && !(b64_ & 1)) { b64_ |= 4; b62_ |= 1; }   // reverse gear: "back" drives
        } else b62_ |= 2;
    } else if (th < 1) {
        if (th < 0) {
            b64_ |= 2; b62_ |= 2;
            if (bike_ && playerDriving) {   // a bike's rider braking: 0x80, and less traction when steering too
                b62_ |= 0x80;
                if (std::abs(y.steer) > 0x800) traction_ = 0xB33;
            }
        }
    } else b62_ |= 1;
    if (!tyre_[0].onGround && !tyre_[1].onGround) b62_ &= 0xFE;   // no gas in the air
    // cWheeledVehicle::Process: the low-gear steering grip (0xB48) and the reverse-handbrake timer (0xB4E)
    if ((int8_t)gear_ < 2 && !(b62_ & 0x90) && (b62_ & 0xC)) lowGearGrip_ = 0;
    else lowGearGrip_ = std::min(lowGearGrip_ + 0x200, 0x1000);
    if (gear_ == -1 && (b62_ & 0xD) == 1) handbrakeTimer_ = (int16_t)std::min(handbrakeTimer_ + 10, 300);
    else handbrakeTimer_ = (int16_t)std::max(handbrakeTimer_ - 6, 0);
    if (!physics_ && b62_ == 0) {   // parked and nobody touches it: nothing to do
        for (Tyre& t : tyre_) { t.skid = t.spinning = t.slide = t.rimSparks = false; }
    } else updatePhysics(col, y);
    if (bike_) bikeAct(y);
    hitBehind = headOnBump = hardHit = false;   // (the driving tasks have read them, cVehicle::ProcessAlways for +0x962)
}

// ============================================================================================== bikes
bool Vehicle::bikeLeaning() const {   // cBike::IsLeaning
    return speed() < 0x4000 && !bikeThrottle_ && seatUser[0] != -1 && bikeMounted;
}

void Vehicle::bikeAct(const Controls& y) {   // cBike::Act (after cWheeledVehicle::Act)
    int32_t sp = speed();
    int32_t sp20 = (int32_t)((((int64_t)sp << 32) / 0x14000) >> 20);   // speed / 20
    // the foot-down lean while stopped
    if (bikeLeaning()) { if (bikeKick_ < 0x800) bikeKick_ += 0xF5; }
    else if (bikeKick_ > 0) bikeKick_ -= 0xF5;
    bikeThrottle_ = y.throttle != 0;
    // lean into the turn: steer x 1.3 x min(speed / 20, 1) on the ground, eased at 0.2 a frame
    int64_t want = collided_ ? ((int64_t)y.steer * 0x14CC00000LL) >> 32 : 0;
    int64_t f = sp20 < 0x1001 ? ((int64_t)sp20 << 32) >> 12 : 0x100000000LL;
    bikeLean_ += (int32_t)(((int64_t)(int32_t)((f * want - ((int64_t)(uint32_t)bikeLean_ << 32)) >> 32) * 0x333) >> 12);
    if (gear_ == -1) {
        if (tyre_[0].spin < -0x18000) tyre_[0].spin = -0x18000;
        if (tyre_[1].spin < -0x18000) tyre_[1].spin = -0x18000;
    }
    // wheelies / stoppies: a pitch spring pushed by the forward acceleration
    int32_t dv[3] = {vel[0] - bikePrevVel_[0], vel[1] - bikePrevVel_[1], vel[2] - bikePrevVel_[2]};
    for (int k = 0; k < 3; ++k) bikePrevVel_[k] = vel[k];
    bikePitchPrev_ = bikePitch_;
    int32_t acc = (int32_t)(((int64_t)fwd[0] * dv[0] + (int64_t)fwd[1] * dv[1] + (int64_t)fwd[2] * dv[2]) >> 12);
    auto toAngle = [](int32_t rad) { return (int)((int32_t)(((int64_t)rad * 0x28BE630) >> 8) >> 16); };
    auto push = [](int64_t t) { int64_t l = (t << 37) - (t << 33); return (int32_t)(((l >> 28) + (l >> 32)) >> 9); };
    int32_t accTerm = (int32_t)(((int64_t)-acc * 0x1F00000) >> 32);
    bool straight = std::abs(bikeLean_) < 0x801 && std::abs(y.steer) <= 0x800;
    if (bikePitch_ < 1) {
        int a = toAngle(bikePitch_ + 0x1000);   // (+0x1666 / +0x99A while leaning back / forward: no such input here)
        int32_t c = fastsin(a + 0x4000), sn = fastsin(a);
        int64_t t = straight && collided_ ? (((int64_t)sn * 0x37) >> 12) + (((int64_t)accTerm * c) >> 12) : 0x7A;
        bikePitchV_ += push(t);
        int32_t p = bikePitchV_ + bikePitch_;
        bikePitch_ = p;
        if (p >= 1) {
            if (bikePitchV_ >= 1) { bikePitchV_ = 0; bikePitch_ = 0; p = 0; }
            else p = bikePitch_;
        }
        if (p < -0xE66) { bikePitch_ = -0xE66; if (bikePitchV_ < 0) bikePitchV_ = 0; }
        else if (p > 0) {
            if ((uint32_t)p < 0x11E) { bikePitch_ = 0; bikePitchV_ = 0; }
            else bikePitch_ = p - 0x11E;
        }
    } else {
        int a = toAngle(bikePitch_ - 0xB64);
        int32_t c = fastsin(a + 0x4000), sn = fastsin(a);
        int64_t t = straight ? ((((int64_t)sn * 0x3700000) >> 21) >> 12) + (((int64_t)accTerm * c) >> 12) : -0x7A;
        bikePitchV_ += push(t);
        int32_t p = bikePitch_ + bikePitchV_ - 0xCC;
        bikePitch_ = p;
        if (p < 1) { bikePitch_ = 0; if (bikePitchV_ < 0) bikePitchV_ = 0; }
        else if ((uint32_t)p > 0xB64) { bikePitch_ = 0xB64; if (bikePitchV_ > 0) bikePitchV_ = 0; }
    }
    bool abandoned = seatUser[0] == -1;
    // no throttle and slow: the rider stops it (an empty bike still standing is left alone)
    if (!bikeThrottle_ && sp < 0x4199) {
        bool skip = false;
        if (abandoned) {
            if (up[2] > 0x146) skip = true;
            else setToPhysics(false);
        }
        if (!skip) for (int k = 0; k < 3; ++k) { vel[k] = 0; angVel[k] = 0; }
    }
    if (!abandoned) {
        bikeAbandoned_ = false;
        // keep it upright: roll back against the tilt (slow, or on the ground in full physics)
        if ((sp < 0x2000 || (!simple_ && collided_)) && up[2] < 0xFD7) {
            setToPhysics(true);
            if (std::abs(fwd[2]) <= 0x198) {
                int32_t k3 = right[2] * 3;
                for (int k = 0; k < 3; ++k) angVel[k] += (int32_t)(((int64_t)fwd[k] * k3) >> 12);   // (the game's -=: its spin is negated)
            }
        }
    } else {
        // bailed out of at speed: once it slows down it falls over to the side it leans to
        if (!bikeAbandoned_) { bikeAbandoned_ = true; bikeFastAbandoned_ = sp > 0x4000; }
        int64_t sp2 = (int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2];
        if (physics_ && collided_ && bikeFastAbandoned_ && (sp2 >> 12) <= 0x3FFFFFF && std::abs(fwd[2]) <= 0x7FF) {
            simple_ = false;
            int32_t t = right[2] < 0 ? 0xB33 : -0xB33;
            int32_t k2 = up[2] < 0x334 ? t : (t * 0x2249) >> 12;
            for (int k = 0; k < 3; ++k) angVel[k] += (int32_t)(((int64_t)fwd[k] * k2) >> 12);   // (negated spin)
        }
    }
}

void Vehicle::riderRenderPos(int32_t upper[3], int32_t legs[3]) const {   // cBike::GetPedRenderPos (model space x 1.3)
    float M[16];
    modelMatrix(M);
    int32_t sy = seatOff_[0][1];
    const float u[3] = {0, sy / 4096.f, 0x1333 / 4096.f}, l[3] = {0, (sy + 0xE00) / 4096.f, 0xC00 / 4096.f};
    for (int k = 0; k < 3; ++k) {
        upper[k] = (int32_t)((M[k] * u[0] + M[4 + k] * u[1] + M[8 + k] * u[2] + M[12 + k]) * 4096.f);
        legs[k] = (int32_t)((M[k] * l[0] + M[4 + k] * l[1] + M[8 + k] * l[2] + M[12 + k]) * 4096.f);
    }
}

void Vehicle::riderRenderBasis(float out[9]) const {
    float matrix[16]; modelMatrix(matrix);
    for (int i = 0; i < 3; ++i) {
        const float length = std::sqrt(matrix[4*i]*matrix[4*i] + matrix[4*i+1]*matrix[4*i+1] + matrix[4*i+2]*matrix[4*i+2]);
        for (int k = 0; k < 3; ++k) out[3*i+k] = matrix[4*i+k] / length;
    }
}

bool Vehicle::isCarInWater(int32_t& waterZ, int32_t groundZ, bool isLake) const {   // cWheeledVehicle::IsCarInWater
    if (simple_) {
        waterZ = 0;
        return false;
    }
    waterZ = isLake ? (int32_t)0xFFFFD800 : (int32_t)0xFFFF8800;   // -2.5 lake, -7.5 sea
    int32_t verts[8][3];
    bboxVerts(verts);
    const int32_t threshold = waterZ - 0x4CC;
    bool anyBelow = false;
    for (int i = 0; i < 8; ++i) {
        if (verts[i][2] < threshold) { anyBelow = true; break; }
    }
    return anyBelow && waterZ >= groundZ;
}

bool Vehicle::isCarInWater(int32_t& waterZ, Collision* col) const {
    if (simple_ || !col || !col->ok()) {
        waterZ = 0;
        return false;
    }
    const Collision::Ground g = col->ground(pos[0] / 4096.f, pos[1] / 4096.f, pos[2] / 4096.f);
    return isCarInWater(waterZ, (int32_t)std::lround(g.z * 4096.f), g.lake);
}

void Vehicle::onEnteringWater() {   // cVehicle::OnEnteringWater
    // Not ported: cVehicleModelInstance::SetAlpha(0x1F, true, ...) (vehicle alpha fade is not in the renderer)
    if (signalTakeDown) signalTakeDown(*this, false, signalTakeDownContext);
}

void Vehicle::setInWater(bool on) {   // cEntity::SetInWater
    const bool prev = inWater;
    inWater = on;
    if (on && !prev) {
        gEventManager().event(inWaterCallbacks);   // before the vtable +0x198
        onEnteringWater();
    } else if (!on && prev) gEventManager().event(outOfWaterCallbacks);
}

void Vehicle::updateIsInWater(int32_t waterZ) {   // cWheeledVehicle::UpdateIsInWater
    const int32_t bottomZ = pos[2] - hz;
    setToSimple(false);
    const int32_t refZ = bottomZ + 0x800;
    const int32_t depth = refZ - waterZ;
    int32_t submerged = (int32_t)(((int64_t)depth * -0x800LL) >> 12);
    if (submerged < 0) submerged = 0;
    else if (submerged > 0x800) submerged = 0x800;
    // Buoyancy force: (-GravityVector * submerged >> 12) * mass >> 12 applied at world CG
    const int32_t gTerm = (int32_t)(((int64_t)(-kGravityZ) * submerged) >> 12);
    const int32_t bf[3] = {0, 0, (int32_t)(((int64_t)gTerm * mass_) >> 12)};
    int32_t cg[3];
    worldCG(cg);
    applyWorldForce(cg, bf, 1);
    // Water drag: clamp(1.0 + (refZ - waterZ) * 0.1, 0.2, 1.0)
    int32_t drag = (int32_t)((0x1000000LL + (int64_t)depth * 0x199LL) >> 12);
    if (drag < 0x333) drag = 0x333;
    else if (drag > 0x1000) drag = 0x1000;
    for (int k = 0; k < 3; ++k) {
        vel[k] = (int32_t)(((int64_t)drag * vel[k]) >> 12);
        angVel[k] = (int32_t)(((int64_t)drag * angVel[k]) >> 12);
    }
    if ((uint32_t)submerged > 0x666u) {
        siren = false;   // +0x98A
        ++waterTimer_;
        if (waterTimer_ >= 0x259) waterKillPending = true;
    } else {
        waterTimer_ = 0;
    }
}

void Vehicle::updatePhysics(Collision* col, const Controls& y) {   // cWheeledVehicle::UpdatePhysics
    int32_t waterZ = 0;
    if (isCarInWater(waterZ, col)) {
        if (!inWater) {
            // Not ported: +0x6E bit 2 (script no-collision flag) guard before Explosion::AddExplosion type 8
            waterSplashed = true;
            engineOn = false;   // +0x9FF
        }
        setInWater(true);
        if (health_ != 0) setHealth(0x4F, true);
        updateSteering();
        updateEngine();
        updateTyres(col);
        burnoutPower_ = 0;
        burnout_ = 0;
        calcForces();
        handleSettling(col);
        updateIsInWater(waterZ);
        damageWobble();
        return;
    }
    setInWater(false);
    updateSteering();
    if (y.alignToMotion &&
        (int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2] >= 0x190000001LL) {
        // over 20 units a second: the back wheels lose their grip, the nose lifts, and the spin turns the body
        // towards where it is going, the gap between the two headings (the body's forward, +0x156 / +0x158, and the
        // motion's) taken within a quarter turn (Q12 angles, a turn 2^28)
        tyre_[1].grip = 0;
        tiltV_ += 0x28;
        const int32_t facing = atan2q((int16_t)-fwd[0], (int16_t)-fwd[1]);
        const int32_t motion = atan2q(-vel[0], -vel[1]);
        const uint32_t f = (uint32_t)(int32_t)(int16_t)facing << 12, m = (uint32_t)(int32_t)(int16_t)motion << 12;
        uint32_t gap = (uint32_t)((int32_t)(int16_t)facing - (int32_t)(int16_t)motion) << 12;
        if ((int32_t)gap >= 0x4000000) gap = 0x4000000;
        uint32_t lo = m + ((f - m - gap + 0x7FFFFFF) & 0xF8000000u);
        int32_t below = (int32_t)(f - lo);
        if (below <= (int32_t)0xFC000000) below = (int32_t)0xFC000000;
        const uint32_t hi = f + (((uint32_t)below - (f - lo) + 0x7FFFFFF) & 0xF8000000u);
        angVel[2] += (int32_t)(hi - lo) >> 10;   // (the game's -=: its spin is negated)
    }
    updateEngine();
    updateTyres(col);
    if (burnout_ == 3) {   // the flames burn the build-up down and pitch the nose up
        burnoutPower_ -= 0x43;
        tiltV_ -= 0xA3;
        if (burnoutPower_ < 0) burnout_ = 0;
    } else if (burnout_ == 1) burnout();
    if (gear_ == -1) { burnoutPower_ = 0; burnout_ = 0; }
    if (y.throttle <= -0x1001) {   // braking harder than full: the speed goes as well, 4187 - 91 x the brake a frame
        const int32_t keep = (int32_t)(((int64_t)y.throttle * 0x5B00000 + 0x105B00000000LL) >> 32);
        for (int k = 0; k < 3; ++k) vel[k] = mulq(keep, vel[k]);
    }
    calcForces();
    if (physics_ && !(b62_ & 3) && simple_) {
        // CanCarComeOutOfPhysicsMode: never in the middle of a burnout
        bool resting = tyre_[0].onGround && tyre_[1].onGround && !(b62_ & 3) && burnout_ != 1;
        if (!velocityBelow(0x1666) || std::abs(tyre_[1].spin) > 0x3000 || std::abs(tyre_[0].spin) > 0x3000 || !resting) {
            if (velocityBelow(0x3000)) {
                for (int k = 0; k < 3; ++k) { vel[k] = mulq(vel[k], 0xF33); angVel[k] = mulq(angVel[k], 0xF33); }
                tyre_[0].spin = mulq(tyre_[0].spin, 0xF33);
                tyre_[1].spin = mulq(tyre_[1].spin, 0xF33);
            }
        } else setToPhysics(false);
    }
    handleSettling(col);
    damageWobble();
}

void Vehicle::damageWobble() {   // cWheeledVehicle::DamageWobble
    // a car at health 159 or below rattles while it is in contact: a random kick to the body's wobble that grows
    // with the damage and the speed (up to 30 units a second), at most 0x24
    if (health_ > 0x9F || !collided_) return;
    const int64_t speed2 = ((int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2]) >> 12;
    const int32_t s = (int32_t)std::min<int64_t>(speed2, 0x384000);
    const int64_t scaled = ((int64_t)(uint32_t)(0xA0000 - (health_ << 12)) * (s >> 9) * 5) >> 21;
    const int32_t w = (int32_t)(((int64_t)(int32_t)scaled * 0x7A) >> 12);
    const int32_t amount = w > 0x7A ? 0x24 : (int32_t)(((int64_t)w * 0x4CC) >> 12);
    if (amount >= 1) wobbleV_ += (int32_t)Rand32Critical((uint32_t)(2 * amount)) - amount;
}

void Vehicle::burnout() {   // cWheeledVehicle::Burnout, cBike::Burnout
    setToPhysics(true);
    tyre_[1].spinning = true;
    burnoutPower_ = std::min(burnoutPower_ + 0x1B, 0x1000);
    burnoutWindow_ = 0x800;
    // cBike::Burnout steers with the stick (+0xB62 bits 2 / 3) instead of the wheel angle, 2.5 units behind and
    // along (+-0.13, 0.9)
    const bool left = bike_ ? (b62_ & 4) != 0 : steerAngle_ <= -0xCD;
    const bool rightTurn = bike_ ? !left && (b62_ & 8) : steerAngle_ >= 0xCD;
    if (left || rightTurn) {
        // steering swings the back round: a push 3.5 units behind the car, along (+-0.43, 0.9) of its frame, of
        // the torque over the length (at most 1200), x0.3 for light vehicles; the back wheels lose their grip
        const int32_t across = bike_ ? 0x214 : 0x6E1, behind = bike_ ? -0x2800 : -0x3800;
        const int32_t side = left ? across : -across;
        int32_t at[3], dir[3], force[3];
        for (int k = 0; k < 3; ++k) {
            at[k] = pos[k] + (int32_t)(((int64_t)fwd[k] * behind) >> 12);
            dir[k] = (int32_t)(((int64_t)side * right[k] + (int64_t)0xE66 * fwd[k]) >> 12);
        }
        int32_t f = hy ? (int32_t)(((int64_t)maxTorque_ << 11) / hy) : 0x4B0000;
        if (f >= 0x4B0000) f = 0x4B0000;
        if (mass_ < 0xC00) f = (int32_t)(((int64_t)f * 0x4CC) >> 12);
        tyre_[1].grip = 0;
        for (int k = 0; k < 3; ++k) force[k] = (int32_t)(((int64_t)dir[k] * f) >> 12);
        applyWorldForce(at, force, 2);
    }
    if (!velocityBelow(0x19000)) burnout_ = 0;   // too fast: it has become a drive
}

void Vehicle::updateSteering() {   // cWheeledVehicle::UpdateSteering
    if (b62_ & 0x20) {   // steered directly: the steer of half the lock, not limited
        steerAngle_ = mulq(steerDirect_, (steerLock_ < 0 ? steerLock_ + 1 : steerLock_) >> 1);
        return;
    }
    int32_t rate = tyre_[1].spin == 0 ? steerLock_ : mulq(steerRate_, steerInputAbs_ ? steerInputAbs_ : 0x1000);
    int32_t a;
    if (b62_ & 4) a = std::min(steerAngle_, 0) - rate;
    else if (b62_ & 8) a = std::max(steerAngle_, 0) + rate;
    else a = 0;
    int32_t lim;
    if (gear_ < 0) lim = 0xF5B;
    else {
        int32_t lock = steerLock_ < 0 ? steerLock_ + 1 : steerLock_;
        int64_t t = ((int64_t)speed() * 0x399900000LL) & (int64_t)0xFFFFFFFF00000000ULL;
        int64_t red = (t / 0x19BE) >> 20;
        lim = (int32_t)(((int64_t)(lock >> 1) * 0x1000 - red * steerSpeedRed_) >> 12);
        lim = std::max(lim, 0);
    }
    if (tyre_[0].burst) lim >>= 1;
    steerAngle_ = std::clamp(a, -lim, lim);
}

int32_t Vehicle::finalDriveRatio() const {   // CEngine::CalculateFinalDriveRatio (no overdrive)
    int32_t f = finalDrive_;
    if (tyre_[0].burst || tyre_[1].burst) f <<= 1;
    if (b64_ & 0x100) f = mulq(f, 0xE66);
    return f;
}

static int32_t torqueCurve(int64_t r) {   // CEngine: ((1.8 r - 4.5) r + 2.2) r + 0.5, r = rpm / max rpm
    int64_t r20 = r * 0x100000;
    int64_t a = (r * 0x1CCD00000LL - 0x480000000000LL) >> 32;
    int64_t b = (a * r20 + 0x233300000000LL) >> 32;
    return (int32_t)((b * r20 + 0x80000000000LL) >> 32);
}

void Vehicle::updateEngine() {   // CEngine::Update
    driveForce_ = 0;
    if (shiftDelay_) { --shiftDelay_; return; }
    int64_t gr = gear_ + 1 >= 0 && gear_ + 1 < 8 ? TheGameplayTables().gearRatio[gear_ + 1] : 0;
    int32_t fd = finalDriveRatio();
    int64_t ratio = (gr * fd) >> 32;
    int64_t spin = mulq(tyre_[1].spin, 0x98C9) + mulq(tyre_[0].spin, 0x98C9);
    int32_t rpm = (int32_t)((ratio * spin) >> 13);
    rpm_ = rpm;
    if (maxRpm_ < rpm) rpm_ = maxRpm_;
    else if (rpm < 0x3E8000) rpm_ = 0x3E8000;
    int64_t r = maxRpm_ ? ((((int64_t)(uint32_t)rpm_ << 32) / maxRpm_) << 12) >> 32 : 0;
    if (b62_ & 1) {   // gas
        int64_t t = (int64_t)maxTorque_ * torqueCurve(r);
        int64_t t44 = (t & 0x80000000000LL) ? (int64_t)(((uint64_t)t & 0xFFFFFFFF000ULL) << 8) | (int64_t)0xFFF0000000000000ULL
                                             : (int64_t)(((uint64_t)t & 0xFFFFFFFF000ULL) << 8);
        int32_t g = (int32_t)((t44 * ratio) >> 32);
        int64_t f = (int64_t)(int32_t)(((int64_t)throttleAbs_ * g * 0x100000) >> 32) * 0x1000;   // x 0xB38 (1.0)
        driveForce_ = (int32_t)(f >> 12);
        // a damaged vehicle has half its power from health 79 down, a fifth once it burns (29 and below)
        if (health_ <= 0x4F) driveForce_ = health_ > 0x1D ? driveForce_ >> 1 : (int32_t)(((int64_t)driveForce_ * 0x333) >> 12);
        if (burnout_ == 3) driveForce_ = mass_ > 0xBFF ? (int32_t)(((int64_t)driveForce_ * 0xA000) >> 12) : driveForce_ << 2;
        else if (b64_ & 0x100) driveForce_ <<= 2;
    } else if (!(b62_ & 2)) {   // coasting: engine braking
        int64_t c = ((int64_t)maxTorque_ * torqueCurve(r)) >> 12;
        int64_t v = (-0x5100000000LL - (c << 32)) >> 12;
        driveForce_ = (int32_t)(((int64_t)(int32_t)((v * ratio) >> 32) * engK10_) >> 12);
    }
    handleGearChange();
}

void Vehicle::handleGearChange() {   // CEngine::HandleGearChange
    if (shiftDelay_) return;
    if (burnout_ == 1) { gear_ = 1; return; }   // a burnout holds first gear: the brake cannot select reverse
    bool slowBraking = (b62_ & 2) && speedUnits(speed()) < 0x1C000;
    int32_t half = maxRpm_ >> 1;
    if (gear_ < 1) {
        if (rpm_ < half && slowBraking) {
            int8_t g = (int8_t)(gear_ + 1);
            if ((g & 0xFE) == 0) g = 1;
            gear_ = g;
            shiftDelay_ = 2;
        }
        return;
    }
    if (numGears_ != gear_ && mulq(maxRpm_, 0xE66) <= rpm_) { ++gear_; shiftDelay_ = 2; }
    if (half < rpm_) return;
    if (gear_ == 1) {
        if (!slowBraking || (b64_ & 1)) return;
        gear_ = -1;
    } else --gear_;
    shiftDelay_ = 2;
}

void Vehicle::updateTyres(Collision* col) {   // cWheeledVehicle::UpdateTyres
    if (!(b62_ & 0x90)) traction_ = std::max(traction_ - 0x333, 0);
    for (Tyre& t : tyre_) {
        tyreGroundContact(t, col);
        tyreForces(t);
        t.grip = std::min(t.gripMax, t.grip + (t.gripMax >> 4));
        tyreVelocity(t);
    }
}

void Vehicle::tyreGroundContact(Tyre& t, Collision* col) {   // CTyre::CalcGroundContact
    int32_t w[3];
    for (int k = 0; k < 3; ++k) w[k] = pos[k] + mulq(t.axleY, fwd[k]);
    if (simple_ && t.onGround && ((groundSkip_ + frameCounter_) & 3) != 0) {
        t.contact[0] = w[0]; t.contact[1] = w[1]; t.contact[2] = w[2];
        t.normal[0] = 0; t.normal[1] = 0; t.normal[2] = 0x1000;
        return;
    }
    Collision::Ground g{0, 0, {0, 0, 1}};
    if (col && col->ok()) g = col->ground(w[0] / 4096.f, w[1] / 4096.f, (w[2] + 0x1000) / 4096.f);
    int32_t gz = (int32_t)lroundf(g.z * 4096.f);
    int32_t d = w[2] - gz;
    t.contact[0] = w[0]; t.contact[1] = w[1]; t.contact[2] = gz;
    for (int k = 0; k < 3; ++k) t.normal[k] = (int32_t)lroundf(g.normal[k] * 4096.f);
    bool adjust;
    if (d < 1) { t.onGround = false; adjust = true; }
    else { t.onGround = d < 0x4CC; adjust = d >= 0x4CC; }
    if (adjust) {
        int32_t tilt = (int32_t)(((int64_t)hx * right[2]) >> 12);
        t.onGround = d + tilt < 0x4CC;
        if (d + tilt >= 0x4CC) t.onGround = d - tilt < 0x4CC;
    }
    int32_t upN = (int32_t)lroundf(rot_[2][0] * 4096.f) * t.normal[0] + (int32_t)lroundf(rot_[2][1] * 4096.f) * t.normal[1] +
                  (int32_t)lroundf(rot_[2][2] * 4096.f) * t.normal[2];
    if (upN < 0x800000) t.onGround = false;
}

void Vehicle::tyreForces(Tyre& t) {   // CTyre::CalcForces
    t.skid = t.spinning = t.slide = t.rimSparks = false;
    if (!t.onGround) return;
    if (t.burst && (int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2] > 0x64000000LL)
        t.rimSparks = true;
    int32_t F[3] = {fwd[0], fwd[1], fwd[2]}, R[3] = {right[0], right[1], right[2]};
    if (t.front && steerAngle_ != 0) {
        int a = (int)(((int64_t)steerAngle_ * 0x28BE630) >> 8) >> 16;
        int c = fastsin(a + 0x4000), s = fastsin(a);
        for (int k = 0; k < 3; ++k) {
            int16_t f = (int16_t)((int16_t)((s * R[k]) >> 12) + (int16_t)((c * F[k]) >> 12));
            int16_t r = (int16_t)((int16_t)((c * R[k]) >> 12) - (int16_t)((s * F[k]) >> 12));
            F[k] = f; R[k] = r;
        }
    }
    int32_t v[3];
    velocityAt(t.contact, v);
    int32_t slip[3];
    for (int k = 0; k < 3; ++k) slip[k] = (int32_t)(((int64_t)(int32_t)(((int64_t)t.spin * F[k] * 0x100000) >> 32) * wheelRadius_) >> 12) - v[k];
    int32_t share = t.front ? weightFront_ : 0x1000 - weightFront_;
    int32_t load = (int32_t)(((int64_t)mass_ * share * 0x100000) >> 32);
    int64_t maxF = ((int64_t)load * t.grip) >> 12;
    int32_t mag = (int32_t)isqrt((int64_t)slip[0] * slip[0] + (int64_t)slip[1] * slip[1] + (int64_t)slip[2] * slip[2]);
    int32_t limit = (int32_t)(((int64_t)(int32_t)(((maxF << 37) - (maxF << 33)) >> 32) * sticky_) >> 12);
    int64_t f[3];
    if (limit < mag) {   // sliding: the force is capped
        for (int k = 0; k < 3; ++k) f[k] = (int64_t)(int32_t)((((int64_t)slip[k] << 32) / mag) >> 20) * limit;
        t.slide = true;
    } else for (int k = 0; k < 3; ++k) f[k] = (int64_t)load * slip[k];
    int32_t fx = (int32_t)(f[0] >> 12) >> 4, fy = (int32_t)(f[1] >> 12) >> 4, fz = (int32_t)(f[2] >> 12) >> 4;
    if (!t.front && 0x8000 < mag) {
        if (!(b64_ & 0x100)) { if (0x10000 < mag) t.spinning = true; }
        else if (sticky_ * 16 < mag) t.spinning = true;
    }
    int32_t along = (int32_t)(((int64_t)F[0] * fx + (int64_t)F[1] * fy + (int64_t)F[2] * fz) >> 12);
    int32_t side = (int32_t)(((int64_t)fy * R[1] + (int64_t)fx * R[0] + (int64_t)fz * R[2]) >> 12);
    if (traction_ != 0) {
        int64_t tq = (int64_t)traction_ * 0x100000;
        along = mulq((int32_t)((tq * (t.k0 - 0x1000) + 0x100000000000LL) >> 32), along);
        side = mulq((int32_t)((tq * (t.k4 - 0x1000) + 0x100000000000LL) >> 32), side);
    }
    int32_t s1 = (int32_t)(((int64_t)(handbrakeTimer_ * (lowGearGrip_ - 0x1000)) * 0xD00000 + 0x100000000000LL) >> 32);
    int32_t sideScale = (int32_t)(((int64_t)s1 * (t.k18 - 0x1000) * 0x100000 + 0x100000000000LL) >> 32);
    int32_t sf[3];
    for (int k = 0; k < 3; ++k) sf[k] = mulq(sideScale, (int32_t)(((int64_t)R[k] * side * 0x100000) >> 32));
    if (gear_ == -1 && lowGearGrip_ < 0x400 && handbrakeTimer_ > 0x32 && std::abs(along * 2) < std::abs(side))
        for (int k = 0; k < 3; ++k) sf[k] = mulq(sf[k], 0x66);
    for (int k = 0; k < 3; ++k) t.force[k] = sf[k] + mulq(along, F[k]);
    if (t.burst) for (int k = 0; k < 3; ++k) t.force[k] = mulq(t.force[k], 0xE66);
    t.torqueFb = wheelRadius_ ? (int32_t)(((int64_t)along * 30) / wheelRadius_) << 12 : 0;
}

void Vehicle::tyreVelocity(Tyre& t) {   // CTyre::ProcessTyreVelocity
    if ((b62_ & 0xD0) && t.front && wheelRadius_) {   // handbrake: the front wheels follow the ground
        int64_t v = ((int64_t)vel[0] * fwd[0] + (int64_t)vel[1] * fwd[1] + (int64_t)vel[2] * fwd[2]) * 0x100000;
        tyre_[0].spin = (int32_t)(((v & (int64_t)0xFFFFFFFF00000000ULL) / wheelRadius_) >> 20);
    }
    int64_t brakeT = 0;
    if (b62_ & 2) {
        int32_t split = t.front ? brakeSplit_ : 0x1000 - brakeSplit_;
        int32_t b = mulq(throttleAbs_, (int32_t)(((int64_t)brakeForce_ * split * 0x100000) >> 32));
        brakeT = gear_ >= 0 ? b * 5 : b * -5;
    }
    int32_t dsplit = t.front ? driveSplit_ : 0x1000 - driveSplit_;
    int64_t torque = ((int64_t)driveForce_ * dsplit + brakeT * -0x1000) >> 12;
    if (t.onGround) torque = (int32_t)torque - t.torqueFb;
    int32_t share = t.front ? weightFront_ : 0x1000 - weightFront_;
    int64_t inertia = ((int64_t)mass_ * share * 0x100000) >> 32;
    int64_t dw = inertia ? (int64_t)(((uint64_t)torque << 32)) / inertia : 0;
    int32_t s = t.spin + (int32_t)((((int64_t)(dw << 12) >> 32) + (int64_t)(int32_t)(dw >> 20) * 0x10) >> 9);
    s = gear_ < 1 ? std::min(s, 0) : std::max(s, 0);
    if (!t.front && (b62_ & 0xD0)) s = 0;   // handbrake locks the rear wheels
    t.spin = s;
}

void Vehicle::applyTyreForce(Tyre& t) {   // cWheeledVehicle::ApplyTyreForce
    if (!t.onGround || (!t.force[0] && !t.force[1] && !t.force[2])) return;
    int32_t d = (int32_t)(((int64_t)t.normal[0] * t.force[0] + (int64_t)t.normal[1] * t.force[1] + (int64_t)t.normal[2] * t.force[2]) * 0x100000 >> 32);
    int32_t f[3];
    for (int k = 0; k < 3; ++k) f[k] = (t.force[k] - mulq(d, t.normal[k])) * 30;
    applyWorldForce(t.contact, f, 2);
}

void Vehicle::calcForces() {   // cWheeledVehicle::CalcForces
    int32_t cg[3];
    worldCG(cg);
    if (tyre_[0].onGround && tyre_[1].onGround) ++groundFrames_;
    else groundFrames_ = 0;
    if (!simple_) {
        if (groundFrames_ > 5 && std::abs(up[2] - 0x1000) < 0x28 &&
            (!meshNear_ || (b62_ != 0 && (int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2] < 0x4000001))) {
            setToSimple(true);
            vel[2] = 0;
            angVel[0] = angVel[1] = angVel[2] = 0;
        }
    } else if (!tyre_[0].onGround || !tyre_[1].onGround) setToSimple(false);
    applyTyreForce(tyre_[0]);
    applyTyreForce(tyre_[1]);
    int64_t dm = (int64_t)drag_ * -speed();
    int64_t d44 = (dm & 0x80000000000LL) ? (int64_t)(((uint64_t)dm & 0xFFFFFFFF000ULL) << 8) | (int64_t)0xFFF0000000000000ULL
                                          : (int64_t)(((uint64_t)dm & 0xFFFFFFFF000ULL) << 8);
    int32_t k = (int32_t)((d44 * 0x88) >> 32);
    int32_t df[3] = {mulq(k, vel[0]), mulq(k, vel[1]), mulq(k, vel[2])};
    applyWorldForce(cg, df, 2);
    if (!simple_) {
        int32_t gf[3] = {0, 0, mulq(kGravityZ, mass_)};
        applyWorldForce(cg, gf, 1);
    }
    collidedPrev_ = collided_;
}

void Vehicle::handleSettling(Collision* col) {   // cWheeledVehicle::HandleSettling (resting on a side or the roof)
    if (!physics_ || simple_ || !velocityBelow(0x6000) || !col || !col->ok()) { settleFrames_ = 0; return; }
    Collision::Ground g = col->ground(pos[0] / 4096.f, pos[1] / 4096.f, pos[2] / 4096.f);
    int32_t gn[3] = {(int32_t)lroundf(g.normal[0] * 4096.f), (int32_t)lroundf(g.normal[1] * 4096.f), (int32_t)lroundf(g.normal[2] * 4096.f)};
    int32_t gz = (int32_t)lroundf(g.z * 4096.f);
    const int16_t* axis[3] = {right, right, up};
    const int sgn[3] = {1, -1, -1};
    const int32_t size[3] = {hx * 2, hx * 2, hz * 2};
    for (int i = 0; i < 3; ++i) {
        int32_t d[3] = {sgn[i] * axis[i][0], sgn[i] * axis[i][1], sgn[i] * axis[i][2]};
        if ((int64_t)d[0] * gn[0] + (int64_t)d[1] * gn[1] + (int64_t)d[2] * gn[2] <= 0xF32FFF) continue;
        int32_t z = pos[2] + mulq(d[2], size[i]);
        if (std::abs(z - gz) < 0x333) {
            if (++settleFrames_ == 6) setToPhysics(false);
            return;
        }
    }
    settleFrames_ = 0;
}

// ============================================================================================== integrator
void Vehicle::integrate(Collision* col) {   // cPhysicalIntegrator::Process for this car
    ++frameCounter_;
    if (!physics_) return;
    DBG("integrate: force %d %d %d torque %d %d %d vel %.2f %.2f %.2f\n", force_[0], force_[1], force_[2], torque_[0], torque_[1], torque_[2], vel[0] / 4096.f, vel[1] / 4096.f, vel[2] / 4096.f);
    recalcKinematics();
    DBG("  after kin: vel %.2f %.2f %.2f ang %d %d %d  tyres %d %d drive %d gear %d rpm %d\n", vel[0] / 4096.f, vel[1] / 4096.f, vel[2] / 4096.f, angVel[0], angVel[1], angVel[2], tyre_[0].onGround, tyre_[1].onGround, driveForce_, gear_, rpm_ >> 12);
    if (!col || !col->ok()) { integrateStep(0x1000); return; }
    int32_t r = speed() / 0x19 + (int32_t)(((int64_t)hy * 3) >> 1);
    meshNear_ = col->meshNear(pos, speed() / 0x19 + hy * 2);
    if (!meshNear_ && simple_) {
        collided_ = true;
        simpleCollision(col);
        simpleSprings(col);
    } else {
        collided_ = false;
        fullCollision(col, meshNear_);
        fullSprings(col);
        if (simple_) collided_ = true;
    }
    (void)r;
}

void Vehicle::simpleCollision(Collision* col) {   // cPhysicalIntegrator::SimpleCollision
    Collision::Candidates cand;
    int32_t R = speed() / 0x19 + (int32_t)(((int64_t)hy * 3) >> 1);
    col->candidates(pos, R, false, cand,false);
    int32_t frac = 0x1000;
    int iters = 8;
    std::vector<Rec> recs;
    while (iters) {
        int32_t sv[3] = {cgWorld_[0], cgWorld_[1], cgWorld_[2]}, sVel[3] = {vel[0], vel[1], vel[2]}, sAng[3] = {angVel[0], angVel[1], angVel[2]};
        float sq[4] = {q_[0], q_[1], q_[2], q_[3]};
        int32_t before[6][4], after[6][4];
        int n;
        spheres(before, n);
        integrateStep(frac);
        spheres(after, n);
        int32_t best = 0x64000;
        recs.clear();
        auto add = [&](const Rec& rc) {
            if (rc.t > best) return;
            if (rc.t < best) recs.clear();
            recs.push_back(rc);
            best = rc.t;
        };
        for (const Collision::Cyl* c : cand.cyls) {
            if (playerDriving_ && c->pad != 0) continue;
            for (int i = 0; i < n; ++i) {
                int32_t a[3] = {before[i][0], before[i][1], pos[2]};
                Rec rc{};
                if (Collision::sweptSphereVCylinder(a, after[i], after[i][3], *c, rc.p, rc.n, rc.t)) add(rc);
            }
        }
        for (const Collision::Box* b : cand.boxes) {
            if (playerDriving_ && (b->flags >> 3 & 1)) continue;
            for (int i = 0; i < n; ++i) {
                int32_t a[3] = {before[i][0], before[i][1], pos[2]};
                Rec rc{};
                if (!Collision::sweptCircleVBox(a, after[i], after[i][3], hz * 2, *b, rc.p, rc.t) || rc.t < 0) continue;
                for (int k = 0; k < 3; ++k) rc.n[k] = (a[k] - rc.p[k]) + mulq(after[i][k] - a[k], rc.t);
                if (!rc.n[0] && !rc.n[1] && !rc.n[2]) continue;
                normalise(rc.n);
                add(rc);
            }
        }
        if (recs.empty()) break;
        for (int k = 0; k < 3; ++k) { cgWorld_[k] = sv[k]; vel[k] = sVel[k]; angVel[k] = sAng[k]; }
        memcpy(q_, sq, sizeof q_);
        syncFromIntegrator();
        int64_t tt = (iters <= 3 && best <= 3) ? 4 : best;
        int32_t step = (int32_t)((tt * frac) >> 12);
        integrateStep(step);
        for (const Rec& rc : recs) calcImpactEnv(rc, iters > 3 || best > 3);
        --iters;
        frac -= step;
    }
    if (iters == 0) b64_ |= 0x80;   // IntegratorFrozen
}

void Vehicle::fullCollision(Collision* col, bool) {   // cPhysicalIntegrator::FullCollision
    Collision::Candidates cand;
    int32_t R = speed() / 0x19 + (int32_t)(((int64_t)hy * 3) >> 1);
    col->candidates(pos, R, false, cand,false);
    int32_t frac = 0x1000;
    int iters = 8;
    std::vector<Rec> recs;
    bool first = true;
    while (true) {
        int32_t sv[3] = {cgWorld_[0], cgWorld_[1], cgWorld_[2]}, sVel[3] = {vel[0], vel[1], vel[2]}, sAng[3] = {angVel[0], angVel[1], angVel[2]};
        float sq[4] = {q_[0], q_[1], q_[2], q_[3]};
        int32_t before[6][4], after[6][4], vb[8][3], va[8][3];
        int n;
        spheres(before, n);
        bboxVerts(vb);
        integrateStep(frac);
        (void)first;
        spheres(after, n);
        bboxVerts(va);
        int32_t best = 0x64000;
        recs.clear();
        auto add = [&](const Rec& rc) {
            if (rc.t > best) return;
            if (rc.t < best) recs.clear();
            recs.push_back(rc);
            best = rc.t;
        };
        for (const Collision::Cyl* c : cand.cyls) {
            if (playerDriving_ && c->pad != 0) continue;
            for (int i = 0; i < n; ++i) {
                Rec rc{};
                if (Collision::sweptSphereVCylinder(before[i], after[i], after[i][3], *c, rc.p, rc.n, rc.t)) add(rc);
            }
        }
        for (const Collision::Box* b : cand.boxes) {
            if (!(playerDriving_ && (b->flags >> 3 & 1))) {
                for (int i = 0; i < n; ++i) {
                    Rec rc{};
                    if (!Collision::sweptSphereVBox(before[i], after[i], after[i][3], *b, rc.p, rc.t) || rc.t < 0) continue;
                    for (int k = 0; k < 3; ++k) rc.n[k] = (before[i][k] - rc.p[k]) + mulq(after[i][k] - before[i][k], rc.t);
                    if (!rc.n[0] && !rc.n[1] && !rc.n[2]) continue;
                    normalise(rc.n);
                    add(rc);
                }
            }
            for (int v = 0; v < 8; ++v) {   // the box corners (0x1E3)
                Rec rc{};
                if (!Collision::sweptVertVBox(vb[v], va[v], *b, rc.p, rc.n, rc.t) || rc.t < 0 || rc.n[2] <= -0xF34) continue;
                if ((int64_t)rc.n[2] * (rc.p[2] - pos[2]) + (int64_t)rc.n[0] * (rc.p[0] - pos[0]) + (int64_t)rc.n[1] * (rc.p[1] - pos[1]) >= 1) continue;
                add(rc);
            }
        }
        for (const Collision::TriRef& tr : cand.tris) {
            for (int i = 0; i < n; ++i) {
                Rec rc{};
                if (Collision::sweptSphereVTri(before[i], after[i], after[i][3], tr, rc.p, rc.n, rc.t) && rc.t >= 0) add(rc);
            }
        }
        if (!simple_) {   // the ground plane under the car (GetGroundSimple): corners going through it
            int32_t radius = (int32_t)isqrt((int64_t)hx * hx + (int64_t)hy * hy + (int64_t)hz * hz);
            Collision::Ground g = col->ground(pos[0] / 4096.f, pos[1] / 4096.f, (pos[2] + radius) / 4096.f);
            int32_t gz = (int32_t)lroundf(g.z * 4096.f);
            {
                for (int v = 0; v < 8; ++v) {
                    int32_t zb = vb[v][2], za = va[v][2];
                    if (za >= zb) continue;
                    int32_t h = zb - za, d = zb - gz;
                    if (h - d == 0 || d > h) continue;
                    Rec rc{};
                    rc.t = std::max((int32_t)((((int64_t)(uint32_t)d << 32) / h) >> 20), 0);
                    for (int k = 0; k < 3; ++k) rc.p[k] = vb[v][k] + mulq(rc.t, va[v][k] - vb[v][k]);
                    rc.n[0] = 0; rc.n[1] = 0; rc.n[2] = 0x1000;
                    rc.depth = h - d;
                    rc.surface = g.surface;
                    add(rc);
                }
            }
        }
        if (recs.empty()) break;
        if (simple_) setToSimple(false);
        for (int k = 0; k < 3; ++k) { cgWorld_[k] = sv[k]; vel[k] = sVel[k]; angVel[k] = sAng[k]; }
        memcpy(q_, sq, sizeof q_);
        syncFromIntegrator();
        int64_t tt = (iters <= 3 && best <= 3) ? 4 : best;
        int32_t step = (int32_t)((tt * frac) >> 12);
        integrateStep(step);
        for (const Rec& rc : recs) calcImpactEnv(rc, iters > 3 || best > 3);
        --iters;
        frac -= step;
        if (iters == 0) {
            if (frac > 0x800) { vel[0] = vel[1] = 0; angVel[0] = 0; }
            b64_ |= 0x80;
            return;
        }
        first = false;
    }
}

void Vehicle::calcImpactEnv(const Rec& rc, bool friction) {   // cPhysicalIntegrator::CalcImpactEnv + CalcImpact2
    int32_t cg[3];
    worldCG(cg);
    int32_t v[3];
    velocityAt(rc.p, v);
    int32_t vn = (int32_t)(((int64_t)rc.n[0] * v[0] + (int64_t)rc.n[1] * v[1] + (int64_t)v[2] * rc.n[2]) >> 12);
    int32_t vnc = vn < 0 ? vn : -4;
    int32_t r[3] = {rc.p[0] - cg[0], rc.p[1] - cg[1], rc.p[2] - cg[2]};
    if (simple_) r[2] = 0;
    int32_t den = impactTerm(rc.n, r) + invMass_;
    if (den <= 0) return;
    uint32_t u = (uint32_t)(-vnc - 0x1000);
    uint32_t u3 = u > 0xDFFF ? 0xE000 : u;
    uint32_t e = (int32_t)u >= 0 ? (uint32_t)(((uint64_t)(u3 * 0xE3E) * 0x12492493ULL) >> 32) & 0x1FFF000 : 0;
    uint64_t j = ((uint64_t)e * (uint64_t)-0x100000LL + 0x1FD700000000ULL) / (uint64_t)(uint32_t)den;
    int32_t impulse = (int32_t)((int64_t)((-j) >> 20) * vnc >> 12);
    bool noFriction = false;
    if (rc.surface != 2) {
        int64_t upn = (int64_t)lroundf(rot_[2][0] * 4096.f) * rc.n[0] + (int64_t)lroundf(rot_[2][1] * 4096.f) * rc.n[1] + (int64_t)lroundf(rot_[2][2] * 4096.f) * rc.n[2];
        if (0x800000 < upn && mass_) noFriction = true;   // the car standing on it: no friction (the tyres do that)
    }
    int32_t coef = 0xCC;
    if (std::abs(rc.n[2]) < 0x199) {   // a wall: the wheels lose grip (LoseTraction(0, 0xB33))
        tyre_[0].grip = 0;
        tyre_[1].grip = mulq(tyre_[1].grip, 0xB33);
        coef = 0;
    }
    int32_t fr[3] = {0, 0, 0};
    if (friction) {
        int32_t vt[3] = {v[0] - mulq(vnc, rc.n[0]), v[1] - mulq(vnc, rc.n[1]), v[2] - mulq(vnc, rc.n[2])};
        if (!vt[0] && !vt[1] && !vt[2]) noFriction = true;
        if (!noFriction) {
            int32_t k = (int32_t)(((int64_t)coef * -mass_) >> 12);
            for (int i = 0; i < 3; ++i) fr[i] = mulq(k, vt[i]);
        }
    }
    collided_ = true;
    int32_t j30 = impulse * 30;
    int32_t f[3] = {fr[0] + mulq(j30, rc.n[0]), fr[1] + mulq(j30, rc.n[1]), fr[2] + mulq(j30, rc.n[2])};
    DBG("  impact p %.2f %.2f %.2f n %d %d %d vn %.2f imp %.2f den %d\n", rc.p[0] / 4096.f, rc.p[1] / 4096.f, rc.p[2] / 4096.f, rc.n[0], rc.n[1], rc.n[2], vn / 4096.f, impulse / 4096.f, den);
    applyWorldForce(rc.p, f, 4);
    recalcKinematics();
    if (wheelRadius_) {   // cWheeledVehicle::OnCollisionPost: the wheels match the ground speed
        int64_t along = ((int64_t)vel[0] * fwd[0] + (int64_t)vel[1] * fwd[1] + (int64_t)vel[2] * fwd[2]) * 0x100000;
        tyre_[0].spin = (int32_t)(((along & (int64_t)0xFFFFFFFF00000000ULL) / wheelRadius_) >> 20);
    }
    if (!noFriction) {   // (not reported while resting on the surface)
        staticGeometryTakeDown(rc.n);
        onCollision(f, nullptr, rc.p);
    }
}

void Vehicle::springImpact(const Rec& rc) {   // cPhysicalIntegrator::SpringImpact
    int32_t v[3];
    velocityAt(rc.p, v);
    int32_t depth = std::min(rc.depth, 0x800);
    int32_t vn = (int32_t)(((int64_t)rc.n[0] * v[0] + (int64_t)rc.n[1] * v[1] + (int64_t)rc.n[2] * v[2]) >> 12);
    int64_t damp = (int64_t)vn * -0x64000;
    int32_t F = (int32_t)((damp < 0 ? damp : 0) >> 12) + depth * 0x80;
    if (F < 1) return;
    int32_t imp[3] = {mulq(F, rc.n[0]), mulq(F, rc.n[1]), mulq(F, rc.n[2])};
    int64_t upn = (int64_t)lroundf(rot_[2][0] * 4096.f) * rc.n[0] + (int64_t)lroundf(rot_[2][1] * 4096.f) * rc.n[1] + (int64_t)lroundf(rot_[2][2] * 4096.f) * rc.n[2];
    if (upn < 0x800001) {   // not under the car: friction along the surface
        int32_t vt[3] = {v[0] - mulq(vn, rc.n[0]), v[1] - mulq(vn, rc.n[1]), v[2] - mulq(vn, rc.n[2])};
        int32_t m = (int32_t)isqrt((int64_t)vt[0] * vt[0] + (int64_t)vt[1] * vt[1] + (int64_t)vt[2] * vt[2]);
        if (m > 0) normalise(vt);
        int32_t lim = (int32_t)(((int64_t)depth * 0x1C000) >> 12);
        m = std::min(m, lim);
        for (int k = 0; k < 3; ++k) imp[k] -= mulq(vt[k], m);
    }
    collided_ = true;
    DBG("  spring p %.2f %.2f %.2f n %d %d %d depth %.3f F %.2f vn %.2f\n", rc.p[0] / 4096.f, rc.p[1] / 4096.f, rc.p[2] / 4096.f, rc.n[0], rc.n[1], rc.n[2], depth / 4096.f, F / 4096.f, vn / 4096.f);
    int32_t f[3] = {mulq(imp[0], mass_), mulq(imp[1], mass_), mulq(imp[2], mass_)};
    applyWorldForce(rc.p, f, 4);
    recalcKinematics();
}

void Vehicle::fullSprings(Collision* col) {   // cPhysicalIntegrator::FullSpringCollision
    Collision::Candidates cand;
    int32_t R = speed() / 0x19 + (int32_t)(((int64_t)hy * 3) >> 1);
    col->candidates(pos, R, false, cand,false);
    int32_t sp[6][4], vb[8][3];
    int n;
    spheres(sp, n);
    bboxVerts(vb);
    for (const Collision::Box* b : cand.boxes)
        for (int i = 0; i < n; ++i) {
            Rec rc{};
            if (simple_) {
                int32_t c[3] = {sp[i][0], sp[i][1], pos[2]};
                if (Collision::circleVBox(c, sp[i][3] + 0x199, hz * 2, *b, rc.p, rc.n, rc.depth)) springImpact(rc);
            } else if (Collision::sphereVBox(sp[i], sp[i][3], *b, rc.p, rc.n, rc.depth)) springImpact(rc);
        }
    for (const Collision::TriRef& tr : cand.tris) {
        for (int i = 0; i < n; ++i) {
            Rec rc{};
            if (Collision::sphereVTri(sp[i], sp[i][3], tr, rc.p, rc.n, rc.depth)) {
                if (simple_) setToSimple(false);
                springImpact(rc);
            }
        }
        if (std::abs(tr.tri->n[2]) > 0x199)
            for (int v = 0; v < 8; ++v) {   // corners against walkable slopes
                int32_t a[3] = {vb[v][0] + (tr.tri->n[0] >> 1), vb[v][1] + (tr.tri->n[1] >> 1), vb[v][2] - 0x4CC + (tr.tri->n[2] >> 1)};
                int32_t b[3] = {vb[v][0], vb[v][1], vb[v][2] - 0x4CC};
                Rec rc{};
                if (!Collision::sweptVertVTri(a, b, tr, rc.p, rc.n, rc.t)) continue;
                const int32_t* V0 = tr.verts + tr.tri->v[0] * 3;
                rc.depth = (int32_t)((((int64_t)V0[0] * rc.n[0] + (int64_t)V0[1] * rc.n[1] + (int64_t)V0[2] * rc.n[2]) -
                                      ((int64_t)rc.n[0] * b[0] + (int64_t)rc.n[1] * b[1] + (int64_t)rc.n[2] * b[2])) >> 12);
                if (rc.depth > 0) {
                    if (simple_) setToSimple(false);
                    springImpact(rc);
                }
            }
    }
    for (const Collision::Cyl* c : cand.cyls)
        for (int i = 0; i < n; ++i) {
            int32_t d[3] = {sp[i][0] - c->x, sp[i][1] - c->y, (sp[i][2] - c->z) - c->h};
            if (d[2] == 0 || sp[i][2] - c->z < c->h) d[2] = 0;
            int64_t d2 = ((int64_t)d[0] * d[0] + (int64_t)d[1] * d[1] + (int64_t)d[2] * d[2]) & ~0xFFFLL;
            int64_t rr = (int64_t)sp[i][3] + c->r;
            if (d2 >= rr * rr) continue;
            normalise(d);
            Rec rc{};
            rc.n[0] = d[0]; rc.n[1] = d[1]; rc.n[2] = d[2];
            rc.depth = (sphereR_ - (int32_t)isqrt(d2)) + c->r;
            int32_t k = c->r - rc.depth;
            rc.p[0] = c->x + mulq(d[0], k); rc.p[1] = c->y + mulq(d[1], k); rc.p[2] = simple_ ? pos[2] : c->z + mulq(d[2], k);
            if (c->pad == 0) springImpact(rc);
        }
    {   // the corners float 0.3 above the ground (UseSpringCollision)
        for (int v = 0; v < 8; ++v) {
            Collision::Ground g = col->ground(vb[v][0] / 4096.f, vb[v][1] / 4096.f, (vb[v][2] + 0x1000) / 4096.f);
            int32_t gz = (int32_t)lroundf(g.z * 4096.f);
            if (gz >= 1) continue;   // (the game only springs off ground at or below 0)
            if (-0x4CC < gz - vb[v][2]) {
                Rec rc{};
                rc.depth = (gz - vb[v][2]) + 0x4CC;
                rc.n[2] = 0x1000;
                rc.p[0] = vb[v][0]; rc.p[1] = vb[v][1]; rc.p[2] = vb[v][2];
                springImpact(rc);
            }
        }
    }
}

void Vehicle::simpleSprings(Collision* col) {   // cPhysicalIntegrator::SimpleSpringCollision
    Collision::Candidates cand;
    int32_t R = speed() / 0x19 + (int32_t)(((int64_t)hy * 3) >> 1);
    col->candidates(pos, R, false, cand,false);
    int32_t sp[6][4];
    int n;
    spheres(sp, n);
    for (const Collision::Box* b : cand.boxes)
        for (int i = 0; i < n; ++i) {
            int32_t c[3] = {sp[i][0], sp[i][1], pos[2]};
            Rec rc{};
            if (Collision::circleVBox(c, sp[i][3] + 0x199, hz * 2, *b, rc.p, rc.n, rc.depth) && !(b->flags >> 3 & 1)) springImpact(rc);
        }
    for (const Collision::Cyl* c : cand.cyls)
        for (int i = 0; i < n; ++i) {
            int32_t d[3] = {sp[i][0] - c->x, sp[i][1] - c->y, 0};
            int64_t d2 = (((int64_t)d[0] * d[0] + (int64_t)d[1] * d[1]) * 0x100000 >> 20) & ~0xFFFLL;
            int64_t rr = (int64_t)sp[i][3] + c->r + 0x199;
            if (d2 >= rr * rr) continue;
            normalise(d);
            Rec rc{};
            rc.n[0] = d[0]; rc.n[1] = d[1];
            rc.depth = (sphereR_ - (int32_t)isqrt(d2)) + c->r;
            int32_t k = c->r - rc.depth;
            rc.p[0] = c->x + mulq(d[0], k); rc.p[1] = c->y + mulq(d[1], k); rc.p[2] = pos[2];
            if (c->pad == 0) springImpact(rc);
        }
}

// ============================================================================================== car against car
int32_t Vehicle::boundRadius() const { return (int32_t)isqrt((int64_t)hx * hx + (int64_t)hy * hy + (int64_t)hz * hz); }

void Vehicle::collisionCentre(int32_t o[3]) const {
    for (int k = 0; k < 3; ++k) o[k] = pos[k] + mulq(collOffset_[0], right[k]) + mulq(collOffset_[1], fwd[k]) + mulq(collOffset_[2], up[k]);
}

static bool distanceLessThan(const int32_t a[3], const int32_t b[3], int32_t d) {
    int64_t x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z < (int64_t)d * d;
}

void Vehicle::collideCars(std::vector<Vehicle>& cars, int playerCar, uint32_t frame) {
    // PhysicalToPhysicalProcess: each physics-active car (in order) against the cars not handled yet this frame
    std::vector<uint8_t> done(cars.size(), 0);
    for (size_t i = 0; i < cars.size(); ++i) {
        Vehicle& a = cars[i];
        if (!a.physics_) continue;
        done[i] = 1;
        a.recalcKinematics();
        // cVehicle::DueForCollision: the player's car every frame, others every other frame (cSimpleMover)
        if ((int)i != playerCar && ((frame + (uint32_t)i) & 1)) continue;
        int32_t ca[3];
        a.collisionCentre(ca);
        for (size_t j = 0; j < cars.size(); ++j) {
            if (j == i || done[j] || cars[j].attachedTo_) continue;   // (cEntity::IsCollidable: not while it is attached)
            Vehicle& b = cars[j];
            int32_t cb[3];
            b.collisionCentre(cb);
            if (distanceLessThan(ca, cb, a.boundRadius() + b.boundRadius())) resolvePair(a, b);
        }
    }
}

bool Vehicle::resolvePair(Vehicle& a, Vehicle& b) {   // cPhysicalIntegrator::ResolvePhysicalCollision (both have mass)
    int32_t sa[6][4], sb[6][4];
    int na, nb;
    a.spheres(sa, na);
    b.spheres(sb, nb);
    bool first = true;
    for (int i = 0; i < na; ++i) {
        bool hitPrev = false;
        for (int j = 0; j < nb; ++j) {
            int32_t rr = sa[i][3] + sb[j][3];
            if (!distanceLessThan(sa[i], sb[j], rr)) {
                if (hitPrev) break;
                continue;
            }
            hitPrev = true;
            int32_t dx = sb[j][0] - sa[i][0], dy = sb[j][1] - sa[i][1], dz = sb[j][2] - sa[i][2];
            uint64_t d2 = (uint64_t)((int64_t)dx * dx + (int64_t)dy * dy + (int64_t)dz * dz);
            if (!(d2 & 0xFFFFFFFF000ULL)) continue;
            int32_t dist = (int32_t)isqrt((int64_t)(d2 & ~0xFFFULL));
            int64_t inv = dist ? (0x100000000000LL / dist) >> 20 : 0;
            Rec rc{};
            rc.n[0] = (int16_t)((inv * -dx) >> 12);
            rc.n[1] = (int16_t)((inv * -dy) >> 12);
            rc.n[2] = (int16_t)((inv * -dz) >> 12);
            for (int k = 0; k < 3; ++k) rc.p[k] = sa[i][k] - mulq(sa[i][3], rc.n[k]);   // on a's sphere, towards b
            rc.depth = rr - dist;
            if (calcImpactCar(a, b, rc, first)) first = false;
        }
    }
    return !first;
}

bool Vehicle::calcImpactCar(Vehicle& a, Vehicle& b, const Rec& rc, bool first) {   // cPhysicalIntegrator::CalcImpactCar
    int32_t va[3], vb[3], cga[3], cgb[3];
    a.velocityAt(rc.p, va);
    b.velocityAt(rc.p, vb);
    int32_t vr[3] = {va[0] - vb[0], va[1] - vb[1], va[2] - vb[2]};
    int32_t vn = (int32_t)(((int64_t)rc.n[0] * vr[0] + (int64_t)rc.n[1] * vr[1] + (int64_t)rc.n[2] * vr[2]) >> 12);
    if (vn >= 0) return false;   // moving apart
    a.worldCG(cga);
    b.worldCG(cgb);
    int32_t ra[3] = {rc.p[0] - cga[0], rc.p[1] - cga[1], rc.p[2] - cga[2]}, rb[3] = {rc.p[0] - cgb[0], rc.p[1] - cgb[1], rc.p[2] - cgb[2]};
    uint32_t u = (uint32_t)(-vn - 0x1000);
    uint32_t u3 = u > 0xDFFF ? 0xE000 : u;
    uint32_t e = (int32_t)u >= 0 ? (uint32_t)(((uint64_t)(u3 * 0xE90) * 0x12492493ULL) >> 32) & 0x1FFF000 : 0;
    int32_t terms = a.impactTerm(rc.n, ra) + b.impactTerm(rc.n, rb);
    int64_t den = (int64_t)a.invMass_ + b.invMass_ + std::max(terms, 0);
    int64_t q = den ? ((int64_t)e * 0x100000 - 0x1FD700000000LL) / den : 0;
    int32_t imp = (int32_t)(((q >> 20) * vn) >> 12);
    int32_t mf = a.mass_ > 0x7FF ? 0x4000 : a.mass_ << 3;   // the overlap is pushed out too
    if (b.mass_ < 0x800) mf = mulq(b.mass_ << 1, mf);
    imp += mulq(rc.depth, mf);
    if (vn < -0x2000) {   // a hard hit: cars nobody drives lose their grip (SetWheelFriction(0, 0))
        for (Vehicle* v : {&a, &b})
            if (!v->playerDriving_) { v->tyre_[0].grip = 0; v->tyre_[1].grip = 0; }
    }
    int32_t fa[3] = {0, 0, 0}, fb[3] = {0, 0, 0};
    int32_t vt[3] = {vr[0] - mulq(vn, rc.n[0]), vr[1] - mulq(vn, rc.n[1]), vr[2] - mulq(vn, rc.n[2])};
    if (vt[0] || vt[1] || vt[2]) {   // rubbing: friction 0.45 x mass
        int32_t ka = (int32_t)(((int64_t)-a.mass_ * 0x73300000LL) >> 32), kb = (int32_t)(((int64_t)b.mass_ * 0x73300000LL) >> 32);
        for (int k = 0; k < 3; ++k) { fa[k] = mulq(ka, vt[k]); fb[k] = mulq(kb, vt[k]); }
    }
    // CalcImpact2: the impulse (x30 per frame) along the normal, equal and opposite
    int32_t j30 = imp * 30;
    for (int k = 0; k < 3; ++k) { fa[k] += mulq(j30, rc.n[k]); fb[k] -= mulq(j30, rc.n[k]); }
    DBG("  car impact p %.2f %.2f %.2f n %d %d %d vn %.2f imp %.2f depth %.3f\n", rc.p[0] / 4096.f, rc.p[1] / 4096.f, rc.p[2] / 4096.f, rc.n[0], rc.n[1], rc.n[2], vn / 4096.f, imp / 4096.f, rc.depth / 4096.f);
    a.collided_ = b.collided_ = true;
    a.applyWorldForce(rc.p, fa, 8);
    b.applyWorldForce(rc.p, fb, 8);
    a.recalcKinematics();
    b.recalcKinematics();
    if (first) {
        a.onCollision(fa, &b, rc.p);
        b.onCollision(fb, &a, rc.p);
        // DoOnCollisionWorking: the player's car meeting another nose on (over 120 degrees apart) with the contact
        // ahead of that car's centre tells it to back away (+0x962). Whoever reads it leaves out a cop's (+0x964,
        // the driver's type 10): this code does not know its driver.
        for (int k = 0; k < 2; ++k) {
            const Vehicle& hitter = k ? b : a;
            Vehicle& hit = k ? a : b;
            if (!hitter.playerDriving_) continue;
            const int32_t dot = hit.fwd[0] * hitter.fwd[0] + hit.fwd[1] * hitter.fwd[1] + hit.fwd[2] * hitter.fwd[2];
            if (dot > (int32_t)0xFF7FFFFF) continue;
            const int64_t ahead = (int64_t)hit.fwd[0] * (rc.p[0] - hit.pos[0]) + (int64_t)hit.fwd[1] * (rc.p[1] - hit.pos[1]) +
                                  (int64_t)hit.fwd[2] * (rc.p[2] - hit.pos[2]);
            if (ahead > 0x800000) hit.headOnBump = true;
        }
    }
    if (first)   // cWheeledVehicle::OnCollisionPost: the driven wheels match the ground speed
        for (Vehicle* v : {&a, &b})
            if (v->wheelRadius_) {
                int64_t along = ((int64_t)v->vel[0] * v->fwd[0] + (int64_t)v->vel[1] * v->fwd[1] + (int64_t)v->vel[2] * v->fwd[2]) * 0x100000;
                v->tyre_[0].spin = (int32_t)(((along & (int64_t)0xFFFFFFFF00000000ULL) / v->wheelRadius_) >> 20);
            }
    return true;
}

// ============================================================================================== doors
void Vehicle::openDoor(int seat) {   // cVehicle::OpenDoor
    if (seat < 0 || seat > 3 || doorNode_[seat] <= 0) return;
    TheSound().doorEvent(*this, true);
    doors_[seat].mode = 2;
    localDoors_ |= 1u << seat;
    doorOpenBits_ |= 1 << seat;
}

void Vehicle::closeDoor(int seat) {   // cVehicle::CloseDoor
    if (seat < 0 || seat > 3 || doorNode_[seat] <= 0) return;
    doors_[seat].mode = 1;
    localDoors_ |= 1u << seat;
}

void Vehicle::setDoorClosed(int seat) {   // cVehicle::SetDoorClosed
    TheSound().doorEvent(*this, false);
    doors_[seat].angle = 0;
    doors_[seat].speed = 0;
    doorOpenBits_ &= ~(1 << seat);
    localDoors_ &= ~(1u << seat);
}

void Vehicle::updateDoors(uint32_t mask) {   // cVehicle::UpdateDoorMatrices -> cVehicleDoor::Update (max angles DAT_0058718e)
    flapDoors();
    for (int i = 0; i < 5; ++i) {
        if (!(mask & (1u << i))) continue;
        if(debris_[i].detached) continue;
        Door& d = doors_[i];
        uint16_t max = TheGameplayTables().doorMax[i];
        if (d.mode == 3) {
            if (d.angle < max && d.speed > 9) { if (d.speed != 10) d.speed -= 5; }
            else { d.speed = 0; d.mode = 1; }
        } else if (d.mode == 2) {   // opening: 10 per frame up to the stop
            if (d.angle < max) d.speed = 10;
            else d.mode = 0;
        } else if (d.mode == 1) {   // closing: swings shut, faster each frame (-5, down to -40)
            if (d.angle > 9) {
                if (d.speed > 0) d.speed = 0;
                if (d.speed >= -0x27) d.speed -= 5;
            } else {
                if (i < 4) setDoorClosed(i);
                d.mode = 0;
            }
        }
        if (!d.speed) continue;
        uint32_t a = (uint32_t)d.angle + d.speed;
        a &= 0xFFFF;
        d.angle = (uint16_t)a;
        if (d.speed < 0) {
            if (a > max) { d.angle = 0; d.speed = 0; }
        } else if (a > max) {   // hits the stop and bounces back a little
            d.angle = max;
            d.speed = (int8_t)-((d.speed & 0xFE) >> 1);
        }
    }
}

void Vehicle::doorSpawnPoint(int seat, int32_t o[3]) const {
    o[0] = doorOff_[seat][0] + TheGameplayTables().spawnOffset[seat & 1][0];
    o[1] = doorOff_[seat][1] + (!(infoFlags8e_ >> 2 & 1) ? TheGameplayTables().spawnOffset[seat & 1][1] : 0);
    o[2] = 0;
}

void Vehicle::seatOffset(int seat, int32_t o[3]) const { for (int k = 0; k < 3; ++k) o[k] = seatOff_[seat][k]; }

void Vehicle::localToWorld(const int32_t l[3], int32_t o[3]) const {
    for (int k = 0; k < 3; ++k) o[k] = pos[k] + mulq(l[0], right[k]) + mulq(l[1], fwd[k]) + mulq(l[2], up[k]);
}

// ============================================================================================== body sway
void Vehicle::processAlways(uint32_t frame, uint32_t time, bool remote) {
    updateSuspension();
    updateDoors(remote ? localDoors_ : 31);
    updateHeadLights(frame, time);   // UpdateHeadLights (vtable +0x468); UpdateAlarm (+0x470) follows in the caller
}   // (Vehicles_AddSkidmarks follows)

void Vehicle::updateSuspension() {   // cWheeledVehicle::UpdateSuspension (every frame)
    int32_t inRoll = swayRollV_, inPitch = swayPitchV_;
    if (simple_) {   // on the road: the body leans against this frame's change of velocity
        int32_t dv[3] = {mulq(accel_[0], 0x88), mulq(accel_[1], 0x88), mulq(accel_[2], 0x88)};
        int32_t r = (int32_t)(((int64_t)dv[0] * right[0] + (int64_t)dv[1] * right[1] + (int64_t)dv[2] * right[2]) >> 12);
        int32_t f = (int32_t)(((int64_t)dv[0] * fwd[0] + (int64_t)dv[1] * fwd[1] + (int64_t)dv[2] * fwd[2]) >> 12);
        inRoll += mulq(r, 0xCCC);
        inPitch += mulq(f, 0xCCC);
    }
    int32_t w = wobble_;
    int64_t acc = (int64_t)wobbleV_ - (int32_t)(((int64_t)(int32_t)(((int64_t)invMass_ * 3) >> 3) * w) >> 12);
    swayRollV_ = mulq(swayK_[2] >> 1, inRoll - mulq(mulq(swayK_[0], swayRoll_), 0x999));
    swayRoll_ += swayRollV_;
    int32_t damp = mulq(w, 0xCC);
    if ((int64_t)(int32_t)((acc * 0xE6600000LL) >> 32) * w < 1) damp = 0;
    swayPitchV_ = mulq(inPitch - mulq(mulq(swayK_[1], swayPitch_), 0x999), swayK_[3] >> 1);
    swayPitch_ += swayPitchV_;
    wobbleV_ = (int32_t)((acc * 0xE66) >> 12) - damp;
    wobble_ = w + wobbleV_;
    tiltV_ = (tiltV_ - mulq(tilt_, 0x2CC)) >> 1;
    tilt_ += tiltV_;
}

// cWheeledVehicle::UpdateModelMatrix: the drawn body = sway rotation (about the length, then across) x entity matrix
void Vehicle::modelMatrix(float M[16]) const {
    float E[4][3] = {{right[0] / 4096.f, right[1] / 4096.f, right[2] / 4096.f}, {fwd[0] / 4096.f, fwd[1] / 4096.f, fwd[2] / 4096.f},
                     {up[0] / 4096.f, up[1] / 4096.f, up[2] / 4096.f}, {pos[0] / 4096.f, pos[1] / 4096.f, pos[2] / 4096.f}};
    if (bike_) {   // cBike::UpdateModelMatrix: RotY(lean + wobble - foot-down lean) x RotX(pitch + tilt) about a wheel, x1.3
        int32_t ay = bikeLean_ + wobble_ - bikeKick_, ax = bikePitch_ + tilt_;
        if (ay || ax) {
            auto angle = [](int32_t rad) { return (int)((int32_t)(((int64_t)rad * 0x28BE630) >> 8) >> 16); };
            int a = angle(ay), b = angle(ax);
            float cy = fastsin(a + 0x4000) / 4096.f, sy = fastsin(a) / 4096.f, cx = fastsin(b + 0x4000) / 4096.f, sx = fastsin(b) / 4096.f;
            float Y[3][3] = {{cy, 0, -sy}, {0, 1, 0}, {sy, 0, cy}}, X[3][3] = {{1, 0, 0}, {0, cx, -sx}, {0, sx, cx}};
            float S[4][3] = {};
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) S[i][j] = Y[i][0] * X[0][j] + Y[i][1] * X[1][j] + Y[i][2] * X[2][j];
            if (bikePitch_ != 0) {   // pivot on the back wheel (wheelie) or the front wheel (stoppie)
                int16_t sa = (int16_t)(((int64_t)bikePitch_ * 0x28BE630) >> 24);
                int32_t axle = bikePitch_ > 0 ? tyre_[0].axleY : tyre_[1].axleY;
                int32_t sn = fastsin(sa), c = fastsin((int16_t)(sa + 0x4000));
                S[3][1] = (int32_t)(((int64_t)(int32_t)(((0x1000 - (int64_t)c) * axle) >> 12) * 0x14CC) >> 12) / 4096.f;
                S[3][2] = (int32_t)(((int64_t)(int32_t)(((int64_t)axle * sn) >> 12) * 0x14CC) >> 12) / 4096.f;
            }
            float T[4][3];
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 3; ++j) T[i][j] = S[i][0] * E[0][j] + S[i][1] * E[1][j] + S[i][2] * E[2][j] + (i == 3 ? E[3][j] : 0);
            memcpy(E, T, sizeof T);
        }
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) E[i][j] *= 0x14CC / 4096.f;   // cBike::VehicleScale
        float out[16] = {E[0][0], E[0][1], E[0][2], 0, E[1][0], E[1][1], E[1][2], 0, E[2][0], E[2][1], E[2][2], 0, E[3][0], E[3][1], E[3][2], 1};
        memcpy(M, out, sizeof out);
        return;
    }
    int32_t ay = (int32_t)(((int64_t)wobble_ * 0x1000 - (int64_t)swayRoll_ * swayK_[4]) >> 12);
    int32_t ax = (int32_t)(((int64_t)tilt_ * 0x1000 - (int64_t)swayPitch_ * swayK_[5]) >> 12);
    auto angle = [](int32_t rad) { return (int)((int32_t)(((int64_t)rad * 0x28BE630) >> 8) >> 16); };   // radians -> 0x10000
    if (ay || ax) {
        int a = angle(ay), b = angle(ax);
        float cy = fastsin(a + 0x4000) / 4096.f, sy = fastsin(a) / 4096.f, cx = fastsin(b + 0x4000) / 4096.f, sx = fastsin(b) / 4096.f;
        float Y[3][3] = {{cy, 0, -sy}, {0, 1, 0}, {sy, 0, cy}}, X[3][3] = {{1, 0, 0}, {0, cx, -sx}, {0, sx, cx}};
        float S[4][3] = {};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) S[i][j] = Y[i][0] * X[0][j] + Y[i][1] * X[1][j] + Y[i][2] * X[2][j];
        auto mul = [](const float A[4][3], const float B[4][3], float O[4][3]) {   // row vectors: O = A x B
            float T[4][3];
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 3; ++j) T[i][j] = A[i][0] * B[0][j] + A[i][1] * B[1][j] + A[i][2] * B[2][j] + (i == 3 ? B[3][j] : 0);
            memcpy(O, T, sizeof T);
        };
        float R[4][3];
        mul(S, E, R);
        if (ax < 0) {   // nose up: pivot about the back (the game applies the sway a second time here)
            int32_t hl = hy, t = fastsin(b), c = fastsin(b + 0x4000);
            S[3][0] = 0;
            S[3][1] = (mulq(hl, c) - hl) / 4096.f;
            S[3][2] = (int32_t)(((int64_t)t * -hl * 0x100000) >> 32) / 4096.f;
            mul(S, R, R);
        }
        memcpy(E, R, sizeof R);
    }
    float out[16] = {E[0][0], E[0][1], E[0][2], 0, E[1][0], E[1][1], E[1][2], 0, E[2][0], E[2][1], E[2][2], 0, E[3][0], E[3][1], E[3][2], 1};
    memcpy(M, out, sizeof out);
}

// ============================================================================================== damage
void Vehicle::onCollision(const int32_t F[3], const Vehicle* other, const int32_t* contact, bool fromEntity) {
    if (contact) {   // cGotoTargetInVehicleStraightLine::OnCollision (through cAITaskHub::OnCollision)
        const int64_t along = (int64_t)fwd[0] * (int32_t)((uint32_t)contact[0] - (uint32_t)pos[0]) +
                              (int64_t)fwd[1] * (int32_t)((uint32_t)contact[1] - (uint32_t)pos[1]) +
                              (int64_t)fwd[2] * (int32_t)((uint32_t)contact[2] - (uint32_t)pos[2]);
        if (along < 0) hitBehind = true;
    }
    if (pursuing && other) aggressiveCollision(*other);   // cAggressiveDriving::OnCollision
    {   // cGotoTargetInVehicleOnNetwork::OnCollision
        const int64_t size = (int64_t)torque_[0] * torque_[0] + (int64_t)torque_[1] * torque_[1] + (int64_t)torque_[2] * torque_[2];
        if ((int32_t)(uint32_t)std::sqrt((double)(uint64_t)size) > 0x190000) hardHit = true;
    }
    // cVehicle::OnCollision: the crash sound (strength 50..80 from the closing speed, above 2 units/s)
    int64_t v[3] = {vel[0], vel[1], vel[2]};
    if (other) for (int k = 0; k < 3; ++k) v[k] += other->vel[k];
    uint64_t sp2 = (uint64_t)(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (sp2 >= 0x4000001) {
        if (sp2 > 0x9C3FFFFFFULL) sp2 = 0x9C4000000ULL;
        TheSound().collision(*this, (int)(((sp2 >> 24) * 0x32) >> 12) + 0x32);
    }
    // cBike::OnCollision: a hard enough hit, or any hit while the bike lies tipped over (up below 0.2), throws the
    // rider off along the impact. The player falls for a collision force above 400 against the world or 600 against
    // something that moves (an assumption for the record's +0x31 byte), other riders above 141.
    if (bike_ && canFallOff && seatUser[0] != -1 && !knockOff.pending) {
        const int64_t impulse = (int64_t)std::sqrt((double)F[0] * F[0] + (double)F[1] * F[1] + (double)F[2] * F[2]);
        const int64_t threshold = playerDriving_ ? (other ? 0x258000000LL : 0x190000000LL) : (int64_t)0x8D000 << 12;
        if ((impulse << 12) > threshold || up[2] <= 0x332) {
            knockOff.pending = true;
            std::copy(F, F + 3, knockOff.dir);
        }
    }
    // cVehicle::DoOnCollisionWorking
    bool otherIsVehicle = other != nullptr;
    if (dead_) return;
    double f5[3] = {(double)(((int64_t)F[0] * 5) >> 9), (double)(((int64_t)F[1] * 5) >> 9), (double)(((int64_t)F[2] * 5) >> 9)};
    double s = f5[0] * f5[0] + f5[1] * f5[1] + f5[2] * f5[2];
    int64_t k = (int64_t)((double)invMass_ * invMass_ * s / 16777216.0 / 4096.0);   // (dv)^2
    int64_t dmg = otherIsVehicle ? k - 0x1000 : ((k - 0xA000) * 0x333) >> 12;
    if (dmg <= 0) return;
    // cVehicle::Damage (type 8) begins with TryToTriggerAlarm(false), before its CanBeHit: a parked generated car run
    // into hard enough to take damage sets its alarm off (see damage.cpp's damageCar for the other types)
    tryToTriggerAlarm(false);
    if (!collisionHurts(other)) return;   // cVehicle::CanBeHit
    gEventManager().event(damagedCallbacks);   // cEntity::Damage
    if (other && (int)(dmg >> 12) > 0 && (int)(dmg >> 12) >= hitBy.damage)
        hitBy = {true, other->uid, (int)(dmg >> 12)};
    // cVehicle::Damage, type 8: a cop's car rammed by the player takes 0x3B33 / 4096 of it and is left with 0x1F health
    // at least; anything else takes the scale of SetCollisionDamageMultiplier, one at least
    int amount = (int)(dmg >> 12);
    if (dead_ || amount <= 0) return;
    amount = (int)percentDamage((uint32_t)amount);   // +0x9A2
    damageDoors((unsigned)amount);
    int hit;
    if (driverIsCop() && other && other->playerDriving_) {
        const int32_t reduced = (int32_t)(uint32_t)((uint64_t)((int64_t)(amount << 12) * 0x3B33) >> 24);
        const uint32_t room = (uint32_t)health_ - 0x1F;
        hit = (int)(room < (uint32_t)reduced ? room : (uint32_t)reduced);
    } else {
        const int32_t scaled = (int32_t)(uint32_t)((uint64_t)((int64_t)(amount << 12) * collisionDamageScale) >> 24);
        hit = scaled > 1 ? scaled : 1;
    }
    if (!takeDownTimer) { loseHealth(hit); return; }
    // a stamped car: cVehicle::Damage's takedown bookkeeping. The hit counts when the player's car (the source's
    // ResolvedForPed is the cPlayer) or anything else that moves ran into it (sDamageInfo +0x2B: the record's +0x31
    // clear); a wall does not (no source). The final hit is the hit before TakedownDamage. Not ported: the hit's
    // zeroing for a source whose transport made the collision intentional (cPhysical +0x1E1, which only
    // cAggressiveDriving::OnCollision's MarkCollisionIntentional sets: not ported)
    const bool counts = other != nullptr || fromEntity;
    if (takeDownHealthDamage(hit < 0 ? 0u : (uint32_t)hit, counts, false, 8, hit < 0 ? 0u : (uint32_t)hit) &&
        signalTakeDown)
        signalTakeDown(*this, false, signalTakeDownContext);
}

// cEntity::CanBeHit on a collision: +0x6E bit 10 refuses it, bit 4 anything but a vehicle the player drives, and bit 5 what
// he drives; with either of those two a hit with no source is refused
bool Vehicle::collisionHurts(const Vehicle* other) const {
    const uint16_t f = hitFlags();
    if (f & 0x400) return false;
    if (!(f & 0x30)) return true;
    if (!other) return false;
    return !(f & (other->playerDriving_ ? 0x20 : 0x10));
}

void Vehicle::damage(int amount) {   // cVehicle::Damage (collision damage, 100 %)
    if (dead_ || amount <= 0) return;
    damageDoors((unsigned)amount);
    loseHealth(amount < 2 ? 1 : amount);
}

bool Vehicle::damageForTakeDown(uint32_t amount, bool counts, bool direct, int type) {
    if (type == 15 && !dead_ && !playerDriving_) {   // always critical, whatever is left of the amount
        damageDoors(amount);
        loseHealth(std::max(1, (int)health_));
        return false;
    }
    if (!takeDownTimer) {
        if (dead_ || (int)amount <= 0) return false;
        damageDoors(amount);
        // cVehicle::Damage: type 14 (0xE, drowning) bypasses the player-vehicle 0x1E health hold
        loseHealth(amount < 2 ? 1 : (int)amount, type == 14);
        return false;
    }
    if (dead_) return false;
    damageDoors(amount);
    return takeDownHealthDamage(amount, counts, direct, type, amount);
}

void Vehicle::loseHealth(int d, bool bypassPlayerHold) {
    if (d <= 0) return;
    if ((int)health_ <= d) {
        if (playerDriving_ && !bypassPlayerHold) health_ = 0x1E;   // the player's car does not blow up at once: it catches fire
        else { health_ = 0; setDead(); return; }
    } else {
        health_ = (uint8_t)(health_ - d);
        if (health_ > 0x1E) burnTimer_ = 0x1E0;   // cVehicle::SetHealth
    }
    if (health_ < 0x1E && playerDriving_ && !bypassPlayerHold) health_ = 0x1E;
}

bool (*Vehicle::signalTakeDown)(Vehicle&, bool, void*) = nullptr;
void* Vehicle::signalTakeDownContext = nullptr;

// cTakeDownProperties::TakedownDamage: a hit of 20 or more as it is; a smaller one x (x / 20 = t, Q12) is
// (t * x + q * (1 - t)) with q = sqrt(t * 0x666) * 0x15999 / 0x666, so small hits on a stamped car count for more
uint32_t Vehicle::takedownDamage(uint32_t x) {
    if (x > 0x13) return x;
    const uint32_t q = x << 12;
    const uint32_t t = (uint32_t)(((uint64_t)q * 0xCCCCCCCDu) >> 36);
    const uint32_t root = (uint32_t)std::sqrt((double)(t * 0x666u));
    const int64_t scaled = (int64_t)(int32_t)root * 0x15999;
    const int32_t r = (int32_t)(scaled / 0x666);   // the SMULH by 0xA00A00A00A00A00B and LSR 10: a division by 0x666
    const int64_t blend = (int64_t)r * (int64_t)(int32_t)(0x1000 - t);
    return (uint32_t)(((uint64_t)(uint32_t)(t * q) + (uint64_t)((blend << 20) >> 20)) >> 24);
}

// cVehicle::StampTakeDownInfo: the timer set to mTakeDownFrames (a cTakeDownProperties static) (0x5A); a fresh stamp takes
// the health (+0x99D) as its +0x9A1. (It calls the player's vtable +0x2F8, cPlayer::WantedLevel, and drops the result.)
void Vehicle::stampTakeDownInfo() {
    if (!takeDownTimer) takeDownHealth = health_;
    takeDownTimer = 0x5A;
}

// cVehicle::ProcessAlways: a stamped car off screen (+0x77 bit 1 clear: the port's screenTimer below 0xFF, as last
// frame left it) drops its timer to 0, on screen counts it down; at 0 +0x948 bit 31 is cleared (nothing the port has
// reads it) and mbOnePassTakeDown (a cTakeDownProperties static) (1) sets it back to 1: once stamped, the car stays so
void Vehicle::processTakeDownTimer() {
    if (!takeDownTimer) return;
    if (screenTimer != 0xFF) takeDownTimer = 0;
    else --takeDownTimer;
    if (!takeDownTimer) takeDownTimer = 1;
}

// cVehicle::SetFlap(slot, false): a panel that came off is put back (gDebrisManager's piece dropped: +0x950 = 0xFF,
// +0x944 bit 24 + slot cleared), its door's +0x930 angle and +0x932 speed are zeroed and it flaps (+0x948 bit slot).
// Not ported: +0x944 bit 19 + slot cleared (SetFlap(true)'s shut panels, which the port does not keep)
// Not ported: the hatch's cModelInstance::SetMatrix (slot 4) of a CMatrix43::MakeIdentity 1000 units down
// Not ported: SetFlap(true)'s cModelInstance::InitialMatrix for the hatch; +0x940 = 0 without +0x946 bit 7
// Not ported: cModelInstance::ReparentNode (the port draws a panel from debris_ and doors_)
// Not ported: cVehicleModelInstance::SetAlpha of the panels (the same)
// cVehicle::IsVehicleOnItsSide: not with its up row's z over 0xE66; in simple physics (IsSetToSimplePhysics, +0x956)
// never (the ground taken as its up); else when its up row lies across the ground's normal (CCollision::GetGround
// under it: |normal . up| below 0x19A). (No collision loaded: the flat ground the port's other ground tests take.)
bool Vehicle::onItsSide(Collision* col) const {
    if (up[2] > 0xE66) return false;
    if (simple_) return false;
    Collision::Ground g{0, 0, {0, 0, 1}};
    if (col && col->ok()) g = col->ground(pos[0] / 4096.f, pos[1] / 4096.f, pos[2] / 4096.f);
    const int32_t n[3] = {(int32_t)lroundf(g.normal[0] * 4096.f), (int32_t)lroundf(g.normal[1] * 4096.f),
                          (int32_t)lroundf(g.normal[2] * 4096.f)};
    int32_t d = (n[0] * up[0] + n[1] * up[1] + n[2] * up[2]) >> 12;
    if (d < 0) d = -d;
    return d < 0x19A;
}

// cWheeledVehicle::Act, after CommonActToSimpleAndPhysics: a car on its side and slower than about 1.1 units a second
// rocks with the steer (+0xB52 to 0x1E less what it held the right way, -0x1E the left), and with the throttle on and
// +0xB52 at 0x47 or more it is pushed over about its forward row (its mass x 64 >> 16 into +0xEC, the other way when
// its right row points up) and set to physics. Each frame on its side counts (+0xB54): from 11 on, a stamped cop car
// is taken down ("Takedown by inversion" is cVehicle::Process's; this one has no message). Off its side both clear.
// +0xB52 then falls back towards 0 by one a frame, from at most 0x50 (-0x50).
void Vehicle::rockOnSide(const Controls& y, Collision* col) {
    if (!onItsSide(col)) {
        sideRock_ = sideFrames_ = 0;
        return;
    }
    const int64_t speed = (int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2];
    if (speed <= 0x4FFFFFF) {
        if (y.steer >= 1) {
            if (sideRock_ <= 0) sideRock_ = (int16_t)(0x1E - sideRock_);
        } else if (y.steer < 0 && sideRock_ >= 0) sideRock_ = (int16_t)(-0x1E - sideRock_);
        if (y.throttle && sideRock_ >= 0x47) {
            int32_t push = mass_ << 2;
            if (right[2] > 0) push = -push;
            for (int k = 0; k < 3; ++k) angVel[k] += (fwd[k] * (push << 4)) >> 16;
            setToPhysics(true);
        }
    }
    if (++sideFrames_ >= 0xB && signalTakeDown) signalTakeDown(*this, false, signalTakeDownContext);
    if (sideRock_ >= 1) sideRock_ = (int16_t)(sideRock_ > 0x51 ? 0x50 : sideRock_ - 1);
    else if (sideRock_ < 0) sideRock_ = (int16_t)((uint16_t)sideRock_ < 0xFFAF ? -0x50 : sideRock_ + 1);
}

// cAggressiveDriving::OnCollision (through cAITaskHub::OnCollision, before cVehicle::DoOnCollisionWorking) for a
// record with +0x31 set, the static geometry the port's world collisions are: a pursuing cop car (the task is the port's
// police pursuit, which keeps +0x948 bit 27 set) going faster than cTakeDownProperties' 0x16549 (about 22 units a
// second, cSimpleMover::GetSpeed) into a surface that is no floor (normal z at most 0xB4E) head on (its forward row .
// the normal at most 0xFF4B0FFF, about -0.7 in Q24) signals a takedown ("Takedown by static geometry").
// (cAggressiveDriving::OnCollision against a vehicle is Vehicle::aggressiveCollision.)
void Vehicle::staticGeometryTakeDown(const int32_t n[3]) {
    if (!pursuing || !signalTakeDown) return;
    if (0x16549 >= speed() || n[2] > 0xB4E) return;
    const int32_t facing = fwd[0] * n[0] + fwd[1] * n[1] + fwd[2] * n[2];
    if (facing > (int32_t)0xFF4B0FFF) return;
    signalTakeDown(*this, false, signalTakeDownContext);
}

// cVehicle::PropogateTakeDownTimer: the stamp of a car this one ran into (its timer and +0x948 bits 29-30, 0 here),
// with this car's own health as its +0x9A1
void Vehicle::propagateTakeDownTimer(const Vehicle& from) {
    takeDownTimer = from.takeDownTimer;
    takeDownHealth = health_;
}

// cAggressiveDriving::OnCollision against another vehicle, for the pursuing cop's car (the task's target is the player:
// his transport is the car he drives). Any other car: a stamped one passes its stamp on to this one when this is not
// stamped and can be taken down (cVehicle::CanBeTakenDown: a cop driver or a pretend level, not taken down, that level or
// the player wanted, which the pursuit running means). The player's car, outside a ram (the courses 9 and 10): this car's
// cVehicle::MarkCollisionIntentional with it, whose stamp (the same as StampTakeDownInfo's) is a cop's car not taken
// down, with the player wanted, hit by the cPlayer's transport.
// Not ported: cPhysical::MarkCollisionIntentional's +0x1E1, which marks this car (or, in a ram, the player's car) and which
// cVehicle::Damage reads (a final hit of 0 from it) and cPhysicalIntegrator::CalcImpactCar spins the other car with
// and clears (the port's calcImpactCar is not that far ported); the task's +0x44 and +0x46 (cVehicle::GetDriverPedType 0xD)
void Vehicle::aggressiveCollision(const Vehicle& other) {
    if (!other.playerDriving_) {
        if (other.takeDownTimer && !takeDownTimer && (driverIsCop() || pursuitLevel) && !takenDown) propagateTakeDownTimer(other);
        return;
    }
    if (pursuitCourse == 9 || pursuitCourse == 10) return;
    if ((driverIsCop() || pursuitLevel) && !takenDown) stampTakeDownInfo();
}

void Vehicle::releaseFlap(int slot) {
    debris_[slot] = Debris{};
    doors_[slot].angle = 0;
    doors_[slot].speed = 0;
    flapBits_ |= (uint8_t)(1 << slot);
}

// cVehicle::SetTakenDown: +0x948 bit 14. Taking down a car turns its siren off (+0x98A), clears the +0x9A0 halfword
// (the timer and +0x9A1), lets all five panels flap and throws each off (cVehicle::CreateDebris(slot, 0x5000), when
// Rand16Critical(0xFF) is not 0: the game makes the piece, Vehicle::processDebris, with the car's model), and sounds
// AddSoundEvent(0x18, 0x7F, uid, 0xBB8, -1, 1). Not ported: cAudioManager::StartDeadEffects(uid, siren, 0) (see
// updateHeadLights' note)
void Vehicle::setTakenDown(bool on) {
    if (takenDown == on) return;
    takenDown = on;
    if (!on) return;
    siren = false;
    takeDownTimer = takeDownHealth = 0;
    for (int slot = 0; slot < 5; ++slot) releaseFlap(slot);
    for (int slot = 0; slot < 5; ++slot)
        if (Rand16Critical(0xFF) & 0xFFFF) pendingDebris_[slot] = 0x5000;
    TheSound().takenDown(*this);
}

// cVehicle::Damage's health for a car with +0x9A0 set (after its DamageDoors and type-8 scales): the hit through
// cTakeDownProperties::TakedownDamage. Unless the player's own weapon did it (`direct`), the car is held at 80
// health: a hit that would kill it (health 31 or more) leaves 80 and adds what it lost to +0x9A1 (at most 0xFF), and
// a hit that leaves it more than mDeltaHealthForTakeDown (a cTakeDownProperties static) (75) below +0x9A1 is the takedown
// (counted hits only: from 81 or more it too is held at 80, +0x9A1 = 80 + the loss, at least 0). A collision (type 8)
// needs a final hit of mFinalHitDamageAmountByEntity (9) or more, and one that does not take it down holds a car at
// 31..79 health at 80. The player's own car (gPlayers[0]'s cPed::Vehicle; a type-14 hit skips the test) takes a
// lethal hit as it always does, and keeps 30 (+0x9A1 raised by what that gives back). Type 15, and a lethal direct
// hit, is the critical damage with no takedown.
bool Vehicle::takeDownHealthDamage(uint32_t amount, bool counts, bool direct, int type, uint32_t finalHit) {
    const bool mine = playerDriving_;
    amount = takedownDamage(amount);
    const uint32_t h = health_;
    if (type == 15 || (!(mine && type != 14) && amount >= h && direct)) { loseHealth((int)amount, type == 14); return false; }
    bool checkDelta = true;
    if (amount >= h) {
        if (h >= 0x1F && !direct) {   // loc_8E40FC
            const int32_t loss = std::max((int32_t)takeDownHealth - (int32_t)h, -0x50) + 0x50;
            health_ = 0x50;
            takeDownHealth = (uint8_t)((uint32_t)loss < 0xFF ? loss : 0xFF);
            burnTimer_ = 0x1E0;
            checkDelta = false;
        } else {
            loseHealth((int)amount, type == 14);
            if (mine) return false;   // loc_8E45AC
        }
    } else {
        health_ = (uint8_t)(h - amount);   // cVehicle::SetHealth
        if (health_ > 0x1E) burnTimer_ = 0x1E0;
    }
    if (checkDelta && counts) {
        const uint32_t delta = (uint32_t)takeDownHealth - health_;
        if (delta > 0x4B) {
            if (health_ >= 0x51) {
                const int32_t d = (int32_t)delta;
                health_ = 0x50;
                takeDownHealth = (uint8_t)((d > -0x50 ? d : -0x50) + 0x50);
                burnTimer_ = 0x1E0;
            }
        } else counts = false;
    }
    if (type == 8) {
        if (counts) counts = finalHit >= 9;
        if (!counts && !direct && health_ >= 0x1F && health_ <= 0x4F) {   // loc_8E419C
            const uint32_t v = (uint32_t)takeDownHealth - health_ + 0x50;
            health_ = 0x50;
            burnTimer_ = 0x1E0;
            takeDownHealth = (uint8_t)(v < 0xFF ? v : 0xFF);
        }
    }
    if (health_ <= 0x1D && mine && type != 14) {   // loc_8E41DC: the player's car keeps 30 (type 14 bypasses)
        const uint32_t was = health_;
        health_ = 0x1E;
        if (takeDownTimer) {
            const int32_t v = std::max((int32_t)takeDownHealth - (int32_t)was, -0x1E) + 0x1E;
            takeDownHealth = (uint8_t)((uint32_t)v < 0xFF ? v : 0xFF);
        }
    }
    return counts;
}

void Vehicle::setHealth(unsigned health, bool adjustTakeDown) {   // cVehicle::SetHealth
    const uint8_t prev = health_;
    const uint8_t next = (uint8_t)(health < 0xFFu ? health : 0xFFu);
    health_ = next;
    if (adjustTakeDown && takeDownTimer) {
        int v = (int)takeDownHealth + ((int)next - (int)prev);
        if (v < 0) v = 0;
        else if (v > 0xFF) v = 0xFF;
        takeDownHealth = (uint8_t)v;
    }
    if (next == 0xFF) flapBits_ &= ~0x1Fu;   // cVehicle::SetFlap(0..4, false)
    if (next >= 0x1F) {
        burnTimer_ = 0x1E0;
        if (next >= 0xBF && smoke_) {
            TheParticles().remove(smoke_);
            smoke_ = nullptr;
        }
    } else if (next == 0 && !playerDriving_) {
        setDead();
    }
}

void Vehicle::setHealthBelowSmoke(unsigned health) {
    health_ = (uint8_t)std::min(health, 0xBEu);
    if (health_ >= 0x1F) burnTimer_ = 0x1E0;
}

void Vehicle::setReplicatedHealth(int health, bool dead) {
    const bool wasDead = dead_;
    health_ = (uint8_t)std::clamp(health, 0, 255);
    const bool destroyed = dead || !health_;
    if (destroyed && !wasDead) setDead(); // initialize the same wreck effects as the authority
    else if (!destroyed && wasDead) releaseEffects();
    dead_ = destroyed;
    justDied = false; // the host's explosion event supplies the one shared blast
    if (dead_) engineOn = false;
    if (health_ >= 0x1F) burnTimer_ = 0x1E0;
}

void Vehicle::respray() {   // cVehicle::Respray
    if (dead_) return;
    repair();
    palette = (uint8_t)(palette + 1 > 0x18 ? 0 : palette + 1);
    gEventManager().event(resprayedCallbacks);
}

bool Vehicle::isValidResprayCar(int id) {   // GarageHandler::IsValidResprayCar
    if ((uint32_t)id > 0x22u) return true;
    return ((0x3FFFBFE2FULL >> id) & 1u) != 0;
}

bool Vehicle::burstTyre(int tyre) {   // cWheeledVehicle::BurstTyre(ETyreType)
    if ((unsigned)tyre >= 2 || tyre_[tyre].burst) return false;
    tyre_[tyre].burst = true;
    return true;
}

bool Vehicle::repair() {
    if (dead_) return false;
    health_ = 0xFF;
    burnTimer_ = 0x1E0;
    tyre_[0].burst = tyre_[1].burst = false;
    for (Debris& d : debris_) d = Debris{};
    for (Door& d : doors_) d = Door{};
    std::fill(std::begin(pendingDebris_),std::end(pendingDebris_),0);
    flapBits_ = doorOpenBits_ = 0;
    waterTimer_ = 0;
    waterSplashed = waterKillPending = diedInWater = false;
    releaseEffects();
    return true;
}

Vehicle::SoundState Vehicle::soundState() const {
    SoundState s{};
    s.frontSpin = tyre_[0].spinning; s.rearSpin = tyre_[1].spinning;
    s.frontGround = tyre_[0].onGround; s.rearGround = tyre_[1].onGround;
    s.burst = tyre_[0].burst || tyre_[1].burst;
    s.rpm = rpm_; s.maxRpm = maxRpm_;
    s.gas = (b62_ & 1) != 0;
    s.reverseGear = gear_ == -1;
    for (int k = 0; k < 3; ++k) s.accel[k] = accel_[k];
    return s;
}

void Vehicle::releaseEffects() {
    if (smoke_) { TheParticles().remove(smoke_); smoke_ = nullptr; }
    if (fire_) { TheParticles().remove(fire_); fire_ = nullptr; }
}

void Vehicle::setDead() {   // cVehicle::SetDead: the burnt wreck, black smoke and fire for 12 seconds
    if (dead_) return;
    dead_ = true;
    engineOn = false;
    indicators &= 2;    // SetDead clears +0x948 bits 7 and 9 (left and the hazards); the right one stays
    hazards = false;
    railBraking = false;
    setToPhysics(true);
    justDied = true;
    gEventManager().event(deadCallbacks);   // cEntity::SetDead
    palette = 25;
    burnTimer_ = 0x2D0;
    if (smoke_) { TheParticles().remove(smoke_); smoke_ = nullptr; }
    smoke_ = TheParticles().add<SmokeEmitter>(pos, 10);
    smokeLife_ = burnTimer_;
    smokeColour_ = 3;
    smokeOffset_[0] = 0; smokeOffset_[1] = 0; smokeOffset_[2] = 0x400;
    smokeVel_[0] = smokeVel_[1] = smokeVel_[2] = 0;
    if (fire_) TheParticles().remove(fire_);
    fire_ = TheParticles().add<FireEmitter>(pos);
}

void Vehicle::checkForDriverFallingOut() {   // cVehicle::CheckForDriverFallingOut
    // a vehicle that may lose its driver and has tipped past 60 degrees drops him out backwards
    if (neverFallOut_ || seatUser[0] == -1 || up[2] > 0x7FF || !canFallOff || knockOff.pending) return;
    knockOff.pending = true;
    knockOff.dir[0] = -fwd[0]; knockOff.dir[1] = -fwd[1]; knockOff.dir[2] = 0;
}

// cVehicle::IsOnRoof: up row z < 0, then local (0, 0, 2 * hz) in world space within 0.5 units (0x400 << 12 squared)
// of CCollision::GetGround (no collision loaded: the flat z = 0 ground the port's other ground tests take).
bool Vehicle::isOnRoof(Collision* col) const {
    if (up[2] >= 0) return false;
    const int32_t local[3] = {0, 0, (int32_t)((uint32_t)hz << 1)};
    int32_t w[3];
    localToWorld(local, w);
    Collision::Ground g{0, 0, {0, 0, 1}};
    if (col && col->ok()) g = col->ground(w[0] / 4096.f, w[1] / 4096.f, w[2] / 4096.f);
    const int64_t dz = (int64_t)std::lround(g.z * 4096.f) - w[2];
    return dz * dz < ((int64_t)0x400 << 12);
}

// cVehicle::Process's roof-contact block (+0x99D != 0, IsOnRoof, not dead): on alternating frames (gGameFrameCounter
// + pool index even; uid stands for the pool index here), 1 point of type-8 roof damage (source null) and, if
// |vel|^2 <= 0xFFFFFFF, SignalPossibleTakeDown(false) ("Takedown by inversion"). Every frame on its roof at
// |vel|^2 >= 0xA000001 emits sparks at (pos.x, pos.y, 0x800) along (-vel normalised if > 0x28000) >> 1 and
// cAudioManager::AddRoofSparkSfx.
bool Vehicle::processRoof(uint32_t frame, Collision* col, bool authoritative, int32_t sparkPos[3], int16_t sparkDir[3]) {
    if (health_ == 0 || dead_ || !isOnRoof(col)) return false;
    if (authoritative && (((frame + uid) & 1u) == 0)) {
        if (collisionHurts(nullptr)) {
            gEventManager().event(damagedCallbacks);
            const int amount = (int)percentDamage(1);   // +0x9A2
            damageDoors((unsigned)amount);
            const int32_t scaled = (int32_t)(uint32_t)((uint64_t)((int64_t)(amount << 12) * collisionDamageScale) >> 24);
            const int hit = scaled > 1 ? scaled : 1;
            if (!takeDownTimer) loseHealth(hit);
            else if (takeDownHealthDamage((uint32_t)hit, false, false, 8, (uint32_t)hit) && signalTakeDown)
                signalTakeDown(*this, false, signalTakeDownContext);
        }
        const int64_t v2 = (int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2];
        if (v2 <= 0xFFFFFFFLL && signalTakeDown) signalTakeDown(*this, false, signalTakeDownContext);
    }
    const int64_t v2 = (int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2];
    if (v2 < 0xA000001LL) return false;
    int32_t dir[3] = {-vel[0], -vel[1], -vel[2]};
    const int64_t d2 = (int64_t)dir[0] * dir[0] + (int64_t)dir[1] * dir[1] + (int64_t)dir[2] * dir[2];
    if (d2 > 0x28000LL) Normalise3(dir);
    sparkPos[0] = pos[0]; sparkPos[1] = pos[1]; sparkPos[2] = 0x800;
    for (int k = 0; k < 3; ++k) sparkDir[k] = (int16_t)((uint32_t)dir[k] >> 1);
    return true;
}

void Vehicle::processDamage(uint32_t frame, bool authoritative) {   // the damage part of cVehicle::Process (+ cSmoke::Process)
    if (!dead_) {
        if (health_ < 0xBE) {   // smoke from the engine: 3/4 of the way to the front, 1 unit up
            if (!smoke_) {
                smokeOffset_[0] = 0; smokeOffset_[1] = (int32_t)(((int64_t)hy * 3) >> 2); smokeOffset_[2] = 0x1000;
                int32_t p[3];
                localToWorld(smokeOffset_, p);
                smoke_ = TheParticles().add<SmokeEmitter>(p, 10);
                smokeLife_ = -1;
            }
            if ((frame & 7) == 0) {
                int32_t v[3] = {mulq(vel[0], 0xF5), mulq(vel[1], 0xF5), mulq(vel[2], 0xF5)};
                if (isqrt((int64_t)v[0] * v[0] + (int64_t)v[1] * v[1] + (int64_t)v[2] * v[2]) < 0x6001) {
                    int32_t lx = mulq(hx, -0x199), ly = mulq(hy, -0x199);
                    smokeVel_[0] = (int16_t)(Rand32Critical((uint32_t)(mulq(hx, 0x199) - lx)) + lx + v[0]);
                    smokeVel_[1] = (int16_t)(Rand32Critical((uint32_t)(mulq(hy, 0x199) - ly)) + ly + v[1]);
                    smokeVel_[2] = (int16_t)v[2];
                    smokeColour_ = health_ < 0x1F ? 3 : health_ < 0x50 ? 2 : health_ < 0x82 ? 1 : 0;
                }
            }
        } else if (smoke_) { TheParticles().remove(smoke_); smoke_ = nullptr; }
        if (authoritative && health_ < 0x1F) {   // only the authority advances burning/death
            if (burnTimer_ != 0) burnTimer_ = (int16_t)(burnTimer_ - 2);
            else { health_ = 0; setDead(); }
        }
    } else if (authoritative && burnTimer_ > 0) burnTimer_ = (int16_t)(burnTimer_ - 2);
    if (health_ < 0x1F && burnTimer_ > 0) {
        int32_t offset[3] = {0, dead_ ? 0 : (hy * 3) / 4, dead_ ? 0x400 : 0x1000}, p[3];
        localToWorld(offset, p);
        if (!fire_) fire_ = TheParticles().add<FireEmitter>(p);
        fire_->setPos(p);
        fire_->addParticle();
    } else if (fire_) { TheParticles().remove(fire_); fire_ = nullptr; }
    if (smoke_) {   // cSmoke::Process: follows its car, a puff every 8 frames, gone when its time is up
        int32_t p[3];
        localToWorld(smokeOffset_, p);
        smoke_->setPos(p);
        if (smokeLife_ >= 0) {
            smokeLife_ = (int16_t)(smokeLife_ - 2);
            if (smokeLife_ <= 0) { TheParticles().remove(smoke_); smoke_ = nullptr; return; }
        }
        if ((frame & 7) == 0) smoke_->addParticle(smokeVel_, smokeColour_);
    }
}

// ============================================================================================== lights
// The pool's matrix HELPERGetRayCollision builds from the hit's normal n (int16, 4.12): row 2 is n, row 0 n x
// (0, 0, 1) = (ny, -nx, 0), or (0x1000, 0, 0) where nx^2 + ny^2 < 0x199000 (0.1 in 24.24), row 1 row 0 x row 2.
// A normal shorter than that (|n|^2 < 0x199001) is taken as (0, 0, 0x1000), row 0 then qword_478B48 (0x1000, 0).
// The 32-bit products and 64-bit differences and >> 12 are the listing's.
void HeadlightPoolMatrix(const int16_t n[3], int32_t row0[3], int32_t row1[3]) {
    int32_t nx = n[0], ny = n[1], nz = n[2], ax, ay;
    const uint64_t n2 = (uint64_t)((int64_t)nx * nx + (int64_t)ny * ny + (int64_t)nz * nz);
    if (n2 < 0x199001u) { nx = 0; ny = 0; nz = 0x1000; ax = 0x1000; ay = 0; }
    else if ((uint64_t)((int64_t)nx * nx + (int64_t)ny * ny) >= 0x199000u) { ax = ny; ay = -nx; }
    else { ax = 0x1000; ay = 0; }
    row0[0] = ax; row0[1] = ay; row0[2] = 0;
    row1[0] = (int32_t)(((int64_t)ay * nz) >> 12);
    row1[1] = (int32_t)((-(int64_t)(int32_t)((uint32_t)ax * (uint32_t)nz)) >> 12);
    row1[2] = (int32_t)(((int64_t)(int32_t)((uint32_t)ax * (uint32_t)ny) - (int64_t)nx * ay) >> 12);
}

// The pool as cCar / cBike::RenderHeadlights draw it, from the ground normal the port's hit has: the lift
// HELPERGetRayCollision adds to the hit (n >> 2 per component, a quarter unit along the normal) and
// RenderWorldScaleCamAligned's axes, rows 0 and 1 of HeadlightPoolMatrix normalised (Normalise, tv3d).
void HeadlightPoolAxes(const float normal[3], float lift[3], float ax[3], float ay[3]) {
    int16_t n[3];
    for (int k = 0; k < 3; ++k) n[k] = (int16_t)std::lround(normal[k] * 4096.f);
    int32_t r0[3], r1[3];
    HeadlightPoolMatrix(n, r0, r1);
    Normalise3(r0);
    Normalise3(r1);
    for (int k = 0; k < 3; ++k) {
        lift[k] = (n[k] >> 2) / 4096.f;
        ax[k] = r0[k] / 4096.f;
        ay[k] = r1[k] / 4096.f;
    }
}

void Vehicle::renderLights(const WorldCamera& cam, uint32_t frame, Collision* col) const {
    frame = visualFrame(frame);
    if (dead_) return;
    bool driver = engineOn;
    auto world = [&](int32_t x, int32_t y, int32_t z, float out[3]) {
        int32_t l[3] = {x, y, z}, w[3];
        localToWorld(l, w);
        out[0] = w[0] / 4096.f; out[1] = w[1] / 4096.f; out[2] = w[2] / 4096.f;
    };
    // rear lights at info +0xC4 (x, y, z), mirrored in x; brake lights 0.2 in and 0.2 up
    int32_t rx = info_[0], ry = info_[1], rz = info_[2];
    bool braking = (b64_ & 6) != 0 || railBraking;
    if (bike_) {   // cBike::RenderBrakeLights: one lamp in the middle, lying in the bike's plane, only while braking
        if (driver && ((b64_ & 2) || railBraking)) {
            uint32_t colour = (b64_ & 4) ? 0xB4F8F8F8u : 0xB40000F8u;
            float p[3], ax[3] = {right[0] / 4096.f, right[1] / 4096.f, right[2] / 4096.f}, ay[3] = {fwd[0] / 4096.f, fwd[1] / 4096.f, fwd[2] / 4096.f};
            world(0, ry - 0x333, rz, p);
            DrawSheetSprite(0xE, colour, p, ax, ay, 0.7f, 0.7f);
        }
    } else if (driver && braking) {
        uint32_t colour = (b64_ & 4) ? 0xB4F8F8F8u : 0xB40000F8u;   // reversing: white
        float p[3];
        world(-rx, ry - 0x333, rz + 0x333, p);
        DrawSheetSprite(0xE, colour, p, cam.right, cam.up, 0.7f, 0.7f);
        world(rx, ry - 0x333, rz + 0x333, p);
        DrawSheetSprite(0xE, colour, p, cam.right, cam.up, 0.7f, 0.7f);
    }
    if (siren) renderRoofLights(cam, frame);
    if ((driver && indicators) || (!driver && indicators == 3)) {   // blinking, 8 frames on / 8 off
        if (8 < ((frame + visualSource()) & 0xF)) {
            float p[3];
            if (indicators & 1) {
                world(-0x199 - rx, ry - 0x333, rz + 0x333, p);
                DrawSheetSprite(0xE, 0xB478B0F8u, p, cam.right, cam.up, 0.7f, 0.7f);
                world(-0x199 - rx, 0x333 - ry, rz + 0x333, p);
                DrawSheetSprite(0xE, 0xB478B0F8u, p, cam.right, cam.up, 0.7f, 0.7f);
            }
            if (indicators & 2) {
                world(rx + 0x199, ry - 0x333, rz + 0x333, p);
                DrawSheetSprite(0xE, 0xB478B0F8u, p, cam.right, cam.up, 0.7f, 0.7f);
                world(rx + 0x199, 0x333 - ry, rz + 0x333, p);
                DrawSheetSprite(0xE, 0xB478B0F8u, p, cam.right, cam.up, 0.7f, 0.7f);
            }
        }
    }
    // the head lights (+0x94C bit 6, HeadLightsOn): a pool of light where a ray from each lamp, 3 units ahead and 1.2
    // (1.0) down, meets the ground
    if (headLights_ && col) {
        for (int side = 0; side < (bike_ ? 1 : 2); ++side) {   // (cBike::RenderHeadlights: the one lamp)
            int32_t l[3] = {info_[3] + side * 0x2000, info_[4], info_[5]}, a[3];
            localToWorld(l, a);
            int32_t drop = side == 0 ? 0x1333 : 0x1000;
            int32_t b[3] = {a[0] + fwd[0] * 3, a[1] + fwd[1] * 3, a[2] + fwd[2] * 3 - drop};
            // Not ported: CCollision::GetLineCollision (0x40000F0D; the port has no swept-line query): the hit is the
            // ground under the segment's end, and its normal that surface's (a mesh triangle's int16 normal, as
            // CCollision::SweptVertVTri reports it, or 0,0,0x1000); boxes' sides, vehicles and props are not hit
            Collision::Ground gnd = col->ground(b[0] / 4096.f, b[1] / 4096.f, a[2] / 4096.f);
            float gz = gnd.z;
            float az = a[2] / 4096.f, bz = b[2] / 4096.f;
            if (bz > gz || az <= gz) continue;
            float t = (az - gz) / (az - bz);
            float lift[3], ax[3], ay[3];
            HeadlightPoolAxes(gnd.normal, lift, ax, ay);
            float hit[3] = {a[0] / 4096.f + (b[0] - a[0]) / 4096.f * t + lift[0],
                            a[1] / 4096.f + (b[1] - a[1]) / 4096.f * t + lift[1], gz + lift[2]};
            float d = std::sqrt((hit[0] - a[0] / 4096.f) * (hit[0] - a[0] / 4096.f) + (hit[1] - a[1] / 4096.f) * (hit[1] - a[1] / 4096.f) +
                                (hit[2] - az) * (hit[2] - az));
            float u = std::min(1.f, d / 3.f);   // (dist << 32) / 6 >> 31
            float size = 1.f + u * 3.5f;   // (u * 0x3800 + 0x1000000) >> 12, half extent
            uint32_t alpha = (uint32_t)((1.f - u) * 5.f / 256.f * 4096.f);
            if (bike_) { size = 2.f + u * 2.f; alpha = (uint32_t)((1.f - u) * 120.f); }   // u x 2 + 2, (1 - u) x 0x78000
            DrawSheetSprite(0xE, alpha << 24 | 0xA9F5FFu, hit, ax, ay, size, size);
        }
    }
}

// ============================================================================================== render
void Vehicle::render(const Model* m) const {
    if (!m || m->verts.empty()) return;
    // cVehicleModelInstance: the model at the entity matrix (rows right / forward / up), batches of this palette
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
    uint32_t inst = 1u << palette;
    // cVehicle::UpdateDoorMatrix: side doors rotate around Z, the hatch around X, with the
    // reference hinge direction. Resolve the hierarchy again like cModelInstance::RefreshMatrices.
    std::vector<NodeMatrix> world;
    const std::vector<NodeMatrix>* W = &m->world;
    bool anyDoor = false;
    for (int i = 0; i < 5; ++i) anyDoor |= doors_[i].angle != 0 && doorNode_[i] > 0 && doorNode_[i] < (int)m->nodes.size();
    for (const Debris& d : debris_) anyDoor |= d.detached;
    if (anyDoor) {
        std::vector<NodeMatrix> local = m->nodes;
        for (int i = 0; i < 5; ++i) {
            int n = doorNode_[i];
            if (debris_[i].detached || !doors_[i].angle || n <= 0 || n >= (int)local.size()) continue;
            int a = ((i==4 ? bootReverse_ : (i & 1)) ? -doors_[i].angle : doors_[i].angle) * 64;
            if(i==4) a=-a;
            float c = fastsin((int16_t)a + 0x4000) / 4096.f, sn = fastsin((int16_t)a) / 4096.f;
            // (the game's row-vector RotZ; this port applies node matrices as columns, hence the transpose)
            float Rz[3][3] = {{c, sn, 0}, {-sn, c, 0}, {0, 0, 1}};
            if(i==4) {
                const float Rx[3][3]={{1,0,0},{0,c,sn},{0,-sn,c}};
                for(int r=0;r<3;++r) for(int k=0;k<3;++k) Rz[r][k]=Rx[r][k];
            }
            NodeMatrix L = m->nodes[n];
            for (int r = 0; r < 3; ++r)
                for (int k = 0; k < 3; ++k) local[n].r[r][k] = Rz[r][0] * L.r[0][k] + Rz[r][1] * L.r[1][k] + Rz[r][2] * L.r[2][k];
        }
        world.resize(local.size());
        for (size_t k = 0; k < local.size(); ++k) {
            if (debrisNode((int)k,M,world[k])) continue;
            const NodeMatrix& L = local[k];
            int p = L.parent;
            if (p <= 0 || (size_t)(p - 1) >= k) { world[k] = L; continue; }
            const NodeMatrix& P = world[p - 1];
            NodeMatrix Wm = L;
            for (int r = 0; r < 3; ++r) {
                for (int c2 = 0; c2 < 3; ++c2) Wm.r[r][c2] = P.r[r][0] * L.r[0][c2] + P.r[r][1] * L.r[1][c2] + P.r[r][2] * L.r[2][c2];
                Wm.t[r] = P.r[r][0] * L.t[0] + P.r[r][1] * L.t[1] + P.r[r][2] * L.t[2] + P.t[r];
            }
            world[k] = Wm;
        }
        W = &world;
    }
    for (int pass = 0; pass < 2; ++pass)
        for (const ModelBatch& b : m->batches) {
            if (!(b.mask & inst)) continue;
            if (((b.flags & 0x08) != 0) != (pass == 1)) continue;
            if (!(PropLibrary::passes & (pass == 1 ? PropLibrary::Translucent : PropLibrary::Opaque))) continue;
            if (b.flags & 0x10) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE);
            if (!dead_ && (b.flags & 0x07)) glEnable(GL_LIGHTING); else glDisable(GL_LIGHTING);
            glDepthMask((b.flags & 0x20) ? GL_FALSE : GL_TRUE);
            if (pass == 1) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glEnable(GL_ALPHA_TEST); }
            else { glDisable(GL_BLEND); glDisable(GL_ALPHA_TEST); }
            GLuint tex = Assets_Texture(b.texture);
            if (tex) { glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, tex); } else glDisable(GL_TEXTURE_2D);
            float alpha = (float)((b.alpha + b.alpha * 31) >> 8) / 31.f;
            glColor4f(1, 1, 1, alpha);
            const NodeMatrix& nm = (*W)[b.node < W->size() ? b.node : 0];
            glBegin(GL_TRIANGLES);
            for (uint32_t i = 2; i < b.count; ++i) {
                const ModelVertex* v[3] = {&m->verts[b.firstVertex + i - 2], &m->verts[b.firstVertex + i - 1], &m->verts[b.firstVertex + i]};
                if (i & 1) std::swap(v[1], v[2]);
                if (v[0]->x == v[1]->x && v[0]->y == v[1]->y && v[0]->z == v[1]->z) continue;
                if (v[1]->x == v[2]->x && v[1]->y == v[2]->y && v[1]->z == v[2]->z) continue;
                if (v[0]->x == v[2]->x && v[0]->y == v[2]->y && v[0]->z == v[2]->z) continue;
                for (int k = 0; k < 3; ++k) {
                    float p[3] = {v[k]->x * s, v[k]->y * s, v[k]->z * s};
                    float nn0[3] = {v[k]->nx / 32767.f, v[k]->ny / 32767.f, v[k]->nz / 32767.f};
                    float pp[3], nn[3];
                    for (int r = 0; r < 3; ++r) {
                        pp[r] = nm.r[r][0] * p[0] + nm.r[r][1] * p[1] + nm.r[r][2] * p[2] + nm.t[r];
                        nn[r] = nm.r[r][0] * nn0[0] + nm.r[r][1] * nn0[1] + nm.r[r][2] * nn0[2];
                    }
                    glTexCoord2f(v[k]->u / 2048.f, v[k]->v / 2048.f);
                    glNormal3fv(nn);
                    glVertex3fv(pp);
                }
            }
            glEnd();
        }
    glPopMatrix();
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
}

// cWheeledVehicle::RenderRoofLights: while the siren sounds, one camera-facing light above the roof, flashing between
// sides and colours (RGB555) in each vehicle's own pattern. Police cars (4 and 18) flash white across the roof and
// the headlamps with blue and red bursts; the fire truck (6) red and white, 8 red and grey, 13 a steady amber, 34
// blue and red, and the rest magenta and green.
// cVehicle::TryToTriggerAlarm: not from the hotwiring app, an alarm that only that triggers stays quiet; a running
// engine, a car with no hotwire class (+0x944 bits 12-13), one that is not a generated car (bit 11) and a dead one
// (+0x77 bit 2 clear) have no alarm to trigger. Otherwise the countdown is 255 and the listener's alarm list is
// queued: the callbacks run in the next cEventManager::Process.
// cWheeledVehicle::HeadLightsOn(on): on only with info +0x8E bit 8 and not both lamps broken (+0xB64 bits 3 and 4,
// which nothing in the port breaks), then cVehicle::HeadLightsOn: +0x94C bit 6, which the render reads. (Its lamp
// model instance +0x5F0 joins or leaves the render list, 0x240 for ClassId 0x2C else 0x150, only on a change and,
// going on, when the vehicle is in view, +0x77 bit 1: the port draws the lamps from the bit.)
void Vehicle::setHeadLights(bool on) {
    const bool lit = on && (infoFlags8e_ >> 8 & 1) && (b64_ & 0x18) != 0x18;
    if (lit == headLights_) return;
    headLights_ = lit;
}

// cWheeledVehicle::UpdateHeadLights: on frames where (gGameFrameCounter + the entity's +0x63 byte) & 3 is 0, for a
// vehicle with a lamp model (+0x608 != 0xFFFF) and no alarm running (+0x96C): with a driver (+0x8E0 & 0x110) and the
// engine running (IsEngineRunning, vtable +0x420) an alive vehicle checks the clock when the sum & 0x7C is 0 too
// (one frame in 128): on outside 07:00 .. 20:00 ((time - 0x14000) unsigned below -0xD000); a dead one goes off. A
// stopped engine goes off; with no driver a running engine leaves an alive vehicle's lights as they are.
void Vehicle::updateHeadLights(uint32_t frame, uint32_t time) {
    const uint32_t f = frame + (uid & 0xFF);
    if (f & 3) return;
    if (lampResource_ == 0xFFFF || alarmTimer != 0) return;
    const bool driver = seatUser[0] != -1 || playerDriving_;
    if (!engineOn) { setHeadLights(false); return; }
    if (driver) {
        if (dead_) { setHeadLights(false); return; }
        if (f & 0x7C) return;
        setHeadLights(time - 0x14000u < 0xFFFF3000u);
        return;
    }
    if (!dead_) return;
    setHeadLights(false);
}

// cCar::StopAlarm: cVehicle::StopAlarm (+0x96C = 0), HeadLightsOn(false) and +0x948 bits 7 and 9 cleared
// (0xFFFFFD7F: the left indicator and the hazards). A bike's is cVehicle::StopAlarm alone.
void Vehicle::stopAlarm() {
    alarmTimer = 0;
    if (bike_) return;
    setHeadLights(false);
    indicators &= 2;
    hazards = false;
}

// cCar::UpdateAlarm with the countdown t (+0x96C) running. Dead (+0x77 bit 2 clear): t to 0, then StopAlarm. Alive:
// t - 1, then by the hotwire class (+0x944 & 0x3000): 1, the horn (event 0x46) and the hazards (+0x948 | 0x200)
// when t & 0xF is 0; 2, the lights on while t bit 2 is set (the horn too when t & 7 is 0), off otherwise; 3, the
// horn (event 0x50) every frame and the lights with t bit 1; 0, StopAlarm. StopAlarm again once t is 0.
// Not ported: cAudioManager::StartDeadEffects(uid, false, t) for a dead class-3 car (it sets the audio entity's
// +0xAC dead-effect state, which the port's sound does not keep).
int Vehicle::updateAlarm() {
    if (alarmTimer == 0) return 0;
    if (dead_) {
        alarmTimer = 0;
        stopAlarm();
        return 0;
    }
    const uint8_t t = (uint8_t)(alarmTimer - 1);
    alarmTimer = t;
    int horn = 0;
    switch (hotwireClass) {
    case 1:
        if ((t & 0xF) == 0) { horn = 0x46; hazards = true; }
        break;
    case 2:
        if (t & 4) {
            setHeadLights(true);
            if ((t & 7) == 0) horn = 0x46;
        } else setHeadLights(false);
        break;
    case 3:
        horn = 0x50;
        setHeadLights((t & 2) != 0);
        break;
    default:
        stopAlarm();
        break;
    }
    if (alarmTimer == 0) stopAlarm();
    return horn;
}

void Vehicle::tryToTriggerAlarm(bool fromHotwire) {
    if (!fromHotwire && alarmOnlyFromHotwire) return;
    if (engineOn) return;   // IsEngineRunning (vtable +0x420)
    if (hotwireClass == 0 || !carGenerated || dead_) return;
    alarmTimer = 0xFF;
    // (+0x80, the listener, is made by the first When... call: with none, the list is empty and Event queues nothing)
    gEventManager().event(alarmCallbacks);
}

void Vehicle::renderRoofLights(const WorldCamera& cam, uint32_t frame) const {
    const uint32_t t = frame + visualSource() * 7;   // shared source slot preserves the siren pattern
    int32_t x = roof_[0], y = roof_[1], z = roof_[2];
    int colour = 0x7FFF, size = 0x1000, side = 1;   // side: -1 left, 1 right, 0 middle
    switch (infoId) {
    case 6: if (t & 8) colour = 0x1F; else side = -1; break;
    case 0xD: side = 0; colour = 0x3FF; break;
    case 8: if (t & 8) colour = 0x1F; else { colour = 0x618C; side = -1; } break;
    case 4: case 0x12:
        if (t & 1) {   // odd frames: the headlamps, a little further forward
            x = info_[3]; y = info_[4] + 0x666; z = info_[5];
            side = (t & 3) == 1 ? -1 : 1;
        } else {
            switch (t % 20) {
            case 2: case 6: colour = 0x7C00; size = 0x2000; side = -1; break;
            case 10: case 14: case 18: side = -1; break;
            case 12: case 16: colour = 0x1F; size = 0x2000; break;
            default: break;
            }
        }
        break;
    default:
        size = infoId == 0x22 ? 0x1000 : 0x2000;
        if (t & 8) colour = infoId == 0x22 ? 0x1F : 0x3E0;
        else { colour = infoId == 0x22 ? 0x7C00 : 0x7C1F; side = -1; }
        break;
    }
    const int32_t lx = side < 0 ? -0x666 - x : side > 0 ? x + 0x666 : 0;
    int32_t l[3] = {lx, y, z + 0x333}, w[3];
    localToWorld(l, w);
    const float p[3] = {w[0] / 4096.f, w[1] / 4096.f, w[2] / 4096.f};
    const uint32_t abgr = 0xFF000000u | (uint32_t)((colour & 0x1F) << 3) | (uint32_t)((colour >> 5 & 0x1F) << 3) << 8 |
                          (uint32_t)((colour >> 10 & 0x1F) << 3) << 16;
    DrawSheetSprite(0xE, abgr, p, cam.right, cam.up, size / 4096.f, size / 4096.f);
}
