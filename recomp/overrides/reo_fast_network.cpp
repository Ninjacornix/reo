// Fast network flow, File #1 and File #2 (REO_FAST_NETWORK=0 disables).
//
// From NETWORK PLAY in the main menu to the area list the original network module spent
// most of its time on fixed waits, not on the network: on a local server ~3 of ~30 s were
// server traffic (File #2, 2026-12-07). Each wait below is cut to the frame where the game
// takes its own next step; the order of the steps, the card writes and every server
// exchange stay original. The lobby (network step 37) is left as it is.
//
//  - Main menu (front-end overlay, a0 = front-end block): NETWORK PLAY confirmed (+0x64 =
//    chosen entry 1) counts +8 down in stage 6 (File #1 20, File #2 50 updates) while a
//    screen transition runs, then 10 in stage 7, before the network mode. Both are cut.
//  - Screen fades. Every network screen fades its windows in and out through the global
//    fade (start File #1 1BC2E0 / File #2 147BE0: a0 direction, a1 colour, a2 updates;
//    stepped once per update, 1BC3A0 / 147CA0; "still fading" 1BC5B0 / 147E70; object
//    3165C0 / 2F5100: +0 state 1 fading / 0 clear / 2 black, +0x10 alpha, +0x14 progress
//    0..1, +0x18 step). Screens wait for its end, so each screen change cost ~0.33 s.
//    While the network flow runs a fade ends where it starts: the state, alpha and
//    progress its last update would set.
//  - Screen transitions (start 1BC1D0 / 147AD0: a0 preset, table 234E30 / 218370 + 16 *
//    (a0 - 1): +0xC start level, +0xD end level, +0xE updates; object 3165E0 / 2F5120:
//    +4 preset, 0 = idle, +0xC colour with the level in its top byte, +0x14 preset
//    pointer; 1BBFA0 / 147830 steps the level each update and sets +4 to 0 on the update
//    that finds it at the end level). In the network flow the level is set to the end
//    level at once, so that next update ends it.
//  - Connection machine (1CA3F0 / 1F5DD0, called through 1C9870 / 1F5250 when its block
//    33C6E0 / 36F250 is in state 1: a0 state, a1 substate, a3 countdown; progress bar
//    target/shown at block +0xC/+0xD): substate 13 counts 150 calls down before its
//    connect call and checks nothing else, and every call raises the shown progress by
//    one toward its target. Both are cut. It runs for "Initializing connection" and again
//    for each login connection.
//  - The network module (605680 / 6154B0, once per frame) advances its screens one
//    substep per update. While the last call changed the module's state, it runs again in
//    the same frame (up to 32 times), so screens that only wait for their own next
//    substep pass in one frame. Not repeated in the lobby (step 37), outside the module's
//    main phase (block +0x108 == 1), or when a call does not return normally. Extra calls
//    see no new pad edges (the pad block's +0x10..+0x1F and the two trigger words are
//    cleared for them and restored), so one press is never taken twice. A countdown alone
//    is not progress, so server timeouts still count once per frame. The account (APP)
//    machine's state is part of the progress key: it handles one message per poll.
//  - Module waits (network step block 6DF150 / 6E9490: +0 step, +1 substep, +2 card
//    state, +4 countdown, +6 second countdown), cut to 1 (never 0: some screens count
//    down before testing for zero, so 0 would become -1 and never end):
//      card messages after a completed card command (card states 2-6);
//      input locks of at most 15 updates on +4 before a screen reads the pad (larger
//      values are server timeouts and stay);
//      File #2 only: the +6 delays of steps 1 and 2, the "Successfully loaded NET file"
//      notice (617120, 90 updates) and the account machine's closing progress bar
//      (state 6.2 raises +0xE0 by 4 per poll and reports done only at 100; File #1 sets
//      100 at once).
//  - Network configuration list (step 6, work *69BCC0 / *6ABF70 while 69BCD8 / 6ABF88 is
//    5: +0x10 cursor, +0x20 stage, +0x24 entries, +0x4C ready): the automatic sign-in
//    always takes entry 2 (the native interface), so the cursor is put there and one
//    confirm press is enough.
// With verboseLogs every change of these state bytes is logged as [NET-FLOW] with its
// time, so a test shows which waits remain.
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace reo_network::native {
bool verboseLogs();
uint64_t nowUs();
}

#if defined(REO_GAME_FILE2)
void o3_006154B0_0x6154b0(uint8_t*, R5900Context*, PS2Runtime*);
void o1_0058D470_0x58d470(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001F5DD0_0x1f5dd0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_00147BE0_0x147be0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_00147AD0_0x147ad0(uint8_t*, R5900Context*, PS2Runtime*);
#else
void o3_00605680_0x605680(uint8_t*, R5900Context*, PS2Runtime*);
void o1_0057F620_0x57f620(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001CA3F0_0x1ca3f0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001BC2E0_0x1bc2e0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001BC1D0_0x1bc1d0(uint8_t*, R5900Context*, PS2Runtime*);
#endif

namespace reo_fast_network {
namespace {

#if defined(REO_GAME_FILE2)
constexpr bool IsFile2 = true;
constexpr uint32_t OverlayBase = 0x58D000;
constexpr uint32_t ModuleEntry = 0x6154B0, MainMenuEntry = 0x58D470;
constexpr uint32_t ConnectionEntry = 0x1F5DD0, FadeEntry = 0x147BE0, TransitionEntry = 0x147AD0;
constexpr auto OriginalModule = o3_006154B0_0x6154b0;
constexpr auto OriginalMainMenu = o1_0058D470_0x58d470;
constexpr auto OriginalConnection = sub_001F5DD0_0x1f5dd0;
constexpr auto OriginalFade = sub_00147BE0_0x147be0;
constexpr auto OriginalTransition = sub_00147AD0_0x147ad0;
constexpr uint32_t NetStep = 0x6E9490;
constexpr uint32_t ConnectionBlock = 0x36F250;
constexpr uint32_t Fade = 0x2F5100, Transition = 0x2F5120;
constexpr uint32_t FrontMenuPointer = 0x5B7D00;
constexpr uint32_t AccountExchange = 0x37C4F0, AccountState = AccountExchange + 0xC;
constexpr uint32_t PadInfoPointer = 0x33C5F8, PadTriggers = 0x300790, PadTriggers2 = 0x3007A8;
constexpr uint32_t ProfileStage = 0x6ABF88, ProfileWork = 0x6ABF70;
constexpr uint32_t LobbyMode = 0x6E32EA;
constexpr uint32_t NetFileContextPointer = 0x6E9450;   // network step block pointer (617120)
#else
constexpr bool IsFile2 = false;
constexpr uint32_t OverlayBase = 0x570000;
constexpr uint32_t ModuleEntry = 0x605680, MainMenuEntry = 0x57F620;
constexpr uint32_t ConnectionEntry = 0x1CA3F0, FadeEntry = 0x1BC2E0, TransitionEntry = 0x1BC1D0;
constexpr auto OriginalModule = o3_00605680_0x605680;
constexpr auto OriginalMainMenu = o1_0057F620_0x57f620;
constexpr auto OriginalConnection = sub_001CA3F0_0x1ca3f0;
constexpr auto OriginalFade = sub_001BC2E0_0x1bc2e0;
constexpr auto OriginalTransition = sub_001BC1D0_0x1bc1d0;
constexpr uint32_t NetStep = 0x6DF150;
constexpr uint32_t ConnectionBlock = 0x33C6E0;
constexpr uint32_t Fade = 0x3165C0, Transition = 0x3165E0;
constexpr uint32_t FrontMenuPointer = 0x5D4898;
constexpr uint32_t AccountExchange = 0x35EB00, AccountState = AccountExchange;   // 1F4220 polls it
constexpr uint32_t PadInfoPointer = 0x2AFFA8, PadTriggers = 0x324210, PadTriggers2 = 0x324228;
constexpr uint32_t ProfileStage = 0x69BCD8, ProfileWork = 0x69BCC0;
constexpr uint32_t LobbyMode = 0;
constexpr uint32_t NetFileContextPointer = 0;
#endif
constexpr uint32_t OverlayMagic = 0x336F574Du;
constexpr uint32_t NetTimer = NetStep + 4, NetDelay = NetStep + 6, NetModal = NetStep + 0x7C;
constexpr uint32_t NetConnectState = NetStep + 0x159, ModulePhase = NetStep + 0x108;
constexpr uint32_t ProgressTarget = ConnectionBlock + 0xC, ProgressShown = ConnectionBlock + 0xD;
constexpr int8_t ConnectWaitSubstate = 13;
constexpr int16_t InputLockLimit = 15;
constexpr uint8_t LobbyStep = 37;

uint16_t half(const uint8_t* rdram, uint32_t at) { uint16_t v; std::memcpy(&v, rdram + at, 2); return v; }
uint32_t word(const uint8_t* rdram, uint32_t at) { uint32_t v; std::memcpy(&v, rdram + at, 4); return v; }
void setHalf(uint8_t* rdram, uint32_t at, uint16_t v) { std::memcpy(rdram + at, &v, 2); }
void setWord(uint8_t* rdram, uint32_t at, uint32_t v) { std::memcpy(rdram + at, &v, 4); }
bool inRam(uint32_t address, uint32_t bytes) { return address >= 0x100000u && address <= 0x2000000u - bytes; }

bool enabled() {
    static const bool on = [] {
        const char* v = std::getenv("REO_FAST_NETWORK");
        return !(v && std::strcmp(v, "0") == 0);
    }();
    return on;
}
void trace(const char* format, ...) {
    static unsigned lines = 0;
    if (lines >= 1500 || !reo_network::native::verboseLogs()) return;
    ++lines;
    char text[320];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    static const uint64_t start = reo_network::native::nowUs();
    std::fprintf(stderr, "[NET-FLOW] t_ms=%llu %s\n",
                 (unsigned long long)((reo_network::native::nowUs() - start) / 1000), text);
}
bool overlay(const uint8_t* rdram, uint32_t id) {
    return word(rdram, OverlayBase) == OverlayMagic && word(rdram, OverlayBase + 4) == id;
}
bool networkOverlay(const uint8_t* rdram) { return overlay(rdram, 4); }
// The network flow's screens: the network overlay loaded (network menus and lobby), or
// the main menu (front-end overlay id 2) leaving with NETWORK PLAY chosen (front-end
// block: +0 screen 1 = main menu, +1 stage 6/7 = leaving, +0xC cursor 1 = NETWORK PLAY).
bool flowScreens(const uint8_t* rdram) {
    if (networkOverlay(rdram)) return true;
    if (!overlay(rdram, 2)) return false;
    const uint32_t front = word(rdram, FrontMenuPointer);
    return inRam(front, 0x10) && rdram[front] == 1 && (rdram[front + 1] == 6 || rdram[front + 1] == 7) &&
           rdram[front + 0xC] == 1;
}
uint8_t netFileState(const uint8_t* rdram) {
    if (!NetFileContextPointer) return 0;
    const uint32_t netFile = word(rdram, NetFileContextPointer);
    return inRam(netFile, 0x190) ? rdram[netFile + 0x161] : uint8_t(0xFF);
}
uint8_t lobbyByte(const uint8_t* rdram, uint32_t offset) { return LobbyMode ? rdram[LobbyMode + offset] : 0; }

// Logs each change of the flow's state bytes (one line per change).
void monitor(const uint8_t* rdram, const char* where) {
    if (!reo_network::native::verboseLogs() || !networkOverlay(rdram)) return;
    const std::array<uint8_t, 16> now{rdram[NetStep], rdram[NetStep + 1], rdram[NetStep + 2], rdram[NetModal],
        rdram[NetConnectState], netFileState(rdram), rdram[ConnectionBlock + 1], rdram[ConnectionBlock + 2],
        rdram[ProgressTarget], lobbyByte(rdram, 0), lobbyByte(rdram, 1), rdram[Fade],
        uint8_t(half(rdram, Transition + 4) != 0), rdram[AccountState], rdram[AccountState + 1],
        rdram[AccountState + 2]};
    static std::array<uint8_t, 16> seen{};
    static bool primed = false;
    if (primed && now == seen) return;
    seen = now; primed = true;
    trace("%s step=%u.%u card=%u modal=%u connect=%u netfile=%u machine=%u.%u progress=%u/%u lobby=%u.%u fade=%u "
          "transition=%u account=%u.%u.%u timer=%d delay=%d cursor=%d countdown=%d", where, now[0], now[1], now[2],
          now[3], now[4], now[5], now[6], now[7], rdram[ProgressShown], now[8], now[9], now[10], now[11], now[12],
          now[13], now[14], now[15], int(int16_t(half(rdram, NetTimer))), int(int16_t(half(rdram, NetDelay))),
          int(int16_t(half(rdram, NetStep + 8))), int(int16_t(half(rdram, ConnectionBlock + 4))));
}

void nativeTransitionStart(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t preset = GPR_U32(ctx, 4), returnPc = GPR_U32(ctx, 31);
    OriginalTransition(rdram, ctx, runtime);
    if (ctx->pc != returnPc || !enabled() || !flowScreens(rdram)) return;
    const uint32_t entry = word(rdram, Transition + 0x14);
    if (!inRam(entry, 0x10) || half(rdram, Transition + 4) == 0) return;
    const uint32_t colour = word(rdram, Transition + 0xC);
    setWord(rdram, Transition + 0xC, (uint32_t(rdram[entry + 0xD]) << 24) | (colour & 0x00FFFFFFu));
    static unsigned cuts = 0;
    if (++cuts <= 100) trace("transition %u: %d updates cut", preset, int(int16_t(half(rdram, Transition + 0x12))));
}
void nativeFadeStart(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t direction = GPR_U32(ctx, 4), updates = GPR_U32(ctx, 6), returnPc = GPR_U32(ctx, 31);
    OriginalFade(rdram, ctx, runtime);
    if (ctx->pc != returnPc || !enabled() || rdram[Fade] != 1 || !flowScreens(rdram)) return;
    const float progress = direction ? 1.0f : 0.0f;
    rdram[Fade] = direction ? 2 : 0;
    rdram[Fade + 0x10] = direction ? 0xFF : 0;
    std::memcpy(rdram + Fade + 0x14, &progress, sizeof(progress));
    static unsigned cuts = 0;
    if (++cuts <= 200) trace("fade %s: %u updates cut", direction ? "out" : "in", updates);
}
void nativeMainMenu(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t front = GPR_U32(ctx, 4), returnPc = GPR_U32(ctx, 31);
    OriginalMainMenu(rdram, ctx, runtime);
    if (ctx->pc != returnPc || !enabled() || !inRam(front, 0x70)) return;
    const uint8_t stage = rdram[front + 1];
    if (rdram[front] != 1 || (stage != 6 && stage != 7) || word(rdram, front + 0x64) != 1) return;
    const int16_t left = int16_t(half(rdram, front + 8));
    if (left > 1) {
        setHalf(rdram, front + 8, 1);
        trace("main menu stage %u: %d updates cut", stage, left - 1);
    }
}
void nativeConnection(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t state = GPR_U32(ctx, 4), substate = GPR_U32(ctx, 5), countdown = GPR_U32(ctx, 7);
    const uint32_t returnPc = GPR_U32(ctx, 31);
    OriginalConnection(rdram, ctx, runtime);
    if (ctx->pc != returnPc || !enabled()) return;
    if (inRam(state, 1) && inRam(substate, 1) && inRam(countdown, 2) && rdram[state] == 1 &&
        int8_t(rdram[substate]) == ConnectWaitSubstate) {
        const int16_t left = int16_t(half(rdram, countdown));
        if (left > 1) {
            setHalf(rdram, countdown, 1);
            trace("connection wait: %d frames cut", left - 1);
        }
    }
    if (rdram[ProgressShown] < rdram[ProgressTarget]) rdram[ProgressShown] = rdram[ProgressTarget];
    monitor(rdram, "connection");
}

// The module's waits; true when one was cut, so the module may take its next step now.
bool cutWaits(uint8_t* rdram) {
    bool cut = false;
    const uint8_t step = rdram[NetStep], sub = rdram[NetStep + 1], card = rdram[NetStep + 2];
    const bool cardMessage = IsFile2
        ? (step == 2 && (sub == 1 || sub == 7)) || (step == 31 && sub == 5) || (step == 48 && sub == 5)
        : (step == 2 && sub == 7) || (step == 31 && sub == 5) || (step == 45 && sub == 5);
    // Screens with an input lock: the warning, the network menu, the account choice,
    // the account selection and the password (File #2 steps 46/48/49 are File #1's 44/45/46).
    const bool inputLock = IsFile2 ? (step == 1 || step == 4 || step == 46 || step == 48 || step == 49)
                                   : (step == 1 || step == 4 || step == 44 || step == 45 || step == 46);
    if (cardMessage && card >= 2 && card <= 6) {
        const int16_t timer = int16_t(half(rdram, NetTimer));
        if (timer > 1) {
            setHalf(rdram, NetTimer, 1);
            trace("card message %u.%u state %u: %d frames cut", step, sub, card, timer - 1);
            cut = true;
        }
    } else if (inputLock) {
        const int16_t timer = int16_t(half(rdram, NetTimer));
        if (timer > 1 && timer <= InputLockLimit) {
            setHalf(rdram, NetTimer, 1);
            trace("input lock %u.%u: %d updates cut", step, sub, timer - 1);
            cut = true;
        }
    }
    if (step == 6 && word(rdram, ProfileStage) == 5) {
        const uint32_t profile = word(rdram, ProfileWork);
        if (inRam(profile, 0x50) && rdram[profile + 0x20] == 1 && rdram[profile + 0x4C] == 1 &&
            rdram[profile + 0x24] > 2 && rdram[profile + 0x10] != 2) {
            trace("configuration list: cursor %u -> 2", rdram[profile + 0x10]);
            rdram[profile + 0x10] = 2;
            cut = true;
        }
    }
    if (IsFile2) {
        if ((step == 1 || step == 2) && sub == 1) {
            const int16_t delay = int16_t(half(rdram, NetDelay));
            if (delay > 1) {
                setHalf(rdram, NetDelay, 1);
                trace("screen delay %u.%u: %d updates cut", step, sub, delay - 1);
                cut = true;
            }
        }
        if ((step == 44 || step == 51) && rdram[AccountState] == 6 && rdram[AccountState + 1] == 2) {
            const int32_t progress = int32_t(word(rdram, AccountExchange + 0xE0));
            if (progress < 100) {
                setWord(rdram, AccountExchange + 0xE0, 100);
                trace("account exchange %u: progress %d -> 100", step, progress);
                cut = true;
            }
        }
        if (NetFileContextPointer) {
            const uint32_t netFile = word(rdram, NetFileContextPointer);
            if (inRam(netFile, 0x190) && int8_t(rdram[netFile + 0x161]) == 0x5A && word(rdram, netFile + 0x16C) == 0x62) {
                const int32_t counter = int32_t(word(rdram, netFile + 0x184));
                if (counter > 1) {
                    setWord(rdram, netFile + 0x184, 1);
                    trace("NET file notice: %d frames cut", counter - 1);
                    cut = true;
                }
            }
        }
    }
    return cut;
}
std::array<uint8_t, 20> moduleKey(const uint8_t* rdram) {
    return {rdram[NetStep], rdram[NetStep + 1], rdram[NetStep + 2], rdram[NetModal], rdram[NetModal + 1],
            rdram[NetConnectState], netFileState(rdram), rdram[ConnectionBlock + 1], rdram[ConnectionBlock + 2],
            rdram[ModulePhase], lobbyByte(rdram, 0), lobbyByte(rdram, 1), rdram[Fade],
            uint8_t(half(rdram, Transition + 4) != 0), rdram[NetStep + 0x11], rdram[AccountState],
            rdram[AccountState + 1], rdram[AccountState + 2], rdram[AccountState + 3], rdram[NetStep + 0x161]};
}
void nativeNetworkModule(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const R5900Context entry = *ctx;
    const uint32_t returnPc = GPR_U32(ctx, 31);
    auto before = moduleKey(rdram);
    OriginalModule(rdram, ctx, runtime);
    if (ctx->pc == returnPc && enabled() && networkOverlay(rdram)) {
        const uint32_t pad = word(rdram, PadInfoPointer);
        const bool padOk = inRam(pad, 0x20);
        std::array<uint8_t, 16> padSaved{};
        uint32_t trigger = 0, trigger2 = 0;
        bool masked = false;
        unsigned extra = 0;
        for (; extra < 32; ++extra) {
            const bool cut = cutWaits(rdram);   // a cut wait lets the module take its next step now
            const auto after = moduleKey(rdram);
            if ((after == before && !cut) || rdram[NetStep] == LobbyStep || rdram[NetStep] == 0 ||
                rdram[ModulePhase] != 1)
                break;
            if (!masked) {
                if (padOk) std::memcpy(padSaved.data(), rdram + pad + 0x10, padSaved.size());
                trigger = word(rdram, PadTriggers); trigger2 = word(rdram, PadTriggers2);
                masked = true;
            }
            if (padOk) std::memset(rdram + pad + 0x10, 0, padSaved.size());
            setWord(rdram, PadTriggers, 0);
            setWord(rdram, PadTriggers2, 0);
            before = after;
            *ctx = entry;
            OriginalModule(rdram, ctx, runtime);
            if (ctx->pc != returnPc) {   // left through the dispatcher: keep that state and stop
                trace("module repeat stopped: left through %08x", ctx->pc);
                break;
            }
        }
        if (masked) {
            if (padOk) std::memcpy(rdram + pad + 0x10, padSaved.data(), padSaved.size());
            setWord(rdram, PadTriggers, trigger);
            setWord(rdram, PadTriggers2, trigger2);
        }
        static unsigned reported = 0;
        if (extra && reported++ < 400)
            trace("module ran %u extra times this frame (step %u.%u)", extra, rdram[NetStep], rdram[NetStep + 1]);
    }
    monitor(rdram, "frame");
}
} // namespace

// Call after all generated (and overlay) registration.
void install(PS2Runtime& runtime) {
    if (!enabled()) {
        std::fprintf(stderr, "[NET-FLOW] fast network flow off (REO_FAST_NETWORK=0)\n");
        return;
    }
    runtime.registerFunction(ConnectionEntry, nativeConnection);
    runtime.registerFunction(FadeEntry, nativeFadeStart);
    runtime.registerFunction(TransitionEntry, nativeTransitionStart);
    runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, 4u, ModuleEntry, nativeNetworkModule);
    runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, 2u, MainMenuEntry, nativeMainMenu);
    std::fprintf(stderr, "[NET-FLOW] fast network flow on (REO_FAST_NETWORK=0 disables)\n");
}
} // namespace reo_fast_network
