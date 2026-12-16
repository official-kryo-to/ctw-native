// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "boatcam.h"
#include "physical.h"
#include "world/collision.h"
#include "world/worldrenderer.h"
#include "camerafollow.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

// (the same fastsin and ATan2 the car camera uses)
static int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }
static int16_t atan2q(int32_t y, int32_t x) { return (int16_t)std::clamp((int)(atan2f((float)y, (float)x) * 10430.f), -0x8000, 0x7FFF); }
static inline int32_t mul12(int64_t a, int64_t b) { return (int32_t)((a * b) >> 12); }
static const int32_t kCameraRadius = 0x14CC;   // the slide along buildings
static const int32_t kProbeRadius = 0x199;     // the two probes from the boat

// PutValueIntoRange: move an angle towards [lo, hi] by at most `step`
static void putIntoRange(uint16_t& v, int16_t lo, int16_t hi, int step) {
    int16_t cur = (int16_t)v;
    int16_t dLo = (int16_t)(lo - cur), dHi = (int16_t)(hi - cur);
    int16_t d = 0;
    if (dLo > 0) d = dLo;
    else if (dHi < 0) d = dHi;
    if (d > step) d = (int16_t)step;
    if (d < -step) d = (int16_t)-step;
    v = (uint16_t)(cur + d);
}

void FollowBoatCam::setBehind(const Physical& b) {
    // cFollowBoatCam::cFollowBoatCam: the spring speed +0x128..+0x130 and the swing state +0x134 / +0x13C cleared, the
    // swing rate +0x138 = 0x3C; then SetCameraBehindTarget(false, false, 0): pitch 0xCF90, 28 up, 6 behind the bow.
    vel_[0] = vel_[1] = vel_[2] = 0;
    state_ = 0; rate_ = 0x3C; swing_ = 0;
    pitch_ = 0xCF90;
    pos_[0] = b.pos[0] - b.fwd[0] * 6;
    pos_[1] = b.pos[1] - b.fwd[1] * 6;
    pos_[2] = b.pos[2] + 0x1C000 - b.fwd[2] * 6;
    yaw_ = (uint16_t)-atan2q(pos_[0] - b.pos[0], b.pos[1] - pos_[1]);
    // (cBaseCam's stuck-view count and shake start afresh, as FollowCarCam::setBehind)
    obstruction_.reset();
    shake_.clear();
}

void FollowBoatCam::inherit(const int32_t pos[3], uint16_t yaw, uint16_t pitch, uint32_t blockedFrames) {
    for (int i = 0; i < 3; ++i) { pos_[i] = pos[i]; vel_[i] = 0; }
    yaw_ = yaw; pitch_ = pitch;
    obstruction_.reset(blockedFrames);
    shake_.clear();
}

void FollowBoatCam::update(const Physical& b, Collision* col) {
    // Not ported: the branch for a camera not following the player (GetTargetEntity / IsFollowingPlayer / the yoke's
    // +0xC6 mode 2): the port makes this camera for the player's boat only.
    if (!CameraFollowState::enabled()) return;
    const uint64_t v2 = (uint64_t)((int64_t)b.vel[0] * b.vel[0] + (int64_t)b.vel[1] * b.vel[1] + (int64_t)b.vel[2] * b.vel[2]);
    const int32_t speed = (int32_t)(uint32_t)std::sqrt((double)v2);
    int32_t height, back;
    if (b.hy >= 0x9000) {   // a long hull: the full height and distance
        height = 0x2C000;
        back = -0x6000;
    } else {
        const int32_t perFrame = (int32_t)(((int64_t)speed * 0x8800000) >> 32);
        const int32_t sq = (int32_t)((uint32_t)((uint64_t)((int64_t)perFrame * perFrame) >> 7) & 0xFFFFFFE0u);
        int32_t z = b.pos[2] + 0x7800;
        if (z < 0) z = 0;
        if (z >= 0x3000) z = 0x3000;
        int32_t term = sq - (z << 2);
        if (term <= 0x3000) term = 0x3000;
        back = (int32_t)((uint32_t)term >> 3) - 0x6000;
        height = term + 0x19000 < 0x2C000 ? term + 0x19000 : 0x2C000;
    }
    int32_t offX = mul12(back, b.fwd[0]), offY = mul12(back, b.fwd[1]);
    const int32_t offZ = mul12(back, b.fwd[2]);
    const int32_t fwdSpeed = (int32_t)(((int64_t)b.vel[0] * b.fwd[0] + (int64_t)b.vel[1] * b.fwd[1]) >> 12);
    if (state_ == 1) {   // swinging round to the bow while going astern
        const int16_t a = swing_;
        const uint16_t mag = (uint16_t)(a < 0 ? -a : a);
        if (fwdSpeed > 0x8000 && mag <= 0x38E) state_ = 0;   // ahead again with the swing undone: back to normal
        const int32_t k = (int32_t)(((int64_t)rate_ * speed) >> 12);
        bool positive = a >= 1;
        int32_t s = a;
        if (a == 0) {   // which side the camera is on now
            const int64_t side = (int64_t)b.right[0] * (pos_[0] - b.pos[0]) + (int64_t)b.right[1] * (pos_[1] - b.pos[1]);
            positive = side > 0;
            s = positive ? 1 : -1;
        }
        int32_t n;
        if (positive) {
            n = s + (fwdSpeed >= 0 ? -k : k);
            if (n >= 0x8000) n = 0x8000;
            if (n <= 1) n = 1;
        } else {
            n = s + (fwdSpeed < 0 ? -k : k);
            if (n <= -0x8000) n = -0x8000;
            if (n >= -1) n = -1;
        }
        swing_ = (int16_t)n;
        const int32_t c = fastsin(swing_ + 0x4000), sn = fastsin(swing_);
        const int32_t rx = (int32_t)(((int64_t)offX * c + (int64_t)offY * sn) >> 12);
        const int32_t ry = (int32_t)(((int64_t)offY * c - (int64_t)offX * sn) >> 12);
        offX = rx; offY = ry;
    } else if (state_ == 0) {
        if (fwdSpeed <= -0x8001) state_ = 1;
        swing_ = 0;
    }
    int32_t target[3] = {b.pos[0] + offX, b.pos[1] + offY, b.pos[2] + height + offZ};
    if (col && col->ok()) {
        // a probe straight up from the boat (100 units); only when nothing is overhead does a probe out to the target
        // pull the target in front of the first building it meets
        const int32_t from[3] = {b.pos[0], b.pos[1], b.pos[2]};
        const int32_t up[3] = {b.pos[0], b.pos[1], b.pos[2] + 0x19000 + 0x4B000};
        int32_t contact[3], n[3];
        // Not ported: the outward probe's 0x2000 cell gate (GetSphereCollision flags 0x40002200): the port's sphere
        // query takes the nearest box (0x40000200).
        if (!col->sweptSphereHitsBoxes(from, up, kProbeRadius, contact, n) &&
            col->sweptSphereHitsBoxes(from, target, kProbeRadius, contact, n)) {
            target[0] = contact[0] + mul12(n[0], kCameraRadius);
            target[1] = contact[1] + mul12(n[1], kCameraRadius);
        }
    }
    // spring towards the target
    vel_[0] = mul12(vel_[0], 0x1F3) + mul12(target[0] - pos_[0], 0x18F);
    vel_[1] = mul12(vel_[1], 0x1F3) + mul12(target[1] - pos_[1], 0x18F);
    vel_[2] = mul12(vel_[2], 0x1F3) + mul12(target[2] - pos_[2], 0x5C2);
    int32_t want[3] = {pos_[0] + vel_[0], pos_[1] + vel_[1], pos_[2] + vel_[2]};
    int32_t from[3] = {pos_[0], pos_[1], pos_[2]}, contact[3], n[3];
    if (col && col->ok()) {
        for (int it = 4;;) {   // slide along what it hits, four times at most
            if (!col->sweptSphereHitsBoxes(from, want, kCameraRadius, contact, n)) break;
            const int32_t m[3] = {(int32_t)(n[0] * 0x10280) >> 16, (int32_t)(n[1] * 0x10280) >> 16, (int32_t)(n[2] * 0x10280) >> 16};
            const int32_t d = (int32_t)(((int64_t)(want[1] - contact[1]) * m[1] + (int64_t)(want[0] - contact[0]) * m[0] +
                                         (int64_t)(want[2] - contact[2]) * m[2]) >> 12);
            for (int i = 0; i < 3; ++i) {
                want[i] = want[i] - mul12(d, m[i]) + mul12(m[i], kCameraRadius);
                from[i] = contact[i] + mul12(m[i], kCameraRadius);
            }
            if (--it == 0) { want[0] = from[0]; want[1] = from[1]; want[2] = from[2]; break; }
        }
    }
    pos_[0] = want[0]; pos_[1] = want[1]; pos_[2] = want[2];
    putIntoRange(pitch_, (int16_t)0xCF90, (int16_t)0xCF90, 0x400);
    putIntoRange(roll_, 0, 0, 0x400);
    yaw_ = (uint16_t)-atan2q(pos_[0] - b.pos[0], b.pos[1] - pos_[1]);
    // cBaseCam::Update: the count of frames the boat is out of sight, then the shake (as FollowCarCam::update)
    obstruction_.count(b.pos, pos_, false, col);
    shake_.apply(pos_);
}

void FollowBoatCam::toWorldCamera(WorldCamera& cam) const {   // cBaseCam's view (as FollowCarCam::toWorldCamera)
    for (int i = 0; i < 3; ++i) cam.eye[i] = pos_[i] / 4096.f;
    cam.setYawPitch(-(int16_t)yaw_ * 360.f / 65536.f, (int16_t)pitch_ * 360.f / 65536.f);
    cam.fovY = 60.f;
    cam.zNear = 0x666 / 4096.f;
    cam.zFar = 150.f;
}
