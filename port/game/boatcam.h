// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The camera behind a boat the player drives: cFollowBoatCam, the camera cCamera::CreateNextCameraType gives a vehicle
// of type 2 or 3 (a boat or the jet ski) in the default mode. 20.12 fixed point.
//   - Height 25 units above the boat plus a speed term (the per-frame speed squared, less four times how far the hull
//     sits above -7.5, at least 3.0), at most 44; it hangs back along the boat's facing by 6 units less an eighth of
//     the same term. Hulls 9 units long or more take the full 44 and 6.
//   - Springs towards that point (xy 0x18F, z 0x5C2 of the gap per frame, keeping 0x1F3 of its speed) and slides
//     along buildings (a 1.3-unit sphere); pitches to 0xCF90, levels its roll and looks straight at the boat.
//   - Going astern faster than 8 units a second it swings round to the bow, a little more each frame with the speed.
#pragma once
#include <cstdint>
#include "cameraobstruction.h"
#include "camerashake.h"

class Collision;
class Physical;
struct WorldCamera;

class FollowBoatCam {
public:
    void setBehind(const Physical& boat);   // cFollowBoatCam::cFollowBoatCam -> SetCameraBehindTarget(false, false, 0)
    void update(const Physical& boat, Collision* col);   // cFollowBoatCam::Update (the camera follows the player)
    void toWorldCamera(WorldCamera& out) const;
    void shake(int32_t amplitude, int32_t decay) { shake_.start(amplitude, decay); }
    void position(int32_t out[3]) const { out[0] = pos_[0]; out[1] = pos_[1]; out[2] = pos_[2]; }
    uint16_t yaw() const { return yaw_; }
    uint16_t pitch() const { return pitch_; }
    int state() const { return state_; }          // +0x134: 1 while swinging round to the bow
    int16_t swing() const { return swing_; }      // +0x13C: the swing angle
    // cBaseCam::TweenFrom(..., 1, false): keep the outgoing view (as FollowCarCam::inherit)
    void inherit(const int32_t pos[3], uint16_t yaw, uint16_t pitch, uint32_t blockedFrames = 0);
    uint32_t blockedFrames() const { return obstruction_.blockedFrames(); }

private:
    int32_t pos_[3] = {0, 0, 0};        // cBaseCam +0xB8
    int32_t vel_[3] = {0, 0, 0};        // +0x128
    uint16_t pitch_ = 0xCF90, roll_ = 0, yaw_ = 0;   // +0xE4, +0xE6, +0xE8
    int32_t state_ = 0;                 // +0x134
    int32_t rate_ = 0x3C;               // +0x138 (the constructor's)
    int16_t swing_ = 0;                 // +0x13C
    CameraObstruction obstruction_;
    CameraShake shake_;
};
