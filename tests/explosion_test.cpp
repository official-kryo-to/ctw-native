// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Blast arithmetic and lifetimes use synthetic entities and arbitrary weapon damage, not extracted tables.
#include "game.h"
#include "explosions.h"
#include "particles.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}
static const int32_t origin[3] = {-2475 * 4096, -1475 * 4096, 0};

struct GameTestAccess {
    static void process(Game& g) { g.processVehicleDeaths(); }
    static size_t count(const Game& g) { return g.explosions_.size(); }
    static void blast(Game& g, int type = 4) { g.explosions_.push_back({{origin[0],origin[1],origin[2]},3,type}); }
    static void flash(Game& g) { g.explosions_.push_back({{origin[0],origin[1],origin[2]},1,5}); }   // AddExplosion type 5
    static bool waiting(const Game& g, size_t index, int delay) {
        return index < g.explosions_.size() && !g.explosions_[index].fired && g.explosions_[index].delay == delay;
    }
    static void cameraStarted(const Game& g, const int32_t eye[3]) {
        check(g.deathFrames_ == 0 && !g.deathCameraSettled_ && std::equal(eye,eye+3,g.deathEye_),
              "fatal on-foot blasts capture the current death camera without waiting for another collision");
    }
    static void affectType(Game& g, int type, uint8_t state = 0) {
        Game::Explosion e{{origin[0],origin[1],origin[2]},0,type,false,4096};
        e.state = state;
        g.affectExplosion(e);
    }
};
struct PlayerTestAccess {
    static int reaction(const Player& p) { return p.reaction_; }
};
struct VehicleTestAccess {
    static void health(Vehicle& v, int amount) { v.health_ = (uint8_t)amount; }
    static void sleep(Vehicle& v) { v.setToPhysics(false); v.setToSimple(true); }
    static void dead(Vehicle& v) { v.health_ = 0; v.setDead(); v.justDied = false; }
    static bool fullPhysics(const Vehicle& v) { return v.physics_ && !v.simple_; }
};
struct PropTestAccess {
    static void explosive(Game& g) {
        PropLibrary::Def def{}; def.model=100; def.broken=0xFFFE; def.kind=0;
        def.shapes = {{1,{0,0,0,2048,2048,4096}}};
        g.props.defs_.push_back(def);
        g.props.kinds_.push_back({1,15,.1f,.1f,28,4096,false});
    }
    static void anchored(Game& g, int health = 90, int effect = 28) {
        explosive(g);
        auto& kind = g.props.kinds_[0];
        kind.health = (uint8_t)health; kind.uprootForce = -1; kind.smashForce = -1; kind.smashEffect = effect;
    }
    static void weaponGates(Game& g, bool bullet, bool melee) {
        g.props.kinds_[0].bulletDamage=bullet; g.props.kinds_[0].meleeDamage=melee;
    }
};
struct CollisionTestAccess {
    static void props(Game& g, int count) {
        auto cell = std::make_unique<Collision::Cell>(); cell->loaded = true;
        for (int i = 0; i < count; ++i) {
            Collision::Prop p{}; p.x=origin[0]+(i%8)*4096; p.y=origin[1]+(i/8)*4096;
            cell->props.push_back(p);
            Collision::Cell::PropShapes shapes{}; shapes.box0=(uint32_t)cell->boxes.size();
            shapes.cyl0=(uint32_t)cell->cyls.size(); shapes.mesh0=(uint32_t)cell->meshes.size();
            g.props.shapes(p,cell->boxes,cell->cyls,cell->meshes);
            shapes.boxes=(uint32_t)cell->boxes.size()-shapes.box0;
            shapes.cyls=(uint32_t)cell->cyls.size()-shapes.cyl0;
            shapes.meshes=(uint32_t)cell->meshes.size()-shapes.mesh0;
            cell->propShapes.push_back(std::move(shapes));
        }
        g.collision.cells_[2020] = std::move(cell);
    }
};
struct PropDynamicsTestAccess {
    static bool moving(const Game& g) {
        return !g.propDynamics.loose_.empty() && g.propDynamics.loose_[0].body.active();
    }
    static int health(Game& g) { return g.propDynamics.health(g,g.propDynamics.makeBody(g,20,20,0)); }
    static void damage(Game& g, int amount, int kind) {
        auto prop=g.propDynamics.makeBody(g,20,20,0);
        const int32_t direction[3]={4096,0,0}; g.propDynamics.damage(g,prop,amount,kind,direction);
    }
    static bool anchoredBroken(const Game& g) {
        return g.propDynamics.loose_.size()==1 && g.propDynamics.loose_[0].broken &&
               !g.propDynamics.loose_[0].uprooted && !g.propDynamics.loose_[0].body.active();
    }
};

static Vehicle makeCar(int units = 0) {
    VehicleInfo info{};
    auto word = [&](int offset, int value) { info.raw[offset]=(uint8_t)value; info.raw[offset+1]=(uint8_t)(value>>8); };
    word(0x28,4096); word(0x2A,8192); word(0x2C,4096);
    word(0x50,4096); word(0x94,1);
    int32_t at[3] = {origin[0]+units*4096,origin[1],origin[2]};
    Vehicle car; car.init(info,0,at,0,0); return car;
}
static void move(Player& p, int units) {
    std::copy(origin,origin+3,p.pos); p.pos[0] += units * 4096;
}

static void arithmetic() {
    const ExplosionBlast vehicle(origin,4,4096,80), prop(origin,0,4096,80), small(origin,0,2048,81);
    // cExplosionGeneric::Process: AffectEntities(7 x scale, 14 x scale, 320, a5, a6, 0): a5 (vehicles and props) is the
    // grenade's damage halved, a6 (pedestrians) the whole of it.
    check(vehicle.damageRadius == 7*4096 && vehicle.forceRadius == 14*4096 &&
          vehicle.damageQ12 == 40*4096 && vehicle.pedDamageQ12 == 80*4096,
          "generic blasts use separate 7/14-unit radii; things take half the grenade damage, people all of it");
    check(small.damageRadius == 7*2048 && small.forceRadius == 14*2048 && small.damageQ12 == 40*2048 &&
          small.pedDamageQ12 == 81*2048,
          "scale affects radius and damage, and half damage truncates to whole units before scaling");
    check(ExplosionBlast::falloff((int64_t)(7*4096/2)*(7*4096/2),7*4096) == 3079 &&
          ExplosionBlast::falloff((int64_t)(7*4096)*(7*4096),7*4096) == 29,
          "quadratic falloff preserves the reference reciprocal quantisation, including the nonzero radius edge");
    check(vehicle.force(0) == 320*4096 && small.force(0) == 320*4096,
          "generic blast strength does not scale with its radius");
    int32_t point[3]; std::copy(origin,origin+3,point); int damage = -1;
    check(vehicle.pedHit(point,false,damage) && damage == 80, "ped damage uses the whole of the main damage");
    check(vehicle.pedHit(point,true,damage) && damage == 40, "players take half the ped damage for vehicle blasts");
    check(prop.pedHit(point,true,damage) && damage == 40, "AffectEntities halves the player's damage once (cPlayer::Damage halves type 7 again)");
    point[0] += 8*4096;
    check(vehicle.pedHit(point,true,damage) && damage == 0, "players receive fringe knockdowns beyond the damage radius");
    point[0] = origin[0]+9*4096;
    check(!vehicle.pedHit(point,true,damage), "player knockdown reach uses the squared 0x5C2 factor");
    point[0] = origin[0]+13*4096;
    check(vehicle.pedHit(point,false,damage) && !damage, "NPC blast reach extends farther than player reach");
    point[2] = 20*4096;
    check(!vehicle.pedHit(point,false,damage), "blast range includes height rather than just ground distance");
    check(vehicle.vehicleDamage(0,4096,false) == 50 && vehicle.vehicleDamage(0,4096,true) == 50 &&
          prop.vehicleDamage(0,4096,true) == 20, "vehicle-blast multiplier and occupied generic-prop protection remain distinct");
    check(vehicle.vehicleDamage(8*4096,3*4096,false) == 24 && vehicle.vehicleDamage(11*4096,3*4096,false) == 0,
          "vehicles just beyond the damage radius use their bounding radius, but distant vehicles are untouched");
}

static void pedestrians() {
    const int32_t direction[3] = {4096,0,10*4096};
    Player p; move(p,0);
    check(p.explosionHit(20,direction) && p.health == 107 && PlayerTestAccess::reaction(p) == 7 &&
          p.vel[0] == 40*4096 && p.vel[2] == 20*4096 && !p.onGround(),
          "survivors get a strength-20 high knockdown independent of blast height");
    p.vel[0] = 123; p.vel[2] = 456;
    check(!p.explosionHit(20,direction) && p.health == 87 && p.vel[0] == 123 && p.vel[2] == 456,
          "an existing response does not block health damage or receive a second launch impulse");
    Player dying; dying.health=10;
    check(dying.explosionHit(20,direction) && dying.dead && PlayerTestAccess::reaction(dying) == 2 && !dying.vel[2],
          "fatal health damage installs SetDead's default animation before blast knockdown");
    Player attached; attached.attached=true;
    check(!attached.explosionHit(100,direction) && attached.health == 127 && !attached.reacting(),
          "attached bodies cannot receive on-foot blast damage");
    Game g; move(g.player,100); g.peds.peds.resize(4);
    uint32_t pedUid = 1;
    for (auto& ped:g.peds.peds) { move(ped.body,0); ped.uid = pedUid++; }   // (a hit finds its ped by uid)
    g.peds.peds[1].vehicle=77; g.peds.peds[1].body.hidden=true;
    g.peds.peds[2].body.explosionHit(1,direction); g.peds.peds[2].deadFrames=0;
    g.peds.peds[3].body.health=5;
    const ExplosionBlast blast(origin,4,4096,80); g.peds.explosion(g,blast);
    check(g.peds.peds[0].body.health == 47 && g.peds.peds[0].deadFrames == 0 &&
          g.peds.peds[1].body.health == 127 && !g.peds.peds[1].body.reacting(),
          "NPC wrapper registers a living knockdown and excludes seated occupants");
    check(g.peds.peds[2].body.health == 46 && g.peds.peds[3].body.dead,
          "already knocked-down NPCs still take damage, and lethal blasts register death");
    g.peds.explosion(g,blast);
    check(g.peds.peds[3].body.health == 0, "dead pedestrians cannot be repeatedly damaged");
}

static void vehicles() {
    const ExplosionBlast blast(origin,4,4096,80);
    Vehicle car=makeCar(8); VehicleTestAccess::sleep(car);   // beyond the 7-unit damage radius, within its bound radius
    car.explosionHit(blast,false);
    check(car.health() == 234 && VehicleTestAccess::fullPhysics(car) && car.vel[0] > 0 && car.vel[2] > 0,
          "a parked car takes blast damage, wakes full physics and receives outward/upward velocity");
    car.act({},false,nullptr);
    check(VehicleTestAccess::fullPhysics(car), "the next vehicle Act does not settle away a parked-car blast");
    car.releaseEffects();
    Vehicle far=makeCar(90); VehicleTestAccess::sleep(far); far.explosionHit(blast,false);
    check(far.health() == 255 && !far.vel[0] && !far.vel[2], "out-of-range vehicles are unchanged");
    Vehicle lethal=makeCar(); VehicleTestAccess::health(lethal,20); lethal.explosionHit(blast,false);
    check(lethal.dead() && lethal.justDied && lethal.health() == 0, "lethal blast damage schedules an unoccupied vehicle's destruction once");
    lethal.justDied=false; lethal.explosionHit(blast,false);
    check(!lethal.justDied && lethal.vel[2] > 0, "wrecks can receive blast forces without another death event");
    lethal.releaseEffects();
    Vehicle occupied=makeCar(); VehicleTestAccess::health(occupied,20); occupied.explosionHit(blast,true);
    check(!occupied.dead() && occupied.health() == 30 && !occupied.justDied,
          "a player-occupied car catches fire instead of being killed immediately by blast damage");
    occupied.releaseEffects();
}

static void queues() {
    Game g; move(g.player,0); GameTestAccess::blast(g);
    int32_t eye[3]; g.camera.position(eye);
    GameTestAccess::process(g); GameTestAccess::process(g);
    check(g.player.health == 127 && !g.player.reacting(), "delayed blasts do not damage during their first two Process calls");
    GameTestAccess::process(g);
    check(g.player.health == 97 && g.player.reacting(),
          "the blast applies its damage on the third Process call (40, at gPlayerDamagePercent 75: 30)");
    for (int i=0;i<10;++i) GameTestAccess::process(g);
    check(g.player.health == 97 && GameTestAccess::count(g) == 1, "the retained final state never reapplies damage");
    GameTestAccess::process(g); check(!GameTestAccess::count(g), "final state expires on its eleventh retained Process call");
    Game fatal; move(fatal.player,0); fatal.player.health=5; GameTestAccess::blast(fatal);
    fatal.camera.position(eye);
    for (int i=0;i<3;++i) GameTestAccess::process(fatal);
    check(fatal.player.dead && fatal.player.health == 0, "on-foot lethal blasts kill the player");
    GameTestAccess::cameraStarted(fatal,eye);
    Game chain; move(chain.player,100); chain.cars.push_back(makeCar(5)); VehicleTestAccess::health(chain.cars[0],20);
    GameTestAccess::blast(chain);
    for (int i=0;i<3;++i) GameTestAccess::process(chain);
    check(chain.cars[0].justDied && GameTestAccess::count(chain) == 1, "blast damage marks a nearby car for a chain reaction");
    GameTestAccess::process(chain);
    check(!chain.cars[0].justDied && GameTestAccess::count(chain) == 2 && GameTestAccess::waiting(chain,1,2),
          "the death hook queues one delayed secondary blast without recursively firing it");
    for (int i=0;i<2;++i) GameTestAccess::process(chain);
    check(GameTestAccess::count(chain) == 2, "the secondary car blast fires without duplicate death explosions");
    chain.cars[0].releaseEffects();
    Game props; move(props.player,100); PropTestAccess::explosive(props); CollisionTestAccess::props(props,32);
    GameTestAccess::blast(props);
    for (int i=0;i<3;++i) GameTestAccess::process(props);
    check(props.propDynamics.looseCount() == 32 && PropDynamicsTestAccess::moving(props) &&
          GameTestAccess::count(props) == 20 && GameTestAccess::waiting(props,19,3),
          "blast forces smash explosive props and queue growth preserves deferred newborn explosions up to the 20-slot Explosion pool");
    for (int i=0;i<2;++i) GameTestAccess::process(props);
    check(GameTestAccess::waiting(props,19,1), "new prop blasts receive their own full three-call delay");
    GameTestAccess::process(props);
    check(GameTestAccess::count(props) == 20 && props.propDynamics.looseCount() == 32,
          "secondary prop blasts do not repeatedly smash or duplicate their broken owners");
}

static void propHealth() {
    Game g; move(g.player,0); PropTestAccess::anchored(g,60); CollisionTestAccess::props(g,1);
    int32_t at[3]={origin[0]-4096,origin[1],origin[2]};   // 1 unit away: 39 damage a blast
    const ExplosionBlast blast(at,4,4096,80);
    const int32_t lineA[3]={origin[0]-4096,origin[1],2048}, lineB[3]={origin[0]+4096,origin[1],2048};
    check(g.collision.lineHitsBoxes(lineA,lineB,false),"the synthetic standing prop initially owns a collision shape");
    g.propDynamics.explosion(g,blast);
    check(PropDynamicsTestAccess::health(g)==21 && g.propDynamics.looseCount()==0 &&
          (*g.collision.props(20,20))[0].state==0 && !GameTestAccess::count(g),
          "partial blast damage persists on standing props without replacing collisions or starting smash effects");
    check(g.collision.lineHitsBoxes(lineA,lineB,false),"partial health damage retains the standing collision shape");
    g.propDynamics.explosion(g,blast);
    check(PropDynamicsTestAccess::health(g)==0 && PropDynamicsTestAccess::anchoredBroken(g) &&
          (*g.collision.props(20,20))[0].state==1 && GameTestAccess::count(g)==1,
          "health can smash an anchored prop that never meets either physical-force threshold");
    check(!g.collision.lineHitsBoxes(lineA,lineB,false),"lethal health destruction releases static collision ownership");
    g.propDynamics.explosion(g,blast);
    check(GameTestAccess::count(g)==1,"health destruction does not repeat a prop's explosion");

    Game reset; move(reset.player,0); PropTestAccess::anchored(reset,60); CollisionTestAccess::props(reset,1);
    reset.propDynamics.explosion(reset,blast); reset.propDynamics.update(reset);
    check(PropDynamicsTestAccess::health(reset)==21,"nearby updates preserve partial standing-prop health");
    move(reset.player,300); reset.propDynamics.update(reset);
    check(PropDynamicsTestAccess::health(reset)==60,"partial health resets with the port's distant-prop cleanup");

    Game gates; PropTestAccess::anchored(gates); CollisionTestAccess::props(gates,1);
    PropDynamicsTestAccess::damage(gates,30,1); PropDynamicsTestAccess::damage(gates,30,11);
    check(PropDynamicsTestAccess::health(gates)==90,"bullet and melee health gates reject their disabled kinds");
    PropTestAccess::weaponGates(gates,true,false); PropDynamicsTestAccess::damage(gates,30,2);
    check(PropDynamicsTestAccess::health(gates)==60,"kind-2 damage subtracts full health, not its reduced force strength");
    PropTestAccess::weaponGates(gates,false,true); PropDynamicsTestAccess::damage(gates,10,12);
    check(PropDynamicsTestAccess::health(gates)==50,"the kind-12 melee health gate is separate from bullet damage");
    PropTestAccess::weaponGates(gates,false,false); PropDynamicsTestAccess::damage(gates,10,7);
    check(PropDynamicsTestAccess::health(gates)==40,"generic blast health is not blocked by weapon-specific gates");
    PropDynamicsTestAccess::damage(gates,0,6);
    check(PropDynamicsTestAccess::health(gates)==40,"zero blast damage does not destroy a living prop");
    PropDynamicsTestAccess::damage(gates,0,4);
    // cDynamicProp::Damage: for type 4 the amount is 0 (CSEL on type 4) and the health byte is stored minus 0
    check(PropDynamicsTestAccess::health(gates)==40 && GameTestAccess::count(gates)==0,
          "kind-4 damage takes no health and smashes nothing");
    PropDynamicsTestAccess::damage(gates,100,4);
    check(PropDynamicsTestAccess::health(gates)==40 && GameTestAccess::count(gates)==0,
          "kind-4 damage takes no health whatever its amount");

    Game rejected; PropTestAccess::anchored(rejected,30,17); CollisionTestAccess::props(rejected,1);
    PropDynamicsTestAccess::damage(rejected,30,6); PropDynamicsTestAccess::damage(rejected,30,6);
    check(PropDynamicsTestAccess::health(rejected)==0 && (*rejected.collision.props(20,20))[0].state==0 &&
          !GameTestAccess::count(rejected),"a rejected smash keeps contacts but does not restore depleted health");
    for (int initial : {0,128,255}) {
        Game disabled; PropTestAccess::anchored(disabled,initial); CollisionTestAccess::props(disabled,1);
        PropDynamicsTestAccess::damage(disabled,100,6);
        check(PropDynamicsTestAccess::health(disabled)==(int8_t)initial && !GameTestAccess::count(disabled),
              "native signed nonpositive health does not enter health destruction");
    }
    Game impact; move(impact.player,0); PropTestAccess::explosive(impact); CollisionTestAccess::props(impact,1);
    impact.propDynamics.explosion(impact,ExplosionBlast(origin,4,4096,80));
    check(GameTestAccess::count(impact)==1,"force and health during the same blast cannot smash an explosive prop twice");
}

// cExplosionFlashBang's first Process: DazeEntities(30, 900, 250), and cPlayer::Daze's white fade for the player
static void flashBang() {
    auto run = [](Game& g, const int32_t offset[3]) {
        for (int k = 0; k < 3; ++k) g.player.pos[k] = origin[k] + offset[k];
        GameTestAccess::flash(g);
        GameTestAccess::process(g);
    };
    const int32_t edge[3] = {30 * 4096, 0, 0};
    Game g; run(g, edge);
    check(g.screenFade.renderColour() == 0xFFFFFFFFu && g.screenFade.fading(),
          "a flash bang 30 units away fades the screen in from full white");
    g.screenFade.tick();
    check(g.screenFade.level() == 0x10000 - 0x10000 / 127, "the daze (at least 140 at the reach) fades over 127 frames");
    const int32_t beyond[3] = {30 * 4096 + 1, 0, 0}, above[3] = {0, 0, 31 * 4096}, under[3] = {3 * 4096, 4 * 4096, 0};
    Game far; run(far, beyond);
    check(far.screenFade.renderColour() == 0 && !far.screenFade.fading(), "beyond the squared reach of 900 nothing is dazed");
    Game high; run(high, above);
    check(!high.screenFade.fading(), "the reach includes the height");
    Game dead; dead.player.dead = true; run(dead, under);
    check(!dead.screenFade.fading(), "the dead are not dazed (+0x77 bit 2)");
    Game grenade; for (int k = 0; k < 3; ++k) grenade.player.pos[k] = origin[k];
    GameTestAccess::blast(grenade, 4);
    for (int i = 0; i < 3; ++i) GameTestAccess::process(grenade);
    check(!grenade.screenFade.fading(), "other explosions do not daze");
}

// cAnimation states 27 to 30 (cDazed's animations) on a body without sprite data, where each one-shot ends at once
static void dazeAnimations() {
    const int32_t ahead[3] = {0, 4096, 0}, behind[3] = {0, -4096, 0};
    Player stagger;   // effect 11: state 30 (0x38 / 0x39) ends at once and becomes 27 in the same frame
    stagger.createAnimation(11, ahead, 1);
    check(PlayerTestAccess::reaction(stagger) == 30 && stagger.vel[1] == 0, "the cAnimation is set up when it first runs");
    stagger.actReaction(nullptr);
    // physical effect 0: 1 unit/s along +0x1E; state 27's push 4096 x 5 x 128 >> 16 = 40; pose 4's half height 0x4CC
    // is above 0x3FF: quadratic drag, 17 x (4136^2 >> 12) >> 9 = 138, x 40 >> 12 = 1, raised to 0x28
    check(PlayerTestAccess::reaction(stagger) == 27 && stagger.vel[0] == 0 && stagger.vel[1] == 4095 &&
          stagger.fwd[1] == 4096, "state 30 becomes 27: one unit a second along the heading, quadratic drag");
    stagger.actReaction(nullptr);
    check(PlayerTestAccess::reaction(stagger) == 27, "state 27 begins again while the ped lives");
    stagger.dead = true;
    stagger.actReaction(nullptr);
    check(PlayerTestAccess::reaction(stagger) == 2, "a dead ped's state 27 becomes the fall (2)");

    Player far;   // the same 100 units from the camera: pose 4's height halves, 0x266 <= 0x3FF: flat drag of 0xAA0
    far.createAnimation(11, ahead, 1);
    const int32_t camera[3] = {far.pos[0] + 100 * 4096, far.pos[1], far.pos[2]};
    far.actReaction(nullptr, false, false, camera);
    check(far.vel[1] == 4136 - 0xAA0, "beyond 60 units of the camera state 27 uses the flat drag");

    Player back;   // effect 9: state 29 along -fwd, turn mode 2 (+0x1E + 0x7FFF), push 4096 x 0xCC0 >> 16 = 204
    back.createAnimation(9, behind, 1);
    back.actReaction(nullptr);
    check(!back.reacting() && back.vel[0] >= -1 && back.vel[0] <= 0 && back.vel[1] < -3800 && back.vel[1] > -3900 && back.fwd[1] >= 4095,
          "state 29 staggers backwards, keeps facing ahead and ends with its one-shot");
    Player once;
    once.createAnimation(10, ahead, 1);
    once.actReaction(nullptr);
    check(!once.reacting(), "state 28 ends for a living ped");
}

// cDazed: a flash bang dazes the peds near it (cPed::Daze, type 4), a burning ped dazes itself (type 5)
static Pedestrians::Ped& dazePed(Game& g, uint32_t uid, int32_t dx) {
    g.peds.peds.emplace_back();
    Pedestrians::Ped& p = g.peds.peds.back();
    p.uid = uid;
    p.body.playerControlled = false;
    p.body.pos[0] = origin[0] + dx; p.body.pos[1] = origin[1]; p.body.pos[2] = origin[2];
    return p;
}

static void dazedPeds() {
    Game g;
    move(g.player, 0);
    dazePed(g, 71, 3 * 4096);
    GameTestAccess::flash(g);
    GameTestAccess::process(g);
    Pedestrians::Ped* p = g.peds.find(71);
    check(p && p->dazed.pending && !p->dazed.on && p->dazed.next.timer > 240 && p->dazed.next.timer <= 250,
          "a flash bang three units away orders a cDazed of its daze damage on thread 2");
    const uint16_t timer = p->dazed.next.timer;
    check(!g.peds.daze(g, *p, 50, false) && p->dazed.next.timer == timer, "a second type-4 daze does not replace the pending one");
    const int32_t startY = p->body.pos[1];
    g.peds.update(g);
    p = g.peds.find(71);
    check(p && p->dazed.on && !p->dazed.pending && p->dazed.cur.timer == timer, "the ped's own task has the next frame");
    g.peds.update(g);
    p = g.peds.find(71);
    check(p && p->dazed.cur.sub == Pedestrians::Ped::Dazed::Animation && p->dazed.cur.effect == 9 && !p->body.reacting() &&
          p->dazed.cur.timer == timer - 1, "the first process makes the eEffect-9 cAnimation, run from the next frame");
    g.peds.update(g);
    p = g.peds.find(71);
    check(p && p->body.pos[1] < startY, "the dazed ped staggers backwards (state 29)");
    // the switch frame, then one process a frame: the timer runs out on process `timer`, and the cDazed is done then
    // or, when a sub-task was running, on the next
    int updates = 3;
    while (updates < timer + 4) {
        g.peds.update(g);
        ++updates;
        p = g.peds.find(71);
        if (!p || !Pedestrians::dazed(*p)) break;
        check(p->dazed.cur.sub != Pedestrians::Ped::Dazed::Run, "a ped not on fire never runs");
    }
    check(p && (updates == timer + 1 || updates == timer + 2) && !Pedestrians::dazed(*p) && !p->body.reacting(),
          "the daze lasts its timer, then the ped's own task comes back");

    // (the reactions are Rand16Critical's: from seed 1 the burning ped's ChoosePedReaction runs)
    bool ran = false, moving = false;
    {
        RandInit(1);
        Game fire;
        move(fire.player, 0);
        dazePed(fire, 72, 3 * 4096);
        Pedestrians::Ped& painted = dazePed(fire, 73, -3 * 4096);
        painted.body.palUpper = 7;
        Fires_SetPedOnFire(fire, 72);
        Fires_SetPedOnFire(fire, 73);
        fire.frame = 0;
        fire.fires.process(fire);
        Pedestrians::Ped* burning = fire.peds.find(72);
        check(burning && burning->dazed.pending && burning->dazed.next.timer == 100 && burning->dazed.next.burning,
              "a burning ped's fire point dazes it for 100 frames");
        check(!Pedestrians::dazed(*fire.peds.find(73)), "not a ped in the burnt palettes (+0x2AA 6 or 7)");
        fire.peds.update(fire);
        fire.frame = 2;
        fire.fires.process(fire);
        burning = fire.peds.find(72);
        check(burning && burning->dazed.on && !burning->dazed.pending && burning->dazed.cur.timer == 100,
              "a dazed ped's fire does not daze it again");
        for (int i = 0; i < 99 && !ran; ++i) {
            fire.peds.update(fire);
            burning = fire.peds.find(72);
            ran = burning && burning->dazed.cur.sub == Pedestrians::Ped::Dazed::Run && burning->dazed.cur.subBegun;
        }
        moving = ran && burning->wantsMovement;
    }
    check(ran && moving, "a burning ped runs about (2 to 5 of Rand16Critical(6))");
}

// A mission ped's daze: thread 2's cDazed puts its goto to sleep (back to pending) and the goto begins again after it
static void dazedMissionPed() {
    using Order = Pedestrians::Ped::Script::Order;
    const int32_t at[3] = {origin[0] + 3 * 4096, origin[1], origin[2]};
    const int32_t goal[3] = {origin[0] + 23 * 4096, origin[1], 0};
    RandInit(3);
    Game g;
    move(g.player, 0);
    const uint32_t uid = g.peds.createMissionPed(g, 1, at);
    // (no weapon manager: with this file's synthetic weapon tables a ped's weapon frame keeps it from walking)
    g.peds.find(uid)->script.weapons.reset();
    g.peds.setGoTo(*g.peds.find(uid), goal);
    g.peds.update(g);
    Pedestrians::Ped* p = g.peds.find(uid);
    check(p && p->script.cur.kind == Order::GoTo, "the mission ped's goto begins");
    GameTestAccess::flash(g);
    GameTestAccess::process(g);
    p = g.peds.find(uid);
    check(p && p->dazed.pending && p->dazed.next.timer > 240 && p->dazed.next.timer <= 250, "a flash bang dazes a mission ped");
    const uint16_t timer = p ? p->dazed.next.timer : 0;
    g.peds.update(g);
    p = g.peds.find(uid);
    check(p && p->dazed.on && p->script.cur.kind == Order::None && p->script.pending.kind == Order::GoTo &&
          p->script.pending.point[0] == goal[0], "the goto has its frame, then sleeps: it is the pending order again");
    int updates = 1;
    while (p && updates < timer + 4) {
        g.peds.update(g);
        ++updates;
        p = g.peds.find(uid);
        if (!p || !Pedestrians::dazed(*p)) break;
        check(p->script.cur.kind == Order::None && p->script.pending.kind == Order::GoTo,
              "while the cDazed has the hub the pending goto waits");
    }
    check(p && !Pedestrians::dazed(*p) && p->script.cur.kind == Order::None && p->script.pending.kind == Order::GoTo,
          "the daze ends with the goto still pending");
    const int32_t x = p ? p->body.pos[0] : 0;
    g.peds.update(g);
    p = g.peds.find(uid);
    check(p && p->script.cur.kind == Order::GoTo && p->script.pending.kind == Order::None,
          "the frame after, the slept goto begins again");
    for (int i = 0; i < 30; ++i) g.peds.update(g);
    p = g.peds.find(uid);
    check(p && p->body.pos[0] > x + 4096, "and the ped walks on to its point");

    // an order given during the daze replaces the slept one
    RandInit(3);
    Game h;
    move(h.player, 0);
    const uint32_t other = h.peds.createMissionPed(h, 1, at);
    h.peds.find(other)->script.weapons.reset();
    h.peds.setGoTo(*h.peds.find(other), goal);
    h.peds.update(h);
    GameTestAccess::flash(h);
    GameTestAccess::process(h);
    h.peds.update(h);
    h.peds.update(h);
    const int32_t back[3] = {origin[0] - 17 * 4096, origin[1], 0};
    h.peds.setGoTo(*h.peds.find(other), back);
    for (int i = 0; i < 260 && Pedestrians::dazed(*h.peds.find(other)); ++i) h.peds.update(h);
    h.peds.update(h);
    p = h.peds.find(other);
    check(p && p->script.cur.kind == Order::GoTo && p->script.cur.point[0] == back[0],
          "a goto the script gives during the daze replaces the slept one");
}

static void duplicateSuppression() {
    Game ordinary; ordinary.addPropExplosion(origin); ordinary.addPropExplosion(origin);
    check(GameTestAccess::count(ordinary)==2,"native Reset leaves radius suppression off by default");
    Game enabled; move(enabled.player,100); enabled.enableExplosionRadiusCheck(true);
    enabled.addPropExplosion(origin); enabled.addPropExplosion(origin,2048);
    check(GameTestAccess::count(enabled)==1,"explicit radius checking suppresses duplicate generic prop blasts regardless of scale");
    for (int i=0;i<3;++i) GameTestAccess::process(enabled);
    enabled.addPropExplosion(origin);
    check(GameTestAccess::count(enabled)==1,"a fired final-state explosion still suppresses nearby additions");
    for (int i=0;i<11;++i) GameTestAccess::process(enabled);
    enabled.addPropExplosion(origin);
    check(GameTestAccess::count(enabled)==1 && GameTestAccess::waiting(enabled,0,3),
          "expired explosions stop suppressing and a replacement gets its complete delay");
    enabled.enableExplosionRadiusCheck(false); enabled.addPropExplosion(origin);
    check(GameTestAccess::count(enabled)==2,"the script switch can disable checking without clearing existing explosions");

    auto nextShake = [](bool addDuplicate, int32_t offset[3]) {
        RandInit(0); Game g; move(g.player,0); g.enableExplosionRadiusCheck(true);
        g.camera.reset(g.player.pos,0); g.addPropExplosion(origin);
        const int32_t still[3]={};
        for (int i=0;i<3;++i) g.camera.update(g.player.pos,0,still,nullptr);
        if (addDuplicate) g.addPropExplosion(origin);
        g.camera.update(g.player.pos,0,still,nullptr); g.camera.shakeOffset(offset);
    };
    int32_t baseline[3], suppressed[3]; nextShake(false,baseline); nextShake(true,suppressed);
    check(std::equal(baseline,baseline+3,suppressed),"a suppressed addition does not restart camera shake or alter its random stream");

    // floor(sqrt(0x45FFFFFF)) is 34269 raw Q12 units. Height participates in the cutoff.
    for (int axis : {0,2}) for (int offset : {34269,34270}) {
        Game boundary; boundary.enableExplosionRadiusCheck(true); boundary.addPropExplosion(origin);
        int32_t at[3]; std::copy(origin,origin+3,at); at[axis]+=offset; boundary.addPropExplosion(at);
        check(GameTestAccess::count(boundary)==(offset==34269?1u:2u),
              "duplicate suppression retains the raw squared-distance boundary in both horizontal and vertical axes");
    }
    Game cells; cells.enableExplosionRadiusCheck(true);
    int32_t left[3]={origin[0]+24*4096,origin[1],0}; // one unit before this cell's edge
    int32_t right[3]={left[0]+2*4096,left[1],0};
    cells.addPropExplosion(left); cells.addPropExplosion(right);
    check(GameTestAccess::count(cells)==2,"nearby explosions outside the incoming half-unit cell rectangle are not suppressed");
    right[0]=left[0]+4096+1024; cells.addPropExplosion(right);
    check(GameTestAccess::count(cells)==2,"a half-unit query spanning a cell edge finds existing blasts in both cells");

    Game chain; move(chain.player,100); chain.enableExplosionRadiusCheck(true);
    chain.addPropExplosion(origin); chain.cars.push_back(makeCar(5)); VehicleTestAccess::dead(chain.cars[0]);
    chain.cars[0].uid=77; chain.cars[0].seatUser[0]=123;
    chain.peds.peds.resize(1); auto& driver=chain.peds.peds[0];
    driver.uid=123; driver.vehicle=77; driver.seat=0; driver.body.hidden=driver.body.attached=true;
    chain.cars[0].justDied=true; GameTestAccess::process(chain);
    check(GameTestAccess::count(chain)==1 && !chain.cars[0].justDied && chain.cars[0].dead(),
          "generic prop and vehicle blasts share suppression without cancelling the vehicle's death hook");
    check(driver.body.dead && !driver.body.hidden && !driver.body.attached && !driver.vehicle &&
          chain.cars[0].seatUser[0]==-1,"a suppressed vehicle blast still releases and kills its seated driver");
    chain.cars[0].releaseEffects();
}

static void flashBangAndWaterExplosion() {
    // cExplosionFlashBang::Process -> cBaseExplosion::DazeEntities(30, 900, 250) -> cPlayer::Daze
    Game flash; move(flash.player, 0);
    GameTestAccess::affectType(flash, 5);
    check(flash.screenFade.level() == 0x10000 && flash.screenFade.fading() &&
          (flash.screenFade.renderColour() & 0xFFFFFF00u) == 0xFFFFFF00u &&   // white fade (mode 0xBF), not the camera's black
          flash.player.health == 127 && !flash.player.reacting(),
          "flashbang daze starts a white screen fade-in from full level without dealing health damage or knockdown");
    flash.screenFade.tick();
    check(flash.screenFade.level() == 0x10000 - (0x10000 / 127),
          "flashbang daze fades in over its 127-frame maximum (DazeEntities' 250-strength point-blank daze, clamped)");

    Game farFlash; move(farFlash.player, 31);
    GameTestAccess::affectType(farFlash, 5);
    check(farFlash.screenFade.level() == 0 && !farFlash.screenFade.fading(),
          "flashbang daze leaves players beyond the 30-unit (900 squared) cutoff untouched");

    // cExplosionWaterExplosion::Process: state 1 emits surface splash + smoke; state 2 applies force at z = -7.5
    Game water; move(water.player, 0); water.player.pos[2] = -7 * 4096;
    GameTestAccess::affectType(water, 10, 1);
    check(water.player.health == 127 && !water.player.reacting(),
          "water explosion state 1 creates surface effects before the underwater force pulse");
    GameTestAccess::affectType(water, 10, 2);
    check(water.player.health == 127 && water.player.reacting(),
          "water explosion state 2 applies a zero-damage 7-unit force pulse centred at z = -7.5");

    // Explosion::AddExplosion exclusions for water splashes (8, 9) and hotdog blasts (11)
    Game splashExcl; splashExcl.enableExplosionRadiusCheck(true);
    const int32_t zeroVel[3] = {0, 0, 0};
    splashExcl.addPropExplosion(origin);
    splashExcl.addWaterSplash(origin, 8, zeroVel, -1);
    splashExcl.addHotDogExplosion(origin, zeroVel);
    check(GameTestAccess::count(splashExcl) == 3,
          "water splash and hotdog explosions bypass duplicate-radius suppression");

    // A sunk grenade (cGrenade::Destroy) queues a type-10 water explosion; the special-process loop runs its state
    // machine (cExplosionWaterExplosion::Process) and destroys it without re-queuing.
    Game waterFlow; move(waterFlow.player, 1000);
    waterFlow.addWaterExplosion(origin);
    check(GameTestAccess::count(waterFlow) == 1, "a sunk grenade queues exactly one water explosion");
    for (int i = 0; i < 40; ++i) GameTestAccess::process(waterFlow);
    check(GameTestAccess::count(waterFlow) == 0 && waterFlow.player.health == 127,
          "the water explosion advances through its states and destroys itself, harming nobody far away");
}

int main() {
    namespace fs=std::filesystem;
    const fs::path dir=fs::temp_directory_path()/"ctw-explosion-test"; fs::create_directories(dir);
    WeaponTables table{}; table.info[20].damage=80;
    for (int& life : table.traceLife) life=3;
    {
        std::ofstream f(dir/"weapon_tables.bin",std::ios::binary);
        f.write("CTWWPN01",8); f.write((const char*)table.info,sizeof table.info);
        f.write((const char*)table.defaultAmmo,sizeof table.defaultAmmo); f.write((const char*)table.traceLife,sizeof table.traceLife);
    }
    check(Weapons_Init(dir.string()),"synthetic blast weapon table loads");
    RandInit(0); arithmetic(); pedestrians(); vehicles(); queues(); propHealth(); flashBang(); dazeAnimations(); dazedPeds(); dazedMissionPed(); duplicateSuppression();
    flashBangAndWaterExplosion();
    fs::remove_all(dir);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
