// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cPhysical and the static-world part of cPhysicalIntegrator, extracted from Vehicle so the wheeled vehicles and a
// future Boat can share one rigid-body base (in the game cBoat and the cars both derive cPhysical -> cVehicle).
// This is a pure structural split of what used to live in vehicle.cpp: the arithmetic is unchanged - the game's
// fixed point (20.12 units, Q12 vectors), including the game's negated angular convention, as vehicle.cpp notes.
//
// The integrator passes (CalcImpactEnv, the collision and spring sweeps) run here, but a few steps are a
// wheeled vehicle's and not a plain rigid body's: the simple-physics flattening in ApplyWorldForce, the tyre
// traction a wall takes, the driven wheels matching the ground after a hit, the damage a collision reports, and
// the IntegratorFrozen flag. Those are the virtual hooks below; Vehicle overrides them, the base (and a future
// Boat) default them to nothing. Nothing else about cPhysical is virtual - the vtable is new to this class.
#pragma once
#include <cstdint>

class Collision;

class Physical {
public:
    // entity matrix (cEntity +0x3C): rows right, forward, up (Q12), position +0x50
    int16_t right[3], fwd[3], up[3];
    int32_t pos[3];
    int32_t vel[3] = {0, 0, 0}, angVel[3] = {0, 0, 0};   // +0xB8 (units/s), +0xEC
    int32_t hx = 0, hy = 0, hz = 0;   // collision box half size (+0xC4)

    virtual ~Physical() = default;
    int32_t speed() const;
    int32_t mass() const { return mass_; }        // cPhysical::GetMass (+0x1A8)
    bool physicsActive() const { return physics_; }
    void setToPhysics(bool on);                    // cPhysical::SetToPhysics
    // cPhysical::DeadStop: no speed (cSimpleMover's), and no acceleration, force or torque; the spin is kept
    void deadStop();
    void integrate(Collision* col);                // cPhysicalIntegrator::Process for this body
    void collisionSpheres(int32_t (*out)[4], int& n) const { spheres(out, n); }   // cPhysical::CalcSpheres
    void velocityAtWorldPos(const int32_t p[3], int32_t out[3]) const { velocityAt(p, out); }

protected:
    struct Rec { int32_t p[3]; int32_t n[3]; int32_t t; int32_t depth; int surface; };   // sCollisionRecord

    // cPhysical
    void syncFromIntegrator();
    void worldCG(int32_t out[3]) const;
    void velocityAt(const int32_t p[3], int32_t out[3]) const;
    void placeUpright(const int32_t p[3], int16_t heading);
    bool velocityBelow(int32_t tol) const;
    void setToSimple(bool on) { simple_ = on; }   // cVehicle::SetToSimplePhysics
    virtual void recalcKinematics();   // cVehicle's adds its auto-level spin
    void integrateStep(int32_t dt);
    void spheres(int32_t (*out)[4], int& n) const;
    void bboxVerts(int32_t out[8][3]) const;
    int32_t impactTerm(const int32_t n[3], const int32_t r[3]) const;
    // cPhysicalIntegrator (the static world)
    void fullCollision(Collision* col, bool meshNear);
    void simpleCollision(Collision* col);
    void fullSprings(Collision* col);
    void simpleSprings(Collision* col);
    void calcImpactEnv(const Rec& r, bool friction);
    void springImpact(const Rec& r);

    // cWheeledVehicle steps the integrator reaches into: Vehicle overrides them, a plain rigid body leaves them be.
    // cPhysical::ApplyWorldForce; Vehicle::applyWorldForce wraps it with cWheeledVehicle::ApplyWorldForce's
    // simple-physics flattening, so every internal call here dispatches through the override.
    virtual void applyWorldForce(const int32_t p[3], const int32_t f[3], int type);
    virtual void preIntegrate() {}            // the tyre ground-skip frame counter
    virtual void onWallImpact() {}            // CalcImpactEnv on a wall: cWheeledVehicle::LoseTraction
    virtual void matchDrivenWheels() {}       // cWheeledVehicle::OnCollisionPost: the wheels match the ground speed
    // cAggressiveDriving::OnCollision + cVehicle::DoOnCollisionWorking against the static world
    virtual void reportStaticCollision(const int32_t f[3], const int32_t p[3], const int32_t n[3]) {}
    virtual void onIntegratorFrozen() {}      // IntegratorFrozen (+0xB64 bit 7)

    uint32_t attachedTo_ = 0;                // the uid of what it is attached to (cEntity +0x6C and the link)
    // physical state (offsets are cPhysical's)
    int32_t cgLocal_[3] = {0, 0, 0};        // +0x11C
    int32_t collOffset_[3] = {0, 0, 0};     // +0x190 (box centre, local)
    int32_t sphereFirst_[3] = {0, 0, 0}, sphereStep_[3] = {0, 0, 0};   // +0x19C, +0x128
    int sphereCount_ = 2;                    // +0x1D8
    int32_t sphereR_ = 0x800;                // +0x1B0
    int32_t mass_ = 0x1000, invMass_ = 0x1000;       // +0x1A8, +0x1AC
    int32_t invInertia_[3] = {0, 0, 0};      // +0x134 (local diagonal)
    float q_[4] = {0, 0, 0, 1};              // +0x140 (x, y, z, w)
    float rot_[3][3];                         // +0x150 rows = local axes in world
    int32_t cgWorld_[3] = {0, 0, 0};         // +0x164
    float invIWorld_[3][3];                   // +0x170
    int32_t force_[3] = {0, 0, 0}, torque_[3] = {0, 0, 0};   // +0x104, +0x110
    int32_t accel_[3] = {0, 0, 0};            // +0xF8: the last force x inverse mass (RecalcKinematics)
    bool physics_ = false;                    // +0x1DA
    bool simple_ = false;                     // +0x956
    bool collided_ = false, collidedPrev_ = false;   // +0x1DF, +0x1E0
    bool meshNear_ = false;                   // +0x1DE
    bool playerDriving_ = false;              // +0x1E7
};
