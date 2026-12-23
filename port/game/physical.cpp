// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cPhysical + the static-world part of cPhysicalIntegrator. Moved out of vehicle.cpp without a change to the
// arithmetic; see physical.h. The small static helpers are the same ones vehicle.cpp uses.
#include "physical.h"
#include "world/collision.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <vector>

static int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }
static inline int32_t mulq(int64_t a, int64_t b) { return (int32_t)((a * b) >> 12); }
static inline int64_t isqrt(int64_t v) { return v <= 0 ? 0 : (int64_t)std::sqrt((double)v); }
static void normalise(int32_t v[3]) {
    double l2 = (double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2];
    if (l2 <= 0) return;
    float inv = 1.f / std::sqrt((float)l2);
    for (int i = 0; i < 3; ++i) { float f = inv * (float)v[i]; v[i] = (int32_t)((f >= 0 ? 0.5f : -0.5f) + f * 4096.f); }
}

static bool dbg() { static int d = getenv("CTW_CARDBG") ? 1 : 0; return d; }
#define DBG(...) do { if (dbg()) printf(__VA_ARGS__); } while (0)

// ============================================================================================== cPhysical
void Physical::placeUpright(const int32_t p[3], int16_t h) {
    int s = fastsin(h), c = fastsin(h + 0x4000);
    right[0] = (int16_t)c; right[1] = (int16_t)-s; right[2] = 0;
    fwd[0] = (int16_t)s; fwd[1] = (int16_t)c; fwd[2] = 0;
    up[0] = 0; up[1] = 0; up[2] = 0x1000;
    pos[0] = p[0]; pos[1] = p[1]; pos[2] = p[2];
    float hh = h * 9.587378e-05f;   // quaternion: rotation about z by -h (headings are clockwise)
    q_[0] = 0; q_[1] = 0; q_[2] = sinf(-hh * 0.5f); q_[3] = cosf(-hh * 0.5f);
    syncFromIntegrator();
}

void Physical::deadStop() {   // cPhysical::DeadStop -> cSimpleMover::DeadStop
    vel[0] = vel[1] = vel[2] = 0;
    for (int k = 0; k < 3; ++k) accel_[k] = force_[k] = torque_[k] = 0;   // +0xF8..+0x11B
}

int32_t Physical::speed() const { return (int32_t)isqrt((int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2]); }

void Physical::syncFromIntegrator() {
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

void Physical::worldCG(int32_t o[3]) const {
    if (physics_) { o[0] = cgWorld_[0]; o[1] = cgWorld_[1]; o[2] = cgWorld_[2]; return; }
    for (int k = 0; k < 3; ++k) o[k] = pos[k] + mulq(cgLocal_[0], right[k]) + mulq(cgLocal_[1], fwd[k]) + mulq(cgLocal_[2], up[k]);
}

void Physical::velocityAt(const int32_t p[3], int32_t o[3]) const {   // cPhysical::GetVelocityAtWorldPos
    int32_t cg[3];
    worldCG(cg);
    int32_t r[3] = {p[0] - cg[0], p[1] - cg[1], p[2] - cg[2]};
    o[0] = vel[0] + (int32_t)(((int64_t)angVel[1] * r[2] - (int64_t)angVel[2] * r[1]) >> 12);
    o[1] = vel[1] + (int32_t)(((int64_t)angVel[2] * r[0] - (int64_t)angVel[0] * r[2]) >> 12);
    o[2] = vel[2] + (int32_t)(((int64_t)angVel[0] * r[1] - (int64_t)angVel[1] * r[0]) >> 12);
}

void Physical::setToPhysics(bool on) {   // cPhysical::SetToPhysics
    if (attachedTo_) return;
    if (on && !physics_) {
        physics_ = true;
        for (int k = 0; k < 3; ++k) cgWorld_[k] = pos[k] + mulq(cgLocal_[0], right[k]) + mulq(cgLocal_[1], fwd[k]) + mulq(cgLocal_[2], up[k]);
    } else if (!on && physics_) {
        for (int k = 0; k < 3; ++k) { vel[k] = angVel[k] = force_[k] = torque_[k] = 0; }
        physics_ = false;
    }
}

bool Physical::velocityBelow(int32_t tol) const {   // cPhysical::IsVelocityBelowTolerance
    int64_t t2 = ((int64_t)tol * tol) >> 12;
    int64_t s2 = (int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] + (int64_t)vel[2] * vel[2];
    int32_t ry = hz - cgLocal_[2], rx = hx - cgLocal_[0], rz = hy - cgLocal_[1];
    int32_t v1 = vel[1] + (int32_t)(((int64_t)angVel[0] * ry - (int64_t)angVel[2] * rx) >> 12);
    int32_t v0 = vel[0] + (int32_t)(((int64_t)angVel[2] * rz - (int64_t)angVel[1] * ry) >> 12);
    int32_t v2 = vel[2] + (int32_t)(((int64_t)angVel[1] * rx - (int64_t)angVel[0] * rz) >> 12);
    return (((int64_t)v1 * v1 + (int64_t)v0 * v0 + (int64_t)v2 * v2) >> 12) <= t2 && s2 <= t2 * 0x1000;
}

void Physical::applyWorldForce(const int32_t p[3], const int32_t f[3], int) {
    // cPhysical::ApplyWorldForce. (cWheeledVehicle::ApplyWorldForce's simple-physics flattening is the override.)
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

void Physical::recalcKinematics() {   // cPhysical::RecalcKinematics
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
}

void Physical::integrateStep(int32_t dt) {   // cPhysical::Integrate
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

void Physical::spheres(int32_t (*out)[4], int& n) const {   // cPhysical::CalcSpheres(SSphere*)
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

void Physical::bboxVerts(int32_t o[8][3]) const {   // cPhysical::GetWorldBBoxVertices
    int32_t c[3];
    for (int k = 0; k < 3; ++k) c[k] = pos[k] + mulq(collOffset_[0], right[k]) + mulq(collOffset_[1], fwd[k]) + mulq(collOffset_[2], up[k]);
    static const int sg[8][3] = {{1, 1, 1}, {-1, 1, 1}, {-1, -1, 1}, {1, -1, 1}, {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}};
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 3; ++k)
            o[i][k] = c[k] + sg[i][0] * mulq(hx, right[k]) + sg[i][1] * mulq(hy, fwd[k]) + sg[i][2] * mulq(hz, up[k]);
}

int32_t Physical::impactTerm(const int32_t n[3], const int32_t r[3]) const {   // cPhysical::CalcImpactTerm
    if (!mass_) return 0;
    float rn[3] = {((int64_t)r[1] * n[2] - (int64_t)r[2] * n[1]) / 4096.f, ((int64_t)n[0] * r[2] - (int64_t)r[0] * n[2]) / 4096.f,
                   ((int64_t)r[0] * n[1] - (int64_t)n[0] * r[1]) / 4096.f};
    float a[3];
    for (int i = 0; i < 3; ++i) a[i] = invIWorld_[i][0] * rn[0] + invIWorld_[i][1] * rn[1] + invIWorld_[i][2] * rn[2];
    float c[3] = {(a[1] * r[2] - a[2] * r[1]) / 4096.f, (a[2] * r[0] - a[0] * r[2]) / 4096.f, (a[0] * r[1] - a[1] * r[0]) / 4096.f};
    return (int32_t)((c[0] * n[0] + c[1] * n[1] + c[2] * n[2]) / 4096.f);
}

// ============================================================================================== integrator
void Physical::integrate(Collision* col) {   // cPhysicalIntegrator::Process for this body
    preIntegrate();
    if (!physics_) return;
    DBG("integrate: force %d %d %d torque %d %d %d vel %.2f %.2f %.2f\n", force_[0], force_[1], force_[2], torque_[0], torque_[1], torque_[2], vel[0] / 4096.f, vel[1] / 4096.f, vel[2] / 4096.f);
    recalcKinematics();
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

void Physical::simpleCollision(Collision* col) {   // cPhysicalIntegrator::SimpleCollision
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
    if (iters == 0) onIntegratorFrozen();   // IntegratorFrozen
}

void Physical::fullCollision(Collision* col, bool) {   // cPhysicalIntegrator::FullCollision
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
            onIntegratorFrozen();
            return;
        }
        first = false;
    }
}

void Physical::calcImpactEnv(const Rec& rc, bool friction) {   // cPhysicalIntegrator::CalcImpactEnv + CalcImpact2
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
        onWallImpact();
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
    matchDrivenWheels();   // cWheeledVehicle::OnCollisionPost: the wheels match the ground speed
    if (!noFriction) {   // (not reported while resting on the surface)
        reportStaticCollision(f, rc.p, rc.n);
    }
}

void Physical::springImpact(const Rec& rc) {   // cPhysicalIntegrator::SpringImpact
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

void Physical::fullSprings(Collision* col) {   // cPhysicalIntegrator::FullSpringCollision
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

void Physical::simpleSprings(Collision* col) {   // cPhysicalIntegrator::SimpleSpringCollision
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
