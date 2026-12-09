// File #2 native network host integration. Address/call-site evidence is recorded
// in docs/FILE2_PORT.md; original account authentication remains server-controlled.
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "reo_hw_bridge.h"
#include "../../network/native/ee_count_clock.h"
#include "../../network/native/automatic_account.h"
#include "../../network/native/game_netcode.h"
#include "../../network/native/enemy_sync.h"
#include "reo_model_guard.h"
#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <atomic>
void o3_00598B20_0x598b20(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005A53A0_0x5a53a0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_0060D3E0_0x60d3e0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_0060D3F0_0x60d3f0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_0060E0E0_0x60e0e0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_00613B60_0x613b60(uint8_t*, R5900Context*, PS2Runtime*);
void o3_00619390_0x619390(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0016F598_0x16f598(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001F4110_0x1f4110(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001B3C30_0x1b3c30(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001B63C0_0x1b63c0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001F2BB0_0x1f2bb0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_00689F70_0x689f70(uint8_t*, R5900Context*, PS2Runtime*);
void o2_006AF6A0_0x6af6a0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0013B440_0x13b440(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001F24D0_0x1f24d0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001D4880_0x1d4880(uint8_t*, R5900Context*, PS2Runtime*);
void o9_00810710_0x810710(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0060FEC0_0x60fec0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0068A540_0x68a540(uint8_t*, R5900Context*, PS2Runtime*);
void o2_006E94F0_0x6e94f0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_00682E80_0x682e80(uint8_t*, R5900Context*, PS2Runtime*);
void o2_007545C0_0x7545c0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_00754DD0_0x754dd0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_005C7280_0x5c7280(uint8_t*, R5900Context*, PS2Runtime*);
void o2_005C7390_0x5c7390(uint8_t*, R5900Context*, PS2Runtime*);
void o2_00662310_0x662310(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0013B880_0x13b880(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0060CB30_0x60cb30(uint8_t*, R5900Context*, PS2Runtime*);
namespace reo_fast_room_load { void install(PS2Runtime& runtime); } // reo_fast_room_load.cpp
namespace reo_boot_skip { void install(PS2Runtime& runtime); } // reo_boot_skip.cpp
namespace reo_fast_memcard { void install(PS2Runtime& runtime); } // reo_fast_memcard.cpp
namespace reo_fast_network { void install(PS2Runtime& runtime); } // reo_fast_network.cpp
namespace reo_online_character_select { void install(PS2Runtime& runtime); } // reo_online_character_select_file2.cpp
namespace reo_file2_network {
namespace {
// Item/door claims, as File #1 (reo_missing_entries.cpp): online, picking up an
// item waits for the host's answer, and both legs sat in the outgoing queue until
// the 0.2667 s partition (1F24D0, constant 268A18) and then the class-4 batch
// (1F2BB0, accumulator 367D58, interval 2412A0). Enhanced mode partitions every
// 0.09 s, and the next three network ticks after a claim leg partition and send
// at once. File #2 addresses: request through 13B440 with a2=1 (same as 1AFDD0),
// host reply 810710 in overlay id 10 (File #1 8106D0), online byte 30097B.
unsigned urgentPumps = 0, urgentPartitions = 0;
void claimTrace(const char* what, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    static unsigned lines = 0;
    if (lines >= 1200 || !reo_network::native::verboseLogs()) return;
    ++lines;
    std::fprintf(stderr, "[ITEM-CLAIM] t_us=%llu %s %08x %08x %08x %08x\n",
                 (unsigned long long)reo_network::native::nowUs(), what, a, b, c, d);
}
bool claimOnline(const uint8_t* rdram) { return rdram[0x30097B] == 1 || rdram[0x30097B] == 2; }
constexpr uint32_t BatchAccumulator = 0x367D58, BatchInterval = 0x2412A0;
void nativeClaimReply(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    claimTrace("host-reply", GPR_U32(ctx,4), GPR_U32(ctx,5), GPR_U32(ctx,6), GPR_U32(ctx,7));
    urgentPumps = 3; urgentPartitions = 3;
    o9_00810710_0x810710(rdram, ctx, runtime);
}
void nativeSendPartition(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (urgentPartitions) {
        --urgentPartitions;
        WRITE32(reo_network::native::File2PartitionElapsed, READ32(reo_network::native::File2Partition));
        claimTrace("partition (remaining)", urgentPartitions, 0, 0, 0);
    }
    sub_001F24D0_0x1f24d0(rdram, ctx, runtime);
}
// Cutscene skip votes (File #1: reo_missing_entries.cpp). While votes are cast,
// "1/3 players voted to skip" is shown through the game's own text queue (1402D0,
// the same routine and record layout as File #1 1B48E0: it returns the alpha cell,
// record = cell - A: +0 active, +6 lifetime, +C text).
//  - In-engine cutscenes: 60CB30 (File #1 5EE260) ticks the cutscene through the
//    controller at *7A5238 (+1 substate, +8 frame, +10 end, halved by 30094C), and
//    60FEC0 (File #1 5F1A00, sender slot, packet) accepts a vote. Unlike File #1's
//    single mask 4BAE0E, File #2 keeps a vote byte per cutscene (7A5290 + index of
//    the cutscene named by the packet), so a vote counts as accepted when that
//    area changed. The window is 5EFC40's (60E2B0's) test: substate 3, frame >= 32
//    and >= 32 before the end.
//  - Scenario openings: 61EA30 (File #1 603C20, state block 4DB390) clears the
//    vote bytes 4DB45E/F, sets 30097C and starts the movie (396E90); Start sends
//    group-6 notices of type 1 or 2 (6B2860) whose receiver 6B28B0 sets bit
//    (1 << slot) in 4DB45E (type 1) or 4DB45F (type 2). While a movie plays
//    (30097C set by 61EA30, or 300955 set by the movie player 396770; both cleared
//    by 396FE0), the bits set since it started count. File #1 also required its
//    transition flag; File #2's copy (4DB3B8) is not relied on: the first File #2
//    test showed no vote at all with it.
// Players: participants 4DB3F2, otherwise the roster count 4DB460.
// With verboseLogs every change of the related bytes is logged as a monitor line.
constexpr uint32_t GuestReturn = 0x01ff0ff0, TextCreate = 0x1402D0;
constexpr uint32_t CutsceneControllerPointer = 0x7A5238, CutsceneVotes = 0x7A5290, CutsceneVotesBytes = 0x100;
constexpr uint32_t OpeningVotes = 0x4DB45E, Participants = 0x4DB3F2, Roster = 0x4DB460;
constexpr uint32_t MovieActive = 0x300955, MovieStarted = 0x30097C, Transition = 0x4DB3B8, Halved = 0x30094C;
constexpr uint32_t OpeningState = 0x4DB391, PadHeld = 0x300880;
unsigned skipVoters = 0;
uint32_t skipRecord = 0;          // our text record, 0 when none
std::string skipText;
// Skip-vote diagnostics (verboseLogs only, at most 600 lines a session).
void skipTrace(const char* format, ...) {
    static unsigned lines = 0;
    if (lines >= 600 || !reo_network::native::verboseLogs()) return;
    ++lines;
    char text[320];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    std::fprintf(stderr, "[SKIP-VOTE] t_us=%llu %s\n", (unsigned long long)reo_network::native::nowUs(), text);
}
void aimTrace(const char* what, unsigned a, unsigned b) {
    static unsigned lines = 0;
    if (lines >= 200 || !reo_network::native::verboseLogs()) return;
    ++lines;
    std::fprintf(stderr, "[AIM] t_us=%llu %s %x %x\n", (unsigned long long)reo_network::native::nowUs(), what, a, b);
}
uint16_t guestHalf(const uint8_t* rdram, uint32_t at) { uint16_t v; std::memcpy(&v, rdram + at, 2); return v; }
uint32_t guestWord(const uint8_t* rdram, uint32_t at) { uint32_t v; std::memcpy(&v, rdram + at, 4); return v; }
void guestSetHalf(uint8_t* rdram, uint32_t at, uint16_t v) { std::memcpy(rdram + at, &v, 2); }
// The game's text queue from a hook; the interrupted context and the guest stack
// window it used are restored afterwards.
uint32_t createText(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, int x, int y, int lifetime,
                    int size, const std::string& text) {
    const uint32_t sp = GPR_U32(ctx, 29);
    constexpr uint32_t Window = 4096;
    if (sp < 0x100000u + Window || sp > 0x2000000u || (sp & 15) || !runtime->hasFunction(TextCreate)) return 0;
    const uint32_t bottom = sp - Window, textAt = bottom + 64;
    std::vector<uint8_t> stack(rdram + bottom, rdram + bottom + Window);
    const R5900Context saved = *ctx;
    const size_t length = std::min<size_t>(text.size(), 127);
    std::memcpy(rdram + textAt, text.data(), length);
    rdram[textAt + length] = 0;
    SET_GPR_U32(ctx, 29, sp - 512); SET_GPR_U32(ctx, 31, GuestReturn);
    SET_GPR_U32(ctx, 4, uint32_t(x)); SET_GPR_U32(ctx, 5, uint32_t(y));
    SET_GPR_U32(ctx, 6, uint32_t(lifetime)); SET_GPR_U32(ctx, 7, uint32_t(size));
    SET_GPR_U32(ctx, 8, textAt); SET_GPR_U32(ctx, 9, 0x80);
    ctx->pc = TextCreate;
    runtime->lookupFunction(TextCreate)(rdram, ctx, runtime);
    const uint32_t alpha = ctx->pc == GuestReturn ? GPR_U32(ctx, 2) : 0;
    std::memcpy(rdram + bottom, stack.data(), Window);
    *ctx = saved;
    return alpha >= 0x100000u + 0xA && alpha < 0x2000000u ? alpha - 0xA : 0;
}
bool skipRecordOurs(const uint8_t* rdram) {
    if (!skipRecord || guestHalf(rdram, skipRecord) == 0) return false;
    const char* text = reinterpret_cast<const char*>(rdram + skipRecord + 0xC);
    return std::strncmp(text, skipText.c_str(), 127) == 0;
}
void hideSkipVotes(uint8_t* rdram) {
    if (skipRecordOurs(rdram)) guestSetHalf(rdram, skipRecord, 0);
    skipRecord = 0; skipText.clear();
}
void displayVotes(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, unsigned voters) {
    unsigned votes = 0;
    for (unsigned slot = 0; slot < 4; ++slot) votes += (voters >> slot) & 1u;
    unsigned players = rdram[Participants];
    if (players < 1 || players > 4) players = std::min<unsigned>(std::max<unsigned>(guestWord(rdram, Roster), 1u), 4u);
    if (votes > players) players = votes;
    const std::string text = std::to_string(votes) + "/" + std::to_string(players) + " players voted to skip";
    constexpr int Margin = 16;
    const int size = std::clamp(2 * ((640 - 2 * Margin) / std::max<int>(1, int(text.size()))), 10, 20);
    if (skipRecordOurs(rdram) && text == skipText) {
        guestSetHalf(rdram, skipRecord + 6, 30);
        return;
    }
    if (skipRecordOurs(rdram)) guestSetHalf(rdram, skipRecord, 0);
    skipText = text;
    skipRecord = createText(rdram, ctx, runtime, Margin, Margin, 30, size, text);
    skipTrace("text %s votes=%u players=%u record=%08x", skipRecord ? "created" : "refused", votes, players, skipRecord);
}
uint32_t cutsceneController(const uint8_t* rdram) {
    const uint32_t at = guestWord(rdram, CutsceneControllerPointer);
    return at >= 0x100000u && at < 0x2000000u - 0x40u ? at : 0;
}
void nativeSkipVote(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t sender = GPR_U32(ctx, 4) & 0xff, returnPc = GPR_U32(ctx, 31);
    std::array<uint8_t, CutsceneVotesBytes> before{};
    std::memcpy(before.data(), rdram + CutsceneVotes, before.size());
    o2_0060FEC0_0x60fec0(rdram, ctx, runtime);
    if (ctx->pc != returnPc) {
        skipTrace("vote slot=%u: 60FEC0 left through %08x, not %08x", sender, ctx->pc, returnPc);
        return;
    }
    const bool accepted = sender < 4 && std::memcmp(before.data(), rdram + CutsceneVotes, before.size()) != 0;
    if (accepted) skipVoters |= 1u << sender;
    // A held Start repeats the request every frame: log each new outcome once.
    static uint32_t lastOutcome = ~0u;
    const uint32_t outcome = sender << 1 | (accepted ? 1u : 0u);
    if (outcome == lastOutcome) return;
    lastOutcome = outcome;
    skipTrace("vote slot=%u %s online=%u voters=%x", sender, accepted ? "accepted" : "unchanged",
              claimOnline(rdram) ? 1u : 0u, skipVoters);
}
void nativeCutsceneTick(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t returnPc = GPR_U32(ctx, 31);
    o2_0060CB30_0x60cb30(rdram, ctx, runtime);
    if (ctx->pc != returnPc) return;
    const uint32_t controller = cutsceneController(rdram);
    bool window = false;
    if (controller) {
        const bool halved = rdram[Halved] != 0;
        const unsigned rawFrame = guestHalf(rdram, controller + 8), rawEnd = guestHalf(rdram, controller + 0x10);
        const unsigned frame = halved ? rawFrame >> 1 : rawFrame, end = halved ? rawEnd >> 1 : rawEnd;
        window = int8_t(rdram[controller + 1]) == 3 && frame >= 0x20 && int(end) - int(frame) >= 0x20;
        static bool wasWindow = false;
        if (window != wasWindow)
            skipTrace("cutscene window %s controller=%08x frame=%u end=%u halved=%u online=%u voters=%x",
                      window ? "open" : "closed", controller, frame, end, halved ? 1u : 0u,
                      claimOnline(rdram) ? 1u : 0u, skipVoters);
        wasWindow = window;
    }
    if (!window || !claimOnline(rdram)) {
        skipVoters = 0;
        if (skipRecord) hideSkipVotes(rdram);
        return;
    }
    if (skipVoters) displayVotes(rdram, ctx, runtime, skipVoters);
}
// Once per network tick (1F2BB0 runs every frame online): the opening movie votes.
void skipMonitor(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    static bool movie = false;
    static std::array<uint8_t, 2> baseline{};
    static uint8_t shown = 0;
    const bool online = claimOnline(rdram);
    const uint32_t controller = cutsceneController(rdram);
    if (online) {
        static std::array<uint8_t, 9> seen{};
        static bool primed = false;
        const std::array<uint8_t, 9> now{rdram[OpeningVotes], rdram[OpeningVotes + 1], rdram[MovieActive],
            rdram[MovieStarted], rdram[Transition], rdram[OpeningState], rdram[Participants],
            uint8_t((guestHalf(rdram, PadHeld) & 0x8000u) ? 1 : 0), controller ? rdram[controller + 1] : uint8_t(0xFF)};
        if (!primed || now != seen)
            skipTrace("monitor votes=%02x/%02x movie=%u/%u transition=%u opening-state=%u participants=%u start=%u "
                      "cutscene=%d", now[0], now[1], now[2], now[3], now[4], now[5], now[6], now[7], int(int8_t(now[8])));
        seen = now; primed = true;
    }
    // Wild Things opens with two movies: the first collects type-1 votes (4DB45E),
    // the second type-2 votes (4DB45F) while the first byte still holds the first
    // movie's votes. Each byte keeps its own baseline, so bits already set when a
    // movie starts are not votes for it.
    const bool opening = online && (rdram[MovieActive] || rdram[MovieStarted]);
    if (opening && !movie) baseline = {rdram[OpeningVotes], rdram[OpeningVotes + 1]};
    movie = opening;
    const uint8_t voters = opening ? uint8_t(((rdram[OpeningVotes] & ~baseline[0]) |
                                              (rdram[OpeningVotes + 1] & ~baseline[1])) & 0x0F) : 0;
    if (voters != shown) {
        skipTrace("opening movie votes %02x (baseline %02x/%02x)", voters, baseline[0], baseline[1]);
        shown = voters;
    }
    if (voters) displayVotes(rdram, ctx, runtime, voters);
    else if (skipRecord) {
        if (!controller || !rdram[controller + 1]) hideSkipVotes(rdram);   // not while a cutscene shows its own
    }
}
void nativeReliableSend(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    skipMonitor(rdram, ctx, runtime);
    reo_network::native::capture(rdram,reo_network::native::File2);
    const bool enhanced=reo_network::native::runtime().enhanced(reo_network::native::nowUs());
    reo_network::native::cadence(rdram,reo_network::native::File2,enhanced);
    {
        static int reported=-1;
        reo_network::native::partitionCadence(rdram,enhanced,reo_network::native::File2Partition);
        const int fast=READ32(reo_network::native::File2Partition)==0x3db851ecu;
        if(fast!=reported) {
            std::fprintf(stderr,"[COOP-RATE] File #2 send partition: %s\n",fast ? "267 -> 90 ms" : "original 267 ms");
            reported=fast;
        }
    }
    reo_network::native::worldPump(rdram,ctx,runtime,true);
    const bool urgent = urgentPumps != 0;
    const uint32_t returnPc = GPR_U32(ctx,31);
    if (urgent) {
        --urgentPumps;
        WRITE32(BatchAccumulator, READ32(BatchInterval));
    }
    sub_001F2BB0_0x1f2bb0(rdram,ctx,runtime);
    if (urgent && ctx->pc == returnPc) claimTrace("batch-flush (result)", GPR_U32(ctx,2), urgentPumps, 0, 0);
}
// Remote aiming (File #1: reo_missing_entries.cpp). File #2's state-record filter
// 68A540 (File #1 6651F0, called by 691A90 with the action/substate saved before
// the handlers, 7A6870/7A6868) already sends lowering (2.7), and its fire/reload
// motion steps already return a remote player to the aim loop (69F760 at 69FA18
// sets 2.1 for both branches). Only raising the weapon (2.0/2.1 entered from
// another action) is still dropped, so the other screens saw nothing until the
// first shot. That one transition is now sent too.
void nativeStateSendFilter(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t actor = GPR_U32(ctx, 4), returnPc = GPR_U32(ctx, 31);
    const uint8_t oldAction = uint8_t(GPR_U32(ctx, 5));
    o2_0068A540_0x68a540(rdram, ctx, runtime);   // 1 = do not send
    const auto& g = reo_network::native::File2;
    const uint8_t local = rdram[g.local];
    if (ctx->pc != returnPc || GPR_U32(ctx, 2) == 0 || !claimOnline(rdram) || local >= 4 ||
        actor != g.actors + g.stride * local || rdram[actor + 2]) return;
    if (rdram[actor + 8] != 2 || oldAction == 2) return;
    SET_GPR_U32(ctx, 2, 0);
    aimTrace("raise sent (old action, substate)", oldAction, rdram[actor + 9]);
}
// Owner-authoritative enemy replication (network/native/enemy_sync.h; File #1:
// reo_missing_entries.cpp). 6E94F0 walks the scenario actor list once per update
// (node+14 class tick, then 682E80 displacement integration); 754DD0 decodes
// inbound group-8 enemy records, 7545C0 publishes one; 13B880 is the room owner.
void nativeEnemyUpdate(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const uint32_t returnPc=GPR_U32(ctx,31);
    reo_network::native::enemyUpdateBegin(rdram,ctx,runtime,true);
    o2_006E94F0_0x6e94f0(rdram,ctx,runtime);
    if(ctx->pc==returnPc) reo_network::native::enemyUpdateEnd(rdram,true);
}
void nativeEnemyIntegrate(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const uint32_t actor=GPR_U32(ctx,4), returnPc=GPR_U32(ctx,31);
    reo_network::native::enemyIntegrate(rdram,actor,true);
    o2_00682E80_0x682e80(rdram,ctx,runtime);
    if(ctx->pc==returnPc) reo_network::native::enemyIntegrated(rdram,actor,true);
}
void nativeRoomOwner(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    int32_t owner;
    if(reo_network::native::enemyRoomOwnerOverride(rdram,GPR_U32(ctx,4),owner,true)) {
        SET_GPR_S32(ctx,2,owner);
        ctx->pc=GPR_U32(ctx,31);
        return;
    }
    sub_0013B880_0x13b880(rdram,ctx,runtime);
}
void nativeEnemyPublish(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    if(reo_network::native::enemySuppressPublish(rdram,GPR_U32(ctx,4),true)) {
        SET_GPR_U32(ctx,2,0);
        ctx->pc=GPR_U32(ctx,31);
        return;
    }
    o2_007545C0_0x7545c0(rdram,ctx,runtime);
}
void nativeEnemyReceive(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const uint32_t returnPc=GPR_U32(ctx,31);
    reo_network::native::EnemyReceiveGuard guard(rdram,GPR_U32(ctx,5),true);
    o2_00754DD0_0x754dd0(rdram,ctx,runtime);
    guard.finish(ctx->pc==returnPc);
}
// Selector motion setters (enemy_sync.h EnemyMotionCall): 5C7280 and 5C7390 take
// (actor, selector, f12 start, f13 blend), 662310 (actor, selector, a2 blend, f12).
template<unsigned Setter, void (*Original)(uint8_t*, R5900Context*, PS2Runtime*)>
void nativeMotionSetter(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const uint32_t returnPc=GPR_U32(ctx,31);
    const float blend=Setter==2 ? float(int32_t(GPR_U32(ctx,6))) : ctx->f[13];
    reo_network::native::EnemyMotionCall call(rdram,GPR_U32(ctx,4),Setter,GPR_U32(ctx,5),blend,true);
    Original(rdram,ctx,runtime);
    call.finish(ctx->pc==returnPc);
}
void nativeMotionCorrection(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    reo_network::native::correction(rdram,reo_network::native::File2,GPR_U32(ctx,4));
    o2_00689F70_0x689f70(rdram,ctx,runtime);
}
void nativeMotionReceive(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    reo_network::native::MotionRecord record(rdram,reo_network::native::File2,GPR_U32(ctx,4),GPR_U32(ctx,5));
    o2_006AF6A0_0x6af6a0(rdram,ctx,runtime);
}
void nativeEventSend(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    if(GPR_U32(ctx,6)==1 && claimOnline(rdram)) {
        // a2=1: authority-bound claim/release or the host's row update. Send it at
        // the next pumps.
        const uint32_t record=GPR_U32(ctx,5);
        uint32_t head=0, tail=0;
        if(record>=0x100000u && record<=0x2000000u-8) { head=READ32(record); tail=READ32(record+4); }
        claimTrace("request (group, record bytes 0-3, 4-7)", GPR_U32(ctx,4), head, tail, GPR_U32(ctx,7));
        urgentPumps=3; urgentPartitions=3;
    }
    reo_network::native::worldObserve(rdram,true,GPR_U32(ctx,4),GPR_U32(ctx,5));
    const auto mode=reo_network::native::reliableRefresh && GPR_U32(ctx,4)==8 ? 4u :
        reo_network::native::eventReliability(rdram,reo_network::native::File2,GPR_U32(ctx,4),GPR_U32(ctx,5),GPR_U32(ctx,7));
    if(mode!=GPR_U32(ctx,7)) SET_GPR_U32(ctx,7,mode);
    sub_0013B440_0x13b440(rdram,ctx,runtime);
}
void originalEntry1B6418(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    // SLUS_209.84 has a separate entry at 1B6418, absorbed into the mapped
    // 1B63C0 range. Execute its original prologue and call, then enter the
    // generated body's existing 1B642C continuation (including both tail calls).
    // Original words: 27BDFFF0 FFB00000 FFBF0008 0C06CF0C 0080802D.
    ctx->pc = 0x1B6418;
    SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 0xFFFFFFF0u));
    ctx->pc = 0x1B641C;
    WRITE64(GPR_U32(ctx, 29), GPR_U64(ctx, 16));
    ctx->pc = 0x1B6420;
    WRITE64(ADD32(GPR_U32(ctx, 29), 8), GPR_U64(ctx, 31));
    SET_GPR_U32(ctx, 31, 0x1B642C);
    ctx->pc = 0x1B6428;
    ctx->in_delay_slot = true;
    ctx->branch_pc = 0x1B6424;
    SET_GPR_U64(ctx, 16, GPR_U64(ctx, 4) + GPR_U64(ctx, 0));
    ctx->in_delay_slot = false;
    ctx->pc = 0x1B3C30;
    auto callee = runtime->lookupFunction(0x1B3C30);
    (callee ? callee : sub_001B3C30_0x1b3c30)(rdram, ctx, runtime);
    if (ctx->pc == 0x1B3C30) ctx->pc = 0x1B642C;
    if (ctx->pc != 0x1B642C) return;
    sub_001B63C0_0x1b63c0(rdram, ctx, runtime);
}

void nativeNetworkDisplay(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    namespace account = reo_network::automatic_account;
    const unsigned step = READ8(0x6E9490);
    static unsigned previousStep = ~0u;
    // This callback belongs only to the verified netwk overlay. It runs after
    // Network is selected, including the fresh-card NET-file creation prompt.
    if (account::enabled() && (!account::armed.load() ||
        (step == 2 && previousStep != 2 && account::completed.load())))
        account::arm();
    previousStep = step;
    o3_0060E0E0_0x60e0e0(rdram, ctx, runtime);
}

void nativeNetworkCount(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const char* host = std::getenv("REO_COOP_HOST");
    const char* mode = std::getenv("REO_COOP_PLATFORM_AUTH");
    if (host && *host && mode && std::strcmp(mode, "native") == 0) {
        // This SDK hardware getter otherwise reads a never-advanced context field.
        // Keep original gettimeofday conversion, send delays and timeout logic.
        static const reo_network::EeCountClock clock;
        ctx->cop0_count = clock.read();
    }
    sub_0016F598_0x16f598(rdram, ctx, runtime);
}

void nativeNetworkSeconds(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const char* host = std::getenv("REO_COOP_HOST");
    const char* mode = std::getenv("REO_COOP_PLATFORM_AUTH");
    if (!host || !*host || !mode || std::strcmp(mode, "native") != 0) {
        sub_001F4110_0x1f4110(rdram, ctx, runtime);
        return;
    }
    // Original 1F4110 accumulates GetSystemTime ticks through 11E7F0/11F080.
    // Its MMIO-backed tick stayed 0x01000000 on both native clients, keeping
    // elapsed seconds at zero and preventing the scenario packet queue draining.
    static reo_network::ElapsedSecondsClock clock;
    const bool reset = READ8(0x36DD70) == 0;
    const uint32_t previousBits = READ32(0x36DD78);
    float previous;
    std::memcpy(&previous, &previousBits, sizeof(previous));
    if (reset) {
        // Preserve the original initialized flag and previous-tick snapshot.
        sub_001F4110_0x1f4110(rdram, ctx, runtime);
        std::fprintf(stderr, "[COOP-CLOCK] File #2 SDK elapsed seconds use monotonic host time\n");
    }
    ctx->f[0] = clock.read(reset, previous);
    uint32_t secondsBits;
    std::memcpy(&secondsBits, &ctx->f[0], sizeof(secondsBits));
    WRITE32(0x36DD78, secondsBits);
    ctx->pc = GPR_U32(ctx, 31);
}

bool validAccountUsername(const char* value) {
    if (!value)
        return false;
    size_t length = 0;
    bool underscore = true;
    for (; value[length] && length <= 10; ++length) {
        const unsigned char c = value[length];
        if (c == '_') {
            if (underscore)
                return false;
            underscore = true;
        } else {
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
                return false;
            underscore = false;
        }
    }
    return length >= 4 && length <= 10 && !underscore;
}

bool runAccountHelper(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, uint32_t entry,
                      uint32_t argument) {
    const uint32_t returnPc = GPR_U32(ctx, 31);
    SET_GPR_U32(ctx, 4, argument);
    ctx->pc = entry;
    for (unsigned steps = 0; steps < 4096 && !runtime->isStopRequested(); ++steps) {
        auto function = runtime->lookupFunction(ctx->pc);
        if (!function)
            break;
        function(rdram, ctx, runtime);
        if (ctx->pc == returnPc)
            return true;
    }
    std::fprintf(stderr, "[COOP-ACCOUNT] Original account helper did not return, pc=%08x\n",
                 ctx->pc);
    runtime->requestStop();
    return false;
}

void nativePasswordPoll(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    namespace account = reo_network::automatic_account;
    const uint32_t work = READ32(0x64C160);
    if (account::enabled() && GPR_U32(ctx, 31) == 0x618A38 && GPR_U32(ctx, 4) == 0x6E9460 &&
        READ8(0x6E9490) == 49 && READ8(0x6E9491) == 11 && work >= 0x100000 &&
        work <= 0x2000000 - 0x700 && READ8(work + 0x28) == 1 && READ8(work + 0x21) == 5 &&
        READ16(work + 0x3E) == 15 && READ8(0x64C148) == 0) {
        account::editorReadyGeneration.store(account::generation.load());
        std::array<char, 16> password{};
        if (account::credential(password)) {
            const R5900Context caller = *ctx;
            // Supply the native credential as the original editor's initial text,
            // then invoke its ordinary Enter handler. Account authentication is untouched.
            for (unsigned i = 0; i < password.size(); ++i) WRITE8(0x6E9460 + i, uint8_t(password[i]));
            SET_GPR_U32(ctx, 5, 5); SET_GPR_U32(ctx, 6, 15); SET_GPR_U32(ctx, 7, 0x6E9460);
            bool applied = runAccountHelper(rdram, ctx, runtime, 0x5986E0, 0);
            if (applied) applied = runAccountHelper(rdram, ctx, runtime, 0x5998E0, 0);
            *ctx = caller;
            volatile char* clear = password.data();
            for (unsigned i = 0; i < password.size(); ++i) clear[i] = 0;
            if (!applied) return;
            account::inputApplied();
            std::fprintf(stderr, "\n[COOP-AUTO] native-password-applied %u\n", account::generation.load());
        }
    }
    o3_00598B20_0x598b20(rdram, ctx, runtime);
}

void nativeAccountPoll(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const char* mode = std::getenv("REO_COOP_PLATFORM_AUTH");
    const char* username = std::getenv("REO_COOP_USERNAME");
    const char* host = std::getenv("REO_COOP_HOST");
    const uint32_t browser = READ32(0x682FD0);
    const uint32_t nested = READ32(0x682FD8);
    const uint32_t display = READ32(0x682FE0);
    const auto inRam = [](uint32_t address, uint32_t bytes) {
        return address >= 0x100000 && address <= 0x2000000 - bytes;
    };
    if (host && *host && mode && std::strcmp(mode, "native") == 0 &&
        validAccountUsername(username) &&
        (!reo_network::automatic_account::enabled() || reo_network::automatic_account::accountReady()) &&
        GPR_U32(ctx, 31) == 0x61831C && READ8(0x6E9490) == 48 &&
        READ8(0x6E9491) == 3 && inRam(browser, 0x50000) && inRam(nested, 0x60000) &&
        inRam(display, 4) && READ8(nested + 1) == 1) {
        const uint32_t stack = GPR_U32(ctx, 29);
        const uint32_t temporary = stack - 16;
        if (stack < 64 || !inRam(stack - 64, 64)) {
            std::fprintf(stderr, "[COOP-ACCOUNT] Invalid account selection stack\n");
            runtime->requestStop();
            return;
        }
        SET_GPR_U32(ctx, 29, temporary);
        for (size_t i = 0; i < 16; ++i)
            WRITE8(temporary + static_cast<uint32_t>(i),
                   i < std::strlen(username) ? username[i] : 0);
        if (!runAccountHelper(rdram, ctx, runtime, 0x5B9F70, temporary))
            return;
        SET_GPR_U32(ctx, 29, stack);
        // Exact AMUSA_GAME_BACK UI result, followed by ordinary fade/cleanup.
        // The original caller saves the ID and still asks the server to authenticate it.
        WRITE8(0x683D88, 2);
        if (!runAccountHelper(rdram, ctx, runtime, 0x5B2750, 0))
            return;
        std::fprintf(
            stderr,
            "[COOP-ACCOUNT] Launcher account selected; server authentication still required\n");
    }
    o3_005A53A0_0x5a53a0(rdram, ctx, runtime);
}

void nativePlatformInformation(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const char* mode = std::getenv("REO_COOP_PLATFORM_AUTH");
    constexpr uint32_t consoleNotice[] = {0x268B60, 0x268D90, 0x268FC0, 0x2691E0};
    bool originalNotice = READ16(0x37C720) == 4;
    for (unsigned i = 0; i < 4 && originalNotice; ++i)
        originalNotice = READ32(0x37C764 + i * 4) == consoleNotice[i];
    auto* bridge = ReoHwBridge::instance();
    if (!mode || std::strcmp(mode, "native") != 0 || !originalNotice || !bridge ||
        !bridge->nativeNetworkLinkReady()) {
        o3_00619390_0x619390(rdram, ctx, runtime);
        return;
    }
    // Omit only the verified built-in notice for the unused console service.
    // Server-provided pages retain their original display and consent workflow.
    std::fprintf(
        stderr,
        "[COOP-NATIVE-PLATFORM] Original console DNAS notice omitted; no agreement recorded\n");
    o3_0060D3F0_0x60d3f0(rdram, ctx, runtime);
    SET_GPR_S32(ctx, 2, 1);
    ctx->pc = GPR_U32(ctx, 31);
}

void nativePlatformStep(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const char* mode = std::getenv("REO_COOP_PLATFORM_AUTH");
    if (!mode || std::strcmp(mode, "native") != 0) {
        o3_00613B60_0x613b60(rdram, ctx, runtime);
        return;
    }
    auto* bridge = ReoHwBridge::instance();
    if (!bridge || !bridge->nativeNetworkLinkReady()) {
        SET_GPR_S32(ctx, 2, 0);
        ctx->pc = GPR_U32(ctx, 31);
        return;
    }
    reo_network::automatic_account::arm();
    static bool reported = false;
    if (!reported) {
        std::fprintf(stderr, "[COOP-NATIVE-PLATFORM] Console DNAS is not used in native mode; "
                             "continuing to openSNAP account authentication\n");
        reported = true;
    }
    // Complete the platform-only workflow step. The original account challenge,
    // credentials, lobby admission and gameplay protocol remain server-controlled.
    o3_0060D3E0_0x60d3e0(rdram, ctx, runtime);
    SET_GPR_S32(ctx, 2, 1);
    ctx->pc = GPR_U32(ctx, 31);
}
} // namespace
void install(PS2Runtime& runtime) {
    runtime.registerFunction(0x1F2BB0,nativeReliableSend);
    runtime.registerFunction(0x1F24D0,nativeSendPartition);
    runtime.registerFunction(0x13B440,nativeEventSend);
    runtime.registerOverlayFunction(0x810000u,0x336F574Du,4u,10u,0x810710u,nativeClaimReply);
    runtime.registerFunction(0x1D4880, reo_model_guard::modelTree<sub_001D4880_0x1d4880>);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x60FEC0u,nativeSkipVote);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x60CB30u,nativeCutsceneTick);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x68A540u,nativeStateSendFilter);
    runtime.registerFunction(0x13B880,nativeRoomOwner);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x6E94F0u,nativeEnemyUpdate);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x682E80u,nativeEnemyIntegrate);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x754DD0u,nativeEnemyReceive);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x7545C0u,nativeEnemyPublish);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x5C7280u,nativeMotionSetter<0,o2_005C7280_0x5c7280>);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x5C7390u,nativeMotionSetter<1,o2_005C7390_0x5c7390>);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x662310u,nativeMotionSetter<2,o2_00662310_0x662310>);
    reo_fast_room_load::install(runtime); // instant scenario member reads (room-name screen)
    reo_boot_skip::install(runtime); // Start skips the boot logos, title splash and title movie
    reo_fast_memcard::install(runtime); // memory card saves/loads without the per-tick waits
    reo_fast_network::install(runtime); // Network to the area list without the fixed waits
    reo_online_character_select::install(runtime); // room screens open the full character select
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x689F70u,nativeMotionCorrection);
    runtime.registerOverlayFunction(0x58D000u,0x336F574Du,4u,3u,0x6AF6A0u,nativeMotionReceive);
    runtime.registerFunction(0x1B6418, originalEntry1B6418);
    runtime.registerFunction(0x16F598, nativeNetworkCount);
    runtime.registerFunction(0x1F4110, nativeNetworkSeconds);
    const auto overlay = [&](uint32_t entry, PS2Runtime::RecompiledFunction function) {
        runtime.registerOverlayFunction(0x58D000u, 0x336F574Du, 4u, 4u, entry, function);
    };
    overlay(0x60E0E0, nativeNetworkDisplay);
    overlay(0x598B20, nativePasswordPoll);
    overlay(0x5A53A0, nativeAccountPoll);
    overlay(0x613B60, nativePlatformStep);
    overlay(0x619390, nativePlatformInformation);
}
} // namespace reo_file2_network
