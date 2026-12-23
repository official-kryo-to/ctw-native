// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A02's people, its dummy and its camera (see kena02_people.h for what they cannot do).
// Not ported: Entity::Set(0) on the thugs (a ped's collision flags; 1, which lets the teacher through the door, is
// Player::collisionProof)
// Not ported: Marker::SetZOffs on the dummy's blip (it is on the radar alone)
#include "script/kena02_people.h"
#include "game.h"
#include "gpsroute.h"
#include "particles.h"
#include "random.h"
#include "sequence.h"
#include "sound.h"
#include <algorithm>
#include <cmath>

namespace kena02 {

using script::RandomInt;

namespace {
constexpr int kGangster = 8, kPistol = 5, kBat = 2;   // ePedType, eWeaponType
constexpr int32_t kNear = 0x3000, kSmall = 2457;
int32_t less(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }
int atan2q(int32_t y, int32_t x) { return std::clamp((int)(atan2f((float)y, (float)x) * 10430.f), -0x8000, 0x7FFF); }
int32_t randomFloat(int32_t a, int32_t b) { return a + (int32_t)Rand32Critical((uint32_t)(b - a)); }   // RandomFloat
script::Marker radarBlip(Game& g, const script::Ped& ped) { return script::HUD(g).AddBlip(ped, script::kRadarOnly, script::kLongRange); }
void put(int32_t to[3], const int32_t from[3]) { std::copy(from, from + 3, to); }

// GetWhichQuadrantPointIsIn: which side of the mover's two diagonals the point is on
int quadrant(const int32_t point[3], const script::PropBody& of) {
    int32_t ahead[2][3], to[3];
    for (int i = 0; i < 2; ++i) {
        const int64_t x = i ? 0x5000 : -0x5000;
        for (int k = 0; k < 3; ++k) ahead[i][k] = (int32_t)((x * of.right[k] + (int64_t)0x5000 * of.fwd[k]) >> 12);
        Gps::Normalise3(ahead[i]);
    }
    for (int k = 0; k < 3; ++k) to[k] = less(point[k], of.pos[k]);
    Gps::Normalise3(to);
    const auto dot = [&](const int32_t v[3]) { return ((int64_t)to[0] * v[0] + (int64_t)to[1] * v[1] + (int64_t)to[2] * v[2]) >> 12; };
    const bool right = dot(ahead[1]) >= 0;
    return dot(ahead[0]) >= 0 ? (right ? 0 : 3) : (right ? 1 : 2);
}
}

int32_t distance(const int32_t a[3], const int32_t b[3]) {
    const int64_t x = less(a[0], b[0]), y = less(a[1], b[1]), z = less(a[2], b[2]);
    return (int32_t)(uint32_t)std::sqrt((double)(x * x + y * y + z * z));
}

bool missionHelp(Game& g, int id, unsigned frames) {
    if (!g.mission) return false;
    return g.contextHelp.displayMissionHelpKey(g, id < 0x52F ? g.mainText(id) : g.mission->text(id), true, frames, true);
}

void clearHud(Game& g) {
    script::HUD(g).DeleteQueue();
    script::HUD(g).DeleteCurrentObjective();
    g.hudText.deleteCurrentHelp();
}

void Actor::playerPos(int32_t out[3]) const { g_->focus(out); }
int32_t Actor::playerDistance(const int32_t at[3]) const { int32_t me[3]; playerPos(me); return distance(me, at); }

// ---- cHealthMonitor, cDummy

void HealthMonitor::restoreHealth() {
    if (prop_->IsValid()) prop_->SetHealth(127);
    wait(1, [this] { restoreHealth(); });
}

void Dummy::make(Game& g, const int32_t pos[3], int heading) {   // cDummy::MakeDummy
    g_ = &g;
    put(pos_, pos);
    heading_ = heading;
    wobble_ = TrainingDummy(fastsin);
    prop_ = script::DynamicProp::Create(g, 112);
    prop_.SetPosition(pos);
    prop_.SetHeading(heading);
    prop_.SetPropDef(9);
    prop_.SetSmashable(false);
    prop_.SetHealth(127);
    restores_ = true;
    health_.start(g, prop_);
    setState([] {});   // cDummy::Waiting
}

void Dummy::setDefaultCallbacks() {   // cDummy::SetDefaultCallbacks, cDummy::Shot, Punched, RoundHoused and Kicked
    if (prop_.IsValid())
        prop_.WhenDamaged(process().call([this] {
            if (prop_.GetLastDamageType() == 1) hit(&TrainingDummy::onShot, 2);
            wait(2, [this] { returnToSpawn(); });
        }));
    const auto when = [this](script::PlayerHit how, void (TrainingDummy::*react)(int32_t, int32_t), int shrapnel) {
        script::WhenPlayerHitsObject(*g_, how, process().call([this, react, shrapnel] {
            if (hitByPlayer()) hit(react, shrapnel);
            wait(2, [this] { returnToSpawn(); });
        }));
    };
    when(script::kPunch, &TrainingDummy::onPunch, 1);
    when(script::kRoundhouse, &TrainingDummy::onRoundhouse, 2);
    when(script::kKick, &TrainingDummy::onKick, 3);
    wait(1, [this] { updateWobbler(); });
}

void Dummy::hit(void (TrainingDummy::*react)(int32_t, int32_t), int shrapnel) {   // cDummy::StartWobble's direction
    if (const script::PropBody* body = prop_.body()) {
        int32_t me[3];
        playerPos(me);
        const int q = quadrant(me, *body);
        const int32_t x = less(me[0], body->pos[0]), y = less(me[1], body->pos[1]);
        (wobble_.*react)(q == 1 ? x : -x, q == 0 || q == 2 ? -y : y);
    }
    makeShrapnel(shrapnel);
}

void Dummy::returnToSpawn() { setState([] {}); }   // cDummy::ReturnToSpawn

void Dummy::updateWobbler() {   // cDummy::UpdateWobbler
    wobble_.updateWobbler();
    const int32_t turn[3] = {wobble_.rotX(), wobble_.rotY(), heading_ << 12};
    prop_.SetRotation(turn);
    wait(1, [this] { updateWobbler(); });
}

void Dummy::makeShrapnel(int count) {   // cDummy::MakeShrapnel, FXImpl::CreateShrapnel
    if (restores_ && prop_.IsValid()) prop_.SetHealth(127);
    if (!count) return;
    pos_[2] = randomFloat(0x1800, 0x2800);
    int32_t v[3];
    v[0] = randomFloat(-0xCCC, 0xCCC);
    v[1] = randomFloat(-0xCCC, 0xCCC);
    v[2] = randomFloat(0x199, 0x4CC);
    if (!g_->shrapnel) return;
    static constexpr int32_t kOrigin[3] = {0, 0, 0};
    const int32_t spread = (int32_t)(((int64_t)distance(v, kOrigin) * 0x547) >> 12);
    for (int i = 0; i < count; ++i) {
        int16_t dir[3];
        for (int k = 0; k < 3; ++k) dir[k] = (int16_t)(v[k] - spread + (int32_t)Rand32NonCritical((uint32_t)(2 * spread)));
        g_->shrapnel->addParticle(pos_, dir, 33, 0x14, 0x333);
    }
}

void Dummy::giveBlip() {   // cDummy::GiveBlip
    if (prop_.IsValid() && !marker_.IsValid())
        marker_ = script::HUD(*g_).AddBlip(prop_, script::kRadarOnly, script::kLongRange);
}

void Dummy::open() const {
    prop_.SetTargetable(true);
    prop_.SetTargetPriority(0);
    prop_.SetProofs(false, true, true, true, true, false, false, true, false);
}

void Dummy::close() const {
    prop_.SetTargetable(false);
    prop_.SetProofs(true, true, true, true, true, true, true, true, false);
}

void Dummy::shotsOnly() const {
    prop_.SetTargetable(true);
    prop_.SetProofs(false, true, true, true, true, false, true, true, false);
}

void Dummy::breakable() {   // (of cKEN_A02::PlayerShotDummy)
    prop_.SetHealth(1);
    prop_.SetSmashable(true);
    prop_.SetPropDef(8);
    shotsOnly();
    health_.end();
    restores_ = false;
}

void Dummy::cleanup() {   // cDummy::Cleanup
    stop();
    health_.end();
    marker_.Delete();
    if (!prop_.IsValid()) return;
    if (prop_.IsAlive()) prop_.SetTargetable(false);
    prop_.Release();
}

// ---- cForceCam

void ForceCam::set(Game& g, const int32_t dojo[3], const int32_t half[2], const int32_t zoom[3], int32_t radius) {
    volume_ = ForceCamVolume();
    volume_.setArea(dojo, half);
    volume_.setZoomArea(zoom, radius);
    volume_.setZoomEnabled(true);
    on_ = true;
    tick(g);   // (cForceCam::PlayerEnteredArea at once)
}

void ForceCam::release(Game& g) {   // CameraImpl::RestoreCamera
    g.seqCamera.active = false;
    g.fovOverride = 0.f;
}

void ForceCam::end(Game& g) {
    if (active()) release(g);
    on_ = false;
}

// CameraImpl::Place makes a cStaticCam at the eye that looks at the target (cStaticCam::LookAtTarget); it does nothing while
// a cutscene runs (cCamera::SwitchToCam), so the camera stands still in one without a camera of its own. SetFov always counts.
void ForceCam::tick(Game& g) {
    if (!on_) return;
    int32_t me[3], from[3];
    uint16_t yaw, pitch;
    g.focus(me);
    // (when a sequence's camera has been the last one, the player's camera sets off from there)
    if (g.seqCamera.active || g.sequence) std::copy(g.seqCamera.eye, g.seqCamera.eye + 3, from);
    else g.gameCamera(from, yaw, pitch);
    const ForceCamVolume::Result r = volume_.update(me, from);
    if (r.edge == ForceCamVolume::Left) release(g);
    if (!r.hasParams) return;
    g.fovOverride = (float)(r.params.fov * 0xB6) * 720.f / 65536;   // (half of it, and in the port's degrees)
    if (!g.cutscene || r.edge == ForceCamVolume::Entered) {
        const int32_t* e = r.params.eye;
        const int32_t* t = r.params.target;
        const int32_t x = less(t[0], e[0]), y = less(t[1], e[1]);
        put(eye_, e);
        yaw_ = (uint16_t)-atan2q(-x, y);
        const int32_t level = (int32_t)(uint32_t)std::sqrt((double)((int64_t)x * x + (int64_t)y * y));
        pitch_ = (uint16_t)((int16_t)-atan2q(less(e[2], t[2]), level) * 0x3244 / 0x4000);
    }
    if (g.sequence && g.sequence->hasCameras()) return;
    g.seqCamera.active = true;
    g.seqCamera.place(eye_, pitch_, yaw_, 0, 0);
}

// ---- cTeacher

namespace {
constexpr int32_t kTeacherAt[3] = {0x14AE14, -0x66547, 0}, kTeacherMark[3] = {0x15B6E1, -0x6675C, 0};
constexpr int32_t kTeacherDoor[3] = {0x153FAE, -0x67F33, 0}, kByDumpster[3] = {0x18DDEB, -0x5C6B8, 0};
constexpr int32_t kToDumpster[3][3] = {{1478901, -362291, 0}, {1509744, -378920, 0}, {1611735, -385064, 0}};
constexpr int32_t kToRestaurant[4][3] = {{1653063, -361717, 0}, {1710940, -233512, 0}, {1841643, -234577, 0}, {1935892, -234496, 0}};
}

void Teacher::make(Game& g) {   // cTeacher::MakeTeacher
    g_ = &g;
    ped_ = script::Ped::Of(g, g.peds.createMissionPed(g, 6, kTeacherAt, 8));
    ped_.SetPosition(kTeacherAt, true);
    ped_.SetHeading(80);
    ped_.SetMale(false);
    ped_.SetTargetable(false);
    ped_.CarriesMoney(0);
    ped_.SetDropWeapons(false);
    ped_.SetPlayerDamageStatus(1);
    ped_.SetIdle((script::PedIdle)3, 0);
    afterTraining_ = attacked_ = false;
    rest();
}

void Teacher::setDefaultCallbacks() {   // cTeacher::SetDefaultCallbacks
    if (!ped_.IsValid()) return;
    if (ped_.IsAlive()) ped_.WhenDead(process().call([this] { dead(); }));
    if (!attacked_) ped_.WhenDamaged(process().call([this] { damaged(); }));
}

void Teacher::dead() {   // cTeacher::TeacherDead
    marker_.Delete();
    if (onDead) onDead();
    if (ped_.IsValid()) ped_.Release();
}

void Teacher::damaged() {   // cTeacher::TeacherAttacked
    stop();
    attacked_ = true;
    setState([this] { if (afterTraining_) attackedAfterTraining(); else attackedDuringTraining(); });
}

void Teacher::attackedDuringTraining() {   // cTeacher::AttackedDuringTraining: out by the door
    if (!ped_.IsValid()) return;
    stop();
    marker_.Delete();
    ped_.AsPed()->body.collisionProof = true;
    ped_.SetProofs(true, true, true, true, true, true, true, false, false);
    door_.start(*g_, ped_, kTeacherDoor, 90, DoorHandler::kEnter, process().callback([this] { if (onFled) onFled(); }), true);
}

void Teacher::attackedAfterTraining() {   // cTeacher::AttackedAfterTraining
    if (!ped_.IsValid()) return;
    stop();
    if (onAttackedAfter) onAttackedAfter();
    ped_.SetProofs(true, true, true, true, true, true, true, false, false);
    ped_.SetRunning(true);
    ped_.SetFlee(playerMover(), 0);
    marker_.Delete();
    if (onDead) onDead();
    if (ped_.IsValid()) ped_.Release();
}

void Teacher::monitorPosition() {
    if (ped_.IsValid())
        script::WhenLeavesVicinityOf(*g_, ped_, kTeacherMark, kNear, process().call([this] { attackedDuringTraining(); }));
}

void Teacher::blip() {   // cTeacher::BlipTeacher
    if (marker_.IsValid() || !ped_.IsValid()) return;
    marker_ = radarBlip(*g_, ped_);
    script::HUD(*g_).ChangeBlipStyle(marker_, 9, 0);
}

// cTeacher::TeacherGetToDumpster with CheckDumpsterWaypoint and TeacherAtDumpsterWaypoint; the same as cTeacher::GoToNextWaypoint,
// CheckTeacherArrived and TeacherArrived
void Teacher::follow(const int32_t (*way)[3], int points, uint32_t flags, std::function<void()> end) {
    ped_.SetGoTo(way[index_], flags);
    setState([=] {
        script::WhenEntersVicinityOf(*g_, ped_, way[index_], kNear, process().call([=] {
            if (++index_ < points) follow(way, points, flags, end);
            else end();
        }));
    });
}

void Teacher::lead() {
    ped_.SetRunning(true);
    blip();
    index_ = 0;
    afterTraining_ = true;
    follow(kToDumpster, 3, 0x23000000, [this] { ped_.SetIdle(0, false); rest(); });
}

void Teacher::walkToDumpster() {   // cTeacher::CheckTeacherAtDumpster
    stop();
    ped_.SetWalking(true);
    ped_.SetGoTo(kByDumpster, 0);
    setState([this] {
        script::WhenEntersVicinityOf(*g_, ped_, kByDumpster, kNear, process().call([this] { atDumpster(); }));
    });
}

void Teacher::atDumpster() {   // cTeacher::TeacherAtDumpster
    ped_.SetIdle(0, false);
    static constexpr int32_t kHome[3] = {1629675, -378552, 0};
    put(home_, kHome);
    setState([this] { lookAtPlayer(); });
}

void Teacher::lookAtPlayer() {   // cTeacher::AlwaysLookAtPlayer
    int32_t at[3];
    if (!ped_.GetPosition(at)) return;
    if (distance(at, home_) > 0x3000) ped_.SetGoTo(home_, 0);
    else {
        ped_.SetIdle(0, false);
        ped_.TurnTo(playerMover());
    }
    wait(5, [this] { lookAtPlayer(); });
}

void Teacher::goToRestaurant() {   // with cTeacher::GiveSmallBlip
    ped_.SetRunning(true);
    blip();
    if (marker_.IsValid()) {
        script::HUD(*g_).ChangeBlipStyle(marker_, 9, 2);
        marker_.SetSpriteScale(kSmall);
    }
    index_ = 0;
    follow(kToRestaurant, 4, 0, [this] {
        stop();
        ped_.ClearAllOrders();
        ped_.SetHeading(270);
        ped_.GetPosition(home_);
        setState([this] { lookAtPlayer(); });
    });
}

// ---- the thugs: each one's Remake or Make..., GiveSmallBlip, GiveBigBlip, AttackRelease and ThugDied

void Thug::create(Game& g, const int32_t pos[3], int heading) {
    g_ = &g;
    ped_ = script::CreatePed(g, kGangster);
    ped_.SetPosition(pos, true);
    ped_.SetHeading(heading);
    ped_.SetPlayerDamageStatus(1);
    ped_.SetDamageTakenMultiplier(180);
    ped_.CarriesMoney(0);
}

void Thug::giveSmallBlip() {
    marker_ = radarBlip(*g_, ped_);
    marker_.SetSpriteScale(kSmall);
    small_ = true;
}

void Thug::giveBigBlip() {
    if (!ped_.IsValid()) return;
    if (marker_.IsValid()) marker_.SetSpriteScale(0x1000);
    else marker_ = radarBlip(*g_, ped_);
    small_ = false;
}

void Thug::gone() {
    stop();
    marker_.Delete();
    ped_.Release();
}

void Thug::attackRelease() {
    marker_.Delete();
    if (!ped_.IsValid()) return;
    ped_.SetKill(playerMover(), 0);
    ped_.Release();
}

// ---- cLookOutPed

namespace { constexpr int32_t kCorner[3] = {0x1DA947, -0x6923D, 0}, kLookOutCover[3] = {0x1CA9C2, -0x6711E, 0}; }

void LookOut::remake(Game& g) {   // cLookOutPed::Remake
    static constexpr int32_t kAt[3] = {0x1DC400, -0x53C00, 0}, kArea[3] = {0x1DA03D, -0x5EE14, 0}, kHalf[3] = {-0x603D, 0xED9A, 0};
    create(g, kAt, 0);
    ped_.GiveWeapon(kPistol, -1, false);
    ped_.SetAccuracy(0x1555);
    ped_.SetFireChance(15);
    ped_.SetBurstTime(2);
    ped_.SetRunning(true);
    atCorner_ = damaged_ = false;
    watching_ = true;
    trigger_.SetToRectangularArea(g, kArea, kHalf);
    marker_ = radarBlip(g, ped_);
    ped_.SetGoTo(kCorner, 0);
    setState([this] {   // cLookOutPed::RunOffAfterCutscene
        script::WhenEntersVicinityOf(*g_, ped_, kCorner, kNear, process().call([this] {
            stop();   // cLookOutPed::TurnLookoutAround
            if (!ped_.IsValid()) return;
            atCorner_ = true;
            ped_.SetHeading(0);
            ped_.SetIdle(0, false);
            setState([] {});
        }));
    });
}

void LookOut::setDefaultCallbacks() {   // cLookOutPed::SetDefaultCallbacks
    if (!ped_.IsValid()) return;
    ped_.WhenDead(process().call([this] { gone(); }));   // cLookOutPed::WhenLookoutDead
    if (!watching_) return;
    ped_.WhenDamaged(process().call([this] {   // cLookOutPed::LookoutDamaged
        damaged_ = true;
        if (atCorner_) { watching_ = false; toCover(); }
    }));
    script::WhenEntersVicinityOf(*g_, ped_, kCorner, kNear, process().call([this] {   // cLookOutPed::LookoutReachedCorner
        atCorner_ = true;
        if (damaged_) { watching_ = false; toCover(); }
    }));
    if (!trigger_.Contains(*g_, player()))
        script::WhenEnters(*g_, player(), trigger_, process().call([this] { toCover(); }));   // cLookOutPed::PlayerInTriggerArea
}

void LookOut::toCover() {
    stop();
    ped_.SetGoTo(kLookOutCover, 0);
    setState([this] { getToCoverPoint(); });
}

void LookOut::getToCoverPoint() {   // cLookOutPed::GetToCoverPoint
    int32_t at[3];
    if (!ped_.GetPosition(at)) return;
    if (distance(at, kLookOutCover) >= kNear) { wait(10, [this] { getToCoverPoint(); }); return; }
    stop();
    ped_.TurnTo(kCorner);
    ped_.SetKill(playerMover(), 0x10C00000);
    setState([] {});
}

// ---- cGroundThug

void GroundThug::make(Game& g, const int32_t pos[3], int heading, const int32_t lookout[3], const int32_t cover[3], bool armed) {
    static constexpr int32_t kArea[3] = {0x1C5ACC, -0x5A2CC, 0}, kHalf[3] = {0xD67B, -0x9E52, 0};
    armed_ = armed;   // cGroundThug::MakeGroundThug
    put(lookout_, lookout);
    put(cover_, cover);
    create(g, pos, heading);
    ped_.SetMale(true);
    ped_.SetTargetable(false);
    near_.SetToRectangularArea(g, kArea, kHalf);
    if (armed_) {
        ped_.GiveWeapon(kPistol, -1, false);
        ped_.SetAccuracy(3641);
    }
    setState([this] { ped_.SetIdle(0, false); });   // cGroundThug::WaitForPlayer
}

void GroundThug::setDefaultCallbacks() {   // cGroundThug::SetDefaultCallbacks
    if (!ped_.IsValid()) return;
    ped_.WhenDead(process().call([this] { gone(); }));   // cGroundThug::ThugDied
    if (armed_) return;
    ped_.WhenDamaged(process().call([this] { setState([this] { attackPlayer(); }); }));   // cGroundThug::ThugDamaged
    script::WhenEnters(*g_, player(), near_, process().call([this] {   // cGroundThug::PlayerCloseToGroundPeds
        stop();
        ped_.SetGoTo(lookout_, 0);
        setState([this] { getOutOfCover(); });
    }));
}

void GroundThug::attackPlayer() { ped_.SetKill(playerMover(), armed_ ? 0x10000000 : 0); }   // cGroundThug::AttackPlayer

void GroundThug::getOutOfCover() {   // cGroundThug::GetOutOfCover
    int32_t at[3];
    if (!ped_.GetPosition(at)) return;
    if (distance(at, lookout_) >= kNear) { wait(10, [this] { getOutOfCover(); }); return; }
    ped_.TurnTo(playerMover());
    ped_.SetIdle(0, false);
    setState([this] { attackPlayer(); });
}

void GroundThug::toLookout() {   // cGroundThug::GetToLookoutPoint, GotToLookoutPos and LookoutForPlayer
    if (!ped_.IsValid()) return;
    setState([this] {
        ped_.SetGoTo(lookout_, 0);
        script::WhenEntersVicinityOf(*g_, ped_, lookout_, kNear, process().call([this] {
            setState([this] { wait(RandomInt(30, 60), [this] { toCover(); }); });
        }));
    });
}

void GroundThug::toCover() {   // cGroundThug::SetStateGetToCoverPoint, GetToCoverPoint, GotToCover and StayInCover
    if (!ped_.IsValid()) return;
    setState([this] {
        ped_.SetGoTo(cover_, 0);
        script::WhenEntersVicinityOf(*g_, ped_, cover_, kNear, process().call([this] {
            ped_.SetIdle(0, false);
            setState([this] { wait(RandomInt(30, 120), [this] { toLookout(); }); });
        }));
    });
}

// ---- cRoofThug

void RoofThug::make(Game& g, const int32_t pos[3], int heading, const int32_t attack[3], const int32_t cover[3], const script::Ped& owner) {
    put(pos_, pos);   // cRoofThug::MakeRoofThug
    put(attack_, attack);
    put(cover_, cover);
    owner_ = owner;
    attacked_ = false;
    create(g, pos, heading);
    ped_.SetMale(true);
    ped_.SetAccuracy(3641);
    ped_.SetFireChance(100);
    ped_.SetTargetable(false);
    ped_.GiveWeapon(kBat, -1, false);
    static constexpr int32_t kRoof[3] = {1909452, -288132, 0xC000}, kRoofHalf[3] = {22016, -36188, 0};
    roof_.SetToRectangularArea(g, kRoof, kRoofHalf);
    ped_.SetConstraintArea(roof_);
    setState([this] { beforeAttackingOwner(); });
}

void RoofThug::setDefaultCallbacks() {   // cRoofThug::SetDefaultCallbacks
    if (!ped_.IsValid()) return;
    ped_.WhenDead(process().call([this] { gone(); }));                // cRoofThug::ThugDied
    ped_.WhenDamaged(process().call([this] { attacked_ = true; }));   // cRoofThug::RoofThugAttacked
}

void RoofThug::beforeAttackingOwner() {   // cRoofThug::BeforeAttackingOwner
    if (ped_.IsValid() && owner_.IsValid()) wait(RandomInt(30, 90), [this] { hitOwner(); });
}

void RoofThug::hitOwner() {   // then cRoofThug::MakeBatHitNoise
    if (!ped_.IsValid()) return;
    ped_.SetPlayAnim(0x112, 0xE8, false);
    wait(5, [this] {
        setState([this] {
            TheSound().scriptSfx(pos_, 318, 127, 2000);
            wait(10, [this] { setState([this] { makeOwnerCry(); }); });
        });
    });
}

void RoofThug::makeOwnerCry() {
    if (!ped_.IsValid()) return;
    ped_.SetStopAnim();
    if (!owner_.IsValid()) return;
    TheSound().scriptSfx(pos_, RandomInt(0, 2) == 0 ? 591 : 593, 127, 2000);
    setState([this] { beforeAttackingOwner(); });
}

void RoofThug::hasBeenAttacked() {   // he leaves the owner and turns on the player
    stop();
    if (ped_.IsAlive()) {
        ped_.SetStopAnim();
        if (small_) giveBigBlip();
        ped_.RemoveAllWeapons();
        ped_.GiveWeapon(kPistol, -1, false);
        ped_.SetAccuracy(3641);
        ped_.SetFireChance(100);
        ped_.SetTargetable(true);
    }
    owner_.Release();
    setState([this] { strafe(false); });
}

// cRoofThug::SetStateGetToCoverPoint, GetToCoverPoint, GotToCover and StayInCover; then cRoofThug::SetStateGetToAttackPoint,
// GetToAttackPoint, GotToAttackPos and AttackPlayer; and so on
void RoofThug::strafe(bool attack) {
    if (!ped_.IsValid() || !ped_.IsTargetable()) return;
    const int32_t* to = attack ? attack_ : cover_;
    ped_.SetKillStrafe(playerMover(), to, attack ? 0x40000 : 0);
    setState([this, to, attack] {
        script::WhenEntersVicinityOf(*g_, ped_, to, kNear, process().call([this, attack] {
            if (!attack) ped_.SetIdle(0, false);
            setState([this, attack] { wait(RandomInt(30, 120), [this, attack] { setState([this, attack] { strafe(!attack); }); }); });
        }));
    });
}

// ---- cOwnerPed

namespace { constexpr int32_t kOwnerAt[3] = {0x1D69C2, -0x42AE1, 0xC000}; }

void Owner::make(Game& g) {   // cOwnerPed::MakeOwner
    g_ = &g;
    ped_ = script::CreatePed(g, 6);
    ped_.SetMale(true);
    ped_.SetColour(66, 66);
    ped_.SetPosition(kOwnerAt, true);
    ped_.SetHeading(270);
    ped_.SetIdle(0, false);
    ped_.SetTargetable(false);
    ped_.SetPlayerDamageStatus(1);
    warned_ = saved_ = false;
    onRoof_ = true;
    setState([] {});
}

void Owner::setDefaultCallbacks() {   // cOwnerPed::SetDefaultCallbacks
    if (!ped_.IsValid()) return;
    const auto dead = [this] {   // cOwnerPed::WhenOwnerDead
        stop();
        marker_.Delete();
        if (ped_.IsValid() && ped_.IsAlive()) ped_.SetHealth(0);
        if (ped_.IsValid()) ped_.Release();
    };
    if (onRoof_) script::WhenLeavesVicinityOf(*g_, ped_, kOwnerAt, kNear, process().call(dead));
    if (ped_.IsAlive()) ped_.WhenDead(process().call(dead));
}

void Owner::giveBigBlip() {   // cOwnerPed::GiveBigBlip
    if (marker_.IsValid()) { marker_.SetSpriteScale(0x1000); return; }
    marker_ = radarBlip(*g_, ped_);
    script::HUD(*g_).ChangeBlipStyle(marker_, 9, 0);
}

void Owner::giveSmallBlip() {   // cOwnerPed::GiveSmallBlip
    marker_ = radarBlip(*g_, ped_);
    script::HUD(*g_).ChangeBlipStyle(marker_, 9, 0);
    marker_.SetSpriteScale(kSmall);
}

void Owner::getKickedIn() {
    warnFrame_ = gEventManager().frameCounter + 450;
    deadFrame_ = gEventManager().frameCounter + 900;
    setState([this] { gettingKickedIn(); });
}

void Owner::gettingKickedIn() {
    if (!ped_.IsValid()) return;
    if (saved_) {
        stop();
        ped_.SetPlayerDamageStatus(0);
        setState([this] { lookAtPlayer(); });
        return;
    }
    const uint32_t frame = gEventManager().frameCounter;
    if (warned_ && frame > deadFrame_) {
        marker_.Delete();
        ped_.SetHealth(0);
        setState([this] { stop(); });   // cOwnerPed::StopCheckingOwner
        return;
    }
    if (!warned_ && frame > warnFrame_) {
        int32_t me[3];
        playerPos(me);
        script::HUD(*g_).DisplayObjective(me[2] > 0x9000 ? 1368 : 1367);
        warned_ = true;
    }
    wait(10, [this] { gettingKickedIn(); });
}

void Owner::lookAtPlayer() {   // cOwnerPed::LookAtPlayer
    if (!ped_.IsValid()) return;
    ped_.TurnTo(playerMover());
    wait(10, [this] { lookAtPlayer(); });
}

// ---- cPromptTimer, cDumpHelp

void PromptTimer::start(Game& g) {   // cPromptTimer::WaitForTargetPrompt, ShowTargetPrompt, WaitForRoofPrompt and ShowRoofPrompt
    g_ = &g;
    setState([this] {
        wait(120, [this] {
            stop();
            missionHelp(*g_, 1338, 240);
            setState([this] {
                wait(120, [this] {
                    int32_t me[3];
                    playerPos(me);
                    if (me[2] > 0x5000) return;
                    script::HUD(*g_).DisplayObjective(1366);
                    stop();
                });
            });
        });
    });
}

void DumpHelp::start(Game& g) {   // cDumpHelp::StartHintTimer, SetStateShowHelp and ShowGodText
    g_ = &g;
    setState([this] {
        wait(150, [this] {
            stop();
            script::HUD(*g_).DeleteQueue();
            g_->hudText.deleteCurrentHelp();
            if (!missionHelp(*g_, 1335, 240)) return;
            wait(150, [this] {
                stop();
                script::HUD(*g_).DeleteQueue();
                g_->hudText.deleteCurrentHelp();
                script::HUD(*g_).DisplayObjective(1362, 0xD2, true);
            });
        });
    });
}

}   // namespace kena02
