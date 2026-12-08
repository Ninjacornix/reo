// Function entries the recompiler never registered. Each one was reached at runtime through
// PS2Runtime::lookupFunction's "Function at address ... not found" fallback, which returns to $ra
// and so SKIPS the original code. Measured 2026-10-19 (build-ninja/play/stderr.log, ~13 min of play):
// 0x6A1390 x6898 and 0x1B7890 x1214, in bursts of up to 240 calls/s (the user-visible stutter, plus
// the skipped logic itself).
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
#include <string>
#include <vector>
#include <cstring>
#include <atomic>

#if __has_include("../config/output_extra/dnas_tail_aot/reo_dnas_tail_aot.inc")
#include "../config/output_extra/dnas_tail_aot/reo_dnas_tail_aot.inc"
#define REO_HAS_DNAS_TAIL_AOT 1
#endif
#if __has_include("../config/output_extra/native_network/reo_slot_query.inc")
#include "../config/output_extra/native_network/reo_slot_query.inc"
#define REO_HAS_SLOT_QUERY_AOT 1
#endif
#if __has_include("../config/output_extra/native_network/reo_free_mode_callback.inc")
#include "../config/output_extra/native_network/reo_free_mode_callback.inc"
#define REO_HAS_FREE_MODE_CALLBACK_AOT 1
#endif
#if __has_include("../config/output_extra/native_network/reo_verified_callbacks.inc")
#include "../config/output_extra/native_network/reo_verified_callbacks.inc"
#define REO_HAS_VERIFIED_CALLBACKS_AOT 1
#endif
#if __has_include("../config/output_extra/native_network/reo_lobby_profile_callback.inc")
#include "../config/output_extra/native_network/reo_lobby_profile_callback.inc"
#include "../config/output_extra/native_network/reo_lobby_state_callback.inc"
#include "../config/output_extra/native_network/reo_lobby_choice_callback.inc"
#define REO_HAS_LOBBY_CALLBACKS_AOT 1
#endif

void o2_006A12B0_0x6a12b0(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
// Separate original O2 entries merged into 6A12B0 by the function map.
// The generated entry switch contains resume PCs, not 6A1390/6A13D0.
static void zombieFadeDelay(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const auto a=GPR_U32(ctx,4);
    const auto ticks=int16_t(int16_t(READ16(a+0xe))-1);
    WRITE16(a+0xe,uint16_t(ticks));
    if(ticks<=0) WRITE8(a+0xa,uint8_t(READ8(a+0xa)+1));
    ctx->f[12]=0;ctx->pc=0x58c300;
    runtime->lookupFunction(ctx->pc)(rdram,ctx,runtime);
}
static void zombieFadeOut(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const auto a=GPR_U32(ctx,4),sp=GPR_U32(ctx,29)-32;
    WRITE64(sp+16,GPR_U64(ctx,31));WRITE128(sp,GPR_VEC(ctx,16));
    SET_GPR_U32(ctx,29,sp);SET_GPR_U32(ctx,16,a);
    const auto alpha=READ8(a+0xccc);
    if(alpha<8) {
        WRITE8(a+0xccc,0);WRITE8(a+0xa,uint8_t(READ8(a+0xa)+1));WRITE8(a+1,0);
        SET_GPR_U32(ctx,31,0x6a1404);ctx->pc=0x6acb50;
        runtime->lookupFunction(ctx->pc)(rdram,ctx,runtime);
        if(ctx->pc!=0x6a1404) return;
    } else { WRITE8(a+0xccc,alpha-8);ctx->pc=0x6a1404; }
    // This genuine generated resume copies alpha and restores this exact frame.
    o2_006A12B0_0x6a12b0(rdram,ctx,runtime);
}
void o3_00603320_0x603320(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void o3_005F74E0_0x5f74e0(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void o3_005F74F0_0x5f74f0(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void o3_00609750_0x609750(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void o3_005F8280_0x5f8280(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void o3_005809B0_0x5809b0(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void o3_0058BF10_0x58bf10(uint8_t*, R5900Context*, PS2Runtime*);
void o3_0059FB00_0x59fb00(uint8_t*, R5900Context*, PS2Runtime*);
void o3_00599110_0x599110(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005A54C0_0x5a54c0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001F3BCC_0x1f3bcc(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001DC7B8_0x1dc7b8(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001DFDA8_0x1dfda8(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001DF99C_0x1df99c(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001EA000_0x1ea000(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001C8850_0x1c8850(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001C72F0_0x1c72f0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_00193260_0x193260(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001C6C10_0x1c6c10(uint8_t*, R5900Context*, PS2Runtime*);
void o2_006647F0_0x6647f0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0067ED50_0x67ed50(uint8_t*, R5900Context*, PS2Runtime*);
void o2_006651F0_0x6651f0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_00678BD0_0x678bd0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_00679070_0x679070(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0067A200_0x67a200(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0067A490_0x67a490(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0067A6D0_0x67a6d0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001AFDD0_0x1afdd0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001B0240_0x1b0240(uint8_t*, R5900Context*, PS2Runtime*);
void o2_006BBBA0_0x6bbba0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0065E4A0_0x65e4a0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0063ACA0_0x63aca0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0063ABB0_0x63abb0(uint8_t*, R5900Context*, PS2Runtime*);
void o8_008106D0_0x8106d0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_005EE260_0x5ee260(uint8_t*, R5900Context*, PS2Runtime*);
void o2_005F1A00_0x5f1a00(uint8_t*, R5900Context*, PS2Runtime*);

namespace reo_fast_room_load { void install(PS2Runtime& runtime); } // reo_fast_room_load.cpp
namespace reo_boot_skip { void install(PS2Runtime& runtime); } // reo_boot_skip.cpp
namespace reo_fast_memcard { void install(PS2Runtime& runtime); } // reo_fast_memcard.cpp
namespace reo_fast_network { void install(PS2Runtime& runtime); } // reo_fast_network.cpp
namespace reo_online_character_select { void install(PS2Runtime& runtime); } // reo_online_character_select.cpp

namespace reo_missing_entries {
namespace {
// Item/door claims. Online, picking up an item asks the session authority for
// permission first (o2 66CFE0 phase 4 waits for B34/B35): 67FF80 sends the
// request through 1AFDD0 with a2=1, the host decides in o8 8116D0 and replies
// through 8106D0, and 6801B0 stores the answer. Both legs ride the reliable
// class-4 batch, which 1C72F0 sends only once its accumulator (3351E8) reaches
// the interval at 235F60 and which it resets after every send. The next few
// pump calls after either leg are sent at once instead; the host still decides,
// so two players can never take the same item. [ITEM-CLAIM] lines (diagnostics,
// see verboseLogs) carry t_us on the network-metrics clock.
//
// Forcing the batch alone did not help (ninth test: every leg still took
// 233-267 ms, also for the host's own claim). Before any batch can carry a
// message, 1C6C10 must move it out of the outgoing queue into the send cursors
// and the host's local receive cursor (1C6E70), and it does so only every
// 0.2667 s (see partitionCadence in game_netcode.h). Claim legs now also force
// that partition on the next network ticks.
unsigned urgentPumps = 0, urgentPartitions = 0;
void claimTrace(const char* what, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    static unsigned lines = 0;
    if (lines >= 1200 || !reo_network::native::verboseLogs()) return;
    ++lines;
    std::fprintf(stderr, "[ITEM-CLAIM] t_us=%llu %s %08x %08x %08x %08x\n",
                 (unsigned long long)reo_network::native::nowUs(), what, a, b, c, d);
}
bool claimOnline(const uint8_t* rdram) { return rdram[0x3243FB] == 1 || rdram[0x3243FB] == 2; }
// Local A/B test switch (not REO_*: the launcher strips those). 0 keeps the
// original 0.2667 s outgoing partition and no forced partitions.
bool partitionDisabled() {
    static const bool disabled = [] {
        const char* value = std::getenv("OUTBREAK_TEST_PARTITION");
        const bool off = value && value[0] == '0';
        if (off) std::fprintf(stderr, "[COOP-RATE] send partition change disabled by OUTBREAK_TEST_PARTITION=0\n");
        return off;
    }();
    return disabled;
}
void nativeClaimReply(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    claimTrace("host-reply", GPR_U32(ctx,4), GPR_U32(ctx,5), GPR_U32(ctx,6), GPR_U32(ctx,7));
    urgentPumps = 3; urgentPartitions = 3;
    o8_008106D0_0x8106d0(rdram, ctx, runtime);
}
void skipMonitor(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime);
void nativeReliableSend(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    skipMonitor(rdram, ctx, runtime);
    const char* host = std::getenv("REO_COOP_HOST");
    const char* mode = std::getenv("REO_COOP_PLATFORM_AUTH");
    if (host && *host && mode && std::strcmp(mode, "native") == 0 &&
        READ32(0x235F60) == 0x3F800000u) {
        // SLUS-20765's reliable queue defaults to 1 second. Match File #2's
        // original 0.5-second batch interval; retain non-default server tuning.
        // The original pump still owns queueing, ACKs, retries and send completion.
        WRITE32(0x235F60, 0x3F000000u);
        std::fprintf(stderr, "[COOP-RATE] File #1 reliable batching: 1000 -> 500 ms\n");
    }
    reo_network::native::capture(rdram,reo_network::native::File1);
    const bool enhanced=reo_network::native::runtime().enhanced(reo_network::native::nowUs());
    reo_network::native::cadence(rdram,reo_network::native::File1,enhanced);
    {
        static int reported=-1;
        reo_network::native::partitionCadence(rdram,enhanced && !partitionDisabled());
        const int fast=READ32(reo_network::native::File1Partition)==0x3db851ecu;
        if(fast!=reported) {
            std::fprintf(stderr,"[COOP-RATE] File #1 send partition: %s\n",fast ? "267 -> 90 ms" : "original 267 ms");
            reported=fast;
        }
    }
    reo_network::native::worldPump(rdram,ctx,runtime,false);
    const bool urgent = urgentPumps != 0;
    const uint32_t returnPc = GPR_U32(ctx,31);
    if (urgent) {
        // At most three forced batches per claim leg: the claim reaches the
        // class-4 cursor at the end of the update that queued it.
        --urgentPumps;
        WRITE32(0x3351E8, READ32(0x235F60));
    }
    sub_001C72F0_0x1c72f0(rdram, ctx, runtime);
    if (urgent && ctx->pc == returnPc) claimTrace("batch-flush (result)", GPR_U32(ctx,2), urgentPumps, 0, 0);
}
// State-5 network callback (from 1C6A40, before the send pump): see urgentPartitions.
void nativeSendPartition(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (urgentPartitions && partitionDisabled()) urgentPartitions = 0;
    if (urgentPartitions) {
        --urgentPartitions;
        WRITE32(reo_network::native::File1PartitionElapsed, READ32(reo_network::native::File1Partition));
        claimTrace("partition (remaining)", urgentPartitions, 0, 0, 0);
    }
    sub_001C6C10_0x1c6c10(rdram, ctx, runtime);
}
// Remote player diagnostics ([REMOTE-PLAYER], see verboseLogs): every applied
// full state record (67ED50 types 1/5, which copy the sender's action bytes U0..3
// into the remote actor's +8..+B) with the actor's state before and after, and
// every change of a remote player's action between records (from 6647F0, once
// per remote actor and update).
std::array<std::array<uint8_t, 4>, 4> remoteSeen{};
std::array<bool, 4> remoteSeenValid{};
unsigned remoteLines = 0;
__attribute__((format(printf, 1, 2))) void remoteTrace(const char* format, ...) {
    if (!reo_network::native::verboseLogs() || remoteLines >= 1500) return;
    ++remoteLines;
    char line[320];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    std::fprintf(stderr, "[REMOTE-PLAYER] t_us=%llu %s\n", (unsigned long long)reo_network::native::nowUs(), line);
}
// Remote aiming (the other screen never showed a player aiming, only single shots).
//  - The sender's state-record filter 6651F0 drops raising (2.0/2.1) and lowering
//    (2.7): only shots and other weapon steps (2.2, 2.8, ...) were ever sent.
//  - On the other screen a remote player's action handlers never run (66B500 skips
//    them online), only its motion steps (action 2's entry in the 712C10 table,
//    678130, jumps through 713040 to one function per substate). After a shot,
//    reload or empty click the steps 678BD0 (2.2), 679070 (2.3), 67A200 (2.8),
//    67A490 (2.9) and 67A6D0 (2.10) send the local player and NPCs back to the aim
//    loop (2.1) but lower a remote player's weapon (2.7) (e.g. 678BD0 at 678EB4),
//    since nothing tells them the shooter still aims.
// So the sender now also sends raising and lowering (old builds then show both
// too), and while a remote player's last state record says action 2 other than
// 2.7, a step that lowers its weapon returns it to the aim loop instead, exactly as
// it does for the local player: state 2.1.0.0, then what 667370 does (the action's
// start position D94..D9C and yaw DA0). Those steps are separate functions that
// 678130 reaches with a table jump, which leaves 678130 for the dispatcher, so they
// are hooked themselves (v31 hooked 678130 and never saw a shot end).
std::array<bool, 4> remoteAim{};
void nativeStateSendFilter(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t actor = GPR_U32(ctx, 4), returnPc = GPR_U32(ctx, 31);
    const uint8_t oldAction = uint8_t(GPR_U32(ctx, 5)), oldSub = uint8_t(GPR_U32(ctx, 6));
    o2_006651F0_0x6651f0(rdram, ctx, runtime);   // 1 = do not send
    const uint8_t local = rdram[0x4BADED];
    if (ctx->pc != returnPc || GPR_U32(ctx, 2) == 0 || !claimOnline(rdram) || local >= 4 ||
        actor != 0x4A5C30u + 0x10E0u * local || rdram[actor + 2]) return;
    const uint8_t action = rdram[actor + 8], sub = rdram[actor + 9];
    const bool raised = action == 2 && oldAction != 2;
    const bool lowered = action == 2 && sub == 7 && !(oldAction == 2 && oldSub == 7);
    if (!raised && !lowered) return;
    SET_GPR_U32(ctx, 2, 0);
    remoteTrace("aim send %s %u.%u -> %u.%u", raised ? "raise" : "lower", oldAction, oldSub, action, sub);
}
bool remotePlayer(const uint8_t* rdram, uint32_t actor, unsigned& slot) {
    if (actor < 0x4A5C30u || actor >= 0x4A5C30u + 0x10E0u * 4 || (actor - 0x4A5C30u) % 0x10E0u) return false;
    slot = (actor - 0x4A5C30u) / 0x10E0u;
    return slot != rdram[0x4BADED] && rdram[actor] && claimOnline(rdram) && rdram[0x4BADD0] == 2;
}
void nativeMotionCorrection(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const uint32_t actor = GPR_U32(ctx,4);
    unsigned slot = 0;
    if (remotePlayer(rdram, actor, slot)) {
        const uint8_t* s = rdram + actor + 8;
        if (remoteSeenValid[slot] && std::memcmp(remoteSeen[slot].data(), s, 4))
            remoteTrace("slot=%u local-change %u.%u.%u.%u -> %u.%u.%u.%u", slot, remoteSeen[slot][0],
                        remoteSeen[slot][1], remoteSeen[slot][2], remoteSeen[slot][3], s[0], s[1], s[2], s[3]);
        std::memcpy(remoteSeen[slot].data(), s, 4); remoteSeenValid[slot] = true;
    }
    reo_network::native::correction(rdram,reo_network::native::File1,GPR_U32(ctx,4));
    o2_006647F0_0x6647f0(rdram,ctx,runtime);
}
void nativeMotionReceive(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const uint32_t sender = GPR_U32(ctx,4), packet = GPR_U32(ctx,5), returnPc = GPR_U32(ctx,31);
    const uint32_t actor = 0x4A5C30u + 0x10E0u * (sender - 1);
    unsigned slot = 0;
    const bool trace = sender >= 1 && sender <= 4 && packet >= 0x100000u && packet < 0x2000000u - 48 &&
        (rdram[packet] == 1 || rdram[packet] == 2 || rdram[packet] == 5) && remotePlayer(rdram, actor, slot);
    std::array<uint8_t, 4> before{};
    if (trace) std::memcpy(before.data(), rdram + actor + 8, 4);
    // Types 1/5 redirect to an NPC when flag bit 10000000 is set (U14 / U10); the
    // handler clears it in the packet, so read it first.
    bool redirected = false;
    if (trace && (rdram[packet] == 1 || rdram[packet] == 5)) {
        uint32_t flags;
        std::memcpy(&flags, rdram + packet + 4 + (rdram[packet] == 1 ? 0x14 : 0x10), 4);
        redirected = (flags & 0x10000000u) != 0;
    }
    {
        reo_network::native::MotionRecord record(rdram,reo_network::native::File1,sender,packet);
        o2_0067ED50_0x67ed50(rdram,ctx,runtime);
    }
    if (trace && !redirected && ctx->pc == returnPc && (rdram[packet] == 1 || rdram[packet] == 5))
        // The sender's action as of this record: aiming unless it lowers (2.7).
        remoteAim[slot] = rdram[packet + 4] == 2 && rdram[packet + 5] != 7;
    if (trace && ctx->pc == returnPc) {
        const uint8_t* u = rdram + packet + 4;
        const uint8_t* s = rdram + actor + 8;
        if (rdram[packet] != 2)   // type 2 (packed motion) carries no state and flooded the log
            remoteTrace("slot=%u record type=%u sent=%u.%u.%u.%u state %u.%u.%u.%u -> %u.%u.%u.%u", slot,
                        rdram[packet], u[0], u[1], u[2], u[3], before[0], before[1], before[2], before[3],
                        s[0], s[1], s[2], s[3]);
        std::memcpy(remoteSeen[slot].data(), s, 4); remoteSeenValid[slot] = true;
    }
}
template<void (*Original)(uint8_t*, R5900Context*, PS2Runtime*)>
void nativeAimStep(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t actor = GPR_U32(ctx, 4), returnPc = GPR_U32(ctx, 31);
    unsigned slot = 0;
    const bool remote = remotePlayer(rdram, actor, slot) && !rdram[actor + 2];
    const uint8_t sub = rdram[actor + 9];
    Original(rdram, ctx, runtime);
    if (!remote || !remoteAim[slot] || ctx->pc != returnPc || sub == 7 ||
        rdram[actor + 8] != 2 || rdram[actor + 9] != 7 || rdram[actor + 10] != 0) return;
    rdram[actor + 9] = 1; rdram[actor + 10] = 0; rdram[actor + 11] = 0;
    std::memcpy(rdram + actor + 0xD94, rdram + actor + 0x38, 12);   // 667370
    std::memcpy(rdram + actor + 0xDA0, rdram + actor + 0x92, 2);
    remoteTrace("slot=%u aim kept after 2.%u", slot, sub);
}
// Cutscene skip votes. Online, Start held inside a cutscene's middle window (frame
// >= 32 and >= 32 before its end) makes 5EFC40, the last of the sixteen 70C550
// callbacks that 5EE260 runs every frame of substate 3, send a skip request
// (67E150), which also casts the local vote. 5F1A00(sender slot, packet) accepts
// one that matches the playing cutscene: the local vote sets bit 0 of 4BAE0E,
// every remote vote (67E1F0) the next free bit, so the mask counts votes but loses
// who cast them. 5F1970 skips once the count reaches the participants. We count
// the accepted votes and, while the window lasts, show "1/3 players voted to skip"
// through the game's own text queue (1B48E0: x, y, lifetime, size, text, alpha,
// priority 1; it returns the alpha cell, record = cell - A: +0 active, +2 X, +4 Y,
// +6 lifetime, +8 size, +9 fade phase, +B priority, +C text). 1B3E00 counts
// lifetimes down; the draw callback 1B4500 draws while the font is loaded (3243D6)
// and the offline pause byte 4BAE94 is clear, after 1B4450 drops any record that a
// lower-numbered priority overlaps vertically. [SKIP-VOTE] lines (diagnostics, see
// verboseLogs) trace the window, Start, each 5F1A00 outcome and the text record.
constexpr uint32_t SkipMask = 0x4BAE0E, ControllerPointer = 0x7434C8, CutsceneController = 0x38ECA0;
constexpr uint32_t TextCreate = 0x1B48E0, TextSlots = 0x3151D0, SkipPad = 0x324300;
constexpr uint32_t GuestReturn = 0x01ff0ff0;
unsigned skipVoters = 0;
uint32_t skipRecord = 0;          // our text record, 0 when none
std::string skipText;
unsigned skipRefreshes = 0, skipRefusals = 0, skipLosses = 0;
unsigned skipLines = 0;
__attribute__((format(printf, 1, 2))) void skipTrace(const char* format, ...) {
    if (skipLines >= 800 || !reo_network::native::verboseLogs()) return;
    ++skipLines;
    char line[480];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    std::fprintf(stderr, "[SKIP-VOTE] t_us=%llu %s\n", (unsigned long long)reo_network::native::nowUs(), line);
}
uint16_t guestHalf(const uint8_t* rdram, uint32_t at) { uint16_t v; std::memcpy(&v, rdram + at, 2); return v; }
uint32_t guestWord(const uint8_t* rdram, uint32_t at) { uint32_t v; std::memcpy(&v, rdram + at, 4); return v; }
void guestSetHalf(uint8_t* rdram, uint32_t at, uint16_t v) { std::memcpy(rdram + at, &v, 2); }
// Calls the game's text queue from a hook; the interrupted context and the guest
// stack window it used are restored afterwards (as enemy_sync.cpp's Calls does).
uint32_t createText(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, int x, int y, int lifetime,
                    int size, const std::string& text) {
    const uint32_t sp = GPR_U32(ctx, 29);
    constexpr uint32_t Window = 4096;
    static unsigned complaints = 0;
    if (sp < 0x100000u + Window || sp > 0x2000000u || (sp & 15) || !runtime->hasFunction(TextCreate)) {
        if (complaints++ < 8) skipTrace("text call skipped: guest sp %08x unusable or 1B48E0 missing", sp);
        return 0;
    }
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
    if (ctx->pc != GuestReturn && complaints++ < 8) skipTrace("text call: 1B48E0 left through %08x", ctx->pc);
    std::memcpy(rdram + bottom, stack.data(), Window);
    *ctx = saved;
    return alpha >= 0x100000u + 0xA && alpha < 0x2000000u ? alpha - 0xA : 0;
}
bool skipRecordOurs(const uint8_t* rdram) {
    if (!skipRecord || guestHalf(rdram, skipRecord) == 0) return false;
    const char* text = reinterpret_cast<const char*>(rdram + skipRecord + 0xC);
    return std::strncmp(text, skipText.c_str(), 127) == 0;
}
// Retires our record at once, as 1B3E00 does when a lifetime runs out.
void hideSkipVotes(uint8_t* rdram) {
    if (skipRecordOurs(rdram)) guestSetHalf(rdram, skipRecord, 0);
    skipRecord = 0; skipText.clear();
}
// 5EE680 publishes *(7434C8) = 38ECA0; 5EE260 and 5EFC40 read through the pointer.
uint32_t cutsceneController(const uint8_t* rdram) {
    const uint32_t at = guestWord(rdram, ControllerPointer);
    return at >= 0x100000u && at < 0x2000000u - 0x40u ? at : CutsceneController;
}
void traceRecord(const uint8_t* rdram, const char* what) {
    const uint32_t r = skipRecord;
    if (!r) return;
    skipTrace("text %s record=%08x active=%u x=%d y=%d life=%d size=%u phase=%u alpha=%u prio=%u font=%u "
              "pause=%u text=\"%.96s\"", what, r, guestHalf(rdram, r), int(int16_t(guestHalf(rdram, r + 2))),
              int(int16_t(guestHalf(rdram, r + 4))), int(int16_t(guestHalf(rdram, r + 6))), rdram[r + 8], rdram[r + 9],
              rdram[r + 0xA], rdram[r + 0xB], rdram[0x3243D6], rdram[0x4BAE94],
              reinterpret_cast<const char*>(rdram + r + 0xC));
}
// Why 1B46E0 refused a record: 1B4590 wants one of the 32 records free and no
// active record of a lower-numbered priority overlapping Y..Y+size; 1B4650 refuses
// the same text at the same Y.
void traceRefusal(const uint8_t* rdram, uint32_t sp, int y, int size, const std::string& text) {
    unsigned active = 0, blockers = 0, duplicates = 0;
    for (unsigned i = 0; i < 32; ++i) {
        const uint32_t r = TextSlots + 0x8Cu * i;
        if (!guestHalf(rdram, r)) continue;
        ++active;
        const int ry = int16_t(guestHalf(rdram, r + 4)), rsize = rdram[r + 8];
        if (rdram[r + 0xB] < 1 && ry < y + size && y < ry + rsize) ++blockers;
        if (ry == y && std::strncmp(reinterpret_cast<const char*>(rdram + r + 0xC), text.c_str(), 127) == 0)
            ++duplicates;
    }
    skipTrace("text refused (attempt %u) sp=%08x queue active=%u/32 lower-priority overlaps=%u duplicates=%u "
              "font=%u text=\"%.96s\"", skipRefusals, sp, active, blockers, duplicates, rdram[0x3243D6], text.c_str());
}
void nativeSkipVote(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t sender = GPR_U32(ctx, 4) & 0xff, packet = GPR_U32(ctx, 5), returnPc = GPR_U32(ctx, 31);
    const uint8_t before = READ8(SkipMask);
    unsigned id[4] = {};   // the ids 5F1A00 compares: packet +0/+2/+4/+8
    if (packet >= 0x100000u && packet <= 0x2000000u - 10u)
        for (unsigned i = 0; i < 4; ++i) id[i] = guestHalf(rdram, packet + (i < 3 ? 2 * i : 8));
    o2_005F1A00_0x5f1a00(rdram, ctx, runtime);
    if (ctx->pc != returnPc) {
        skipTrace("vote slot=%u: 5F1A00 left through %08x, not %08x", sender, ctx->pc, returnPc);
        return;
    }
    const uint8_t after = READ8(SkipMask);
    const bool accepted = sender < 4 && after != before;
    if (accepted) skipVoters |= 1u << sender;
    // A held Start repeats the local request every frame: log each new outcome once.
    static uint32_t lastOutcome = ~0u;
    const uint32_t outcome = sender << 16 | unsigned(before) << 8 | after;
    if (outcome == lastOutcome) return;
    lastOutcome = outcome;
    skipTrace("vote slot=%u %s %s mask %02x->%02x packet=%u.%u.%u/%u playing=%u.%u.%u/%u online=%u "
              "players=%u participants=%u voters=%x", sender, sender == rdram[0x4BADED] ? "local" : "remote",
              accepted ? "accepted" : "unchanged", before, after,
              id[0], id[1], id[2], id[3], rdram[0x38ECCF], rdram[0x38ECD0], rdram[0x38ECD1],
              guestWord(rdram, 0x38ECD4) & 0xffffu, claimOnline(rdram) ? 1u : 0u, guestWord(rdram, 0x4BAEA0),
              rdram[0x4BAE32], skipVoters);
}
void displayVotes(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, unsigned voters);
void nativeCutsceneTick(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t returnPc = GPR_U32(ctx, 31);
    o2_005EE260_0x5ee260(rdram, ctx, runtime);
    if (ctx->pc != returnPc) {
        static unsigned elsewhere = 0;
        if (elsewhere++ < 8) skipTrace("5EE260 left through %08x, not %08x", ctx->pc, returnPc);
        return;
    }
    const uint32_t controller = cutsceneController(rdram);
    const bool halved = rdram[0x3243CC] != 0;
    const unsigned rawFrame = guestHalf(rdram, controller + 8), rawEnd = guestHalf(rdram, controller + 0x10);
    const unsigned frame = halved ? rawFrame >> 1 : rawFrame, end = halved ? rawEnd >> 1 : rawEnd;
    const int substate = int8_t(rdram[controller + 1]);
    // 5EFC40's test (it runs in substate 3 only), on the frame just advanced.
    const bool window = substate == 3 && frame >= 0x20 && int(end) - int(frame) >= 0x20;
    const uint8_t mask = READ8(SkipMask);
    const bool online = claimOnline(rdram);
    const uint64_t now = reo_network::native::nowUs();
    static uint64_t lastTick = 0;
    if (now - lastTick > 1000000u)
        skipTrace("cutscene ticking (5EE260) controller=%08x outer=%d substate=%d mode=%u frame=%u end=%u halved=%u "
                  "online=%u mask=%02x participants=%u", controller, int(int8_t(rdram[controller])), substate,
                  rdram[controller + 0x2F], frame, end, halved ? 1u : 0u, online ? 1u : 0u, mask, rdram[0x4BAE32]);
    lastTick = now;
    static bool wasWindow = false, wasStart = false;
    if (window != wasWindow)
        skipTrace("window %s frame=%u end=%u mask=%02x voters=%x", window ? "open" : "closed", frame, end, mask,
                  skipVoters);
    wasWindow = window;
    const bool start = (guestHalf(rdram, SkipPad) & 0x8000u) != 0;
    if (start && !wasStart)
        skipTrace("Start held substate=%d frame=%u end=%u window=%u online=%u mask=%02x", substate, frame, end,
                  window ? 1u : 0u, online ? 1u : 0u, mask);
    wasStart = start;
    if (!online || mask == 0) {
        if (skipVoters) skipTrace("voters %x cleared (online=%u mask=%02x)", skipVoters, online ? 1u : 0u, mask);
        skipVoters = 0;
    }
    if (!window || !skipVoters) {
        if (skipRecord) {
            traceRecord(rdram, window ? "hidden (no votes)" : "hidden (window closed)");
            hideSkipVotes(rdram);
        }
        return;
    }
    displayVotes(rdram, ctx, runtime, skipVoters);
}
// Shows "A, B voted to skip" for the slots in voters (bit i = slot i), creating or
// refreshing our text record in the game's queue. Used by the in-engine cutscene
// path above and by the opening-movie path in skipMonitor.
void displayVotes(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, unsigned voters) {
    // The players' names are not reliably in memory during scenarios, so show
    // "votes/players players voted to skip" (the user's choice). Players are the
    // cutscene participants 4BAE32 when set, otherwise the roster count 4BAEA0.
    unsigned votes = 0;
    for (unsigned slot = 0; slot < 4; ++slot) votes += (voters >> slot) & 1u;
    unsigned players = rdram[0x4BAE32];
    if (players < 1 || players > 4) players = std::min<unsigned>(std::max<unsigned>(guestWord(rdram, 0x4BAEA0), 1u), 4u);
    if (votes > players) players = votes;
    std::string text = std::to_string(votes) + "/" + std::to_string(players) + " players voted to skip";
    // Fits the 640-unit line: ASCII advances half the font size; 4 x 16-character
    // names make 84 characters at most, drawn at size 14.
    constexpr int Margin = 16;
    const int size = std::clamp(2 * ((640 - 2 * Margin) / std::max<int>(1, int(text.size()))), 10, 20);
    if (skipRecordOurs(rdram) && text == skipText) {
        guestSetHalf(rdram, skipRecord + 6, 30);
        if (++skipRefreshes % 60 == 0) traceRecord(rdram, "refresh");
        return;
    }
    // Still ours by text but no longer active: the queue dropped it (1B4450 overlap,
    // 1B4A20/1B4A60 clear). It is created again below.
    if (skipRecord && text == skipText && skipLosses++ % 60 == 0) traceRecord(rdram, "lost");
    if (skipRecordOurs(rdram)) guestSetHalf(rdram, skipRecord, 0);   // the old text, replaced below
    skipText = text;
    skipRecord = createText(rdram, ctx, runtime, Margin, Margin, 30, size, text);
    skipRefreshes = 0;
    if (skipRecord) traceRecord(rdram, "created");
    else if (skipRefusals++ % 60 == 0) traceRefusal(rdram, GPR_U32(ctx, 29), Margin, size, text);
}
// Scenario openings such as "Outbreak" are not in-engine cutscenes but a movie
// played during the scenario transition (3243D5 movie active, 4BADF8 transition)
// by o2 603C20; the 4BAE0E mask stays 0 there. Start sends 681CD0, a group-6
// type-1 notice carrying the sender's slot, and its receiver 681D20 ORs 1 << slot
// into 4BAE9B: a per-player vote mask. Checked once per network tick (1C72F0 runs
// every frame online in any game state): while that movie plays, show the votes
// whose bits were set after it started. With verboseLogs, every change of the
// related bytes is logged as a monitor line.
void skipMonitor(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    static std::array<uint8_t, 11> seen{};
    static bool primed = false, movie = false;
    static uint8_t baseline = 0, shown = 0;
    static unsigned lines = 0;
    const std::array<uint8_t, 11> now{rdram[SkipMask], rdram[0x38ECA0], rdram[0x38ECA1], rdram[0x38ECCF],
        rdram[0x3243D5], rdram[0x3243FC], rdram[0x4BAE0C], rdram[0x4BADF8], rdram[0x4BAE32],
        uint8_t((guestHalf(rdram, 0x324300) & 0x8000) ? 1 : 0), rdram[0x4BAE9B]};
    if ((!primed || now != seen) && lines < 600 && claimOnline(rdram)) {
        ++lines;
        skipTrace("monitor mask=%02x cutscene=%d/%d mode=%u movie=%u/%u movie-done=%u transition=%u participants=%u "
                  "start=%u movie-votes=%02x frame=%u end=%u room=%u", now[0], int8_t(now[1]), int8_t(now[2]), now[3],
                  now[4], now[5], now[6], now[7], now[8], now[9], now[10], guestHalf(rdram, 0x38ECA8),
                  guestHalf(rdram, 0x38ECB0), guestHalf(rdram, 0x3243DC));
    }
    seen = now; primed = true;
    const bool opening = claimOnline(rdram) && rdram[0x3243D5] && rdram[0x4BADF8];
    if (opening && !movie) baseline = rdram[0x4BAE9B];    // bits already set are not votes for this movie
    movie = opening;
    const uint8_t voters = opening ? uint8_t(rdram[0x4BAE9B] & ~baseline & 0x0F) : 0;
    if (voters != shown) {
        skipTrace("opening movie votes %02x (baseline %02x)", voters, baseline);
        shown = voters;
    }
    if (voters) displayVotes(rdram, ctx, runtime, voters);
    else if (skipRecord && !rdram[0x38ECA1]) {       // not while the cutscene path shows its own
        traceRecord(rdram, "hidden (opening movie over or no votes)");
        hideSkipVotes(rdram);
    }
}
void nativeEventSend(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    if(GPR_U32(ctx,6)==1 && claimOnline(rdram)) {
        // a2=1: authority-bound claim/release (67FF80) or the host's rare row
        // update (810F50). Send it at the next pump.
        const uint32_t record=GPR_U32(ctx,5);
        uint32_t head=0, tail=0;
        if(record>=0x100000u && record<=0x2000000u-8) { head=READ32(record); tail=READ32(record+4); }
        claimTrace("request (group, record bytes 0-3, 4-7)", GPR_U32(ctx,4), head, tail, GPR_U32(ctx,7));
        urgentPumps=3; urgentPartitions=3;
    }
    reo_network::native::worldObserve(rdram,false,GPR_U32(ctx,4),GPR_U32(ctx,5));
    const auto mode=reo_network::native::reliableRefresh && GPR_U32(ctx,4)==8 ? 4u :
        reo_network::native::eventReliability(rdram,reo_network::native::File1,GPR_U32(ctx,4),GPR_U32(ctx,5),GPR_U32(ctx,7));
    if(mode!=GPR_U32(ctx,7)) SET_GPR_U32(ctx,7,mode);
    sub_001AFDD0_0x1afdd0(rdram,ctx,runtime);
}

// Owner-authoritative enemy replication (network/native/enemy_sync.h).
// 6BBBA0 walks the scenario actor list once per update: node+14 class tick, then
// 65E4A0 displacement integration. 63ACA0 decodes inbound group-8 enemy records.
void nativeEnemyUpdate(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const uint32_t returnPc=GPR_U32(ctx,31);
    reo_network::native::enemyUpdateBegin(rdram,ctx,runtime,false);
    o2_006BBBA0_0x6bbba0(rdram,ctx,runtime);
    if(ctx->pc==returnPc) reo_network::native::enemyUpdateEnd(rdram,false);
}
void nativeEnemyIntegrate(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const uint32_t actor=GPR_U32(ctx,4), returnPc=GPR_U32(ctx,31);
    reo_network::native::enemyIntegrate(rdram,actor,false);
    o2_0065E4A0_0x65e4a0(rdram,ctx,runtime);
    if(ctx->pc==returnPc) reo_network::native::enemyIntegrated(rdram,actor,false);
}
// 1B0240 first room owner: a room this machine took over (nobody simulated it)
// reports the local slot, so the original owner-gated AI runs here.
void nativeRoomOwner(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    int32_t owner;
    if(reo_network::native::enemyRoomOwnerOverride(rdram,GPR_U32(ctx,4),owner,false)) {
        SET_GPR_S32(ctx,2,owner);
        ctx->pc=GPR_U32(ctx,31);
        return;
    }
    sub_001B0240_0x1b0240(rdram,ctx,runtime);
}
void nativeEnemyPublish(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    if(reo_network::native::enemySuppressPublish(rdram,GPR_U32(ctx,4),false)) {
        SET_GPR_U32(ctx,2,0);
        ctx->pc=GPR_U32(ctx,31);
        return;
    }
    o2_0063ABB0_0x63abb0(rdram,ctx,runtime);
}
void nativeEnemyReceive(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    const uint32_t returnPc=GPR_U32(ctx,31);
    reo_network::native::EnemyReceiveGuard guard(rdram,GPR_U32(ctx,5),false);
    o2_0063ACA0_0x63aca0(rdram,ctx,runtime);
    guard.finish(ctx->pc==returnPc);
}

void nativeNetworkDisplay(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    namespace account = reo_network::automatic_account;
    const unsigned step = READ8(0x6DF150);
    static unsigned previousStep = ~0u;
    // This callback belongs only to the verified netwk overlay. It runs after
    // Network is selected, including the fresh-card NET-file creation prompt.
    if (account::enabled() && (!account::armed.load() ||
        (step == 2 && previousStep != 2 && account::completed.load())))
        account::arm();
    previousStep = step;
    o3_005F8280_0x5f8280(rdram, ctx, runtime);
}
void nativeNetworkSeconds(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const char* host = std::getenv("REO_COOP_HOST");
    const char* mode = std::getenv("REO_COOP_PLATFORM_AUTH");
    if (!host || !*host || !mode || std::strcmp(mode, "native") != 0) {
        sub_001C8850_0x1c8850(rdram, ctx, runtime);
        return;
    }
    // The original SDK returns accumulated seconds from an HBlank timer.
    // That MMIO counter is stored-only in this runtime, so use host time.
    static reo_network::ElapsedSecondsClock clock;
    const bool reset = READ8(0x33B200) == 0;
    uint32_t previousBits = READ32(0x33B210);
    float previous;
    std::memcpy(&previous, &previousBits, sizeof(previous));
    if (reset) {
        // Preserve the original timer initialization for other register readers.
        runtime->Store32(rdram, ctx, 0x10000810, 0);
        runtime->Store32(rdram, ctx, 0x10000800, 0);
        runtime->Store32(rdram, ctx, 0x10000810, 0x83);
        WRITE8(0x33B200, 1);
        std::fprintf(stderr, "[COOP-CLOCK] SDK elapsed seconds use monotonic host time\n");
    }
    ctx->f[0] = clock.read(reset, previous);
    uint32_t secondsBits;
    std::memcpy(&secondsBits, &ctx->f[0], sizeof(secondsBits));
    WRITE32(0x33B210, secondsBits);
    ctx->pc = GPR_U32(ctx, 31);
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
    sub_001EA000_0x1ea000(rdram, ctx, runtime);
}

template <uint32_t Entry, PS2Runtime::RecompiledFunction Function>
void traceSnapPacket(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    static const bool enabled = [] {
        const char* value = std::getenv("REO_SNAP_TRACE");
        return value && std::strcmp(value, "1") == 0;
    }();
    static std::atomic<unsigned> count{0};
    const bool trace = enabled && count.fetch_add(1) < 64;
    const uint32_t a0 = GPR_U32(ctx, 4), a1 = GPR_U32(ctx, 5);
    const uint32_t packet = Entry == 0x1DFDA8 || Entry == 0x1DF99C ? a1 : a0;
    const auto word = [&](uint32_t address) -> uint32_t {
        return address <= 0x2000000 - 4 ? READ32(address) : 0xffffffff;
    };
    if (trace)
        std::fprintf(stderr,
                     "[SNAP-PACKET] entry=%08x a0=%08x a1=%08x a2=%08x a3=%08x "
                     "header=%08x/%08x/%08x/%08x error=%08x\n",
                     Entry, a0, a1, GPR_U32(ctx, 6), GPR_U32(ctx, 7), word(packet + 0x2C),
                     word(packet + 0x30), word(packet + 0x34), word(packet + 0x38), word(0x259D10));
    Function(rdram, ctx, runtime);
    if (trace)
        std::fprintf(
            stderr,
            "[SNAP-PACKET] leave=%08x pc=%08x v0=%08x header=%08x/%08x/%08x/%08x error=%08x\n",
            Entry, ctx->pc, GPR_U32(ctx, 2), word(packet + 0x2C), word(packet + 0x30),
            word(packet + 0x34), word(packet + 0x38), word(0x259D10));
}

void browserDeactivate(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    // Original overlay 3 tail entry: j 5A54C0; addiu a0,zero,3.
    SET_GPR_U32(ctx, 4, 3);
    ctx->pc = 0x5A54C0;
    o3_005A54C0_0x5a54c0(rdram, ctx, runtime);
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

// Run these short original UI helpers through any genuine recompiler resumptions.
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
    const uint32_t work = READ32(0x6436D0);
    if (account::enabled() && GPR_U32(ctx, 31) == 0x608B60 && GPR_U32(ctx, 4) == 0x6DF110 &&
        READ8(0x6DF150) == 46 && READ8(0x6DF151) == 11 && work >= 0x100000 &&
        work <= 0x2000000 - 0x700 && READ8(work + 0x28) == 1 && READ8(work + 0x21) == 5 &&
        READ16(work + 0x3E) == 15 && READ8(0x6436C8) == 0) {
        std::array<char, 16> password{};
        if (account::credential(password)) {
            const R5900Context caller = *ctx;
            // Supply the native credential as the original editor's initial text,
            // then invoke its ordinary Enter handler. Account authentication is untouched.
            for (unsigned i = 0; i < password.size(); ++i) WRITE8(0x6DF110 + i, uint8_t(password[i]));
            SET_GPR_U32(ctx, 5, 5); SET_GPR_U32(ctx, 6, 15); SET_GPR_U32(ctx, 7, 0x6DF110);
            bool applied = runAccountHelper(rdram, ctx, runtime, 0x5805A0, 0);
            if (applied) applied = runAccountHelper(rdram, ctx, runtime, 0x5816A0, 0);
            *ctx = caller;
            volatile char* clear = password.data();
            for (unsigned i = 0; i < password.size(); ++i) clear[i] = 0;
            if (!applied) return;
            account::inputApplied();
            std::fprintf(stderr, "\n[COOP-AUTO] native-password-applied %u\n", account::generation.load());
        }
    }
    o3_005809B0_0x5809b0(rdram, ctx, runtime);
}

void nativeAccountPoll(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const char* mode = std::getenv("REO_COOP_PLATFORM_AUTH");
    const char* username = std::getenv("REO_COOP_USERNAME");
    const char* host = std::getenv("REO_COOP_HOST");
    const uint32_t browser = READ32(0x67C2B0);
    const uint32_t nested = READ32(0x67C2B8);
    const uint32_t display = READ32(0x67C2C0);
    const auto inRam = [](uint32_t address, uint32_t bytes) {
        return address >= 0x100000 && address <= 0x2000000 - bytes;
    };
    if (host && *host && mode && std::strcmp(mode, "native") == 0 &&
        validAccountUsername(username) &&
        (!reo_network::automatic_account::enabled() || reo_network::automatic_account::accountReady()) &&
        GPR_U32(ctx, 31) == 0x60841C && READ8(0x6DF150) == 45 &&
        READ8(0x6DF151) == 3 && inRam(browser, 0x50000) && inRam(nested, 0x60000) &&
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
        if (!runAccountHelper(rdram, ctx, runtime, 0x59FB00, temporary))
            return;
        SET_GPR_U32(ctx, 29, stack);
        // Exact AMUSA_GAME_BACK UI result, followed by ordinary fade/cleanup.
        // The original caller saves the ID and still asks the server to authenticate it.
        WRITE8(0x67DA98, 2);
        if (!runAccountHelper(rdram, ctx, runtime, 0x599110, 0))
            return;
        std::fprintf(
            stderr,
            "[COOP-ACCOUNT] Launcher account selected; server authentication still required\n");
    }
    o3_0058BF10_0x58bf10(rdram, ctx, runtime);
}

void httpCompletionByte(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    // Original 732AA0 and 732AB0: jr ra; sb a1,0(a2) in the delay slot.
    WRITE8(GPR_U32(ctx, 6), static_cast<uint8_t>(GPR_U32(ctx, 5)));
    ctx->pc = GPR_U32(ctx, 31);
}

void nativePlatformInformation(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const char* mode = std::getenv("REO_COOP_PLATFORM_AUTH");
    constexpr uint32_t consoleNotice[] = {0x2591C0, 0x2593D0, 0x2595E0, 0x2597C0, 0x2599E0};
    bool originalNotice = READ32(0x35EBB0) == 5;
    for (unsigned i = 0; i < 5 && originalNotice; ++i)
        originalNotice = READ32(0x35EC50 + i * 4) == consoleNotice[i];
    auto* bridge = ReoHwBridge::instance();
    if (!mode || std::strcmp(mode, "native") != 0 || !originalNotice || !bridge ||
        !bridge->nativeNetworkLinkReady()) {
        o3_00609750_0x609750(rdram, ctx, runtime);
        return;
    }
    // Omit only the verified built-in notice for the unused console service.
    // Server-provided pages retain their original display and consent workflow.
    std::fprintf(
        stderr,
        "[COOP-NATIVE-PLATFORM] Original console DNAS notice omitted; no agreement recorded\n");
    o3_005F74F0_0x5f74f0(rdram, ctx, runtime);
    SET_GPR_S32(ctx, 2, 1);
    ctx->pc = GPR_U32(ctx, 31);
}

void nativePlatformStep(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const char* mode = std::getenv("REO_COOP_PLATFORM_AUTH");
    if (!mode || std::strcmp(mode, "native") != 0) {
        o3_00603320_0x603320(rdram, ctx, runtime);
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
    o3_005F74E0_0x5f74e0(rdram, ctx, runtime);
    SET_GPR_S32(ctx, 2, 1);
    ctx->pc = GPR_U32(ctx, 31);
}
// 0x1B7890..0x1B78A0 (SLUS_207.65), the third of three adjacent setters (0x1B7870/0x1B7880 were
// found by Ghidra; this one was not, and sub_001B74D0 has no entry case for it):
//   lui $at,0x23 ; lw $v1,0x4768($at) ; jr $ra ; sw $a0,0x80($v1)   (store in the delay slot)
void sub_001B7890(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    (void)runtime;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)0x23u << 16));
    SET_GPR_S32(ctx, 3, (int32_t)READ32(ADD32(GPR_U32(ctx, 1), 0x4768u)));
    WRITE32(ADD32(GPR_U32(ctx, 3), 0x80u), GPR_U32(ctx, 4));
    ctx->pc = GPR_U32(ctx, 31);
}
// Original BIN/8.DAT (MWo3 id 10), 814720: 3c01008b / 03e00008 /
// ac24a318. The network death flow calls this state setter; it lies just beyond
// the last mapped function. Preserve the store in the JR delay slot.
void networkScenarioState(uint8_t* rdram,R5900Context* ctx,PS2Runtime* runtime) {
    SET_GPR_S32(ctx,1,0x008b0000);
    const auto target=GPR_U32(ctx,31);
    WRITE32(ADD32(GPR_U32(ctx,1),uint32_t(int32_t(int16_t(0xa318)))),GPR_U32(ctx,4));
    ctx->pc=target;
}
} // namespace

// Call after all generated (and overlay) registration.
void install(PS2Runtime& runtime) {
    runtime.registerFunction(0x1C72F0, nativeReliableSend);
    runtime.registerFunction(0x193260, reo_model_guard::modelTree<sub_00193260_0x193260>);
    runtime.registerFunction(0x1C6C10, nativeSendPartition);
    runtime.registerFunction(0x1AFDD0,nativeEventSend);
    runtime.registerFunction(0x1B0240,nativeRoomOwner);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x6647F0u,nativeMotionCorrection);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x67ED50u,nativeMotionReceive);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x6651F0u,nativeStateSendFilter);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x678BD0u,nativeAimStep<o2_00678BD0_0x678bd0>);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x679070u,nativeAimStep<o2_00679070_0x679070>);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x67A200u,nativeAimStep<o2_0067A200_0x67a200>);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x67A490u,nativeAimStep<o2_0067A490_0x67a490>);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x67A6D0u,nativeAimStep<o2_0067A6D0_0x67a6d0>);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x6BBBA0u,nativeEnemyUpdate);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x65E4A0u,nativeEnemyIntegrate);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x63ACA0u,nativeEnemyReceive);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x63ABB0u,nativeEnemyPublish);
    // Item/door claims: the host's reply (o8, overlay id 10) is sent at once.
    runtime.registerOverlayFunction(0x810000u,0x336F574Du,4u,10u,0x8106D0u,nativeClaimReply);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x5F1A00u,nativeSkipVote);
    runtime.registerOverlayFunction(0x570000u,0x336F574Du,4u,3u,0x5EE260u,nativeCutsceneTick);
    runtime.registerOverlayFunction(0x810000u,0x336F574Du,4u,10u,0x814720u,networkScenarioState);
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 4u, 0x5F8280u, nativeNetworkDisplay);
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 4u, 0x5809B0u, nativePasswordPoll);
    runtime.registerFunction(0x1C8850, nativeNetworkSeconds);
    runtime.registerFunction(0x1EA000, nativeNetworkCount);
    runtime.registerFunction(0x1F3BCC, traceSnapPacket<0x1F3BCC, sub_001F3BCC_0x1f3bcc>);
    runtime.registerFunction(0x1DC7B8, traceSnapPacket<0x1DC7B8, sub_001DC7B8_0x1dc7b8>);
    runtime.registerFunction(0x1DFDA8, traceSnapPacket<0x1DFDA8, sub_001DFDA8_0x1dfda8>);
    runtime.registerFunction(0x1DF99C, traceSnapPacket<0x1DF99C, sub_001DF99C_0x1df99c>);
#ifdef REO_HAS_DNAS_TAIL_AOT
    // Missing original DNAS exports and their resumptions remain scoped to netdnas id5.
    reo_dnas_tail_aot::install(runtime);
#endif
#ifdef REO_HAS_SLOT_QUERY_AOT
    for (uint32_t entry : {0x814370u, 0x8143E8u, 0x8143F8u})
        runtime.registerOverlayFunction(0x810000u, 0x336F574Du, 4u, 10u, entry,
                                        coop_slot_query_0x814370);
#endif
#ifdef REO_HAS_FREE_MODE_CALLBACK_AOT
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 4u, 0x57B690u,
                                    coop_free_mode_callback_0x57b690);
#endif
#ifdef REO_HAS_VERIFIED_CALLBACKS_AOT
    reo_verified_callback_cluster::install(runtime);
#endif
#ifdef REO_HAS_LOBBY_CALLBACKS_AOT
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 4u, 0x57A6A0u,
                                    coop_lobby_profile_callback_0x57a6a0);
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 4u, 0x57A730u,
                                    coop_lobby_state_callback_0x57a730);
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 4u, 0x585930u,
                                    coop_lobby_choice_callback_0x585930);
#endif
    if (!runtime.hasFunction(0x1B7890u))
        runtime.registerFunction(0x1B7890u, sub_001B7890);
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 3u, 0x6a1390u,zombieFadeDelay);
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 3u, 0x6a13d0u,zombieFadeOut);
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 4u, 0x603320u, nativePlatformStep);
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 4u, 0x609750u,
                                    nativePlatformInformation);
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 4u, 0x58BF10u, nativeAccountPoll);
    runtime.registerOverlayFunction(0x570000u, 0x336F574Du, 4u, 4u, 0x5A15C0u, browserDeactivate);
    runtime.registerOverlayFunction(0x6E0000u, 0x336F574Du, 4u, 6u, 0x732AA0u, httpCompletionByte);
    runtime.registerOverlayFunction(0x6E0000u, 0x336F574Du, 4u, 6u, 0x732AB0u, httpCompletionByte);
    reo_fast_room_load::install(runtime); // instant scenario member reads (room-name screen)
    reo_boot_skip::install(runtime); // Start skips the boot logos, title splash and title movie
    reo_fast_memcard::install(runtime); // memory card saves/loads without the per-tick waits
    reo_fast_network::install(runtime); // Network to the area list without the fixed waits
    reo_online_character_select::install(runtime); // room screens open the full character select
}
} // namespace reo_missing_entries
