// SPDX-License-Identifier: GPL-3.0-only
#include "native_netcode.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace reo_network::native {
namespace {
uint16_t be16(const uint8_t* p) { return uint16_t(uint16_t(p[0]) << 8 | p[1]); }
uint32_t be32(const uint8_t* p) { return uint32_t(be16(p)) << 16 | be16(p + 2); }
uint64_t be64(const uint8_t* p) { return uint64_t(be32(p)) << 32 | be32(p + 4); }
void put16(std::vector<uint8_t>& b, size_t p, uint16_t v) { b[p] = uint8_t(v >> 8); b[p+1] = uint8_t(v); }
void put32(std::vector<uint8_t>& b, size_t p, uint32_t v) { put16(b,p,uint16_t(v>>16)); put16(b,p+2,uint16_t(v)); }
void put64(std::vector<uint8_t>& b, size_t p, uint64_t v) { put32(b,p,uint32_t(v>>32)); put32(b,p+4,uint32_t(v)); }
float beFloat(const uint8_t* p) { auto v = be32(p); float f; std::memcpy(&f,&v,4); return f; }
void putFloat(std::vector<uint8_t>& b,size_t p,float f) { uint32_t v; std::memcpy(&v,&f,4); put32(b,p,v); }
bool newer(uint32_t a, uint32_t b) { const auto d = a-b; return d && d < 0x80000000u; }
bool valid(const Motion& m) {
    return m.slot < 4 && std::all_of(m.xyz.begin(),m.xyz.end(),[](float v){ return std::isfinite(v) && std::abs(v) < 1e7f; });
}
bool valid(const EnemySample& e) {
    return !(e.family&EnemyHiddenBit) && std::all_of(e.xyz.begin(),e.xyz.end(),[](float v){ return std::isfinite(v) && std::abs(v) < 1e7f; }) &&
        std::isfinite(e.frame) && std::abs(e.frame) < 1e6f;
}
bool valid(const EnemyFrame& f) {
    if (f.room >= 128 || f.authority >= 4 || f.count > MaxEnemies) return false;
    for (size_t i=0;i<f.count;++i) {
        if (!valid(f.enemies[i])) return false;
        for (size_t j=0;j<i;++j) if (f.enemies[j].id==f.enemies[i].id) return false;
    }
    return true;
}
float lerp(float a,float b,double t) { return float(a+(b-a)*t); }
uint16_t lerpAngle(uint16_t a,uint16_t b,double t) {
    const int delta=int16_t(uint16_t(b-a));
    return uint16_t(int(a)+int(std::lround(delta*t)));
}
const EnemySample* findEnemy(const EnemyFrame& f,uint8_t id) {
    for (size_t i=0;i<f.count;++i) if (f.enemies[i].id==id) return &f.enemies[i];
    return nullptr;
}
bool snap(const uint8_t* b,size_t n) {
    return n >= 20 && (be32(b+n-4) == 0xba476611u || be32(b+n-4) == 0xba476610u);
}
bool completeSnap(const uint8_t* b,size_t n) {
    if(!snap(b,n)) return false;
    size_t offset=0;
    while(offset+16<=n-4) {
        const auto length=be16(b+offset)&0x3ffu;
        if(length<16 || offset+length>n-4) return false;
        offset+=length;
    }
    return offset==n-4;
}
// Game logic runs at 30 updates/s, so streams send one sample per update
// (33.3 ms). Interpolation needs one sample interval plus measured jitter.
constexpr uint64_t StreamIntervalUs=33333;
// An owner's enemy stream can pause briefly (a hitch, a menu, a door) while it
// stays in the room. Receivers hold the last pose for this long instead of
// dropping back to local AI, which would snap back when the stream resumes.
// A claim for a room ends at once when its producer reports another room.
constexpr uint64_t EnemyHoldUs=1500000, EnemyTrackExpiryUs=3000000;
// A producer that stops publishing a room (authority handed over, room left,
// transition, loop stalled) sends a release so receivers stop holding its last
// pose at once. It is unreliable, so it is repeated; the hold still covers a lost
// release. One missed guest update is tolerated before releasing, so a single
// skipped update never hands the room over and straight back.
constexpr unsigned EnemyReleaseRepeats=3, EnemyReleaseAfterMisses=2;
constexpr uint64_t EnemyLocalFreshUs=100000;
// A pause longer than this between two owner frames is a resume, not jitter.
constexpr uint64_t EnemyGapUs=150000;
double delay(double jitter) { return std::clamp(36000.0 + jitter*2,36000.0,150000.0); }
}
std::shared_ptr<State> sharedRuntime() {
    static auto value=std::make_shared<State>();
    return value;
}
State& runtime() { return *sharedRuntime(); }
uint64_t nowUs() { return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
bool verboseLogs() {
    static const bool on = [] {
        const char* trace = std::getenv("REO_NET_TRACE");       // launcher: Developer > Transport log
        const char* debug = std::getenv("OUTBREAK_DEBUG_LOGS");
        if (debug && *debug) return std::strcmp(debug, "0") != 0;   // an explicit choice wins
#ifdef OUTBREAK_TEST_BUILD
        (void)trace;
        return true;   // test builds handed to testers log by default
#else
        return trace && *trace && std::strcmp(trace, "0") != 0;
#endif
    }();
    return on;
}
void State::reset() {
    std::lock_guard lock(mutex_); status_ = {}; validLocal_=false; tracks_={}; worldValid_=worldRequest_=false;
    worldPeers_={}; worldPending_.clear(); validEnemyLocal_=false; enemyTracks_={};
    enemyPublished_=false; enemyMissed_=0; enemyReleaseLeft_=0;
}
void State::status(const Status& value) {
    std::lock_guard lock(mutex_);
    if (status_.session != value.session || status_.room != value.room || status_.epoch != value.epoch || value.mode != Mode::Enhanced)
        { tracks_={}; worldValid_=worldRequest_=false; worldPeers_={}; worldPending_.clear(); enemyTracks_={}; }
    status_=value;
}
void State::queueEnemyRelease() {
    enemyReleaseRoom_=enemyPublishedRoom_; enemyReleaseAuthority_=enemyPublishedAuthority_;
    enemyReleaseLeft_=EnemyReleaseRepeats; enemyPublished_=false; enemyMissed_=0;
}
void State::enemyLocal(const EnemyFrame* value,uint64_t now) {
    std::lock_guard lock(mutex_);
    // An empty frame claims nothing (count 0 on the wire is a release).
    if (value && valid(*value) && value->count>0) {
        if (enemyReleaseLeft_ && enemyReleaseRoom_==value->room && enemyReleaseAuthority_==value->authority)
            enemyReleaseLeft_=0;
        enemyLocal_=*value; enemyLocalAt_=now; validEnemyLocal_=true; enemyMissed_=0;
        enemyPublished_=true; enemyPublishedRoom_=value->room; enemyPublishedAuthority_=value->authority;
        return;
    }
    validEnemyLocal_=false;
    if (enemyPublished_ && ++enemyMissed_>=EnemyReleaseAfterMisses) queueEnemyRelease();
}
bool State::enemyOutgoing(EnemyFrame& value,uint64_t now) {
    std::lock_guard lock(mutex_);
    if (validEnemyLocal_ && (now<enemyLocalAt_ || now-enemyLocalAt_>EnemyLocalFreshUs)) {
        // The guest stopped refreshing (loading, suspended loop): end the claim.
        validEnemyLocal_=false;
        if (enemyPublished_) queueEnemyRelease();
    }
    if (validEnemyLocal_) { value=enemyLocal_; return true; }
    if (!enemyReleaseLeft_) return false;
    value={}; value.room=enemyReleaseRoom_; value.authority=enemyReleaseAuthority_; value.count=0;
    --enemyReleaseLeft_;
    return true;
}
bool State::enemyReceive(uint32_t source,uint32_t sequence,uint64_t sent,uint64_t now,const EnemyFrame& value) {
    std::lock_guard lock(mutex_);
    if (!valid(value) || !sent || !source || source==status_.session ||
        std::find(status_.members.begin(),status_.members.end(),source)==status_.members.end() ||
        status_.mode!=Mode::Enhanced || !(status_.features&EnemyStream) ||
        now<status_.received || now-status_.received>2500000) return false;
    if (value.count==0) {
        // Release: that producer stopped simulating this room. Its claim ends now;
        // an older (reordered) release never cancels newer frames.
        for (auto& t:enemyTracks_) {
            if (t.source!=source || t.room!=value.room || t.authority!=value.authority) continue;
            if (t.numbered && !newer(sequence,t.sequence)) return false;
            t.frames.clear(); t.sequence=sequence; t.numbered=true;
        }
        return true;
    }
    // One buffer per producing member. A different room or owner slot starts a
    // fresh buffer; frames from different producers are never blended.
    EnemyTrack* found=nullptr;
    for (auto& candidate:enemyTracks_) if (candidate.source==source) found=&candidate;
    if (!found) {
        for (auto& candidate:enemyTracks_) {
            const bool stale=candidate.frames.empty() || now-candidate.frames.back().arrived>EnemyTrackExpiryUs;
            if (!candidate.source || stale) { found=&candidate; break; }
        }
        if (!found) return false;
        *found={}; found->source=source;
    }
    auto& t=*found;
    if (t.room!=value.room || t.authority!=value.authority) {
        t={}; t.source=source; t.room=value.room; t.authority=value.authority;
    }
    if (t.numbered && !newer(sequence,t.sequence)) return false;
    if (!t.frames.empty() && sent<=t.frames.back().sent) return false;
    if (!t.frames.empty()) {
        const auto& p=t.frames.back();
        const double spacing=double(now-p.arrived)-double(sent-p.sent);
        t.jitter+=(std::abs(spacing)-t.jitter)/16;
        if (now-p.arrived>EnemyHoldUs) t.frames.clear();
        else if (now-p.arrived>EnemyGapUs) t.resumed=now;
    }
    const double offset=double(now)-double(sent);
    t.offset=t.frames.empty() ? offset : std::min(offset,t.offset+100.0);
    t.sequence=sequence; t.numbered=true;
    t.frames.push_back({value,sent,now});
    while (t.frames.size()>16) t.frames.pop_front();
    return true;
}
bool State::enemyStreaming(uint64_t now) const {
    std::lock_guard lock(mutex_);
    for (const auto& t:enemyTracks_)
        if (!t.frames.empty() && now>=t.frames.back().arrived && now-t.frames.back().arrived<=EnemyHoldUs) return true;
    return false;
}
int State::enemyLowestClaim(uint16_t room,uint64_t now) const {
    std::lock_guard lock(mutex_);
    int lowest=-1;
    for (const auto& t:enemyTracks_) {
        if (t.frames.empty() || t.room!=room || now<t.frames.back().arrived ||
            now-t.frames.back().arrived>EnemyHoldUs) continue;
        if (lowest<0 || t.authority<lowest) lowest=t.authority;
    }
    return lowest;
}
bool State::enemyTargets(uint16_t room,uint8_t authority,uint64_t now,EnemyFrame& value,uint64_t* resumed) const {
    std::lock_guard lock(mutex_);
    if (resumed) *resumed=0;
    if (status_.mode!=Mode::Enhanced || !(status_.features&EnemyStream) ||
        now<status_.received || now-status_.received>2500000) return false;
    const EnemyTrack* chosen=nullptr;
    for (const auto& candidate:enemyTracks_)
        if (!candidate.frames.empty() && candidate.room==room && candidate.authority==authority &&
            now>=candidate.frames.back().arrived && now-candidate.frames.back().arrived<=EnemyHoldUs)
            chosen=&candidate;
    if (!chosen) return false;
    const auto& t=*chosen;
    if (resumed) *resumed=t.resumed;
    const double target=double(now)-t.offset-delay(t.jitter);
    // a = newest frame at or before the target time, b = the frame after it.
    const EnemyReceived* a=&t.frames.front();
    const EnemyReceived* b=nullptr;
    for (const auto& f:t.frames) {
        if (double(f.sent)<=target) { a=&f; continue; }
        b=&f; break;
    }
    value=a->frame;
    if (b && b->sent>a->sent) {
        const double alpha=std::clamp((target-double(a->sent))/double(b->sent-a->sent),0.0,1.0);
        for (size_t i=0;i<value.count;++i) {
            auto& e=value.enemies[i];
            const auto* n=findEnemy(b->frame,e.id);
            if (!n || n->family!=e.family) continue;
            for (size_t k=0;k<3;++k) e.xyz[k]=lerp(e.xyz[k],n->xyz[k],alpha);
            // A turn of more than 90 degrees between two updates is a snap on the
            // owner (the lioness's 2.7/2.8 flips +92 by 180 degrees as her turn motion
            // ends): keep it a snap, with the discrete state of the same frame.
            for (size_t k=0;k<3;++k)
                if (std::abs(int(int16_t(uint16_t(n->angles[k]-e.angles[k]))))<=0x4000)
                    e.angles[k]=lerpAngle(e.angles[k],n->angles[k],alpha);
            // Discrete state comes from the frame active at the target time. The
            // animation frame blends only inside the same motion without wrap.
            if (n->motion==e.motion && n->frame>=e.frame) e.frame=lerp(e.frame,n->frame,alpha);
        }
    } else if (t.frames.size()>=2 && double(a->sent)<target) {
        // Late packet: extrapolate positions by at most one update, never further.
        const auto& p=t.frames[t.frames.size()-2];
        const double span=double(a->sent-p.sent);
        const double ahead=std::min(target-double(a->sent),double(StreamIntervalUs));
        if (span>0) for (size_t i=0;i<value.count;++i) {
            auto& e=value.enemies[i];
            const auto* o=findEnemy(p.frame,e.id);
            if (!o || o->family!=e.family || o->state[0]!=e.state[0]) continue;
            for (size_t k=0;k<3;++k) e.xyz[k]=float(e.xyz[k]+(e.xyz[k]-o->xyz[k])*(ahead/span));
        }
    }
    return true;
}
void State::enemyStats(const EnemyStats& stats) { std::lock_guard lock(mutex_); enemyStats_=stats; }
void State::rtt(double milliseconds) { std::lock_guard lock(mutex_); rttMs_=milliseconds; }
double State::rttMs() const { std::lock_guard lock(mutex_); return rttMs_; }
std::vector<uint8_t> encodeEnemies(const EnemyFrame& f) {
    if (!valid(f)) return {};
    std::vector<uint8_t> b(EnemyFrameHeader+EnemyWireBytes*f.count);
    put16(b,0,f.room); b[2]=f.authority; b[3]=f.count;
    for (size_t i=0;i<f.count;++i) {
        const auto& e=f.enemies[i];
        const size_t p=EnemyFrameHeader+i*EnemyWireBytes;
        b[p]=e.id; b[p+1]=uint8_t(e.family|(e.hidden?EnemyHiddenBit:0));
        for (size_t k=0;k<4;++k) b[p+2+k]=e.state[k];
        put16(b,p+6,e.timerC); put16(b,p+8,e.timerE); put16(b,p+10,e.motion);
        putFloat(b,p+12,e.frame);
        for (size_t k=0;k<3;++k) putFloat(b,p+16+k*4,e.xyz[k]);
        for (size_t k=0;k<3;++k) put16(b,p+28+k*2,e.angles[k]);
        put16(b,p+34,uint16_t(e.health));
    }
    return b;
}
bool decodeEnemies(const uint8_t* b,size_t n,EnemyFrame& f) {
    if (n<EnemyFrameHeader) return false;
    f={}; f.room=be16(b); f.authority=b[2]; f.count=b[3];
    if (f.count>MaxEnemies || n!=EnemyFrameHeader+EnemyWireBytes*f.count) return false;
    for (size_t i=0;i<f.count;++i) {
        auto& e=f.enemies[i];
        const uint8_t* p=b+EnemyFrameHeader+i*EnemyWireBytes;
        e.id=p[0]; e.family=uint8_t(p[1]&~EnemyHiddenBit); e.hidden=(p[1]&EnemyHiddenBit)!=0;
        for (size_t k=0;k<4;++k) e.state[k]=p[2+k];
        e.timerC=be16(p+6); e.timerE=be16(p+8); e.motion=be16(p+10);
        e.frame=beFloat(p+12);
        for (size_t k=0;k<3;++k) e.xyz[k]=beFloat(p+16+k*4);
        for (size_t k=0;k<3;++k) e.angles[k]=be16(p+28+k*2);
        e.health=int16_t(be16(p+34));
    }
    return valid(f);
}
Status State::status() const { std::lock_guard lock(mutex_); return status_; }
bool State::enhanced(uint64_t now) const {
    const auto s=status();
    return s.mode == Mode::Enhanced && s.features & Batch && now >= s.received && now-s.received <= 2500000;
}
void State::local(const Motion* value,uint64_t now) {
    std::lock_guard lock(mutex_);
    if ((!value && validLocal_) || (value && valid(*value) &&
        (!validLocal_ || value->room!=local_.room || value->slot!=local_.slot))) {
        for(auto& track:tracks_) track.samples.clear();
    }
    validLocal_=value && valid(*value);
    if (validLocal_) { local_=*value; localAt_=now; ++localSerial_; }
}
bool State::local(Motion& value,uint64_t now) const { std::lock_guard lock(mutex_); value=local_; return validLocal_ && now>=localAt_ && now-localAt_<=100000; }
bool State::localCapture(Motion& value,uint64_t now,uint64_t& at,uint64_t& serial) const {
    std::lock_guard lock(mutex_); value=local_; at=localAt_; serial=localSerial_;
    return validLocal_ && now>=localAt_ && now-localAt_<=100000;
}
bool State::receive(uint32_t source,uint32_t sequence,uint64_t sent,uint64_t now,const Motion& value) {
    std::lock_guard lock(mutex_);
    if (!valid(value) || !sent || source == status_.session ||
        std::find(status_.members.begin(),status_.members.end(),source) == status_.members.end() || !source ||
        status_.mode != Mode::Enhanced || !(status_.features & MotionStream) ||
        now < status_.received || now-status_.received > 2500000 || (validLocal_ && value.slot==local_.slot)) return false;
    auto& t=tracks_[value.slot];
    if (t.source && t.source != source) return false;
    if (t.numbered && !newer(sequence,t.sequence)) return false;
    if (!t.samples.empty() && sent <= t.samples.back().sent) return false;
    if (!t.samples.empty()) {
        const auto& p=t.samples.back();
        const double spacing=double(now-p.arrived)-double(sent-p.sent);
        t.jitter+=(std::abs(spacing)-t.jitter)/16;
        // Reset interpolation at a door; never blend coordinates from different rooms.
        float distance=0;
        for(size_t i=0;i<3;++i) distance+=(p.motion.xyz[i]-value.xyz[i])*(p.motion.xyz[i]-value.xyz[i]);
        if (p.motion.room != value.room || now-p.arrived > 1000000 || distance>250000) t.samples.clear();
    }
    const double offset=double(now)-double(sent);
    t.offset=t.samples.empty() ? offset : std::min(offset,t.offset+100.0);
    t.source=source; t.sequence=sequence; t.numbered=true;
    t.samples.push_back({value,sent,now});
    while (t.samples.size()>32) t.samples.pop_front();
    return true;
}
bool State::peerRoom(uint8_t slot,uint64_t now,uint16_t& room) const {
    std::lock_guard lock(mutex_);
    if (slot>=4 || status_.mode!=Mode::Enhanced) return false;
    const auto& t=tracks_[slot];
    if (t.samples.empty() || now<t.samples.back().arrived || now-t.samples.back().arrived>500000) return false;
    room=t.samples.back().motion.room;
    return true;
}
bool State::target(uint8_t slot,uint16_t room,uint64_t now,Motion& value,Motion* ahead) const {
    std::lock_guard lock(mutex_);
    if (slot>=4 || status_.mode!=Mode::Enhanced || now<status_.received || now-status_.received>2500000) return false;
    const auto& t=tracks_[slot];
    if (t.samples.empty() || now<t.samples.back().arrived || now-t.samples.back().arrived>300000 || t.samples.back().motion.room!=room) return false;
    // Playout time never runs backward (a jitter rise used to pull the target back
    // a few cm, which picked the walk-backward animation) and eases toward the
    // desired delay by at most 2 ms per call.
    const double desired=double(now)-t.offset-std::max(delay(t.jitter),50000.0);
    double target=desired;
    if (t.playoutAt && now>=t.playoutAt && std::abs(desired-(t.playout+double(now-t.playoutAt)))<200000) {
        const double projected=t.playout+double(now-t.playoutAt);
        target=std::max(t.playout,projected+std::clamp(desired-projected,-2000.0,2000.0));
    }
    t.playout=target; t.playoutAt=now;
    const auto sampleAt=[&](double time,Motion& out) {
        const Sample* a=&t.samples.front();
        const Sample* b=a;
        for (const auto& s:t.samples) { b=&s; if (double(s.sent)>=time) break; a=&s; }
        out=b->motion;
        if (a==b && t.samples.size()>=2 && double(b->sent)<time) {
            // Late sample: continue the last step for up to one interval instead of
            // holding (a held target reads as stopping, then running).
            const auto& p=t.samples[t.samples.size()-2];
            const double span=double(b->sent-p.sent);
            if (span>0 && p.motion.room==room) {
                const double lead=std::min(time-double(b->sent),double(StreamIntervalUs));
                for (size_t i=0;i<3;++i) out.xyz[i]=float(b->motion.xyz[i]+(b->motion.xyz[i]-p.motion.xyz[i])*(lead/span));
            }
        }
        if (a!=b && a->motion.room==room && b->sent>a->sent) {
            const double alpha=std::clamp((time-double(a->sent))/double(b->sent-a->sent),0.0,1.0);
            for (size_t i=0;i<3;++i) out.xyz[i]=float(a->motion.xyz[i]+(b->motion.xyz[i]-a->motion.xyz[i])*alpha);
            const int delta=int16_t(uint16_t(b->motion.yaw-a->motion.yaw));
            out.yaw=uint16_t(int(a->motion.yaw)+int(std::lround(delta*alpha)));
        }
    };
    sampleAt(target,value);
    if (ahead) sampleAt(target+double(StreamIntervalUs),*ahead);
    return true;
}
double State::jitterMs() const { std::lock_guard lock(mutex_); double v=0; for (const auto& t:tracks_) v=std::max(v,t.jitter); return v/1000; }
double State::bufferMs() const { return delay(jitterMs()*1000)/1000; }
void State::promoted() { std::lock_guard lock(mutex_); ++promoted_; }
uint64_t State::promotedCount() const { std::lock_guard lock(mutex_); return promoted_; }
void State::worldLocal(const WorldDigest* value,uint64_t now) {
    std::lock_guard lock(mutex_);
    if (!value || !worldValid_ || value->room!=world_.room || value->authoritySlot!=world_.authoritySlot) {
        worldPeers_={}; worldRequest_=false;
    }
    worldValid_=value && value->room<128 && value->authoritySlot<4;
    if(worldValid_) { world_=*value; worldAt_=now; }
}
bool State::worldLocal(WorldDigest& value,uint64_t now) const {
    std::lock_guard lock(mutex_); value=world_;
    return worldValid_ && now>=worldAt_ && now-worldAt_<=2500000 && validLocal_ && local_.slot==world_.authoritySlot;
}
bool State::worldReceive(uint32_t source,uint32_t sequence,const WorldDigest& value,uint64_t now) {
    std::lock_guard lock(mutex_);
    if(!worldValid_ || !validLocal_ || !(status_.features&WorldChecks) || status_.mode!=Mode::Enhanced ||
        source==status_.session || !source || value.authoritySlot>=4 || value.authoritySlot==local_.slot ||
        value.room!=world_.room || value.authoritySlot!=world_.authoritySlot || now<worldAt_ || now-worldAt_>2500000 ||
        std::find(status_.members.begin(),status_.members.end(),source)==status_.members.end()) return false;
    auto& p=worldPeers_[value.authoritySlot];
    if(p.numbered && !newer(sequence,p.sequence)) return false;
    p.sequence=sequence; p.numbered=true;
    if(value.hash==world_.hash && value.count==world_.count) { p.differences=0; return true; }
    ++worldMismatches_;
    if(++p.differences>=3 && (!worldRequestAt_ || now-worldRequestAt_>=5000000)) {
        worldRequest_=true; worldRequestAt_=now; ++worldRequests_; p.differences=0;
    }
    return true;
}
bool State::worldOutgoingRequest(uint16_t& room,uint8_t& authority) {
    std::lock_guard lock(mutex_);
    if(!worldRequest_ || !worldValid_) return false;
    room=world_.room; authority=world_.authoritySlot; worldRequest_=false; return true;
}
void State::worldIncomingRequest(uint32_t source,uint16_t room,uint8_t authority,uint64_t now) {
    std::lock_guard lock(mutex_);
    if(!worldValid_ || !validLocal_ || room!=world_.room || authority!=world_.authoritySlot || authority!=local_.slot ||
        !source || source==status_.session || status_.mode!=Mode::Enhanced || !(status_.features&WorldChecks) ||
        now<worldAt_ || now-worldAt_>2500000 ||
        std::find(status_.members.begin(),status_.members.end(),source)==status_.members.end()) return;
    const auto request=std::make_pair(room,authority);
    if(worldPending_.size()<8 && std::find(worldPending_.begin(),worldPending_.end(),request)==worldPending_.end()) worldPending_.push_back(request);
}
bool State::worldPendingRequest(uint16_t& room,uint8_t& authority) {
    std::lock_guard lock(mutex_);
    if(worldPending_.empty()) return false;
    room=worldPending_.front().first; authority=worldPending_.front().second; worldPending_.pop_front(); return true;
}
void State::worldStats(const WorldStats& stats) { std::lock_guard lock(mutex_); worldStats_=stats; }
std::vector<uint8_t> encode(uint8_t kind,uint32_t sid,uint32_t room,uint32_t epoch,uint32_t sequence,uint64_t stamp,const std::vector<uint8_t>& body) {
    if (body.size()>MaxPacket-WireHeader) return {};
    std::vector<uint8_t> b(WireHeader+body.size());
    std::memcpy(b.data(),"REO2",4); b[4]=1; b[5]=kind;
    put16(b,6,uint16_t(body.size())); put32(b,8,sid); put32(b,12,room); put32(b,16,epoch); put32(b,20,sequence); put64(b,24,stamp);
    std::copy(body.begin(),body.end(),b.begin()+WireHeader); return b;
}
Channel::Channel(State& state,uint64_t nonce):state_(state),nonce_(nonce ? nonce : 1) {}
void Channel::reset() { session_=0; sequence_=0; statusSequence_=0; statusNumbered_=false; loginPending_=false; attempts_=0; helloAt_=motionAt_=worldAt_=enemyAt_=0; pending_.clear(); state_.reset(); }
void Channel::observeSend(const uint8_t* b,size_t n,uint64_t now) {
    if (!snap(b,n)) return;
    // The original SDK sends a placeholder SID (e.g. 0x000107d0). The
    // authenticated canonical SID is in the server's KICS result, not this request.
    if (b[3]==1) { reset(); loginPending_=true; return; }
    if (!session_) return;
    if (b[3]==2) { reset(); return; }
    if (b[3]==6 && !(be16(b)&0x1000)) attempts_=0;
    if (be16(b)&0x8000) {
        auto [it,inserted]=pending_.try_emplace(be32(b+8),Pending{now,now,false});
        if (!inserted) { it->second.last=now; it->second.retried=true; ++retries_; }
        if (pending_.size()>128) pending_.erase(pending_.begin());
    }
}
void Channel::observeReceive(const uint8_t* b,size_t n,uint64_t now) {
    if(snap(b,n) && b[3]==0x29 && loginPending_ && be32(b+4)) {
        session_=be32(b+4); loginPending_=false; attempts_=0;
    }
    if (!snap(b,n) || !(be16(b)&0x4000)) return;
    const auto it=pending_.find(be32(b+12));
    if (it!=pending_.end()) {
        if (!it->second.retried && now>=it->second.first) { rtt_=double(now-it->second.first)/1000; state_.rtt(rtt_); }
        pending_.erase(it);
    }
}
bool Channel::consume(const uint8_t* b,size_t n,uint64_t now) {
    if (n<4 || std::memcmp(b,"REO2",4)) return false;
    if(completeSnap(b,n)) return false;
    if (n<WireHeader || n>MaxPacket || b[4]!=1 || be16(b+6)!=n-WireHeader || !session_) return true;
    const uint32_t sid=be32(b+8),room=be32(b+12),epoch=be32(b+16),seq=be32(b+20);
    if (b[5]==2 && n==64 && sid==session_ && be64(b+32)==nonce_ && be32(b+44)<=2) {
        if (statusNumbered_ && !newer(seq,statusSequence_)) { ++stale_; return true; }
        statusNumbered_=true; statusSequence_=seq;
        Status s{sid,room,epoch,be32(b+40),Mode(be32(b+44)),{},now};
        for (size_t i=0;i<4;++i) s.members[i]=be32(b+48+i*4);
        const uint64_t stamp=be64(b+24);
        if (now>=stamp && now-stamp<5000000) { rtt_=double(now-stamp)/1000; state_.rtt(rtt_); }
        state_.status(s);
    } else if (b[5]==3 && n==50) {
        const auto s=state_.status();
        if (room!=s.room || epoch!=s.epoch || b[33]) { ++stale_; return true; }
        Motion m; m.slot=b[32]; m.room=be16(b+34); m.yaw=be16(b+48);
        for (size_t i=0;i<3;++i) m.xyz[i]=beFloat(b+36+i*4);
        if (state_.receive(sid,seq,be64(b+24),now,m)) ++received_; else ++stale_;
    } else if (b[5]==8 && n>=WireHeader+EnemyFrameHeader) {
        const auto s=state_.status();
        EnemyFrame frame;
        if (room!=s.room || epoch!=s.epoch || !decodeEnemies(b+WireHeader,n-WireHeader,frame)) { ++enemyRejected_; return true; }
        if (!state_.enemyReceive(sid,seq,be64(b+24),now,frame)) ++enemyRejected_;
        else if (frame.count) ++enemyReceived_;
        else ++enemyReleasesReceived_;
    } else if ((b[5]==6 && n==48) || (b[5]==7 && n==36)) {
        const auto s=state_.status();
        if(room!=s.room || epoch!=s.epoch || !state_.enhanced(now) || b[35]) return true;
        if(b[5]==6) {
            WorldDigest d{be16(b+32),b[34],be64(b+36),be16(b+44)};
            if(!be16(b+46) && state_.worldReceive(sid,seq,d,now)) ++worldReceived_;
        } else state_.worldIncomingRequest(sid,be16(b+32),b[34],now);
    }
    return true;
}
std::vector<std::vector<uint8_t>> Channel::poll(uint64_t now) {
    std::vector<std::vector<uint8_t>> out;
    if (!session_) return out;
    const auto s=state_.status();
    const bool supported=statusNumbered_;
    if ((!helloAt_ || now-helloAt_>=500000) && (supported || attempts_<3)) {
        std::vector<uint8_t> body(16);
        put64(body,0,nonce_); put32(body,8,Batch|MotionStream|CriticalEvents|WorldChecks|EnemyStream); put32(body,12,s.epoch);
        out.push_back(encode(1,session_,s.room,s.epoch,++sequence_,now,body));
        helloAt_=now; ++attempts_;
    }
    Motion m;
    uint64_t captured = 0, serial = 0;
    // One sample per guest capture, stamped with the capture time: sending on an
    // own 33 ms clock repeated positions with new stamps, so remote players'
    // targets paused and then doubled their step (the "skipping" walk).
    if (state_.enhanced(now) && s.features&MotionStream && state_.localCapture(m,now,captured,serial) &&
        serial!=motionSerial_ && (!motionAt_ || now+20000>=motionAt_)) {
        motionSerial_=serial;
        std::vector<uint8_t> body(18); body[0]=m.slot; put16(body,2,m.room);
        for (size_t i=0;i<3;++i) putFloat(body,4+i*4,m.xyz[i]);
        put16(body,16,m.yaw);
        out.push_back(encode(3,session_,s.room,s.epoch,++sequence_,captured ? captured : now,body));
        // Preserve the phase between polls; restarting the interval at each send
        // would quantize the stream below the guest's 30 Hz update rate.
        motionAt_=motionAt_ && motionAt_+StreamIntervalUs>now ? motionAt_+StreamIntervalUs : now+StreamIntervalUs;
        ++sent_;
    }
    EnemyFrame frame;
    if (state_.enhanced(now) && s.features&EnemyStream && (!enemyAt_ || now>=enemyAt_) && state_.enemyOutgoing(frame,now)) {
        auto body=encodeEnemies(frame);
        if (!body.empty()) {
            out.push_back(encode(8,session_,s.room,s.epoch,++sequence_,now,body));
            ++(frame.count ? enemySent_ : enemyReleasesSent_);
        }
        enemyAt_=enemyAt_ && enemyAt_+StreamIntervalUs>now ? enemyAt_+StreamIntervalUs : now+StreamIntervalUs;
    }
    if(state_.enhanced(now) && s.features&WorldChecks) {
        WorldDigest d;
        if((!worldAt_ || now-worldAt_>=1000000) && state_.worldLocal(d,now)) {
            std::vector<uint8_t> body(16); put16(body,0,d.room); body[2]=d.authoritySlot;
            put64(body,4,d.hash); put16(body,12,d.count);
            out.push_back(encode(6,session_,s.room,s.epoch,++sequence_,now,body)); worldAt_=now; ++worldSent_;
        }
        uint16_t room; uint8_t authority;
        if(state_.worldOutgoingRequest(room,authority)) {
            std::vector<uint8_t> body(4); put16(body,0,room); body[2]=authority;
            out.push_back(encode(7,session_,s.room,s.epoch,++sequence_,now,body));
        }
    }
    return out;
}
std::string Channel::metrics(uint64_t now) const {
    double oldest=0;
    for (const auto& [seq,p]:pending_) { (void)seq; if(now>=p.first) oldest=std::max(oldest,double(now-p.first)/1000); }
    const auto s=state_.status();
    std::ostringstream out;
    out<<"{\"t_us\":"<<now<<",\"mode\":"<<uint32_t(state_.enhanced(now)?Mode::Enhanced:Mode::Legacy)
       <<",\"features\":"<<s.features
       <<",\"room\":"<<s.room<<",\"epoch\":"<<s.epoch<<",\"rtt_ms\":"<<rtt_<<",\"jitter_ms\":"<<state_.jitterMs()
       <<",\"interpolation_ms\":"<<state_.bufferMs()<<",\"motion_sent\":"<<sent_<<",\"motion_received\":"<<received_
       <<",\"motion_rejected\":"<<stale_<<",\"reliable_pending\":"<<pending_.size()<<",\"oldest_unacked_ms\":"<<oldest
       <<",\"reliable_retries\":"<<retries_<<",\"reliable_promoted\":"<<state_.promotedCount();
    {
        std::lock_guard lock(state_.mutex_);
        out<<",\"world_mismatches\":"<<state_.worldMismatches_<<",\"world_requests\":"<<state_.worldRequests_
           <<",\"world_entities\":"<<(state_.worldValid_?state_.world_.count:0)
           <<",\"world_digests_sent\":"<<worldSent_<<",\"world_digests_received\":"<<worldReceived_
           <<",\"world_refresh_completed\":"<<state_.worldStats_.completed<<",\"world_actors_refreshed\":"<<state_.worldStats_.actors
           <<",\"world_refresh_packets\":"<<state_.worldStats_.packets<<",\"world_refresh_skipped\":"<<state_.worldStats_.skipped
           <<",\"enemy_frames_sent\":"<<enemySent_<<",\"enemy_frames_received\":"<<enemyReceived_
           <<",\"enemy_frames_rejected\":"<<enemyRejected_<<",\"enemy_jitter_ms\":"<<[&]{
                double v=0; for (const auto& t:state_.enemyTracks_) v=std::max(v,t.jitter); return v/1000; }();
        // The per-cause enemy counters are diagnostics (about 1 KB per line, one line a second).
        if (verboseLogs())
        out<<",\"enemy_captured\":"<<state_.enemyStats_.captured<<",\"enemy_puppets\":"<<state_.enemyStats_.puppets
           <<",\"enemy_predictions\":"<<state_.enemyStats_.predictions
           <<",\"enemy_motion_mismatches\":"<<state_.enemyStats_.motionMismatches
           <<",\"enemy_entry_replays\":"<<state_.enemyStats_.entryReplays
           <<",\"enemy_receiver_restores\":"<<state_.enemyStats_.receiverRestores
           <<",\"enemy_updates\":"<<state_.enemyStats_.updates
           <<",\"enemy_ready_updates\":"<<state_.enemyStats_.readyUpdates
           <<",\"enemy_owner_updates\":"<<state_.enemyStats_.ownerUpdates
           <<",\"enemy_stream_updates\":"<<state_.enemyStats_.streamUpdates
           <<",\"enemy_yields\":"<<state_.enemyStats_.yields
           <<",\"enemy_suppressed\":"<<state_.enemyStats_.suppressed
           <<",\"enemy_protected\":"<<state_.enemyStats_.protectedRecords
           <<",\"enemy_motion_sets\":"<<state_.enemyStats_.motionSets
           <<",\"enemy_releases_sent\":"<<enemyReleasesSent_<<",\"enemy_releases_received\":"<<enemyReleasesReceived_
           <<",\"enemy_gate_ui\":"<<state_.enemyStats_.gateUi
           <<",\"enemy_gate_player\":"<<state_.enemyStats_.gatePlayer
           <<",\"enemy_gate_transition\":"<<state_.enemyStats_.gateTransition
           <<",\"enemy_gate_session\":"<<state_.enemyStats_.gateSession
           <<",\"enemy_sticky\":"<<state_.enemyStats_.sticky
           <<",\"enemy_gap_resumes\":"<<state_.enemyStats_.gapResumes
           <<",\"enemy_skip_not_found\":"<<state_.enemyStats_.skipNotFound
           <<",\"enemy_skip_spawn\":"<<state_.enemyStats_.skipSpawn
           <<",\"enemy_skip_hidden\":"<<state_.enemyStats_.skipHidden
           <<",\"enemy_skip_paired\":"<<state_.enemyStats_.skipPaired
           <<",\"enemy_dead_pose\":"<<state_.enemyStats_.deadPose
           <<",\"enemy_spawn_catch_ups\":"<<state_.enemyStats_.spawnCatchUps
           <<",\"enemy_takeovers\":"<<state_.enemyStats_.takeovers
           <<",\"enemy_takeover_updates\":"<<state_.enemyStats_.takeoverUpdates
           <<",\"enemy_stale_links\":"<<state_.enemyStats_.staleLinks
           <<",\"enemy_jumps\":"<<state_.enemyStats_.jumps
           <<",\"enemy_local_reverts\":"<<state_.enemyStats_.localReverts
           <<",\"enemy_revealed\":"<<state_.enemyStats_.revealed
           <<",\"enemy_concealed\":"<<state_.enemyStats_.concealed;
    }
    out<<"}\n";
    return out.str();
}
} // namespace reo_network::native
