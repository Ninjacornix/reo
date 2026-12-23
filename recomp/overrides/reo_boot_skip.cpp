// SPDX-License-Identifier: GPL-3.0-only
// Start skips the boot screens (File #1 and File #2).
//
// 1BC8F0 runs the boot sequence as task substates (+9) with a byte timer (+A).
// Substate 5 starts the background loads (1BC780/1BC880, completion cached in
// 3244D8 by 1BC8B0). Substates 7..11 show the five logo/notice panels for 128
// updates each; they only draw (1BC7B0, 1BB6E0) and set the fade profile.
// Substate 12 polls the cached completion and starts the title frontend only
// once every load is done (1BC2B0, 1B8170). Start during 7..11 jumps to 12, so
// the title still waits for the loads; nothing the panels do is skipped.
//
// The title frontend (BIN\1.DAT, overlay 2) already honours Start, but slowly:
// - The splash (580010, phase +2, halfword timer +8) is shortened to a
//   20-update fade. Start now ends it on the next update (timer 1).
// - The title movie (580110) ignores Start until its prompt phase 3, then
//   fades for 20 updates before its stop. Start now takes the movie's own path
//   for a skip latched with the timer below 2: latch +5C, timer 1, phase 5,
//   stop (5803D0) and its 10-update close delay, then the title menu. During
//   the readiness phases 1-2, Start is latched for that path.
// The movie preparation, readiness wait, stop and close delay stay original.
// Start is bit 8000 of the held pad word 324300, as 57FE80 tests it.
// REO_BOOT_SKIP=0 disables all of it.
//
// File #2: the boot sequence is 1483C0 with the same substates (panels 7..11
// write the next panel id to 300A24, 12 waits for the completion word 300A68);
// the title frontend is overlay id 2 at 58D000 with the splash 599A80 (identical)
// and the movie 599B80 (same phases and fields; its first readiness wait gives
// up after 150 updates instead of 20). Held pad: 300880.
// A latched skip leaves that first wait alone: it already ends once the movie
// reports ready (3974A0 returns 2), and ending it sooner starts the movie
// before its ADX stream is prepared. Stream 0 then never plays again (silent
// menus), and the scenario openings, which wait for it in 13A0A0, stay on a
// black screen.
// Automated launches act as if Start were held at each of these points, so
// nobody has to press it:
// - the launcher's automatic lobby, which signs in and connects to the server
//   by itself (REO_COOP_AUTO_ACCOUNT, network/native/automatic_account.h);
// - the newer launcher's "Start at the main menu" (REO_SKIP_INTRO=1);
// - OUTBREAK_AUTO_SKIP_INTRO=1 (test scripts such as dev-build/netlab; the
//   launcher removes inherited REO_* variables, hence the prefix). Set to 0, it
//   turns the automatic skip off even with the two above.
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "../../network/native/automatic_account.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(REO_GAME_FILE2)
void sub_001483C0_0x1483c0(uint8_t*, R5900Context*, PS2Runtime*);
void o1_00599A80_0x599a80(uint8_t*, R5900Context*, PS2Runtime*);
void o1_00599B80_0x599b80(uint8_t*, R5900Context*, PS2Runtime*);
#else
void sub_001BC8F0_0x1bc8f0(uint8_t*, R5900Context*, PS2Runtime*);
void o1_00580010_0x580010(uint8_t*, R5900Context*, PS2Runtime*);
void o1_00580110_0x580110(uint8_t*, R5900Context*, PS2Runtime*);
#endif

namespace reo_boot_skip {
namespace {
constexpr uint32_t RamBytes = 0x02000000;
#if defined(REO_GAME_FILE2)
constexpr uint32_t BootSequence = 0x1483C0, TitleSplash = 0x599A80, TitleMovie = 0x599B80;
constexpr uint32_t PadHeld = 0x300880, FrontendBase = 0x58D000;
constexpr auto OriginalBoot = sub_001483C0_0x1483c0;
constexpr auto OriginalSplash = o1_00599A80_0x599a80;
constexpr auto OriginalMovie = o1_00599B80_0x599b80;
#else
constexpr uint32_t BootSequence = 0x1BC8F0, TitleSplash = 0x580010, TitleMovie = 0x580110;
constexpr uint32_t PadHeld = 0x324300, FrontendBase = 0x570000;
constexpr auto OriginalBoot = sub_001BC8F0_0x1bc8f0;
constexpr auto OriginalSplash = o1_00580010_0x580010;
constexpr auto OriginalMovie = o1_00580110_0x580110;
#endif
constexpr uint16_t StartButton = 0x8000;
// 1BC8F0 task fields and substates.
constexpr uint32_t BootState = 0x9;
constexpr uint8_t FirstPanel = 7, LastPanel = 11, WaitForLoads = 12;
// Title frontend context fields (57F240 workspace).
constexpr uint32_t Phase = 0x2, Timer = 0x8, SkipLatch = 0x5C;

bool enabled() {
    static const bool value = [] {
        const char* setting = std::getenv("REO_BOOT_SKIP");
        return !(setting && std::strcmp(setting, "0") == 0);
    }();
    return value;
}
bool automatic() {
    static const bool value = [] {
        if (const char* setting = std::getenv("OUTBREAK_AUTO_SKIP_INTRO"); setting && *setting)
            return std::strcmp(setting, "0") != 0;
        if (const char* intro = std::getenv("REO_SKIP_INTRO"); intro && std::strcmp(intro, "1") == 0)
            return true;
        return reo_network::automatic_account::enabled();
    }();
    return value;
}
bool inRam(uint32_t address, uint32_t bytes) {
    return address >= 0x100000 && address < RamBytes && bytes <= RamBytes - address;
}
bool startHeld(const uint8_t* rdram) {
    if (automatic()) return true;
    uint16_t pad;
    std::memcpy(&pad, rdram + PadHeld, sizeof(pad));
    return (pad & StartButton) != 0;
}
int16_t timer(const uint8_t* rdram, uint32_t context) {
    int16_t value;
    std::memcpy(&value, rdram + context + Timer, sizeof(value));
    return value;
}
void setTimer(uint8_t* rdram, uint32_t context, int16_t value) {
    std::memcpy(rdram + context + Timer, &value, sizeof(value));
}
void latchSkip(uint8_t* rdram, uint32_t context) {
    const uint32_t one = 1;
    std::memcpy(rdram + context + SkipLatch, &one, sizeof(one));
}
bool skipLatched(const uint8_t* rdram, uint32_t context) {
    uint32_t value;
    std::memcpy(&value, rdram + context + SkipLatch, sizeof(value));
    return value != 0;
}
void report(const char* what) {
    static unsigned lines = 0;
    if (lines++ < 32) std::fprintf(stderr, "[BOOT-SKIP] %s\n", what);
}

void bootSequence(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t task = GPR_U32(ctx, 4);
    if (enabled() && inRam(task, 0x10) && startHeld(rdram)) {
        const uint8_t state = rdram[task + BootState];
        if (state >= FirstPanel && state <= LastPanel) {
            rdram[task + BootState] = WaitForLoads;
            report("logo/notice panels skipped; title waits for the boot loads");
        }
    }
    OriginalBoot(rdram, ctx, runtime);
}

void titleSplash(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t context = GPR_U32(ctx, 4);
    if (enabled() && inRam(context, 0x60) && rdram[context + Phase] == 1 && timer(rdram, context) > 1 &&
        startHeld(rdram)) {
        setTimer(rdram, context, 1);
        report("title splash skipped");
    }
    OriginalSplash(rdram, ctx, runtime);
}

void titleMovie(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t context = GPR_U32(ctx, 4);
    if (enabled() && inRam(context, 0x60)) {
        const uint8_t phase = rdram[context + Phase];
        const bool start = startHeld(rdram);
        if ((phase == 1 || phase == 2) && start && !skipLatched(rdram, context)) {
            latchSkip(rdram, context);
            report("title movie skip latched before its prompt");
        }
        if (phase == 2 && skipLatched(rdram, context) && timer(rdram, context) > 1)
            setTimer(rdram, context, 1);
        if (phase == 3 && (start || skipLatched(rdram, context)) && timer(rdram, context) > 1) {
            latchSkip(rdram, context);
            setTimer(rdram, context, 1);
            report("title movie skipped (original stop and close delay kept)");
        }
    }
    OriginalMovie(rdram, ctx, runtime);
}
} // namespace

void install(PS2Runtime& runtime) {
    runtime.registerFunction(BootSequence, bootSequence);
    runtime.registerOverlayFunction(FrontendBase, 0x336F574Du, 4u, 2u, TitleSplash, titleSplash);
    runtime.registerOverlayFunction(FrontendBase, 0x336F574Du, 4u, 2u, TitleMovie, titleMovie);
    std::fprintf(stderr, !enabled()   ? "[BOOT-SKIP] disabled by REO_BOOT_SKIP=0\n"
                         : automatic() ? "[BOOT-SKIP] automatic launch: logos, splash and title movie skipped without Start\n"
                                       : "[BOOT-SKIP] Start skips logos, splash and title movie (REO_BOOT_SKIP=0 disables)\n");
}
} // namespace reo_boot_skip
