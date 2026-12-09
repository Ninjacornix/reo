// SPDX-License-Identifier: GPL-3.0-only
// Fast memory card (File #1 and File #2): saves and loads finish without the waits.
//
// The card is a host folder (runtime/memory_card/card_rpc.h) and every libmc2
// file worker is replaced by synchronous file I/O (reo_memory_card.h), so the
// card itself costs no time. The seconds come from how the game paces it:
//
// 1. libmc2 runs each command on its own worker thread (181A28, priority 1, as
//    is the game thread). A producer fills the shared request 279500 and
//    signals the dispatch semaphore (1888A0); the worker only runs once the
//    game thread blocks, at the end of the frame, and the card task serviced
//    by 1C03A0 advances one step per 30 Hz tick (queue, poll, next phase).
//    A five-file save is about twenty commands, roughly 1.5 s of steps.
//    - 1888A0: commands 2..F, all served by the folder service, run at once
//      on the calling thread exactly as the worker's dispatch runs them (same
//      arguments, same status word +8, same completion semaphore; command E
//      gets the same result mapping and metadata copy). The worker stays
//      asleep. Any other command, or a worker that is not the folder service,
//      still goes to the worker thread.
//    - 1C03A0: a one-shot card task (types 2..9: read, preflight, save,
//      commands 3/4, removals, listing) is serviced again within the same call
//      while each call makes progress, so it completes in one tick. The slot
//      scan (type 1) never ends by design and keeps its per-tick pace.
//
// 2. The card screens wait fixed tick counts around the request.
//    - Before polling a request already issued: 20 ticks ("checking") and 60
//      ("saving"/"loading"). The poll still waits for the real result, so the
//      timer is set to 0. Network overlay (o3) timer halfword 6DF154:
//        5FC2D0 profile load   phases 2, 3, 4
//        5FC930 load or repair phases 2, 4
//        5FDE00 profile save   phases 2, 3
//        5FE4F0 slot save      phases 3, 4
//    - Success notices shown after the request completed: 60 to 300 ticks
//      that a button can end only after the first 30 to 60. They are cut to
//      REO_FAST_MEMCARD_NOTICE ticks (default 10, a third of a second):
//        o3 5FC2D0 5/6, 5FC930 5/6, 5FDE00 4, 5FE4F0 5, 5FFB20 7 (6DF1CC),
//        600200 5, 602B40 5 (6DF151);
//        resident autoload 1C2D00 phase 4 and autosave 1C4970 phase 62
//        (UI context +2 phase, +10 counter).
//    Error, retry and yes/no prompts keep their timing. 600200 phases 1 and 3
//    advance only while their timer is still positive; they are not touched.
//
// Saved data is unchanged: same files and bytes, written, flushed and closed
// by the folder service per command, as before. REO_FAST_MEMCARD=0 installs
// none of this.
//
// File #2 links another libmc2 build (dispatcher 12CA58, same opcodes and
// argument lists; request 275080, semaphores 2755A0: +4 dispatch, +8 completion;
// every result 81019FFF becomes 81010002; opcode E goes through the 12FF88
// wrapper with the caller's buffer). Its producers call SignalSema(dispatch)
// directly (114640) instead of a helper like 1888A0, so that call is the hook.
// Card task service 14BEE0 (context 303210, type 3032DC, the same ten task
// types). Screen waits ported (state block = File #1 + A340): the profile save
// 611330 (5FDE00) and the NET file management screen 611BC0 (5FFB20: modal phase
// 6E950C, phase 7 = a 150-tick success notice). File #2 shows "Successfully loaded
// NET file" from another state machine, 617120, for 90 ticks (netFileNotice). The
// other File #1 screens and the resident notices have no matching File #2 code
// and are not ported.
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "reo_memory_card.h"
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#if defined(REO_GAME_FILE2)
void sub_00114640_0x114640(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0014BEE0_0x14bee0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_00611330_0x611330(uint8_t*, R5900Context*, PS2Runtime*);
void o3_00611BC0_0x611bc0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_00617120_0x617120(uint8_t*, R5900Context*, PS2Runtime*);
#else
void sub_001888A0_0x1888a0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001C03A0_0x1c03a0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001C2D00_0x1c2d00(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001C4970_0x1c4970(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005FC2D0_0x5fc2d0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005FC930_0x5fc930(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005FDE00_0x5fde00(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005FE4F0_0x5fe4f0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005FFB20_0x5ffb20(uint8_t*, R5900Context*, PS2Runtime*);
void o3_00600200_0x600200(uint8_t*, R5900Context*, PS2Runtime*);
void o3_00602B40_0x602b40(uint8_t*, R5900Context*, PS2Runtime*);
#endif

namespace ps2_syscalls {
bool hleSignalSema(uint32_t semaId);
}

namespace reo_fast_memcard {
namespace {
using Function = void (*)(uint8_t*, R5900Context*, PS2Runtime*);
constexpr uint32_t RamBytes = 0x02000000;
#if defined(REO_GAME_FILE2)
constexpr bool File2 = true;
constexpr uint32_t Request = 0x275080;
constexpr uint32_t RequestPath = Request + 0x41C, RequestPath2 = Request + 0x49C;
constexpr uint32_t DispatchSemaId = 0x2755A4, CompletionSemaId = 0x2755A8;
constexpr uint32_t MetadataScratch = 0, MetadataScratchBytes = 0x200;   // unused: E writes to the caller's buffer
constexpr uint32_t ScanTask = 1, LastOneShotTask = 9;
constexpr uint32_t TaskContext = 0x303210, TaskContextBytes = 0xD0, TaskType = 0x3032DC;
constexpr int MaxStepsPerCall = 256;
constexpr uint32_t TaskService = 0x14BEE0;
constexpr auto OriginalTaskService = sub_0014BEE0_0x14bee0;
constexpr uint32_t SharedPhase = 0x6E9491, NestedPhase = 0x6E9492, ModalPhase = 0x6E950C;
constexpr uint32_t ScreenTimer = 0x6E9494;
constexpr uint32_t ScreenOverlayBase = 0x58D000;
#else
constexpr bool File2 = false;

// libmc2 shared request: +0 handle, +4 opcode, +8 status, +C..+18 arguments,
// +41C and +49C paths. Semaphore ids as 180B88 stores them.
constexpr uint32_t Request = 0x279500;
constexpr uint32_t RequestPath = Request + 0x41C, RequestPath2 = Request + 0x49C;
constexpr uint32_t CompletionSemaId = 0x279A28, DispatchSemaId = 0x28B8C4;
// Command E's metadata area: the worker passes its own stack frame. Here the
// bottom of the worker's 0xC000-byte stack (279A40), which it never reaches.
constexpr uint32_t MetadataScratch = 0x279A40, MetadataScratchBytes = 0x200;
constexpr uint32_t ScanTask = 1, LastOneShotTask = 9;
// Card task context 326C50 (AC bytes); task type at 326CE8.
constexpr uint32_t TaskContext = 0x326C50, TaskContextBytes = 0xAC, TaskType = 0x326CE8;
constexpr int MaxStepsPerCall = 256;
constexpr uint32_t TaskService = 0x1C03A0;
constexpr auto OriginalTaskService = sub_001C03A0_0x1c03a0;

// Network overlay (o3, id 4) card screens.
constexpr uint32_t SharedPhase = 0x6DF151, NestedPhase = 0x6DF152, ModalPhase = 0x6DF1CC;
constexpr uint32_t ScreenTimer = 0x6DF154;
constexpr uint32_t ScreenOverlayBase = 0x570000;
#endif
// Resident card UI context: +2 phase, +10 counter.
constexpr uint32_t UiPhase = 0x2, UiCounter = 0x10;

bool enabled() {
    static const bool value = [] {
        const char* setting = std::getenv("REO_FAST_MEMCARD");
        return !(setting && std::strcmp(setting, "0") == 0);
    }();
    return value;
}
// Per-event diagnostic lines: only with the launcher's Developer "Transport log"
// option (REO_NET_TRACE) or OUTBREAK_DEBUG_LOGS=1, like the netcode traces.
bool verbose() {
    static const bool value = [] {
        const char* trace = std::getenv("REO_NET_TRACE");
        const char* debug = std::getenv("OUTBREAK_DEBUG_LOGS");
        if (debug && *debug) return std::strcmp(debug, "0") != 0;   // an explicit choice wins
#ifdef OUTBREAK_TEST_BUILD
        (void)trace;
        return true;   // test builds handed to testers log by default
#else
        return trace && *trace && std::strcmp(trace, "0") != 0;
#endif
    }();
    return value;
}
int noticeTicks() {
    static const int value = [] {
        const char* setting = std::getenv("REO_FAST_MEMCARD_NOTICE");
        const int ticks = setting && *setting ? std::atoi(setting) : 10;
        // At least 1: some notices only close when their counter reaches 0.
        return ticks < 1 ? 1 : ticks > 600 ? 600 : ticks;
    }();
    return value;
}
void report(const char* format, ...) {
    static std::atomic<unsigned> lines{0};
    if (lines.fetch_add(1, std::memory_order_relaxed) >= 96)
        return;
    std::va_list args;
    va_start(args, format);
    std::fputs("[FAST-MEMCARD] ", stderr);
    std::vfprintf(stderr, format, args);
    std::fputc('\n', stderr);
    va_end(args);
}

uint32_t load32(const uint8_t* rdram, uint32_t address) {
    uint32_t value;
    std::memcpy(&value, rdram + address, sizeof(value));
    return value;
}
void store32(uint8_t* rdram, uint32_t address, uint32_t value) {
    std::memcpy(rdram + address, &value, sizeof(value));
}
int16_t load16(const uint8_t* rdram, uint32_t address) {
    int16_t value;
    std::memcpy(&value, rdram + address, sizeof(value));
    return value;
}
void store16(uint8_t* rdram, uint32_t address, int16_t value) {
    std::memcpy(rdram + address, &value, sizeof(value));
}
// Guest pointer to RAM offset, or false when [address, address + bytes) is not RAM.
bool ram(uint32_t address, uint32_t bytes, uint32_t& offset) {
    offset = address & 0x1FFFFFFFu;
    return offset < RamBytes && bytes <= RamBytes - offset;
}

// ---- 1. libmc2 commands on the calling thread ---------------------------------

// Folder-service worker for each opcode 2..F, as the worker's table 241620
// (File #2: 243B20) routes them.
struct Worker {
    uint32_t address;
    Function expected;
};
const Worker* folderWorker(uint32_t opcode) {
    using namespace reo::mc2;
    constexpr const Workers& W = File2 ? File2Workers : File1Workers;
    static const Worker table[] = {
        {W.info, &reo::mc2::info},                           // 2
        {W.format16, &reo::mc2::format<16>},                 // 3
        {W.format17, &reo::mc2::format<17>},                 // 4
        {W.read, &reo::mc2::data<false>},                    // 5
        {W.write, &reo::mc2::data<true>},                    // 6
        {W.create, &reo::mc2::create},                       // 7 file (attributes 8417)
        {W.remove, &reo::mc2::remove},                       // 8
        {W.rename, &reo::mc2::rename},                       // 9
        {W.directory, &reo::mc2::directory},                 // A
        {W.create, &reo::mc2::create},                       // B directory (attributes 8427)
        {W.chdir, &reo::mc2::chdir},                         // C
        {W.chmod, &reo::mc2::chmod},                         // D
        {W.stat, File2 ? &reo::mc2::statWrapper : &reo::mc2::stat}, // E
        {W.space, &reo::mc2::space},                         // F
    };
    return opcode >= 2 && opcode <= 0xF ? &table[opcode - 2] : nullptr;
}

// One pass of the worker's dispatch (181A28) for the queued command. Returns
// false, having done nothing, when the command is not one of the folder
// service's or its worker has been replaced by something else.
bool runQueuedCommand(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t opcode = load32(rdram, Request + 4);
    const Worker* worker = folderWorker(opcode);
    if (!worker || runtime->lookupFunction(worker->address) != worker->expected)
        return false;
    const uint32_t handle = load32(rdram, Request), argC = load32(rdram, Request + 0xC),
                   arg10 = load32(rdram, Request + 0x10), arg14 = load32(rdram, Request + 0x14),
                   arg18 = load32(rdram, Request + 0x18);
    R5900Context call = *ctx; // the caller's registers stay as they are
    R5900Context* c = &call;
    SET_GPR_U32(c, 4, handle);
    switch (opcode) {
        case 2: SET_GPR_U32(c, 5, argC); break;
        case 3: case 4: break;
        case 5: case 6:
            SET_GPR_U32(c, 5, RequestPath); SET_GPR_U32(c, 6, argC);
            SET_GPR_U32(c, 7, arg10); SET_GPR_U32(c, 8, arg14);
            break;
        case 7: case 0xB: case 0xC:
            SET_GPR_U32(c, 5, RequestPath); SET_GPR_U32(c, 6, argC);
            break;
        case 8: case 0xF: SET_GPR_U32(c, 5, RequestPath); break;
        case 9: SET_GPR_U32(c, 5, RequestPath); SET_GPR_U32(c, 6, RequestPath2); break;
        case 0xA:
            SET_GPR_U32(c, 5, RequestPath); SET_GPR_U32(c, 6, argC); SET_GPR_U32(c, 7, arg10);
            SET_GPR_U32(c, 8, arg14); SET_GPR_U32(c, 9, arg18);
            break;
        case 0xD: SET_GPR_U32(c, 5, RequestPath); SET_GPR_U32(c, 6, argC & 0xFFFFu); break;
        case 0xE:
            if (File2) { SET_GPR_U32(c, 5, RequestPath); SET_GPR_U32(c, 6, argC); break; }
            std::memset(rdram + MetadataScratch, 0, MetadataScratchBytes);
            SET_GPR_U32(c, 5, RequestPath); SET_GPR_U32(c, 6, MetadataScratch);
            SET_GPR_U32(c, 7, 0); SET_GPR_U32(c, 8, 0);
            break;
    }
    SET_GPR_U32(c, 31, 0);
    call.pc = worker->address;
    worker->expected(rdram, c, runtime);
    uint32_t status = GPR_U32(c, 2);
    if (File2 && status == 0x81019FFFu)
        status = 0x81010002u;   // 12CC38, after every opcode
    if (!File2 && opcode == 0xE) {
        // 181C34..181CB0: found -> 0, 81019FFF -> 81010002, then the metadata
        // copy into the caller's output, whatever the status.
        if (status == 0x81010011u)
            status = 0;
        if (status == 0x81019FFFu)
            status = 0x81010002u;
        uint32_t out;
        if (argC && ram(argC, 0x18 + 0x1C0, out)) {
            const uint8_t* entry = rdram + MetadataScratch;
            std::memcpy(rdram + out, entry + 0x8, 8);
            std::memcpy(rdram + out + 0x8, entry + 0x18, 8);
            std::memcpy(rdram + out + 0x10, entry + 0x4, 4);
            std::memcpy(rdram + out + 0x14, entry + 0x0, 2);
            const uint8_t* name = entry + 0x40;
            const size_t length = strnlen(reinterpret_cast<const char*>(name), MetadataScratchBytes - 0x41);
            std::memcpy(rdram + out + 0x18, name, length + 1);
        }
    }
    store32(rdram, Request + 8, status);
    if (!ps2_syscalls::hleSignalSema(load32(rdram, CompletionSemaId)))
        report("command %X: completion semaphore %u not signalled", opcode,
               load32(rdram, CompletionSemaId));
    return true;
}

#if defined(REO_GAME_FILE2)
// SignalSema (114640): the File #2 producers signal the dispatch semaphore here.
void signalDispatch(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (GPR_U32(ctx, 4) == load32(rdram, DispatchSemaId) && runQueuedCommand(rdram, ctx, runtime)) {
        SET_GPR_U32(ctx, 2, GPR_U32(ctx, 4));   // as SignalSema on success: the id
        ctx->pc = GPR_U32(ctx, 31);
        return;
    }
    sub_00114640_0x114640(rdram, ctx, runtime);
}
#else
// 1888A0 signal_shared_libmc2_work_dispatch_semaphore (tail SignalSema(28B8C4)).
void signalDispatch(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (runQueuedCommand(rdram, ctx, runtime)) {
        // As the original's SignalSema: a0 = id, v0 = id on success.
        const uint32_t dispatch = load32(rdram, DispatchSemaId);
        SET_GPR_U32(ctx, 3, 0x42);
        SET_GPR_U32(ctx, 4, dispatch);
        SET_GPR_U32(ctx, 2, dispatch);
        ctx->pc = GPR_U32(ctx, 31);
        return;
    }
    sub_001888A0_0x1888a0(rdram, ctx, runtime);
}
#endif

// 1C03A0 service_card_profile_task: one-shot tasks run to completion while they progress.
void serviceTask(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t returnAddress = GPR_U32(ctx, 31);
    OriginalTaskService(rdram, ctx, runtime);
    const uint32_t started = load32(rdram, TaskType);
    int steps = 0;
    std::array<uint8_t, TaskContextBytes + 0x10> before{}, after{};
    auto snapshot = [&](std::array<uint8_t, TaskContextBytes + 0x10>& state) {
        std::memcpy(state.data(), rdram + TaskContext, TaskContextBytes);
        std::memcpy(state.data() + TaskContextBytes, rdram + Request, 0x10);
    };
    while (ctx->pc == returnAddress && steps < MaxStepsPerCall) {
        const uint32_t task = load32(rdram, TaskType);
        if (task <= ScanTask || task > LastOneShotTask)
            break;
        snapshot(before);
        ctx->pc = TaskService;
        OriginalTaskService(rdram, ctx, runtime);
        ++steps;
        snapshot(after);
        if (before == after)
            break; // waiting on something real; the next tick continues
    }
    // A task waiting across ticks costs one idle extra call per tick; only report work.
    const bool finished = load32(rdram, TaskType) == 0;
    if (verbose() && (steps > 1 || (steps == 1 && finished)))
        report("card task %u: %d extra steps this tick, %s", started, steps, finished ? "finished" : "still pending");
}

// ---- 2. Screen waits ------------------------------------------------------------

void clampTimer(uint8_t* rdram, uint32_t address, int16_t limit, const char* screen, uint8_t phase) {
    const int16_t timer = load16(rdram, address);
    if (timer <= limit)
        return;
    store16(rdram, address, limit);
    if (verbose()) report("%s phase %X: wait %d -> %d ticks", screen, phase, timer, limit);
}

constexpr uint8_t None = 0xFF;
struct Screen {
    uint32_t entry;
    Function original;
    uint32_t phase;
    uint8_t poll[3];
    uint8_t notice[2];
    const char* name;
};
const Screen Screens[] = {
#if defined(REO_GAME_FILE2)
    {0x611330, o3_00611330_0x611330, NestedPhase, {2, 3, None}, {4, None}, "o3 profile save 611330"},
    {0x611BC0, o3_00611BC0_0x611bc0, ModalPhase, {None, None, None}, {7, None}, "o3 NET file 611BC0"},
#else
    {0x5FC2D0, o3_005FC2D0_0x5fc2d0, NestedPhase, {2, 3, 4}, {5, 6}, "o3 profile load 5FC2D0"},
    {0x5FC930, o3_005FC930_0x5fc930, NestedPhase, {2, 4, None}, {5, 6}, "o3 load/repair 5FC930"},
    {0x5FDE00, o3_005FDE00_0x5fde00, NestedPhase, {2, 3, None}, {4, None}, "o3 profile save 5FDE00"},
    {0x5FE4F0, o3_005FE4F0_0x5fe4f0, NestedPhase, {3, 4, None}, {5, None}, "o3 slot save 5FE4F0"},
    {0x5FFB20, o3_005FFB20_0x5ffb20, ModalPhase, {None, None, None}, {7, None}, "o3 NET file 5FFB20"},
    {0x600200, o3_00600200_0x600200, NestedPhase, {None, None, None}, {5, None}, "o3 main profile load 600200"},
    {0x602B40, o3_00602B40_0x602b40, SharedPhase, {None, None, None}, {5, None}, "o3 profile rename 602B40"},
#endif
};

template <size_t Index> void screen(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const Screen& s = Screens[Index];
    s.original(rdram, ctx, runtime);
    const uint8_t phase = rdram[s.phase];
    for (uint8_t poll : s.poll)
        if (poll != None && phase == poll)
            clampTimer(rdram, ScreenTimer, 0, s.name, phase);
    for (uint8_t notice : s.notice)
        if (notice != None && phase == notice)
            clampTimer(rdram, ScreenTimer, static_cast<int16_t>(noticeTicks()), s.name, phase);
}

// Resident card UI handlers (a0 = UI context): success notice counter.
template <Function Original, int8_t NoticePhase>
void residentNotice(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t context = GPR_U32(ctx, 4);
    Original(rdram, ctx, runtime);
    uint32_t offset;
    if (!ram(context, 0x40, offset) || static_cast<int8_t>(rdram[offset + UiPhase]) != NoticePhase)
        return;
    const int32_t counter = static_cast<int32_t>(load32(rdram, offset + UiCounter));
    if (counter <= noticeTicks())
        return;
    store32(rdram, offset + UiCounter, static_cast<uint32_t>(noticeTicks()));
    if (verbose()) report("resident card UI phase %X: notice %d -> %d ticks", static_cast<uint8_t>(NoticePhase), counter,
           noticeTicks());
}

#if defined(REO_GAME_FILE2)
// File #2 NET file load (o3 617120, context pointer 6E9450): once the file is read,
// state 0x5A (+161) shows message 0x62 "Successfully loaded NET file from the memory
// card ..." (+16C) while a 90-tick counter (+184) runs down; no button ends it,
// and at 0 the network setup continues. The counter is cut to the notice ticks.
constexpr uint32_t NetFileContextPointer = 0x6E9450;
constexpr uint32_t NetFileState = 0x161, NetFileMessage = 0x16C, NetFileCounter = 0x184;
constexpr int8_t NetFileNoticeState = 0x5A;
constexpr uint32_t NetFileLoadedMessage = 0x62;
void netFileNotice(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    o3_00617120_0x617120(rdram, ctx, runtime);
    const uint32_t context = load32(rdram, NetFileContextPointer);
    uint32_t offset;
    if (context < 0x100000u || !ram(context, NetFileCounter + 4, offset) ||
        static_cast<int8_t>(rdram[offset + NetFileState]) != NetFileNoticeState ||
        load32(rdram, offset + NetFileMessage) != NetFileLoadedMessage)
        return;
    const int32_t counter = static_cast<int32_t>(load32(rdram, offset + NetFileCounter));
    if (counter <= noticeTicks())
        return;
    store32(rdram, offset + NetFileCounter, static_cast<uint32_t>(noticeTicks()));
    if (verbose()) report("o3 NET file loaded 617120: notice %d -> %d ticks", counter, noticeTicks());
}
#endif

template <size_t... Index> void installScreens(PS2Runtime& runtime, std::index_sequence<Index...>) {
    (runtime.registerOverlayFunction(ScreenOverlayBase, 0x336F574Du, 4u, 4u, Screens[Index].entry, screen<Index>), ...);
}
} // namespace

void install(PS2Runtime& runtime) {
    if (!enabled()) {
        std::fprintf(stderr, "[FAST-MEMCARD] disabled by REO_FAST_MEMCARD=0\n");
        return;
    }
#if defined(REO_GAME_FILE2)
    runtime.registerFunction(0x114640, signalDispatch);
    runtime.registerFunction(TaskService, serviceTask);
    runtime.registerOverlayFunction(ScreenOverlayBase, 0x336F574Du, 4u, 4u, 0x617120, netFileNotice);
#else
    runtime.registerFunction(0x1888A0, signalDispatch);
    runtime.registerFunction(TaskService, serviceTask);
    runtime.registerFunction(0x1C2D00, residentNotice<sub_001C2D00_0x1c2d00, 4>);
    runtime.registerFunction(0x1C4970, residentNotice<sub_001C4970_0x1c4970, 0x62>);
#endif
    installScreens(runtime, std::make_index_sequence<sizeof(Screens) / sizeof(Screens[0])>{});
    std::fprintf(stderr,
                 "[FAST-MEMCARD] card commands run at once, card tasks finish in one tick, success "
                 "notices %d ticks (REO_FAST_MEMCARD=0 disables, REO_FAST_MEMCARD_NOTICE=<ticks>)\n",
                 noticeTicks());
}
} // namespace reo_fast_memcard
