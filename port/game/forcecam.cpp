// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena02::cForceCam, ported as ForceCamVolume. See forcecam.h for the field map and addresses.
//
// Scope: this is the self-contained logic of the volume - the two area tests, the enter/leave transitions, the
// per-frame capture of the camera offset and the eased FOV. The engine couplings (the polymorphic Area objects
// reached through Location::Contains' vtable call, the Entity::WhenEnters/WhenLeaves registration, the
// cScriptProcessBase coroutine that re-runs ForceCamera each frame, and the CameraImpl / ScriptPlayer calls that
// actually move the camera) are reported as hooks, not reproduced here - there is no in-game caller yet.
#include "forcecam.h"

#include <cstdint>

// cForceCam::SetForceCam builds the trigger area with Area::SetToRectangularArea(centre, halfExtents) at 0x00ac4aec
// and abs's the half extents (Area::SetToRectangularArea 0x008a5d98: abs v0.2s / cneg). We store absolute halves.
void ForceCamVolume::setArea(const int32_t centre[3], const int32_t halfExtentXY[2]) {
    for (int i = 0; i < 3; ++i) areaCentre_[i] = centre[i];
    for (int i = 0; i < 2; ++i) {
        int32_t h = halfExtentXY[i];
        areaHalf_[i] = h < 0 ? -h : h;
    }
    hasArea_ = true;
}

// Area::SetToCircularArea(centre, radius) at 0x00ac4b18 (kena02 radius 0x5000 = 5.0 units).
void ForceCamVolume::setZoomArea(const int32_t centre[3], int32_t radius) {
    for (int i = 0; i < 3; ++i) zoomCentre_[i] = centre[i];
    zoomRadius_ = radius < 0 ? -radius : radius;
    hasZoom_ = true;
}

// Rectangular membership in X/Y (the vertical is ignored: kena02's box has half-Z 0 and CTW areas are top-down).
// Observation: the trigger is an axis-aligned rectangular Area (SetToRectangularArea, not an angled primitive).
// Assumption: inclusive bounds - the exact Area::Contains vtable routine was not disassembled.
bool ForceCamVolume::contains(const int32_t p[3]) const {
    if (!hasArea_) return false;
    for (int i = 0; i < 2; ++i) {
        int32_t d = p[i] - areaCentre_[i];
        if (d < 0) d = -d;
        if (d > areaHalf_[i]) return false;
    }
    return true;
}

// Point in the circular FOV area, X/Y, with 64-bit distance to avoid overflow on world-scale fixed point.
bool ForceCamVolume::inZoomCircle(const int32_t p[3]) const {
    if (!hasZoom_) return false;
    int64_t dx = (int64_t)p[0] - zoomCentre_[0];
    int64_t dy = (int64_t)p[1] - zoomCentre_[1];
    int64_t r = zoomRadius_;
    return dx * dx + dy * dy <= r * r;
}

ForceCamVolume::Result ForceCamVolume::update(const int32_t playerPos[3], const int32_t cameraPos[3]) {
    Result out;
    const bool nowInside = contains(playerPos);

    if (nowInside && !inside_) {
        // cForceCam::PlayerEnteredArea (0x00abcdac). Capture the offset once (+0x12c guards it) from the camera
        // that was live on entry; X and the vertical Z are kept, the Y component is zeroed (+0x138 = 0).
        if (!captured_) {
            offset_[0] = cameraPos[0] - playerPos[0];   // +0x134
            offset_[1] = 0;                             // +0x138 (camY-playerY discarded)
            offset_[2] = cameraPos[2] - playerPos[2];   // +0x13c
            captured_ = true;
        }
        inside_ = true;
        out.edge = Entered;
    } else if (!nowInside && inside_) {
        // cForceCam::PlayerLeftArea (0x00abcea0): stop forcing, let orders move the camera, RestoreCamera.
        inside_ = false;
        out.edge = Left;
    }

    out.inside = inside_;
    if (inside_) {
        // cForceCam::ForceCamera (0x00abcefc), run once per frame while in the ForceCamera state.
        // Ease the FOV (field +0x130, init 30): towards 20 while standing in the zoom circle with the zoom flag
        // set, otherwise towards 30. Exactly as the two branches at 0x00abcf5c / 0x00abcf78:
        //   zoom:   if (fov >= 21) --fov;   (settles at 20)
        //   normal: if (fov <= 29) ++fov;   (settles at 30)
        if (zoomEnabled_ && inZoomCircle(playerPos)) {
            if (fov_ >= kFovZoom + 1) --fov_;
        } else {
            if (fov_ <= kFovWide - 1) ++fov_;
        }

        // eye = player + offset; target = player + lookOffset (0x47f918 = (20070,0,0)). See 0x00abcfac-0x00abd01c.
        out.params.eye[0] = playerPos[0] + offset_[0];
        out.params.eye[1] = playerPos[1] + offset_[1];
        out.params.eye[2] = playerPos[2] + offset_[2];
        out.params.target[0] = playerPos[0] + kLookOffsetX;
        out.params.target[1] = playerPos[1];
        out.params.target[2] = playerPos[2];
        out.params.fov = fov_;
        out.hasParams = true;
    }
    return out;
}
