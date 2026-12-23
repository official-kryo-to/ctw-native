// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// kena11::cKEN_A11: to the house past an accident, after the man who runs from it, through his gang, and the two bosses who
// come for them. Its people are script/kena11_people.h (with what they cannot do yet), the accident script/kena11_accident.h.
// Every state is a SetState: the last one's callbacks end, its stop handler runs, and the player's death and arrest are
// watched again (GLOBAL).
#include "actstructure.h"
#include "doors.h"
#include "game.h"
#include "script/kena11_accident.h"
#include "sequence.h"

namespace kena11 {

class KEN_A11 : public Mission, private Actor {
public:
    ~KEN_A11() override { if (g_) door_.release(*g_); }
    int id() const override { return 0x3BB; }
    void start(Game& game) override;
    bool testScene(const std::string& scene) override { return atBosses_ = scene == "boss"; }
    using Mission::tick;
protected:
    void onFrame(Game& game) override;
private:
    using Actor::player;
    using Actor::wait;
    void to(void (KEN_A11::*state)());   // SetState
    CallBack goes(void (KEN_A11::*state)()) { return process().call([this, state] { to(state); }); }
    void setDefaultCallbacks() override;
    void intro();
    void introEnd();
    void gotoHouse();
    void hint();
    void tripSkip();
    void tripSkipFadedOut();
    void tripSkipDelay();
    void midtro();
    void midtroEnd();
    void chase();
    void chaseUpdate();
    void gangFight();
    void enemyDead();
    void boss();
    void bossEscape();
    void bossChase();
    void bossFar();
    void passed();
    void releaseBosses();
    void failed(int reason);
    void fail() { failed(0); }
    void bossLost() { failed(0x53B); }
    void walkPlayer(int32_t x, int32_t y, bool walking);
    script::EntityRef activeBoss() const { return bosses_[active_].ped(); }

    std::function<void()> stopHandler_;   // cScriptProcessBase +0x28
    DoorHandler door_;                    // cIntroCS +0x340
    script::Ped man_;                     // cMidtroCS +0x350
    script::Marker marker_;               // +0xBC8
    script::Area hintArea_;               // +0xBE0
    int hintFrame_ = 0;                   // +0xC00
    bool offScreen_ = false;              // +0xC04
    Gang gang_;                           // +0xC08
    Boss bosses_[2];                      // +0x27A8, +0x2938
    int active_ = 0;                      // +0x2AC8
    bool atBosses_ = false;               // PC extra: testScene
    AccidentScene accident_;              // +0x2AD0
    Runner runner_;                       // +0x2FF8
};

void KEN_A11::start(Game& game) {   // Init, Init_DelayStart
    g_ = &game;
    loadText(game.dataDir, "KEN_A11");
    for (Boss& boss : bosses_) boss.loadCar(game);
    const int32_t road[3] = {fx(63.57), fx(572.54), 0};
    game.tripSkip.add(road, -90);
    wait(1, [this] {
        if (!atBosses_) { to(&KEN_A11::intro); return; }
        // PC extra (testScene): in the alley with a pistol, as the bosses come
        const int32_t alley[3] = {fx(81), fx(383), 0};
        std::copy(alley, alley + 3, g_->player.pos);
        g_->player.placeOnGround(&g_->collision);
        g_->world.loadAllNow(81.f, 383.f);
        g_->giveWeapon(5, 100, false);
        to(&KEN_A11::boss);
    });
}

void KEN_A11::onFrame(Game& game) {
    Actor::tick(game);
    door_.tick(game);
    accident_.tick(game);
    runner_.tick(game);
    gang_.tick(game);
    for (Boss& boss : bosses_) boss.tick(game);
}

void KEN_A11::to(void (KEN_A11::*state)()) {
    if (const auto handler = std::exchange(stopHandler_, nullptr)) handler();
    setState([this, state] { (this->*state)(); });
}

void KEN_A11::setDefaultCallbacks() {   // GLOBAL: Entity::WhenDead and Ped::WhenBusted on the player
    if (g_->player.dead) return;
    listen([this] { return g_->player.dead; }, [this] { to(&KEN_A11::fail); });
    listen([this] { return g_->arrested(); }, [this] { to(&KEN_A11::fail); });
}

void KEN_A11::walkPlayer(int32_t x, int32_t y, bool walking) {   // Ped::SetGoTo and SetWalking on the player
    g_->scriptWalk.on = true;
    g_->scriptWalk.target[0] = x;
    g_->scriptWalk.target[1] = y;
    g_->scriptWalk.target[2] = 0;
    g_->scriptWalk.walking = walking;
}

// ---- cIntroCS

void KEN_A11::intro() {   // INTRO, cIntroCS::Begin
    script::StartCutscene(*g_, true, 0);
    const auto walkOut = [this] {   // SequenceWalkOut
        const int32_t at[3] = {fx(325.63), fx(-59.60), 0};
        door_.start(*g_, at, 0, DoorHandler::kLeave, nullptr, true);
    };
    if (Sequence* s = g_->startSequence("CSS_KEN_A11_Intro.seq")) {
        s->setCallback(0, process().callback(walkOut));
        s->setCallback(Sequence::kEnded, process().callback([this] { introEnd(); }));
        s->setCallback(Sequence::kSkipped, process().callback([this] { introEnd(); }));
        g_->radio.playPauseStream(0x1D, false);
    } else {   // (without the game's files: what it calls for, and its end)
        wait(1, walkOut);
        wait(2, [this] { introEnd(); });
    }
    g_->scriptWalk.on = false;   // Ped::ClearAllOrders
    const int32_t inside[3] = {fx(325.63), fx(-59.60) - 0x3000, 0};
    std::copy(inside, inside + 3, g_->player.pos);
    script::GetCamera(*g_).FadeIn(15);
}

void KEN_A11::introEnd() {   // SequenceEnd, INTRO_Done
    g_->radio.stopPauseStream();   // cSequence::Stop, for the music it started
    script::EndCutscene(*g_, 0, false);
    script::HUD(*g_).SetPrimaryObjective(0x531);
    to(&KEN_A11::gotoHouse);
}

// ---- the way there

// Not ported: cContextHelp::SuppressContextHelp (the port shows no context hints that it would hold back)
void KEN_A11::gotoHouse() {
    const auto hud = script::HUD(*g_);
    hud.DisplayObjective(0x533);
    const int32_t house[3] = {fx(17.79), fx(570.87), 0}, road[3] = {fx(63.57), fx(572.54), 0};
    marker_ = hud.AddBlip(house, script::kMarker3D, script::kLongRange);
    marker_.SetRadius(0x3000);
    hud.PlotGPSRoute(road, false, 0x53C);
    script::WhenEnters(*g_, player(), marker_, process().call([this] {   // GOTOHOUSE_AtDest
        accident_.cleanup();
        to(&KEN_A11::midtro);
    }));
    stopHandler_ = [this] {   // GOTOHOUSE_CleanUp
        accident_.cleanup();
        script::HUD(*g_).ClearScriptedGPSRoute(true);
        marker_.Delete();
    };
    accident_.init(*g_);
    const int32_t centre[3] = {176946, fx(572.41), 0}, half[3] = {fx(31.82), 91177, 0};   // (43.20, 22.26)
    hintArea_.SetToRectangularArea(*g_, centre, half);
    script::WhenEnters(*g_, player(), hintArea_, process().call([this] { hint(); }));
    listen([this, in = g_->playerCar >= 0]() mutable {   // Ped::WhenExitsVehicle
        const bool was = in;
        in = g_->playerCar >= 0;
        return was && !in;
    }, [this] { hint(); });
    hintFrame_ = 0;
    if (hintArea_.Contains(*g_, player())) hint();
    if (g_->tripSkip.available()) g_->tripSkip.setCallback(goes(&KEN_A11::tripSkip));
}

// TRIPSKIP, once the offer is taken: to black, on to the road by the house, and on with the way there from it
void KEN_A11::tripSkip() {
    const auto camera = script::GetCamera(*g_);
    if (camera.IsScreenFaded(true, false)) tripSkipFadedOut();
    else camera.FadeToBlack(15, process().call([this] { tripSkipFadedOut(); }), true, true);
}

void KEN_A11::tripSkipFadedOut() {   // TRIPSKIP_FadedOut
    g_->tripSkip.restore(*g_);
    g_->seqCamera.active = false;    // CameraImpl::SetBehindPlayer(0)
    g_->camera.reset(g_->player.pos, g_->player.heading());
    wait(0x1E, [this] { tripSkipDelay(); });
}

void KEN_A11::tripSkipDelay() {      // TRIPSKIP_Delay
    const auto camera = script::GetCamera(*g_);
    if (camera.IsScreenFaded(true, false)) camera.FadeIn(15, true, true);
    to(&KEN_A11::gotoHouse);
}

// GOTOHOUSE_Hint: leave the car, then how to walk softly
// Not ported: FlashButton (the button the help names does not blink)
void KEN_A11::hint() {
    if (g_->playerCar >= 0) {
        if (hintFrame_ < 0) return;
        script::HUD(*g_).DisplayObjective(0x534);
        hintFrame_ = -1;
        return;
    }
    if (!hintArea_.Contains(*g_, player()) || hintFrame_ >= (int)g_->frame) return;
    g_->hudText.displayHelp(g_->mainText(0x158), 0xD2, false, false);
    hintFrame_ = (int)g_->frame + 0x12C;
}

// ---- cMidtroCS: a man comes to the door, sees him and runs

void KEN_A11::midtro() {
    g_->tripSkip.setCurrent(0);
    const std::function<void()> steps[3] = {
        [this] { walkPlayer(fx(20.65), fx(572.03), true); },   // Sequence1
        [this] {                                               // Sequence2
            const int32_t away[3] = {fx(38.67), fx(551.28), 0};
            man_.SetGoTo(away, 0);
            man_.SetWalking(false);
        },
        [this] {                                               // Sequence3, MIDTRO_CreateRunner
            static constexpr int32_t kRoute[6][3] = {{fx(37.68), fx(537.51), 0}, {fx(38.34), fx(511.91), 0},
                                                     {fx(42.39), fx(483.64), 0}, {fx(55.06), fx(458.51), 0},
                                                     {fx(75.73), fx(444.04), 0}, {fx(76.67), fx(390.25), 0}};
            runner_.create(*g_, man_, kRoute, 6, 0);
        }};
    Sequence* s = g_->startSequence("CSS_KEN_A11_Midtro.seq");
    if (s) {
        s->setCallback(Sequence::kEnded, process().callback([this] { midtroEnd(); }));
        s->setCallback(Sequence::kSkipped, process().callback([this] { midtroEnd(); }));
        for (int i = 0; i < 3; ++i) s->setCallback(i, process().callback(steps[i]));
    } else {
        for (int i = 0; i < 3; ++i) wait(i + 1, steps[i]);
        wait(4, [this] { midtroEnd(); });
    }
    script::StartCutscene(*g_, true, 0);
    man_ = script::CreatePed(*g_, kGangster);
    const int32_t at[3] = {fx(40.54), fx(573.52), 0}, door[3] = {fx(24.30), fx(572.20), 0};
    man_.SetPosition(at, true);
    man_.SetGoTo(door, 0);
    man_.SetWalking(true);
}

void KEN_A11::midtroEnd() {   // SequenceEnd, FINISH, MIDTRO_Done
    g_->scriptWalk.walking = false;
    if (man_.IsValid()) man_.Release();
    script::EndCutscene(*g_, 0, false);
    to(&KEN_A11::chase);
}

// ---- after him

void KEN_A11::chase() {
    script::HUD(*g_).SetPrimaryObjective(0x532);
    script::HUD(*g_).DisplayObjective(0x535);
    offScreen_ = false;
    gang_.create(*g_, process().callback([this] { to(&KEN_A11::gangFight); }));
    wait(5, [this] { chaseUpdate(); });
}

void KEN_A11::chaseUpdate() {   // every frame: how far he has got
    wait(1, [this] { chaseUpdate(); });
    int32_t at[3];
    g_->focus(at);
    script::Area around;
    around.SetToCircularArea(*g_, at, 0x7D000);
    const bool dead = !runner_.ped().IsAlive();
    const bool outside = !dead && !around.Contains(*g_, runner_.ped());
    if (!offScreen_ && (dead || !runner_.ped().IsOnScreen())) {
        script::HUD(*g_).DisplayObjective(0x536);
        offScreen_ = true;
    }
    if (dead) failed(0x53A);
    else if (outside) failed(0x53B);
}

void KEN_A11::gangFight() {
    script::HUD(*g_).DisplayObjective(0x537);
    gang_.onEnemyDead = process().callback([this] { enemyDead(); });
    runner_.ped().WhenDead(process().call([this] { enemyDead(); }));
    enemyDead();
}

void KEN_A11::enemyDead() {   // GANGFIGHT_EnemyDead
    if (gang_.ped(0).IsAlive() || gang_.ped(1).IsAlive() || runner_.ped().IsAlive()) return;
    to(&KEN_A11::boss);
}

// ---- the bosses

void KEN_A11::boss() {
    bosses_[0].create(*g_, {});
    bosses_[1].create(*g_, bosses_[0].vehicle());
    for (Boss& boss : bosses_) boss.onDead = process().callback([this] { to(&KEN_A11::bossEscape); });
}

void KEN_A11::bossEscape() {   // one is left: he makes off
    active_ = bosses_[0].ped().IsAlive() ? 0 : 1;
    if (!bosses_[active_].ped().IsAlive()) { to(&KEN_A11::passed); return; }
    bosses_[active_].setEscape(process().callback([this] {   // BOSSESCAPE_Escaped
        script::HUD(*g_).DisplayObjective(0x538);
        to(&KEN_A11::bossChase);
    }));
    // (on foot he has said so by now: these two are then the chase's)
    bosses_[active_].onDead = process().callback([this] { to(&KEN_A11::passed); });
    script::WhenLeavesVicinityOf(*g_, activeBoss(), player(), 0xC8000, goes(&KEN_A11::bossLost));
}

void KEN_A11::bossChase() {
    script::HUD(*g_).DeleteQueue(0x539);
    bosses_[active_].onDead = process().callback([this] { to(&KEN_A11::passed); });
    script::WhenLeavesVicinityOf(*g_, activeBoss(), player(), 0x96000, goes(&KEN_A11::bossFar));
}

void KEN_A11::bossFar() {
    script::HUD(*g_).DisplayObjective(0x539);
    bosses_[active_].onDead = process().callback([this] { to(&KEN_A11::passed); });
    script::WhenLeavesVicinityOf(*g_, activeBoss(), player(), 0xC8000, goes(&KEN_A11::bossLost));
    script::WhenEntersVicinityOf(*g_, activeBoss(), player(), 0x64000, goes(&KEN_A11::bossChase));
}

// ---- the end

void KEN_A11::releaseBosses() {
    for (Boss& boss : bosses_) if (boss.ped().IsValid()) boss.release();
}

void KEN_A11::passed() {   // PASS, PASS_Delay
    wait(30, [this] {
        releaseBosses();
        stop();
        missionPassed(*g_);
    });
}

void KEN_A11::failed(int reason) {   // FAIL, and FAIL_BOSSLOST, FAIL_GUYSDEAD and FAIL_GUYSLOST with a line of their own
    if (const auto handler = std::exchange(stopHandler_, nullptr)) handler();
    releaseBosses();
    stop();
    if (reason) missionFailed(*g_, text(reason), ActStructure::kMessage3);
    else missionFailed(*g_);
}

}   // namespace kena11

std::unique_ptr<Mission> Mission_Create_kena11() { return std::make_unique<kena11::KEN_A11>(); }
