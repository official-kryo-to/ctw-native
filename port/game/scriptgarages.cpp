// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "scriptgarages.h"
#include "garages.h"
#include "os/datafile.h"
#include <algorithm>
#include <cstring>

namespace {
uint64_t squareDistance(const int32_t a[3],const int32_t b[3]) {
    uint64_t sum = 0;
    for (int k=0;k<3;++k) {
        const int64_t d = (int32_t)((uint32_t)a[k]-(uint32_t)b[k]);
        sum += (uint64_t)(d*d);
    }
    return sum;
}
}

bool ScriptGarages::load(const std::string& dataDir,const Garages& physical) {
    std::vector<uint8_t> bytes;
    return Data_ReadAll(dataDir+"/garage_tables.bin",bytes) && load(bytes,physical);
}

bool ScriptGarages::load(const std::vector<uint8_t>& bytes,const Garages& physical) {
    if (bytes.size()!=456 || std::memcmp(bytes.data(),"CTWGAR01",8) || !physical.count()) return false;
    count_ = total_ = active_ = cursor_ = 0; ready_ = false;
    records_ = {}; positions_ = {};
    for (int i=0;i<27;++i) {
        int32_t p[3],type;
        std::memcpy(p,bytes.data()+24+i*16,12);
        std::memcpy(&type,bytes.data()+36+i*16,4);
        if (add(p,type,physical)<0) return false;
    }
    ready_ = true;
    // Not ported: Init's car-preserver callbacks, save-car reset, marker cleanup and Wait(1,CheckGarages)
    // (vehicle storage/resource/handler lifetimes are absent). This initializes definitions, not live storage.
    return true;
}

int ScriptGarages::add(const int32_t p[3],int type,const Garages& physical) {
    if (count_>26) return -1;
    Record& r = records_[count_];
    r.physical = physical.closest(p);
    if (r.physical<0) return -1; // original dereferences its result; no fabricated garage when physical data is missing
    r.type = type;
    physical.insidePosition(r.physical,r.centre);
    addPosition(r.centre);
    r.locked = type==3;
    if (r.locked) remove(count_);
    r.handler = -1;
    return count_++;
}

void ScriptGarages::addPosition(const int32_t p[3]) {
    if (active_!=total_) positions_[total_] = positions_[active_];
    positions_[active_] = {p[0],p[1],(int16_t)((uint32_t)p[2]>>4),total_,0};
    ++total_; ++active_; cursor_ = 0;
}

int ScriptGarages::positionIndex(int id) const {
    for (int i=0;i<total_;++i) if (positions_[i].id==id) return i;
    return total_; // original returns the end pointer
}

bool ScriptGarages::canRemove(int id) const {
    const int i = positionIndex(id);
    // GarageLeavesArea returns immediately for a negative handler index. Its active-handler cleanup is missing.
    return i>=active_ || positions_[i].flag==0 || records_[id].handler<0;
}

void ScriptGarages::remove(int id) {
    const int i = positionIndex(id);
    if (i>=active_) return;
    // Callers preflight canRemove. A nonzero flag invokes GarageLeavesArea; its supported negative-handler
    // branch does nothing, then Remove clears the flag before moving the position to the inactive suffix.
    positions_[i].flag = 0;
    --active_;
    std::swap(positions_[i],positions_[active_]);
    cursor_ = 0;
}

void ScriptGarages::reinstate(int id) {
    for (int i=active_;i<total_;++i) if (positions_[i].id==id) {
        std::swap(positions_[i],positions_[active_++]);
        cursor_ = 0;
        return;
    }
}

// GarageManager::GetIdForClosestGarage
int ScriptGarages::closest(const int32_t p[3],bool includeActive,bool includeLocked,int type,uint32_t limit) const {
    int best = -1;
    for (int i=0;i<count_;++i) {
        const Record& r = records_[i];
        if (type!=4 && type!=r.type) continue;
        if (r.handler!=-1 && !includeActive) continue;
        const uint32_t d = (uint32_t)(squareDistance(r.centre,p)>>24);
        if (d<limit && (r.handler!=-1 || !r.locked || includeLocked)) { best = i; limit = d; }
    }
    return best;
}

// GarageManager::GetGarageIdForSafehouse
int ScriptGarages::forSafehouse(const int32_t p[3]) const { return closest(p,true,false,0,0xE10); }

int ScriptGarages::lockTarget(const int32_t p[3],int type) const {
    const int id = closest(p,true,true,type,0xE10);
    return id<0 || (int64_t)squareDistance(records_[id].centre,p)>0x23FFFFFF ? -1 : id;
}

int ScriptGarages::closestPhysical(const int32_t p[3],int type) const {
    const int id = closest(p,true,true,type,0xE10);
    return id<0 ? -1 : records_[id].physical;
}
bool ScriptGarages::setMissionLock(const int32_t p[3],bool locked) {
    const int id = lockTarget(p,3);
    if (id<0) return false;
    records_[id].locked = locked;
    if (locked) remove(id); else reinstate(id);
    return true;
}

void ScriptGarages::lockAllMission() {
    for (int i=0;i<count_;++i) if (records_[i].type==3) { records_[i].locked = true; remove(i); }
}

// cPositionList::Update, for the mission garages and the Pay 'n' Sprays (type 2): within 0x47FF4 on both axes of the player. (The original first sorts out
// those near his square of the map, which only saves it the others.)
void ScriptGarages::updateMission(const int32_t p[3],const std::function<void(int)>& enters,const std::function<void(int)>& leaves) {
    constexpr uint32_t r = 0x47FF4;
    for (int i=0;i<active_;++i) {
        Position& at = positions_[i];
        Record& garage = records_[at.id];
        if (garage.type!=3 && garage.type!=2) continue;
        const uint32_t dx = (uint32_t)at.x-((uint32_t)p[0]-r), dy = (uint32_t)at.y-((uint32_t)p[1]-r);
        if (dx>2*r || dy>2*r) {
            if (at.flag && garage.type==3) leaves(at.id);
            if (at.flag) garage.free = false;
            at.flag = 0;
        } else if (at.flag!=1) {
            at.flag = 1;
            if (garage.type==3) enters(at.id);
            else garage.free = freeRespray_;
        }
    }
}

bool ScriptGarages::canSetSafehouseLock(const int32_t p[3],bool locked) const {
    if (!ready_) return false;
    const int id = lockTarget(p);
    return id<0 || !locked || (records_[id].handler<0 && canRemove(id));
}

bool ScriptGarages::setSafehouseLock(const int32_t p[3],bool locked) {
    if (!canSetSafehouseLock(p,locked)) return false;
    const int id = lockTarget(p);
    if (id<0) return true; // the original explicitly does nothing for no match or distance beyond 0x23FFFFFF
    // Not ported: locking an active handler calls LockGarage/Cleanup, decrements handler count and sets flag 2
    // (player exit-car/OJ suspension, retained vehicle resources and handler callbacks are missing). Preflight stops it.
    records_[id].locked = locked;
    if (locked) remove(id); else reinstate(id);
    return true;
}

bool ScriptGarages::lockAllSafehouses() {
    if (!ready_) return false;
    // Preflight the entire operation so an unavailable handler cannot leave a partially changed set of locks.
    for (int i=0;i<21;++i) if (!records_[i].type && (records_[i].handler>=0 || !canRemove(i))) return false;
    for (int i=0;i<21;++i) if (!records_[i].type) { records_[i].locked = true; remove(i); }
    // Not ported: the same active-handler cleanup branch as setSafehouseLock (preflight rejects it).
    return true;
}
