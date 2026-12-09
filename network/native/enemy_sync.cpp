// SPDX-License-Identifier: GPL-3.0-only
#include "enemy_sync.h"
#include "native_netcode.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace reo_network::native {
namespace {
constexpr uint32_t RamBytes = 0x02000000;

// SLUS-20765 addresses, corroborated by world_sync.cpp, game_netcode.h and the
// static notebooks (SYMBOLS_SCENARIO_ACTOR_NODE_POOL_AND_FACTORY,
// SYMBOLS_EMD_ACTOR_RUNTIME_FIELD_BINDING, SYMBOLS_ANIMATION, generated o2 65E4A0).
struct Layout {
    uint32_t online, phase, local, room, owners;   // session / room ownership
    uint32_t players, playerStride;                // roster pool
    uint32_t enemies, enemyCount, enemyStride;     // scenario actor node pool
};
constexpr Layout File1{0x3243fb, 0x4badd0, 0x4baded, 0x3243dc, 0x815830,
                       0x4a5c30, 0x10e0, 0x42eb00, 50, 0xd90};
// File #2 (SLUS-20984): session and pools as world_sync.cpp's verified File2
// layout; enemy loop 6E94F0 (File #1 6BBBA0), integrator 682E80 (identical to
// 65E4A0), group-8 publish 7545C0 / receiver 754DD0, room owner 13B880.
constexpr Layout File2{0x30097b, 0x4db390, 0x4db3ad, 0x30095c, 0x815c30,
                       0x4c5e10, 0x1100, 0x44de90, 50, 0xdb0};
#if defined(REO_GAME_FILE2)
constexpr bool IsFile2 = true;
constexpr const Layout& Game = File2;
#else
constexpr bool IsFile2 = false;
constexpr const Layout& Game = File1;
#endif

// Actor record fields. The File #2 enemy record keeps the fields below 0x520
// (the integrator 682E80 is instruction-identical and the animation tracks keep
// their offsets) but moved the later ones: health 544 -> 540, 54A -> 546; the
// B1C..BA0 block +18 (spawn id B98 -> BB0, partner B24 -> B3C); target C25/C26 ->
// C42/C43 and activation stage C2B -> C48 (+1D); flags C94 -> CB0 (+1C). Pairs
// collected from the aligned instructions of 640640/666CB0, 620950/64CCA0,
// 6086C0/6287E0, 6BBBA0/6E94F0, 696300/6C69D0 and 640B00..6421D0/668810..669E80.
constexpr uint32_t Active = 0x0, Category = 0x2, Family = 0x3, StateBytes = 0x8,
    TimerC = 0xc, TimerE = 0xe, Position = 0x38, Angles = 0x90, Matrix = 0x50,
    Displacement = 0xd8, ActorRoom = 0x1e2, MotionFrame = 0x1e4, MotionKey = 0x1f2;
#if defined(REO_GAME_FILE2)
constexpr uint32_t Health = 0x540, Spawn = 0xbb0, Lifecycle = 0xbb2, Flags = 0xcb0;
#else
constexpr uint32_t Health = 0x544, Spawn = 0xb98, Lifecycle = 0xb9a, Flags = 0xc94;
#endif
constexpr uint8_t EnemyCategory = 2, ReactionPrimary = 3;
// Primary 5 is the spawn/activation family (61C3E0 620A80..621200, 6055E0 and
// 60F710 primary-five states): the actor waits hidden (+1 = 0) until the owner
// activates it (owner-gated, record event 32), plays its rise/drop and then
// finalizes the activation locally (C2B, record +2A) before entering (1,0).
// Forcing a puppet out of it skipped that finalization and the game re-hid the
// zombie right after its rise, so these states always run the original path.
constexpr uint8_t SpawnPrimary = 5;
constexpr uint32_t Rendered = 0x1;
// Not every family: the boss (family 43, class update 6F18A0 via 70AA50/70AB20)
// uses primary 5 as an ordinary combat action (6F3BD0 -> 73C148 -> 6F3C50,
// 6F4840, 6F4D90: no owner gate, no C2B, no visibility change) and passes through
// it for an update or two (1 -> 5.0 -> 6.0). Treated as a spawn, the puppet stopped
// following for up to SpawnStageCatchUp updates while the local AI ran, then slid
// back into the owner's pose: the boss "sliding" on the other screen.
// File #2 (family -> class tick through halfwords 766EE0 and words 766FB0): family
// 43 runs the same boss class there (721440, primary 5 at 723960: no owner gate,
// C48 or visibility write in any of its stages), and the lion (family 0x21, class
// 6EA6D0, primary table 78AE90) uses 5.0 (6EEB70) as a two-second stance between
// attacks (motion, timer E, then 6F0D50 back to its action). The 2026-12-08 Wild
// Things test had the lioness enter 5.0 after most attacks on the owner; the
// puppet left the stream for those two seconds each time. The elephant (0x20,
// 61F210) keeps primary 5 as its real room entry (5.6 hidden, 5.5 shows it and
// clears C48), as do the zombies.
bool spawnState(uint8_t family, uint8_t primary) {
    return primary == SpawnPrimary && family != 43 && !(IsFile2 && family == 0x21);
}
// The primary-5 activation waits are owner-gated: 620AE0 (and 6084C0/86C0 in
// other families) leave them only when 1B0240(room) is the local slot and the
// spawn's admission byte (74F27E + 60*B98) is set, and inbound record 32 only
// rewrites C2B. A non-owner's enemy therefore stays visible in its idle wait
// pose at its spawn point forever while the owner's enemy is already active
// (the seventh test: "idle in the corner", moved only by teleporting records).
// Each stage publishes its progress as C2B = secondary + 1 (0 once active),
// mirrored in the runtime spawn record 74F27A + 60*B98; forcing a stage without
// that mirror is what re-hid the risen zombies in the fifth test.
#if defined(REO_GAME_FILE2)
constexpr uint32_t ActivationStage = 0xc48, SpawnRuntime = 0x7affaa, SpawnRuntimeStride = 0x60;
#else
constexpr uint32_t ActivationStage = 0xc2b, SpawnRuntime = 0x74f27a, SpawnRuntimeStride = 0x60;
#endif
// Updates the owner's stage must stay ahead before catching up: a wait stage
// (secondary 0) cannot progress here at all; other stages normally finish here
// by themselves, so they get a full second.
constexpr unsigned SpawnWaitCatchUp = 8, SpawnStageCatchUp = 30;
// Paired interactions (grabs) link the actor to its partner at +B24 and copy its
// X/Z from the partner's skeleton every update (SYMBOLS_ACTOR_PAIRED_*). While
// linked to a player, the local alignment owns the pose and the paired sequence
// owns the phases; the stream resumes after release.
//
// +B24 alone is not that link: the player's paired response (player action 5,
// 640A50 / table 711730, every state 640B00..64A6D0) writes it on the enemy in
// its phase 0 and nothing clears it on release. The interaction is live only
// while that player is still in action 5 and its partner (player +B1D, a spawn
// id resolved through the runtime slot map 74F251 + 60*id, as every paired
// response does) is this enemy. The ninth test kept zombies "paired" for 95-105 s
// after a grab: they left the stream for the original non-owner flow, which
// walks toward the owner's delayed records and snaps onto the attack record
// (the aggroed zombie that teleported into its attack).
constexpr uint32_t PairedPartner = IsFile2 ? 0xb3c : 0xb24;
constexpr uint8_t PlayerPairedAction = 5;
constexpr uint32_t PlayerPairedEnemy = IsFile2 ? 0xb35 : 0xb1d, SpawnSlotMap = IsFile2 ? 0x7aff81 : 0x74f251;
// After a real release, slide back into the owner's pose over this many updates
// (the zombie is usually shoved away from the player, well past 500 units).
constexpr unsigned ReleaseBlendTicks = 8;
constexpr float ReleaseBlendLimit = 1500.0f;
// The paired alignment copies the enemy's X/Z from the partner's skeleton at
// once. Offline both already touch; online the partner is where the local player
// really is, a network delay away from the owner's pose (often 1-3 m; positions
// are ~cm: attack reach 130, close radius 300). The eleventh test's "teleport
// into the grab" was a 4-update slide or a snap beyond 500. Slide instead at a
// bounded speed, never snapping inside a room.
constexpr float LinkSlidePerUpdate = 18.0f;   // ~5.4 m/s at 30 updates/s
constexpr unsigned LinkSlideMin = 4, LinkSlideMax = 20;
constexpr float LinkSnapLimit = 3000.0f;
// Animation tracks (12 x 32 bytes from +1E0, SYMBOLS_ACTOR_ACTION_* channel
// records) and the current motion id (+520): restored together with the state
// when a puppet's local handler leaves the owner's action. The eleventh test's
// GIF showed the result of undoing that one update later instead: idle for a
// frame, then a snap back into the stagger or lunge pose.
constexpr uint32_t AnimBlock = 0x1e0, AnimBytes = 0x1a0, CurrentMotion = 0x520;
// The game's own action transitions blend motions over 10 (623D90, 5878E0).
constexpr float MotionSetBlend = 10.0f;
// Diagnostics: a visible enemy moving farther than this in one update (any
// role, owner included) is logged as a jump; following starts this far from the
// owner's pose are logged too.
constexpr float JumpUnits = 200.0f;
// After the owner's stream pauses (up to the 1.5 s hold) its next frames are far
// ahead of the held pose: slide there over this many updates instead of
// snapping, as long as the gap is under this distance.
// A room nobody simulates although live enemies are here: the owner row names a
// player who is not in it (the host's rows lag a departure, a death or a reload)
// or nobody, and no machine streams it. The ninth test spent ~10 min like this,
// once 136 s with four live zombies idling at their spawn points. After this long
// without any claim (shorter when the named owner's motion stream shows it in
// another room or absent), this machine takes the room over: 1B0240 reports it
// as owner so the original AI, publisher and registry run here, and it streams.
// A lower slot's claim still wins (and ends the takeover); leaving ends it.
constexpr uint64_t LimboAbsentUs = 300000, LimboPresentUs = 1500000;
constexpr unsigned GapBlendTicks = 8;
constexpr float GapBlendLimit = 3000.0f;
constexpr uint64_t GapFreshUs = 200000;

template<class T> T get(const uint8_t* ram, uint32_t at) { T v; std::memcpy(&v, ram + at, sizeof(v)); return v; }
template<class T> void put(uint8_t* ram, uint32_t at, T v) { std::memcpy(ram + at, &v, sizeof(v)); }

// File #2 motions are chosen by selector, not by key (see setMotionFile2): the
// last selector setter call of each enemy slot, recorded by EnemyMotionCall.
struct MotionCall {
    bool valid = false;
    uint8_t setter = 0, family = 0, blend = 0;   // blend in frames, 0..31
    uint16_t selector = 0, key = 0;   // key = track 0 right after the call
};
struct Puppet {
    bool active = false;          // following the owner's stream this update
    bool predicting = false;      // a local hit reaction is playing ahead of the owner
    bool merged = false;          // the owner's stream has reached the predicted action
    std::array<uint8_t, 2> mergedAction{};
    bool entered = false;         // the owner's current action was already started here
    std::array<uint8_t, 2> enteredAction{};
    uint64_t predictUntil = 0;
    bool hasWritten = false;
    std::array<uint8_t, 4> written{};
    unsigned mismatchTicks = 0, entryReplays = 0, blendTicks = 0;
    float blendLimit = 500.0f;    // blend distance beyond which the pose snaps
    uint8_t id = 0, family = 0;
    EnemySample target{};
    bool linked = false;          // paired with a player (grab): local alignment owns it
    unsigned linkBlend = 0;
    bool linkStart = false;       // first linked update: size the slide from the gap
    bool hasLastPos = false;
    std::array<float, 3> lastPos{};
    // Animation tracks as written at the update start (see enemyIntegrate): a
    // local departure from the owner's action is undone in the same update.
    bool guarded = false;
    std::array<uint8_t, 0x1a0> anim{};
    uint16_t motion = 0;
    MotionCall call{};
    // Owner frame advance per update for the motion being followed (writeFrames).
    uint16_t lastMotion = 0;
    float lastFrame = 0, frameStep = 0;
};
// Who placed each enemy on the last update, for the jump diagnostics.
enum Role : uint8_t { RoleNone, RoleOwner, RoleLocal, RolePuppet, RoleLinked, RolePredicting, RoleSpawn,
                      RoleHidden, RoleDead };
const char* roleName(uint8_t role) {
    static const char* names[] = {"none", "owner", "local", "puppet", "linked", "predicting", "spawn", "hidden", "dead"};
    return role < sizeof(names) / sizeof(names[0]) ? names[role] : "?";
}
struct Seen {
    bool valid = false;
    uint16_t room = 0xffff;
    uint8_t id = 0;
    std::array<float, 3> xyz{};
    std::array<uint8_t, 4> state{};
    uint16_t motion = 0;
};
struct Guest {
    std::array<Puppet, 50> puppets{};
    std::array<uint8_t, 50> spawnLag{};  // updates the owner's spawn stage has been ahead
    std::array<uint8_t, 50> role{};      // Role of each slot on the current update
    std::array<Seen, 50> seen{};         // pose seen at the previous update start
    std::array<MotionCall, 50> motionCalls{};  // File #2 (MotionCall)
    EnemyStats stats{};
    uint16_t room = 0xffff;
    bool authority = false;       // this machine is the effective enemy owner
    uint16_t authorityRoom = 0xffff;
    uint16_t takeoverRoom = 0xffff, limboRoom = 0xffff;  // see Limbo* constants
    uint64_t limboSince = 0;
    uint64_t lastResumed = 0;     // owner stream resume already blended
    EnemyFrame ownerFrame{};      // frame being published while authority
    int reportedRoom = -1, reportedOwner = -1, reportedLocal = -1, reportedEffective = -2;
} guest;

void clearPuppets() { for (auto& p : guest.puppets) p = {}; }

// Local A/B test switch. Not a REO_ variable: the launcher strips those, so only a
// launcher started from a prepared shell passes it on. 0 keeps the original
// enemy behaviour (no stream, no puppets, no takeover) while the diagnostics run.
bool syncDisabled() {
    static const bool disabled = [] {
        const char* value = std::getenv("OUTBREAK_TEST_ENEMY_SYNC");
        const bool off = value && value[0] == '0';
        if (off) std::fprintf(stderr, "[ENEMY-SYNC] disabled by OUTBREAK_TEST_ENEMY_SYNC=0 (original enemy behaviour)\n");
        return off;
    }();
    return disabled;
}

// Diagnostics for idle enemies (tenth test: on the owner, 4 of 7 zombies never
// left primary 5). Spawn records are 74F250 + 60*B98: +2A stage mirror (C2B),
// +2E activation admission (set by 5A8F40 from scenario triggers, mirrored to
// peers through 680FB0). Logs admission/stage changes, every primary-state
// change of this room's enemies, and a room summary every 5 s, all capped.
constexpr uint32_t SpawnRecords = IsFile2 ? 0x7aff80 : 0x74f250, SpawnRecordCount = IsFile2 ? 0x4db44e : 0x4bae8e,
    RecordStride = 0x60;
constexpr uint32_t RecordStage = 0x2a, RecordAdmission = 0x2e, TargetClass = IsFile2 ? 0xc42 : 0xc25,
    TargetIndex = IsFile2 ? 0xc43 : 0xc26;
struct Watch {
    bool primed = false;
    std::array<uint8_t, 64> admission{}, stage{};
    std::array<int16_t, 50> primary{};
    uint16_t room = 0xffff;
    uint64_t nextRoom = 0;
} watch;
uint8_t admissionOf(const uint8_t* ram, uint32_t actor) {
    const uint32_t record = SpawnRecords + RecordStride * ram[actor + Spawn] + RecordAdmission;
    return record < RamBytes ? ram[record] : 0;
}
void watchWorld(const uint8_t* ram, uint32_t enemies, unsigned count, unsigned stride, uint16_t room,
                const char* role, uint64_t now) {
    static unsigned admitLines = 0, stateLines = 0, roomLines = 0;
    const unsigned records = std::min<unsigned>(ram[SpawnRecordCount], 64);
    for (unsigned i = 0; i < records; ++i) {
        const uint32_t record = SpawnRecords + RecordStride * i;
        const uint8_t admission = ram[record + RecordAdmission], stage = ram[record + RecordStage];
        if (watch.primed && (admission != watch.admission[i] || stage != watch.stage[i]) && admitLines < 500) {
            ++admitLines;
            std::fprintf(stderr, "[ENEMY-ADMIT] t_us=%llu role=%s record=%u admission %u->%u stage %u->%u\n",
                         (unsigned long long)now, role, i, watch.admission[i], admission, watch.stage[i], stage);
        }
        watch.admission[i] = admission; watch.stage[i] = stage;
    }
    watch.primed = true;
    if (room != watch.room) { watch.room = room; watch.primary.fill(-1); watch.nextRoom = now + 1000000; }
    char summary[480] = {};
    size_t used = 0;
    unsigned live = 0;
    for (unsigned slot = 0; slot < count; ++slot) {
        const uint32_t actor = enemies + stride * slot;
        if (!ram[actor] || ram[actor + 2] != 2 || get<uint16_t>(ram, actor + ActorRoom) != room) {
            watch.primary[slot] = -1;
            continue;
        }
        ++live;
        const uint8_t* s = ram + actor + 8;
        if (watch.primary[slot] >= 0 && watch.primary[slot] != s[0] && stateLines < 800) {
            ++stateLines;
            std::fprintf(stderr, "[ENEMY-STATE] t_us=%llu role=%s room=%u slot=%u id=%u family=%u primary %d->%u.%u "
                         "health=%d admission=%u target=%u/%u\n", (unsigned long long)now, role, room, slot,
                         ram[actor + Spawn], ram[actor + 3], watch.primary[slot], s[0], s[1],
                         int(get<int16_t>(ram, actor + Health)), admissionOf(ram, actor), ram[actor + TargetClass],
                         ram[actor + TargetIndex]);
        }
        watch.primary[slot] = s[0];
        if (used + 40 < sizeof(summary))
            used += size_t(std::snprintf(summary + used, sizeof(summary) - used, " %u:%u.%u.%u/r%u/a%u/t%u",
                                         ram[actor + Spawn], s[0], s[1], s[2], ram[actor + 1],
                                         admissionOf(ram, actor), ram[actor + TargetIndex]));
    }
    if (now >= watch.nextRoom && live && roomLines < 300) {
        ++roomLines;
        watch.nextRoom = now + 5000000;
        std::fprintf(stderr, "[ENEMY-ROOM] t_us=%llu role=%s room=%u live=%u (id:primary.secondary.phase/render/"
                     "admission/target)%s\n", (unsigned long long)now, role, room, live, summary);
    }
}

// Admission conditions, reported as bits for the diagnostics.
enum : unsigned { GateSession = 1, GateTransition = 2, GateUi = 4, GatePlayer = 8, GateUnowned = 16 };
// Backend 1 online session in gameplay, in a valid room (as world_sync.cpp).
// Unlike world_sync, the local player's own state does not gate the enemy
// stream: the enemy loop keeps simulating the room while that player has a UI
// open (pause, inventory, map, pickup: 4BADEE) or its record is not a plain
// in-room player, so the owner keeps publishing and puppets keep following. In
// the sixth test this gate paused the owner's stream for 1-8 s at a time and the
// resume snapped aggroed zombies forward into their attacks. A room transition
// (4BADF8) still ends both sides. owner may be >= 4 (no owner assigned).
bool admit(const uint8_t* ram, const Layout& g, uint16_t& room, uint8_t& owner, uint8_t& local,
           unsigned& gate) {
    gate = 0;
    if (!ram || ram[g.online] != 1 || ram[g.online - 9] != 1 || ram[g.phase] != 2 || ram[g.local] >= 4) {
        gate = GateSession; return false;
    }
    room = get<uint16_t>(ram, g.room);
    if (room >= 128) { gate = GateSession; return false; }
    if (ram[g.local + 11]) { gate = GateTransition; return false; }
    owner = ram[g.owners + 4 * room];
    local = ram[g.local];
    const auto player = g.players + g.playerStride * local;
    if (ram[g.local + 1]) gate |= GateUi;
    if (!ram[player] || ram[player + 2] != 0 || ram[player + 3] != local ||
        get<uint16_t>(ram, player + 0x1e2) != room) gate |= GatePlayer;
    if (owner >= 4) gate |= GateUnowned;
    return true;
}
// Admission changes, with the stream clock (network-metrics t_us), capped.
void reportGate(unsigned gate, bool admitted, uint16_t room, uint64_t now) {
    static unsigned reported = ~0u, lines = 0;
    if (gate == reported || !verboseLogs()) return;
    reported = gate;
    if (lines >= 400) return;
    ++lines;
    std::fprintf(stderr, "[ENEMY-SYNC] t_us=%llu gate room=%d %s%s%s%s%s%s\n", (unsigned long long)now,
                 admitted ? int(room) : -1, admitted ? "admitted" : "original",
                 (gate & GateSession) ? " session" : "", (gate & GateTransition) ? " transition" : "",
                 (gate & GateUi) ? " ui" : "", (gate & GatePlayer) ? " player" : "",
                 (gate & GateUnowned) ? " unowned" : "");
}
uint32_t actorAt(const Layout& g, unsigned slot) { return g.enemies + g.enemyStride * slot; }
bool slotOf(const Layout& g, uint32_t actor, unsigned& slot) {
    if (actor < g.enemies || actor >= g.enemies + g.enemyStride * g.enemyCount ||
        (actor - g.enemies) % g.enemyStride) return false;
    slot = (actor - g.enemies) / g.enemyStride;
    return true;
}
// Living enemies of this room, room-owned (B9A = 0) or registry-owned (B9A != 0:
// entity registry kind 2, id B98). The registry derives a kind-2 entity's owner
// from 1B0240 of its room (6813C0, refreshed by 6814E0), and the owner-gated AI
// sites (620AE0 and kin) consult 1B0240 directly, so both kinds follow the same
// room authority. The eighth test had 6 of a room's 7 zombies registry-owned and
// left to the original non-owner flow (idle, attacking only up close).
bool replicated(const uint8_t* ram, uint32_t actor, uint16_t room) {
    return ram[actor + Active] != 0 && ram[actor + Category] == EnemyCategory &&
        ram[actor + StateBytes] != 0 && get<uint16_t>(ram, actor + ActorRoom) == room;
}
unsigned liveEnemies(const uint8_t* ram, const Layout& g, uint16_t room) {
    unsigned count = 0;
    for (unsigned slot = 0; slot < g.enemyCount; ++slot) {
        const uint32_t actor = g.enemies + g.enemyStride * slot;
        if (replicated(ram, actor, room) && get<int16_t>(ram, actor + Health) > 0) ++count;
    }
    return count;
}
const EnemySample* find(const EnemyFrame& f, uint8_t id, uint8_t family) {
    for (size_t i = 0; i < f.count; ++i)
        if (f.enemies[i].id == id && f.enemies[i].family == family) return &f.enemies[i];
    return nullptr;
}
// File #2 motion field on the wire: the raw track-0 key (below 7D0, the limit of
// 5A86F0), or SelectorMotion | setter << 13 | blend << 8 | selector while that
// key still comes from the enemy's last selector call (MotionCall,
// MotionSetters). The blend matters: the lioness ends her turn (2.7/2.8) with an
// unblended switch to her stance together with a 180-degree flip of +92.
constexpr uint16_t SelectorMotion = 0x8000, SelectorBits = 0xff, BlendShift = 8, BlendBits = 0x1f,
    SelectorIdentity = 0xe0ff;   // the call without its blend
uint16_t motionOf(const uint8_t* ram, uint32_t actor) {
    const uint16_t key = get<uint16_t>(ram, actor + MotionKey);
    unsigned slot;
    if (!IsFile2 || !slotOf(Game, actor, slot)) return key;
    const auto& c = guest.motionCalls[slot];
    if (!c.valid || c.key != key || c.family != ram[actor + Family] || c.selector > SelectorBits) return key;
    return uint16_t(SelectorMotion | (unsigned(c.setter) << 13) | (unsigned(c.blend & BlendBits) << BlendShift) |
                    c.selector);
}
// The actor already plays the owner's motion (same key, or same selector call).
bool sameMotion(const uint8_t* ram, uint32_t actor, uint16_t owner) {
    if (IsFile2 && (owner & SelectorMotion))
        return (motionOf(ram, actor) & SelectorIdentity) == (owner & SelectorIdentity);
    return get<uint16_t>(ram, actor + MotionKey) == owner;
}
void capture(const uint8_t* ram, uint32_t actor, EnemySample& e) {
    e.id = ram[actor + Spawn];
    e.family = ram[actor + Family];
    for (size_t k = 0; k < 4; ++k) e.state[k] = ram[actor + StateBytes + k];
    e.timerC = get<uint16_t>(ram, actor + TimerC);
    e.timerE = get<uint16_t>(ram, actor + TimerE);
    e.motion = motionOf(ram, actor);
    e.frame = get<float>(ram, actor + MotionFrame);
    for (size_t k = 0; k < 3; ++k) e.xyz[k] = get<float>(ram, actor + Position + uint32_t(k * 4));
    for (size_t k = 0; k < 3; ++k) e.angles[k] = get<uint16_t>(ram, actor + Angles + uint32_t(k * 2));
    e.health = get<int16_t>(ram, actor + Health);
    e.hidden = ram[actor + Rendered] == 0;
}
void writePose(uint8_t* ram, uint32_t actor, const std::array<float, 3>& xyz, const EnemySample& t) {
    for (size_t k = 0; k < 3; ++k) put<float>(ram, actor + Position + uint32_t(k * 4), xyz[k]);
    for (size_t k = 0; k < 3; ++k) put<uint16_t>(ram, actor + Angles + uint32_t(k * 2), t.angles[k]);
}
// Pose for this update, smoothing back to the stream after a local prediction.
std::array<float, 3> nextPosition(const uint8_t* ram, uint32_t actor, Puppet& p) {
    std::array<float, 3> xyz = p.target.xyz;
    if (p.blendTicks) {
        float distance = 0;
        std::array<float, 3> current{};
        for (size_t k = 0; k < 3; ++k) {
            current[k] = get<float>(ram, actor + Position + uint32_t(k * 4));
            distance += (current[k] - xyz[k]) * (current[k] - xyz[k]);
        }
        // The original correction snaps beyond 500 units (663990); do the same,
        // except after an owner pause, where the gap itself is the error.
        if (distance <= p.blendLimit * p.blendLimit) {
            const float t = 1.0f / float(p.blendTicks);
            for (size_t k = 0; k < 3; ++k) xyz[k] = current[k] + (xyz[k] - current[k]) * t;
        }
        if (!--p.blendTicks) p.blendLimit = 500.0f;
    }
    return xyz;
}
bool sameAction(const uint8_t* a, const std::array<uint8_t, 4>& b) { return a[0] == b[0] && a[1] == b[1]; }
// The owner's frame goes to track 0 and, in File #2, to every other track playing
// the same motion key (the setters configure all tracks from one call and 5A9060
// advances them together; track count +522, as 5A94D0 reads it). With track 0
// alone, a puppet whose local handler left the owner's action on every update
// had all other tracks frozen by the same-update revert (enemyIntegrate restores
// the tracks as they were at the update start): the lioness of the 2026-12-09 test
// walked her path toward the player (1.2 phase 4, owner) while her local 1.2 kept
// deciding to attack (6F13C0, 30 reverts a second), so she slid without moving
// her legs.
// The class tick changed the puppet's motion after the update-start snapshot:
// another key on any track, another current selector (+520) or a recorded setter
// call (File #2 MotionCall).
bool motionTouched(const uint8_t* ram, uint32_t actor, unsigned slot, const Puppet& p) {
    if (get<uint16_t>(ram, actor + CurrentMotion) != p.motion) return true;
    for (uint32_t key = MotionKey - AnimBlock; key + 2 <= AnimBytes; key += 0x20) {
        uint16_t before;
        std::memcpy(&before, p.anim.data() + key, sizeof(before));
        if (get<uint16_t>(ram, actor + AnimBlock + key) != before) return true;
    }
    const auto& now = guest.motionCalls[slot];
    return now.valid != p.call.valid || now.setter != p.call.setter || now.selector != p.call.selector ||
        now.key != p.call.key || now.blend != p.call.blend;
}
constexpr uint32_t TrackCountFile2 = 0x522;
void writeFrames(uint8_t* ram, uint32_t actor, float frame) {
    put<float>(ram, actor + MotionFrame, frame);
    if (!IsFile2) return;
    const uint16_t key = get<uint16_t>(ram, actor + MotionKey);
    const unsigned tracks = std::min<unsigned>(ram[actor + TrackCountFile2], AnimBytes / 0x20);
    for (unsigned i = 1; i < tracks; ++i)
        if (get<uint16_t>(ram, actor + MotionKey + 0x20 * i) == key)
            put<float>(ram, actor + MotionFrame + 0x20 * i, frame);
}
// Bring a local primary-5 enemy to the owner's spawn stage the way the stage
// transitions themselves do: C2B and its runtime mirror first. Leaving primary 5
// also makes it visible, as every wait/rise stage does in its first phase.
void alignActivation(uint8_t* ram, uint32_t actor, const EnemySample& t) {
    const uint8_t stage = spawnState(t.family, t.state[0]) ? uint8_t(t.state[1] + 1) : 0;
    ram[actor + ActivationStage] = stage;
    const uint32_t record = SpawnRuntime + SpawnRuntimeStride * ram[actor + Spawn];
    if (record < RamBytes) ram[record] = stage;
    if (!stage) ram[actor + Rendered] = 1;
}
// NPC partners (target class 1: 417090 + 1170*index, ten slots; 637490, 6372B0)
// run the same paired responses as players (action 5, partner spawn id +B1D).
// Before v20 a zombie grabbing an NPC kept following the owner's pose (aligned to
// the owner's copy of that NPC) instead of the NPC shown here.
// File #2: 436380 + 1180*index (665950).
constexpr uint32_t NpcPool = IsFile2 ? 0x436380 : 0x417090, NpcStride = IsFile2 ? 0x1180 : 0x1170, NpcSlots = 10;
// Partner named by the enemy's +B24: player slot 0..7, NPC slot 100..109, or -1.
int linkedPlayer(const uint8_t* ram, const Layout& g, uint32_t actor) {
    const uint32_t partner = get<uint32_t>(ram, actor + PairedPartner);
    if (partner >= g.players && partner < g.players + g.playerStride * 8 && (partner - g.players) % g.playerStride == 0)
        return int((partner - g.players) / g.playerStride);
    if (partner >= NpcPool && partner < NpcPool + NpcStride * NpcSlots && (partner - NpcPool) % NpcStride == 0)
        return 100 + int((partner - NpcPool) / NpcStride);
    return -1;
}
// A live paired interaction with a player or NPC (see PlayerPairedAction). stale
// is set when +B24 still names one although that interaction is over.
bool pairedWithPlayer(const uint8_t* ram, const Layout& g, uint32_t actor, unsigned slot, bool& stale) {
    stale = false;
    const int index = linkedPlayer(ram, g, actor);
    if (index < 0) return false;
    const uint32_t partner = index >= 100 ? NpcPool + NpcStride * uint32_t(index - 100)
                                          : g.players + g.playerStride * uint32_t(index);
    const uint32_t map = SpawnSlotMap + SpawnRuntimeStride * ram[partner + PlayerPairedEnemy];
    const bool paired = ram[partner] != 0 && ram[partner + StateBytes] == PlayerPairedAction &&
        map < RamBytes && ram[map] == slot;
    stale = !paired;
    return paired;
}
float separation(const uint8_t* ram, uint32_t actor, const std::array<float, 3>& xyz) {
    float sum = 0;
    for (size_t k = 0; k < 3; ++k) {
        const float d = get<float>(ram, actor + Position + uint32_t(k * 4)) - xyz[k];
        sum += d * d;
    }
    return std::sqrt(sum);
}
// Start of following far from the owner's pose (diagnostics, capped).
void reportFollow(const uint8_t* ram, uint32_t actor, unsigned slot, const char* reason, float gap, uint64_t now) {
    static unsigned lines = 0;
    if (gap <= JumpUnits || lines >= 300 || !verboseLogs()) return;
    ++lines;
    std::fprintf(stderr, "[ENEMY-SYNC] t_us=%llu follow slot=%u id=%u reason=%s gap=%.0f state=%u.%u.%u.%u\n",
                 (unsigned long long)now, slot, ram[actor + Spawn], reason, gap, ram[actor + StateBytes],
                 ram[actor + StateBytes + 1], ram[actor + StateBytes + 2], ram[actor + StateBytes + 3]);
}
// Visibility (+1) is per machine and no original record carries it. A hidden
// spawn that a record moves past its stage (straight into an attack, a fall or a
// rise) skips the phase that shows it, and stays invisible on that machine for
// as long as it lives in the room, walking and attacking. The 2026-12-08 test
// had both sides: on the non-owner, zombie 25 of room 18 left 5.34 for 2.10 and
// attacked for 23 s unseen; the user also saw a zombie that the other player
// never did. Outside the spawn stages a live enemy is now drawn here exactly
// when the owner draws it. Dead enemies keep the original flow (corpses hide on
// their own timing, and death stays with the reliable records).
void mirrorVisibility(uint8_t* ram, uint32_t actor, unsigned slot, const EnemySample& t, uint64_t now) {
    if (t.health <= 0 || get<int16_t>(ram, actor + Health) <= 0) return;
    const bool shown = ram[actor + Rendered] != 0;
    if (shown == !t.hidden) return;
    ram[actor + Rendered] = t.hidden ? 0 : 1;
    ++(t.hidden ? guest.stats.concealed : guest.stats.revealed);
    static unsigned lines = 0;
    if (!verboseLogs() || lines >= 300) return;
    ++lines;
    const uint8_t* s = ram + actor + StateBytes;
    std::fprintf(stderr, "[ENEMY-SYNC] t_us=%llu %s slot=%u id=%u family=%u state=%u.%u.%u owner-state=%u.%u.%u "
                 "health=%d\n", (unsigned long long)now, t.hidden ? "conceal" : "reveal", slot, ram[actor + Spawn],
                 ram[actor + Family], s[0], s[1], s[2], t.state[0], t.state[1], t.state[2],
                 int(get<int16_t>(ram, actor + Health)));
}
// Visible enemies that moved farther than JumpUnits since the previous update
// start, with whoever placed them on that update (guest.role, not yet replaced).
void watchJumps(const uint8_t* ram, const Layout& g, uint16_t room, uint64_t now) {
    static unsigned lines = 0;
    for (unsigned slot = 0; slot < g.enemyCount; ++slot) {
        auto& w = guest.seen[slot];
        const auto actor = actorAt(g, slot);
        if (!replicated(ram, actor, room) || ram[actor + Rendered] == 0) { w.valid = false; continue; }
        const uint8_t* s = ram + actor + StateBytes;
        const uint16_t motion = get<uint16_t>(ram, actor + MotionKey);
        if (w.valid && w.room == room && w.id == ram[actor + Spawn]) {
            const float moved = separation(ram, actor, w.xyz);
            if (moved > JumpUnits) {
                ++guest.stats.jumps;
                if (lines < 600) {
                    ++lines;
                    const auto& p = guest.puppets[slot];
                    const int partner = linkedPlayer(ram, g, actor);
                    bool stale = false;
                    const bool paired = pairedWithPlayer(ram, g, actor, slot, stale);
                    std::fprintf(stderr, "[ENEMY-JUMP] t_us=%llu room=%u slot=%u id=%u family=%u role=%s moved=%.0f "
                                 "target-gap=%.0f state=%u.%u.%u.%u<-%u.%u.%u.%u motion=%u<-%u partner=%d paired=%d "
                                 "health=%d\n", (unsigned long long)now, room, slot, ram[actor + Spawn],
                                 ram[actor + Family], roleName(guest.role[slot]), moved,
                                 p.active ? separation(ram, actor, p.target.xyz) : -1.0f, s[0], s[1], s[2], s[3],
                                 w.state[0], w.state[1], w.state[2], w.state[3], motion, w.motion, partner,
                                 paired ? 1 : 0, int(get<int16_t>(ram, actor + Health)));
                }
            }
        }
        w.valid = true; w.room = room; w.id = ram[actor + Spawn]; w.motion = motion;
        for (size_t k = 0; k < 3; ++k) w.xyz[k] = get<float>(ram, actor + Position + uint32_t(k * 4));
        for (size_t k = 0; k < 4; ++k) w.state[k] = s[k];
    }
}
// Group-8 enemy record opcodes that carry only pose/action/timer/target data
// (no health, death, revival or room transfer), from the outbound codec 637C10
// and inbound dispatcher 63ACA0 tables (SYMBOLS_ACTOR_STATE_MESSAGE_CODEC,
// SYMBOLS_INBOUND_ACTOR_SNAPSHOT_DISPATCH).
bool kinematic(uint8_t opcode) {
    // File #2's receiver table has 5B entries (File #1 5A): the numbering is not
    // verified there, so no record type counts as pose-only. Positions are still
    // protected; every other record effect stays.
    if (IsFile2) return false;
    switch (opcode) {
        case 0x00: case 0x01: case 0x06: case 0x07: case 0x0e: case 0x12: case 0x13: case 0x14:
        case 0x18: case 0x19: case 0x1c: case 0x28: case 0x29: case 0x2b: case 0x2c: case 0x2e:
        case 0x2f: case 0x37: case 0x38: case 0x3b: case 0x3c: case 0x3d: case 0x41: case 0x43:
        case 0x44: case 0x47: case 0x48: case 0x4a: case 0x57: return true;
        default: return false;
    }
}
bool roomTransfer(uint8_t opcode) {
    if (IsFile2) return false;   // see kinematic; finish() still keeps a room change
    return opcode == 0x23 || opcode == 0x33 || opcode == 0x3a || opcode == 0x50 || opcode == 0x51;
}
constexpr uint32_t PublishScratch = IsFile2 ? 0x7aff40 : 0x74f210; // shared outbound record (637C10/63ABB0)
constexpr uint32_t ConfigureTrack = 0x58b9a0, ActivateTracks = 0x58c7b0;
constexpr uint32_t MotionBank = 0x51c, TrackStride = 0x20, TrackLocked = 0x1ff;
constexpr uint32_t ReturnPc = 0x01ff0ff0, StackBytes = 4096;

// Calls original helpers from the enemy-loop hook, as world_sync.cpp does:
// the interrupted context and reserved guest stack are restored afterwards.
class Calls {
    uint8_t* ram_; R5900Context* context_; PS2Runtime* runtime_;
    R5900Context saved_;
    uint32_t bottom_, sp_;
    std::array<uint8_t, StackBytes> stack_{};
public:
    Calls(uint8_t* ram, R5900Context* context, PS2Runtime* runtime)
        : ram_(ram), context_(context), runtime_(runtime), saved_(*context),
          bottom_(GPR_U32(context, 29) - StackBytes), sp_(GPR_U32(context, 29) - 256) {
        std::memcpy(stack_.data(), ram_ + bottom_, StackBytes);
    }
    ~Calls() { std::memcpy(ram_ + bottom_, stack_.data(), StackBytes); *context_ = saved_; }
    bool call(uint32_t entry, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0, uint32_t a3 = 0,
              float f12 = 0, float f13 = 0) {
        if (!runtime_->hasFunction(entry)) return false;
        *context_ = saved_;
        SET_GPR_U32(context_, 29, sp_); SET_GPR_U32(context_, 31, ReturnPc);
        SET_GPR_U32(context_, 4, a0); SET_GPR_U32(context_, 5, a1);
        SET_GPR_U32(context_, 6, a2); SET_GPR_U32(context_, 7, a3);
        context_->f[12] = f12; context_->f[13] = f13;
        context_->pc = entry;
        runtime_->lookupFunction(entry)(ram_, context_, runtime_);
        return context_->pc == ReturnPc;
    }
};
bool motionSetterDisabled = false;
// File #2 sets enemy motions by selector, through one of three setters that all
// read the family's table *(7837A0 + 4*family):
//   5C7280(actor, selector, f12 start, f13 blend): 12-byte entries, bank index
//          byte +0 (bank *(actor + 514 + 4*index)), keys +8 (track 0) / +A (track 1);
//   5C7390(same arguments): 8-byte entries, bank byte +0, keys +4 / +6;
//   662310(actor, selector, a2 integer blend, f12 start): 6-byte entries, key +4
//          on every track, bank +51C.
// Zombies use 5C7280 (6D85A0..), the elephant 5C7390 (through 624B00), the lion
// and the family 43 boss 662310 (6F18A0, 7279B0); each is followed by 5A94D0. A
// bare key does not say which bank it plays from, so File #2 puppets kept their
// own motion until 2026-12-09. Handlers pick the next motion when they change
// phase (elephant 1.13: 624B00 selector 12, then 4 at the end of phase 1); the
// puppet's phase comes from the owner, so it skipped those changes and moved on
// the owner's path with a stale motion (the elephant and lioness "sliding toward
// me without animation" in the Wild Things test, 27% of puppet updates
// mismatched). Now the owner sends its last selector call (motionOf) and the
// puppet repeats that call.
constexpr uint32_t MotionTables = 0x7837a0, ActivateTracksFile2 = 0x5a94d0, MotionBanks = 0x514;
constexpr std::array<uint32_t, 3> MotionSetters{0x5c7280, 0x5c7390, 0x662310};
constexpr std::array<uint32_t, 3> MotionEntryBytes{12, 8, 6};
// false only when the setters cannot be called; usable = false when the motion is
// a bare key or its table entry / bank does not check out here (left unchanged).
bool setMotionFile2(uint8_t* ram, Calls& calls, uint32_t actor, uint16_t motion, float start, bool& usable) {
    usable = false;
    const unsigned setter = (motion >> 13) & 3;
    const uint32_t selector = motion & SelectorBits, blend = (motion >> BlendShift) & BlendBits;
    if (!(motion & SelectorMotion) || setter >= MotionSetters.size()) return true;
    const uint32_t table = get<uint32_t>(ram, MotionTables + 4 * ram[actor + Family]);
    if (table < 0x100000 || table + MotionEntryBytes[setter] * (selector + 1) > RamBytes) return true;
    const int bank = setter == 2 ? 2 : int(int8_t(ram[table + MotionEntryBytes[setter] * selector]));
    const uint32_t bankAddress = bank >= 0 && bank <= 2 ? get<uint32_t>(ram, actor + MotionBanks + 4 * uint32_t(bank)) : 0;
    if (bankAddress < 0x100000 || bankAddress > RamBytes - 2) return true;
    usable = true;
    // The owner's blend: 662310 takes it as an integer in a2, the others in f13.
    const bool set = setter == 2
        ? calls.call(MotionSetters[setter], actor, selector, blend, 0, start)
        : calls.call(MotionSetters[setter], actor, selector, 0, 0, start, float(blend));
    return set && calls.call(ActivateTracksFile2, actor);
}
// Same steps as the original selector-based setter 6346C0, with the owner's
// motion key directly: configure every unlocked track, store the key, then
// activate the track banks (6C0400 / 68A5D0 follow 6346C0 with 58C7B0).
bool setMotion(uint8_t* ram, Calls& calls, uint32_t actor, uint16_t key, float start) {
    const uint32_t bank = get<uint32_t>(ram, actor + MotionBank);
    if (bank < 0x100000 || bank > RamBytes - 2) return false;
    const unsigned tracks = ram[bank + 1];
    for (unsigned i = 0; i < tracks && i < 8; ++i) {
        const uint32_t track = actor + TrackStride * i;
        if (ram[track + TrackLocked]) continue;
        if (!calls.call(ConfigureTrack, actor, bank, uint32_t(int32_t(int16_t(key))), i, start, MotionSetBlend))
            return false;
        put<uint16_t>(ram, track + MotionKey, key);
    }
    return calls.call(ActivateTracks, actor);
}
void capture(const uint8_t* ram, const Layout& g, uint16_t room, uint8_t authority, EnemyFrame& frame) {
    frame = {};
    frame.room = room; frame.authority = authority;
    for (unsigned slot = 0; slot < g.enemyCount && frame.count < MaxEnemies; ++slot) {
        const auto actor = actorAt(g, slot);
        // The family byte's top bit carries visibility on the wire (EnemyHiddenBit).
        if (!replicated(ram, actor, room) || (ram[actor + Family] & EnemyHiddenBit)) continue;
        auto& e = frame.enemies[frame.count];
        capture(ram, actor, e);
        bool duplicate = false;
        for (size_t i = 0; i < frame.count; ++i) duplicate |= frame.enemies[i].id == e.id;
        if (!duplicate) ++frame.count;
    }
}
// What happened to this room's live enemies on a following update, reported
// every few seconds (capped) so a session log shows why enemies are not puppets.
struct Census {
    unsigned live = 0, ineligible = 0, unmatched = 0, puppets = 0, dead = 0, spawn = 0, hidden = 0;
    unsigned paired = 0, catchUps = 0, listed = 0, stale = 0;
    char detail[160] = {};
    void note(const uint8_t* ram, uint32_t actor, bool eligible, bool matched) {
        ++live;
        if (!eligible) ++ineligible;
        else if (!matched) ++unmatched;
        if ((!eligible || !matched) && listed < 4) {
            const size_t used = std::strlen(detail);
            std::snprintf(detail + used, sizeof(detail) - used, " %s%u/%u:%u.%u.%u.lc%u",
                          eligible ? "unmatched=" : "ineligible=", ram[actor + Spawn], ram[actor + Family],
                          ram[actor + StateBytes], ram[actor + StateBytes + 1], ram[actor + Rendered],
                          ram[actor + Lifecycle]);
            ++listed;
        }
    }
    void report(uint16_t room, uint8_t owner, unsigned ownerCount, uint64_t now) const {
        static uint64_t next = 0;
        static unsigned lines = 0;
        if (now < next || lines >= 300 || (!live && !ownerCount) || !verboseLogs()) return;
        next = now + 5000000; ++lines;
        std::fprintf(stderr, "[ENEMY-SYNC] t_us=%llu census room=%u owner=%u owner-enemies=%u live=%u puppets=%u "
                     "dead=%u spawn=%u hidden=%u paired=%u stale-links=%u catch-ups=%u ineligible=%u unmatched=%u%s\n",
                     (unsigned long long)now, room, owner, ownerCount, live, puppets, dead, spawn, hidden, paired,
                     stale, catchUps, ineligible, unmatched, detail);
    }
};
// Actors with flag C94 bit 2 skip 65E4A0 in the original loop; apply the pose
// directly and keep the matrix translation consistent with it.
void poseUnintegrated(uint8_t* ram, const Layout& g) {
    for (unsigned slot = 0; slot < g.enemyCount; ++slot) {
        auto& p = guest.puppets[slot];
        const auto actor = actorAt(g, slot);
        if (!p.active || p.predicting || p.linked || !(get<uint32_t>(ram, actor + Flags) & 4)) continue;
        const auto xyz = nextPosition(ram, actor, p);
        writePose(ram, actor, xyz, p.target);
        for (size_t k = 0; k < 3; ++k) put<float>(ram, actor + Matrix + 0x30 + uint32_t(k * 4), xyz[k]);
    }
}
} // namespace

void enemyUpdateBegin(uint8_t* ram, R5900Context* context, PS2Runtime* guestRuntime, bool file2) {
    if (file2 != IsFile2) return;
    const auto& g = Game;
    uint16_t room; uint8_t owner, local;
    auto& state = runtime();
    const auto now = nowUs();
    static bool hookReported = false;
    static uint32_t reportedFeatures = ~0u;
    if (!hookReported) {
        std::fprintf(stderr, "[ENEMY-SYNC] enemy update hook active (File #%d)\n", IsFile2 ? 2 : 1);
        hookReported = true;
    }
    ++guest.stats.updates;
    const auto status = state.status();
    const bool enhanced = state.enhanced(now);
    if (enhanced && status.features != reportedFeatures) {
        std::fprintf(stderr, "[ENEMY-SYNC] room features=%u enemy stream %s\n", status.features,
                     (status.features & EnemyStream) ? "negotiated" : "NOT negotiated (old server or client)");
        reportedFeatures = status.features;
    }
    unsigned gate = 0;
    room = 0xffff; owner = 0xff; local = 0xff;
    const bool admitted = admit(ram, g, room, owner, local, gate);
    reportGate(gate, admitted, room, now);
    if (!admitted) ++((gate & GateTransition) ? guest.stats.gateTransition : guest.stats.gateSession);
    if (admitted && verboseLogs()) {
        bool following = false;
        for (const auto& p : guest.puppets) following |= p.active;
        watchWorld(ram, g.enemies, g.enemyCount, g.enemyStride, room,
                   syncDisabled() ? "original" : guest.authority ? "owner" : following ? "puppet" : "local", now);
    }
    if (!admitted || !enhanced || !(status.features & EnemyStream) || syncDisabled()) {
        clearPuppets(); guest.room = 0xffff; guest.authority = false;
        guest.takeoverRoom = guest.limboRoom = 0xffff;
        for (auto& w : guest.seen) w.valid = false;
        guest.role.fill(RoleNone);
        state.enemyLocal(nullptr, now); state.enemyStats(guest.stats);
        return;
    }
    ++guest.stats.readyUpdates;
    if (gate & GateUi) ++guest.stats.gateUi;
    if (gate & GatePlayer) ++guest.stats.gatePlayer;
    if (room != guest.room) { clearPuppets(); guest.room = room; }
    if (verboseLogs()) watchJumps(ram, g, room, now);
    guest.role.fill(RoleLocal);
    // Each machine's original owner table can claim the same room. Every claim
    // is visible as a fresh frame stream; the lowest claiming slot owns enemies
    // on every machine, so all of them converge on one simulation. While the
    // table has no owner for the room (a hand-over in progress) the previous
    // authority keeps publishing what its screen shows instead of going silent.
    bool claims = owner == local;
    // A sticky claim yields to any other claim: that machine's table names it,
    // so only its original game runs the owner-gated decisions.
    const bool sticky = owner >= 4 && guest.authority && guest.authorityRoom == room;
    if (sticky) { claims = true; ++guest.stats.sticky; }
    const int lowest = state.enemyLowestClaim(room, now);
    // Limbo takeover (see LimboAbsentUs).
    if (guest.takeoverRoom != 0xffff && guest.takeoverRoom != room) guest.takeoverRoom = 0xffff;
    if (guest.takeoverRoom == room && (claims || (lowest >= 0 && lowest < local))) {
        if (verboseLogs()) std::fprintf(stderr, "[ENEMY-SYNC] t_us=%llu takeover room=%u ended (%s)\n", (unsigned long long)now,
                     room, claims ? "owner row names this machine" : "a lower slot claims it");
        guest.takeoverRoom = 0xffff;
    }
    if (!claims && lowest < 0 && guest.takeoverRoom != room) {
        if (guest.limboRoom != room) { guest.limboRoom = room; guest.limboSince = now; }
        uint16_t ownerRoom = 0xffff;
        const bool ownerHere = owner < 4 && state.peerRoom(owner, now, ownerRoom) && ownerRoom == room;
        const unsigned live = now - guest.limboSince >= (ownerHere ? LimboPresentUs : LimboAbsentUs) ?
            liveEnemies(ram, g, room) : 0;
        if (live) {
            guest.takeoverRoom = room;
            ++guest.stats.takeovers;
            if (verboseLogs()) std::fprintf(stderr, "[ENEMY-SYNC] t_us=%llu takeover room=%u table-owner=%u owner-room=%d live=%u "
                         "after %llu ms without a claim\n", (unsigned long long)now, room, owner,
                         ownerRoom == 0xffff ? -1 : int(ownerRoom), live,
                         (unsigned long long)((now - guest.limboSince) / 1000));
        }
    } else {
        guest.limboRoom = 0xffff;
    }
    if (guest.takeoverRoom == room) { claims = true; ++guest.stats.takeoverUpdates; }
    int effective = -1;
    if (lowest >= 0 && (!claims || sticky || lowest < local)) effective = lowest;
    else if (claims) effective = local;
    if (claims && effective != local) ++guest.stats.yields;
    if (room != guest.reportedRoom || owner != guest.reportedOwner || local != guest.reportedLocal ||
        effective != guest.reportedEffective) {
        if (verboseLogs()) std::fprintf(stderr, "[ENEMY-SYNC] t_us=%llu room=%u table-owner=%u local=%u stream-claim=%d effective-owner=%d\n",
                     (unsigned long long)now, room, owner, local, lowest, effective);
        guest.reportedRoom = room; guest.reportedOwner = owner; guest.reportedLocal = local;
        guest.reportedEffective = effective;
    }
    guest.authority = effective == local;
    guest.authorityRoom = guest.authority ? room : 0xffff;
    if (guest.authority) {
        // Capture here, at the start of the update: the original loop can be
        // suspended and resumed elsewhere, so its normal return is not reliable.
        ++guest.stats.ownerUpdates;
        clearPuppets();
        guest.role.fill(RoleOwner);
        capture(ram, g, room, local, guest.ownerFrame);
        state.enemyLocal(&guest.ownerFrame, now);
        ++guest.stats.captured;
        state.enemyStats(guest.stats);
        return;
    }
    state.enemyLocal(nullptr, now);
    EnemyFrame targets;
    uint64_t resumed = 0;
    if (effective < 0 || !state.enemyTargets(room, uint8_t(effective), now, targets, &resumed)) {
        // Without a fresh stream from the owner the original behaviour stays.
        clearPuppets(); state.enemyStats(guest.stats);
        return;
    }
    ++guest.stats.streamUpdates;
    // The owner's stream just came back from a pause: its pose is ahead of the
    // pose held here, so following puppets slide over to it.
    const bool gapResume = resumed && resumed != guest.lastResumed && now >= resumed && now - resumed <= GapFreshUs;
    if (resumed != guest.lastResumed) guest.lastResumed = resumed;
    if (gapResume) ++guest.stats.gapResumes;
    // A local reaction may lead the owner by the round trip plus the
    // interpolation buffer; afterwards the owner's decision always wins.
    const double windowMs = std::clamp(state.rttMs() + state.bufferMs() + 100.0, 150.0, 600.0);
    std::array<unsigned, 8> motionQueue{};
    unsigned motionCount = 0;
    Census census;
    for (unsigned slot = 0; slot < g.enemyCount; ++slot) {
        auto& p = guest.puppets[slot];
        const auto actor = actorAt(g, slot);
        const bool live = ram[actor + Active] && ram[actor + Category] == EnemyCategory &&
            get<uint16_t>(ram, actor + ActorRoom) == room;
        const bool eligible = replicated(ram, actor, room);
        const EnemySample* t = eligible ? find(targets, ram[actor + Spawn], ram[actor + Family]) : nullptr;
        if (live) census.note(ram, actor, eligible, t != nullptr);
        if (!t || (p.hasWritten && (p.id != t->id || p.family != t->family))) {
            p = {};
            if (!t) { guest.spawnLag[slot] = 0; if (eligible) ++guest.stats.skipNotFound; continue; }
        }
        uint8_t* s = ram + actor + StateBytes;
        const bool localSpawn = spawnState(t->family, s[0]), ownerSpawn = spawnState(t->family, t->state[0]);
        if (localSpawn && t->health > 0 && !sameAction(s, t->state)) {
            // Stuck behind the owner's spawn stage (see ActivationStage). Catch up
            // once the owner has stayed ahead: into its primary-5 stage, which then
            // plays here, or past activation, where the puppet enters its action.
            auto& lag = guest.spawnLag[slot];
            if (++lag < (s[1] == 0 ? SpawnWaitCatchUp : SpawnStageCatchUp)) {
                p = {}; ++guest.stats.skipSpawn; ++census.spawn; guest.role[slot] = RoleSpawn; continue;
            }
            lag = 0;
            alignActivation(ram, actor, *t);
            ++guest.stats.spawnCatchUps; ++census.catchUps;
            if (ownerSpawn) {
                s[0] = t->state[0]; s[1] = t->state[1]; s[2] = 0; s[3] = 0;
                p = {}; guest.role[slot] = RoleSpawn; continue;
            }
            // Past activation: alignActivation showed it; the owner may not draw
            // it in its current action (this update still enters that action).
            mirrorVisibility(ram, actor, slot, *t, now);
        } else {
            guest.spawnLag[slot] = 0;
            if (!localSpawn && !ownerSpawn) mirrorVisibility(ram, actor, slot, *t, now);
            if (localSpawn || ownerSpawn || ram[actor + Rendered] == 0) {
                // Spawning on either machine in the same stage, or hidden on both
                // machines (or dead and hidden here): leave it to the original
                // flow; follow again (with a blend) after.
                p = {};
                ++((localSpawn || ownerSpawn) ? guest.stats.skipSpawn : guest.stats.skipHidden);
                ++((localSpawn || ownerSpawn) ? census.spawn : census.hidden);
                guest.role[slot] = (localSpawn || ownerSpawn) ? RoleSpawn : RoleHidden;
                continue;
            }
        }
        // Starting to follow (room entry, stream resumed, new enemy): slide into
        // the owner's pose over six updates instead of snapping (nextPosition
        // still snaps beyond 500 units, as the original correction does).
        if (!p.active) { p.blendTicks = 6; reportFollow(ram, actor, slot, "start", separation(ram, actor, t->xyz), now); }
        else if (gapResume) { p.blendTicks = std::max(p.blendTicks, GapBlendTicks); p.blendLimit = GapBlendLimit; }
        bool staleLink = false;
        if (pairedWithPlayer(ram, g, actor, slot, staleLink)) {
            if (!p.linked) { p.linked = true; p.linkBlend = 0; p.linkStart = true; }
            p.active = true; p.id = t->id; p.family = t->family; p.target = *t;
            p.written = {s[0], s[1], s[2], s[3]}; p.hasWritten = true;
            ++guest.stats.skipPaired; ++census.paired; guest.role[slot] = RoleLinked;
            continue;
        }
        if (staleLink) { ++guest.stats.staleLinks; ++census.stale; }
        if (p.linked) {
            p.linked = false; p.linkBlend = 0;
            p.blendTicks = ReleaseBlendTicks; p.blendLimit = ReleaseBlendLimit;
            reportFollow(ram, actor, slot, "release", separation(ram, actor, t->xyz), now);
        }
        // Detect a reaction the previous update's local hit produced on top of
        // the state written for it: keep it instead of cancelling it.
        if (!p.predicting && p.hasWritten && s[0] == ReactionPrimary && p.written[0] != ReactionPrimary &&
            t->state[0] != ReactionPrimary) {
            p.predicting = true; p.merged = false;
            p.predictUntil = now + uint64_t(windowMs * 1000.0);
            ++guest.stats.predictions;
        }
        p.active = true; p.id = t->id; p.family = t->family; p.target = *t;
        if (p.predicting) {
            if (!p.merged && sameAction(s, t->state)) {
                p.merged = true; p.mergedAction = {t->state[0], t->state[1]};
            }
            // Keep the local reaction until the owner has played the same action
            // and moved on (or never confirmed it within the window).
            const bool ownerMovedOn = p.merged &&
                (t->state[0] != p.mergedAction[0] || t->state[1] != p.mergedAction[1]);
            if (now < p.predictUntil && !ownerMovedOn) {
                p.written = {s[0], s[1], s[2], s[3]}; guest.role[slot] = RolePredicting; continue;
            }
            p.predicting = false; p.merged = false; p.blendTicks = 6;
            reportFollow(ram, actor, slot, "prediction-end", separation(ram, actor, t->xyz), now);
        }
        if (t->health <= 0 || get<int16_t>(ram, actor + Health) <= 0) {
            // Death and revival stay with the original reliable records
            // (42/46/50/51); only the pose keeps following the owner.
            p.written = {s[0], s[1], s[2], s[3]}; p.hasWritten = true;
            ++guest.stats.deadPose; ++census.dead; guest.role[slot] = RoleDead;
            continue;
        }
        if (p.entered && (p.enteredAction[0] != t->state[0] || p.enteredAction[1] != t->state[1]))
            p.entered = false;
        if (!sameAction(s, t->state) && !p.entered) {
            // New action: start it at its entry phase so the original handler
            // selects the matching motion and effects this very update.
            s[0] = t->state[0]; s[1] = t->state[1]; s[2] = 0; s[3] = 0;
            p.mismatchTicks = 0; p.entryReplays = 0;
            p.entered = true; p.enteredAction = {t->state[0], t->state[1]};
        } else if (!sameAction(s, t->state)) {
            // The local handler left an action it had already entered (an
            // ungated local decision). Never re-enter every update: restore the
            // owner's exact action, phase and timers instead.
            for (size_t k = 0; k < 4; ++k) s[k] = t->state[k];
            put<uint16_t>(ram, actor + TimerC, t->timerC);
            put<uint16_t>(ram, actor + TimerE, t->timerE);
            ++guest.stats.motionMismatches;
        } else {
            s[2] = t->state[2]; s[3] = t->state[3];
            put<uint16_t>(ram, actor + TimerC, t->timerC);
            put<uint16_t>(ram, actor + TimerE, t->timerE);
            if (sameMotion(ram, actor, t->motion)) {
                // File #2: one owner advance behind, since this update's class tick
                // advances it again (5A9060). Shown one step ahead, a puppet ended
                // its motions before the owner did and ran the phase change on its
                // own: the lioness left her turn for her stance still facing the old
                // way ("she slides, then snaps backward").
                if (p.lastMotion == t->motion) {
                    const float step = t->frame - p.lastFrame;
                    if (step > 0 && step < 8) p.frameStep = step;
                } else {
                    p.frameStep = 0;
                }
                p.lastMotion = t->motion; p.lastFrame = t->frame;
                writeFrames(ram, actor, IsFile2 ? std::max(0.0f, t->frame - p.frameStep) : t->frame);
                p.mismatchTicks = 0;
            } else {
                ++guest.stats.motionMismatches;
                // Apply the owner's motion directly instead of replaying the
                // action's entry phase (which can run local side effects). File #2
                // can only repeat a selector call (setMotionFile2).
                // File #2 applies it at once: a puppet's phase comes from the owner,
                // so its own handler does not pick the owner's next motion.
                if (++p.mismatchTicks >= (IsFile2 ? 1u : 2u) && motionCount < motionQueue.size() &&
                    (!IsFile2 || (t->motion & SelectorMotion)))
                    motionQueue[motionCount++] = slot;
            }
        }
        p.written = {s[0], s[1], s[2], s[3]}; p.hasWritten = true;
        ++guest.stats.puppets; ++census.puppets; guest.role[slot] = RolePuppet;
    }
    census.report(room, uint8_t(effective), targets.count, now);
    if (motionCount && context && guestRuntime && !motionSetterDisabled) {
        const auto sp = GPR_U32(context, 29);
        if (sp >= 0x100000 + StackBytes && sp <= RamBytes && !(sp & 15)) {
            Calls calls(ram, context, guestRuntime);
            for (unsigned i = 0; i < motionCount; ++i) {
                const unsigned slot = motionQueue[i];
                auto& p = guest.puppets[slot];
                bool usable = true;
                const bool callable = IsFile2
                    ? setMotionFile2(ram, calls, actorAt(g, slot), p.target.motion, p.target.frame, usable)
                    : setMotion(ram, calls, actorAt(g, slot), p.target.motion, p.target.frame);
                if (!callable) {
                    motionSetterDisabled = true;
                    std::fprintf(stderr, "[ENEMY-SYNC] direct motion setter unavailable; puppets keep local motions\n");
                    break;
                }
                if (!usable) continue;
                p.mismatchTicks = 0;
                ++guest.stats.motionSets;
            }
        }
    }
    // Snapshot what this update starts from, for the same-update revert.
    for (unsigned slot = 0; slot < g.enemyCount; ++slot) {
        auto& p = guest.puppets[slot];
        p.guarded = false;
        const auto actor = actorAt(g, slot);
        if (!p.active || p.predicting || p.linked || !p.hasWritten || p.target.health <= 0 ||
            get<int16_t>(ram, actor + Health) <= 0 || ram[actor + StateBytes] != p.written[0] ||
            ram[actor + StateBytes + 1] != p.written[1]) continue;
        std::memcpy(p.anim.data(), ram + actor + AnimBlock, AnimBytes);
        p.motion = get<uint16_t>(ram, actor + CurrentMotion);
        p.call = guest.motionCalls[slot];
        p.guarded = true;
    }
    poseUnintegrated(ram, g);
    state.enemyStats(guest.stats);
}

void enemyIntegrate(uint8_t* ram, uint32_t actor, bool file2) {
    if (file2 != IsFile2) return;
    unsigned slot;
    if (!slotOf(Game, actor, slot)) return;
    auto& p = guest.puppets[slot];
    if (!p.active || p.predicting) return;
    if (p.guarded) {
        // This update's class tick ran with the owner's action. If the local
        // handler left it (its own completion or decision, a frame or more ahead
        // of the owner's stream), undo that here, before the frame is drawn:
        // action, timers and the animation tracks as they were at the update
        // start. A local hit reaction (primary 3) is left to the prediction path.
        uint8_t* s = ram + actor + StateBytes;
        if ((s[0] != p.written[0] || s[1] != p.written[1]) &&
            !(s[0] == ReactionPrimary && p.written[0] != ReactionPrimary) && get<int16_t>(ram, actor + Health) > 0) {
            for (size_t k = 0; k < 4; ++k) s[k] = p.written[k];
            put<uint16_t>(ram, actor + TimerC, p.target.timerC);
            put<uint16_t>(ram, actor + TimerE, p.target.timerE);
            // File #2: the tracks only when the departure changed the motion. A
            // decision that only picked a new action (the lioness's 6F13C0 draws
            // 7.0 / 2.x from a table and still advances the walk through 5A9060)
            // keeps this update's advance; restoring it as well 30 times a second
            // froze her frame and motion blend while she walked toward the player.
            if (!IsFile2 || motionTouched(ram, actor, slot, p)) {
                std::memcpy(ram + actor + AnimBlock, p.anim.data(), AnimBytes);
                put<uint16_t>(ram, actor + CurrentMotion, p.motion);
                guest.motionCalls[slot] = p.call;
            }
            ++guest.stats.localReverts;
        }
        p.guarded = false;
    }
    if (p.linked) {
        // The paired alignment already placed the actor this update; slide into
        // it from the last shown position at a bounded speed (LinkSlidePerUpdate).
        std::array<float, 3> aligned{};
        float distance = 0;
        for (size_t k = 0; k < 3; ++k) {
            aligned[k] = get<float>(ram, actor + Position + uint32_t(k * 4));
            if (p.hasLastPos) distance += (aligned[k] - p.lastPos[k]) * (aligned[k] - p.lastPos[k]);
        }
        if (p.linkStart) {
            p.linkStart = false;
            const float gap = std::sqrt(distance);
            p.linkBlend = std::clamp(unsigned(std::ceil(gap / LinkSlidePerUpdate)), LinkSlideMin, LinkSlideMax);
            if (gap > JumpUnits) {
                static unsigned lines = 0;
                if (verboseLogs() && lines++ < 300)
                    std::fprintf(stderr, "[ENEMY-SYNC] t_us=%llu grab slide slot=%u gap=%.0f over %u updates\n",
                                 (unsigned long long)nowUs(), slot, gap, p.linkBlend);
            }
        }
        if (p.linkBlend && p.hasLastPos && distance <= LinkSnapLimit * LinkSnapLimit) {
            const float t = 1.0f / float(p.linkBlend);
            for (size_t k = 0; k < 3; ++k) {
                aligned[k] = p.lastPos[k] + (aligned[k] - p.lastPos[k]) * t;
                put<float>(ram, actor + Position + uint32_t(k * 4), aligned[k]);
            }
        }
        if (p.linkBlend) --p.linkBlend;
        p.lastPos = aligned; p.hasLastPos = true;
        return;
    }
    const auto xyz = nextPosition(ram, actor, p);
    writePose(ram, actor, xyz, p.target);
    p.lastPos = xyz; p.hasLastPos = true;
    // The original integrator rebuilds the matrix from the angles, adds these
    // (now zero) displacements and commits the translation.
    for (uint32_t k = 0; k < 6; ++k) put<float>(ram, actor + Displacement + k * 4, 0.0f);
}

void enemyIntegrated(const uint8_t* ram, uint32_t actor, bool file2) {
    if (file2 != IsFile2 || !guest.authority) return;
    unsigned slot;
    if (!slotOf(Game, actor, slot) || !replicated(ram, actor, guest.room)) return;
    // Refresh this enemy as soon as this update moved it, so the stream carries
    // the current update instead of the previous one (up to 33 ms sooner).
    const uint8_t id = ram[actor + Spawn];
    for (size_t i = 0; i < guest.ownerFrame.count; ++i) {
        auto& e = guest.ownerFrame.enemies[i];
        if (e.id != id || e.family != ram[actor + Family]) continue;
        capture(ram, actor, e);
        runtime().enemyLocal(&guest.ownerFrame, nowUs());
        return;
    }
}

void enemyUpdateEnd(uint8_t* ram, bool file2) {
    if (file2 != IsFile2) return;
    // Runs only when the original loop returns normally; keep the class tick's
    // pose changes from overriding puppets that skip the integrator.
    poseUnintegrated(ram, Game);
    runtime().enemyStats(guest.stats);
}

bool enemyRoomOwnerOverride(const uint8_t* ram, uint32_t room, int32_t& owner, bool file2) {
    if (file2 != IsFile2 || !ram || guest.takeoverRoom == 0xffff || room != guest.takeoverRoom) return false;
    owner = ram[Game.local];
    return true;
}

bool enemySuppressPublish(const uint8_t* ram, uint32_t actor, bool file2) {
    if (file2 != IsFile2 || !ram) return false;
    unsigned slot;
    if (!slotOf(Game, actor, slot) || !guest.puppets[slot].active) return false;
    // A yielding machine whose own owner table still names it would publish the
    // puppet's (owner-derived, delayed) pose back to the owner. Drop those pure
    // pose/action records; health, death and room records still go out.
    if (!kinematic(ram[PublishScratch])) return false;
    ++guest.stats.suppressed;
    return true;
}

EnemyMotionCall::EnemyMotionCall(const uint8_t* ram, uint32_t actor, unsigned setter, uint32_t selector, float blend,
                                 bool file2) {
    unsigned slot;
    if (!IsFile2 || file2 != IsFile2 || !ram || setter >= MotionSetters.size() || !slotOf(Game, actor, slot)) return;
    ram_ = ram; actor_ = actor; slot_ = slot; setter_ = setter; selector_ = selector & 0xffff;
    blend_ = uint8_t(std::clamp(std::lround(std::isfinite(blend) ? blend : 0.0f), 0l, long(BlendBits)));
    // A locked track 0 keeps its motion (the setters skip it), so the call does
    // not describe what it plays.
    locked_ = ram[actor + TrackLocked] != 0;
}
void EnemyMotionCall::finish(bool returnedNormally) {
    if (!ram_) return;
    auto& c = guest.motionCalls[slot_];
    c = {};
    const uint8_t family = ram_[actor_ + Family];
    if (!returnedNormally || locked_ || get<uint32_t>(ram_, MotionTables + 4 * family) == 0) return;
    c.valid = true; c.setter = uint8_t(setter_); c.family = family; c.blend = blend_;
    c.selector = uint16_t(selector_); c.key = get<uint16_t>(ram_, actor_ + MotionKey);
}

EnemyReceiveGuard::EnemyReceiveGuard(uint8_t* ram, uint32_t packet, bool file2) {
    if (file2 != IsFile2 || !ram || packet < 0x100000 || packet > RamBytes - 4) return;
    const uint8_t opcode = ram[packet], id = ram[packet + 3];
    if (roomTransfer(opcode)) return;
    for (unsigned slot = 0; slot < Game.enemyCount; ++slot) {
        const auto& p = guest.puppets[slot];
        const auto actor = actorAt(Game, slot);
        if (ram[actor + Active] == 0 || ram[actor + Spawn] != id) continue;
        if (p.active && p.id == id) {
            protectState_ = false;
        } else if (guest.authority && guest.room != 0xffff && replicated(ram, actor, guest.room)) {
            // This machine simulates the enemy: another machine's record must not
            // move it. Pose/action-only records are undone completely; others
            // keep their health/status effects but not their position.
            protectState_ = kinematic(opcode);
            owner_ = true;
        } else {
            continue;
        }
        ram_ = ram; actor_ = actor; room_ = get<uint16_t>(ram, actor + ActorRoom);
        std::memcpy(position_.data(), ram + actor + Position, position_.size());
        std::memcpy(angles_.data(), ram + actor + Angles, angles_.size());
        std::memcpy(state_.data(), ram + actor + StateBytes, state_.size());
        return;
    }
}
void EnemyReceiveGuard::finish(bool returnedNormally) {
    if (!ram_ || !returnedNormally) return;
    // A room transfer belongs to the original receiver; keep its pose.
    if (get<uint16_t>(ram_, actor_ + ActorRoom) != room_ || ram_[actor_ + Active] == 0) return;
    bool changed = false;
    if (std::memcmp(position_.data(), ram_ + actor_ + Position, position_.size()) ||
        std::memcmp(angles_.data(), ram_ + actor_ + Angles, angles_.size())) {
        std::memcpy(ram_ + actor_ + Position, position_.data(), position_.size());
        std::memcpy(ram_ + actor_ + Angles, angles_.data(), angles_.size());
        changed = true;
    }
    if (protectState_ && std::memcmp(state_.data(), ram_ + actor_ + StateBytes, state_.size())) {
        std::memcpy(ram_ + actor_ + StateBytes, state_.data(), state_.size());
        changed = true;
    }
    if (changed) ++(owner_ ? guest.stats.protectedRecords : guest.stats.receiverRestores);
}
} // namespace reo_network::native
