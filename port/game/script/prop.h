// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The dynamic props a script makes (WorldImpl::CreateDynamicProp) and its handle on one: solid, drawn with the world, hit
// by the player's fists, his special attacks and bullets, and aimed at by the player's sensor cone. The handle has the
// original's method names.
//
// Not ported: cDynamicProp::ApplyWorldForce on them (being pushed over; a prop that is proof against being run over,
// Entity::SetProofs' second flag, takes no force: KEN_A02's dummy always is), and what vehicles, blasts and fire do to
// them. A prop the script lets go of (Release) stays where it is until its sector goes.
#pragma once
#include "../damage.h"
#include "../events.h"
#include "area.h"
#include <cstdint>
#include <memory>

namespace script {

struct PropBody {   // the cDynamicProp
    uint32_t uid = 0;
    int model = 0, def = 0;                  // ePropModel; +0x4E8 bits 3 to 8: ePropDef
    int32_t pos[3] = {0, 0, 0};
    int16_t right[3] = {0x1000, 0, 0}, fwd[3] = {0, 0x1000, 0}, up[3] = {0, 0, 0x1000};   // +0x3C
    int16_t heading = 0;
    int32_t half[3] = {0, 0, 0};             // the collision box about pos (cSimpleMover::SetCollisionPrimitiveBox)
    int32_t bound = 0;                       // its bound radius
    int8_t health = 0;                       // +0x4F2
    bool smashable = true, smashed = false;  // +0x4E8 bits 31 and 30
    bool held = true;                        // a script refers to it
    uint16_t proofs = 0;                     // +0x6E (Entity::SetProofs, SetTargetable)
    uint8_t targetPriority = 2;              // +0x76
    uint8_t damagedFrames = 0;               // +0x64 bits 4 and 5
    uint8_t attackDelay = 0;                 // +0x4F7: frames until the next special attack counts
    int damageType = 0;                      // +0x75
    DamageInfo::Source damagedBy = DamageInfo::NoSource;   // +0x88
    CallBackList whenDamaged;                // the listener's +8
    bool alive() const { return !smashed; }
    void rotate(int16_t x, int16_t y, int16_t z);   // cEntity::SetRotation
};

enum PlayerHit { kPunch = 0, kRoundhouse = 1, kKick = 2 };   // which of the player's lists an object he hits fires

class DynamicProp {
public:
    DynamicProp() = default;
    static DynamicProp Create(Game& g, int model);   // WorldImpl::CreateDynamicProp
    bool IsValid() const { return body() != nullptr; }
    bool IsAlive() const { return body() && body()->alive(); }
    void Release();
    void Delete();
    void SetPosition(const int32_t pos[3]) const;
    void SetHeading(int degrees) const;
    void SetRotation(const int32_t degrees[3]) const;   // Q12 degrees about x, y and z
    void SetPropDef(int def) const;                     // its health becomes the definition's
    void SetSmashable(bool on) const;
    void SetHealth(int health) const;
    void SetTargetable(bool on) const;
    void SetTargetPriority(int priority) const;
    void SetProofs(bool a1, bool a2, bool a3, bool a4, bool a5, bool a6, bool a7, bool a8, bool a9) const;
    bool LastDamagedByPlayer() const;                   // GetLastDamageBy() == the player
    int GetLastDamageType() const;
    bool GetDamagedInLastFrame() const;
    void WhenDamaged(const CallBack& callback) const;
    PropBody* body() const;
    operator EntityRef() const { return body() ? EntityRef::prop(uid_) : EntityRef{}; }
private:
    Game* g_ = nullptr;
    uint32_t uid_ = 0;
};

// ScriptPlayer::WhenPunchObject, WhenRoundhouseObject and WhenKickObject: each time he hits a script's prop so
void WhenPlayerHitsObject(Game& g, PlayerHit how, const CallBack& callback);

void DamageProp(Game& g, PropBody& prop, const DamageInfo& info, PlayerHit how = kPunch);   // cDynamicProp::Damage
// the props' part of cMeleeBasedWeapon::HitStuffHelper, for the scripts' props
void MeleeHitProps(Game& g, const int32_t pos[3], const int16_t fireDir[3], uint32_t damage, int weaponType,
                   bool localPlayer, uint32_t uid);
void PlayerSpecialAttack(Game& g);   // the roundhouse or the flying kick he is in the middle of, once a frame
void ProcessProps(Game& g);          // once a frame
void RenderProps(Game& g);

}   // namespace script
