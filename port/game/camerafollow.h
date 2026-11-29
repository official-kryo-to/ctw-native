// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once

// The original sbFollowPlayer byte is shared by all player cameras and starts at one.
class CameraFollowState {
public:
    // cBaseCam::CameraFollowPlayer
    static void set(bool follow) { follow_ = follow; }
    // cBaseCam::IsFollowingPlayer
    static bool enabled() { return follow_; }
private:
    inline static bool follow_ = true;
};
