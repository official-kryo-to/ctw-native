// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena02::cForceCam ported as a reusable component, ForceCamVolume.
//
// cForceCam is a kena02-mission-local "forced camera" volume. While the player stands inside a rectangular
// trigger area the game pins the camera to a fixed offset from the player, tilts it towards a look point, and
// eases the field of view between a wide and a zoomed value depending on an inner circular area. Verified against
// the Android ARM64 libGame.so (kena02 = kena02 namespace):
//
//   cForceCam::PlayerEnteredArea   0x00abcdac   enter edge: AllowOrdersToChangeCamera(false), capture the
//                                               camera/player offset once, go to the ForceCamera state.
//   cForceCam::ForceCamera         0x00abcefc   per-frame state: Place(eye,target) + SetFov(easing fov).
//   cForceCam::PlayerLeftArea      0x00abcea0   leave edge: AllowOrdersToChangeCamera(true), RestoreCamera.
//   cForceCam::SetDefaultCallbacks 0x00abcc98   registers the trigger area with Entity::WhenEnters/WhenLeaves.
//   cKEN_A02::SetForceCam          0x00ac4a84   the mission setup: builds the two areas and the initial state.
//
// Field map (cForceCam lives at cKEN_A02 + 0x2200, from SetForceCam):
//   +0xE8  rectangular trigger area      Area::SetToRectangularArea  (enter/leave)
//   +0xF8  circular FOV-zoom area        Area::SetToCircularArea     (radius 0x5000 = 5.0)
//   +0x108 zoom-enable flag (= 1)        ForceCamera gates the zoom on this byte
//   +0x114 saved camera position         CameraImpl::GetCurrentPosition (enter, once)
//   +0x120 saved player position         Entity::GetPosition           (enter, once)
//   +0x12c "captured" flag                set to 1 on the first enter, never cleared
//   +0x130 fov                            init 30 (0x1e); eased in [20,30]
//   +0x134 offset = camera - player       X and Z(vertical) only; the Y component is zeroed (+0x138)
//   +0x140 look offset (constant)         0x47f918 -> (20070, 0, 0) ~= (+4.9, 0, 0) units
//
// Positions are the game's 20.12 fixed point, laid out (X, Y, Z) with Z the vertical/height axis (the camera
// offset keeps X and the vertical Z, snapping Y to the player each frame - observed at ForceCamera 0x00abcfac).
// FOV is CameraImpl::SetFov's plain integer argument.
#pragma once
#include <cstdint>

class ForceCamVolume {
public:
    // What ForceCamera applies to the camera this frame (CameraImpl::Place + SetFov).
    struct Params {
        int32_t eye[3] = {0, 0, 0};     // Place arg1: the camera position  (player + captured offset)
        int32_t target[3] = {0, 0, 0};  // Place arg2: the look-at point    (player + look offset)
        int32_t fov = 0;                // SetFov argument
    };
    enum Edge { None, Entered, Left };

    struct Result {
        Edge edge = None;         // the trigger-area transition this frame
        bool inside = false;      // player inside the trigger area this frame
        bool hasParams = false;   // params is valid (true while inside)
        Params params{};
        // On Entered the caller must ScriptPlayer::AllowOrdersToChangeCamera(false) (0x00abce30).
        // On Left   the caller must AllowOrdersToChangeCamera(true) (0x00abcec0) and
        //           CameraImpl::RestoreCamera(1,0,0,1) (0x00abcedc).
    };

    // The rectangular trigger area (+0xE8): centre and X/Y half extents, 20.12. The vertical (Z) is ignored, as
    // in kena02 (its half-Z is 0); half extents are taken as absolute (Area::SetToRectangularArea abs's them).
    void setArea(const int32_t centre[3], const int32_t halfExtentXY[2]);
    // The inner circular FOV-zoom area (+0xF8): centre and radius, 20.12.
    void setZoomArea(const int32_t centre[3], int32_t radius);
    // The +0x108 byte: when set, standing in the zoom circle eases the FOV to kFovZoom; otherwise to kFovWide.
    void setZoomEnabled(bool on) { zoomEnabled_ = on; }

    // One game frame. cameraPos is CameraImpl::GetCurrentPosition, read only to capture the offset on the first
    // enter (as in PlayerEnteredArea). Returns the edge and, while inside, the forced-camera parameters.
    Result update(const int32_t playerPos[3], const int32_t cameraPos[3]);

    bool active() const { return inside_; }
    int32_t fov() const { return fov_; }
    bool captured() const { return captured_; }
    void offset(int32_t out[3]) const { out[0] = offset_[0]; out[1] = offset_[1]; out[2] = offset_[2]; }

    // kena02 constants (cited in the .cpp).
    static constexpr int32_t kLookOffsetX = 20070;  // 0x47f918
    static constexpr int32_t kFovWide = 30;         // +0x130 initial value and the easing ceiling
    static constexpr int32_t kFovZoom = 20;         // the easing floor

private:
    bool contains(const int32_t p[3]) const;      // rectangular trigger test (+0xE8)
    bool inZoomCircle(const int32_t p[3]) const;   // circular FOV test (+0xF8)

    int32_t areaCentre_[3] = {0, 0, 0};
    int32_t areaHalf_[2] = {0, 0};
    bool hasArea_ = false;

    int32_t zoomCentre_[3] = {0, 0, 0};
    int32_t zoomRadius_ = 0;
    bool hasZoom_ = false;
    bool zoomEnabled_ = false;      // +0x108

    bool inside_ = false;           // in the trigger area (drives enter/leave edges)
    bool captured_ = false;         // +0x12c: the offset was captured on the first enter
    int32_t offset_[3] = {0, 0, 0}; // +0x134: camera - player, with the Y component zeroed
    int32_t fov_ = kFovWide;        // +0x130
};
