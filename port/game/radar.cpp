// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "radar.h"
#include "fixedmath.h"
#include <algorithm>
#include <cmath>
#include <cstring>

bool RadarMap::load(const std::vector<uint8_t>& data) {
    tiles_.clear();
    originX_ = originY_ = columns_ = rows_ = 0;
    defaultTexture_ = -1;
    if (data.size() < 14) return false;
    uint16_t header[7];
    std::memcpy(header, data.data(), sizeof header);
    const size_t count = (size_t)header[2] * header[3];
    if (!count || count > (data.size() - 14) / sizeof(uint16_t)) return false;
    originX_ = header[0]; originY_ = header[1];
    columns_ = header[2]; rows_ = header[3];
    defaultTexture_ = header[6] == 0xffff ? -1 : header[6];
    tiles_.resize(count);
    std::memcpy(tiles_.data(), data.data() + 14, count * sizeof(uint16_t));
    return true;
}

int RadarMap::texture(int column, int row) const {
    if (column < 0 || row < 0 || column >= columns_ || row >= rows_) return -1;
    const uint16_t id = tiles_[(size_t)row * columns_ + column];
    return id == 0xffff ? -1 : id;
}

void RadarMap::worldToMap(const int32_t pos[3], float& x, float& y) {
    // cRadar::RenderRadar / WorldPosToRadarOffset: the map's 0x666 Q12 scale and world origin.
    x = (float)((((int64_t)pos[0] + 3540LL * 4096) * 0x666) >> 24);
    y = (float)(((2520LL * 4096 - (int64_t)pos[1]) * 0x666) >> 24);
}

RadarProjection::RadarProjection(uint16_t cameraYaw) {
    // cHudApp::Process calls cRadar::Rotate with the negative active camera yaw.
    const int angle = (int16_t)(uint16_t)(0u - cameraYaw);
    sine_ = (int32_t)(std::sin(angle * 9.587378e-05f) * 4096.f);
    cosine_ = (int32_t)(std::sin((angle + 0x4000) * 9.587378e-05f) * 4096.f);
}

void RadarProjection::mapOffset(float dx, float dy, float& x, float& y) const {
    x = (dx * cosine_ - dy * sine_) / 4096.f;
    y = (dx * sine_ + dy * cosine_) / 4096.f;
}

void RadarProjection::worldOffset(const int32_t pos[3], const int32_t focus[3],
                                  float& x, float& y, float radius) const {
    // cRadar::GetRadarSpaceFromWorldSpace, the normal-radar branch (eRadarMode 0/3 at 0x848044): the focus-relative
    // offset scaled by 0x666, rotated by the cRadar::Rotate matrix, and clamped to RADAR_GRAPHIC_RADIUS. It keeps the
    // Q12 marker fraction, unlike the tile origin's integer pixels. The fullscreen/PDA-map branches (modes 1/2) and
    // the routine's exact IsAPhone/Normalise fixed-point pre-clamp are the pdamap path, not ported here; a nonzero
    // radius clamps by circular distance exactly as the original's dist^2 > R^2 test (strictly outside is rescaled).
    const int64_t dx = (((int64_t)pos[0] - focus[0]) * 0x666) >> 12;
    const int64_t dy = -((((int64_t)pos[1] - focus[1]) * 0x666) >> 12);
    x = (float)((dx * cosine_ - dy * sine_) >> 12) / 4096.f;
    y = (float)((dx * sine_ + dy * cosine_) >> 12) / 4096.f;
    const float length = std::hypot(x, y);
    if (radius > 0.f && length > radius) {
        x *= radius / length;
        y *= radius / length;
    }
}

void RadarFlash::setStyle(int style, int period) {
    requested_ = (uint8_t)style;
    requestedPeriod_ = (uint8_t)period;
    if (style == 6) colour_ = 0;
}

void RadarFlash::process() {
    // (the original also reloads the blips' palette whenever the colour changes; the event that starting
    // style 1 sends the player's script listener is GameplayHud's)
    auto change = [&](uint8_t style) { style_ = style; period_ = requestedPeriod_; countdown_ = (int8_t)requestedPeriod_; };
    switch (style_) {
    case 0:
        if (colour_) colour_ = 0, countdown_ = 0;
        if (requested_) change(requested_);
        return;
    case 1:
        if (colour_ != 1) colour_ = 1, countdown_ = 0;
        if (requested_ != 1) change(requested_);
        return;
    case 2:   // grey while it counts down, then back to normal
        if (countdown_ > 0) { --countdown_; colour_ = 3; return; }
        if (requested_ == 2) { requested_ = 0; change(0); }
        else change(requested_);
        return;
    case 3: case 4: case 5: case 6:
        if (countdown_ > 0) { --countdown_; return; }
        if (requested_ != style_) { change(requested_); return; }
        if (style_ == 6) {   // four quick grey flashes, then a two second pause
            const uint32_t next = pulses_ + 1;
            colour_ = colour_ != 3 ? 3 : 0;
            pulses_ = next < 4 ? next : 0;
            countdown_ = next < 4 ? 5 : 0x3C;
            return;
        }
        countdown_ = (int8_t)period_;
        if (style_ == 3) colour_ = colour_ != 1 ? 1 : 0;
        else if (style_ == 4) colour_ = colour_ != 3 ? 3 : 0;
        else colour_ = colour_ == 1 ? 2 : 1;
        return;
    default:
        return;
    }
}

void RadarFlash::stepTint() {
    static const int targets[4][3] = {{255, 255, 255}, {0, 0, 0xC0}, {255, 0, 0}, {0x80, 0x80, 0x80}};
    const int* target = targets[colour_ <= 3 ? colour_ : 0];
    for (int k = 0; k < 3; ++k)
        rgb_[k] = rgb_[k] < target[k] ? std::min(rgb_[k] + 0x3F, target[k]) : std::max(rgb_[k] - 0x3F, target[k]);
}

bool RadarProjection::radarSpace(const int32_t pos[3], const int32_t focus[3], int32_t out[2]) const {
    const int32_t u = (int32_t)(((int64_t)(int32_t)(pos[0] - focus[0]) * 0x66600000) >> 32);
    const int32_t v = -(int32_t)(uint32_t)((uint64_t)((int64_t)(int32_t)(pos[1] - focus[1]) * 0x666) >> 12);
    out[0] = (int32_t)(uint32_t)((uint64_t)((int64_t)u * cosine_ + (int64_t)v * -sine_) >> 12);
    out[1] = (int32_t)(uint32_t)((uint64_t)((int64_t)u * sine_ + (int64_t)v * cosine_) >> 12);
    return (int64_t)out[0] * out[0] + (int64_t)out[1] * out[1] <= (int64_t)(75 * 75) << 24;
}

void RadarProjection::screenSpace(int32_t r[2]) {
    r[0] += (kLeft + kSize / 2) << 12;
    r[1] += (kSize / 2 + kTop) << 12;
}


int RadarProjection::radarLeft(int screenWidth, int screenHeight) {
    const uint32_t divisor = screenHeight ? (uint32_t)screenHeight : 1u;
    const int32_t wide = (int32_t)(((uint32_t)screenWidth * 3u << 8) / divisor);
    const int32_t over = wide - 0x400;
    return 70 - ((over < 0 ? wide - 0x3FF : over) >> 1);
}

void RadarProjection::screenSpace(int32_t r[2], int left) {
    r[0] = (int32_t)((uint32_t)r[0] + ((uint32_t)(left + kSize / 2) << 12));
    r[1] = (int32_t)((uint32_t)r[1] + ((uint32_t)(kSize / 2 + kTop) << 12));
}

bool RadarProjection::blipSpace(const int32_t pos[3], const int32_t focus[3], bool longRange, int32_t out[2]) const {
    constexpr int32_t radius = kSize / 2;   // RADAR_GRAPHIC_RADIUS, set by RenderRadar from the phone's 150
    const int32_t u = (int32_t)(((int64_t)(int32_t)(pos[0] - focus[0]) * 0x66600000) >> 32);
    const int32_t v = -(int32_t)(uint32_t)((uint64_t)((int64_t)(int32_t)(pos[1] - focus[1]) * 0x666) >> 12);
    out[0] = (int32_t)(uint32_t)((uint64_t)((int64_t)u * cosine_ + (int64_t)v * -sine_) >> 12);
    out[1] = (int32_t)(uint32_t)((uint64_t)((int64_t)u * sine_ + (int64_t)v * cosine_) >> 12);
    const int64_t squared = (int64_t)out[0] * out[0] + (int64_t)out[1] * out[1];
    const int32_t area = radius * radius;
    if (!longRange) return squared <= (int64_t)((uint64_t)(uint32_t)area << 24);
    const int64_t cap = (int64_t)((uint64_t)(uint32_t)(area + 1) << 24);
    if ((int32_t)(uint32_t)((uint64_t)std::min(squared, cap) >> 12) <= (int32_t)((uint32_t)area << 12)) return true;
    Normalise2(out);
    out[0] = (int32_t)(uint32_t)((uint64_t)((int64_t)out[0] * (int32_t)((uint32_t)radius << 12)) >> 12);
    out[1] = (int32_t)(uint32_t)((uint64_t)((int64_t)out[1] * (int32_t)((uint32_t)radius << 12)) >> 12);
    return true;
}

bool RadarProjection::topScreenPosition(bool sniper, int16_t fov, const int32_t size[2], int32_t io[2], bool clamp) {
    int32_t width = 0x400000, height = 0x300000;   // 1024 x 768 in Q12
    int32_t x, y;
    if (!sniper) {
        x = (int32_t)((uint32_t)((uint64_t)((int64_t)io[0] * 0x118000) >> 12) + 0x200000u);
        y = (int32_t)((uint32_t)((uint64_t)((int64_t)io[1] * 0x118000) >> 12) + 0x180000u);
    } else {   // the scope's: 256 x 192, scaled by the fov
        const int32_t w = (int32_t)((uint32_t)(int32_t)fov << 12) - 0xE39000;
        const int64_t hi = (int64_t)(((__int128)((int64_t)((uint64_t)(uint32_t)w << 32)) *
                                      (__int128)0x4804804804804805LL) >> 64);
        const int64_t q = (hi >> 21) + (int64_t)((uint64_t)hi >> 63);
        const int32_t low = (int32_t)(uint32_t)((uint64_t)q >> 20);
        const int32_t s = (int32_t)(0x1000u - (uint32_t)low);
        const int32_t scale = (int32_t)((uint32_t)((int64_t)s * 0x32 + 0x5A000));
        x = (int32_t)((uint32_t)((uint64_t)((int64_t)scale * io[0]) >> 12) + 0x80000u);
        y = (int32_t)((uint32_t)((uint64_t)((int64_t)scale * io[1]) >> 12) + 0x60000u);
        width = 0x100000;
        height = 0xC0000;
    }
    if (clamp) {
        const int32_t halfW = size[0] >> 1, halfH = size[1] >> 1;
        const int32_t right = std::min(width - halfW, x);
        io[0] = x < halfW ? halfW : right;
        const int32_t bottom = std::min(height - halfH, y);
        io[1] = y < halfH ? halfH : bottom;
        return true;
    }
    io[0] = x;
    io[1] = y;
    if (!sniper) return (uint32_t)((x >> 12) + 0x200) <= 0x400u && (uint32_t)((y >> 12) + 0x180) < 0x301u;
    // (CMN w, #0x101 carrying: w from -0x101 to -1)
    return (uint32_t)((x >> 12) - 0x81) >= 0xFFFFFEFFu && (uint32_t)((y >> 12) + 0x60) < 0xC1u;
}

bool RadarProjection::topScreenSpace(const int32_t pos[3], const int32_t reference[2], bool cameraCanSee,
                                     bool sniper, int16_t fov, const int32_t size[2], bool clamp,
                                     int32_t out[2]) const {
    if (cameraCanSee) return false;
    const int32_t dx = (int32_t)((uint32_t)pos[0] - (uint32_t)reference[0]);
    const int32_t dy = (int32_t)((uint32_t)reference[1] - (uint32_t)pos[1]);
    out[0] = (int32_t)(uint32_t)((uint64_t)((int64_t)cosine_ * dx + (int64_t)-sine_ * dy) >> 12);
    out[1] = (int32_t)(uint32_t)((uint64_t)((int64_t)sine_ * dx + (int64_t)cosine_ * dy) >> 12);
    const int32_t a = out[0] < 0 ? (int32_t)(0u - (uint32_t)out[0]) : out[0];
    const int32_t b = out[1] < 0 ? (int32_t)(0u - (uint32_t)out[1]) : out[1];
    if ((int32_t)((uint32_t)a + (uint32_t)b) < 0xCD) return false;
    Normalise2(out);
    return topScreenPosition(sniper, fov, size, out, clamp);
}
