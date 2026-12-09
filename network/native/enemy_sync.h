// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <cstdint>

struct R5900Context;
class PS2Runtime;

namespace reo_network::native {
// Owner-authoritative enemy replication (File #1 only; File #2 is not mapped yet
// and every entry point below is inert for it).
//
// The original room owner (1B0240 / owner table) keeps running the enemy AI and
// publishes each room-owned enemy's state once per game update. Every other
// machine turns those enemies into puppets: it stops deciding locally and
// replays the owner's state, animation frame and interpolated pose. Local hits
// on a puppet are kept as a short prediction until the owner's stream catches up.
//
// All functions run on the guest owner thread and touch guest RAM only there.

// Before / after the original enemy update loop (o2 6BBBA0).
void enemyUpdateBegin(uint8_t* ram, R5900Context* context, PS2Runtime* runtime, bool file2);
void enemyUpdateEnd(uint8_t* ram, bool file2);

// Before the original actor displacement integration (o2 65E4A0): for a puppet,
// replaces this update's displacement with the owner's interpolated pose.
void enemyIntegrate(uint8_t* ram, uint32_t actor, bool file2);
// After 65E4A0 on the effective owner: refresh that enemy's published sample.
void enemyIntegrated(const uint8_t* ram, uint32_t actor, bool file2);

// Around 1B0240 (first room owner): true, with owner = the local slot, for a room
// this machine took over because nobody simulated it (see enemy_sync.cpp), so
// the original owner-gated enemy AI, publisher and registry run here.
bool enemyRoomOwnerOverride(const uint8_t* ram, uint32_t room, int32_t& owner, bool file2);

// Before the original enemy record publisher (o2 63ABB0): true when the record
// must not be sent because this machine only replays the owner's enemy.
bool enemySuppressPublish(const uint8_t* ram, uint32_t actor, bool file2);

// Around the File #2 selector motion setters (o2 5C7280 = 0, 5C7390 = 1,
// 662310 = 2): records which call produced each enemy's current motion, so the
// owner can send it and a puppet can repeat it (File #1: inert).
class EnemyMotionCall {
  public:
    // blend: the call's blend in frames (f13, or a2 for 662310).
    EnemyMotionCall(const uint8_t* ram, uint32_t actor, unsigned setter, uint32_t selector, float blend, bool file2);
    void finish(bool returnedNormally);
  private:
    const uint8_t* ram_ = nullptr;
    uint32_t actor_ = 0, selector_ = 0;
    unsigned slot_ = 0, setter_ = 0;
    uint8_t blend_ = 0;
    bool locked_ = false;
};

// Around the original inbound enemy message dispatcher (o2 63ACA0). The original
// writes positions immediately (the visible teleport); for puppets the pose is
// restored afterwards and all non-pose effects (health, flags, records) are kept.
// On the effective owner, another machine's record never moves its enemy, and
// pose/action-only records are undone entirely.
class EnemyReceiveGuard {
  public:
    EnemyReceiveGuard(uint8_t* ram, uint32_t packet, bool file2);
    void finish(bool returnedNormally);
  private:
    uint8_t* ram_ = nullptr;
    uint32_t actor_ = 0;
    uint16_t room_ = 0;
    std::array<uint8_t, 0x18> position_{};  // +38..+4F: current and previous XYZ
    std::array<uint8_t, 6> angles_{};       // +90..+95
    std::array<uint8_t, 8> state_{};        // +8..+F: action bytes and timers
    bool protectState_ = false, owner_ = false;
};
} // namespace reo_network::native
