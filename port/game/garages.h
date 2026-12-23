// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The city's physical garages: garages.dat has {i32 xyz, i16 heading, u16 door model} records. Front areas are
// centred on the records; inside areas are shifted along their headings. The two must not be confused when
// selecting or binding a garage. Process positions a linked door before advancing its animation, and separately
// changes collision flags. See garages-port.md for the disassembly inventory and native streaming boundaries.
#pragma once
#include "world/collision.h"
#include <cstdint>
#include <functional>
#include <string>
#include <map>
#include <vector>

class Game;

class Garages {
public:
    enum State { kOpen = 0, kClosing = 1, kShut = 2, kOpening = 3 };   // cGarage +0x10
    bool load(const std::string& dataDir);    // cGarageManager::Init, and cGarageManager::Reset (clear + reload garages.dat)
    bool load(const std::vector<uint8_t>& bytes);
    bool loadTables(const std::vector<uint8_t>& bytes);
    int count() const { return (int)garages_.size(); }
    int16_t heading(int i) const { return i >= 0 && i < count() ? garages_[i].heading : 0; }   // cGarage::GetHeading (+0x34)
    void process();                           // cGarage::Process, each garage once a frame
    void process(Game& game);                 // bind streamed door props, sound, move and update collision
    int closest(const int32_t pos[3]) const;  // cGarageManager::GetGarageClosestToPoint, -1 if there are none
    void open(int i);                         // cGarage::Open
    void close(int i);                        // cGarage::Close
    void whenOpen(int i, std::function<void()> fn);   // cGarage::WhenOpen
    State state(int i) const { return i >= 0 && i < count() ? garages_[i].state : kShut; }
    // A kind-1 world prop: the garage it is the door of (-1 if none) and where cGarage::Process puts it
    int doorOf(const Collision::Prop& p) const;
    int32_t doorZ(int i) const;
    bool doorCollides(int i) const { return i >= 0 && i < count() && garages_[i].bound && garages_[i].collidable; }
    bool controls(int i, const Collision::Prop& prop) const;
    void position(int i, int32_t out[3]) const;
    void insidePosition(int i, int32_t out[3]) const;
    void frontArea(int i, int32_t centre[3], int32_t half[3]) const;    // cGarage +0x18
    void insideArea(int i, int32_t centre[3], int32_t half[3]) const;   // cGarage +0x20
    void playOpenClose(int i, bool open) const;   // Garage::PlayOpenSfx, Garage::PlayCloseSfx
    void draw(Game& game, int i) const;

private:
    struct Garage {
        int32_t pos[3];
        int16_t heading;
        uint16_t doorProp;    // +0x32
        int16_t baseZ;        // +0x36: the z in whole units
        int16_t height = 0;   // +0x30
        State state = kShut;
        struct Area { int32_t centre[3], half[3]; } front{}, inside{};
        bool collidable = false, bound = false;
        uint64_t doorKey = 0;
        Collision::Prop door{};
        int32_t shownZ = 0;
        std::function<void()> whenOpen;
    };
    std::vector<Garage> garages_;
    std::map<uint64_t,int> knownDoors_;
    int runtimeCount_ = 0;
    Collision* collision_ = nullptr;
    int32_t boxSize_[2]{}, boxOffset_[2]{};
    bool tablesLoaded_ = false;
    friend struct GarageTestAccess;
};
