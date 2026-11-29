// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "sound.h"
#include "game.h"
#include "cargens.h"   // Rand32Critical
#include "audio/audio.h"
#include "os/gamefs.h"
#include "os/os.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>

namespace {
inline int32_t isqrt64(int64_t v) { return v <= 0 ? 0 : (int32_t)std::sqrt((double)v); }
std::string bankFile(int e) {   // eRomBanks -> file naming convention
    if (e == 0) return "resbnk";
    if (e == 19) return "carbnkpl";
    if (e == 20) return "carbnkgn";
    if (e < 1 || e > 24) return {};
    int number = e <= 4 ? 1 : e <= 18 ? e - 3 : e - 5;
    return "carbnk" + std::to_string(number);
}
}   // namespace

static Sound g_sound;
Sound& TheSound() { return g_sound; }

bool Sound::Bank::load(GameFs& fs, const char* name) {
    data.clear();
    entries.clear();
    if (!fs.read(std::string(name) + ".bin", data) || data.size() < 4) return false;
    uint32_t n;
    memcpy(&n, data.data(), 4);
    if (4 + (size_t)n * 12 > data.size()) return false;
    entries.resize(n);
    memcpy(entries.data(), &data[4], (size_t)n * 12);
    return true;
}

bool Sound::Bank::sample(int i, const uint8_t*& pcm, uint32_t& len, uint32_t& rate) const {
    if (i < 0 || i >= (int)entries.size()) return false;
    uint32_t off = entries[i].offset;
    if (off + 0x20 > data.size()) return false;
    memcpy(&len, &data[off + 4], 4);
    memcpy(&rate, &data[off + 0x14], 4);
    if (off + 0x20 + (size_t)len > data.size()) len = (uint32_t)(data.size() - off - 0x20);
    pcm = &data[off + 0x20];
    return len > 0;
}

bool Sound::init(const std::string& dataDir) {
    for(auto& item:people_)stopSlots(item.second);
    people_.clear();commentHistory_.clear();
    for(auto& voice:comments_)voice={};smallCommentCursor_=largeCommentCursor_=0;
    commentTables_.load(dataDir+"/ped_comments.bin");
    for (auto& item : ents_) stopSlots(item.second);
    for (auto& item : water_) stopSlots(item.second);
    water_.clear();
    stopSlots(ped_);
    for (Entity& e : script_) stopSlots(e);
    lastWalkFrame_ = -1; firstFoot_ = true;
    ents_.clear();
    car_ = Bank{}; carBankEnum_ = -1; playerUid_ = 0;
    activeCarBank_ = nullptr; carBanks_.clear();
    res_.data.clear(); res_.entries.clear();
    if (!tables_.load(dataDir + "/sound_tables.bin")) return false;
    if (!Audio_Init()) return false;
    GameFs fs;
    if (!fs.open(dataDir) || !res_.load(fs, "resbnk")) return false;
    // Opening GameFs enumerates the data directory. Doing that during entry stalls the simulation.
    // The engine banks are small; load each referenced file once through this startup handle.
    for (const GearSound& gear : tables_.gears) {
        const std::string file = bankFile(gear.bank);
        if (file.empty() || carBanks_.count(file)) continue;
        carBanks_[file].load(fs, file.c_str());
    }
    // the banks the missions' LoadBankNow asks for (kena01's plane: 0x13, carbnkpl), read now with the others
    for (int e : {0x13}) {
        const std::string file = bankFile(e);
        if (!carBanks_.count(file)) carBanks_[file].load(fs, file.c_str());
    }
    return true;
}

int Sound::playBankSfx(int romBank, int sample, int volume, int pan, bool loop) {
    const auto bank = carBanks_.find(bankFile(romBank));
    if (bank == carBanks_.end()) return -1;
    return playSimple(bank->second, sample, volume, pan, loop);
}

int Sound::playResidentSfx(int sample, int volume, int pan, bool loop) {
    return playSimple(res_, sample, volume, pan, loop);
}

int Sound::playSimple(const Bank& bank, int sample, int volume, int pan, bool loop) {
    const uint8_t* pcm; uint32_t len, rate;
    if (!bank.sample(sample, pcm, len, rate)) return -1;
    const int v = Audio_SfxPlay(pcm, len, (int)rate, std::clamp(volume, 0, 127) / 127.f,
                                std::clamp(pan, 0, 127) / 127.f * 2.f - 1.f, loop);
    if (v <= 0) return -1;   // (0xFF: no channel)
    simpleVolume_[v] = std::clamp(volume, 0, 127);
    return v;
}

void Sound::panBankSfx(int voice, int pan) {   // cAudioBaseOAL::SetPan
    const auto it = simpleVolume_.find(voice);
    if (voice < 0 || it == simpleVolume_.end()) return;
    Audio_SfxSet(voice, it->second / 127.f, std::clamp(pan, 0, 127) / 127.f * 2.f - 1.f, 1.f);
}

void Sound::stopBankSfx(int voice) {   // cAudio::StopChannel
    if (voice < 0) return;
    Audio_SfxStop(voice);
    simpleVolume_.erase(voice);
}

void Sound::stopSlots(Entity& e, bool bankOnly) {
    for (Slot& s : e.s) {
        if (bankOnly && (s.event == 0x9C || tables_.events[s.event].bank == 0)) continue;
        if (s.voice) Audio_SfxStop(s.voice);
        s = Slot{};
    }
}

void Sound::stopLoops(Entity& e) {
    for (Slot& s : e.s) {
        if (s.event == 0x9C || tables_.events[s.event].mode != 1) continue;
        if (s.voice) Audio_SfxStop(s.voice);
        s = Slot{};
    }
}

int Sound::addEvent(Entity& e, int event, int volume, int radius, int sfx) {   // cAudioManager::AddSoundEvent
    if (event < 0 || event >= 156) return -1;
    const EventInfo& ei = tables_.events[event];
    if (ei.mode == 1)   // a looping event already playing just gets refreshed
        for (int i = 0; i < 5; ++i)
            if (e.s[i].event == event) {
                Slot& s = e.s[i];
                if (s.sfx != sfx) {
                    if (s.voice) Audio_SfxStop(s.voice);
                    s.voice = 0; s.freq = 0; s.sfx = sfx;
                }
                s.active = true; s.volume = volume; s.radius = radius;
                return i;
            }
    for (int i = 0; i < 5; ++i)
        if (e.s[i].event == 0x9C) {
            Slot& s = e.s[i];
            if (s.voice) Audio_SfxStop(s.voice);
            s = Slot{};
            s.event = event; s.active = true; s.volume = volume; s.radius = radius; s.sfx = sfx;
            return i;
        }
    return -1;
}

int Sound::computeVolume(int volume, int radius, uint32_t d2) {   // cAudioManager::ComputeVolume
    if (radius < 1 || d2 > 100000u) return 0;
    uint32_t R = (uint32_t)radius;
    if (d2 > R) return 0;
    uint32_t near = R * 0x333u >> 12;   // 0.2 x radius: full volume inside this
    if (d2 < near) return volume;
    int k = (int)(R - near) ? (int)(((R - d2) * 0x1000u) / (R - near)) : 0;
    k = std::max(k, 0);
    return ((k * k) >> 12) * volume >> 12;
}

int Sound::computePan(float lx, float lz) {   // cAudioManager::ComputePan
    int32_t zq = (int32_t)(lz * 4096.f) >> 12;
    if (zq < 0x24) zq = 0x24;
    if (zq > 0x198) return 0x3F;
    int32_t k = (int32_t)(0x100000000000LL / (int64_t)zq >> 12) & ~0xFF;
    k = std::clamp(k, -0x1E000, 0x1E000);
    int32_t x = std::clamp((int32_t)(lx * 4096.f), -0x14000, 0x14000);
    return std::clamp((0x80 - ((int32_t)(((int64_t)k * x) >> 12) >> 13)) >> 1, 0, 0x7F);
}

void Sound::processEntity(Game& g, Entity& e, bool persistent) {   // cAudioManager::ProcessStandardSfx
    int32_t ear[3];
    g.focus(ear);
    WorldCamera cam;
    g.viewCamera(cam);
    int64_t dx = e.pos[0] - ear[0], dy = e.pos[1] - ear[1], dz = e.pos[2] - ear[2];
    uint32_t d2 = (uint32_t)((dx * dx + dy * dy + dz * dz) >> 24);
    for (Slot& s : e.s) {
        if (s.event == 0x9C) continue;
        const EventInfo& ei = tables_.events[s.event];
        if (ei.mode == 1 && !s.active && !persistent) {
            if (s.voice) Audio_SfxStop(s.voice);
            s = Slot{};
            continue;
        }
        int vol = computeVolume(s.volume, s.radius, d2);
        if (vol < 1) {   // inaudible: one-shots are dropped, loops stop until they come back in range
            if (ei.mode == 2) s.event = 0x9C;
            if (s.voice) { Audio_SfxStop(s.voice); s.voice = 0; }
            if (!s.active && !persistent) s.event = 0x9C;
            s.active = false;
            continue;
        }
        // camera-space projection; the fixed-point pan curve is cAudioManager::ComputePan
        float px = (e.pos[0] / 4096.f - cam.eye[0]), py = (e.pos[1] / 4096.f - cam.eye[1]), pz = (e.pos[2] / 4096.f - cam.eye[2]);
        float lx = px * cam.right[0] + py * cam.right[1] + pz * cam.right[2];
        float lz = px * cam.fwd[0] + py * cam.fwd[1] + pz * cam.fwd[2];
        int pan = computePan(lx, lz);
        if (ei.pan != -1) pan = ei.pan;
        float fpan = pan / 127.f * 2.f - 1.f;
        if (!s.voice) {   // cSoundEvents::StartSoundEvent
            int sfx = s.sfx != -1 ? s.sfx : ei.sfx;
            const Bank& b = ei.bank == 0 ? res_ : activeCarBank_ ? *activeCarBank_ : car_;
            const uint8_t* pcm;
            uint32_t len, rate;
            if (!b.sample(sfx, pcm, len, rate)) { if (getenv("CTW_SNDDBG")) printf("sfx: event 0x%X sample %d (bank %d) missing\n", s.event, sfx, ei.bank); s.event = 0x9C; continue; }
            s.rate = rate;
            s.voice = Audio_SfxPlay(pcm, len, (int)rate, vol / 127.f, fpan, ei.mode == 1);
            if (getenv("CTW_SNDDBG")) printf("sfx: event 0x%X sample %d (bank %d) vol %d pan %d loop %d -> voice %d\n", s.event, sfx, ei.bank, vol, pan, ei.mode == 1, s.voice);
            if (!s.voice) { s.event = 0x9C; continue; }
        } else if (!Audio_SfxPlaying(s.voice)) {   // a one-shot finished
            s.voice = 0;
            s.event = 0x9C;
            continue;
        }
        float pitch = 1.f;   // cAudioBaseOAL::SetVolumeAndPanAndFrequency
        if (s.freq != 0) pitch = std::max(0.f, ((float)s.rate - (float)s.freq) / (float)s.rate * 20.f + 1.f);
        Audio_SfxSet(s.voice, vol / 127.f, fpan, pitch);
        s.active = false;
    }
}

void Sound::doorEvent(const Vehicle& v, bool open) {
    if (!ok()) return;
    Entity& e = ents_[v.uid];
    for (int k = 0; k < 3; ++k) e.pos[k] = v.pos[k];
    addEvent(e, open ? 0x62 : 0x61, 0x78, 1000, -1);
}

void Sound::collision(const Vehicle& v, int strength) {   // cAudioManager::AddCollision
    if (!ok()) return;
    uint32_t now = (uint32_t)(OS_TimeAccurate() * 1000.0);
    if (now - lastCollision_ <= 200) return;
    lastCollision_ = now;
    const int32_t* tab = strength > 0x32 ? (strength > 0x45 ? tables_.collisionHigh : tables_.collisionMed) : tables_.collisionLow;
    int off = strength > 0x32 ? (strength > 0x45 ? 0x1E : 0) : -0x14;
    int vol = std::clamp(off + strength - (int)Rand32Critical(0x1E), 5, 0x7F);
    Entity& e = ents_[v.uid];
    for (int k = 0; k < 3; ++k) e.pos[k] = v.pos[k];
    addEvent(e, tab[Rand32Critical(3)], vol, 200, -1);
}

int Sound::explosion(Game& game, const int32_t pos[3]) {
    const uint8_t* pcm; uint32_t len, rate;
    if (!res_.sample(0x1D2, pcm, len, rate)) return 0;
    int32_t ear[3]; game.focus(ear);
    int64_t distance = 0;
    for (int k = 0; k < 3; ++k) { int64_t d = (int64_t)pos[k] - ear[k]; distance += d * d; }
    double d2 = distance / 16777216.0;
    if (d2 >= 1900) return 0;
    float volume = d2 <= 380 ? 1.f : (float)((1900 - d2) / 1520);
    volume *= volume;
    WorldCamera cam; game.viewCamera(cam);
    float right = 0, forward = 0;
    for (int k = 0; k < 3; ++k) {
        float d = pos[k] / 4096.f - cam.eye[k];
        right += d * cam.right[k]; forward += d * cam.fwd[k];
    }
    float pan = std::clamp(right / std::max(36.f, forward), -1.f, 1.f);
    int voice = Audio_SfxPlay(pcm, len, (int)rate, volume, pan, false);
    if (getenv("CTW_SNDDBG")) printf("explosion: resident sample 466 -> voice %d\n", voice);
    return voice;
}

void Sound::playResident(int sample, int volume) {   // cAudioManager::PlaySfx(sample, volume, ...): no position
    const uint8_t* pcm; uint32_t len, rate;
    if (!res_.sample(sample, pcm, len, rate)) return;
    Audio_SfxPlay(pcm, len, (int)rate, std::clamp(volume, 0, 127) / 127.f, 0.f, false);
}

void Sound::playHud(int sample, int volume) {
    // HUD calls at 0x6b14f4 start direct playback, including responses made while gameplay is paused.
    // The SDL backend keeps those responses separate from suspended world voices.
    const uint8_t* pcm; uint32_t len,rate;
    if (res_.sample(sample,pcm,len,rate))
        Audio_HudSfxPlay(pcm,len,(int)rate,std::clamp(volume,0,127)/127.f);
}

void Sound::propSmash(const int32_t pos[3], int effect) {
    propSmash(pos, effect, 300);
}

void Sound::waterStream(uint32_t id, const int32_t pos[3], int volume) {
    if(!ok()) return;
    Entity& e=water_[id];
    std::copy(pos,pos+3,e.pos); e.seen=true;
    addEvent(e,0x6C,volume,300,-1);
}

void Sound::propSmash(const int32_t pos[3], int effect, int radius) {
    if (!ok() || effect < 0 || effect >= 57) return;
    // Smash uses the kind's smash effect (gGameDir[17] +1), not its hit effect or model id.
    // AddPropCollision passes gPropSfx's resident sample/volume to PlayScriptSfx with squared radius 300.
    for (Entity& e : script_) {
        if (e.s[0].event != 0x9C) continue;
        std::copy(pos, pos + 3, e.pos);
        const auto& sfx = tables_.propSfx[effect];
        addEvent(e, 0x30, sfx.volume, radius, sfx.sample);
        return;
    }
}

// cAudioManager::PlayDeathSound for a ped in view: a scream (event 0x99, volume 127, squared radius 500, resident
// sample 440 + Rand32NonCritical(10) for men, 430 + ... for women), then the fall (event 0x19, or 0x74 in water,
// volume 127, squared radius 200, the event's own sample).
void Sound::pedDeath(const int32_t pos[3], bool male, bool inWater) {
    if (!ok()) return;
    const int scream = (male ? 0x1B8 : 0x1AE) + (int)Rand32NonCritical(10);
    int played = 0;
    for (Entity& e : script_) {
        if (e.s[0].event != 0x9C) continue;
        std::copy(pos, pos + 3, e.pos);
        if (played == 0) addEvent(e, 0x99, 0x7F, 500, scream);
        else addEvent(e, inWater ? 0x74 : 0x19, 0x7F, 200, -1);
        if (++played == 2) return;
    }
}

void Sound::carEngine(Game& g, Vehicle& v, Entity& e) {   // cSoundEvents::ProcessEntityTypeCar
    // a siren vehicle with its siren on: event 0xA (the fire truck's 0x85) at volume 0x20, radius 1500
    if (v.hasSiren() && v.siren) addEvent(e, v.infoId == 6 ? 0x85 : 0xA, 0x20, 0x5DC, -1);
    if (!v.engineOn || v.dead()) return;
    const GearSound& gs = tables_.gears[std::min<int>(g.vehicleInfos[v.infoId].raw[0x8C], 19)];
    int32_t sp = v.speed();
    int32_t capped = std::min(sp, 0xF000);
    if (sp < 3000) addEvent(e, 0xD, 0x5A, 200, gs.idle);
    else {
        int i = addEvent(e, 0xC, 0x5A, 200, gs.drive);
        if (i >= 0) {
            uint32_t rate = res_.entries.size() > (size_t)gs.drive ? res_.entries[gs.drive].rate : 22050;
            e.s[i].freq = (int32_t)rate - (int32_t)(((uint32_t)capped / 0xF * 200) >> 12);
        }
    }
}

void Sound::playerCar(Game& g, Vehicle& v, Entity& e) {   // cSoundEvents::ProcessEntityTypePlayerCar
    const VehicleInfo& info = g.vehicleInfos[v.infoId];
    const GearSound& gs = tables_.gears[std::min<int>(info.raw[0x8C], 19)];
    uint16_t flags = (uint16_t)info.s16(0x8E);
    if (playerUid_ != v.uid) {
        // The closing door can be queued on the very frame the player takes this seat.
        stopLoops(e);
        state_ = revs_ = volA_ = volB_ = gear_ = lastRpm_ = 0;
        damageClank_ = 0; skidTimer_ = skidCount_ = 0; hornHeld_ = -1; lastMs_ = 0;
        playerUid_ = v.uid;
    }
    // the siren, as for other cars but over radius 400
    if ((flags & 1) && v.siren) addEvent(e, v.infoId == 6 ? 0x85 : 0xA, 0x20, 0x190, -1);
    // the horn (event 0x47): full volume while held, one more at half volume when let go
    if (horn && !(flags & 1)) { addEvent(e, 0x47, gs.volume, 300, gs.horn); hornHeld_ = 1; }
    else if (hornHeld_ >= 0) { addEvent(e, 0x47, gs.volume >> 1, 300, gs.horn); hornHeld_ = -1; }
    // the car's own bank goes in RAM bank 1
    if (carBankEnum_ != gs.bank) {
        for (auto& item : ents_) stopSlots(item.second, true);
        carBankEnum_ = gs.bank;
        std::string file = bankFile(gs.bank);
        auto bank = carBanks_.find(file);
        activeCarBank_ = bank == carBanks_.end() ? nullptr : &bank->second;
        car_ = Bank{};
        state_ = 0; revs_ = 0; volA_ = volB_ = 0; gear_ = 0;
    }
    if (!v.engineOn || v.dead()) return;
    Vehicle::SoundState ss = v.soundState();
    int32_t sp = v.speed();
    // tyres: screech (0x13) while a rear wheel spins, a rumble (0x91) on a burst tyre
    int32_t skid = 0;
    if (skidCount_ >= 3) skidTimer_ = 10;
    if (skidTimer_ > 0 || ss.rearSpin || ss.frontSpin) {
        addEvent(e, 0x13, 0x1E, 300, -1);
        skid = 0x1000;
    }
    if (ss.burst && (sp >> 10) > 0x1E) addEvent(e, 0x91, std::min(sp >> 10, 0x9D) - 0x1E, 300, -1);
    if (v.health() < 0x50 && Rand32Critical(100) < 2 && damageClank_ < 1) {   // a damaged engine knocks now and then
        damageClank_ = 0x1000;
        addEvent(e, 0x60, 0x46, 300, Rand32Critical(100) > 0x31 ? 0x13B : 0x13A);
    }
    bool airborne = !ss.rearGround || !ss.frontGround;   // IsCarTyresOffGround
    uint32_t now = (uint32_t)(OS_TimeAccurate() * 1000.0);
    uint32_t dtms = lastMs_ ? std::min(now - lastMs_, 100u) : 33;
    lastMs_ = now;
    int ia = addEvent(e, 0x31, volA_, 300, -1), ib = addEvent(e, 0x32, volB_, 300, -1);
    const uint8_t* pcm;
    uint32_t len, rateA = 22050, rateB = 22050;
    car_.sample(0, pcm, len, rateA);
    car_.sample(1, pcm, len, rateB);
    int step = gs.step[std::clamp(gear_, 0, 5)];
    if (lastRpm_ - ss.rpm > 0x64000 && (state_ | 2) == 3) {   // the revs dropped (a hit): down a gear
        revs_ -= 0x1E000;
        if (revs_ < 0) { if (gear_ > 0) --gear_; revs_ = 0; }
    }
    if (airborne && ss.gas) state_ = 6;
    int32_t accel = isqrt64((int64_t)ss.accel[0] * ss.accel[0] + (int64_t)ss.accel[1] * ss.accel[1] + (int64_t)ss.accel[2] * ss.accel[2]);
    uint32_t dt = (dtms * 0x1000) / 1000;   // seconds, Q12
    auto toIdle = [&]() { state_ = 0; };
    auto highRevs = [&](int32_t r) { volB_ = 10; revs_ = r; volA_ = 0x5A; };
    if (!ss.gas && sp < 3000) { state_ = 0; revs_ = 0; volA_ = volB_ = 0; }
    if (ss.reverseGear && ss.gas && accel > 0xFFF) {   // the original tests gear -1 before the reversing state
        if (state_ != 5 && (flags >> 6 & 1)) addEvent(e, 0x57, 0x32, 300, -1);
        state_ = 5;
        if (flags >> 6 & 1) addEvent(e, 0x56, 0x23, 400, -1);
        highRevs(0x96000);   // DAT_00579a28
    } else if (state_ < 4) {
        int32_t add = (int32_t)dt * step;
        if (state_ == 0) {
            if (!ss.gas) {
                if (volB_ > 0x19) --volB_;
                if (volA_ >= 0x1A) { --volA_; if (volA_ == 0x19 && volB_ < 0x1B) volA_ = volB_ = 0; }
                else if (volB_ < 0x1B) volA_ = volB_ = 0;
                addEvent(e, 0xD, 0x7F, 300, gs.idle);
            } else { gear_ = 0; revs_ = 0x3C000; state_ = 1; }   // DAT_0057e918: state 1
        } else if (state_ == 1) {
            if (!ss.gas) state_ = 4;
            else {
                revs_ += add + skid * (int)Rand32Critical(0x14);
                if (sp < 10000) {
                    gear_ = 0;
                    revs_ = std::min(revs_, 0x1E000);
                } else if (gs.thr[std::clamp(gear_, 0, 4)] < revs_) {
                    ++gear_;
                    if (gear_ < 4) { if (flags >> 7 & 1) addEvent(e, 0x6A, 0x23, 200, -1); state_ = 2; }
                    else state_ = 3;
                } else {   // cSoundEvents::AdjustVolume: cross-fade the two engine loops with the revs
                    int k = ((revs_ >> 12) * 0x505) >> 12;
                    int a = ((k + 10) & 0xFFFF) * 0x1451 >> 12 & 0xFFFF, b = ((0x5A - k) & 0xFFFF) * 0x1451 >> 12 & 0xFFFF;
                    int d = a - volB_;
                    volB_ = std::abs(d) > 0x19 ? (a < volB_ ? volB_ - 0x19 : volB_ + 0x19) : a;
                    d = b - volA_;
                    volA_ = std::abs(d) > 0x19 ? (b < volA_ ? volA_ - 0x19 : volA_ + 0x19) : b;
                }
            }
        } else if (state_ == 2) {   // changing gear
            volA_ = std::max(volA_ - 7, 10);
            volB_ = std::max(volB_ - 7, 10);
            revs_ += (int32_t)dt * 0x80 - (int32_t)dt * 8;
            if (gs.thr[std::clamp(gear_ - 1, 0, 4)] + 0x14000 < revs_) { state_ = 1; revs_ = tables_.revAfterShift[std::clamp(gear_, 0, 3)]; }
        } else {   // top gear
            if (!ss.gas) state_ = 4;
            else {
                if (revs_ < gs.thr[std::clamp(gear_ - 1, 0, 4)]) revs_ += add;
                if (ss.rpm < (int32_t)((int64_t)ss.maxRpm * 5 / 6)) { gear_ = 0; revs_ = 0; state_ = 1; }
            }
        }
    } else if (state_ == 4) {   // coasting
        if (!ss.gas) {
            volA_ = std::max(volA_ - 5, 0x1E);
            volB_ = std::max(volB_ - 5, 0x1E);
            revs_ -= (int32_t)dt * 0xFF;
            if (revs_ < 0) { revs_ = 0; if (sp == 0) toIdle(); }
        } else toIdle();   // (then state 1 next frame)
    } else if (state_ == 5) { if (ss.reverseGear && ss.gas && sp >= 3000) highRevs(0x96000); else toIdle(); }
    else if (state_ == 6) { if (airborne) highRevs(0xD2000); else toIdle(); }   // DAT_00578788
    lastRpm_ = ss.rpm;
    int va, vb;
    if (damageClank_ < 1) { va = volA_ ? std::clamp(volA_ + gs.vol, 0, 0x7F) : 0; vb = volB_ ? std::clamp(volB_ + gs.vol, 0, 0x7F) : 0; }
    else { va = vb = 0; damageClank_ = (int16_t)(damageClank_ - 600); }
    if (ia >= 0 && ib >= 0) {
        e.s[ia].volume = va;
        e.s[ib].volume = vb;
        int32_t k = gs.pitch + (revs_ >> 12);
        e.s[ia].freq = (int32_t)(rateA - k) & ~3;
        e.s[ib].freq = (int32_t)(rateB - k) & ~3;
    }
}

// projectiles share the water streams' map (entities kept while refreshed), with the top bit set
void Sound::objectEvent(uint32_t id, const int32_t pos[3], int event, int volume, int radius) {
    if (!ok()) return;
    Entity& e = water_[id | 0x80000000u];
    std::copy(pos, pos + 3, e.pos); e.seen = true;
    addEvent(e, event, volume, radius, -1);
}

void Sound::objectTick(uint32_t id, const int32_t pos[3]) {
    auto it = water_.find(id | 0x80000000u);
    if (it == water_.end()) return;
    std::copy(pos, pos + 3, it->second.pos); it->second.seen = true;
}

void Sound::scriptSfx(const int32_t pos[3], int sample, int volume, int radius) {   // the eight-slot pool
    if (!ok()) return;
    if ((sample == 0x313 || sample == 0x14D) && !splashActive) return;   // CheckScriptTurnedOffThisSfx
    for (Entity& e : script_) {
        if (e.s[0].event != 0x9C) continue;
        std::copy(pos, pos + 3, e.pos);
        addEvent(e, 0x30, volume, radius, sample);
        return;
    }
}

int Sound::loopingScriptSfx(const int32_t pos[3], int sample, int volume, int radius) {
    if (!ok()) return -1;
    if ((sample == 0x313 || sample == 0x14D) && !splashActive) return -1;   // CheckScriptTurnedOffThisSfx
    for (int i = 0; i < 8; ++i) {
        Entity& e = script_[i];
        if (e.s[0].event != 0x9C) continue;
        std::copy(pos, pos + 3, e.pos);
        return addEvent(e, 0x2E, volume, radius, sample) < 0 ? -1 : i;
    }
    return -1;
}

void Sound::scriptLoop(int handle, const int32_t pos[3], int volume) {
    if (handle < 0 || handle >= 8) return;
    Entity& e = script_[handle];
    std::copy(pos, pos + 3, e.pos);
    for (Slot& s : e.s)
        if (s.event == 0x2E) { s.active = true; s.volume = volume; }
}

void Sound::stopScriptSfx(int handle) {
    if (handle >= 0 && handle < 8) stopSlots(script_[handle]);
}

void Sound::playerEvent(int event, int volume, int radius) {
    if (ok()) addEvent(ped_, event, volume, radius, -1);
}

void Sound::pedEvent(uint32_t uid, const int32_t pos[3], int event, int volume, int radius) {
    if (!ok() || !uid) return;
    Entity& entity = people_[uid];
    std::copy_n(pos, 3, entity.pos);
    addEvent(entity, event, volume, radius, -1);
}

void Sound::propWeaponCollision(bool player, uint32_t uid, const int32_t pos[3], int smashEffect) {
    // gPropSfx has 57 entries (the port's table); AddPropWeaponCollision indexes it by the effect unchecked
    if (!ok() || smashEffect < 0 || smashEffect >= 57) return;
    const auto& sfx = tables_.propSfx[smashEffect];
    if (player) { addEvent(ped_, 0x5D, sfx.volume, 0x12C, sfx.sample); return; }
    if (!uid) return;
    Entity& entity = people_[uid];
    std::copy_n(pos, 3, entity.pos);
    addEvent(entity, 0x5D, sfx.volume, 0x12C, sfx.sample);
}

void Sound::pedThrownBack(const int32_t pos[3]) {
    if (!ok() || thrownBackFrames_) return;
    for (int k = 0; k < 3; ++k) ped_.pos[k] = pos[k];
    thrownBackFrames_ = 0x37;
    addEvent(ped_, 0x82, 0x1E, 0xC8, -1);
}

void Sound::playerPed(Game& g) {
    const Player& player = g.player;
    for (int k = 0; k < 3; ++k) ped_.pos[k] = player.pos[k];
    if (g.playerCar >= 0 || player.hidden || player.attached || player.dead || !player.onGround() || player.level() == 0) {
        lastWalkFrame_ = -1;
        firstFoot_ = true;
        // Let a footfall finish when stopping, but discard it when leaving the on-foot controller.
        if (g.playerCar >= 0 || player.hidden || player.attached || player.dead) stopSlots(ped_);
        return;
    }
    // Walking-audio branch at 0x6b4cc4: walkFrame selects the upper/legs cycle by weapon;
    // emit event 0x35 at frames 6 and 13, volume 0x23 and squared radius 200, alternating half-cycles.
    int frame = player.walkFrame();
    if (frame == lastWalkFrame_) return;
    if ((firstFoot_ && frame >= 6 && frame < 13) || (!firstFoot_ && frame >= 13)) {
        addEvent(ped_, 0x35, 0x23, 200, -1);
        firstFoot_ = !firstFoot_;
    }
    lastWalkFrame_ = frame;
}

void Sound::soundHorn(Game& g, const Vehicle& v) {   // cAudioManager::SoundHorn -> cHorn::SoundHorn
    if (!ok() || !tables_.horns || v.infoId < 0 || v.infoId >= (int)g.vehicleInfos.size()) return;
    const int type = g.vehicleInfos[v.infoId].type();
    if (type == 2 || type == 3) return;
    if (type == 0) {
        bool police = false;
        for (int id : {0x12, 0x22, 4, 7, 3, 0x25}) police |= v.infoId == id;
        if (police) {
            if (g.wanted.level() > 0) return;   // (the siren speaks for it)
            const uint32_t now = (uint32_t)(OS_TimeAccurate() * 1000.0);
            if (now - policeHornMs_ > 5000u + Rand16NonCritical(5000)) {
                policeHornMs_ = now;
                addEvent(ents_[v.uid], 0x81, 0x3C, 1000, -1);
                return;
            }
        }
    }
    for (const HornChannel& h : horns_) if (h.uid == v.uid) return;
    for (HornChannel& h : horns_) {   // every free channel takes it unless it is still letting honks pass
        if (h.step != -1) continue;
        if (h.delay) { --h.delay; continue; }
        h.delay = Rand16NonCritical(25);
        h.step = 0;
        h.phase = 0;
        h.uid = v.uid;
        h.pattern = (uint8_t)Rand16NonCritical(5);
    }
}

void Sound::fightGrunt(uint32_t uid, const int32_t pos[3], bool male, bool force, bool loud) {
    if (!ok() || !tables_.hasGrunts) return;   // cAudioManager::DoFightGrunt
    const uint64_t now = (uint64_t)(OS_TimeAccurate() * 1000.0);
    if (nextGruntMs_ >= now && !force) return;
    nextGruntMs_ = now + Rand32NonCritical(1000) + 500;
    int i = (int)Rand32NonCritical(10);
    if (i == lastGrunt_) i = i + 1 > 9 ? 0 : i + 1;
    lastGrunt_ = (int16_t)i;
    const int sample = tables_.grunts[male ? 0 : 1][i];
    const int volume = loud ? 0x7F : (int)Rand32NonCritical(80) + 30;
    Entity& e = people_[uid];
    for (int k = 0; k < 3; ++k) e.pos[k] = pos[k];
    e.seen = true;
    addEvent(e, 0x71, volume, 0x190, sample);
}

void Sound::addGibSound(uint32_t uid, const int32_t pos[3]) {   // cAudioManager::AddGibSound
    if (gibDelay >= 0) { gibDelay = (int8_t)(gibDelay - 1); return; }
    gibDelay = (int8_t)(Rand32NonCritical(4) + 3);
    const int sample = TheChainsawTables().gibSamples[Rand32NonCritical(4)];
    if (!ok()) return;
    Entity& e = people_[uid];
    for (int k = 0; k < 3; ++k) e.pos[k] = pos[k];
    e.seen = true;
    addEvent(e, 0x7D, 0x7F, 0x12C, sample);
}

void Sound::takenDown(const Vehicle& v) {   // cVehicle::SetTakenDown
    if (ok()) addEvent(ents_[v.uid], 0x18, 0x7F, 0xBB8, -1);
}

void Sound::roofSpark(const Vehicle& v) {   // cAudioManager::AddRoofSparkSfx
    if (roofSparkFrames_ > 0) return;
    const int ev = Rand32NonCritical(0x64) > 0x32 ? 0x95 : 0x94;
    roofSparkFrames_ = (int8_t)(Rand32NonCritical(0x14) + 6);
    if (!ok()) return;
    Entity& e = ents_[v.uid];
    for (int k = 0; k < 3; ++k) e.pos[k] = v.pos[k];
    addEvent(e, ev, 0x28, 0x12C, -1);
}

void Sound::burstTyre(const Vehicle& v) {   // cWheeledVehicle::BurstTyre
    if (!ok()) return;
    Entity& e = ents_[v.uid];
    for (int k = 0; k < 3; ++k) e.pos[k] = v.pos[k];
    addEvent(e, 0x5B, 0x7F, 0xC8, -1);
}

void Sound::respray(const Vehicle& v) {   // cVehicle::Respray
    if (!ok()) return;
    Entity& e = ents_[v.uid];
    for (int k = 0; k < 3; ++k) e.pos[k] = v.pos[k];
    addEvent(e, 0x66, 0x7F, 0x7D0, -1);
}

void Sound::startBurnout(const Vehicle& v) {   // cAudioManager::StartBurnout
    if (ok()) addEvent(ents_[v.uid], 0x93, 0x50, 0x12C, -1);
}

// cAudioManager::GetHornSfx: gGears[cSoundEvents::GetCarType(id)] (info +0x8C) +2
void Sound::alarmHorn(Game& g, const Vehicle& v, int event) {
    if (!ok() || v.infoId < 0 || v.infoId >= (int)g.vehicleInfos.size()) return;
    const GearSound& gs = tables_.gears[std::min<int>(g.vehicleInfos[v.infoId].raw[0x8C], 19)];
    Entity& e = ents_[v.uid];
    for (int k = 0; k < 3; ++k) e.pos[k] = v.pos[k];
    addEvent(e, event, 0x7F, 0x12C, gs.horn2);
}

void Sound::processHorns(Game& g) {   // cHorn::Process
    for (HornChannel& h : horns_) {
        if (h.step == -1) continue;
        const Vehicle* car = nullptr;
        for (const Vehicle& c : g.cars) if (c.uid == h.uid) { car = &c; break; }
        if (!car || car->infoId < 0 || car->infoId >= (int)g.vehicleInfos.size()) {
            h.step = -1; h.phase = 0; h.uid = 0;
            continue;
        }
        const GearSound& gs = tables_.gears[std::min<int>(g.vehicleInfos[car->infoId].raw[0x8C], 19)];
        Entity& e = ents_[h.uid];
        for (int k = 0; k < 3; ++k) e.pos[k] = car->pos[k];
        if (h.phase == 0) {
            const auto& step = tables_.hornPatterns[h.pattern % 5][h.step];
            h.beep = step.on != 0;
            h.frames = step.frames;
            if (h.beep) addEvent(e, 0x46, 0x32, 1000, gs.horn2);
            else addEvent(e, 0x47, 0x32, 1000, gs.horn);
            h.phase = 1;
        } else if (--h.frames == 0) {   // the step is over: the next one, unless the pattern ends
            ++h.step;
            if (h.step > 3 || tables_.hornPatterns[h.pattern % 5][h.step].on == 2) { h.step = -1; h.uid = 0; }
            h.phase = 0;
        } else if (!h.beep) {   // a blast keeps its loop going, fading over its last three frames
            addEvent(e, 0x47, h.frames <= 3 ? tables_.hornFade[h.frames] : 0x32, 1000, gs.horn);
        }
    }
}

void Sound::update(Game& g) {
    if (!ok()) return;
    updatePedComments(g);
    ++ticks_;
    if (bulletHitFrames_) --bulletHitFrames_;   // the per-frame countdowns of cAudioManager::DoProcess
    if (thrownBackFrames_) --thrownBackFrames_;
    if (roofSparkFrames_ > 0) --roofSparkFrames_;
    for(auto it=water_.begin();it!=water_.end();) {
        if(!it->second.seen) { stopSlots(it->second); it=water_.erase(it); continue; }
        processEntity(g,it->second,false);
        it->second.seen=false; ++it;
    }
    const uint32_t uid = g.playerCar >= 0 && g.playerCar < (int)g.cars.size() ? g.cars[g.playerCar].uid : 0;
    if (playerUid_ && uid != playerUid_) {
        auto it = ents_.find(playerUid_);
        if (it != ents_.end()) stopLoops(it->second);
        playerUid_ = 0;
    }
    if (skidTimer_ > 0) --skidTimer_;   // cSoundEvents::Process
    if (skidCount_ > 0) --skidCount_;
    playerPed(g);
    processEntity(g, ped_, false);
    for (Entity& e : script_) processEntity(g, e, false);
    for (auto it = people_.begin(); it != people_.end();) {   // peds' one-off sounds (fight grunts)
        processEntity(g, it->second, false);
        bool busy = false;
        for (const Slot& s : it->second.s) busy |= s.event != 0x9C;
        it = busy ? std::next(it) : people_.erase(it);
    }
    for (auto& [uid, e] : ents_) e.seen = false;
    processHorns(g);   // cAudioManager::DoProcess -> cHorn::Process
    for (int i = 0; i < (int)g.cars.size(); ++i) {
        Vehicle& v = g.cars[i];
        Entity& e = ents_[v.uid];
        e.seen = true;
        for (int k = 0; k < 3; ++k) e.pos[k] = v.pos[k];
        if (i == g.playerCar) playerCar(g, v, e);
        else carEngine(g, v, e);
        processEntity(g, e, false);
    }
    for (auto it = ents_.begin(); it != ents_.end();) {   // entities that went away
        if (it->second.seen) { ++it; continue; }
        for (Slot& s : it->second.s)
            if (s.voice) Audio_SfxStop(s.voice);
        it = ents_.erase(it);
    }
}
