// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "sound.h"
#include "game.h"
#include "pedcomments.h"
#include "random.h"
#include "audio/audio.h"
#include "os/os.h"
#include <algorithm>

void Sound::conversation(Game& game,uint32_t uid) {
    conversationAt(game,uid,(uint32_t)(OS_TimeAccurate()*1000.0));
}

void Sound::copWantsArrest(Game& game, uint32_t uid) {
    commentAt(game, uid, 1, 70, 600, (uint32_t)(OS_TimeAccurate()*1000.0));
}

bool Sound::conversationAt(Game& game,uint32_t uid,uint32_t now) {
    return commentAt(game,uid,5,70,600,now);
}

void Sound::bulletHitPed(Game& game,uint32_t uid) {
    // cAudioManager::AddBulletHitPed: at most one pain comment every 5 to 34 frames (+0x30A9), comment type 0x19 at
    // volume 0x50, radius 900 (heard within 30 units)
    if(!ok() || bulletHitFrames_)return;
    bulletHitFrames_=(uint8_t)(Rand32NonCritical(30)+5);
    commentAt(game,uid,0x19,0x50,0x384,(uint32_t)(OS_TimeAccurate()*1000.0));
}

void Sound::addPedComment(Game& game,uint32_t uid,int type,int volume,int radius) {
    // cAudioManager::AddPedComment with its bool set: the sound system being up (+0x2D90, as in bulletHitPed) and
    // comments on (+0x30C5) are checked in commentAt.
    // Not ported: its skip of the ped whose 16-bit id (cPed +0x72) is 0x38 (CMP W2,#0x38): the port's ped uids are
    // not the original's ids, so no port ped is that one.
    // Not ported: cPedComment::GetComment's sample choice by gender, cop flag (GetInfo), ethnicity (GetEthnicType):
    // commentAt takes the range of the ped's body set instead.
    // Not ported: the bool-clear form of cPedComment::Add (a speaker that is not a ped); no caller in the port passes it.
    commentAt(game,uid,type,volume,radius,(uint32_t)(OS_TimeAccurate()*1000.0));
}

bool Sound::commentAt(Game& game,uint32_t uid,int type,int volume,int radius,uint32_t now) {
    // cPedComment::Add (0x6b40b8) and GetComment (0x6b45a8) for a ped. Types 3 and 0x15 (remapped by ethnicity and
    // refused by cops and some peds) and 0x16 (only near the player) are not handled here.
    if(!pedCommentsActive)return false;   // cAudioManager::AddPedComment: +0x30C5
    if(!ok() || !commentTables_.loaded || type<0 || type>=26 || type==3 || type==0x15 || type==0x16)return false;
    const Pedestrians::Ped* speaker=nullptr;
    for(const auto& ped:game.peds.peds)if(ped.uid==uid){speaker=&ped;break;}
    if(!speaker || speaker->body.dead || speaker->body.hidden || (speaker->type|4)==6)return false;
    if(speaker->vehicle && type!=7 && type!=8)return false;   // only types 7 and 8 are said in a vehicle
    auto& timing=commentTables_.timing[type];
    const auto& range=commentTables_.samples[speaker->body.bodySet==0][type];
    auto& history=commentHistory_[uid];
    const uint64_t since=(uint64_t)now-history.time;
    if(timing.nextAllowed>=now || since<=timing.ownGap || (history.type==type && since<=timing.repeatGap) || range.count<=0)return false;
    const int sample=range.first+(uint16_t)Rand16NonCritical(range.count);
    const bool small=range.count<5;
    int activeSamples[2];int activeCount=0;
    for(const auto& v:comments_)if(v.active)activeSamples[activeCount++]=v.sample;
    if(pedcomment::isCommentInRecentMemory(commentTables_,sample,small,activeSamples,activeCount))return false;
    CommentVoice* voice=nullptr;
    for(auto& candidate:comments_)if(!candidate.active){voice=&candidate;break;}
    if(!voice)return false;
    auto& entity=people_[uid];std::copy_n(speaker->body.pos,3,entity.pos);
    const int slot=addEvent(entity,60,volume,radius,sample); // assembly at 0x6b42a0 / 0x6b42f4
    if(slot<0)return false;
    *voice={true,uid,slot,sample,(uint64_t)now+2000};
    timing.nextAllowed=(uint64_t)now+timing.peerGap+Rand32NonCritical(timing.randomGap);
    pedcomment::storeCommentInRecentMemory(commentTables_,smallCommentCursor_,largeCommentCursor_,sample,small);
    history={type,now};return true;
}

void Sound::updatePedComments(Game& game) {
    // cPedComment::Process (0x6b3f14): once per frame, retire each of the two active comment voices when its
    // audio slot has finished (event 0x9C) or its reservation deadline has passed (native 0x6b4030 / 0x6b4074).
    // The port also drops entities whose ped has gone.
    const uint32_t now=(uint32_t)(OS_TimeAccurate()*1000.0);
    for(auto it=people_.begin();it!=people_.end();) {
        const Pedestrians::Ped* speaker=nullptr;
        for(const auto& ped:game.peds.peds)if(ped.uid==it->first){speaker=&ped;break;}
        if(!speaker) {
            stopSlots(it->second);commentHistory_.erase(it->first);it=people_.erase(it);continue;
        }
        std::copy_n(speaker->body.pos,3,it->second.pos);processEntity(game,it->second,false);++it;
    }
    for(auto& voice:comments_)if(voice.active) {
        auto entity=people_.find(voice.uid);
        if(entity==people_.end()) {voice.active=false;continue;}
        auto& slot=entity->second.s[voice.slot];
        if(slot.event==0x9C)voice.active=false;
        else if(slot.voice && voice.deadline<now) {
            // Native 0x6b3f14 releases the comment reservation; the sample itself may finish naturally.
            voice.active=false;
        }
    }
}
