// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// A scene's music (cSequence::SetSceneMusicAndStart), who ignores the player (ScriptPlayer::SetIgnoredBy) and the area a
// script keeps a ped in (Ped::SetConstraintArea). A made-up sequence and an empty world.
#define SDL_MAIN_HANDLED
#define private public
#include "game.h"
#undef private
#include "random.h"
#include "script/ped.h"
#include "script/world.h"
#include "sequence.h"
#include <SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

static int failures;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}
constexpr int32_t U = 4096;
using Order = Pedestrians::Ped::Script::Order;

static std::shared_ptr<Sequence> sequence(int length) {   // two camera keys and nothing else
    std::vector<uint8_t> d;
    auto put = [&](auto v) { const size_t n = d.size(); d.resize(n + sizeof v); std::memcpy(d.data() + n, &v, sizeof v); };
    for (int32_t v : {1, 2, 0, 0, 0, 0, 0, 0}) put(v);
    const char name[16] = "TEST";
    for (char c : name) put(c);
    for (int32_t frame : {0, length}) {
        put(frame);
        for (int32_t v : {0, 0, 20 * U, 1, 0, 0}) put(v);
        put((uint16_t)0x1000); put((uint16_t)0x2000);
    }
    auto s = std::make_shared<Sequence>();
    check(s->parse(d, "test.seq"), "the synthetic sequence parses");
    return s;
}
static bool ignored(const Game& g) { return !g.player.heededBy(0) && !g.player.heededBy(0xA); }
static bool heeded(const Game& g) { return g.player.heededBy(0) && g.player.heededBy(0xA); }

static void music() {
    auto game = std::make_unique<Game>();
    Game& g = *game;
    g.scriptedInput = true;
    g.setSceneMusicAndStart(nullptr, 0x1D);
    check(g.radio.pauseStream() == -1, "without a sequence there is no music");
    auto s = sequence(30);
    g.setSceneMusicAndStart(s.get(), 0x1D);
    check(g.radio.pauseStream() == 0x1D, "the music starts before the sequence does");
    int during = -2;
    s->setCallback(Sequence::kEnded, [&] { during = g.radio.pauseStream(); });
    g.playSequence(s);
    check(ignored(g), "while it plays everybody ignores the player");
    for (int i = 0; i < 20; ++i) g.updateSequence();
    check(g.sequence && g.radio.pauseStream() == 0x1D, "and the music plays on");
    for (int i = 0; i < 20; ++i) g.updateSequence();
    check(!g.sequence && during == 0x1D && g.radio.pauseStream() == -1, "it ends with the sequence, after its callback");
    check(heeded(g), "and he is somebody again");

    s = sequence(30);
    g.setSceneMusicAndStart(s.get(), 0x1D);
    g.playSequence(s);
    g.stopSequence();
    check(g.radio.pauseStream() == -1, "stopped, it takes its music along");

    g.radio.playPauseStream(0x16, false);
    g.playSequence(sequence(30));
    g.stopSequence();
    check(g.radio.pauseStream() == 0x16, "one without music leaves the stream alone");

    script::StartCutscene(g, true);   // a script's own cutscene: its sequence leaves the player as he is
    check(ignored(g), "StartCutscene: ignored");
    g.playSequence(sequence(30));
    g.stopSequence();
    check(ignored(g), "between two sequences too");
    script::EndCutscene(g, 0, false);
    check(heeded(g), "until EndCutscene");
}

struct Street {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    script::Ped ped;
    explicit Street(int type) {
        g.playerCar = -1;
        g.player.pos[0] = 30 * U;
        g.player.pos[1] = g.player.pos[2] = 0;
        ped = script::CreatePed(g, type);
        std::fill(p().body.pos, p().body.pos + 3, 0);
        p().body.health = 127;
    }
    Pedestrians::Ped& p() { return *ped.AsPed(); }
    void frame(int n = 1) { while (n-- > 0) { ++g.frame; g.peds.update(g); } }
    bool kills() { return p().script.cur.kind == Order::Kill; }
};

static void killers() {
    for (int type : {1, 0xA}) {
        const bool police = type == 0xA;
        Street s(type);
        const script::ScriptPlayer player{s.g};
        s.ped.GiveWeapon(5, 0x32, false);
        check(s.ped.SetKill(script::SimpleMover::OfPlayer(s.g), 0), "the order is taken");
        s.frame(5);
        check(s.kills(), "he goes for the player");
        player.SetIgnoredBy(police, !police);
        s.frame(3);
        check(s.kills(), "the other kind's ignoring is nothing to him");
        player.SetIgnoredBy(!police, police);
        s.frame(3);
        check(!s.kills(), "told to ignore him, he gives up");
        s.ped.SetKill(script::SimpleMover::OfPlayer(s.g), 0);
        s.frame(5);
        check(!s.kills(), "and does not begin again");
        player.SetIgnoredBy(false, false);
        s.ped.SetKill(script::SimpleMover::OfPlayer(s.g), 0);
        s.frame(5);
        check(s.kills(), "until the player is somebody again");
    }
}

static void area() {
    Street s(1);
    Game& g = s.g;
    const int32_t centre[3] = {0, 0, 0}, half[3] = {4 * U, 6 * U, 0}, away[3] = {20 * U, 0, 0};
    script::Area yard;
    yard.SetToRectangularArea(g, centre, half);
    int32_t in[3] = {U, -6 * U, 9 * U}, out[3] = {5 * U, -7 * U, 9 * U};
    check(!yard.place()->constrain(in) && in[0] == U && in[1] == -6 * U, "inside and on the edge a point stays");
    check(yard.place()->constrain(out) && out[0] == 4 * U && out[1] == -6 * U && out[2] == 9 * U, "outside it goes to the edge");
    script::Area ball;
    ball.SetToSphere(g, centre, 5 * U);
    int32_t up[3] = {0, 0, 9 * U};
    check(ball.place()->constrain(up) && !up[0] && !up[1] && std::abs(up[2] - 5 * U) < 8, "a sphere's in every direction");

    s.ped.SetConstraintArea(yard);
    yard.Delete();   // (the ped keeps it)
    int32_t farthest = 0;
    s.ped.SetGoTo(away, 0x20000000);
    for (int i = 0; i < 200; ++i) { s.frame(); farthest = std::max(farthest, s.p().body.pos[0]); }
    check(farthest > 3 * U && farthest < 5 * U, "on his way out of the yard he gets as far as its edge");
    check(s.p().script.cur.kind == Order::GoTo, "and still wants to go");
    s.ped.ClearConstraintArea();
    s.frame(200);
    check(s.p().body.pos[0] > 15 * U, "let out, he gets there");

    // after the player, who is outside it: a pistol's range short of him
    std::fill(s.p().body.pos, s.p().body.pos + 3, 0);
    g.player.pos[0] = 200 * U;
    yard.SetToRectangularArea(g, centre, half);
    s.ped.SetConstraintArea(yard);
    s.ped.GiveWeapon(5, 0x32, false);
    s.ped.SetKill(script::SimpleMover::OfPlayer(g), 0);
    farthest = 0;
    for (int i = 0; i < 200; ++i) { s.frame(); farthest = std::max(farthest, s.p().body.pos[0]); }
    check(s.kills() && farthest > 3 * U && farthest < 5 * U, "after the player he does not leave it either");
}

int main() {
    SDL_Init(0);
    RandInit(1);
    music();
    killers();
    area();
    SDL_Quit();
    return failures ? 1 : 0;
}
