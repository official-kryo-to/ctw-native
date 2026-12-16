// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "boat.h"
#include "vehicle.h"
#include "gfx/assets.h"
#include "gfx/model.h"
#include "world/collision.h"
#include <glad/gl.h>
#include <algorithm>
#include <cmath>
#include <cstring>

static int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }
static inline int32_t mulq(int64_t a, int64_t b) { return (int32_t)((a * b) >> 12); }
static inline int64_t isqrt(int64_t v) { return v <= 0 ? 0 : (int64_t)std::sqrt((double)v); }
static int16_t atan2q(int32_t y, int32_t x) { return (int16_t)std::clamp((int)(atan2f((float)y, (float)x) * 10430.f), -0x8000, 0x7FFF); }

static const int32_t kGravityZ = -0x1D000;   // GravityVector (cPhysical static init), as vehicle.cpp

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
    // Not ported: BoatFrontLong/Lat (+0x40/+0x42), BoatBackLong/Lat (+0x44/+0x46), BoatDrag (+0x3E),
    // BoatPropellerForce (+0x58), BoatTimeToGetToMaxRPM (+0x6C), the hand-brake offsets and body-sway coeffs
    // (+0x74..+0x88). They drive propulsion, water drag, the propeller and the hull sway (Bateaux C/D).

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
}

void Boat::init(const VehicleInfo& info, int id, const int32_t p[3], int16_t h) {
    infoId = id;
    setPropertiesFromVehicleInfo(info);
    placeUpright(p, h);
    physics_ = false;
    simple_ = false;
    inWater = false;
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

// cBoat::GetWaterHeight: the buoyancy at one hull-box corner (local, z = 0). A submerged corner takes an upward
// spring force 30 * (BoatSpringStiffness * depth >> 12) and a damper 30 * (BoatSpringDamp * -velocityZ >> 12),
// applied at the corner so the resulting torque self-levels the hull. The water surface is flat (wave displacement
// global, BSS/runtime-set, is Not ported: the port models a fixed water height).
void Boat::applyBuoyancyAt(Collision* col, const int32_t localSample[3]) {
    // cPhysical::GetWorldPosition(local): the local offset through the entity matrix (rows right / forward / up).
    int32_t world[3];
    for (int k = 0; k < 3; ++k)
        world[k] = pos[k] + (int32_t)(((int64_t)localSample[0] * right[k] + (int64_t)localSample[1] * fwd[k] +
                                       (int64_t)localSample[2] * up[k]) >> 12);
    int32_t surfaceZ;
    if (!waterSurfaceZ(col, world, surfaceZ)) return;
    const int32_t depth = surfaceZ - world[2];   // > 0 when the corner is below the surface
    if (depth <= 0) return;
    int32_t sf = mulq(springStiffness_, depth);
    int32_t springForce[3] = {0, 0, (sf << 5) - (sf << 1)};   // 30 * sf
    applyWorldForce(world, springForce, 1);
    int32_t vel3[3];
    velocityAt(world, vel3);
    int32_t df = mulq(springDamp_, -vel3[2]);
    int32_t dampForce[3] = {0, 0, (df << 5) - (df << 1)};     // 30 * df
    applyWorldForce(world, dampForce, 1);
}

void Boat::calcForces(Collision* col) {   // cBoat::CalcForces (in-water flotation subset)
    int32_t waterZ;
    inWater = isBoatInWater(waterZ, col);
    if (!inWater) return;   // Not ported: out-of-water proximity/propeller-kill path (cProcessIterator); Bateaux C
    // Gravity: the net mass * GravityVector at the centre of gravity. The original splits it across a hull point and
    // the CG with a pitch-trim factor; that trim distribution is Not ported (Bateaux C).
    int32_t cg[3];
    worldCG(cg);
    int32_t gravity[3] = {0, 0, mulq(kGravityZ, mass_)};
    applyWorldForce(cg, gravity, 1);
    // Buoyancy at the four XY corners of the collision box (local z = 0).
    const int32_t corners[4][3] = {{hx, hy, 0}, {-hx, hy, 0}, {hx, -hy, 0}, {-hx, -hy, 0}};
    for (const auto& c : corners) applyBuoyancyAt(col, c);
    // Not ported: propeller thrust, water drag (CalcDragFromWater), the submerged explosion, the wake/spray
    // emitters (cBoatWakeEmitter) and cBoat::HandleFreeze's idle freeze / heading hold. Bateaux C/D.
}

void Boat::act(Collision* col) {   // cVehicle::Process -> cBoat::Act -> cBoat::UpdatePhysics (no yoke input)
    setToPhysics(true);
    calcForces(col);
}

void Boat::process(Collision* /*col*/) {
    // cPhysicalIntegrator::Process for a boat on open water: recalcKinematics + integrateStep. cBoat::UseSpringCollision
    // is false, so no car spring collision runs; the static-world collision sweep near a shore is Not ported (Bateaux C).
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
