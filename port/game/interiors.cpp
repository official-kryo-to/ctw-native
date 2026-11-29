// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "interiors.h"
#include "game.h"
#include "os/datafile.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr uint32_t kDoorOwner = 0x10000;
constexpr int kDoorBlip = 0x7100;
int32_t add(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
int32_t sub(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
int32_t absolute(int32_t a) { return a < 0 ? sub(0, a) : a; }
int32_t sine(int a) { return (int32_t)(sinf((float)a * 9.587378e-05f) * 4096.f); }
}

bool InteriorTables::load(const std::vector<uint8_t>& bytes) {
    loaded = bytes.size() == 80 && std::memcmp(bytes.data(), "CTWINT01", 8) == 0;
    if (loaded) std::memcpy(pairs, bytes.data() + 8, sizeof pairs);
    return loaded;
}

bool InteriorTables::load(const std::string& dataDir) {
    std::vector<uint8_t> bytes;
    return Data_ReadAll(dataDir + "/interior_tables.bin", bytes) && load(bytes);
}

// The rectangular sAreaPrimitive tests ignore z. Fully-in/out contract/expand by two units on both axes.
bool InteriorHandler::Area::contains(const int32_t p[3], int32_t inset) const {
    if (!valid) return false;
    const int32_t dx = sub(p[0], centre[0]), dy = sub(p[1], centre[1]);
    const int32_t x = sub(half[0], inset), y = sub(half[1], inset);
    return dx >= sub(0, x) && dx <= x && dy >= sub(0, y) && dy <= y;
}

void InteriorHandler::offset(int i, const int32_t local[3], int32_t out[3]) const {
    // Entity's matrix products are shifted separately, with 32-bit additions. MakeRotationZ(short) calls
    // fastsin(angle + 0x4000) for cosine, without truncating that sum back to short.
    const int a = (int16_t)((uint32_t)info_.heading[i] * 0xB6);
    const int32_t s = sine(a), c = sine(a + 0x4000);
    auto mul = [](int32_t x, int32_t y) { return (int32_t)(((int64_t)x * y) >> 12); };
    out[0] = add(doors_[i].x, add(mul(local[0], c), mul(local[1], s)));
    out[1] = add(doors_[i].y, add(mul(local[0], -s), mul(local[1], c)));
    out[2] = add(doors_[i].z, local[2]);
}

void InteriorHandler::placeDoor(Game& game, int i) {
    doors_[i].x = info_.position[i][0];
    doors_[i].y = info_.position[i][1];
    doors_[i].z = info_.position[i][2];
    Collision::RuntimeShapes shapes;
    Collision::Prop local = doors_[i];
    local.heading = 0; local.x = local.y = local.z = 0;
    game.props.shapes(local, shapes.boxes, shapes.cyls, shapes.meshes);
    for (auto& b : shapes.boxes) {
        const int32_t at[3] = {b.cx, b.cy, b.cz};
        int32_t world[3]; offset(i, at, world);
        b.cx = world[0]; b.cy = world[1]; b.cz = world[2]; b.angle = doors_[i].heading;
    }
    for (auto& c : shapes.cyls) {
        const int32_t at[3] = {c.x, c.y, c.z};
        int32_t world[3]; offset(i, at, world);
        c.x = world[0]; c.y = world[1]; c.z = world[2];
    }
    for (auto& m : shapes.meshes) {
        for (size_t k = 0; k < m.verts.size(); k += 3) {
            int32_t world[3]; offset(i, &m.verts[k], world);
            std::copy(world, world + 3, &m.verts[k]);
        }
        if (!m.verts.empty()) {
            m.minX = m.maxX = m.verts[0]; m.minY = m.maxY = m.verts[1];
            for (size_t k = 0; k < m.verts.size(); k += 3) {
                m.minX = std::min(m.minX, m.verts[k]); m.maxX = std::max(m.maxX, m.verts[k]);
                m.minY = std::min(m.minY, m.verts[k+1]); m.maxY = std::max(m.maxY, m.verts[k+1]);
            }
        }
        for (auto& t : m.tris) Collision::finishTriangle(t, m.verts);
    }
    game.collision.setRuntimeShapes(kDoorOwner + i, std::move(shapes));
}

// Frozen-door setup. Not ported: shared dynamic-prop pool allocation/exhaustion (the native engine has no such pool).
void InteriorHandler::setupDoors(Game& game, bool on) {
    for (int i = 0; i < info_.count; ++i) {
        if (on) {
            // CreateDynamicProp(player 0), SetPosition(false,false), SetRotation(0,0,heading << 12),
            // SetTargetable(false), SetMass(0), Freeze(true). These props have no active integrator or damage target.
            doors_[i] = {(uint16_t)info_.model[i], 0, (int16_t)-(int16_t)((uint32_t)info_.heading[i] * 0xB6), 0, 0, 0, 0};
            valid_[i] = true;
            placeDoor(game, i);
        } else {
            valid_[i] = false;
            game.collision.removeRuntimeShapes(kDoorOwner + i);
        }
    }
    if (!on) setupDoorMarkers(game, false);
    state_ = 0;
}

// cInteriorHandler::DoSetup
void InteriorHandler::doSetup(Game& game) {
    active_ = true;
    inside_ = false;
    if (info_.locked) return;
    for (int i = 0; i < info_.count; ++i)
        for (int side = 0; side < 2; ++side) {
            Area& area = areas_[side][i];
            const int32_t local[3] = {game.scriptSwaps.tables.pairs[5 + side][0],
                                      game.scriptSwaps.tables.pairs[5 + side][1], 0};
            offset(i, local, area.centre);
            const int32_t size = side ? 0x6333 : 0x5800;
            area.half[0] = area.half[1] = size >> 1;
            area.half[2] = 0x2C00;
            area.centre[2] = add(area.centre[2], area.half[2]);
            area.valid = true;
        }
    setDefaultCallbacks(game);
}

// cInteriorHandler::Init
void InteriorHandler::init(Game& game, int group, const DoorInfo& info) {
    group_ = group;
    info_ = info;
    std::memcpy(base_, info.position, sizeof base_);
    state_ = 0;
    insideState_ = 1;
    setupDoors(game, true);
    doSetup(game);
    // The cleanup callback captures the first door's coordinates now, before AnimateDoors moves them.
    std::copy(info_.position[0], info_.position[0] + 3, cleanupCentre_);
}

// cInteriorHandler::SetupDoorMarkers
void InteriorHandler::setupDoorMarkers(Game& game, bool on) {
    for (int i = 0; i < info_.count; ++i) {
        if (!on) { game.removeBlip(kDoorBlip + i); continue; }
        if (info_.locked || !valid_[i]) continue;
        const int32_t* pair = game.scriptSwaps.tables.pairs[inside_ ? 8 : 7];
        const int32_t local[3] = {pair[0], pair[1], 0};
        int32_t at[3]; offset(i, local, at);
        // SetAngle takes the entity's GetHeading, minus 180 on the inside. addChevron takes the input
        // before CreateChevron's subtraction; palette 7, style 2, sprite scale 1, default radius 2, type 0, range 1.
        const int a = (int16_t)((uint32_t)info_.heading[i] * 0xB6);
        const int heading = -std::clamp((int32_t)(atan2f((float)-sine(a), (float)sine(a + 0x4000)) * 10430.f), -32768, 32767);
        const int h = ((((uint32_t)heading >> 1) & 0x7FFF) * 0x2D03) >> 20;
        game.addChevron(at, 0xFFFFFFFF, kDoorBlip + i, h - (inside_ ? 180 : 0) + 180, 0, 7, 2, 0x2000);
    }
}

// cInteriorHandler::AnimateDoors
void InteriorHandler::animateDoors(Game& game) {
    animatePending_ = false;
    if (state_ == 1 || state_ == 2) {
        const bool opening = state_ == 2;
        for (int i = 0; i < info_.count; ++i) {
            if (!valid_[i]) continue;
            for (int k = 0; k < 3; ++k)
                if (info_.travel[i][k]) info_.position[i][k] = add(info_.position[i][k], opening ? 0x800 : -0x800);
            placeDoor(game, i);
            bool done = true;
            for (int k = 0; k < 3; ++k) {
                const int32_t d = sub(info_.position[i][k], base_[i][k]);
                if (opening ? absolute(d) < info_.travel[i][k] : d != 0) done = false;
            }
            if (done) state_ = opening ? 3 : 0;
        }
        if (opening) setupDoorMarkers(game, false); // even while the opening continues
        else if (state_ == 0) setupDoorMarkers(game, true);
    } else if (state_ == 0) setupDoorMarkers(game, true);
    animatePending_ = (uint32_t)(state_ - 1) <= 1;
}

// cInteriorHandler::SetDefaultCallBacks
void InteriorHandler::setDefaultCallbacks(Game& game) {
    watches_.clear();
    animatePending_ = false;
    vehicleWatch_ = false;
    if (!info_.locked) {
        for (int i = 0; i < info_.count; ++i) {
            if (!areas_[0][i].valid || !areas_[1][i].valid) continue;
            vehicleWatch_ = true;
            hadVehicle_ = game.playerCar >= 0;
            auto watch = [&](int side, int action, Event event) {
                const Area* a = &areas_[side][i];
                const bool was = action == 16 ? !a->contains(game.player.pos, -0x2000)
                                              : a->contains(game.player.pos, action == 4 ? 0x2000 : 0);
                watches_.push_back({a, action, was, event});
            };
            if (inside_) { watch(1, 1, kDoor); watch(1, 16, kDoor); watch(0, 1, kSwap); }
            else { watch(0, 4, kDoor); watch(0, 16, kDoor); watch(1, 1, kSwap); }
        }
    }
    // WhenLeavesVicinityOf uses XY, radius 120. Its centre is the first door's current position.
    std::copy(info_.position[0], info_.position[0] + 3, cleanupCentre_);
    animateDoors(game);
}

// cInteriorHandler::DoorToggle
void InteriorHandler::doorToggle(Game& game) {
    const bool vehicle = game.playerCar >= 0;
    if (!vehicle || state_ != 0) {
        bool inArea = false;
        for (int i = 0; i < info_.count; ++i)
            inArea |= !vehicle && (areas_[1][i].contains(game.player.pos) || areas_[0][i].contains(game.player.pos));
        if (inArea) { if (state_ != 3) state_ = 2; }
        else if (state_ != 0) state_ = 1;
    }
    setDefaultCallbacks(game);
}

// cInteriorHandler::SwapToggle
void InteriorHandler::swapToggle(Game& game) {
    watches_.clear(); animatePending_ = false; vehicleWatch_ = false;
    if (game.playerCar < 0) {
        game.world.swaps().setState(group_, inside_ ? 0 : insideState_);
        game.world.timeCycle().setExtraColours(!inside_, 0x1000);
        game.world.timeCycle().evaluate(); // Set/ClearExtraColours immediately rebuild the interpolators.
        inside_ = !inside_;
        if (group_ == 0) game.world.swaps().setState(11, inside_ ? 1 : 0);
    }
    setDefaultCallbacks(game);
}

// cInteriorHandler::Cleanup
void InteriorHandler::cleanup(Game& game) {
    watches_.clear(); animatePending_ = false; vehicleWatch_ = false;
    if (inside_) {
        game.world.swaps().setState(group_, 0);
        game.world.timeCycle().setExtraColours(false);
        game.world.timeCycle().evaluate();
        inside_ = false;
        if (group_ == 0) game.world.swaps().setState(11, 0);
    }
    for (int i = 0; i < info_.count; ++i) {
        valid_[i] = false;
        game.collision.removeRuntimeShapes(kDoorOwner + i);
        game.removeBlip(kDoorBlip + i);
    }
    state_ = 0;
    for (auto& side : areas_) for (Area& a : side) a.valid = false;
    active_ = false;
}

void InteriorHandler::tick(Game& game) {
    if (!active_) return;
    if (animatePending_) animateDoors(game); // TimerImpl::Wait(1)
    if (vehicleWatch_ && !hadVehicle_ && game.playerCar >= 0) { doorToggle(game); return; }
    hadVehicle_ = game.playerCar >= 0;
    // Area checks are prepended to the original listener and published from its head.
    // Not ported: tick's shared event-list priorities and deferred world/event phases
    // (the native handler still polls its own watches here).
    for (auto it=watches_.rbegin();it!=watches_.rend();++it) {
        Watch& watch = *it;
        const bool now = watch.action == 16 ? !watch.area->contains(game.player.pos, -0x2000)
                                            : watch.area->contains(game.player.pos, watch.action == 4 ? 0x2000 : 0);
        const bool fire = !watch.was && now;
        watch.was = now;
        if (fire) {
            const Event event = watch.event;
            if (event == kDoor) doorToggle(game); else swapToggle(game);
            return; // Stop invalidates the other callbacks registered by this handler.
        }
    }
    const int64_t dx = sub(game.player.pos[0], cleanupCentre_[0]), dy = sub(game.player.pos[1], cleanupCentre_[1]);
    const uint64_t squared = (uint64_t)(dx*dx) + (uint64_t)(dy*dy);
    if ((int64_t)squared > (int64_t)0x78000 * 0x78000) cleanup(game);
}

void InteriorHandler::render(Game& game) const {
    for (int i = 0; i < info_.count; ++i) {
        if (!valid_[i]) continue;
        const Model* model = game.props.model(info_.model[i]);
        if (!model) continue;
        const int a = (int16_t)((uint32_t)info_.heading[i] * 0xB6);
        const float s = sine(a) / 4096.f, c = sine(a + 0x4000) / 4096.f;
        const float matrix[16] = {c,-s,0,0, s,c,0,0, 0,0,1,0,
                                 doors_[i].x/4096.f,doors_[i].y/4096.f,doors_[i].z/4096.f,1};
        PropLibrary::drawModel(*model, matrix);
    }
}
