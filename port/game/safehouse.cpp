// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "safehouse.h"
#include "game.h"
#include "os/datafile.h"
#include "os/os.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace {
// Init's first safehouse: where its marker goes (+0x3A0) and its heading (+0x3AC, degrees)
constexpr int32_t kMarker[3] = {0x179A14, 0x16DC2, 0};
constexpr int kHeading = -90;
// its door (qword_4ACB50 / dword_4ACC4C, entry +0x34 = 0): (380.89, 22.90), facing -90 degrees
constexpr int32_t kDoor[3] = {0x17BE3D, 0x16E66, 0};
constexpr int kDoorHeading = -90;
constexpr int kBlip = 0x7000;   // (the marker's id among the radar blips)
constexpr int kSaleBlip = 0x7001, kRadarBlip = 0x7200;

int32_t difference(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
uint64_t distanceSquared(const int32_t a[3], const int32_t b[3], int axes) {
    uint64_t result = 0;
    for (int k = 0; k < axes; ++k) { const int64_t d = difference(a[k], b[k]); result += (uint64_t)(d*d); }
    return result;
}
int32_t distance(const int32_t a[3], const int32_t b[3]) {
    return (int32_t)(uint32_t)std::sqrt((double)distanceSquared(a,b,3));
}
int32_t fastSine(int a) { return (int32_t)(sinf((float)a * 9.587378e-05f) * 4096.f); }
bool screenRatioGreater(float bound) {
    const float width = (float)OS_ScreenGetWidth();
    const float height = (float)OS_ScreenGetHeight();
    return width/height > bound;
}

int16_t angle16(int degrees) { return (int16_t)(degrees * 0xB6); }   // SimpleMover::SetHeading

// SimpleMover::GetHeading: UBFX(Heading(),1,15), multiply 0x2D03, unsigned shift 20.
int headingDegrees(int16_t a) {
    return (int)((((uint32_t)(uint16_t)a >> 1) * 0x2D03u) >> 20);
}

// SetupDoorMarker's angle points from the rotated (0,10) offset back to the safehouse marker.
int doorMarkerDegrees(int heading, const int32_t local[2]) {
    const int16_t a = (int16_t)(((((uint32_t)heading << 12) - 0xB4000u) >> 12) * 0xB6u);
    const int32_t s = fastSine(a), c = fastSine(a+0x4000);
    const int32_t dx = (int32_t)(((int64_t)local[0]*c + (int64_t)local[1]*s) >> 12);
    const int32_t dy = (int32_t)(((int64_t)local[0]*-s + (int64_t)local[1]*c) >> 12);
    const int t = std::clamp((int)(atan2f((float)dx,(float)difference(0,dy))*10430.f),-32768,32767);
    const int32_t v = (int32_t)(int16_t)-t * 0x2D03;
    return (int32_t)((v >> 21) + ((uint32_t)v >> 31));
}
}

Safehouses::Safehouses() {
    // Preserve the existing apartment path when data prepared by an earlier setup has no safehouse table.
    std::copy(kMarker, kMarker+3, initial_[0].marker);
    initial_[0].heading = kHeading;
    initial_[0].status = 3;
    std::copy(kDoor, kDoor+3, doorPos_[0]); doorHeading_[0] = kDoorHeading;
    reset();
}

bool Safehouses::load(const std::string& dataDir) {
    std::vector<uint8_t> bytes;
    return Data_ReadAll(dataDir + "/safehouse_tables.bin", bytes) && load(bytes);
}

bool Safehouses::load(const std::vector<uint8_t>& bytes) {
    const bool placement = bytes.size() == 2048 && !std::memcmp(bytes.data(), "CTWSH003", 8);
    if (!placement && (bytes.size() != 2040 || std::memcmp(bytes.data(), "CTWSH002", 8))) return false;
    Info entries[21];
    std::memcpy(entries, bytes.data()+8, sizeof entries);
    for (int i = 0; i < 21; ++i)
        if (entries[i].index != i || entries[i].status < 1 || entries[i].status > 3 || entries[i].secluded > 1)
            return false;
    std::memcpy(initial_, entries, sizeof entries);
    std::memcpy(doorPos_, bytes.data()+1688, sizeof doorPos_);
    std::memcpy(doorHeading_, bytes.data()+1940, sizeof doorHeading_);
    std::memcpy(saleOffset_, bytes.data()+2024, sizeof saleOffset_);
    std::memcpy(doorOffset_, bytes.data()+2032, sizeof doorOffset_);
    placementLoaded_ = placement;
    if (placement) std::memcpy(placementOffset_, bytes.data()+2040, sizeof placementOffset_);
    count_ = 21; loaded_ = true;
    reset();
    return true;
}

bool Safehouses::initializeGarageLocks(Game& game) {
    if (!loaded_ || !game.scriptGarages.ready()) return false;
    for (int i=0;i<count_;++i) {
        const Info& info = info_[i];
        if ((info.garage[0] || info.garage[1] || info.garage[2]) &&
            !game.scriptGarages.canSetSafehouseLock(info.garage,info.status!=2)) return false;
    }
    for (int i=0;i<count_;++i) {
        const Info& info = info_[i];
        if (info.garage[0] || info.garage[1] || info.garage[2])
            game.scriptGarages.setSafehouseLock(info.garage,info.status!=2);
    }
    // Init repeats locks when overwriting some initial statuses with 3. With no live handlers, removing an
    // already-inactive position does nothing, so replaying each final lock in definition order is equivalent.
    return true;
}

void Safehouses::reset() {
    stopCallbacks();
    state_ = kIdle;
    forced_ = stash_ = false;
    left_ = {};
    waitFrames_ = 0;
    std::copy(std::begin(initial_), std::end(initial_), info_);
    active_ = nearest_ = -1; cursor_ = managerWait_ = saleWait_ = buyWait_ = checkWait_ = 0;
    saleVicinity_ = cleanupWatch_ = false;
    saleProp_.reset(); saleMarker_ = disabled_ = false; salePickup_ = 0;
}

// cSafehouseInfo::Blip
// MERGE-FLAG: our fork's old `void setupDoorMarker` (chevron type 1 at kMarker via the no-arg doorMarkerDegrees)
// was superseded by upstream's rewritten `bool setupDoorMarker` below; our chevron-type-1 fix is carried into it.
void Safehouses::blip(Game& game, int i, bool on, bool nearest) {
    const Info& info = info_[i];
    const bool mission = game.mission && !game.mission->finished();
    if (!on || (mission && info.status != 2) || (mission && game.mission->id() == SaveGame::kKenA01Id)) {
        game.removeBlip(kRadarBlip+i);
        return;
    }
    const int palette = info.status == 2 ? 11 : 9;
    game.addBlip(info.marker, 0xFFFFFFFF, kRadarBlip+i, 4);
    for (RadarBlip& b : game.blips) if (b.id == kRadarBlip+i) {
        b.palette = palette; b.onRadar = b.topScreen = true; b.spriteScale = 0x1000; b.markerColour = (uint8_t)(palette-5);
        b.sprite = 0x74; b.longRange = nearest;
    }
}

// cSafehouseManager::UpdateBlips
void Safehouses::updateBlips(Game& game, bool on) {
    for (int i = 0; i < count_; ++i) if (info_[i].status != 3) blip(game,i,on,i==nearest_);
}

int Safehouses::nearestOwned(const Game& game, bool secludedOnly) const {
    int best = 0;   // (Init's entry zero is the baseline, owned or not)
    if (count_ < 2) return best;
    int32_t bestDistance = distance(info_[0].marker,game.player.pos);
    for (int i = 1; i < count_; ++i) {
        if (info_[i].status != 2 || (secludedOnly && !info_[i].secluded)) continue;
        const int32_t d = distance(info_[i].marker,game.player.pos);
        if (d < bestDistance) { bestDistance = d; best = i; }
    }
    return best;
}

// cSafehouseManager::SetNearestSafehouseBlipped
void Safehouses::setNearestSafehouseBlipped(Game& game, bool on, bool secludedOnly) {
    const int previous = nearest_;
    if (on) {
        const int best = nearestOwned(game,secludedOnly);
        nearest_ = best; // Init's entry zero remains the baseline, even if it is not owned.
        if (previous == best && best != -1) return;
    } else nearest_ = -1;
    updateBlips(game,true);
}

void Safehouses::setupSaleProp() {
    // Not ported: the shared dynamic-prop pool allocation/exhaustion (native script prop storage has no shared pool).
    if (!saleProp_) saleProp_ = std::make_unique<SaleProp>(); // model 0x20: no shapes, infinite mass in the definition.
    saleProp_->proofFlags = (uint16_t)((saleProp_->proofFlags & ~0xAD4B) | 0x294B);
    saleProp_->targetable = false;
    std::copy(current().sign,current().sign+3,saleProp_->position); // SetPosition(false,false).
    saleProp_->heading = angle16(current().signHeading);           // SetHeading(info +0x2C).
}

// cSafehouseHandler::SetupForSaleMarker
void Safehouses::setupForSaleMarker(Game& game, bool on) {
    const Info& info = current();
    const int a = angle16(info.heading);
    const int32_t s = fastSine(a), c = fastSine(a+0x4000);
    // Math's TransformCoords sums the products before shifting (unlike Entity's offset helper).
    salePos_[0] = (int32_t)((uint32_t)info.marker[0] + (uint32_t)(((int64_t)saleOffset_[0]*c + (int64_t)saleOffset_[1]*s)>>12));
    salePos_[1] = (int32_t)((uint32_t)info.marker[1] + (uint32_t)(((int64_t)saleOffset_[0]*-s + (int64_t)saleOffset_[1]*c)>>12));
    salePos_[2] = info.marker[2];
    if (!on) {
        game.removeBlip(kSaleBlip); saleMarker_ = false;
        if (salePickup_) game.pickups.removeWorld(salePickup_);
        salePickup_ = 0;
        return;
    }
    game.addBlip(salePos_,0xFFFFFFFF,kSaleBlip,1);
    for (RadarBlip& b : game.blips) if (b.id == kSaleBlip) {
        b.palette = 9; b.onRadar = b.topScreen = false; b.longRange = true;
        b.markerColour = 4; b.markerSize = 0x3000;
    }
    saleMarker_ = true;
    if (saleProp_) saleProp_->proofFlags = (uint16_t)((saleProp_->proofFlags & ~0xAD4B) | 0x294B);
    const int32_t at[3] = {salePos_[0],salePos_[1],(int32_t)((uint32_t)salePos_[2]+0x2000)};
    const bool valid = std::any_of(game.pickups.list().begin(),game.pickups.list().end(),
                                  [&](const Pickups::Pickup& p) { return p.uid == salePickup_; });
    if (!valid) {
        if (auto* pickup = game.pickups.addGeneric(at,0x27,0x7FFF)) salePickup_ = pickup->uid;
        else salePickup_ = 0;
    }
}

// cSafehouseHandler::BuyCheck
void Safehouses::buyCheck(Game& game) {
    stopCallbacks();
    if (current().status == 1 && saleMarker_ &&
        (int64_t)distanceSquared(game.player.pos,salePos_,3) <= (int64_t)0x3000*0x3000 && game.playerCar < 0) {
        if (game.wanted.level() > 1 || game.wanted.showCopIndicator(game.frame)) {
            game.contextHelp.displayMissionHelpKey(game,game.mainText(0xF8),true,0,true);
            buyWait_ = 20;
            saleWait_ = 10; // the original falls through to Wait(10,Setup) after also queuing Wait(20,BuyCheck)
            return;
        }
        setupForSaleMarker(game,false);
        state_ = kBuyBoundary;
        // Not ported: Buy's IsInControl/EnableControls/PDA control and mission-restarter environment teardown
        // (the native script-player control flags and restart handler are absent). Stop before that boundary.
        // Not ported: DelayedBuy's overlay-3 polling and LaunchSafehouseSaleHandler, and AwaitBuy's completion
        // polling (the sale mission/PDA app and overlay ownership are absent). No purchase result is fabricated.
        return;
    }
    const std::u16string* help = game.hudText.currentHelp();
    if (help && *help == game.mainText(0xF8)) game.contextHelp.clearHelp(game);
    saleWait_ = 10; // the original schedules Setup again, rather than assuming the marker was entered.
}

void Safehouses::cleanup(Game& game) {
    stopCallbacks();
    if (busy()) return;
    game.removeBlip(kBlip);
    setupForSaleMarker(game,false);
    saleProp_.reset();
    game.saveGame.setCurrentSafehouse(-1);
    left_ = {};
    active_ = -1; state_ = kIdle;
}

void Safehouses::disable(Game& game, bool on) {
    disabled_ = on;
    if (on && !game.scriptGarages.lockAllSafehouses()) return; // stop before required active-handler cleanup
    if (on && active_ >= 0) cleanup(game);
}

void Safehouses::setOnMission(Game& game, bool on) {
    if (on && active_>=0) cleanup(game);
    // Not ported: Cleanup's busy-save control handoff (its AI/control ownership is incomplete). Callback
    // invalidation still precedes that boundary, including the independently running child door's completion.
}

void Safehouses::stopCallbacks() {
    doorCallbacks_.invalidate();
    waitFrames_ = 0;
    saleWait_ = buyWait_ = checkWait_ = 0;
    saleVicinity_ = cleanupWatch_ = false;
}

void Safehouses::setup(Game& game) {
    const Info& info = current();
    if ((info.garage[0] || info.garage[1] || info.garage[2]) &&
        !game.scriptGarages.setSafehouseLock(info.garage,info.status==1)) {
        stopCallbacks();
        state_ = kGarageBoundary;
        return;
    }
    if (info.status!=1) { setupOwned(game); return; }
    setupSaleProp();
    state_ = kForSale;
    if (!game.mission) setupForSaleMarker(game,true);
    // Not ported: SetBeenNearForSaleSafehouse (the context tutorial's near-sale field is absent).
    // SetState(DefaultCallbacks) invalidates the previous callback proxy, including an outstanding BuyCheck.
    stopCallbacks();
    if (game.mission) saleWait_ = 60;
    else saleVicinity_ = true;
    cleanupWatch_ = true;
}

void Safehouses::scan(Game& game) {
    if (disabled_ || state_ != kIdle) return;
    for (int check = 0; check < 5; ++check) {
        const Info& info = info_[cursor_];
        if ((uint32_t)(info.status-1) <= 1 && (int64_t)distanceSquared(info.marker,game.player.pos,2) < 0x1900000000LL) {
            active_ = cursor_;
            setup(game);
            return;
        }
        cursor_ = (cursor_+1)%count_;
    }
}

// Purchase through the owned-state/save/blip steps. No caller may treat an unavailable garage operation as success.
bool Safehouses::purchase(Game& game, int index, bool free) {
    if (!loaded_ || index < 0 || index >= count_) return false;
    Info& info = info_[index];
    const bool garage = info.garage[0] || info.garage[1] || info.garage[2];
    if (garage && !game.scriptGarages.canSetSafehouseLock(info.garage,false)) return false;
    int owned = 0;
    for (int i=0;i<21;++i) owned += game.saveGame.safehouseOwned(i) || i==index;
    if (!(game.saveGame.data()[SaveGame::kScript + 0x7AE + 7]&1) && owned==21) {
        // Not ported: achievement 7's DisplayRewardMessage, followed by its achievement store/completion check
        // (ContextHelp's pending-reward protocol is absent). Stop before purchase effects at that dependency.
        return false;
    }
    if (!free) { game.giveMoney(0u-(uint32_t)info.price); game.stats.addSpentOnProperty((uint32_t)info.price); }
    if (garage) game.scriptGarages.setSafehouseLock(info.garage,false);
    info.status = 2;
    game.saveGame.setSafehouseOwned(index,true,game.stats.data());
    if (active_==index && state_!=kIdle && garage) game.scriptGarages.setSafehouseLock(current().garage,false);
    // UpdateBlips has the same signed count/status loop as Purchase's final Info.Blip loop.
    updateBlips(game,true);
    return true;
}

void Safehouses::render(Game& game) const {
    if (!saleProp_ || active_ < 0) return;
    const Model* model = game.props.model(saleProp_->model);
    if (!model) return;
    const SaleProp& prop = *saleProp_;
    const int a = prop.heading;
    const float s = fastSine(a)/4096.f, c = fastSine(a+0x4000)/4096.f;
    const float matrix[16] = {c,-s,0,0,s,c,0,0,0,0,1,0,prop.position[0]/4096.f,prop.position[1]/4096.f,prop.position[2]/4096.f,1};
    PropLibrary::drawModel(*model,matrix);
}

bool Safehouses::doorMarkerContains(const Game& game) const {
    for (const RadarBlip& b : game.blips) if (b.id == kBlip) {
        // The chevron's virtual IsInArea target is sPosPrimitive, a 3D sphere. SBFX narrows radius^2 after >>12.
        const int32_t radius = b.markerSize ? b.markerSize : 0x2000;
        const int32_t square = (int32_t)(((int64_t)radius * radius) >> 12);
        return (int64_t)distanceSquared(game.player.pos,b.pos,3) <= (int64_t)square * 0x1000;
    }
    return false;
}

// cSafehouseHandler::SetupDoorMarker
bool Safehouses::setupDoorMarker(Game& game) {
    auto marker = std::find_if(game.blips.begin(),game.blips.end(),[](const RadarBlip& b) { return b.id == kBlip; });
    if (marker == game.blips.end()) {
        // addChevron subtracts 180 before SetAngle; this routine passes Get2DAngleFromTo directly to SetAngle.
        // Our fork's fix: the door chevron uses eChevronType 1 (was 0 upstream).
        game.addChevron(current().marker,0x40C040FF,kBlip,doorMarkerDegrees(current().heading,doorOffset_)+180,1,11,2,0x3000);
        marker = std::prev(game.blips.end());
    }
    // ChangeBlipStyle(11,2,0x1000,false) also runs for a retained valid handle; position/angle/radius stay intact.
    marker->palette = 11; marker->markerColour = 6; marker->spriteScale = 0x1000;
    marker->inWorld = true; marker->onRadar = marker->topScreen = false;
    return !doorMarkerContains(game);
}

void Safehouses::setupOwned(Game& game) {
    if (!loaded_) {
        // Not ported without the extracted door offset: owned marker setup (old setup data lacks this literal).
        state_ = kMarkerBoundary;
        return;
    }
    stopCallbacks();
    if (setupDoorMarker(game)) { state_ = kWatching; cleanupWatch_ = true; }
    else {
        game.removeBlip(kBlip);
        state_ = kSetupOwned; checkWait_ = 5;
    }
}

// cSafehouseHandler::SaveCheck
void Safehouses::saveCheck(Game& game) {
    stopCallbacks();
    const auto marker = std::find_if(game.blips.begin(),game.blips.end(),[](const RadarBlip& b) { return b.id == kBlip; });
    if (marker == game.blips.end()) {
        // Stop at the missing owned Location; never substitute Info.marker for an unavailable handle's Position.
        state_ = kMarkerBoundary;
        return;
    }
    // SetToCircularArea creates the XY area type: radius four, Contains scale one, signed 64-bit comparison.
    if ((int64_t)distanceSquared(game.player.pos,marker->pos,2) <= (int64_t)0x4000*0x4000) {
        state_ = kSaveCheck; checkWait_ = 10;
    } else setup(game);
}

// Legacy native save checks. Not ported: Save's full AI order, standing/control and world occupancy predicates
// (the corresponding native APIs are incomplete). These methods do not claim a complete original Save routine.
bool Safehouses::inArea(const Game& game) const {
    const int32_t* p = game.player.pos;
    return std::abs(p[0] - current().marker[0]) <= 0x1B33 && std::abs(p[1] - current().marker[1]) <= 0x1B33 &&
           std::abs(p[2] - current().marker[2]) <= 0x2000;
}

bool Safehouses::saveConditions(Game& game) const {
    if (game.playerCar >= 0 || game.player.dead || game.cutscene) return false;
    if (!inArea(game)) return false;
    int want = current().heading - 180;
    if (want < 0) want = current().heading + 180;
    int h = headingDegrees(game.player.heading());
    if (h < 0) h += 360;
    const unsigned diff = (unsigned)std::abs(h - want);
    return diff < 60 || diff - 301 < 60;
}

void Safehouses::forcePlayerStart(Game& game) {
    for (int i=0;i<count_;++i) if (game.saveGame.safehouseOwned(i) && !purchase(game,i,true)) {
        state_ = kGarageBoundary;
        return; // LoadSaveInfo replays free purchases, including each owned garage's unlock.
    }
    const int saved = game.saveGame.currentSafehouse();
    if (saved==-1) game.saveGame.setCurrentSafehouse(0);
    active_ = saved >= 0 && saved < count_ ? saved : 0;
    if (current().status==2 && (current().garage[0] || current().garage[1] || current().garage[2]) &&
        !game.scriptGarages.setSafehouseLock(current().garage,false)) {
        state_ = kGarageBoundary;
        return;
    }
    forced_ = true;
    save(game, true);
}

void Safehouses::save(Game& game, bool forced) {
    if (forced && !placementLoaded_) {
        // Exact forced-entry placement needs the extracted local offset from CTWSH003.
        state_ = kPlacementBoundary;
        return;
    }
    stopCallbacks();
    if (!loaded_) { state_ = kMarkerBoundary; return; } // owned marker needs the extracted heading offset
    setupDoorMarker(game);
    game.hudText.clearAllPrintTexts();
    game.hudText.deleteCurrentObjective();
    for (RadarBlip& b : game.blips) if (b.id == kBlip) { b.inWorld = false; b.onRadar = b.topScreen = false; } // style 3
    game.cutscene = game.scriptCutscene = true;   // StartCutscene(true)
    game.widescreen.set(true);
    if (forced) {
        positionAtDoor(game);
        doSave(game, true);
        return;
    }
    // MERGE-FLAG: our fork re-added the door chevron (type 1, markerColour 3, "style 3") and faded the world via
    // game.screenFade.toBlack(10). Upstream preferred: the "style 3" blip state is set directly above (b.inWorld /
    // onRadar / topScreen = false), the chevron already comes from setupDoorMarker, and the fade uses the player
    // fade (secondaryFade, +0x1168) rather than the world fade. Taking upstream; our chevron-type-1 fix survives
    // through setupDoorMarker.
    CameraFollowState::set(false);
    game.camera.requestSmoothBehind();
    // Save passes (10,true,false): the camera selects player +0x1168, leaving the world fade at +0x114C alone.
    // Not ported: Save's remaining AI/control/occupancy, act-structure save refresh, camera-manager restoration,
    // forced last-vehicle relocation, PDA control/text and fallback callbacks
    // (the legacy native save continuation lacks those dependencies; this corrects only its selected fade).
    game.secondaryFade.toBlack(10);
    // Original comparison immediates: 0x3FE66666 (1.8f), then 0x3FAB851F (1.34f).
    const bool veryWide = screenRatioGreater(1.8f);
    const int x = veryWide ? 0xE : 8;
    const int y = veryWide ? 0x99 : screenRatioGreater(1.34f) ? 0x85 : 0x5D;
    const uint32_t zone = game.traffic.zones().textKey(game.player.pos[0],game.player.pos[1]);
    // Supported phone UI uses SetPhoneTextScale's second argument. Not ported: tablet form selection
    // (the native platform has no OS_SystemForm ownership; its existing camera/font UI profile is phone).
    game.hudText.printZoneText(game.mainText(zone),x,y,0,0xD2,0x400,1.5f);
    state_ = kEntering;
    door_.start(game, doorPos_[active_], doorHeading_[active_], DoorHandler::kEnter,
                doorCallbacks_.bind([this, &game] { doSave(game, false); }), true);
}

void Safehouses::positionAtDoor(Game& game) {
    // Not ported: positionAtDoor's generic ped-placement safety/entity clearing, vehicle routing and sector
    // hooks (native interfaces absent). This preserves the supported on-foot position and DeadStop effects.
    Player& player = game.player;
    std::copy(current().marker,current().marker+3,player.pos);
    player.deadStop();
    player.setHeading(angle16(current().heading));
    // Entity's world offset shifts each signed product logically before adding its low word to the position.
    const auto component = [](int32_t local, int32_t basis) {
        return (uint32_t)((uint64_t)((int64_t)local*basis) >> 12);
    };
    const int32_t s = player.fwd[0], c = player.fwd[1];
    int32_t at[3] = {
        (int32_t)((uint32_t)player.pos[0] + component(placementOffset_[0],c) + component(placementOffset_[1],s)),
        (int32_t)((uint32_t)player.pos[1] + component(placementOffset_[0],-s) + component(placementOffset_[1],c)),
        player.pos[2]
    };
    if ((uint32_t)active_-7u <= 1u) {
        at[2] = 0;
        player.forcePedOnGround(false);
    } else {
        const int32_t probeZ = 0x4000;
        const Collision::Ground ground = game.collision.ground(at[0]/4096.f,at[1]/4096.f,probeZ/4096.f);
        at[2] = (int32_t)lroundf(ground.z*4096.f);
    }
    // Not ported: ClearAllOrders' task-hub deletion/deferred removal and ApplyDefaultOrders dispatch
    // (native task-thread ownership is absent). Only the existing native script-walk interruption is retained.
    game.scriptWalk.on = false;
    std::copy(at,at+3,player.pos);
    player.deadStop();
}

void Safehouses::doSave(Game& game, bool forced) {
    stopCallbacks();
    door_.stopCallbacks();
    // Not ported: DoSave's generic child-handle/animation release, coming-from-safehouse flag and dealer-type
    // selection (native object ownership and those world interfaces are absent).
    state_ = kSaving;
    // Keep the hidden door Location alive: SaveCheck obtains its Position after the walk-out.
    game.saveGame.setCurrentSafehouse(active_);   // SaveGameImpl::CurrentSafehouse
    if (!forced) {   // the app's save (SaveSlot), in a safehouse
        game.hudText.clearAllPrintTexts();
        // The safehouse's app: he stays in until it is closed (tick), then walks out.
        // On a mission cSafehouseApp::Init takes the save away (its +0x1AB), and he goes to his stash.
        // Not ported: cSafehouseApp's room, where the door, the stash and the save board are picked (it opens on the
        // save page, or on a mission on the stash)
        stash_ = game.mission && !game.mission->finished();
        if (!game.scriptedInput && game.openSafehouseApp()) return;
        if (stash_) { walkOut(game); return; }
        // Not ported: SaveSlot's PDA/save-result display and AdvanceTime's shadow-chain toggle, phone clock/day
        // refresh and end-of-day email processing (native interfaces absent). The save-context effects follow.
        const int slot = game.saveGame.slot() >= 0 && game.saveGame.slot() < SaveGame::kSlots ? game.saveGame.slot() : 0;
        game.saveGame.saveCurrent(game, slot, false, false);
        slotSaved(game);
    }
    walkOut(game);
}

void Safehouses::slotSaved(Game& game) {
    game.player.health = 0x7F;                   // cPlayer::SetHealth(0x7F)
    game.wanted.setLevel(0, false, false);       // cWantedManager::SetLevel(0)
    TimeCycle& tc = game.world.timeCycle();      // cTimeCycle::AdvanceTime(6 hours)
    const uint32_t oldTime = tc.time();
    const uint32_t t = oldTime + (6u << 12);
    tc.setTime(t);
    tc.evaluate();
    if ((int32_t)tc.time() < (int32_t)oldTime) {
        tc.day = tc.day + 1 == 7 ? 0 : tc.day + 1;
        game.stats.incDaysPassedInGame();
    }
}

void Safehouses::slotLoaded(Game& game) { forcePlayerStart(game); }

void Safehouses::leaveForNewGame(Game& game) {
    reset();
    CameraFollowState::set(true);
    game.cutscene = game.scriptCutscene = false;
    game.widescreen.set(false);
}

void Safehouses::walkOut(Game& game) {
    state_ = kLeaving;
    stash_ = false;
    waitFrames_ = active_ == 7 ? 0x15 : 5; // WalkoutDelay selects twenty-one frames only for index seven.
    door_.start(game, doorPos_[active_], doorHeading_[active_], DoorHandler::kLeave, doorCallbacks_.bind([this, &game] {
        // SaveFinished enables its force-ground flag only for index8; this does not move the player immediately.
        if (active_ == 8) game.player.forcePedOnGround(true);
        game.hudText.clearAllPrintTexts();
        // Not ported: SaveFinished's separate secondary-fade callback timer
        // (the existing door-completion continuation still lacks the full walk-out state machine).
        if (game.screenFade.level() != 0) game.screenFade.in(30);
        game.cutscene = game.scriptCutscene = false;
        game.widescreen.set(false);
        forced_ = false;
        // cSafehouseHandler::SaveWalkOut's +0x298, once the controls are back: what it does with them stays
        const CallBack left = left_;
        if (left.valid()) left.fn();
        saveCheck(game);
    }), true);
}

void Safehouses::tick(Game& game) {
    const State atStart = state_;
    const bool checkDue = checkWait_ > 0 && --checkWait_ == 0;
    const bool setupDue = saleWait_ > 0 && --saleWait_ == 0;
    const bool buyDue = buyWait_ > 0 && --buyWait_ == 0;
    if (buyDue) buyCheck(game);
    else if (setupDue) setup(game);
    door_.tick(game);
    if (atStart == kSaving && state_ == kSaving && !game.pdaOpen_) walkOut(game);   // the app was closed
    if (atStart == kLeaving && state_ == kLeaving && waitFrames_ > 0 && --waitFrames_ == 0) {
        // Not ported: DelayFadeOnWalkout's area cleanup, camera-manager restore and independent secondary-fade
        // callbacks (native entity/task ownership and camera-manager interfaces remain incomplete).
        if (game.screenFade.level() != 0) game.screenFade.in(30);
        CameraFollowState::set(true); // DelayFadeOnWalkout resumes following even when no fade was needed.
    }
    for (int i = 0; i < count_; ++i) if (game.saveGame.safehouseOwned(i)) info_[i].status = 2;
    if (managerWait_ > 0) --managerWait_;
    if (managerWait_ == 0) {
        scan(game);
        if (!game.mission) setNearestSafehouseBlipped(game,true,false);
        managerWait_ = 7;
    }
    if (active_ >= 0 && cleanupWatch_ && !busy() &&
        (int64_t)distanceSquared(current().marker,game.player.pos,2) > (int64_t)0x53000*0x53000) {
        cleanup(game); return;
    }
    if (state_ == kForSale) {
        if (current().status != 1) {
            // Not ported: the sale handler's owned-house completion (AwaitBuy depends on the absent sale mission).
            state_ = kBuyBoundary;
            return;
        }
        if (saleVicinity_ && (int64_t)distanceSquared(game.player.pos,salePos_,2) <= (int64_t)0x7000*0x7000) buyCheck(game);
        return;
    }
    if (state_ == kSetupOwned) {
        if (atStart == kSetupOwned && checkDue) setup(game);
        return;
    }
    if (state_ == kSaveCheck) {
        if (atStart == kSaveCheck && checkDue) saveCheck(game);
        return;
    }
    if (state_ == kSaveRetry) {
        if (!checkDue) return;
        state_ = kWatching; // Wait(5,DefaultCallbacks), not Setup and not the post-save SaveCheck
        cleanupWatch_ = !doorMarkerContains(game);
    }
    if (state_ != kWatching) return;
    if (current().status != 2) {
        cleanup(game);
        return;
    }
    // DefaultCallbacks invokes Save immediately when contained, otherwise on entry. Save's failed checks wait
    // five frames before reinstalling DefaultCallbacks. The post-save ten-frame loop never invokes Save.
    if (checkWait_ > 0 || !doorMarkerContains(game)) return;
    stopCallbacks(); // Save cancels the old leave watcher even when its prerequisites fail
    if (saveConditions(game)) save(game, false);
    else { state_ = kSaveRetry; checkWait_ = 5; }
}
