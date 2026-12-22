// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "driving.h"
#include "os/datafile.h"
#include "random.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
int32_t divideQ12(int32_t numerator, int32_t denominator) {
    return denominator ? (int32_t)(((int64_t)numerator * 4294967296LL / denominator) >> 20) : 0;
}
int32_t length3(const int32_t v[3]) {
    return (int32_t)std::sqrt((double)((int64_t)v[0]*v[0] + (int64_t)v[1]*v[1] + (int64_t)v[2]*v[2]));
}
// ATan2(cFixed, cFixed): atan2f x 10430, truncated
int16_t atan2q(int32_t y, int32_t x) {
    return (int16_t)std::clamp((int)(atan2f((float)y, (float)x) * 10430.f), -0x8000, 0x7FFF);
}
// cDirectVehicleControl's steer to take out a heading error: -(error / 10 degrees), at most full lock
int32_t steerAgainst(int16_t error) {
    const int32_t s = (int32_t)((((int64_t)error << 32) / 1820) >> 20);
    return -std::clamp(s, -0x1000, 0x1000);
}
// Angle result at 0x6dfc94 (ATan uses the original float conversion and truncation).
int16_t targetAngle(int32_t dp, bool negative) {
    dp = std::clamp(dp, -4096, 4096);
    int angle = 0x4000;
    if (dp) {
        const int32_t ratio = divideQ12((int32_t)std::sqrt((double)(0x1000000LL - (int64_t)dp*dp)), std::abs(dp));
        const int a = std::clamp((int)(atanf((float)ratio * 0.000244140625f) * 10430.f), -32768, 32767);
        angle = dp < 0 ? -32768 - a : a;
    }
    return (int16_t)(negative ? -angle : angle);
}
}

bool DrivingProps::load(const std::string& path) {
    loaded_ = policeLoaded_ = version4_ = false;
    std::vector<uint8_t> data;
    const size_t size=sizeof values_+sizeof reverseFirst_+sizeof reverseSecond_+sizeof reverseSteering_;
    if (!Data_ReadAll(path, data) || data.size()<8) return false;
    const bool version4 = std::memcmp(data.data(),"CTWDRIV4",8)==0;
    const bool version3 = version4 || std::memcmp(data.data(),"CTWDRIV3",8)==0;
    const size_t policeSize=sizeof pursuitOffsets_+sizeof pursuitNext_+sizeof pursuitRemap_+sizeof speedValues_;
    const size_t extraSize=version4 ? sizeof collisionDamage_+sizeof wayPoints_+4 : 0;
    if ((!version3 && std::memcmp(data.data(),"CTWDRIV2",8)) || data.size()!=8+size+(version3?policeSize:0)+extraSize) return false;
    std::memcpy(values_, data.data() + 8, sizeof values_);
    size_t offset=8+sizeof values_;
    std::memcpy(reverseFirst_,data.data()+offset,sizeof reverseFirst_);offset+=sizeof reverseFirst_;
    std::memcpy(reverseSecond_,data.data()+offset,sizeof reverseSecond_);offset+=sizeof reverseSecond_;
    std::memcpy(reverseSteering_,data.data()+offset,sizeof reverseSteering_);offset+=sizeof reverseSteering_;
    if (version3) {
        std::memcpy(pursuitOffsets_,data.data()+offset,sizeof pursuitOffsets_);offset+=sizeof pursuitOffsets_;
        std::memcpy(pursuitNext_,data.data()+offset,sizeof pursuitNext_);offset+=sizeof pursuitNext_;
        std::memcpy(pursuitRemap_,data.data()+offset,sizeof pursuitRemap_);offset+=sizeof pursuitRemap_;
        std::memcpy(speedValues_,data.data()+offset,sizeof speedValues_);offset+=sizeof speedValues_;
        if (version4) {
            std::memcpy(collisionDamage_,data.data()+offset,sizeof collisionDamage_);offset+=sizeof collisionDamage_;
            std::memcpy(wayPoints_,data.data()+offset,sizeof wayPoints_);offset+=sizeof wayPoints_;
            int32_t terminator;
            std::memcpy(&terminator,data.data()+offset,4);
            if (terminator!=-0x1000) return false;   // (GetClosest stops at this x)
            version4_=true;
        }
        for (const auto& pair:pursuitOffsets_) for (int32_t value:pair)
            if (value < -100*4096 || value > 100*4096) return false;
        for (int32_t value:pursuitNext_) if (value<0 || value>=15) return false;
        for (int64_t value:pursuitRemap_) if (value<0 || value>=15) return false;
        for (int32_t value:speedValues_) if (value<0 || value>255) return false;
        policeLoaded_=true;
    }
    loaded_ = true;
    return true;
}

bool DrivingProps::pursuitOffset(int index,int32_t out[2]) const {
    if (!policeLoaded_ || index<0 || index>=15) return false;
    out[0]=pursuitOffsets_[index][0];out[1]=pursuitOffsets_[index][1];return true;
}
int DrivingProps::pursuitNext(int index) const { return policeLoaded_ && index>=0 && index<30 ? pursuitNext_[index] : -1; }
int DrivingProps::pursuitRemap(int index) const { return policeLoaded_ && index>=0 && index<8 ? (int)pursuitRemap_[index] : -1; }
int DrivingProps::speedValue(int index) const { return policeLoaded_ && index>=0 && index<5 ? speedValues_[index] : 0; }

bool DrivingProps::reverseTimes(int attempt,uint16_t& first,uint16_t& second,uint16_t& pattern) const {
    if (!loaded_ || attempt<0) return false;
    // cGotoTargetInVehicleStraightLine::SetReverseTime1
    if (attempt>1) {
        second=10000;
        first=(uint16_t)(Rand16Critical(100)+10000);
        pattern=(uint16_t)(Rand16Critical(7)+2);
    } else {
        pattern=(uint16_t)attempt;
        first=reverseFirst_[attempt];second=reverseSecond_[attempt];
    }
    return true;
}

int32_t DrivingProps::reverseSteer(uint16_t pattern,bool secondPhase) const { // cGotoTargetInVehicleStraightLine::ReverseSteer
    return loaded_ && pattern<10 ? reverseSteering_[pattern][secondPhase ? 1 : 0] : 0;
}

int32_t DrivingProps::maxAcceleration(int vehicle, int gear) const {
    if (!loaded_ || vehicle < 0 || vehicle >= 103 || gear < 1 || gear > 5) return 0;
    return values_[vehicle][gear-1][0] * 4096;
}

bool DrivingProps::accelDecel(int vehicle, int gear, int32_t& acceleration, int32_t& deceleration) const {
    if (!loaded_ || vehicle < 0 || vehicle >= 103 || gear < 1 || gear > 5) return false;
    int a = values_[vehicle][gear-1][0], d = values_[vehicle][gear-1][1];
    if (!a) {
        // ComputeDrivingIK tries the preceding pair once, then uses its explicit 1/1 default.
        if (gear > 1) { a = values_[vehicle][gear-2][0]; d = values_[vehicle][gear-2][1]; }
        else if (vehicle > 0) { a = values_[vehicle-1][4][0]; d = values_[vehicle-1][4][1]; }
        if (!a) { acceleration = deceleration = 4096; return true; }
    }
    acceleration = a * 4096;
    deceleration = -d * 4096;
    return acceleration > 0 && deceleration > 0;
}

// Fixed-position target branch of the native driving-data constructor, with ComputeDrivingIK's planar flag.
DrivingData::DrivingData(const Vehicle& vehicle, const int32_t target[3], const int32_t* targetMotion) {
    if (targetMotion) std::copy(targetMotion,targetMotion+3,targetVelocity);
    int32_t delta[3];
    for (int i=0;i<3;++i) delta[i] = target[i] - vehicle.pos[i];
    delta[2]=0;
    distance = length3(delta);
    for (int i=0;i<3;++i) direction[i] = distance ? divideQ12(delta[i], distance) : vehicle.fwd[i];
    int64_t f=0, r=0, speedDot=0;
    const int32_t speed=length3(vehicle.vel);
    for (int i=0;i<3;++i) {
        f += (int64_t)vehicle.fwd[i]*direction[i];
        r += (int64_t)vehicle.right[i]*direction[i];
        const int32_t motion=speed ? divideQ12(vehicle.vel[i],speed) : vehicle.fwd[i];
        speedDot += (int64_t)vehicle.fwd[i]*motion;
    }
    angle = targetAngle((int32_t)(f>>12), r < 0);
    side=std::clamp((int32_t)(r>>12),-4096,4096);
    forwardSpeed = (int32_t)(((speedDot>>12)*speed)>>12);
}

void DrivingRecovery::newTask() {
    remaining_=switchAt_=pattern_=0;
    active_=turnPositive_=hitBehind_=false;
}

void DrivingStuck::update(const Vehicle& v,bool requested,const int32_t before[3]) {
    if (!requested) { tracking=stuck=false;frames=0;return; }
    if (!tracking) {
        int64_t moved=0;
        for (int k=0;k<3;++k) { const int64_t delta=(int64_t)v.pos[k]-before[k];moved+=delta*delta; }
        if (moved>=1509950) return;
        origin[0]=v.pos[0];origin[1]=v.pos[1];frames=0;tracking=true;
    }
    const int64_t dx=(int64_t)v.pos[0]-origin[0],dy=(int64_t)v.pos[1]-origin[1];
    if (dx*dx+dy*dy>=0x1000000) { tracking=stuck=false;frames=0; }
    else stuck=++frames>=46;
}

bool DrivingRecovery::update(const Vehicle& vehicle,const DrivingProps& props,const DrivingData& data,
                             bool stuck,Vehicle::Controls& controls,bool bumped) {
    if (vehicle.hitBehind) hitBehind_=true;   // cGotoTargetInVehicleStraightLine::OnCollision
    if ((stuck || bumped) && !active_) {
        if (bumped) attempts_&=1;   // +0x962: +0xB66 back to its low bit
        if (!props.reverseTimes(attempts_,remaining_,switchAt_,pattern_)) return false;
        hitBehind_=false;
        turnPositive_=data.side<0;
        active_=true;
        resetAttempts_=800;
        ++attempts_;
    }
    if (remaining_) {
        --remaining_;
        if (hitBehind_) { active_=false;remaining_=0; }
    }
    if (active_) {
        if (remaining_>=61) {
            const int32_t steering=props.reverseSteer(pattern_,remaining_<=switchAt_);
            controls.steer=turnPositive_ ? steering : -steering;
            controls.throttle=(int64_t)vehicle.vel[0]*vehicle.vel[0]+(int64_t)vehicle.vel[1]*vehicle.vel[1]+(int64_t)vehicle.vel[2]*vehicle.vel[2] > 3011704640LL ? 0 : -4096;
            controls.handbrake=false;
            return true;
        }
        if (remaining_) {   // (qword_478B48; its +0xA3, which no wheeled vehicle reads, is no handbrake)
            controls.throttle=4096;controls.steer=0;controls.handbrake=false;
            return true;
        }
        active_=false;
    } else if (resetAttempts_ && !--resetAttempts_) attempts_=0;
    return false;
}

int32_t DrivingData::steering(const DrivingConstraints& c) const { // sDrivingData::GetSteering
    const int16_t adjusted = angle < -50 ? (int16_t)(angle+50) : angle > 50 ? (int16_t)(angle-50) : 0;
    return std::clamp(divideQ12(adjusted,c.steeringLock), -4096,4096);
}

int32_t DrivingData::timeToTurn(const DrivingConstraints& c) const { // sDrivingData::GetTimeToTurnThroughAngle
    return c.turnRate ? divideQ12(std::abs((int)angle),c.turnRate) : 0;
}

int32_t DrivingData::speedForSteering(const DrivingConstraints& c) const { // sDrivingData::GetSpeedAllowingForSteering
    if (!c.turnRate) return 0x80000;
    const int32_t halfTime = (int32_t)(((int64_t)std::abs((int)angle) * 4294967296LL / c.turnRate) >> 21);
    return halfTime < 41 ? 0x80000 : std::clamp(divideQ12(distance,halfTime),0x8000,0x80000);
}

int32_t DrivingData::speedForDeceleration(const DrivingConstraints& c) const { // sDrivingData::GetSpeedAllowingForDeceleration
    return (int32_t)std::sqrt((double)(uint64_t)((int64_t)length3(targetVelocity)*4096 + 2LL*distance*c.deceleration));
}

int32_t DrivingData::gas(const DrivingConstraints& c, int32_t desiredSpeed, int32_t maxGas) const { // sDrivingData::GetGasToAcquireSpeed
    const int32_t change = (int32_t)(((uint32_t)desiredSpeed-(uint32_t)forwardSpeed) * 30u);
    if (change < -204800) return std::max(divideQ12((int32_t)((uint32_t)change-204800u),c.deceleration),-4096);
    if (change <= 40960) return 0;
    return std::min(divideQ12(change-40960,c.acceleration),maxGas);
}

bool AIDriving::constraints(const Vehicle& v, const DrivingProps& props, DrivingConstraints& out) {
    // Angle limits from 0x8ef860, followed by the gear override at 0x8f44f4. The unused engine-force field is omitted.
    out.steeringLock = (int16_t)((int32_t)(((int64_t)v.steerLock_ * 0x28BE630000000LL) >> 32) >> 17);
    int32_t lock;
    if (v.gear_ < 0) out.turnRate = 10010;
    else {
        const int64_t t = ((int64_t)v.speed() * 0x399900000LL) & (int64_t)0xFFFFFFFF00000000ULL;
        lock = std::max((int32_t)(((int64_t)(v.steerLock_/2)*4096 - ((t/6590)>>20)*v.steerSpeedRed_)>>12),0);
        out.turnRate = (int16_t)(((uint64_t)(uint32_t)lock * 42722864) >> 24);
    }
    if (v.gear_ > 0) return props.accelDecel(v.infoId,v.gear_,out.acceleration,out.deceleration);
    // sVehicleDrivingInfo::PatchUp: reverse/neutral keep the vehicle-type branches instead of the gear table.
    switch (v.infoId) {
    case 4: out.acceleration=50761;out.deceleration=58425;break;
    case 7: out.acceleration=14848;out.deceleration=28520;break;
    case 8: out.acceleration=85348;out.deceleration=75415;break;
    case 9: out.acceleration=54587;out.deceleration=101470;break;
    case 12: out.acceleration=66232;out.deceleration=159858;break;
    case 13: out.acceleration=119713;out.deceleration=99983;break;
    case 14: out.acceleration=156004;out.deceleration=157667;break;
    case 19: out.acceleration=42258;out.deceleration=39346;break;
    case 21: out.acceleration=110895;out.deceleration=93200;break;
    case 30: out.acceleration=123629;out.deceleration=101814;break;
    case 34: out.acceleration=115396;out.deceleration=94306;break;
    case 40: out.acceleration=27648;out.deceleration=38547;break;
    default:out.acceleration=143892;out.deceleration=86413;break;
    }
    return true;
}

Vehicle::Controls AIDriving::towards(const Vehicle& vehicle, const DrivingProps& props,
                                   const int32_t target[3], int32_t speedLimit, const int32_t* targetMotion,
                                   bool avoiding) {
    Vehicle::Controls result;
    DrivingConstraints c;
    if (!constraints(vehicle,props,c)) return result;
    const DrivingData data(vehicle,target,targetMotion);
    result.steerDirect = true;
    result.steer = data.steering(c);
    // (W27: no slowing for a way round; a moving target's speed along the way there counts on top of the stopping speed)
    int32_t stopping = 0x80000;
    if (!avoiding) {
        stopping = data.speedForDeceleration(c);
        if (targetMotion)
            stopping += (int32_t)(uint32_t)((uint64_t)((int64_t)targetMotion[0]*data.direction[0]+(int64_t)targetMotion[1]*data.direction[1]+
                                                       (int64_t)targetMotion[2]*data.direction[2])>>12);
    }
    const int32_t wanted = std::min({stopping,speedLimit,data.speedForSteering(c)});
    result.noReverse = wanted >= 1;
    result.throttle = data.gas(c,std::max(0,wanted));
    return result;
}

DirectVehicleControl::DirectVehicleControl(Action action, uint32_t frames, const Vehicle& vehicle)
    : action_(action), timer_(frames) {
    at_[0] = vehicle.pos[0];
    at_[1] = vehicle.pos[1];
    heading_ = (uint16_t)-atan2q(-vehicle.fwd[0], vehicle.fwd[1]);
    turn_ = action == HandbrakeTurn || action == HandbrakeTurnRight ? 0x4000 : 0;   // (actions 3 and 4 without a given angle)
}

bool DirectVehicleControl::process(const Vehicle& vehicle, uint32_t frameCounter, Vehicle::Controls& yoke) {
    // +0xA2 and +0xA3 set, +0x7D cleared (the stuck list's check, which the port has no list for)
    yoke.steerDirect = true;
    const int16_t facing = atan2q(-vehicle.fwd[0], vehicle.fwd[1]);
    const int32_t turned = heading_ + facing;          // how far it has turned since (W23)
    const int16_t error = (int16_t)-turned;
    const int32_t speed = vehicle.speed();             // cSimpleMover::GetSpeed
    bool forced = false;
    switch (action_) {
    case Handbrake:
    case HandbrakeLeft:
        yoke.steer = action_ == HandbrakeLeft ? -0x1000 : 0;
        yoke.handbrake = true;
        break;
    case Stop: {
        // harder the further it has gone past the point, up to 5 units: -1 to -10 (UpdatePhysics takes the speed
        // down for anything past -1)
        const int32_t dx = (int32_t)((uint32_t)vehicle.pos[0] - (uint32_t)at_[0]);
        const int32_t dy = (int32_t)((uint32_t)vehicle.pos[1] - (uint32_t)at_[1]);
        const uint32_t d = (uint32_t)std::sqrt((double)(uint64_t)((int64_t)dx * dx + (int64_t)dy * dy));
        int32_t ratio = (int32_t)(((int64_t)((uint64_t)d << 32) / 0x5000) >> 20);
        ratio = std::max(std::min(ratio, 0x1000), 0);
        yoke.throttle = speed ? -(0x1000 + 9 * ratio) : 0;
        yoke.steer = steerAgainst(error);
        yoke.alignToMotion = yoke.noReverse = true;
        return speed <= 0x198;
    }
    case BrakeStop: {
        yoke.throttle = -0x1800;
        int16_t nudge = 0;
        if ((frameCounter + (vehicle.uid & 0xFF) & 7) == 7)   // +0x63, timeslice 0
            nudge = (int16_t)((error < 0 ? -0x71C : 0x71C) - turned);
        yoke.steer = steerAgainst(nudge);
        yoke.alignToMotion = yoke.noReverse = true;
        return speed < 0x199;
    }
    case Forward:
    case Reverse:
        yoke.throttle = action_ == Forward ? 0x1000 : -0x1000;
        yoke.steer = 0;
        break;
    case HandbrakeRight:
        yoke.steer = 0x1000;
        yoke.handbrake = true;
        break;
    case HandbrakeTurnRight:
    case HandbrakeTurn: {
        const int32_t side = action_ == HandbrakeTurn ? -0x1000 : 0x1000;
        const int16_t t = (int16_t)turned;
        const int16_t amount = (int16_t)(t < 0 ? -t : t);
        if (speed < 0x5000 || amount > turn_) { forced = true; break; }   // too slow, or turned enough
        if (amount <= (3 * turn_ < 0 ? 3 * turn_ + 3 : 3 * turn_) >> 2) {
            if (state_) { yoke.throttle = 0x1000; forced = true; break; }
            yoke.handbrake = true;
            yoke.throttle = 0x1000;
            yoke.steer = side;
        } else {
            // the last quarter: counter-steer for 4 frames, then done
            yoke.throttle = 0x1000;
            yoke.steer = -side;
            if (!state_) state_ = 4;
            else if (!(state_ = (uint8_t)(state_ - 1))) forced = true;
        }
        break;
    }
    }
    const uint32_t before = timer_;   // its frames run down one a frame (1 << the timeslice)
    timer_ = before < 1 ? 0 : before - 1;
    return forced || before <= 1;
}
