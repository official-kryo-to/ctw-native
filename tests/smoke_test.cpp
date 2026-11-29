// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cSmoke, the Explosion pool and what creates smoke, on synthetic positions (no game data).
#include "game.h"
#include "gamepools.h"
#include "smoke.h"
#include "particles.h"
#include <cstdio>
#include <cstdlib>
#include <memory>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct GameTestAccess {
    static size_t explosions(const Game& g) { return g.explosions_.size(); }
};

static void lifetime() {
    Smokes smokes;
    const int32_t at[3] = {0x10000, 0x20000, 0x3000};
    Smokes::Smoke* s = smokes.create(at, 5, 1);
    check(s && s->life == 5 && s->colour == 1 && s->pos[2] == 0x3000 && !s->vel[0] && !s->vel[1] && !s->vel[2],
          "CreateSmoke keeps the life, the colour and the position, with no velocity");
    SmokeEmitter* emitter = s ? s->emitter : nullptr;
    check(emitter && TheParticles().contains(emitter) && emitter->pos[0] == 0x10000 && !emitter->dying,
          "the smoke owns a live smoke emitter at its position");
    smokes.process(1);
    check(smokes.list().size() == 1 && smokes.list()[0].life == 3, "a smoke's life counts down by 2 a frame");
    smokes.process(2);
    check(smokes.list().size() == 1 && smokes.list()[0].life == 1, "a smoke above 2 is kept");
    smokes.process(3);
    check(smokes.list().empty(), "at 2 or less the smoke destroys itself");
    check(emitter && TheParticles().contains(emitter) && emitter->dying,
          "its emitter is told to finish and lives on while its puffs die");

    Smokes held;
    Smokes::Smoke* r = held.create(at, 1, 0);
    r->referenced = true;
    held.process(1);
    held.process(2);
    check(held.list().size() == 1 && held.list()[0].life == -1, "a referenced smoke is not destroyed and stops counting");
    held.clear();

    Smokes pool;
    int made = 0;
    for (int i = 0; i < 30; ++i) made += pool.create(at, -1, 0) != nullptr;
    check(made == 24 && Smokes::kPoolSize == GamePool_Count(GamePool::Smoke),
          "CreateSmoke refuses a 25th smoke (the Smoke pool holds 24)");
    pool.process(0);
    check(pool.list().size() == 24 && pool.list()[0].life == -1, "a smoke with life -1 lasts until it is removed");
    pool.clear();
}

static void fireStyleFive() {
    auto g = std::make_unique<Game>();
    const int32_t at[3] = {0x40000, 0x40000, 0x1000};
    g->fires.start(*g, at, Fires::None, 0, 20, 5, false, false);
    check(g->smokes.list().empty(), "the first running fire (count 1) has bit 0 set: no smoke");
    g->fires.start(*g, at, Fires::None, 0, 20, 5, false, false);
    check(g->smokes.list().size() == 1 && g->smokes.list()[0].pos[2] == 0x3000 && g->smokes.list()[0].life == 5 &&
          g->smokes.list()[0].colour == 1, "a second style-5 fire smokes 2 units above itself, life 5, colour 1");
    g->fires.start(*g, at, Fires::None, 0, 20, 0, false, false);
    g->fires.start(*g, at, Fires::None, 0, 20, 0, false, false);
    check(g->smokes.list().size() == 1, "other fire styles make no smoke");
    g->fires.clear();
    g->smokes.clear();
}

static void explosionPool() {
    auto g = std::make_unique<Game>();
    for (int i = 0; i < 25; ++i) {
        const int32_t at[3] = {i * 0x40000, 0, 0};
        g->addPropExplosion(at);
    }
    check(GameTestAccess::explosions(*g) == (size_t)GamePool_Count(GamePool::Explosion),
          "AddExplosion refuses a 21st explosion (the Explosion pool holds 20)");
    const int32_t at[3] = {0x7000000, 0, 0}, moving[3] = {0x100000, 0, 0};
    check(!g->addBigExplosion(at, 6, 0x1000, moving), "a moving big explosion also needs a free pool unit");
}

int main() {
    RandInit(0);
    lifetime();
    fireStyleFive();
    explosionPool();
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
