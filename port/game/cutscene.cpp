// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The game's side of cutscenes: cSequenceManager::Update, CameraImpl's sequence camera and the comic overlay.
#include "game.h"
#include "hud.h"
#include "script/prop.h"
#include "os/gamefs.h"
#include "os/os.h"
#include <cstring>
#include "sound.h"
#include <SDL.h>
#include <glad/gl.h>
#include <cmath>
#include <algorithm>
#include <cstdio>

Sequence* Game::startSequence(const std::string& name, bool loop, bool bars) {
    std::shared_ptr<Sequence> seq = loadSequence(name);
    return seq ? playSequence(std::move(seq), loop, bars) : nullptr;
}

std::shared_ptr<Sequence> Game::loadSequence(const std::string& name) {   // cScriptSequenceBase::LoadSequence
    GameFs fs;
    auto seq = std::make_shared<Sequence>();
    if (!fs.open(dataDir) || !seq->load(fs, name)) {
        std::fprintf(stderr, "sequence %s not found\n", name.c_str());
        return nullptr;
    }
    std::printf("\n**********\nLoading Sequence %s\n**********\n", name.c_str());
    return seq;
}

// cSequence::SetFirstCamera: the sequence camera goes to the first key from wherever the camera is, before the sequence plays
void Game::setFirstCamera(const Sequence& seq, int frames) {
    if (!seq.hasCameras()) return;
    if (!seqCamera.active) gameCamera(seqCamera.eye, seqCamera.yaw, seqCamera.pitch);
    seqCamera.active = true;
    seq.setFirstCamera(seqCamera, frames);
}

Sequence* Game::playSequence(std::shared_ptr<Sequence> seq, bool loop, bool bars) {
    if (sequence) {   // the one playing ends first (its own callbacks fire)
        Sequence* old = sequence.get();
        old->stop();
        if (sequence.get() == old) retireSequence();
    }
    // the sequence camera starts where the game's camera is, so a first key that is not a cut tweens from it
    if (!seqCamera.active) gameCamera(seqCamera.eye, seqCamera.yaw, seqCamera.pitch);
    seqCamera.active = seq->hasCameras();   // (one without cameras leaves the game's camera on the player)
    seq->placeCamera = [this](const int32_t pos[3], uint16_t pitch, uint16_t yaw, int frames, int movement) {
        seqCamera.place(pos, pitch, yaw, frames, movement);
    };
    seq->restoreCamera = [this] { seqCamera.active = false; };
    seq->fastForward = [this] { seqCamera.tick(); };
    sequence = std::move(seq);
    cutscene = true;   // cSequence::Play: MakeSafeForCutscene, EnableControls(false), StartCutscene
    // (its ScriptPlayer::SetIgnoredBy; the missions' scenes with a StartCutscene of their own switch the wrappers off)
    sequence->camWrappers = !scriptCutscene;
    if (sequence->camWrappers) player.setIgnoredBy(true, true);
    widescreen.set(bars);
    comic.end();   // (loading a sequence unloads the last one: cSequence::UnLoad)
    if (sequence->hasOverlay()) comic.begin(*sequence, world.timeCycle());
    sequence->play(loop);
    seqTap_ = seqSkip_ = false;
    return sequence.get();
}

void Game::setSceneMusicAndStart(Sequence* seq, int ambience) {
    if (!seq) return;
    seq->sceneMusic = ambience;
    radio.playPauseStream(ambience, false);
}

void Game::retireSequence() {   // cSequence::Stop's end: EndCutscene, the player's controls back, the scene's music out
    if (!sequence) return;
    if (sequence->camWrappers) player.setIgnoredBy(false, false);
    if (sequence->sceneMusic != -1) radio.stopPauseStream();
    const bool keepComic = sequence->restoreComic;
    retiredSequences_.push_back(std::move(sequence));
    cutscene = scriptCutscene;
    widescreen.set(false);   // (CameraImpl::EndCutscene)
    if (!scriptCutscene) seqCamera.active = false;
    comic.stop(keepComic);
}

void Game::unloadSequence() { comic.end(); }   // cScriptSequenceBase::UnLoadSequence (or its process ending)

void Game::stopSequence() {
    if (!sequence) return;
    Sequence* old = sequence.get();
    old->stop();   // its callbacks may start the next one
    if (sequence.get() == old) retireSequence();
}

void Game::updateSequence() {
    retiredSequences_.clear();
    // cSequenceManager::Update: BPressed is any of the pad's face buttons (0xC03) going down
    const HostPad& pad = Host_Pad();
    const bool face = pad.connected && (pad.a || pad.b || pad.x || pad.y);
    const bool tapped = seqTap_ || (face && !seqPadDown_), skip = seqSkip_ || seqSkipEarly_;
    seqPadDown_ = face;
    seqTap_ = seqSkip_ = false;
    if (!sequence) {
        if (!cutscene) seqSkipEarly_ = false;
        seqCamera.tick();   // (a first camera on its way: setFirstCamera)
        return;
    }
    seqSkipEarly_ = false;
    bool held = false;
    if (!scriptedInput) {   // the touch held down: Space or the left mouse button
        const Uint8* ks = SDL_GetKeyboardState(nullptr);
        held = ks[SDL_SCANCODE_SPACE] || (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON(SDL_BUTTON_LEFT));
    }
    Sequence* seq = sequence.get();
    const bool running = seq->update(tapped, held, skip, false);
    if (sequence.get() != seq) return;   // a callback started another sequence
    if (!running) { retireSequence(); return; }
    comic.process(*seq);
    seqCamera.tick();
}

bool Game::cutsceneKey(int k) {
    if (!sequence) {   // PC: a script's cutscene waiting for its sequence: Escape skips that, not the PDA over it
        if (!cutscene || k != SDL_SCANCODE_ESCAPE) return false;
        seqSkipEarly_ = true;
        return true;
    }
    if (k == SDL_SCANCODE_ESCAPE) { seqSkip_ = true; return true; }   // the pad's Start: skips to the end
    if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER || k == SDL_SCANCODE_SPACE || k == SDL_SCANCODE_F) {
        seqTap_ = true;   // cTouchScreen::SingleClicked / the B button
        return true;
    }
    return false;
}

void Game::gameCamera(int32_t eye[3], uint16_t& yaw, uint16_t& pitch) const {
    if (player.dead || arrested_) {
        std::copy(deathEye_, deathEye_ + 3, eye);
        yaw = deathYaw_;
        pitch = deathPitch_;
    } else if (minigameCam.active()) {
        minigameCam.position(eye);
        yaw = minigameCam.yaw();
        pitch = minigameCam.pitch();
    } else if (playerCar >= 0) {
        carCam.position(eye);
        yaw = carCam.yaw();
        pitch = carCam.pitch();
    } else if (scope.active) {
        std::copy(scope.pos, scope.pos + 3, eye);
        yaw = scope.yaw;
        pitch = 0xC000;
    } else {
        camera.position(eye);
        yaw = camera.yaw;
        pitch = camera.pitch();
    }
}

bool Game::topScreenCamera(int32_t reference[2], bool& sniper, int16_t& fov) const {
    // gameCamera's cameras: the death and arrest camera, cMinigameCam and the sequence cameras are not followers the
    // port knows the entity of
    if (player.dead || arrested_ || minigameCam.active() || seqCamera.active) return false;
    sniper = playerCar < 0 && scope.active;
    fov = scope.fov;
    const int32_t* at = sniper ? view.pos : playerCar >= 0 ? cars[playerCar].pos : player.pos;
    reference[0] = at[0];
    reference[1] = at[1];
    return true;
}

void Game::renderCutscene(int W, int H) {
    if (comic.hidesWorld()) {   // cRenderWorld::DisableRendering: nothing of the city around the panels
        Hud_Begin(W, H);
        Hud_Rect(0, 0, (float)W, (float)H, 0x000000FFu);
        Hud_End();
    }
    comic.render(W, H);
}

// ---- the sinking car minigame (sinkingcar.h) ----

bool Game::startSinkingCar(int style, std::function<void(bool)> done) {
    sinkingCar.playSfx = [](int sample, int volume) { TheSound().playHud(sample, volume); };
    sinkingCar.fade = [this](bool toBlack, int frames) { if (toBlack) screenFade.toBlack(frames); else screenFade.in(frames); };
    sinkingCar.fading = [this] { return screenFade.fading(); };
    sinkingCar.splash = [this] {   // CreateWaterExplosion: explosion 8 at the player (or their vehicle), z -7.5
        int32_t at[3];
        focus(at);
        at[2] = -0x7800;
        const int32_t still[3] = {0, 0, 0};
        addWaterSplash(at, 8, still, -1);
    };
    const bool started = sinkingCar.start(dataDir, style, [this, done](bool escaped) {
        hudText.appFinished();
        if (!escaped) {   // state 5: SetHealth(0), cStatsManager::IncFishesFed
            player.takeDamage(1000, true);
            stats.incFishesFed();
        }
        if (done) done(escaped);
    });
    // cSinkingCarApp::ProcessIntro (or Process), once its backgrounds are loaded: cMinigameCam 10 units along the
    // view's left (qword_47F010), the app's own camera until a script restores the player's (EndCutscene)
    // cSinkingCarApp::Init (the car's branch): HUDImpl::DisplayHelp(0x19C, font 0, frames 999999999, showNow, clear,
    // false, no callback, h 1, v 3), with the app of type 0x55 (its cPdaApp +0x144) running.
    // Not ported: HUDText::AddHelpToBrief, the mission brief entry the player reads (its cScriptTextTree is not in
    // the port).
    // Not ported: the MissionText fallback, taken when GetNumberOfGlobalStrings is below 0x19C (MissionText, index
    //   id - count - 1); a text that is not there is not shown.
    if (started) {
        const std::u16string help = mainText(0x19C);
        sinkingCar.setHelp(help, [this](const std::u16string& text) {
            hudText.displayHelpAligned(text, 999999999u, true, true, nullptr, 1, 3, 0x55);
        });
        startMinigameCam(-0xA000);
    }
    return started;
}

// ---- missions (mission.h) ----

bool Game::startMission(const std::string& name, const std::string& scene) {
    std::unique_ptr<Mission> m = Mission_Create(name);
    if (!m) { std::fprintf(stderr, "no mission %s\n", name.c_str()); return false; }
    if (!scene.empty() && !m->testScene(scene)) { std::fprintf(stderr, "%s has no scene %s\n", name.c_str(), scene.c_str()); return false; }
    mission = std::move(m);
    // mission launch cleans up an active non-purchasing safehouse handler, and leaves the structure owing the world
    // its defaults when the mission is over
    actStructure.launchMission(*this, mission->id());
    script.timeFrozen = false;   // (one ended from outside in its cutscene left the clock stopped)
    mission->start(*this);
    return true;
}

// cActStructure::UnloadCurrentMission's HUDImpl::DisplayWinLose(id, 0, font 5, frames, true, true, false)
void Game::showWinLose(const std::u16string& text, int frames) {
    hudText.displayWinLose(text, 5, (unsigned)frames, true, true);
}

void Game::showObjective(const std::u16string& text, int frames) {
    // (the player's +0x118A, a cutscene running, with the camera's bars +0x108D coming in or +0x1090 out in full)
    const bool inBorder = cutscene && (widescreen.dir > 0 || widescreen.amount == 1.f);
    hudText.displayObjective(text, (unsigned)frames, true, inBorder, cutscene);
}

void Game::addBlip(const int32_t pos[3], uint32_t rgba, int id, int marker) {
    removeBlip(id);
    blips.push_back({{pos[0], pos[1], pos[2]}, rgba, id});
    RadarBlip& b = blips.back();
    b.marker = (int8_t)marker;
    b.topScreen = marker == 1 || marker == 5;   // sMarker3D's and sMarkerChevron's constructors
    if (id < kPluginBlips) {   // iPosition::iPosition: sprite 106; it pops in after the blips made just before it
        b.sprite = 106;
        b.appear = b.appearTop = (int16_t)(-0x2000 - blipStagger_);
        b.spriteScale = 0x1000;
        const int next = blipStagger_ + 0x19A;   // cAreaManager::IncrementBlipScaleStagger
        blipStagger_ = (int16_t)(next < 0x3000 ? next : 0x3000);
    }
}

void Game::stepBlips() {
    if (blipStagger_ >= 1) blipStagger_ = (int16_t)(std::max<int>(blipStagger_, 0x19A) - 0x19A);   // cAreaManager::Process
    // (iPosition::DrawBlip's pop-in runs in GameplayHud::processBlips, with the rest of DrawBlip)
}

void Game::addChevron(const int32_t pos[3], uint32_t rgba, int id, int degrees, int type, int palette, int style,
                      int32_t size) {
    addBlip(pos, rgba, id, 5);
    RadarBlip& b = blips.back();
    b.markerColour = (uint8_t)(palette - 5);
    b.palette = (uint8_t)palette;   // ChangeBlipStyle(.., palette, style, 1, false): SetColour(palette - 5)
    if ((uint32_t)style <= 3) { // ChangeBlipStyle leaves these flags unchanged for all other unsigned styles.
        b.inWorld = !(style & 1);
        b.onRadar = b.topScreen = (3u >> style) & 1;   // SetBlip, SetRenderTopScreen
    }
    b.markerAngle = (int16_t)((degrees - 180) * 0xB6);   // Marker::SetAngle(degrees - 180)
    b.chevronType = (uint8_t)type;
    b.markerSize = size;
}

void Game::removeBlip(int id) {
    blips.erase(std::remove_if(blips.begin(), blips.end(), [id](const RadarBlip& b) { return b.id == id; }), blips.end());
}

std::u16string Game::mainText(int id) const {
    if (id < 0 || id >= (int)mainText_.size()) return {};
    std::u16string s = mainText_[id];
    while (!s.empty() && s.back() == 0) s.pop_back();
    return s;
}

std::u16string Game::pdaCoText(uint16_t id) const {   // e_pda_co.gxt (AppText PDA_CO): contact address strings
    if (id >= pdaCoText_.size()) return {};
    std::u16string s = pdaCoText_[id];
    while (!s.empty() && s.back() == 0) s.pop_back();
    return s;
}

// e_pda.gxt (AppText "PDAText") by GLOBAL id: the table is keyed from 0x52f, so index = gid - 0x52f. Used for the
// cPdaHelpManager contextual-help tips (e.g. home 0x618 -> index 0xe9). Returns empty if the id is out of range.
std::u16string Game::pdaText(uint16_t gid) const {
    if (gid < 0x52f) return {};
    const size_t idx = (size_t)(gid - 0x52f);
    if (idx >= pdaText_.size()) return {};
    std::u16string s = pdaText_[idx];
    while (!s.empty() && s.back() == 0) s.pop_back();
    return s;
}

// cCamera::DrawWideScreenBars: two 1024 x 133 quads, at y 0 and 643, in OrthoCorrectionBeforeRender's mode 0x20 (the
// 1024 x 768 space at the screen's width a unit, about the screen's middle; y up)
void Game::renderWidescreenBars(int W, int H) const {
    if (widescreen.amount <= 0.f || W <= 0 || H <= 0) return;
    const double s = W / 1024.0;
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT | GL_VIEWPORT_BIT);
    glViewport(0, 0, W, H);
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_FOG);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0.0, 1024.0, 384.0 - H / (2 * s), 384.0 + H / (2 * s), 0.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.f, 0.f, 0.f, widescreen.amount);
    for (float y : {0.f, 643.f}) {
        glBegin(GL_TRIANGLE_STRIP);
        glVertex2f(0.f, y); glVertex2f(1024.f, y); glVertex2f(0.f, y + 133.f); glVertex2f(1024.f, y + 133.f);
        glEnd();
    }
    glColor4f(1, 1, 1, 1);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glPopAttrib();
}

void Game::renderMissionHud(int W, int H) {
    // Uses upstream's ScreenFade::renderColour (byte-quantized level, black or white via mode_), matching the
    // ScreenFade merge in mission.h; our fork's alpha*255 + `white`-flag path was dropped with that struct.
    if (const uint32_t colour = screenFade.renderColour()) { // Render truncates level >>8, rather than alpha*255
        Hud_Begin(W, H);
        Hud_Rect(0, 0, (float)W, (float)H, colour);
        Hud_End();
    }
    renderWidescreenBars(W, H);   // (cPda::Render: under every sprite list)
}

// cPda::Render's order: cHudApp::Render draws the radar in the first pass, before the first list of sprites, so the help
// box, the objective and the zone's name lie over the radar
void Game::renderHudAndText(int W, int H, bool hudShown) {
    controllerInstructions.render(dataDir, W, H);   // (cGame::Render: before cPda::Render)
    Hud_Begin(W, H);
    if (hudShown) gameplayHud.render(*this, W, H);
    HudText::RenderSprites(W, H);   // the Gfx2d sprites: the objective line, the help box, the win/lose line
    Hud_Begin(W, H);
}

// ---- script props ----

Game::ScriptProp* Game::scriptProp(int id) {
    for (ScriptProp& p : scriptProps) if (p.id == id) return &p;
    return nullptr;
}

void Game::removeScriptProp(int id) {
    scriptProps.erase(std::remove_if(scriptProps.begin(), scriptProps.end(), [id](const ScriptProp& p) { return p.id == id; }),
                      scriptProps.end());
}

void Game::renderScriptProps() {
    script::RenderProps(*this);
    for (const ScriptProp& p : scriptProps) {
        const Model* m = props.model(p.prop);
        if (!m) continue;
        // SimpleMover::SetHeading turns clockwise: a model's nose is its +y and points along (sin h, cos h)
        // (cPreIntro's plane at heading 0 leaves its contrails to the south; cPlaneLand's at 225 degrees flies
        // south-west). The pitch turns the nose about the model's x axis; a negative pitch lifts it (the flare).
        const float h = p.heading * 3.14159265f / 32768.f, a = -p.pitch * 3.14159265f / 32768.f;
        const float c = std::cos(h), s = std::sin(h), ca = std::cos(a), sa = std::sin(a);
        const float M[16] = {c, -s, 0, 0,
                             s * ca, c * ca, sa, 0,
                             -s * sa, -c * sa, ca, 0,
                             p.pos[0] / 4096.f, p.pos[1] / 4096.f, p.pos[2] / 4096.f, 1};
        PropLibrary::drawModel(*m, M);
    }
}

Vehicle::Controls Game::carControls(Vehicle& car) {
    const auto order = directControls.find(car.uid);
    if (order != directControls.end()) {   // cAITaskHub::Process runs only the top thread's task
        Vehicle::Controls y;
        if (order->second.process(car, frame, y)) directControls.erase(order);
        return y;
    }
    const auto go = carGoTos.find(car.uid);
    if (go != carGoTos.end()) {
        Vehicle::Controls y;
        if (go->second.process(*this, car, car.scriptSpeed, y)) {
            // the hub is empty: cVehicle::ApplyDefaultOrders. A car no script holds wanders (the roll is its speed, 5 for
            // any of the twenty), one that is held or dead is idle
            // Not ported: cEnforcerWanderRoads for a law vehicle there, and the pretended wanted level (+0x9A4) that makes a
            // held car wander (see script/vehicle.h: Vehicle::SetPursuitStatus)
            if (car.scriptRefs || car.dead()) carGoTos.erase(go);
            else setCarWandering(car, 0x41B, 0x1000, ((int)Rand16Critical(0x14) + 0x21C) / 100);
        }
        return y;
    }
    const auto it = scriptCarControls.find(car.uid);
    return it != scriptCarControls.end() ? it->second : traffic.controls(car.uid);
}

void Game::setStop(Vehicle& car, bool now) {
    if (now) {
        car.deadStop();
        carGoTos.erase(car.uid);
        directControls.erase(car.uid);
        scriptCarControls[car.uid] = Vehicle::Controls{};   // cIdle
    } else {
        carGoTos.erase(car.uid);   // (thread 0's order, the goto, gives way)
        directControls.insert_or_assign(car.uid, DirectVehicleControl(DirectVehicleControl::Stop, 0, car));
    }
}

void Game::setTempAction(Vehicle& car, DirectVehicleControl::Action action, uint32_t frames) {
    directControls.insert_or_assign(car.uid, DirectVehicleControl(action, frames, car));
}

void Game::clearCarOrders(const Vehicle& car) {
    directControls.erase(car.uid);
    carGoTos.erase(car.uid);
    scriptCarControls.erase(car.uid);
}

VehicleGoTo& Game::newCarGoTo(Vehicle& car) {
    const auto direct = directControls.find(car.uid);
    if (direct != directControls.end() && direct->second.action() == DirectVehicleControl::Stop) directControls.erase(direct);
    scriptCarControls.erase(car.uid);
    traffic.forget(car.uid);
    car.setToPhysics(true);
    car.engineOn = true;   // (the port's engine switch also cuts the gas: a car under orders runs)
    return carGoTos[car.uid];
}

bool Game::setCarWandering(Vehicle& car, uint32_t flags, int32_t factor, int speed) {
    const auto go = carGoTos.find(car.uid);
    if (!traffic.setWandering(*this, car, flags, factor, speed, go != carGoTos.end() ? go->second.carState().recovery : DrivingRecovery{}))
        return false;
    const auto direct = directControls.find(car.uid);
    if (direct != directControls.end() && direct->second.action() == DirectVehicleControl::Stop) directControls.erase(direct);
    carGoTos.erase(car.uid);
    scriptCarControls.erase(car.uid);
    car.scriptSpeed = (uint8_t)speed;
    car.engineOn = true;
    return true;
}
