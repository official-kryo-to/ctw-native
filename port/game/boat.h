// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Boats: a port of cBoat (ClassId 0x29, derives cVehicle -> cPhysical) on the shared Physical rigid-body base.
// This card (Bateaux B) covers only "a boat appears on the water and floats": the entity, its properties from the
// vehicle-info table (resource 1994, 0x138-byte records), the flotation model and the per-frame integrate + render.
// Propulsion, steering, water drag, the propeller, the wake/spray emitters and shore collision are Bateaux C/D.
//
// Flotation (cBoat::CalcForces, the in-water subset): buoyancy is sampled at the four XY corners of the collision
// box (local z = 0). Each submerged corner takes an upward spring force 30 * (BoatSpringStiffness * depth >> 12)
// plus a damper 30 * (BoatSpringDamp * -velZ >> 12), applied at the corner so the torque self-levels the hull
// (cBoat::GetWaterHeight). Gravity is mass * GravityVector at the centre of gravity. The game's water surface is
// flat here (-2.5 lake / -7.5 sea), as the port models it, so the wave displacement global is Not ported.
#pragma once
#include <cstdint>
#include "physical.h"

class Collision;
struct Model;
struct VehicleInfo;

class Boat : public Physical {
public:
    // cBoat::cBoat + cBoat::SetPropertiesFromVehicleInfo, then placed upright at pos/heading.
    void init(const VehicleInfo& info, int infoId, const int32_t pos[3], int16_t heading);
    // cVehicle::Process -> cBoat::Act -> cBoat::UpdatePhysics: the flotation forces for this frame (no yoke input).
    void act(Collision* col);
    // cPhysicalIntegrator::Process for this body (open water: recalcKinematics + integrateStep).
    void process(Collision* col);
    // cVehicleModelInstance: the model at the entity matrix (rows right / forward / up).
    void render(const Model* model) const;

    int16_t heading() const;   // cEntity::Heading
    int32_t boundRadius() const { return hx > hy ? (hx > hz ? hx : hz) : (hy > hz ? hy : hz); }

    int infoId = 0, palette = 26;
    uint32_t uid = 0;

    bool inWater = false;   // cEntity +0x64 bit 1

private:
    void setPropertiesFromVehicleInfo(const VehicleInfo& info);   // cBoat::SetPropertiesFromVehicleInfo
    void calcForces(Collision* col);                              // cBoat::CalcForces (flotation subset)
    // cBoat::GetWaterHeight: the spring + damper buoyancy at one hull-box corner (local, z = 0).
    void applyBuoyancyAt(Collision* col, const int32_t localSample[3]);
    // cBoat::GetGroundForBoat + the port's water surface: surfaceZ of the water under a world point; false over land.
    bool waterSurfaceZ(Collision* col, const int32_t worldPos[3], int32_t& surfaceZ) const;
    bool isBoatInWater(int32_t& waterZ, Collision* col) const;    // cBoat::IsBoatInWater
    void modelMatrix(float out[16]) const;

    int32_t springStiffness_ = 0;   // +0xa04 (BoatSpringStiffness, record +0x34)
    int32_t springDamp_ = 0;        // +0xa08 (BoatSpringDamp, record +0x36)

    friend struct BoatTestAccess;
};
