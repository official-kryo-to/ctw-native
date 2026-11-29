// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "cameraobstruction.h"
#include "world/collision.h"
#include <algorithm>
#include <cmath>

namespace {
int32_t add32(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
}

void CameraObstruction::count(const int32_t target[3], const int32_t camera[3], bool onFoot, Collision* col) {
    int32_t from[3] = {target[0], target[1], target[2] + (onFoot ? 0x2000 : 0)};
    if (col && col->ok() && col->staticLine(from, camera, 0x80000A00)) {
        if (blockedFrames_ != UINT32_MAX) ++blockedFrames_;
    } else blockedFrames_ = 0;
}

// cBaseCam::SetCameraAboveTarget
void CameraObstruction::aboveTarget(const int32_t t[3], int32_t camera[3], Collision& col) {
    // Checks both the space above the view (camera.z+0x1E000 down to camera.z) and the target's vertical
    // sight line (target up by 0x1E000), both with the camera box filter 0x80000200; on a clear result the
    // eye is moved onto the target's XY column while keeping its own height.
    int32_t high[3] = {t[0], t[1], camera[2] + 0x1E000}, low[3] = {t[0], t[1], camera[2]};
    if (col.staticLine(high, low, 0x80000200)) return;
    high[2] = t[2] + 0x1E000;
    if (col.staticLine(t, high, 0x80000200)) return;
    camera[0] = t[0]; camera[1] = t[1];
}

// cBaseCam::HandleStuckCam: only acts once the view has been blocked for at least six frames. It traces the
// target-to-camera line (offset +0x28 at both ends) and, depending on which filter reports a hit, either slides
// the eye off the nearest box face (margin CameraRadius+40, rejecting a face with no sky above it, keeping the
// old height) or falls back to SetCameraAboveTarget.
void CameraObstruction::recover(const int32_t t[3], int32_t camera[3], Collision* col) const {
    if (blockedFrames_ < 6 || !col || !col->ok()) return;
    const int32_t margin = 0x14CD + 40; // CameraRadius plus the original fixed-point clearance
    const int32_t cameraHeight = add32(camera[2], 40);
    int32_t from[3] = {t[0], t[1], add32(t[2], 40)}, to[3] = {t[0], t[1], cameraHeight};
    const double dx = (double)t[0] - camera[0], dy = (double)t[1] - camera[1];
    const int32_t distance = (int32_t)std::sqrt(dx*dx + dy*dy);
    Collision::LineHit hit;
    if (col->staticLine(from, to, 0x200, &hit)) {
        if (distance < 0x12000 && (hit.box.flags & 2)) {
            int32_t view[3] = {camera[0], camera[1], camera[2] + 40};
            if (col->staticLine(from, view, 0x80002200)) aboveTarget(t, camera, *col);
            return;
        }
        // The escape line is horizontal at the target's raised height; it does not rise to the camera.
        to[2] = from[2];
        // HandleStuckCam chooses the nearest box face in world XY, even for a rotated box.
        const int32_t offset[2] = {t[0] - hit.box.cx, t[1] - hit.box.cy};
        const int32_t half[2] = {hit.box.hx, hit.box.hy};
        const int32_t gap[2] = {std::abs(std::abs(offset[0]) - half[0]), std::abs(std::abs(offset[1]) - half[1])};
        const int axis = gap[0] < gap[1] ? 0 : 1;
        const int sign = offset[axis] < 0 ? -1 : 1;
        to[axis] += sign * (gap[axis] + margin);
        if (col->staticLine(from, to, 0x80000200)) to[axis] -= sign * 2 * (half[axis] + margin);
        if (col->staticLine(from, to, 0x80000200)) return;
        int32_t sky[3] = {to[0], to[1], add32(to[2], 0x64000)};
        if (col->staticLine(to, sky, 0x80000200)) return;
        // The successful escape stores the saved camera height after its original +40 clearance.
        camera[0] = to[0]; camera[1] = to[1]; camera[2] = cameraHeight;
    } else if (col->staticLine(from, to, 0x2200)) {
        aboveTarget(t, camera, *col);
    } else if (!col->staticLine(from, to, 0x200) && distance > 0x12000) {
        aboveTarget(t, camera, *col);
    }
}
