// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Time of day / weather colours (cTimeCycle, timecycle.dat in ROM.WAD).
//
// timecycle.dat: 8 weathers x 38 tables x 24 hourly i32 values (20.12 fixed point, -1.0 = "fill in"): 29184 bytes.
// cCycleElement::Init stores each hour as a byte and linearly fills the missing hours around the clock (angle
// tables wrap at 256). cTimeCycle::InitInterpolators then blends hour h (current weather) into hour h+1 (next
// weather) by the minute fraction; with the extra colours on (lightning) it holds one hour of one weather. Value v[i] is what the game keeps at cTimeCycle + i*8:
//   v0-2   sun light colour (ColourLightning(0))      v3,v4  sun angles (1/256 turn, x256)
//   v13-15 ambient (Colour(0xD) -> MaterialAmbient)  v22-24 water colour (Colour(0x16))
//   v25    shadow alpha                              v29-31 clear/sky colour (/65535)
// Colours are 0..31 per channel in the file, x0x800 here, and Colour() returns min(v >> 8, 0xFE) per channel.
#pragma once
#include <cstdint>
#include <vector>

class TimeCycle {
public:
    bool load(const std::vector<uint8_t>& dat);
    // cTimeCycle::ForceWeather(w, true): both the current weather and the one it changes to
    void setWeather(int w) { weather_ = next_ = w & 7; }
    void setWeathers(int current, int next) { weather_ = current & 7; next_ = next & 7; }
    int weather() const { return weather_; }
    int nextWeather() const { return next_; }
    // SetExtraColours / ClearExtraColours: evaluate hour `time >> 12` of weather 7 (no blending) instead of the clock
    void setExtraColours(bool on, uint32_t time = 0);
    bool extraColours() const { return extra_; }
    int32_t brightness = 4096;                        // +0x130: lightning brightens ColourLightning, 4096 = none
    void setTime(uint32_t hours20_12) { time_ = hours20_12 % (24u << 12); }
    int32_t day = 0;   // +0x1DB8 (eDay, 0..6): ProcessEndOfDay moves it on at midnight, SetDay
    uint32_t time() const { return time_; }
    void advanceFrames(int frames);                   // running clock and its per-frame interpolator increments
    void evaluate();                                  // recompute v[] for the current time
    uint32_t colour(int i) const;                     // cTimeCycle::Colour: 0xAABBGGRR, alpha 0xFF
    uint32_t colourLightning(int i) const;            // ColourLightning: Colour() moved towards white by brightness
    void sunDirection(float out[3]) const;            // vecMainLightDirection (points towards the sun)
    void skyColour(float out[3]) const;               // glClearColor from cRenderer
    float value(int i) const { return v_[i]; }
    bool ok() const { return ok_; }
private:
    uint8_t tab_[8][38][24] = {};
    float v_[38] = {};
    float rate_[38] = {}; // the second float of each original eight-byte interpolator
    int weather_ = 0, next_ = 0;
    int savedWeather_ = 0, savedNext_ = 0; // +0x1DD0/+0x1DD4: shared by interiors and lightning
    bool extra_ = false;
    uint32_t extraTime_ = 0;
    uint32_t time_ = 12u << 12;
    bool ok_ = false;
};
