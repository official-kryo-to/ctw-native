// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Street furniture: lamp posts, bins, benches, hydrants, signs ... (cDynamicPropManager, cLightManager::AddPropLights).
//
// Placement: section 6 of each world.bin collision cell (cWorldSector +0x120), u32 count then 20-byte
//   sPackedPropData {u16 prop, u16 kind (1 = garage door), i16 heading, u16 state (runtime), i32 x, y, z}.
//   SpawnProp handles kind 1 specially; SetupDynamimcPropData reads the canonical kind from the definition.
// Definitions: gGameDir[16] (cDynamicPropManager::LoadPropsData), one per prop until 0xDEADBEEF:
//   u16 model (resource id), u16 broken model (0xFFFF = keep model, 0xFFFE = remove), u16 0xDEAD, i8 kind, u8 shape count, then shapes
//   {u32 type, ...}: 1 box {offset x y z (bottom centre), size x y z}, 2 cylinder {offset (base), radius, height},
//   3 sphere {offset (centre), radius}, 4 mesh header, 5 mesh vertex, 6 mesh triangle (16 bytes each).
// Lights: gGameDir[19] (cLightManager::LoadDynamicLightData), 28 bytes each {u16 prop, u8 type, u8,
//   offset x y z, u32 size, u32 RGB555 colour, u32}; AddPropLights adds every entry whose prop matches.
// Kinds (ePropDef, definition byte +6): gGameDir[17], 16 bytes each until 0xDEAD at +14 {u8 hit effect,
//   u8 smash effect (selects a case in Smash1..4 and gPropSfx), u8 health, u8 x5 flags, i16, i16 smash force, i16 uproot force, 0xDEAD};
//   forces are 20.12, negative = never. cDynamicProp::ApplyWorldForce: f = |force| * 0x111 >> 12; the prop is
//   uprooted when f >= uproot force and smashed when f >= smash force.
// All values are 20.12 fixed point; a prop is rotated about z by its heading (65536 = full turn).
#pragma once
#include "gfx/model.h"
#include "world/collision.h"
#include "world/worldmap.h"
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

class PropLibrary {
public:
    bool load();                                           // needs Assets_Open
    int count() const { return (int)defs_.size(); }
    const Model* model(int prop);                          // loaded on first use; nullptr if it has none
    // The prop's collision shapes in world space (boxes and cylinders; spheres become short cylinders).
    void shapes(const Collision::Prop& p, std::vector<Collision::Box>& boxes, std::vector<Collision::Cyl>& cyls,
                std::vector<Collision::Mesh>& meshes) const;
    void lights(const Collision::Prop& p, std::vector<WorldLight>& out) const;
    void draw(const Collision::Prop& p);                   // with the current GL matrices and lights
    // Which materials drawModel and Vehicle::render draw: opaque ones belong to render list 0, translucent ones to the
    // model's own list (cBucketManager::Draw), and the lists are drawn apart (WorldRenderer's hooks).
    enum Pass { Opaque = 1, Translucent = 2 };
    static int passes;
    static void drawModel(const Model& m, const float matrix[16]);   // any model at a column-major matrix
    float radius(int prop);                                // for visibility tests, world units
    const Model* brokenModel(int prop);                    // the model cDynamicProp::SwapModel uses, or nullptr
    const Model* smashedModel(int prop);                   // SwapModel's replacement, retention or removal
    struct Kind {   // forces < 0: never; preserve the old fields and their order
        union { uint8_t hitEffect; uint8_t smashType; };   // smashType was the old name for the hit effect
        uint8_t health;
        float smashForce, uprootForce;
        uint8_t smashEffect = 0;
        int32_t mass = 4096;               // kind +8; -4096 is infinite mass
        bool planar = false;              // kind +7: keep the object upright
        bool bulletDamage = false;        // kind +3: allow damage kinds 1 and 2
        bool meleeDamage = false;         // kind +4: allow damage kinds 0, 11 and 12
        bool inflammable = false;         // kind +5: cDynamicProp::IsInflammable
    };
    const Kind* kind(int k) const { return k >= 0 && k < (int)kinds_.size() ? &kinds_[k] : nullptr; }
    const Kind* kindForProp(int prop) const {
        return prop >= 0 && prop < (int)defs_.size() ? kind(defs_[prop].kind) : nullptr;
    }
    // Footprint for impact tests: radius around the position and height, world units (0 = not solid).
    void footprint(int prop, float& radius, float& height) const;
    struct Physics { int32_t half[3], centre[3], cg[3]; };
    bool physics(int prop, Physics& out) const;  // SetupDynamimcPropData's first primitive, local Q12
private:
    struct Shape { uint32_t type; int32_t v[6]; };
    struct Def { uint16_t model, broken; int8_t kind = 0; std::vector<Shape> shapes; };
    struct Light { uint16_t prop; uint8_t type; int32_t offset[3]; int32_t size; uint16_t colour; };
    std::vector<Def> defs_;
    std::vector<Light> lights_;
    std::vector<Kind> kinds_;
    std::map<int, std::unique_ptr<Model>> models_;
    friend struct PropTestAccess;
};

// Rotates a local offset (20.12) by the prop's heading and adds its position.
void PropToWorld(const Collision::Prop& p, const int32_t local[3], int32_t out[3]);
