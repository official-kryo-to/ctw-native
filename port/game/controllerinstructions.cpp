// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "controllerinstructions.h"
#include "hudtext.h"
#include "os/datafile.h"
#include "os/os.h"
#include <glad/gl.h>
#include <stb_image.h>
#include <algorithm>
#include <cmath>
#include <vector>

ControllerInstructions::~ControllerInstructions() { release(); }

void ControllerInstructions::release() {
    if (texture_) glDeleteTextures(1, &texture_);
    texture_ = 0;
    loaded_ = false;
}

void ControllerInstructions::activate(int row, float seconds, double now) {
    if (Host_ActiveDevice() != InputDevice::Gamepad) return;   // cOSWGamepad's active flag
    active_ = true;       // (+0x608, the time it was made, is never read)
    row_ = row;
    seconds_ = seconds;
    last_ = (float)now;   // (the alpha is left as it is)
}

void ControllerInstructions::process(double now) {
    if (!active_) return;
    if (now - (double)last_ > (double)seconds_) {   // half a second to fade out
        alpha_ = (float)std::fmax((now - (double)last_ - (double)seconds_) * -2.0 + 1.0, 0.0);
        if (alpha_ == 0.f) active_ = false;
    } else {
        alpha_ = std::fmin(alpha_ + 0.1f, 1.f);
    }
}

void ControllerInstructions::coords(int row, int v[2]) {
    const auto edge = [](int r) { return std::clamp((int)((float)(r * 0x800) * 0.333f), -0x8000, 0x7FFF); };
    v[0] = edge(row);
    v[1] = edge(row + 1);
}

bool ControllerInstructions::visible() const {
    return active_ && Host_ActiveDevice() == InputDevice::Gamepad &&
           (row_ == SearchDumpster || (Host_PadBrand() == PadBrand::Xbox && Host_GetControllerLayout() == 2));
}

void ControllerInstructions::render(const std::string& dataDir, int width, int height) {
    if (!active_) { release(); return; }
    if (!visible()) return;
    if (!loaded_) {
        loaded_ = true;
        std::vector<uint8_t> png;
        int w = 0, h = 0, channels = 0;
        if (!Data_ReadAll(dataDir + "/additional.png", png)) return;
        unsigned char* pixels = stbi_load_from_memory(png.data(), (int)png.size(), &w, &h, &channels, 4);
        if (!pixels) return;
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        stbi_image_free(pixels);
    }
    if (!texture_) return;
    int v[2];
    coords(row_, v);
    const float x0 = 0x16A, x1 = 0x296, top = 0x64, v0 = v[0] / 2048.f, v1 = v[1] / 2048.f;
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_TEXTURE_BIT | GL_CURRENT_BIT);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    HudText::AspectCorrectOrtho(width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_LIGHTING);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(1.f, 1.f, 1.f, alpha_);
    glBegin(GL_TRIANGLE_STRIP);
    glTexCoord2f(0.f, v0); glVertex2f(x0, top);
    glTexCoord2f(1.f, v0); glVertex2f(x1, top);
    glTexCoord2f(0.f, v1); glVertex2f(x0, 0.f);
    glTexCoord2f(1.f, v1); glVertex2f(x1, 0.f);
    glEnd();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glPopAttrib();
}
