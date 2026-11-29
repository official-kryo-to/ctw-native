// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Particles: a port of cParticleEmitterBase and vehicle/street-furniture emitters.
//
// An emitter owns up to N particles of 28 bytes (sParticle): i16 position / velocity (fractions of the emitter's range,
// Q12), u16 angle + i16 spin, RGB555 colour, i16 size + growth, u16 life (-2 a frame), alpha 0..31 (+ step), flags.
// Positions are relative to the emitter; when the emitter moves a little (< 7 units) the particles are shifted back
// so they stay where they were emitted (cParticleEmitterBase::SetPos / ParticleUpdateLoop). A particle dies when its
// life runs out or it drifts 7 ranges away. Each one is drawn as a quad (ManagedRender) - facing the camera
// (billboard) or lying flat - with one rect of the global sprite sheet (texture 2397, cAssetManager, 26 rects).
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

struct WorldCamera;
class Particles;

struct Particle {   // sParticle
    int16_t p[3], v[3];
    uint16_t angle; int16_t spin;
    uint16_t colour;
    int16_t size, grow;
    uint16_t life;
    uint8_t active, alpha; int8_t alphaStep; uint8_t flags;
};

class Emitter {
public:
    Emitter(const int32_t pos[3], int count, int32_t range, uint8_t sprite, bool billboard);
    virtual ~Emitter();
    void setPos(const int32_t p[3]);          // cParticleEmitterBase::SetPos
    virtual void process(uint32_t hours = 12u << 12); // Process -> ParticleUpdateLoop(true); time is Q12
    virtual void render(const WorldCamera& cam) const;
    bool finished() const { return dying && !alive_; }
    int32_t pos[3];
    bool dying = false;                       // remove once the last particle is gone (flag 0x20)
protected:
    friend class Particles;
    friend struct ParticlesTestAccess;
    virtual void updateParticle(Particle& p);  // cParticleEmitterBase::UpdateParticle
    void addFromData(const Particle& d);      // AddParticleFromData
    int32_t range_, inv_;                     // +0xD0 = 1 / range
    uint8_t sprite_;
    bool billboard_;
    bool additive_ = false;                  // cEffectRenderable +0x11: emissive pass before ordinary alpha
    // +0xD8 null (no texture of its own): ManagedRender maps every corner to the centre texel of the global sheet's
    // sprite 0, so the quads are flat in that texel's colour times the particle's
    bool centreTexel_ = false;
    std::vector<Particle> parts_;
    uint8_t next_ = 0;
    int alive_ = 0;
    int32_t moved_[3] = {0, 0, 0};           // +0xC0 / +0xC8
    uint32_t frame_ = 0;
    Particles* owner_ = nullptr;
    int32_t smokeOrigin_[3]{};
};

// cParticleEmitterWaterSplash (20 particles, range 4, 0.1 above pos, flat). Type 0: a ring of sprite 14 that
// spreads (0.7 x scale wide, growing 0.1 x scale slowing by 0.8 a frame) and fades every fourth frame; type 1:
// droplets of sprite 15 thrown along 1.2 x dir (0.5 more upwards when "emit" is set), falling and damped, for 80
// steps; type 2: plumes of sprite 8, 0.4 x scale wide, for 50 steps at alpha 8. With "emit", types 1 and 2 add a
// particle every fourth / second frame until four are alive. A CWaterCannon's
// nozzle spray is a type-1 emitter with scale 0.6 that the cannon feeds itself.
class WaterSplashEmitter : public Emitter {
public:
    WaterSplashEmitter(const int32_t pos[3], const int16_t dir[3], int16_t scale, int type, bool emit, uint16_t colour);
    WaterSplashEmitter(const int32_t pos[3], const int32_t velocity[3], uint16_t colour);   // the cannon's spray
    ~WaterSplashEmitter() override { --alive_count_; }
    void direction(const int32_t velocity[3]);   // SetDir
    void addParticle();                          // AddParticle
    void tick(uint32_t frame) { frame_=frame; Emitter::process(); }
    void process(uint32_t hours = 12u << 12) override;
    static int aliveCount() { return alive_count_; }   // Explosion::sNumWaterSplashExplosions
protected:
    void updateParticle(Particle& particle) override;
private:
    Particle tmpl_{};
    uint8_t type_ = 1, period_ = 0, counter_ = 0;   // +0x10A, +0x10C, +0x10D
    bool emit_ = false;                               // +0x10B
    static int alive_count_;
};

// cParticleEmitterSmoke: range 20, sprite 1, billboard; colours by vehicle damage 0 light .. 3 black
class SmokeEmitter : public Emitter {
public:
    SmokeEmitter(const int32_t pos[3], int count) : Emitter(pos, count, 0x14000, 1, true) {}
    void addParticle(const int32_t vel[3], int colour);
    void addParticleFromData(const Particle& p) { addFromData(p); }
    bool followPlayer = false; // explosion smoke belongs to the local player's general particle controller
protected:
    void updateParticle(Particle& p) override;
private:
    Particle tmpl_{};
    bool init_ = false;
};

// cParticleEmitterSkidSmoke: the general particle controller's tyre smoke (range 112, 16 puffs, sprite 1, lying
// flat). AddParticle(pos, velocity, dark): a puff half a unit wide in light grey (0x6739; burnouts 0x5294) that
// grows 0.03 a frame for 15 life steps at full alpha, moving at velocity (units a frame).
class SkidSmokeEmitter : public Emitter {
public:
    explicit SkidSmokeEmitter(const int32_t pos[3]) : Emitter(pos, 16, 0x70000, 1, false) {}
    void addParticle(const int32_t at[3], const int16_t velocity[3], bool dark);
};

// cParticleEmitterSteam: range 7, 15 particles, sprite 21, camera-facing; while on, a puff every 8 frames that
// rises, grows and fades (city emitters of type 0: steam from vents and manholes)
class SteamEmitter : public Emitter {
public:
    SteamEmitter(const int32_t pos[3], bool on) : Emitter(pos, 15, 0x70000, 21, true), on_(on) {}
    void tick(uint32_t frame);                 // cParticleEmitterSteam::Process (before Emitter::process)
    // AddParticle(pos, colour, scale): one cloud at pos in an RGB555 colour, 0.5..0.7 x scale wide, rising
    // 0.05..0.1 a frame for 200 life steps (cGeneralParticleController::AddSteamCloud)
    void addCloud(const int32_t at[3], uint16_t colour, int16_t scale);
protected:
    void updateParticle(Particle& p) override;
private:
    void addParticle();
    Particle tmpl_{};
    bool on_, init_ = false;
};

// cParticleEmitterFire: ten short-lived, shrinking flames, range four, sprite 12.
class FireEmitter : public Emitter {
public:
    explicit FireEmitter(const int32_t pos[3]) : Emitter(pos, 10, 0x4000, 12, true) { additive_ = true; }
    void addParticle();
protected:
    void updateParticle(Particle& p) override;
};

// cParticleEmitterPaper: one burst of horizontal quads, range four, sprite 9 (or untextured).
// Colours are 0xBBGGRR; ambient is cTimeCycle::Colour(0xD).
class PaperEmitter : public Emitter {
public:
    PaperEmitter(const int32_t pos[3], int count, int16_t size, uint32_t colourA, uint32_t colourB,
                 bool textured, uint32_t ambient);
    void process(uint32_t hours = 12u << 12) override;
protected:
    void updateParticle(Particle& p) override;
private:
    uint16_t colours_[2];
    int count_;
    int16_t size_;
    bool emitted_ = false;
};

// cParticleEmitterSmashedWood: horizontal quads; count scales with the collision radius, at most 12.
class WoodEmitter : public Emitter {
public:
    WoodEmitter(const int32_t pos[3], int16_t vx, int16_t vy, int32_t strength,
                uint32_t colourA, uint32_t colourB, bool tint, uint32_t ambient);
protected:
    void updateParticle(Particle& p) override;
private:
    bool moving_;
};

// cParticleEmitterGarbage: rubbish from a smashed bin. Unattached (smash effects 13 and 37) it bursts eight pieces;
// attached to its bin (effect 35) it spills four, then one every other frame while the bin moves faster than
// 2 units/s. Pieces take one of six colours, darker at night, fall with gravity 0x51 and stop at -3.5 units.
class GarbageEmitter : public Emitter {
public:
    GarbageEmitter(const int32_t pos[3], int16_t size, bool attached);
    void process(uint32_t hours = 12u << 12) override;
    void follow(const int32_t pos[3], int64_t speedSquared) { setPos(pos); speed2_ = speedSquared; }
    void release() { attached_ = false; dying = true; }   // the bin stopped or went away
protected:
    void updateParticle(Particle& p) override;
private:
    void create(uint32_t hours);   // CreateRandomParticle
    int16_t size_;
    bool attached_;
    uint16_t frames_ = 0;
    int64_t speed2_ = 0;
};

// cParticleEmitterSmashedGlass: two horizontal shards on the first Process, coloured by time of day.
class GlassEmitter : public Emitter {
public:
    explicit GlassEmitter(const int32_t pos[3]) : Emitter(pos,2,0x4000,19,false) { dying = true; }
    void process(uint32_t hours = 12u << 12) override;
protected:
    void updateParticle(Particle& p) override;
private:
    bool emitted_ = false;
};

// cParticleEmitterSmashedSlats: six long strips from the two sides of a broken gate.
class SlatsEmitter : public Emitter {
public:
    SlatsEmitter(const int32_t pos[3], const int32_t velocity[3], const int32_t endA[3], const int32_t endB[3],
                 uint32_t colourA, uint32_t colourB, bool textured, bool slow, uint32_t ambient);
    void render(const WorldCamera& cam) const override;
protected:
    void updateParticle(Particle& p) override;
    void vertices(const Particle& p, float out[4][3]) const;
};

class ExplosionFlash : public Emitter {
public:
    explicit ExplosionFlash(const int32_t pos[3], int type = 4, int32_t scale = 4096);
protected:
    void updateParticle(Particle& p) override;
};

class ExplosionCloud : public Emitter {
public:
    // cParticleEmitterComplexExplsn. Phase zero is the main cloud; other phases are random bursts, or for the
    // big-vehicle types 6 and 7 a ring of puffs (AddCircleParticle's spacing) drifting along (vx, vy).
    ExplosionCloud(const int32_t pos[3], int type = 4, unsigned phase = 1, int16_t scale = 4096,
                   int32_t vx = 0, int32_t vy = 0, unsigned count = 8);
    void process(uint32_t hours = 12u << 12) override;
protected:
    void updateParticle(Particle& p) override;
private:
    int16_t scale_;
    std::vector<Particle> smoke_;
};

class ExplosionDebris : public Emitter {
public:
    explicit ExplosionDebris(const int32_t pos[3], int type = 4);
    ~ExplosionDebris() override { if (counted_) alive_count_ = 0; }
    // cParticleEmitterExplosionDebris::CreateExplosionDebris: only one debris emitter exists at a time
    // (mNumDebrisEmitters); nullptr while another is still flying
    static ExplosionDebris* create(const int32_t pos[3], int type);
protected:
    void updateParticle(Particle& p) override;
private:
    static int alive_count_;
    bool counted_ = false;   // made by create (the reference only constructs them there)
};

// cParticleEmitterExplosionTwirls: the big-vehicle blast's yellow flecks. Up to `count` are born, one on seven
// frames in eight, at random points within six units that fall back towards the centre while they fade in and
// shrink; the angle new flecks start with turns by the cross product of the fleck and the camera's view axis.
class ExplosionTwirls : public Emitter {
public:
    ExplosionTwirls(const int32_t pos[3], int count);
    void process(uint32_t hours = 12u << 12) override;
    static void setViewAxis(int32_t x, int32_t y);   // cBaseCam's matrix row 2 (+0xAC, +0xB0)
protected:
    void updateParticle(Particle& p) override;
private:
    void addParticle();   // AddParticle
    Particle std_{};
    bool init_ = false;
    uint8_t pending_ = 0;   // +0x108: bit 0 adding, bits 1..7 how many are left
    static int32_t viewAxis_[2];
};

// cParticleEmitterRain: the local player's rain (cGeneralParticleController, 63 drops, range 7, attached to the
// player). AddParticle(n) drops n new streaks 25 units up, within 17 units across, falling 2 units a frame (3 when
// n >= 5), each turned to face the camera; UpdateParticle wraps them within 3.5 ranges of the emitter and kills
// them below it. ManagedRender draws each as a 0.08-unit wide, 4-unit long quad of the centre column of effect
// sprite 20, in the time cycle's ambient colour (Colour(0xD)) at alpha 0x70.
class RainEmitter : public Emitter {
public:
    explicit RainEmitter(const int32_t pos[3]) : Emitter(pos, 63, 0x70000, 20, false) {}
    void addDrops(unsigned n, uint16_t cameraYaw);   // cParticleEmitterRain::AddParticle(uint)
    void render(const WorldCamera& cam) const override;
    uint32_t tint = 0xFF808080u;                     // Colour(0xD), set each frame
protected:
    void updateParticle(Particle& p) override;
private:
    Particle tmpl_{};
    bool init_ = false;
};

// cParticleEmitterBlood: the local general particle controller's 16 blood drops (range 0x70000, flat quads of
// sprite 0), attached to the player like the rain. AddParticle(cSimpleMover) puts one dark red, spinning drop at the
// victim for ten frames (cParticleEmitterBase::UpdateParticle, no gravity). At this range the velocities scale to at
// most a few position units a frame, so the drops barely drift. The cut-in-half offset (cSimpleMover +0x348 bit 7,
// set by CutPedInHalf only for an sDamageInfo with +0x29: see damage.cpp) is not reachable: no explosion the port
// makes has that flag.
class BloodEmitter : public Emitter {
public:
    explicit BloodEmitter(const int32_t pos[3]) : Emitter(pos, 16, 0x70000, 0, false) {}
    void addParticle(const int32_t victim[3]);
private:
    Particle tmpl_{};
    bool init_ = false;
};

// cParticleEmitterPetrolFlame: five flat, additive flames of sprite 5 (range 4) under a molotov's central fire.
// Each new flame takes a random angle, a size from the fire's width, and fades in by 3 until its alpha passes 7, then
// out by 2; it shrinks by half a range a frame. The template keeps its last (scaled) position and climb.
class PetrolFlameEmitter : public Emitter {
public:
    PetrolFlameEmitter(const int32_t pos[3], int16_t size)
        : Emitter(pos, 5, 0x4000, 5, false), size_(size) { additive_ = true; }
    void addParticle();   // AddParticle(cSimpleMover*)
protected:
    void updateParticle(Particle& p) override;
private:
    Particle tmpl_{};
    bool init_ = false;
    int16_t size_;
};

// cParticleEmitterSparks: the local general particle controller's 15 sparks (range 7, flat additive quads of
// sprite 10). AddParticle puts one at pos moving along dir (Q12 units a frame, optionally jittered by +-0.1 across),
// turned to face its motion (less angle when useAngle), alpha 1 + 30 x scale, a colour of base plus a random part
// within each channel of colourRand, fading by 2 a step; each frame its colour brightens towards white.
class SparksEmitter : public Emitter {
public:
    explicit SparksEmitter(const int32_t pos[3], int count = 15) : Emitter(pos, count, 0x70000, 10, false) {
        additive_ = true;
    }
    void addParticle(const int32_t at[3], const int16_t dir[3], uint8_t life, bool useAngle, int16_t angle, bool jitter,
                     uint16_t colour, uint16_t colourRand, int16_t scale);
protected:
    void updateParticle(Particle& p) override;
private:
    Particle tmpl_{};
    bool init_ = false;
};

// cParticleEmitterShrapnel: the local general particle controller's 20 flat flakes (range 7). Its texture 0x1A is past
// the sheet's 0x19, so the constructor skips the texture lookup (id - 0x1F40, 0xFFFFE0C0, and NewTextures at
// 0xFFFFFFFFFFFF0600) and leaves +0x106 and +0xD8 as the base sets them: no texture of its own (sprite 0's centre texel). AddParticle throws one flake from pos along dir, jittered by +-0.1 (z 0.2 more), in the colour given,
// alpha 29, no spin, sized by the throw's horizontal length unless a size is given; the base update moves it. A
// flickering emitter (the constructor's flag) shows white one frame in three.
class ShrapnelEmitter : public Emitter {
public:
    ShrapnelEmitter(const int32_t pos[3], int count, bool flicker)
        : Emitter(pos, count, 0x70000, 0, false), flicker_(flicker) {
        centreTexel_ = true;
    }
    void addParticle(const int32_t at[3], const int16_t dir[3], uint16_t colour, uint8_t life, int16_t size);
protected:
    void updateParticle(Particle& p) override;
private:
    Particle tmpl_{};
    bool init_ = false;
    bool flicker_;   // +0x108
};

// cParticleEmitterClouds (cClouds, FXImpl::CreateClouds): 20 white clouds, 0.8..1.2 wide at alpha 20, sprite 21,
// scattered over +-3 ranges (range 37 units) at heights stepping down from 0.6 ranges by 0.05 (sCurrZOffset), all
// drifting with the given velocity; one that drifts more than 3 ranges from the centre dies (the prologue's sky
// under the plane)
class CloudsEmitter : public Emitter {
public:
    CloudsEmitter(const int32_t pos[3], const int16_t velocity412[3]);
protected:
    void updateParticle(Particle& p) override;
private:
    void addParticle(const int16_t velocity412[3], bool scatter);   // AddParticle(v, flag)
    Particle tmpl_{};
    bool init_ = false;
};

// cBoatWakeEmitter (the fixed-position form a cContrail makes): 30 particles of sprite 21, range 15, 1.8 wide and
// growing 0.02 a frame at alpha 30 for 150 life steps, each moving at the velocity it was added with
class WakeEmitter : public Emitter {
public:
    explicit WakeEmitter(const int32_t pos[3]) : Emitter(pos, 30, 0xF000, 21, true) {}
    void addParticle(const int16_t velocity412[2]);   // AddParticle(tv2d)
private:
    Particle tmpl_{};
    bool init_ = false;
};

// cContrail (FXImpl::CreateContrail): a blue-white glow drawn additively at the engine, lying flat (world x and y),
// 1 wide and 6 long along world y, and a wake emitter fed every fourth frame with half a unit a frame along the
// contrail's direction
class Contrail {
public:
    Contrail(const int32_t pos[3], const int32_t dir[3]);
    ~Contrail();
    void process(uint32_t frame);   // cContrail::Process
    void render(const WorldCamera& cam) const;   // cContrail::ManagedRender
    // the glow's RenderWorldScaleCamAligned arguments: position, matrix rows 0 and 1, width and height
    void spriteFrame(float pos[3], float row0[3], float row1[3], float size[2]) const;
private:
    int32_t pos_[3];
    int16_t heading_;
    WakeEmitter* wake_ = nullptr;
};

class Particles {
public:
    template <class T, class... A> T* add(A&&... a) {
        emitters_.push_back(std::make_unique<T>(std::forward<A>(a)...));
        emitters_.back()->owner_ = this;
        return static_cast<T*>(emitters_.back().get());
    }
    void remove(const Emitter* e);   // (the emitter keeps going until its particles are gone)
    void update(uint32_t frame, uint32_t hours = 12u << 12, const int32_t* playerPos = nullptr);
    void render(const WorldCamera& cam) const;
    int emitterCount() const { return (int)emitters_.size(); }   // the debug overlay
    bool contains(const Emitter* e) const;   // a weak pointer's check: the emitter has not been removed
private:
    std::vector<std::unique_ptr<Emitter>> emitters_;
    friend struct ParticlesTestAccess;
};

Particles& TheParticles();

// immsprite3d::RenderWorldScale*: one rect of the sprite sheet as a quad centred on pos, spanning +-sx along ax and
// +-sy along ay, colour 0xAABBGGRR (alpha blended, or GL_SRC_ALPHA/GL_ONE when additive; no depth write). ax and ay
// are the matrix rows 0 and 1, sx and sy the width and height the original passes: the rect's left edge lies on +ax,
// its top on -ay (RenderWorldScaleCamAligned negates the width).
void DrawSheetSprite(int sprite, uint32_t abgr, const float pos[3], const float ax[3], const float ay[3], float sx, float sy,
                     bool additive = false);
// DrawSheetSprite's triangle strip: the corners carrying the rect's (left, top), (left, bottom), (right, top) and
// (right, bottom), in that order
void SheetSpriteCorners(const float pos[3], const float ax[3], const float ay[3], float sx, float sy, float out[4][3]);

// cParticleEmitterBloodSpray: five drops (range 4, effect sprite 15) a chainsaw throws from its victim, removed once
// the last is gone (+0x104 bit 5). AddParticle(dir) throws one dark red drop (colour 0x40D, size 0x333 growing 0x147,
// neither scaled by the range, alpha 30, 15 frames) along dir x 1/range with 0x199 more upwards; each frame a drop
// keeps 0xF33 / 0x1000 of its speed and falls 0x85 (cParticleEmitterBloodSpray::Process is the base Process).
class BloodSprayEmitter : public Emitter {
public:
    BloodSprayEmitter(const int32_t pos[3], const int16_t dir[3]);
    void addParticle(const int16_t dir[3]);   // AddParticle(tv3d<cFixed<4,12>>)
    void setDir(const int16_t dir[3]);        // SetDir: the template's velocity
protected:
    void updateParticle(Particle& p) override;
private:
    Particle tmpl_{};
    bool init_ = false;
};

// cParticleEmitterEnergy: the luck lion statue's glow (gLionEmitter): eight flat particles of effect sprite 5, range
// 10 units, each starting 10 units above the emitter and sinking 0.1 unit a frame (0x199), grey-blue (0x3DEF), alpha 1
// rising by 1 a step, 100 life steps. AddParticle(collecting) starts one at a random angle, 8 units less one per 128
// frames collected (at most four) in size, shrinking 0x266 a step; one that shrinks to nothing goes. While collecting
// (+0x10C) the frames count up (+0x108) while any particle is alive, the colours darken every second frame, the
// particles shrink and sink faster, spin faster and rise to alpha 15 (otherwise 10); in their last 32 steps they fade
// by 3 a step.
class EnergyEmitter : public Emitter {
public:
    explicit EnergyEmitter(const int32_t pos[3]);
    void addParticle(bool collecting);   // AddParticle(bool)
    void process(uint32_t hours = 12u << 12) override;
    uint32_t collectingFrames() const { return counter_; }
protected:
    void updateParticle(Particle& p) override;
private:
    Particle tmpl_{};
    bool collecting_ = false;   // +0x10C
    uint32_t counter_ = 0;      // +0x108
};
