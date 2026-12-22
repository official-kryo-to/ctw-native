// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// People and vehicles under translucent world models (a tree's leaves, a track's grating) on a synthetic block: the
// original draws them before the translucent lists, whose materials write depth, so they show through. Drawn after
// them, as the port did, the depth test threw them away. Under an opaque model they stay hidden, as in the original.
#define SDL_MAIN_HANDLED
#include "gfx/model.h"
#include "os/os.h"
#include "world/props.h"
#include "world/worldrenderer.h"
#include <SDL.h>
#include <glad/gl.h>
#include <cmath>
#include <cstdio>
#include <string>

static int failures;

struct WorldRendererTestAccess {
    // one block: a square at z = 10 over everything, in the given list, half transparent when translucent
    static void roof(WorldRenderer& w, uint8_t list) {
        w.ok_ = true;
        auto block = std::make_unique<WorldRenderer::LoadedBlock>();
        const float c[6][2] = {{-50, -50}, {50, -50}, {50, 50}, {-50, -50}, {50, 50}, {-50, 50}};
        for (const auto& p : c) block->mesh.verts.push_back({p[0], p[1], 10.f, 0, 0, 1, 0, 0});
        WorldDraw d{};
        d.flags = list ? 0x18 : 0x10;   // no culling; translucent; depth written
        d.list = list;
        d.alpha = list ? 0.5f : 1.f;
        d.first = 0;
        d.count = 6;
        d.anim = d.swapModel = -1;
        block->mesh.draws.push_back(d);
        glGenBuffers(1, &block->vbo);
        glBindBuffer(GL_ARRAY_BUFFER, block->vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(block->mesh.verts.size() * sizeof(WorldVertex)), block->mesh.verts.data(),
                     GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        w.blocks_.clear();
        w.blocks_[0] = std::move(block);
    }
};

static void quad(float r, float g, float b, float z) {
    glColor3f(r, g, b);
    glBegin(GL_QUADS);
    glVertex3f(-40, -40, z); glVertex3f(40, -40, z); glVertex3f(40, 40, z); glVertex3f(-40, 40, z);
    glEnd();
}

static void centre(const char* what, int r, int g, int b) {
    uint8_t at[4]{};
    glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, at);
    if (std::abs(at[0] - r) > 3 || std::abs(at[1] - g) > 3 || std::abs(at[2] - b) > 3) {
        std::fprintf(stderr, "FAIL: %s: %d,%d,%d, expected %d,%d,%d\n", what, at[0], at[1], at[2], r, g, b);
        ++failures;
    }
}

int main() {
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    if (!Host_Init("Draw order regression", 64, 64)) {
        std::fprintf(stderr, "SKIP: no OpenGL test context: %s\n", SDL_GetError());
        Host_Shutdown();
        return 77;
    }
    WorldRenderer world;
    WorldCamera cam{};
    cam.eye[2] = 60.f;
    cam.right[0] = 1.f; cam.up[1] = 1.f; cam.fwd[2] = -1.f;

    // red people at z = 1 under a white, half transparent roof
    std::string order;
    world.drawOpaque = [&] { order += 'o'; };
    world.drawCharacters = [&] { order += 'c'; quad(1, 0, 0, 1.f); };
    world.drawTranslucent = [&] { order += 't'; };
    world.drawEffects = [&] { order += 'e'; };
    for (uint8_t list : {(uint8_t)2, (uint8_t)5, (uint8_t)7}) {
        WorldRendererTestAccess::roof(world, list);
        order.clear();
        world.render(cam, 64, 64);
        centre("people show through a translucent roof", 255, 128, 128);
        if (order != "octe") { std::fprintf(stderr, "FAIL: drawn in the order %s\n", order.c_str()); ++failures; }
    }
    WorldRendererTestAccess::roof(world, 0);
    world.render(cam, 64, 64);
    centre("people under an opaque roof stay hidden", 255, 255, 255);

    // a vehicle's or prop's opaque body the same, drawn by the material passes
    Model body{};
    body.scale = 1.f;
    for (const auto& p : {std::pair<int, int>{-40, -40}, {40, -40}, {-40, 40}, {40, 40}})
        body.verts.push_back({(int16_t)p.first, (int16_t)p.second, 2, 0, 0, 32767, 0, 0});
    body.nodes.push_back({{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {0, 0, 0}});
    body.world = body.nodes;
    body.batches.push_back({0, 4, 0x10, 0, 255, 0, 1, 0});
    const float at[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const auto draw = [&](int passes) {
        PropLibrary::passes = passes;
        PropLibrary::drawModel(body, at);
        PropLibrary::passes = PropLibrary::Opaque | PropLibrary::Translucent;
    };
    world.drawOpaque = [&] { quad(0, 0, 1, 1.f); draw(PropLibrary::Opaque); };
    world.drawCharacters = world.drawEffects = nullptr;
    world.drawTranslucent = [&] { draw(PropLibrary::Translucent); };
    glClear(GL_COLOR_BUFFER_BIT);
    WorldRendererTestAccess::roof(world, 7);
    world.render(cam, 64, 64);
    centre("an opaque material is drawn in the opaque pass, over the ground", 255, 255, 255);
    body.batches[0].flags = 0x18;
    body.batches[0].alpha = 0;   // fully transparent: only its pass could show it
    world.render(cam, 64, 64);
    centre("a translucent one is not", 128, 128, 255);
    Host_Shutdown();
    return failures ? 1 : 0;
}
