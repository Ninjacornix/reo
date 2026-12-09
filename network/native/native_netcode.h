// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "world_sync.h"

namespace reo_network::native {
constexpr uint32_t Batch = 1, MotionStream = 2, CriticalEvents = 4, WorldChecks = 8, EnemyStream = 16;
constexpr size_t WireHeader = 32, MaxPacket = 1200;
enum class Mode : uint32_t { Legacy, Ready, Enhanced };
struct Motion {
    uint8_t slot = 0;
    uint16_t room = 0, yaw = 0;
    std::array<float, 3> xyz{};
};
// Owner-authoritative enemy state, one sample per enemy per game update.
// Field offsets refer to the original actor record (File #1 pool 42EB00/D90).
struct EnemySample {
    uint8_t id = 0;                  // stable spawn record index, actor +B98
    uint8_t family = 0;              // actor class/family byte, actor +3
    std::array<uint8_t, 4> state{};  // actor +8..+B: primary, secondary, phase A, B
    uint16_t timerC = 0, timerE = 0; // actor +C, +E
    uint16_t motion = 0;             // primary animation track motion key, actor +1F2 (File #2: or its selector call, enemy_sync.cpp motionOf)
    float frame = 0;                 // primary animation track frame, actor +1E4
    std::array<float, 3> xyz{};      // actor +38
    std::array<uint16_t, 3> angles{};// actor +90/+92/+94
    int16_t health = 0;              // actor +544
    // Actor +1 == 0 on the owner (not drawn). Carried in bit 7 of the family
    // byte (families are below 80), so the 36-byte entry the server checks is
    // unchanged and a visible enemy encodes exactly as before.
    bool hidden = false;
};
constexpr size_t EnemyWireBytes = 36, EnemyFrameHeader = 4;
constexpr uint8_t EnemyHiddenBit = 0x80;
constexpr size_t MaxEnemies = (MaxPacket - WireHeader - EnemyFrameHeader) / EnemyWireBytes; // 32
struct EnemyFrame {
    uint16_t room = 0;
    uint8_t authority = 0;           // original room owner slot that produced the frame
    uint8_t count = 0;
    std::array<EnemySample, MaxEnemies> enemies{};
};
struct EnemyStats {
    uint64_t puppets = 0, predictions = 0, motionMismatches = 0, entryReplays = 0;
    uint64_t receiverRestores = 0, captured = 0;
    // Diagnostics: enemy-loop hook calls, calls with a ready online room,
    // calls as the room owner, and calls with a fresh owner stream.
    uint64_t updates = 0, readyUpdates = 0, ownerUpdates = 0, streamUpdates = 0;
    // Owner-table conflicts resolved by yielding, original kinematic records not
    // published by a yielding machine, and inbound kinematic records undone on
    // the effective owner.
    uint64_t yields = 0, suppressed = 0, protectedRecords = 0;
    // Owner motions applied directly to puppets through the original setter.
    uint64_t motionSets = 0;
    // Admission diagnostics. Updates kept in the enemy stream although the local
    // player had a UI open (pause/inventory/map/pickup, 4BADEE) or was not a valid
    // in-room player record; updates left to the original flow during a room
    // transition (4BADF8) or outside an online gameplay room; updates that kept
    // the previous authority while the owner table had no owner for the room.
    uint64_t gateUi = 0, gatePlayer = 0, gateTransition = 0, gateSession = 0, sticky = 0;
    // Owner streams that resumed after a pause; puppets slid instead of snapping.
    uint64_t gapResumes = 0;
    // Why followed-room enemies were not puppets on an update (per enemy):
    // eligible but absent from the owner's frame, in a spawn stage (primary 5)
    // on either machine, hidden on both machines (or dead and hidden here),
    // paired with a player, or dead (pose only);
    // and local spawn stages caught up to the owner's (C2B mirror).
    uint64_t skipNotFound = 0, skipSpawn = 0, skipHidden = 0, skipPaired = 0, deadPose = 0;
    uint64_t spawnCatchUps = 0;
    // Rooms taken over because nobody simulated them although live enemies were
    // here (stale owner row), and updates spent as that takeover authority.
    uint64_t takeovers = 0, takeoverUpdates = 0;
    // Enemies whose +B24 still named a player after the paired interaction had
    // ended (followed as puppets now; before v15 they fell back to the original
    // non-owner flow), and per-update position jumps seen on visible enemies.
    uint64_t staleLinks = 0, jumps = 0;
    // Puppet updates whose local handler left the owner's action and were
    // restored (state and animation) in the same update.
    uint64_t localReverts = 0;
    // Live puppets shown because the owner's copy is drawn (a hidden spawn left
    // through a record instead of its own reveal phase), and live puppets hidden
    // because the owner's copy is not.
    uint64_t revealed = 0, concealed = 0;
};
std::vector<uint8_t> encodeEnemies(const EnemyFrame& frame);
bool decodeEnemies(const uint8_t* body, size_t length, EnemyFrame& frame);
struct Status {
    uint32_t session = 0, room = 0, epoch = 0, features = 0;
    Mode mode = Mode::Legacy;
    std::array<uint32_t, 4> members{};
    uint64_t received = 0;
};
uint64_t nowUs();
// Diagnostic stderr lines and the enemy fields of network-metrics.jsonl stay off
// for players: on only with the launcher's Developer "Transport log" option
// (REO_NET_TRACE) or OUTBREAK_DEBUG_LOGS=1. Test builds handed to testers
// (OUTBREAK_TEST_BUILD) log by default; OUTBREAK_DEBUG_LOGS=0 turns that off.
// One-time install and warning lines are not gated.
bool verboseLogs();
// Thread boundary only contains value objects. Guest RAM is touched by the guest
// owner through the game adapter, never by the RPC/transport worker.
class State {
  public:
    void reset();
    void status(const Status& value);
    Status status() const;
    bool enhanced(uint64_t now) const;
    void local(const Motion* value, uint64_t now = nowUs());
    bool local(Motion& value, uint64_t now) const;
    // Latest capture with its capture time and serial (each capture is sent once).
    bool localCapture(Motion& value, uint64_t now, uint64_t& at, uint64_t& serial) const;
    bool receive(uint32_t source, uint32_t sequence, uint64_t sent, uint64_t now, const Motion& value);
    // ahead (optional): the same track one game update later than value.
    bool target(uint8_t slot, uint16_t room, uint64_t now, Motion& value, Motion* ahead = nullptr) const;
    // Room of a remote player per its fresh motion stream (false: no fresh sample,
    // e.g. loading, menus outside gameplay, or not in the session).
    bool peerRoom(uint8_t slot, uint64_t now, uint16_t& room) const;
    double jitterMs() const;
    double bufferMs() const;
    void promoted();
    uint64_t promotedCount() const;
    void worldLocal(const WorldDigest* value,uint64_t now);
    bool worldLocal(WorldDigest& value,uint64_t now) const;
    bool worldReceive(uint32_t source,uint32_t sequence,const WorldDigest& value,uint64_t now);
    bool worldOutgoingRequest(uint16_t& room,uint8_t& authority);
    void worldIncomingRequest(uint32_t source,uint16_t room,uint8_t authority,uint64_t now);
    bool worldPendingRequest(uint16_t& room,uint8_t& authority);
    void worldStats(const WorldStats& stats);
    // Enemy stream. enemyLocal(frame) is written by the guest owner on the room
    // owner's machine (nullptr or an empty frame: not publishing this update);
    // enemyTargets() is read by the guest owner on the others.
    void enemyLocal(const EnemyFrame* value, uint64_t now);
    // Next frame for the transport: the fresh local frame, or a release (count 0)
    // for a room this machine stopped publishing, sent a few times.
    bool enemyOutgoing(EnemyFrame& value, uint64_t now);
    // A frame with count 0 is a release: the producer no longer simulates that
    // room, so its claim ends at once instead of after the hold window.
    bool enemyReceive(uint32_t source, uint32_t sequence, uint64_t sent, uint64_t now, const EnemyFrame& value);
    // resumed (optional): arrival time of the frame that ended the chosen
    // stream's last pause longer than one interpolation step, or 0.
    bool enemyTargets(uint16_t room, uint8_t authority, uint64_t now, EnemyFrame& value,
                      uint64_t* resumed = nullptr) const;
    bool enemyStreaming(uint64_t now) const;
    // Lowest player slot with a fresh frame stream for this game room, or -1.
    // Each machine's original owner table can disagree (both claim a room); the
    // lowest claiming slot is the deterministic tie-break every machine applies.
    int enemyLowestClaim(uint16_t room, uint64_t now) const;
    void enemyStats(const EnemyStats& stats);
    void rtt(double milliseconds);
    double rttMs() const;
  private:
    struct Sample { Motion motion; uint64_t sent, arrived; };
    struct Track {
        uint32_t source = 0, sequence = 0;
        bool numbered = false;
        std::deque<Sample> samples;
        double offset = 0, jitter = 0;
        // Playout clock for remote players: monotonic, eased toward the target
        // delay (see State::target).
        mutable double playout = 0;
        mutable uint64_t playoutAt = 0;
    };
    mutable std::mutex mutex_;
    Status status_{};
    Motion local_{};
    bool validLocal_ = false;
    uint64_t localAt_ = 0, localSerial_ = 0;
    uint64_t promoted_ = 0;
    WorldDigest world_{};
    WorldStats worldStats_{};
    bool worldValid_=false, worldRequest_=false;
    uint64_t worldAt_=0, worldRequestAt_=0, worldMismatches_=0, worldRequests_=0;
    struct WorldPeer { uint32_t sequence=0; bool numbered=false; unsigned differences=0; };
    std::array<WorldPeer,4> worldPeers_{};
    std::deque<std::pair<uint16_t,uint8_t>> worldPending_;
    struct EnemyReceived { EnemyFrame frame; uint64_t sent, arrived; };
    struct EnemyTrack {
        uint32_t source = 0, sequence = 0;
        bool numbered = false;
        uint16_t room = 0;
        uint8_t authority = 0;
        std::deque<EnemyReceived> frames;
        double offset = 0, jitter = 0;
        uint64_t resumed = 0;
    };
    void queueEnemyRelease();
    EnemyFrame enemyLocal_{};
    bool validEnemyLocal_ = false;
    uint64_t enemyLocalAt_ = 0;
    // Last room this machine published, and the release owed for it.
    bool enemyPublished_ = false;
    uint16_t enemyPublishedRoom_ = 0, enemyReleaseRoom_ = 0;
    uint8_t enemyPublishedAuthority_ = 0, enemyReleaseAuthority_ = 0;
    unsigned enemyMissed_ = 0, enemyReleaseLeft_ = 0;
    std::array<EnemyTrack, 4> enemyTracks_{}; // one per producing member
    EnemyStats enemyStats_{};
    double rttMs_ = 0;
    friend class Channel;
    std::array<Track, 4> tracks_{};
};
State& runtime();
std::shared_ptr<State> sharedRuntime();
uint64_t nowUs();

// Stateless wire helpers are shared with the socket fixture and impairment tests.
std::vector<uint8_t> encode(uint8_t kind, uint32_t sid, uint32_t room, uint32_t epoch,
                            uint32_t sequence, uint64_t stamp, const std::vector<uint8_t>& body = {});
class Channel {
  public:
    explicit Channel(State& state, uint64_t nonce);
    void reset();
    void observeSend(const uint8_t* bytes, size_t length, uint64_t now);
    void observeReceive(const uint8_t* bytes, size_t length, uint64_t now);
    bool consume(const uint8_t* bytes, size_t length, uint64_t now);
    std::vector<std::vector<uint8_t>> poll(uint64_t now);
    std::string metrics(uint64_t now) const;
    bool bound() const { return session_ != 0; }
    bool waiting() const { return loginPending_; }
    uint32_t session() const { return session_; }
  private:
    State& state_;
    uint64_t nonce_, helloAt_ = 0, motionAt_ = 0, worldAt_ = 0, enemyAt_ = 0, motionSerial_ = 0;
    uint64_t enemySent_ = 0, enemyReceived_ = 0, enemyRejected_ = 0;
    uint64_t enemyReleasesSent_ = 0, enemyReleasesReceived_ = 0;
    uint32_t session_ = 0, sequence_ = 0, statusSequence_ = 0;
    bool statusNumbered_ = false;
    bool loginPending_ = false;
    unsigned attempts_ = 0;
    double rtt_ = 0;
    uint64_t sent_ = 0, received_ = 0, stale_ = 0, retries_ = 0;
    uint64_t worldSent_=0, worldReceived_=0;
    struct Pending { uint64_t first, last; bool retried; };
    std::map<uint32_t, Pending> pending_;
};
} // namespace reo_network::native
