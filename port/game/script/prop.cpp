// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/prop.h"
#include "fixedmath.h"
#include "game.h"
#include "particles.h"
#include "pedyoke.h"
#include "sound.h"
#include "weapons.h"
#include <algorithm>
#include <cmath>

namespace script {

namespace {
constexpr uint32_t kPropOwner = 0x90000000u;   // the runtime collision shapes' owners (pickups.cpp: 0x80000000)
constexpr int kAnimsPerBody = 0x113;

int32_t root(int64_t v) { return (int32_t)(uint32_t)std::sqrt((double)(uint64_t)v); }
int64_t dot(const int32_t a[3], const int32_t b[3]) {
    return (int64_t)a[0] * b[0] + (int64_t)a[1] * b[1] + (int64_t)a[2] * b[2];
}

void place(Game& g, const PropBody& p) {   // solid where it stands, as the pickups' props are
    Collision::RuntimeShapes shapes;
    const Collision::Prop at{(uint16_t)p.model, 0, p.heading, 0, p.pos[0], p.pos[1], p.pos[2]};
    g.props.shapes(at, shapes.boxes, shapes.cyls, shapes.meshes);
    g.collision.setRuntimeShapes(kPropOwner | p.uid, std::move(shapes));
}

// cDynamicProp::Smash, for a prop that can be smashed and is not yet. Its model is the one with no broken version
// (0xFFFF in its definition) and keeps standing.
// Not ported: the bursts of the smash effects other than wood's 11 and 12 (KEN_A02's prop has only these two), and the
// models that change or go when smashed
void smash(Game& g, PropBody& p, const int32_t force[3]) {
    if (!p.smashable || p.smashed) return;
    p.smashed = true;
    const auto* def = g.props.kind(p.def);
    const int effect = def ? def->smashEffect : 0;
    TheSound().propSmash(p.pos, effect);
    if (effect != 11 && effect != 12) return;
    int32_t d[3] = {force[0], force[1], force[2]};
    if (dot(d, d) >= 0x641) Normalise3(d);
    const uint32_t brown = 92 | 75 << 8 | 45 << 16;
    const uint32_t ambient = g.world.timeCycle().ok() ? g.world.timeCycle().colour(13) : 0x808080u;
    TheParticles().add<WoodEmitter>(p.pos, (int16_t)(d[0] / 14), (int16_t)(d[1] / 14), p.bound, brown, brown, true, ambient);
}
}   // namespace

// CMatrix43::MakeRotationX x MakeRotationY x MakeRotationZ: the rows are the right, forward and up vectors
void PropBody::rotate(int16_t x, int16_t y, int16_t z) {
    const auto c = [](int16_t a) { return fastsinq(a + 0x4000); };
    const auto s = [](int16_t a) { return fastsinq(a); };
    const int X[3][3] = {{0x1000, 0, 0}, {0, c(x), -s(x)}, {0, s(x), c(x)}};
    const int Y[3][3] = {{c(y), 0, -s(y)}, {0, 0x1000, 0}, {s(y), 0, c(y)}};
    const int Z[3][3] = {{c(z), -s(z), 0}, {s(z), c(z), 0}, {0, 0, 0x1000}};
    heading = z;
    int xy[3][3];
    int16_t* rows[3] = {right, fwd, up};
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) xy[i][k] = (X[i][0] * Y[0][k] + X[i][1] * Y[1][k] + X[i][2] * Y[2][k]) >> 12;
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) rows[i][k] = (int16_t)((xy[i][0] * Z[0][k] + xy[i][1] * Z[1][k] + xy[i][2] * Z[2][k]) >> 12);
}

DynamicProp DynamicProp::Create(Game& g, int model) {
    static uint32_t next = 0;
    auto p = std::make_shared<PropBody>();
    p->uid = ++next & 0xFFFFFFF;
    p->model = model;
    PropLibrary::Physics shape;
    if (g.props.physics(model, shape)) std::copy(shape.half, shape.half + 3, p->half);
    p->bound = root(dot(p->half, p->half));
    if (const auto* kind = g.props.kindForProp(model)) p->health = (int8_t)kind->health;
    g.focus(p->pos);   // (at the player until the script puts it somewhere)
    g.script.props.push_back(p);
    DynamicProp handle;
    handle.g_ = &g;
    handle.uid_ = p->uid;
    return handle;
}

PropBody* DynamicProp::body() const {
    if (!g_ || !uid_) return nullptr;
    for (const auto& p : g_->script.props) if (p->uid == uid_ && p->held) return p.get();
    return nullptr;
}

void DynamicProp::Release() {
    if (PropBody* p = body()) p->held = false;
    uid_ = 0;
}

void DynamicProp::Delete() {
    if (!body()) return;
    g_->collision.removeRuntimeShapes(kPropOwner | uid_);
    auto& all = g_->script.props;
    all.erase(std::remove_if(all.begin(), all.end(), [&](const auto& p) { return p->uid == uid_; }), all.end());
    uid_ = 0;
}

void DynamicProp::SetPosition(const int32_t pos[3]) const {
    if (PropBody* p = body()) { std::copy(pos, pos + 3, p->pos); place(*g_, *p); }
}
void DynamicProp::SetHeading(int degrees) const {
    if (PropBody* p = body()) { p->rotate(0, 0, (int16_t)(degrees * 0xB6)); place(*g_, *p); }
}
void DynamicProp::SetRotation(const int32_t d[3]) const {
    if (PropBody* p = body())
        p->rotate((int16_t)((uint32_t)d[0] >> 12) * 0xB6, (int16_t)((uint32_t)d[1] >> 12) * 0xB6, (int16_t)((uint32_t)d[2] >> 12) * 0xB6);
}
void DynamicProp::SetPropDef(int def) const {
    PropBody* p = body();
    if (!p) return;
    p->def = def & 0x3F;
    if (const auto* kind = g_->props.kind(p->def)) p->health = (int8_t)kind->health;
}
void DynamicProp::SetSmashable(bool on) const { if (PropBody* p = body()) p->smashable = on; }
void DynamicProp::SetHealth(int health) const { if (PropBody* p = body()) p->health = (int8_t)health; }
void DynamicProp::SetTargetable(bool on) const {
    if (PropBody* p = body()) p->proofs = on ? (uint16_t)(p->proofs & ~0x100) : (uint16_t)(p->proofs | 0x100);
}
void DynamicProp::SetTargetPriority(int priority) const { if (PropBody* p = body()) p->targetPriority = (uint8_t)priority; }
void DynamicProp::SetProofs(bool a1, bool a2, bool a3, bool a4, bool a5, bool a6, bool a7, bool a8, bool a9) const {
    PropBody* p = body();
    if (!p) return;
    const bool on[9] = {a1, a2, a3, a4, a5, a6, a7, a8, a9};
    static const uint16_t bits[9] = {0x1, 0x400, 0x2, 0x8, 0x40, 0x100, 0x2000, 0x800, 0x8000};
    for (int i = 0; i < 9; ++i) p->proofs = on[i] ? (uint16_t)(p->proofs | bits[i]) : (uint16_t)(p->proofs & ~bits[i]);
}
bool DynamicProp::LastDamagedByPlayer() const { return body() && body()->damagedBy == DamageInfo::LocalPlayer; }
int DynamicProp::GetLastDamageType() const { return body() ? body()->damageType : 0; }
bool DynamicProp::GetDamagedInLastFrame() const { return body() && body()->damagedFrames != 0; }
void DynamicProp::WhenDamaged(const CallBack& callback) const {
    if (PropBody* p = body()) {
        CallBack cb = callback;
        cb.priority = 1;
        p->whenDamaged.add(cb);
    }
}

void WhenPlayerHitsObject(Game& g, PlayerHit how, const CallBack& callback) { g.script.hitsObject[how].add(callback); }

void DamageProp(Game& g, PropBody& p, const DamageInfo& info, PlayerHit how) {
    const bool melee = info.type == 0 || info.type == 11 || info.type == 12, bullet = info.type == 1 || info.type == 2;
    const bool byPlayer = info.source == DamageInfo::LocalPlayer;
    if (melee && byPlayer) gEventManager().event(g.script.hitsObject[how]);   // cPlayer::TriggerHitsObjectCallback
    if (p.health >= 1) {
        if (!Damage_FlagsCanBeHit(g, p.proofs, info)) return;
        const auto* def = g.props.kind(p.def);
        if (!def || (melee && !def->meleeDamage) || (bullet && !def->bulletDamage)) return;
        // cEntity::Damage: who, how and when, and the script's callbacks
        p.damagedBy = info.source;
        p.damageType = info.type;
        p.damagedFrames = 2;
        gEventManager().event(p.whenDamaged);
        const uint32_t amount = info.type == 4 ? 0 : info.damage;
        p.health = amount > (uint32_t)p.health ? (int8_t)0 : (int8_t)(p.health - (int)amount);
        if (!p.health) {
            int32_t force[3] = {info.dir[0], info.dir[1], info.dir[2]};
            Normalise3(force);
            const int32_t scale = (int32_t)((info.type == 2 ? amount / 3 : amount) << 12);
            for (int32_t& v : force) v = (int32_t)(((int64_t)v * scale) >> 12);
            smash(g, p, force);
        }
    }
    if (byPlayer && !p.health && info.weaponType != 0x1D) g.stats.incWeaponKills(info.weaponType);
}

void MeleeHitProps(Game& g, const int32_t pos[3], const int16_t fire[3], uint32_t damage, int weaponType, bool localPlayer,
                   uint32_t uid) {
    const auto size = [](int32_t v) { return v < 0 ? (int32_t)(0u - (uint32_t)v) : v; };
    for (const auto& prop : std::vector<std::shared_ptr<PropBody>>(g.script.props)) {
        PropBody& p = *prop;
        const int32_t v[3] = {pos[0] + 2 * fire[0] - p.pos[0], pos[1] + 2 * fire[1] - p.pos[1], pos[2] + 2 * fire[2] - p.pos[2]};
        const auto along = [&](const int16_t axis[3]) {
            return (int32_t)(((int64_t)axis[0] * v[0] + (int64_t)axis[1] * v[1] + (int64_t)axis[2] * v[2]) >> 12);
        };
        // across and along within twice the half size (a unit at least), up within the half height of its middle
        if (size(along(p.right)) >= std::max(p.half[0] << 1, 0x1000) || size(along(p.fwd)) >= std::max(p.half[1] << 1, 0x1000) ||
            size(along(p.up)) >= p.half[2]) continue;
        DamageInfo info = DamageInfo::from(localPlayer ? DamageInfo::LocalPlayer : DamageInfo::PedSource, uid, damage, 0);
        info.dir[0] = p.pos[0] - pos[0];
        info.dir[1] = p.pos[1] - pos[1];
        info.weaponType = weaponType;
        const bool was = p.smashed;
        DamageProp(g, p, info);
        const auto* def = g.props.kind(p.def);
        if (def && p.smashed == was) TheSound().propWeaponCollision(localPlayer, uid, pos, def->smashEffect);
    }
}

// cPlayer::HandleSpecialAttack for the scripts' props, as cAnimation::Process calls it on every frame of the roundhouse
// (state 0x13: with how far the animation is) and of the flying kick (state 0x14). The roundhouse reaches what is within
// 2 units of the point 2 units from him that goes round with his foot, from an eighth of a turn before him, between a
// tenth and seven tenths of the animation; the kick what is within 2.7 units of him. A prop is hit again after seven
// frames.
// Not ported: its hits on peds and on the map's props (Weapons_PlayerFrame gives those the blow of a punch)
void PlayerSpecialAttack(Game& g) {
    const Player& pl = g.player;
    const int base = pl.bodySet * kAnimsPerBody;
    const bool sweep = pl.upperAnim() == base + 0x84;
    if (g.playerCar >= 0 || pl.dead || (!sweep && pl.upperAnim() != base + 0x8A)) return;
    int32_t dir[3] = {pl.fwd[0], pl.fwd[1], pl.fwd[2]}, centre[3] = {pl.pos[0], pl.pos[1], pl.pos[2]};
    int32_t reach2 = 0x74A3;
    if (sweep) {
        const int total = g.pedSprites.numFrames(pl.upperAnim()) << 12;
        if (total <= 0x1000) return;
        const int64_t part = (((int64_t)pl.upperFrame() << 36) - (1LL << 44)) / (total - 0x1000);
        const int32_t t = (int32_t)(0u - (uint32_t)((uint64_t)part >> 20));
        if ((uint32_t)t + 0x198u < 0u - 0x99Bu) return;
        const int16_t turn = (int16_t)((0xE000000000LL - (int64_t)t * (1LL << 27)) >> 24);
        const int32_t c = fastsinq(turn + 0x4000), s = fastsinq(turn), x = dir[0], y = dir[1];
        dir[0] = (int32_t)(((int64_t)x * c + (int64_t)y * s) >> 12);
        dir[1] = (int32_t)(((int64_t)y * c - (int64_t)x * s) >> 12);
        for (int k = 0; k < 3; ++k) centre[k] += 2 * dir[k];
        reach2 = 0x4000;
    }
    for (const auto& prop : std::vector<std::shared_ptr<PropBody>>(g.script.props)) {
        PropBody& p = *prop;
        if (p.smashed) continue;
        const int32_t d[3] = {p.pos[0] - centre[0], p.pos[1] - centre[1], p.pos[2] - centre[2]};
        if (reach2 <= (int64_t)(dot(d, d) >> 12)) continue;
        DamageInfo info = DamageInfo::from(DamageInfo::LocalPlayer, 0, (uint32_t)Weapons_Info(0).damage << 1, 0);
        std::copy(dir, dir + 3, info.dir);
        info.effect = info.fatalEffect = 1;
        info.weaponType = 0x1D;
        if (!Damage_FlagsCanBeHit(g, p.proofs, info) || p.attackDelay) continue;
        p.attackDelay = 7;
        DamageProp(g, p, info, sweep ? kRoundhouse : kKick);
        const auto* def = g.props.kind(p.def);
        if (def) TheSound().propSmash(p.pos, def->smashEffect);
    }
}

void ProcessProps(Game& g) {
    int32_t at[3];
    int cx, cy, x, y;
    g.focus(at);
    Collision::cellOfPos(at[0], at[1], cx, cy);
    auto& all = g.script.props;   // one that no script holds goes with its sector, as all of its entities do
    all.erase(std::remove_if(all.begin(), all.end(), [&](const auto& p) {
        Collision::cellOfPos(p->pos[0], p->pos[1], x, y);
        const bool gone = !p->held && (std::abs(x - cx) > 1 || std::abs(y - cy) > 1);
        if (gone) g.collision.removeRuntimeShapes(kPropOwner | p->uid);
        return gone;
    }), all.end());
    for (const auto& p : g.script.props) {
        if (p->damagedFrames) --p->damagedFrames;   // cEntity::ProcessAlways
        if (p->attackDelay) --p->attackDelay;       // cDynamicProp::Process
    }
}

void RenderProps(Game& g) {
    for (const auto& p : g.script.props) {
        const Model* m = g.props.model(p->model);
        if (!m) continue;
        float M[16] = {};
        const int16_t* rows[3] = {p->right, p->fwd, p->up};
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k) { M[i * 4 + k] = rows[i][k] / 4096.f; M[12 + k] = p->pos[k] / 4096.f; }
        M[15] = 1;
        PropLibrary::drawModel(*m, M);
    }
}

}   // namespace script
