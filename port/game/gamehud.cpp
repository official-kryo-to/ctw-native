// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "gamehud.h"
#include "game.h"
#include "hud.h"
#include "sound.h"
#include "gfx/assets.h"
#include "os/datafile.h"
#include "os/gamefs.h"
#include "os/os.h"
#include "os/pak.h"
#include <glad/gl.h>
#include <stb_image.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float pi = 3.14159265358979323846f;
void disc(float x, float y, float r) {
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(x, y);
    for (int i = 0; i <= 64; ++i) {
        const float a = i * (2.f * pi / 64.f);
        glVertex2f(x + std::sin(a) * r, y + std::cos(a) * r);
    }
    glEnd();
}
void meterArc(float x, float y, float inner, float outer, int value, float side) {
    // RenderRadar mirrors its health fan for armour; both fill from twelve towards six.
    const int steps = (std::clamp(value, 0, 127) * 0x20420) >> 19;
    glBegin(GL_TRIANGLE_STRIP);
    for (int i = 0; i <= steps; ++i) {
        const float a = i * (2.f * pi / 64.f);
        const float s = std::sin(a), c = std::cos(a);
        glVertex2f(x + side * s * inner, y - c * inner);
        glVertex2f(x + side * s * outer, y - c * outer);
    }
    glEnd();
}
// cHudApp::SyncRadarToWantedState, as cHudApp::Process does it every frame: steady blue while wanted, blue and red
// once two stars are lit or a pursuing cop has seen the player
int wantedFlashStyle(const WantedManager& w, uint32_t frame) {
    if (!w.ok() || w.onProbation() || !w.actualLevel()) return 0;
    return w.starsLit() > 1 || w.showCopIndicator(frame) ? 5 : 1;
}
float wantedStarsPosX(int width, int height, int& virtualWidth) {   // WANTED_STARS_POS_X from cMiniHud::Init
    virtualWidth = height ? 3 * width * 256 / height : 1024;
    const int extra = (virtualWidth - 0x400) >> 1;
    return (float)(extra + 0x37C) - 0.125f * (float)(extra + extra + 0x400);
}
TakedownHud::ProjectResult projectTakedownVehicle(uint32_t uid, int& sx, int& sy, void* ctx) {
    const Game& g = *static_cast<const Game*>(ctx);
    for (const Vehicle& v : g.cars) {
        if (v.uid != uid) continue;
        const int w = (int)OS_ScreenGetWidth(), h = (int)OS_ScreenGetHeight();
        const int virtualWidth = h ? 3 * w * 256 / h : 1024;
        const float p[3] = {v.pos[0] / 4096.f, v.pos[1] / 4096.f, v.pos[2] / 4096.f};
        float out[2];
        if (!g.worldToScreen(p, virtualWidth, 768, out)) return TakedownHud::ProjectResult::OffScreen;
        sx = (int)out[0];
        sy = (int)out[1];
        return TakedownHud::ProjectResult::Projected;
    }
    return TakedownHud::ProjectResult::Missing;
}
}

bool GameplayHud::init(const std::string& dir) {
    shutdown();
    std::vector<uint8_t> directory, map, defs, png;
    uint16_t gameDir[23];
    if (!Assets_Pak().read(0, directory) || directory.size() < sizeof gameDir) return false;
    std::memcpy(gameDir, directory.data(), sizeof gameDir);
    if (!Assets_Pak().read(gameDir[22], map) || !map_.load(map)) return false;
    GameFs fs;
    if (!fs.open(dir) || !fs.read("SS_AlwaysLoaded.bin", defs) || !sprites_.parse(defs) ||
        !Data_ReadAll(dir + "/ss_alwaysloaded.png", png)) return false;
    int channels;
    auto* pixels = stbi_load_from_memory(png.data(), (int)png.size(), &textureWidth_, &textureHeight_, &channels, 4);
    if (!pixels) return false;
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, textureWidth_, textureHeight_, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    stbi_image_free(pixels);
    return true;
}

void GameplayHud::shutdown() {
    if (texture_) glDeleteTextures(1, &texture_);
    texture_ = 0;
    textureWidth_ = textureHeight_ = 0;
    sprites_ = SpriteSet{};
    map_ = RadarMap{};
}

void GameplayHud::sprite(int index, float x, float y, float scale, float angle, float alpha, uint32_t tint) const {
    if (index < 0 || index >= (int)sprites_.sprites().size()) return;
    const SpriteDef& d = sprites_.sprites()[index];
    const float w = d.w + 1.f, h = d.h + 1.f; // cSprite::CalculateVerts includes the last stored pixel.
    if ((d.x + w) * 2 > textureWidth_ || (d.y + h) * 2 > textureHeight_) return;
    const float c = std::cos(angle), s = std::sin(angle);
    const float vx[4] = {-(float)d.offX, w - d.offX, w - d.offX, -(float)d.offX};
    const float vy[4] = {-(float)d.offY, -(float)d.offY, h - d.offY, h - d.offY};
    const float u[4] = {d.x * 2.f, (d.x + w) * 2.f, (d.x + w) * 2.f, d.x * 2.f};
    const float v[4] = {d.y * 2.f, d.y * 2.f, (d.y + h) * 2.f, (d.y + h) * 2.f};
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glColor4f((tint >> 24) / 255.f, (tint >> 16 & 0xFF) / 255.f, (tint >> 8 & 0xFF) / 255.f, (tint & 0xFF) / 255.f * alpha);
    glBegin(GL_QUADS);
    for (int i = 0; i < 4; ++i) {
        glTexCoord2f(u[i] / textureWidth_, v[i] / textureHeight_);
        glVertex2f(x + (vx[i] * c - vy[i] * s) * scale, y + (vx[i] * s + vy[i] * c) * scale);
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// cHudApp::Process's steps, once per game frame (whether or not a frame is drawn): the radar's flashing
// (cRadar::Render / RenderRadar), the wanted stars (cMiniHud::ProcessWantedRating, cSprite::RefreshSprite) and the
// money (cCashMeter::Process)
void GameplayHud::process(Game& game) {
    if (game.frame == flashFrame_) return;
    flashFrame_ = starFrame_ = cashFrame_ = game.frame;
    processBlips(game);
    flash_.setStyle(wantedFlashStyle(game.wanted, game.frame), 0xC);
    const int wasFlashing = flash_.style();
    flash_.process();
    if (flash_.style() == 1 && wasFlashing != 1) gEventManager().event(game.playerListener.radarBlue);
    flash_.stepTint();
    const WantedManager& w = game.wanted;
    if (w.ok()) {
        for (float& s : starScale_) {
            if (s > 1.f) s = std::max(s - 0x199 / 4096.f, 1.f);
            else if (s < 1.f) s = std::max(s, 0x199 / 4096.f) - 0x199 / 4096.f;
        }
        const int level = w.actualLevel();   // GetStarDisplayLevel
        if (level != starLevel_) {
            for (int i = 0; i < level && i < 6; ++i) starScale_[i] = i < starLevel_ ? 1.f : 2.f;
            for (int i = level; i < 6; ++i) if (starScale_[i] != 0.f) starScale_[i] = 0xE66 / 4096.f;
            starLevel_ = level;
        }
        const bool flashing = w.starsFlashing();
        if (flashing && !wasFlashing_) { flashCount_ = 0; flashOn_ = true; }   // SetFlashing(true)
        else if (flashing && flashCount_++ > 5) { flashCount_ = 0; flashOn_ = !flashOn_; }
        wasFlashing_ = flashing;
        // cMiniHud::Process: cTakedownHud::ProcessAfterMiniHud, Show(star0 visible or flashing), then cSprite::RefreshSprite
        int virtualWidth = 1024;
        const float x0 = wantedStarsPosX((int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight(), virtualWidth);
        const int litCount = w.starsLit() + (takedown_.shouldOneMoreStarBeLit() ? 1 : 0);
        const bool star0Hidden = takedown_.shouldLastStarBeInvisibleDueToFlashing() && litCount == 1;
        const bool star0Active = !game.cutscene && w.actualLevel() > 0 && !star0Hidden;
        takedown_.processAfterMiniHud(game.wanted, x0, virtualWidth, projectTakedownVehicle, &game, game.cutscene);
        takedown_.show(star0Active);
        takedown_.refreshSprites();
    }
    if (cash_.step(game.money)) TheSound().playHud(0x193, 0x14);
}

void GameplayHud::render(const Game& game, int width, int height) const {
    if (!texture_ || width <= 0 || height <= 0 || !map_.columns()) return;
    // The normal phone radar uses 150 HUD units. Like GetRadarLeft, anchor it to the left edge as aspect changes.
    // cRadar's projection is the 768-high PDA space, with its y=448 offset converted back to top-left pixels.
    const float k = height / 768.f, diameter = 150.f;
    const float cx = (70.f + diameter * .5f) * k, cy = (10.f + diameter * .5f) * k;
    const float radius = diameter * .49f * k, rim = diameter * .54f * k;
    int32_t pos[3]; game.focus(pos);
    float mx, my;
    RadarMap::worldToMap(pos, mx, my);
    const uint16_t yaw = rotation_ ? game.cameraYaw() : 0;
    const RadarProjection projection(yaw);
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_CURRENT_BIT | GL_TEXTURE_BIT);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_ALPHA_TEST);
    sprite(114, cx, cy, (diameter / 118.f) * k);
    glColor4f(0, 0, 0, .4f);
    disc(cx, cy, rim);
    glColor4f(.32f, .48f, .32f, 1.f);
    meterArc(cx, cy, radius, rim, game.player.health, -1.f);
    glColor4f(.2f, .44f, .61f, 1.f);
    meterArc(cx, cy, radius, rim, game.player.armour, 1.f);

    // Isolate the map in a circular stencil; never reuse or overwrite the world's depth buffer.
    glEnable(GL_STENCIL_TEST);
    glStencilMask(0xff);
    glClearStencil(0);
    glClear(GL_STENCIL_BUFFER_BIT);
    glStencilFunc(GL_ALWAYS, 1, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    disc(cx, cy, radius);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilMask(0);
    glStencilFunc(GL_EQUAL, 1, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glColor4f(.02f, .1f, .13f, 1.f);
    disc(cx, cy, radius);

    float tint[3];
    flash_.tint(tint);
    const float reach = diameter * .5f;
    const int firstCol = (int)std::floor((mx - reach - map_.originX()) / 256.f);
    const int lastCol = (int)std::floor((mx + reach - map_.originX()) / 256.f);
    const int firstRow = (int)std::floor((my - reach - map_.originY()) / 256.f);
    const int lastRow = (int)std::floor((my + reach - map_.originY()) / 256.f);
    for (int row = firstRow; row <= lastRow; ++row) {
        for (int col = firstCol; col <= lastCol; ++col) {
            int id = map_.texture(col, row);
            if (id < 0) id = map_.defaultTexture();
            const unsigned tex = id < 0 ? 0 : Assets_Texture(id);
            if (!tex) continue;
            const float x0 = map_.originX() + col * 256.f - mx, y0 = map_.originY() + row * 256.f - my;
            const float px[4] = {x0, x0 + 256, x0 + 256, x0}, py[4] = {y0, y0, y0 + 256, y0 + 256};
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, tex);
            // RenderRadar premultiplies the tint by the map's 0.75 alpha
            glColor4f(.75f * tint[0], .75f * tint[1], .75f * tint[2], .75f);
            glBegin(GL_QUADS);
            for (int v = 0; v < 4; ++v) {
                glTexCoord2f(v == 1 || v == 2 ? 1.f : 0.f, v >= 2 ? 1.f : 0.f);
                float x, y;
                projection.mapOffset(px[v], py[v], x, y);
                glVertex2f(cx + x * k, cy + y * k);
            }
            glEnd();
        }
    }
    glDisable(GL_TEXTURE_2D);
    {   // RenderMapTexturedAndGPS: cGPS::Render, in the 768-high screen with y up, inside the radar's mask
        std::vector<std::vector<GpsRoute::Vertex>> strips;
        float rgba[4];
        game.gps.render(strips, rgba);
        if (!strips.empty()) glColor4f(rgba[0], rgba[1], rgba[2], rgba[3]);
        for (const auto& strip : strips) {   // cGlInterface::DrawTristrip
            glBegin(GL_TRIANGLE_STRIP);
            for (const GpsRoute::Vertex& v : strip) glVertex2f(v[0] * k, (768 - v[1]) * k);
            glEnd();
        }
    }
    glDisable(GL_STENCIL_TEST);
    const int16_t heading = game.playerCar >= 0 ? game.cars[game.playerCar].heading() : game.player.heading();
    sprite(108, cx, cy, k, (int16_t)(heading - yaw) * (2.f * pi / 65536.f));
    int32_t north[3] = {pos[0], pos[1] + 200 * 4096, pos[2]};
    float nx, ny;
    projection.worldOffset(north, pos, nx, ny, diameter * .5f);
    sprite(107, cx + nx * k, cy + ny * k, k);
    glDisable(GL_TEXTURE_2D);
    for (const RadarBlip& b : game.blips) {   // a plugin's blip: a dot in its colour, at the edge when far
        if (!b.onRadar) continue;
        if (b.sprite >= 0) {   // iPosition::DrawBlip's sprites, placed by processBlips (in the 1024 wide screen)
            const uint16_t c = game.markers.paletteColour(b.palette);   // ColourSpriteBlips: alpha 0xF8
            const uint32_t tint = (uint32_t)((c & 0x1F) << 3) << 24 | (uint32_t)((c >> 5 & 0x1F) << 3) << 16 |
                                  (uint32_t)((c >> 10 & 0x1F) << 3) << 8 | 0xF8u;
            const int extra = RadarProjection::kLeft - RadarProjection::radarLeft(width, height);
            if (b.radarShown && b.spriteScale != 0)
                sprite(b.sprite, (float)((b.radarAt[0] >> 12) + extra) * k, (float)(b.radarAt[1] >> 12) * k,
                       k * b.spriteScale / 4096.f, 0.f, 1.f, tint);
            if (b.topShown && b.spriteScaleTop != 0)
                sprite(b.sprite, (float)((b.topAt[0] >> 12) + extra) * k, (float)(b.topAt[1] >> 12) * k,
                       k * b.spriteScaleTop / 4096.f, 0.f, 1.f, tint);
            continue;
        }
        float bx, by;
        const float markerRadius = b.label[0] ? (b.label[1] ? 11.f : 8.f) : 5.f;
        projection.worldOffset(b.pos, pos, bx, by, diameter * .49f - markerRadius - 1.5f);
        const float x = cx + bx * k, y = cy + by * k;
        glColor4f(0, 0, 0, .8f);
        disc(x, y, (markerRadius + 1.5f) * k);
        glColor4ub((GLubyte)(b.colour >> 24), (GLubyte)(b.colour >> 16), (GLubyte)(b.colour >> 8), 255);
        disc(x, y, markerRadius * k);
        if (b.label[0]) {
            const float width = Hud_TextWidth(b.label, 1.f), height = Hud_LineHeight(1.f);
            const float available = markerRadius * 1.65f * k;
            const float scale = std::min(.75f * k, available / std::max({width, height, 1.f}));
            Hud_Text(x - Hud_TextWidth(b.label, scale) * .5f, y - Hud_LineHeight(scale) * .5f,
                     scale, 0x101010FFu, b.label);
            glDisable(GL_TEXTURE_2D);
        }
    }
    renderWantedStars(game, k, width, height);
    renderTakedownHud(k);
    // Not ported: the number on it from two mails up (cTaskBar::ManageUnreadEmailsString: a text sprite's size)
    if (game.emails.iconVisible())   // cTaskBar::PositionEmailAlertButton: beside the radar
        sprite(game.emails.iconSprite(), (220.f + 15.f + 17.f) * k, (14.f + 17.f) * k, 2.25f * k);
    renderCash(game, k);
    glPopAttrib();
}

namespace {
// iPosition::DrawBlip's pop-in, for the radar sprite (+0x40) and again for the top-screen one (+0x42): `appear`
// moves towards the target (+0x44), and the sprite's scale is set from it in every case but one
void animateBlip(int16_t& appear, int16_t& scale, int16_t target) {
    if (appear == target) return;
    int32_t w = appear;
    if (w <= -0x2001) {   // waiting its turn: not shown
        scale = 0;
        w = (uint32_t)w > 0xFFFFDE66u ? 0 : w + 0x199;
    } else if (w <= 0) {   // growing: 0.7, 1.4 ..
        const int32_t t = (int32_t)((uint32_t)w - 0xB33u);
        if ((uint32_t)t > 0xFFFFDFFFu) {
            scale = (int16_t)(0xB33 - w);
            w = t;
        } else {
            scale = (int16_t)(w = 0x2000);
        }
    } else {   // shrinking back from 2 to the target
        if (target >= w) return;
        const int32_t t = w - 0x333;
        scale = (int16_t)(w = t > target ? t : target);
    }
    appear = (int16_t)w;
}
}   // namespace

// cAreaManager::RenderRadarBlips (from cRadar::Render, radar mode 0): every iPosition with its blip on (+0x12) that is
// not in the 30 frames after leaving the radar is drawn - iPosition::DrawBlip, here for the blips with a sprite
// Not ported: iPosition::DrawBlip's second sprite (+0x47, +0x30 and +0x38, which follows the first: the port's blips have one)
// Not ported: cRadar::DrawBlipToRadar's click on a blip (Gui::cMapApp::PlotRouteFromDoubleClick, the PDA's map) and its radar modes other than 0
// Not ported: cMiniHud::OverideHudOffInCutscene (with it a cutscene keeps its top-screen blips; the port's cutscenes never set it)
void GameplayHud::processBlips(Game& game) {
    const int screenWidth = (int)OS_ScreenGetWidth(), screenHeight = (int)OS_ScreenGetHeight();
    const bool topSetting = (game.saveGame.codeSection()[0xE] >> 6 & 1) != 0;   // the settings' bit 22
    const RadarProjection projection(rotation_ ? game.cameraYaw() : 0);
    const int left = RadarProjection::radarLeft(screenWidth, screenHeight);
    int32_t focus[3];
    game.focus(focus);
    int32_t reference[2] = {0, 0};
    bool sniper = false;
    int16_t fov = 0;
    const bool camera = game.topScreenCamera(reference, sniper, fov);
    for (RadarBlip& b : game.blips) {
        if (b.sprite < 0) continue;   // (a plugin's dot is not an iPosition)
        if (!b.onRadar) {   // iPosition::RemoveBlip / SetBlip(false): the sprites go
            b.spritesMade = b.radarShown = b.topShown = false;
            continue;
        }
        if (b.cooldown > 0) {
            --b.cooldown;
            continue;
        }
        if (!b.spritesMade) {   // iPosition::SetupSprites: the sprites start at the target scale
            b.spritesMade = true;
            b.spriteScale = b.spriteScaleTop = b.scaleTarget;
        }
        animateBlip(b.appear, b.spriteScale, b.scaleTarget);
        // cRadar::DrawBlipToRadar(sprite, pos, longRange, false): with the top-screen setting on and the normal
        // radar the blip is not drawn on it
        bool result = false;
        b.radarShown = false;
        if (!topSetting) {
            int32_t at[2];
            result = projection.blipSpace(b.pos, focus, b.longRange, at);
            if (result) {
                RadarProjection::screenSpace(at, left);
                b.radarAt[0] = at[0];
                b.radarAt[1] = at[1];
                b.radarShown = true;
            }
        }
        if (!result && !b.longRange) {   // off the radar: the sprites go and it is not tried again for 30 frames
            b.cooldown = 0x1E;
            b.spritesMade = b.radarShown = b.topShown = false;
            continue;
        }
        b.topShown = false;
        if (!b.topScreen) continue;   // (+0x11 | cRadar +0xC39, which cHudApp::Init's mode 0 start leaves clear)
        animateBlip(b.appearTop, b.spriteScaleTop, b.scaleTarget);
        // cRadar::DrawBlipToTopScreen(sprite, pos, true): only with the setting on, and not in a cutscene; the camera
        // answers where the point is and the widescreen bars hide it
        if (!topSetting || game.cutscene || !camera) continue;
        const SpriteDef* def = (size_t)b.sprite < sprites_.sprites().size() ? &sprites_.sprites()[b.sprite] : nullptr;
        const int32_t size[2] = {def ? (int32_t)((uint32_t)def->w << 12) : 0,
                                 def ? (int32_t)((uint32_t)def->h << 12) : 0};
        int32_t at[2];
        const bool onScreen = projection.topScreenSpace(b.pos, reference, game.view.canSee(b.pos, 0x800), sniper, fov,
                                                        size, true, at);
        if (game.widescreen.amount > 0.f && game.widescreen.dir >= 0) continue;
        if (!onScreen) continue;
        b.topAt[0] = at[0];
        b.topAt[1] = at[1];
        b.topShown = true;
    }
}

void GameplayHud::renderWantedStars(const Game& game, float k, int width, int height) const {
    const WantedManager& w = game.wanted;
    if (!w.ok()) return;
    // cMiniHud::UpdateWantedStars: WANTED_STARS_POS_X from cMiniHud::Init, in the 768-high HUD space; 22 apart at y 12
    int virtualWidth = 1024;
    const float x0 = wantedStarsPosX(width, height, virtualWidth);
    const bool oneMore = takedown_.shouldOneMoreStarBeLit();
    const bool lastInvisible = takedown_.shouldLastStarBeInvisibleDueToFlashing();
    const bool lit = !w.onProbation() || oneMore;
    const int litCount = w.starsLit() + (oneMore ? 1 : 0);
    const int display = w.actualLevel();
    for (int i = 0; i < 6; ++i) {
        if (i >= display) continue;
        if (lastInvisible && i == litCount - 1) continue;
        if (w.starsFlashing() && !flashOn_) continue;
        const float alpha = lit && i >= litCount && i != 0 ? 0.5f : 1.f;   // stars taken down are dimmed
        sprite(lit ? 124 : 125, (x0 + 22.f * i) * k, 12.f * k, k * starScale_[i], 0.f, alpha);
    }
}

void GameplayHud::renderTakedownHud(float k) const {
    // Gui::cTdElemtent sprites (0x7A cop car icon at layer 0xD, 0x79 red cross on top at layer 1)
    for (int i = 0; i < 6; ++i) {
        const TakedownHud::Element& e = takedown_.element(i);
        if (e.car.shown) sprite(0x7A, e.car.x * k, e.car.y * k, k);
        if (e.carCrossed.shown) sprite(0x7A, e.carCrossed.x * k, e.carCrossed.y * k, k);
        if (e.cross.shown) sprite(0x79, e.cross.x * k, e.cross.y * k, k * (e.cross.scale / 4096.f));
    }
    const TakedownHud::Sprite& fc = takedown_.flyCross();
    if (fc.shown) sprite(0x79, fc.x * k, fc.y * k, k * (fc.scale / 4096.f));
}

bool CashMeter::step(int32_t money, bool titleShown) {   // cHudApp::UpdateCash
    if (money == shown_) slide_ = slide_ < 0x28 ? slide_ + 2 : 0x2A;
    else slide_ = std::max(slide_ - 2, 0);
    if (money != shown_) text_ = shown_;   // the text sprite is made again, with the amount shown so far
    // cCashMeter::Process (show: in view without a mission title; count: in view)
    const bool count = slide_ == 0;
    delta_ = false;
    if (money == shown_) return false;
    if (count && target_ != money) { target_ = money; start_ = shown_; progress_ = 0; }
    const int32_t next = shown_ + (progress_ >> 12);
    const bool past = (money > shown_ && next > money) || (money < shown_ && next < money);
    const int32_t value = past ? money : next;
    const int32_t span = target_ - start_;
    progress_ += span > 500000 ? 0x3E8000 : (int32_t)(((int64_t)span << 44) / (span < 5 ? 0x64000 : 0x1F4000) >> 20);
    bool sound = false;
    if (count) {
        sound = value != shown_;   // cAudioManager::PlayHudSfx(0x193, 0x14)
        shown_ = value;
    }
    delta_ = count && !titleShown && money != shown_;
    return sound;
}

int32_t CashMeter::widthTemplate(int32_t shown) {   // UpdateCash's thresholds (from a million up it stays at 1000000)
    if (shown > 99999999) return 10000000;
    if (shown > 99999) return shown > 999999 ? 1000000 : 100000;
    if (shown > 9999) return 10000;
    if (shown > 999) return 1000;
    if (shown > 99) return 100;
    return shown < 10 ? 0 : 10;
}

void GameplayHud::renderCash(const Game& game, float k) const {
    if (cash_.slide() >= 0x2A && !cash_.delta()) return;
    // font 5 is the game's large font and font 3 its small one; the port draws both with the HUD font
    const float big = 2.f * k, small = 1.5f * k;
    const uint32_t green = 0x00FC84FFu;   // RGB555 0x3F0
    const float x = 280.f * k, y = (8.f - cash_.slide()) * k;
    Hud_Text(x, y, big, green, "$" + std::to_string(cash_.text()));
    if (!cash_.delta()) return;
    const int32_t left = game.money - cash_.shown();
    const float right = x + Hud_TextWidth("$" + std::to_string(CashMeter::widthTemplate(cash_.shown())), big);
    Hud_Text(right + 8.f * k, 12.f * k, small, green, (left < 0 ? "-$" : "+$") + std::to_string(std::abs(left)));
}
