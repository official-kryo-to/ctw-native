// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "garages.h"
#include "game.h"
#include "sound.h"
#include "os/gamefs.h"
#include "os/datafile.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>

namespace {
int32_t fastsin(int a) { return (int32_t)(sinf((float)a * 9.587378e-05f) * 4096.f); }
int32_t add(int32_t a, int32_t b) { return (int32_t)((uint32_t)a+(uint32_t)b); }
int32_t sub(int32_t a, int32_t b) { return (int32_t)((uint32_t)a-(uint32_t)b); }
int32_t abs32(int32_t a) { return a < 0 ? sub(0,a) : a; }
constexpr uint32_t kDoorOwner = 0x20000;
}

bool Garages::load(const std::string& dataDir) {
    // Re-callable: clears the list then re-reads garages.dat, exactly cGarageManager::Reset (zero the count, then
    // the same AddOne-per-record loop Init uses). A reload returns every door to its freshly-added shut state.
    garages_.clear();
    GameFs fs;
    std::vector<uint8_t> d;
    if (!fs.open(dataDir) || !fs.read("garages.dat", d) || !load(d)) return false;
    if (!Data_ReadAll(dataDir+"/garage_tables.bin",d) || !loadTables(d)) {
        std::fprintf(stderr,"garage_tables.bin missing or invalid: garage collision requires setup extraction\n");
    }
    return true;
}

bool Garages::loadTables(const std::vector<uint8_t>& bytes) {
    if (bytes.size() != 456 || std::memcmp(bytes.data(),"CTWGAR01",8)) return false;
    std::memcpy(boxSize_,bytes.data()+8,8);
    std::memcpy(boxOffset_,bytes.data()+16,8);
    tablesLoaded_ = true;
    return true;
}

bool Garages::load(const std::vector<uint8_t>& d) {
    if (d.size()%16) return false;
    garages_.clear(); knownDoors_.clear();
    for (size_t o = 0; o + 16 <= d.size(); o += 16) {   // cGarageManager::AddOne
        Garage g;
        std::memcpy(g.pos, &d[o], 12);
        std::memcpy(&g.heading, &d[o + 12], 2);
        std::memcpy(&g.doorProp, &d[o + 14], 2);
        g.baseZ = (int16_t)((uint32_t)g.pos[2] >> 12);
        const int32_t s = fastsin(g.heading), c = fastsin(g.heading + 0x4000);
        const int32_t sx = (int32_t)(((int64_t)s * 0x999900000LL) >> 32);
        const int32_t cy = (int32_t)(((int64_t)c * 0x999900000LL) >> 32);
        // Manager +8 is the first cGarage. Its +18 area is at the record position; +20 is the shifted inside area.
        std::copy(g.pos,g.pos+3,g.front.centre);
        g.front.half[0] = abs32(add(c*12,s*20)) >> 1;
        g.front.half[1] = abs32(sub(c*20,s*12)) >> 1;
        const int64_t dx = (int64_t)cy*0x1800 + (int64_t)sx*0x1000;
        const int64_t dy = (int64_t)-sx*0x1800 + (int64_t)cy*0x1000;
        g.inside.half[0] = (int32_t)((uint64_t)(dx<0?-dx:dx) >> 12) >> 1;
        g.inside.half[1] = (int32_t)((uint64_t)(dy<0?-dy:dy) >> 12) >> 1;
        g.inside.half[2] = 0x800;
        g.inside.centre[0] = add(g.pos[0],sx >> 1);
        g.inside.centre[1] = add(g.pos[1],cy >> 1);
        g.inside.centre[2] = add(g.pos[2],0x1000);
        g.shownZ = (int16_t)((uint16_t)g.baseZ << 12);
        garages_.push_back(std::move(g));
    }
    return true;
}

int Garages::closest(const int32_t p[3]) const {
    int best = -1;
    int32_t bestDist = 0x7A120000;
    for (int i = 0; i < count(); ++i) {
        const Garage& g = garages_[i];
        const int64_t dx = sub(g.front.centre[0],p[0]), dy = sub(g.front.centre[1],p[1]), dz = sub(g.front.centre[2],p[2]);
        const uint64_t square = (uint64_t)(dx*dx)+(uint64_t)(dy*dy)+(uint64_t)(dz*dz);
        const int32_t d = (int32_t)(uint32_t)std::sqrt((double)square);
        if (d < bestDist) { best = i; bestDist = d; }
    }
    return best < 0 && count() ? 0 : best;
}

void Garages::open(int i) {
    if (i >= 0 && i < count()) {
        garages_[i].state = kOpening;
        if (garages_[i].bound) {
            garages_[i].collidable = false;
            if (collision_) collision_->removeRuntimeShapes(kDoorOwner+i);
        }
    }
}

void Garages::close(int i) {
    if (i >= 0 && i < count()) garages_[i].state = kClosing;
}

void Garages::whenOpen(int i, std::function<void()> fn) {
    if (i >= 0 && i < count()) garages_[i].whenOpen = std::move(fn);
}

void Garages::process() {
    for (Garage& g : garages_) {
        if (g.bound) {
            g.shownZ = (int16_t)((uint16_t)g.height + ((uint16_t)g.baseZ << 12));
            g.collidable = g.state != kOpen;
        }
        if (g.state == kOpening) {
            const int16_t h = g.height;
            if (h < 0x3000) {
                g.height = (int16_t)(h + 0x333);
                if (h < 0x2CCD) continue;
            }
            if (auto fn = g.whenOpen) fn(); // the original callback handle remains installed for a later Open
            g.state = kOpen;
            g.height = 0x3000;
        } else if (g.state == kClosing) {
            if (g.height >= 1) {
                const uint32_t lowered = (uint32_t)(uint16_t)g.height - 0x333u;
                g.height = (int16_t)lowered;
                if (lowered > 0) continue; // unsigned HI includes an underflow, which stops on the following tick
            }
            g.state = kShut;
            g.height = 0;
            if (g.bound) g.collidable = true;
        }
    }
}

int Garages::doorOf(const Collision::Prop& p) const {
    if (p.kind != 1) return -1;
    for (int i = 0; i < count(); ++i) {
        const Garage& g = garages_[i];
        if (g.doorProp != p.prop) continue;
        if (sub(add(p.x,p.y),add(g.front.centre[0],g.front.centre[1])) <= 0xFFF) return i;
    }
    return -1;
}

int32_t Garages::doorZ(int i) const { return garages_[i].shownZ; }

bool Garages::controls(int i, const Collision::Prop& p) const {
    if (i < 0 || i >= count()) return false;
    const Garage& g = garages_[i];
    return g.bound && p.prop == g.door.prop && p.kind == g.door.kind && p.heading == g.door.heading &&
           p.x == g.door.x && p.y == g.door.y && p.z == g.door.z;
}

void Garages::position(int i, int32_t out[3]) const {
    for (int k = 0; k < 3; ++k) out[k] = garages_[i].pos[k];
}

void Garages::insidePosition(int i, int32_t out[3]) const {
    std::copy(garages_[i].inside.centre,garages_[i].inside.centre+3,out);
}

void Garages::frontArea(int i, int32_t centre[3], int32_t half[3]) const {
    std::copy(garages_[i].front.centre,garages_[i].front.centre+3,centre);
    std::copy(garages_[i].front.half,garages_[i].front.half+3,half);
}

void Garages::insideArea(int i, int32_t centre[3], int32_t half[3]) const {
    std::copy(garages_[i].inside.centre,garages_[i].inside.centre+3,centre);
    std::copy(garages_[i].inside.half,garages_[i].inside.half+3,half);
}

// cAudioManager::PlayGarageOpenClose: from the door; a garage with no door in the world is silent
void Garages::playOpenClose(int i, bool open) const {
    const Garage& g = garages_[i];
    if (!g.bound) return;
    const int32_t at[3] = {g.door.x,g.door.y,g.shownZ};
    TheSound().objectEvent(0x47000000u+(uint32_t)i,at,open ? 0x59 : 0x5A,0x7F,0x5DC);
}

void Garages::draw(Game& game, int i) const {
    const Garage& g = garages_[i];
    const Model* model = game.props.model(g.door.prop);
    if (!model) return;
    const float s = fastsin(g.door.heading)/4096.f, c = fastsin((int)g.door.heading+0x4000)/4096.f;
    const float matrix[16] = {c,-s,0,0,s,c,0,0,0,0,1,0,g.door.x/4096.f,g.door.y/4096.f,g.shownZ/4096.f,1};
    PropLibrary::drawModel(*model,matrix);
}

void Garages::process(Game& game) {
    if (!tablesLoaded_) {
        // Not ported without extraction: SpawnProp's garage-specific box/offset (never substitute model geometry).
        process();
        return;
    }
    collision_ = &game.collision;
    std::set<uint64_t> seen;
    game.collision.visitLoadedProps([&](int cx,int cy,int index,const Collision::Prop& p) {
        const int id = p.state ? -1 : doorOf(p);
        if (id < 0) return;
        const uint64_t key = (uint64_t)(cx*100+cy) << 32 | (uint32_t)index;
        seen.insert(key);
        if (knownDoors_.emplace(key,id).second) {
            Garage& g = garages_[id];
            g.bound = true; g.doorKey = key; g.door = p; g.shownZ = p.z; g.collidable = false;
        }
        // The streamed placement's static shapes are replaced by this infinite-mass movable door's runtime shapes.
        game.collision.setPropSolid(cx,cy,index,false);
    });
    for (auto it=knownDoors_.begin();it!=knownDoors_.end();) {
        if (seen.count(it->first)) { ++it; continue; }
        Garage& g = garages_[it->second];
        if (g.doorKey == it->first) g.bound = false;
        it = knownDoors_.erase(it);
    }
    for (const Garage& g : garages_) if (g.bound && (g.state == kOpening || g.state == kClosing)) {
        const int32_t at[3] = {g.door.x,g.door.y,(int16_t)((uint16_t)g.height+((uint16_t)g.baseZ<<12))};
        TheSound().objectEvent(0x47000000u+(uint32_t)(&g-garages_.data()),at,0x58,0x7F,0x5DC);
    }
    process();
    for (int i=0;i<std::max(count(),runtimeCount_);++i) game.collision.removeRuntimeShapes(kDoorOwner+i);
    runtimeCount_ = count();
    for (int i=0;i<count();++i) {
        const Garage& g = garages_[i];
        if (!g.bound || !g.collidable) continue;
        Collision::RuntimeShapes shapes;
        const int32_t s = fastsin(g.door.heading), c = fastsin((int)g.door.heading+0x4000);
        // SpawnProp overrides the model with SetCollisionPrimitiveBox(x,y,0x5000), offset (0,rawY,rawZ).
        // Its matrix offset products shift separately; the collision backend's box angle has the opposite sign.
        const int32_t x = add(g.door.x,(int32_t)(((int64_t)boxOffset_[0]*s)>>12));
        const int32_t y = add(g.door.y,(int32_t)(((int64_t)boxOffset_[0]*c)>>12));
        int32_t hy = boxSize_[1] >> 1;
        if (hy < 0) hy &= 0xFFFF;
        shapes.boxes.push_back({x,y,add(g.shownZ,boxOffset_[1]),boxSize_[0]>>1,hy,0x2800,(int16_t)-g.door.heading,0});
        game.collision.setRuntimeShapes(kDoorOwner+i,std::move(shapes));
    }
}
