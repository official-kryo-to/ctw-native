// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The player on foot: a port of the cPed / cPlayer movement code, in the game's own fixed point (20.12 units,
// angles 0x10000 = 360°, headings clockwise from +y).
//
// Setup (cWorld::AddPlayer -> cPed::SetPedType(13, 0), pedinfo.bin has no override for it): body set 1,
// palettes 4 (upper body) and 5 (legs); collision radius 0x1400 (cPed::Reset), sphere radius x0.7.
//
// Each game frame (cPed::Process -> cPlayer::Act -> cPed::Act, then cPed::Integrate):
//   UpdateSpeed  - speed level 0..3 (stand / walk / run / sprint) ramps up one step every PED_BASE_ACCELFRAME
//                  (8) frames while the stick is held, drops one step every 4 frames when released, and resets
//                  to 0 when the wanted direction is more than 19000 (~104°) off the facing. Without the sprint
//                  button the player tops out at run; sprint lasts 10 frames after it is released.
//   CurrentSpeed - PED_BASE_SPEED (0.2) x level, per frame (x30 per second).
//   velocity     - along the current facing (projected onto the ground slope) - only while on the ground.
//   TurnTo       - the facing turns towards the wanted heading by at most 4000 per frame.
//   Integrate    - ConstrainByCollision: the sphere is swept along the move against the boxes, cylinders and
//                  triangles of its collision cell (3 slide iterations), steps down onto ground below
//                  (1.5 units), and is pushed out of overlaps; then GetGround decides on-ground / gravity
//                  (-0x1ED0 per frame).
//   AnimateWalkRunCycle - the sprite pair for the level, stepped by CurrentSpeed x 0x88 >> 16.
//   AnimateWalkRunCycleWeapons - the held weapon replaces the upper-body animation while it fires or reloads
//                  (and for some weapons always); weapons.cpp fills in weaponType / weaponState / weaponFlags.
// Swimming (cPed::Integrate's water branch, cPed::Act / AnimateSwimCycle): within 0.6 above a water surface the ped
//   is in the water (cEntity +0x64 bit 1): not on the ground and without gravity; falling in faster than 16 units a
//   second makes a splash (Explosion type 9) and stops the fall. It moves along its facing at PED_BASE_SPEED x
//   {0, 1, 2, 2} for the speed level (no sprint), animated by the swim pair (275 x body set + 0x26 / 0x27 moving,
//   + 0xDA / 0xDB still) at the fixed step 0x88 >> 4, drawn in sprite pose 5. Each frame in the water it tries to
//   climb out: at a point ahead (the next position plus 0.7 radius along the motion) and then where it is, flat
//   solid ground (normal z >= 0xFD9) within 1.5 units of its height, with room for a 0.7-radius sphere on it, takes
//   it up (0.01 above), still. Other peds keep away from water (advance's avoidWater).
// Not ported: jumping/diving, melee and the fight idle.
#pragma once
#include <cstdint>
#include <vector>
#include "world/collision.h"
#include "ctw_types.h"

class PedSprites;
struct PedLight;

class Player {
public:
    // input for one frame (the sVirtYoke fields the on-foot controller fills in)
    struct Input {
        bool moving = false;        // yoke +0xAF: the stick is held
        int16_t heading = 0;        // yoke +0x20: wanted heading (camera yaw + stick angle)
        bool sprint = false;        // yoke +0x6B: the sprint button is held
        bool sprintReleased = false;// yoke +0x6C
        uint8_t maxLevel = 3;       // yoke +0xAD (3 for the player; a PC walk key lowers it to 1)
        bool taskAnimation = false; // yoke +0xA9/+0xAA: a task supplies sprite cycles instead of locomotion
        bool crouch = false;        // yoke +0x78
    };

    int32_t pos[3] = {-1000 * 4096, -1590 * 4096, 0};   // feet
    int32_t vel[3] = {0, 0, 0};                        // units per second (cSimpleMover +0xB8)
    float speedScale = 1.f;                            // mods: multiplies the on-foot speed
    int16_t fwd[3] = {0, 0x1000, 0};                   // facing (cEntity +0x42)
    int16_t groundNormal[3] = {0, 0, 0x1000};          // cPed +0x324
    int bodySet = 1, palUpper = 4, palLegs = 5;
    bool blockedByWater = false;
    bool inWater = false;          // cEntity +0x64 bit 1: swimming
    bool crouching = false;        // cPed +0x338 bit 3 (cPed::HandleCrouching: the yoke's +0x78): lower, at half speed
    bool splashed = false;         // fell in this frame (the game makes the type 9 splash)
    // Entity::Set(eScriptCollisionFlags) 1: cEntity +0x6D set with +0x6E bit 2, so cEntity::IsCollidable is false and
    // cPed::Integrate moves the ped without ConstrainByCollision (through walls) and stops its fall; 0 clears it
    bool collisionProof = false;
    // cPed::ForcePedOnGround changes +338 bit29; its Integrate consumer applies only to an unattached
    // ped moved without static collision. Construction enables it; Reset does not overwrite it.
    void forcePedOnGround(bool enabled) { forceGround_ = enabled; }
    // cSimpleMover::DeadStop: the base entity hook returns without effects, then all three velocity words clear.
    void deadStop() { vel[0] = vel[1] = vel[2] = 0; }
    // Ped::StartOpenDoorAnim (cPed +0xEB = 0xCA): cPed::AnimateReactionAnims puts the one-shot 275 x body set + 0xF5
    // on the upper body from its first frame until it has played through
    void startOpenDoorAnim() { doorReaction_ = 0xCA; }
    // The fly-kick special move. cPlayerOnFoot::HandlePlayerSpecialMeele @0x0071c274 queues a cAnimation of
    // eState 0x14 toward the melee sensor target; cAnimation::SetupForState @0x006fd624 maps eState 0x14 to the
    // generic fly-kick anim 0x8a (legs 0x8b), and cOneShotAnimationTask::Process @0x006fbe5c resolves the concrete
    // sprite id as bodySet*0x113 + generic. For the player's body set 1 that is 0x113 + 0x8a = 0x19d, the id
    // cPlayer::TriggerHitsObjectCallback @0x0088d8e0 reads as the fly-kick. animate() plays it as a one-shot upper
    // body override (base + 0x8a) until the one-shot ends or the frame cap lapses - the same shape as the door
    // reaction above. (The eState-0x14 lunge VELOCITY, a cSimpleMover speed of 0x28 toward the target, is not
    // modelled here: like the roundhouse, only the anim is ported, not the cAnimation melee-task physics.)
    void startFlyKick() { flyKickFrames_ = kFlyKickFrames; }
    bool flyingKick() const { return flyKickFrames_ != 0; }

    void placeOnGround(Collision* col);
    void update(const Input& in, Collision* col, const PedSprites* sprites);
    // Act, dynamic contacts, then Integrate: contacts must not be overwritten by walking velocity.
    void act(const Input& in, const PedSprites* sprites);
    void advance(Collision* col, bool avoidWater = true);
    void dynamicContact(const int32_t normal[3], const int32_t otherVelocity[3], int32_t depth = 0);
    bool vehicleImpact(const class Vehicle& vehicle, const int32_t normal[3], bool isPlayer);
    // cPed::Damage / cPlayer::FixDamageForArmour, then SetHealth. Run-over damage (native kinds 8/9)
    // bypasses the scale and armour; vehicleImpact has its own matching path. True if it killed.
    bool takeDamage(int damage, bool bypassArmour = false);
    // cPed::SetHealth: the byte (127 at most); zero is cPed::SetDead (once), which starts the fall (ApplyDamageResponse 4)
    void setHealth(unsigned amount);
    // cPed::ApplyDamageResponse for the eEffects whose states the port has (1: state 6, 2: state 7, 3: state 14),
    // `force` being its last argument (it skips the FindTask(cAnimation) test) and `strength` the cAnimation's +0x21 (the
    // speed of the states 6 and 7). True when it started a reaction.
    bool applyDamageResponse(int effect, const int32_t direction[3], bool force, uint8_t strength);
    void setArmour(unsigned amount);
    void giveArmour(unsigned amount);
    unsigned reduceArmour(unsigned damage); // unabsorbed damage, including double-armour adjustment
    unsigned fixDamageForArmour(unsigned damage);
    void setHasDoubleArmour(bool enabled);
    void setDamagePercentScale(unsigned percent); // native cPed stores the low byte
    unsigned damagePercentScale() const { return damagePercentScale_; }
    void resetDamageState(); // health / armour part of cPlayer::Reset, including reward state
    bool explosionHit(int damage, const int32_t direction[3]); // effect 2: health first, then a high knockdown
    // cPed::Damage for a water jet (sDamageInfo type 13, no damage, eEffect 3): ApplyDamageResponse's state-14
    // knockdown, unless a reaction is already playing. True when it started one.
    bool waterHit(const int32_t direction[3]);
    // cPed::Damage for being knocked off a vehicle (sDamageInfo type 21, one point, eEffect 1): state 6, thrown at 20
    // units a second along direction (one time in eight with a hop of up to 14 units a second). True when it started.
    bool knockedOff(const int32_t direction[3]);
    bool reacting() const { return reaction_ >= 0; }
    // cAnimation::cAnimation(ped, eEffect, direction, strength) for the eEffects 9, 10 and 11 (states 29, 28 and 30), the
    // sub-task cDazed gives a ped: +0x1E the heading of the direction (-ATan2(-x, y)), +0x21 the strength, +0x2C (flip)
    // clear. Its SetupForState is the first actReaction's (cAnimation::Process sets the state up when it first runs).
    void createAnimation(int effect, const int32_t direction[3], uint8_t strength);
    void setAnimationFlipped() { animFlip_ = true; }   // cAnimation +0x2C: the one-shots are drawn mirrored
    // true while a thrown ped (state 7) is on the ground past its held frame: cAnimation::HandleFrameResets calls
    // cAudioManager::PedThrownBackSfx then. onFire (cPed::IsOnFire) and camera (cBaseCam's msActiveCamera's position,
    // nullptr: none) are read by the states 27 to 30 only.
    bool actReaction(const PedSprites* sprites, bool vehicleAbove = false, bool onFire = false,
                     const int32_t* camera = nullptr);
    void resetReaction();
    // cPed +0x348 bits 0 and 1, both set by cPlayer::Reset: whether the peds, and the police (type 10), heed him
    bool heededByPeds = true, heededByPolice = true;
    void setIgnoredBy(bool peds, bool police) { heededByPeds = !peds; heededByPolice = !police; }   // cPed::SetIgnoredBy
    bool heededBy(int pedType) const { return pedType == 0xA ? heededByPolice : heededByPeds; }
    int health = 127, armour = 0; // cPed::Reset / cPlayer::Reset; each bar has a maximum of 127
    // the current weapon as cPed::AnimateWalkRunCycleWeapons sees it (cWeapon Type / +0xC state / +0x10 flags)
    int weaponType = 0, weaponState = 0;
    uint32_t weaponFlags = 0;
    int16_t fireDir[3] = {0, 0x1000, 0};   // cPed +0x32A (FireDirection)
    bool upperAim = false;                 // cPed::Render draws the upper body along fireDir (+0x338 bit 30)
    int16_t weaponMovementScale = 4096;     // selected cWeaponInfo +0x34/+0x36 for the current fire input
    uint8_t punch = 0;
    uint8_t meleeStage = 0;   // cPed+0x118D unarmed-combo stage, published from weapons.cpp: 2 drives the roundhouse anim
    int throwPower = 0;                    // cPed +0x1E0: the thrown weapon's power, 0..128 (StandardConvertFromPower)                     // cPlayer +0x118D: which hand punches next (GetMeleeAnim)
    bool playerControlled = true; // cPlayer's extra static slide/grace behavior
    // cPed::ConstrainByCollision (player): still, upright vehicles nearby act as extra boxes (set by the game)
    std::vector<Collision::Box> obstacles;
    // camera: the active camera's position (cPedSprite::Z's distance scaling), nullptr for none
    void render(const PedSprites* sprites, const PedLight* light, const int32_t* camera = nullptr) const;
    bool poseHeights(const PedSprites* sprites, const int32_t* camera, int32_t z[4]) const;   // false: pose not kept
    // cPedSprite +0x3F of the upper body (cPed +0x2B8) and of the legs (+0x2C0): the sprite's fade, 1 from the
    // cPedSprite constructor. Each frame the sprite is drawn where the camera sees it, its render steps it: fading (the
    // dead body's drawing passes it for a body whose timer is under 2) by -2 down to 1, otherwise by +2 up to 0x1F.
    // The render turns it into the colour's top byte ((counter << 12) x (0x8420000 + 0x1085) >> 32 = a, then a x 0xFF000
    // & 0xFF000000), but no alpha reaches the screen: cPedSprite::DrawPedPrim ORs 0xFF000000 into every vertex colour.
    uint8_t spriteFade[2] = {1, 1};
    void stepSpriteFade(int sprite, bool fading);

    // Attached to a vehicle (cAttachedManager, while getting in or out): the game places the ped every frame and
    // plays one-shot animations (cOneShotAnimationTask: upper body + legs, optionally flipped).
    bool attached = false;
    bool hidden = false;   // inside a vehicle
    bool sawn = false;     // cPed +0x338 bit 26 (+0x33B bit 2): held by a chainsaw (cChainsaw::GetDamageEffect)
    // cPed +0x338 bit 20: a kill may cut the ped in half (cPed::CutPedInHalf). cPed::cPed sets it; Ped::SetAllowCutInHalf
    // clears it, called by cAmbDealer::Create and hesa04's cLeader::MakeLeader only, which the port does not have.
    bool cuttable = true;
    // cPed::CutPedInHalf's +0x338 bits: 21 the cut (only cPed::RenderDead reads it), 22 the arms thrown off and 23 the
    // legs too (nLimbs::CreateLimbs), 10 bleeding (a drop a frame in cPed::Process)
    bool cut = false, armsOff = false, legsOff = false, bleeding = false;
    // the upper cPedSprite's +0x3A: 0xFF from cPedSprite::cPedSprite; CutPedInHalf sets 1 once the arms are off
    uint8_t upperParts = 0xFF;
    void deadBodyStill();   // cPed::RenderDead's test of a body lying still: it stops bleeding at speed 0
    class BloodSprayEmitter* bloodSpray = nullptr;   // cPed +0x388: its cParticleEmitterBloodSpray (a weak pointer)
    bool dead = false;
    bool invulnerable = false;   // PC: a mod's puppet (another player's character) ignores damage and knockdowns here
    void setHeading(int16_t h);
    void playOneShot(int upper, int legs, bool flip, bool preserveSpeed = false); // body-set-0 animation ids
    // true when both halves have finished; `rounds`: an animation that is no one-shot goes round and never has
    bool stepOneShot(const PedSprites* sprites, bool rounds = false);
    void holdPair(int upper, int legs, const PedSprites* sprites);   // cIdle's pose: from frame 0, the upper two steps on
    bool reactionAnim() const { return doorReaction_ != 0; }         // cPed +0xEB
    // cPed::AnimatePedInVehicle on a bike: loop this pair (switching keeps the phase), one step a frame
    void ride(int upper, int legs, const PedSprites* sprites);
    // cPed::Render in a vehicle with GetPedRenderPos: the legs and upper body drawn at their own points with the
    // seated heights (cPedSprite pose 1: upper 1.0 / 0.75, legs 0.5 / 0.3)
    void renderRiding(const PedSprites* sprites, const PedLight* light, const int32_t upper[3], const int32_t legs[3], int16_t heading) const;

    int16_t heading() const;          // cEntity::Heading
    int16_t spriteHeading() const {
        const int offset=animationRotation_==1 ? 0x4000 : animationRotation_==2 ? -0x4000 : animationRotation_==3 ? 0x8000 : 0;
        return (int16_t)(heading()+offset);
    }
    void setAnimationRotation(uint8_t rotation) { animationRotation_=rotation&3; }
    int level() const { return level_; }
    void setToHaveNoSpeed() { level_ = counter_ = 0; slowing_ = false; }   // cPed::SetToHaveNoSpeed
    bool onGround() const { return onGround_; }
    int walkFrame() const;            // cSoundEvents chooses the upper or legs cycle for the held weapon
    int upperAnim() const { return animUpper_; }     // the upper body's cPedSprite: +0x38, and +0x30 in 256ths
    int upperFrame() const { return frameUpper_; }
    bool enteredUpperFrame(int frame) const { return (frameUpper_ >> 8)==frame && previousUpperFrame_==frame-1; }
    void posf(float out[3]) const { for (int i = 0; i < 3; ++i) out[i] = pos[i] / 4096.f; }
    int32_t currentSpeed() const;     // cPed::CurrentSpeed, units per second (20.12)
    CtwCharacterPose renderPose(const PedSprites* sprites, uint32_t id, int type, uint32_t flags, float alpha = 1.f) const;

    static constexpr uint8_t kFlyKickFrames = 60;   // safety cap for the fly-kick one-shot (2 s at 30 Hz)
    static constexpr int32_t kRadius = 0x1400;                          // cPed::Reset
    static constexpr int32_t kSphere = (int32_t)((0x1400LL * 0xB33) >> 12);   // GetStaticCollsiionRadius

private:
    bool forceGround_ = true;
    void updateSpeed(const Input& in);
    void turnTo(int16_t target, int16_t maxStep);
    void integrate(Collision* col);
    void climbOut(Collision* col);
    void climbAhead();
    static bool sphereBlocked(Collision* col, const int32_t c[3], int32_t r);
    void constrainByCollision(Collision* col, int32_t moveLen, bool& walkable, bool& hit);
    void animate(const PedSprites* sprites);
    bool fightIdle(int& upper, int& legs);
    void reactionPose(int state);
    void dragReaction();                                   // the port's ApplyPhysics of the other states
    void dazePose(int state, bool onFire);                 // cAnimation::SetupForState, states 27 to 30
    bool actDaze(const PedSprites* sprites, bool onFire, const int32_t* camera);
    void dazePhysics(const PedSprites* sprites, const int32_t* camera);
    int32_t dazeZ(int eZ, const PedSprites* sprites, const int32_t* camera) const;   // cPedSprite::Z

    uint8_t level_ = 0, counter_ = 0, exhaustion_ = 0;   // cPed +0x357, +0x35A, +0x365
    bool swims_ = false;                                  // advance without avoidWater: may enter the water
    bool slowing_ = false;                                // +0x338 bit 25
    bool onGround_ = true;                                // +0x338 bit 9
    uint8_t airFrames_ = 0, stuckFrames_ = 0;             // +0x36E, +0x36D
    int32_t clearance_ = 0, lastPos_[3] = {0, 0, 0};     // +0x320, +0x2F8
    int32_t ahead_[3] = {0, 0, 0};                         // (Integrate: the climb-out point ahead, var_B8)
    bool aheadValid_ = false;
    uint8_t doorReaction_ = 0;       // cPed +0xEB for the door: 0xCA asked for, 0xC9 playing
    uint8_t flyKickFrames_ = 0;      // fly-kick one-shot: frames left (also cleared when the one-shot ends)
    bool upperOneShotDone_ = false;  // cPedSprite +0x41 of the upper body (cPed +0x265): a one-shot reached its end
    int animUpper_ = -1, animLegs_ = -1, frameUpper_ = 0, frameLegs_ = 0;
    int previousUpperFrame_ = -1; // cPedSprite's previous integer frame, used by melee sound cues
    uint8_t fightIdleFrames_ = 0; // cPlayer +4497
    bool flip_ = false, doneUpper_ = false, doneLegs_ = false;
    uint8_t animationRotation_ = 0; // native sprite rotation, independent of collision/AI facing
    uint32_t oneShotTicks_ = 0;
    int reaction_ = -1, reactionTicks_ = 0;
    uint32_t reactionAge_ = 0;
    uint32_t recoveryAge_ = 0;
    bool reactionForward_ = false;
    int16_t animHeading_ = 0;             // cAnimation +0x1E
    uint8_t animStrength_ = 0;            // +0x21
    uint8_t animTurn_ = 0;                // +0x26: 1 the ped faces +0x1E, 2 it faces +0x1E + 0x7FFF
    bool animFlip_ = false;               // +0x2C
    uint8_t poseFrom_ = 0, poseTo_ = 0;   // +0x24 / +0x25: cPedSprite::SetPose of both halves
    bool setupPending_ = false;           // created, not processed yet
    uint8_t damagePercentScale_ = 100;
    bool doubleArmour_ = false, armourHalfTick_ = false;
    friend struct PlayerTestAccess;
};
