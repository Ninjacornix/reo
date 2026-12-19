#if defined(REO_GAME_FILE1) || defined(REO_GAME_FILE2)
#include "overrides/reo_cheats.h"
#include "../runtime/audio/host_bridge.h"
#include "overrides/reo_subtitles.h"
#include "overrides/reo_audio.h"
#endif
#if defined(REO_GAME_FILE1)
#include "overrides/reo_mods.h"
#include "overrides/reo_rumble.h"
#endif
#if defined(REO_GAME_FILE2)
#include "overrides/reo_mods_file2.h"
#endif
#if defined(REO_GAME_FILE1) || defined(REO_GAME_FILE2)
#include "overrides/reo_widescreen.h"
#endif
#if defined(REO_HAVE_GPU_PARENT_NATURAL_HOOKS) && defined(REO_GAME_FILE1)
#include "natural_dispatch.h"
#endif
#include "gs_priv_atomic.h"
#include "runtime/assets/executable_strings.h"
#ifdef __APPLE__
#include "runtime/core/macos_run_control.h"
#include "runtime/input/macos_input.h"
#endif
#if defined(__linux__)
// Signal-driven shutdown and live audio/subtitle settings are plain POSIX; Linux shares them.
#include "runtime/core/macos_run_control.h"
// GLFW 3.4 (bundled with raylib 5.5) would pick Wayland when available; the Vulkan
// presenter attaches to an X11 window, which XWayland provides on Wayland desktops.
extern "C" void glfwInitHint(int hint, int value);
#endif

#include "gs_backend_route.h"
#if __has_include("ps2_codegen_features.h")
#include "ps2_codegen_features.h"
#else
#define REO_GENERATED_SOURCE_AUDIT 0
#endif

#include "vu_specialized_route.h"

#include "vu_native_geometry_route.h"

#include "vu_program_collection.h"

#include "vif_launch_overhead.h"

#include "overrides/reo_game_clock_observer.h"
#include "overrides/reo_performance.h"
#include "overrides/reo_cri_server_observer.h"
#include "overrides/reo_cd_async.h"
#if defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_GAMEPLAY_SAVE) && REO_BUILD_NATIVE_GAMEPLAY_SAVE
#include "overrides/native_gameplay/save_session.hpp"
#endif
#if defined(REO_BUILD_NATIVE_ROOM_CAMERA) && REO_BUILD_NATIVE_ROOM_CAMERA
#include "overrides/native_camera/room_camera_adapter.hpp"
#include "overrides/native_gameplay/analog_control_adapter.hpp"
#if defined(REO_BUILD_NATIVE_ROOM_CAMERA) && REO_BUILD_NATIVE_ROOM_CAMERA && !defined(REO_GAME_FILE2)
// recomp/overrides/native_gameplay/input_adapter.cpp (declared here, no header).
namespace reo::native::input_adapter { bool install_before_run(PS2Runtime&, bool native) noexcept; }
#endif
#endif
#include <chrono>
#include <cstdio>
#include <cstring>
namespace reo_game_rate {
// REO_GAME_RATE=60: see the install in main. Per edition: frame-step byte (log2 vblanks per
// update), requested/live flip interval, total vblank counter, per-update service and the two
// frame waits (DMA done, vsync loop). File #2 sets step and interval together in 13ADE0.
#if defined(REO_GAME_FILE2)
constexpr uint32_t step_at = 0x30094c, interval_at = 0x358958, live_interval_at = 0x358954, vblanks_at = 0x34d0c8;
constexpr uint32_t service_at = 0x1edcb0, dma_wait_at = 0x1ddd10, frame_end_at = 0x1efa50;
constexpr const char* serial = "SLUS-20984";
#else
constexpr uint32_t step_at = 0x3243cc, interval_at = 0x29fa08, live_interval_at = 0x29fa04, vblanks_at = 0x294170;
constexpr uint32_t service_at = 0x19f6c0, dma_wait_at = 0x18d650, frame_end_at = 0x1a90b0;
constexpr const char* serial = "SLUS-20765";
#endif
inline PS2Runtime::RecompiledFunction previous = nullptr, dma_wait = nullptr, frame_end = nullptr;
// Diagnostics: where an update's host time goes (work, 18D650 DMA-done wait, 1A90B0 vsync wait).
inline std::chrono::steady_clock::time_point last_start{};
inline double work_ms = 0, dma_ms = 0, end_ms = 0;
inline uint32_t updates = 0, last_vblanks = 0, update_vblank = 0, fast_steps = 0, slow_steps = 0;
inline double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}
inline void timed_dma_wait(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    const auto t = std::chrono::steady_clock::now();
    dma_wait(ram, ctx, runtime);
    dma_ms += ms_since(t);
}
inline void timed_frame_end(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    const auto t = std::chrono::steady_clock::now();
    frame_end(ram, ctx, runtime);
    end_ms += ms_since(t);
}
inline void service(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    const auto now = std::chrono::steady_clock::now();
    if (last_start.time_since_epoch().count()) work_ms += std::chrono::duration<double, std::milli>(now - last_start).count();
    last_start = now;
    if (++updates % 300 == 0) {
        uint32_t vblanks;
        std::memcpy(&vblanks, ram + vblanks_at, 4);
        std::fprintf(stderr,
            "[GAME-RATE-STATS] updates=300 vblanks=%u avg_update_ms=%.2f avg_dma_wait_ms=%.2f avg_vsync_wait_ms=%.2f\n",
            vblanks - last_vblanks, work_ms / 300, dma_ms / 300, end_ms / 300);
        last_vblanks = vblanks; work_ms = dma_ms = end_ms = 0;
        std::fprintf(stderr, "[GAME-RATE-STATS] steps: one-vblank=%u two-or-more=%u\n", fast_steps, slow_steps);
        fast_steps = slow_steps = 0;
    }
    // Adaptive step: the update that starts now counts the vblanks the previous one took.
    // One vblank -> step 0 (60 Hz); two or more -> step 1 (the original 30 Hz step), so game
    // time stays real time when rendering cannot keep up.
    uint32_t vblank_now;
    std::memcpy(&vblank_now, ram + vblanks_at, 4);
    const uint32_t elapsed = vblank_now - update_vblank;
    update_vblank = vblank_now;
    const bool fast = elapsed <= 1;
    (fast ? fast_steps : slow_steps)++;
    ram[step_at] = fast ? 0 : 1;
    // Flip interval: the vblank handler 19F600 flips when (vblanks since flip) > interval and
    // the frame is ready; game init 1BAEC0 requests interval 1 via 1A0CF0 (0x29FA08, copied to
    // 0x29FA04 at each flip). Interval 0 flips every vblank.
    const uint32_t zero = 0;
    std::memcpy(ram + interval_at, &zero, 4);
    std::memcpy(ram + live_interval_at, &zero, 4);
    previous(ram, ctx, runtime);
}
}
#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_HOST_MOVIE) && REO_BUILD_NATIVE_HOST_MOVIE
#include "overrides/native_host_movie/runtime_adapter.h"
#endif
#if defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_MOVIE_POSITION) && REO_BUILD_NATIVE_MOVIE_POSITION
#include "overrides/native_movie_position/runtime_adapter.h"
#endif
#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_RESOURCE_READS)
#include "overrides/native_resource_reads/runtime_adapter.h"
#endif
#if defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_ADX_BLOCK)
#include "overrides/native_adx_block/runtime_adapter.h"
#endif
#if defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_ADX_STEREO) && REO_BUILD_NATIVE_ADX_STEREO
#include "overrides/native_adx_stereo/runtime_adapter.h"
#endif
#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_PCM) && REO_BUILD_NATIVE_PCM
#include "ps2_syscalls.h"
#include "overrides/native_pcm/runtime_adapter.h"
#if !defined(PS2_RUNTIME_HAS_DTX_LAYOUT_SNAPSHOT) || !PS2_RUNTIME_HAS_DTX_LAYOUT_SNAPSHOT
#error Native PCM requires the matching observed-layout dependency snapshot
#endif
#endif
#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_AUDIO) && REO_BUILD_NATIVE_AUDIO
#include "overrides/native_sound_ram/composite_backend.h"
#include "overrides/native_sound_ram/build_identity.h"
#if !defined(REO_BUILD_NATIVE_RESOURCE_OWNER) || !REO_BUILD_NATIVE_RESOURCE_OWNER || !defined(REO_BUILD_NATIVE_SOUND_RAM_CAPTURE) || REO_BUILD_NATIVE_SOUND_RAM_CAPTURE < 2
#error Complete native audio requires the coordinated writer and native CD configuration cohort
#endif
#if defined(REO_BUILD_NATIVE_PCM) && REO_BUILD_NATIVE_PCM
#error Choose one complete native audio backend candidate
#endif
#endif
#include "overrides/reo_display_probe.h"
#include "overrides/reo_display_sync.h"

#include "overrides/actor_first_nonfinite.h"
#include "overrides/ground_query_origin.h"
#include "overrides/reo_gpu_movie_boundary.h"
#if defined(REO_GAME_FILE1) || defined(REO_GAME_FILE2)
#include "overrides/movie_join_observer.h"
#endif
#include "overrides/reo_memory_card.h"

#include "reo_vu_specialized.h"

#ifdef REO_HAVE_PARALLEL_GS

#include "parallel_backend.h"
#include "enrollment/installer.hpp"
namespace gs_backend_bridge {
void publishPrivilegedReset(const Privileged&);
}
#if defined(_WIN32) && (defined(REO_GAME_FILE1) || defined(REO_GAME_FILE2))
#include "movie_runtime/native_movie_game.h"
#endif

#endif

/*

 * REO Bootstrap — Main entry point for running recompiled RE Outbreak

 *

 * Supports both games:

 *   - RE Outbreak File #1 (SLUS-20765): 3,209 recompiled functions

 *   - RE Outbreak File #2 (SLUS-20984): 3,525 recompiled functions

 *

 * Build: compile all generated .cpp files + this bootstrap against

 *        PS2Recomp's runtime library.

 *

 * Usage:

 *   reo_recomp --game file1   (or --game file2)

 *   reo_recomp --elf <path> --data <path>   (manual override)

 */

#include "ps2_runtime.h"

#include "ps2_debug_panel.h"

#include "ps2_recompiled_functions.h"

#include "game_overrides.h"

#include <cstdio>

#include <cstdlib>

#include <cstring>

#include <string>

#include <vector>

#include <filesystem>
#include <fstream>
#include "gpu_display_transport.h"
#include "raylib.h"

#include <chrono>

namespace fs = std::filesystem;

// Function registration — defined in each game's generated register_functions.cpp

// The active build target (file1 or file2) provides the implementation.

extern void registerAllFunctions(PS2Runtime& runtime);
#if defined(REO_GAME_FILE1)
namespace reo_irq_integer {
void installActualOriginalCpuIrqGameReceiver(PS2Runtime&);
}
#endif
namespace reo_missing_entries {
void install(PS2Runtime& runtime);
}
namespace reo_file2_network {
void install(PS2Runtime& runtime);
}
extern bool ReoInstallPaletteOriginObserver(PS2Runtime& runtime);
#if defined(REO_GAME_FILE1)
extern bool ReoInstallPaletteParentFrontierObserver(PS2Runtime& runtime);
#endif

// Overlay function registration — runtime-loaded code dumped from PCSX2

extern void registerOverlayFunctions(PS2Runtime& runtime);

#ifdef REO_HAVE_OVL

extern void reoRegisterOverlays(PS2Runtime& runtime); // recomp/config/output_ovl (BIN/*.DAT)

#endif

#ifdef REO_HAVE_EXTRA

extern void reoRegisterExtraFunctions(PS2Runtime& runtime); // recomp/config/output_extra

#endif

extern void reoPad2Stop(); // overrides/reo_hw_bridge.cpp

extern void
reoDebugPanelText(std::string& out); // overrides/reo_hw_bridge.cpp, see ps2_debug_panel.h

struct GameDef {

    const char* name;

    const char* elf_name;

    const char* serial;

    const char* default_data;

    uint32_t entry_point;
};

// Serial of the game this build's movie addresses (reo_movie_game_addresses.h) describe.
#if defined(REO_GAME_FILE2)
#define REO_MOVIE_SERIAL "SLUS-20984"
#else
#define REO_MOVIE_SERIAL "SLUS-20765"
#endif

static const GameDef s_games[] = {

    {"Resident Evil Outbreak", "SLUS_207.65", "SLUS-20765", "game_data", 0x00100008},

    {"Resident Evil Outbreak: File #2", "SLUS_209.84", "SLUS-20984", "game_data_file2", 0x00100008},

};

static void print_banner(const GameDef& g) {

    printf("\n");

    printf("  ██████╗ ███████╗ ██████╗ \n");

    printf("  ██╔══██╗██╔════╝██╔═══██╗\n");

    printf("  ██████╔╝█████╗  ██║   ██║\n");

    printf("  ██╔══██╗██╔══╝  ██║   ██║\n");

    printf("  ██║  ██║███████╗╚██████╔╝\n");

    printf("  ╚═╝  ╚═╝╚══════╝ ╚═════╝ \n");

    printf("\n");

    printf("  %s: Recompiled\n", g.name);

    printf("  [%s]  Static recompilation — no emulator\n", g.serial);

    printf("  Don't let the memory of Raccoon City die.\n");

    printf("\n");
}

static void reoWriteBmp(const char* path, const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h);

#ifdef _WIN32

#ifndef NOMINMAX

#define NOMINMAX

#endif

// Raylib and Win32 export these names with incompatible signatures.
#define CloseWindow ReoWin32CloseWindow
#define ShowCursor ReoWin32ShowCursor
#define Rectangle ReoWin32Rectangle
#include <windows.h>
#undef CloseWindow
#undef ShowCursor
#undef Rectangle
#include "runtime/timer/windows_resolution.h"

// Crash diagnostics: on an unhandled exception print the code, fault address and the

// unwound host call stack as module+RVA (exe frames resolve with a /MAP link, see

// docs/DIVERGENCES.md D15). Read-only; does not change execution.

//

// RECONSTRUCTED 2026-10-18: the module+rva version (reoCrashDiag, used by the

// gpuinc4x builds, e.g. "addr=KERNELBASE.dll+0xC41CA" / "[CRASH] stack (module+rva):")

// was lost from this file by an accidental `git checkout`; no copy survived. Rebuilt

// from the format strings and symbol names in the Oct 18 private-build object

// (snapshotModules/findModule/modules/moduleCount, "%ls+0x%llX", "raw 0x%llX").

#include <tlhelp32.h>

namespace reoCrashDiag {

struct Module {
    DWORD64 base, end;
    wchar_t name[44];
};

Module modules[128];

int moduleCount = 0;

// Taken at install time (and again in the filter): the filter must not depend on

// loader state that a crashing thread may hold.

void snapshotModules() {

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());

    if (snap == INVALID_HANDLE_VALUE)
        return;

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);

    int n = 0;

    for (BOOL ok = Module32FirstW(snap, &me); ok && n < 128; ok = Module32NextW(snap, &me)) {

        Module& m = modules[n++];

        m.base = reinterpret_cast<DWORD64>(me.modBaseAddr);

        m.end = m.base + me.modBaseSize;

        wcsncpy_s(m.name, me.szModule, _TRUNCATE);
    }

    moduleCount = n;

    CloseHandle(snap);
}

const Module* findModule(DWORD64 address) {

    for (int i = 0; i < moduleCount; ++i)

        if (address >= modules[i].base && address < modules[i].end)
            return &modules[i];

    return nullptr;
}

} // namespace reoCrashDiag

static LONG WINAPI reoCrashFilter(EXCEPTION_POINTERS* ep) {

    CONTEXT c = *ep->ContextRecord;

    reoCrashDiag::snapshotModules(); // include DLLs loaded after install (Vulkan driver etc.)

    char where[128];

    const auto* faultAddress = ep->ExceptionRecord->ExceptionAddress;

    if (const auto* m = reoCrashDiag::findModule(reinterpret_cast<DWORD64>(faultAddress)))

        _snprintf_s(
            where, sizeof(where), _TRUNCATE, "%ls+0x%llX", m->name,

            static_cast<unsigned long long>(reinterpret_cast<DWORD64>(faultAddress) - m->base));

    else

        _snprintf_s(where, sizeof(where), _TRUNCATE, "raw %p", faultAddress);

    fprintf(stderr, "\n[CRASH] code=0x%08lX addr=%s tid=%lu",

            ep->ExceptionRecord->ExceptionCode, where, GetCurrentThreadId());

    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&

        ep->ExceptionRecord->NumberParameters >= 2) {

        const ULONG_PTR kind =
            ep->ExceptionRecord->ExceptionInformation[0]; // 0 read, 1 write, 8 DEP execute

        fprintf(stderr, " %s 0x%llX",
                kind == 1   ? "write"
                : kind == 8 ? "execute"
                            : "read",

                static_cast<unsigned long long>(ep->ExceptionRecord->ExceptionInformation[1]));
    }

    // Uncaught MSVC C++ exception: walk the x64 ThrowInfo catchable types (image-relative)
    // and print what() when the thrown object derives from std::exception.
    if (ep->ExceptionRecord->ExceptionCode == 0xE06D7363 &&
        ep->ExceptionRecord->NumberParameters >= 4 &&
        ep->ExceptionRecord->ExceptionInformation[0] == 0x19930520) {
        const auto object = ep->ExceptionRecord->ExceptionInformation[1];
        const auto throwInfo = ep->ExceptionRecord->ExceptionInformation[2];
        const auto image = ep->ExceptionRecord->ExceptionInformation[3];
        const char* typeName = nullptr;
        bool isStdException = false;
        if (object && throwInfo && image) {
            const auto rva = [image](uint32_t offset) { return image + offset; };
            const auto array = rva(*reinterpret_cast<const uint32_t*>(throwInfo + 12));
            const int count = *reinterpret_cast<const int*>(array);
            for (int i = 0; i < count && i < 32; ++i) {
                const auto type = rva(reinterpret_cast<const uint32_t*>(array + 4)[i]);
                const char* name = reinterpret_cast<const char*>(
                    rva(*reinterpret_cast<const uint32_t*>(type + 4)) + 16);
                if (i == 0)
                    typeName = name;
                if (std::strcmp(name, ".?AVexception@std@@") == 0)
                    isStdException = true;
            }
        }
        fprintf(stderr, " c++ type=%s", typeName ? typeName : "?");
        if (isStdException)
            fprintf(stderr, " what=\"%s\"", reinterpret_cast<const std::exception*>(object)->what());
    }

    fprintf(stderr, "\n[CRASH] stack (module+rva):");

    for (int i = 0; i < 48 && c.Rip; ++i) {

        DWORD64 imageBase = 0;

        if (const auto* m = reoCrashDiag::findModule(c.Rip))

            fprintf(stderr, " %ls+0x%llX", m->name,
                    static_cast<unsigned long long>(c.Rip - m->base));

        else

            fprintf(stderr, " raw 0x%llX", static_cast<unsigned long long>(c.Rip));

        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &imageBase, nullptr);

        if (fn) {

            PVOID handlerData = nullptr;
            DWORD64 establisher = 0;

            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, c.Rip, fn, &c, &handlerData,
                             &establisher, nullptr);

        } else {

            c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);

            c.Rsp += 8;
        }
    }

    fprintf(stderr, "\n");

    fflush(stderr);

    return EXCEPTION_CONTINUE_SEARCH;
}

// REO_HW_WATCH=<guest addr>: x64 debug-register write watchpoint on the host bytes that

// back a guest RAM word, armed on every thread of the process. Each write prints the

// new value and the writer's host stack (exe RVAs; resolve with a /MAP link). Diagnostic

// only: finds host code (HLE/runtime) that corrupts guest memory.

#include <tlhelp32.h>

#include <atomic>

#include <thread>

#include <mutex>

#include <condition_variable>

static uintptr_t g_watchHost = 0;

static uint32_t g_watchGuest = 0;

static std::atomic<int> g_watchHits{0};

static PVOID g_watchHandler = nullptr;

static std::mutex g_diagnosticMutex;

static std::condition_variable g_diagnosticCv;

static bool g_diagnosticStop = false;

static std::vector<std::thread> g_diagnosticWorkers;

static bool reoDiagnosticWait(unsigned milliseconds) {

    std::unique_lock<std::mutex> lock(g_diagnosticMutex);

    return g_diagnosticCv.wait_for(lock, std::chrono::milliseconds(milliseconds),
                                   [] { return g_diagnosticStop; });
}

// Construct after the runtime so every diagnostic releases its borrowed RAM/GS

// pointers before the runtime is destroyed, including on exception unwinding.

struct ReoDiagnosticLifetime {

    ~ReoDiagnosticLifetime() {

        {
            std::lock_guard<std::mutex> lock(g_diagnosticMutex);
            g_diagnosticStop = true;
        }

        g_diagnosticCv.notify_all();

        for (auto& worker : g_diagnosticWorkers)
            if (worker.joinable())
                worker.join();

        g_diagnosticWorkers.clear();

        if (g_watchHandler) {
            RemoveVectoredExceptionHandler(g_watchHandler);
            g_watchHandler = nullptr;
        }
    }
};

static void reoPrintStack(CONTEXT c) {

    const DWORD64 base = reinterpret_cast<DWORD64>(GetModuleHandleW(nullptr));

    for (int i = 0; i < 24 && c.Rip; ++i) {

        fprintf(stderr, " 0x%llX",
                static_cast<unsigned long long>(c.Rip >= base ? c.Rip - base : c.Rip));

        DWORD64 imageBase = 0;

        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &imageBase, nullptr);

        if (fn) {

            PVOID handlerData = nullptr;
            DWORD64 establisher = 0;

            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, c.Rip, fn, &c, &handlerData,
                             &establisher, nullptr);

        } else {

            c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);

            c.Rsp += 8;
        }
    }
}

static LONG CALLBACK reoWatchHandler(EXCEPTION_POINTERS* ep) {

    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP ||
        !(ep->ContextRecord->Dr6 & 1u))

        return EXCEPTION_CONTINUE_SEARCH;

    ep->ContextRecord->Dr6 = 0;

    if (g_watchHits.fetch_add(1) < 400) {

        // In read/write mode, touching the watched word here would re-trigger the watch.

        static const bool rw = std::getenv("REO_HW_WATCH_RW") != nullptr;

        uint32_t v = 0;

        if (!rw)
            std::memcpy(&v, reinterpret_cast<const void*>(g_watchHost), 4);

        fprintf(stderr, "[HW-WATCH] guest 0x%x = 0x%x tid=%lu stack:", g_watchGuest, v,
                GetCurrentThreadId());

        reoPrintStack(*ep->ContextRecord);

        fprintf(stderr, "\n");
    }

    return EXCEPTION_CONTINUE_EXECUTION;
}

static void reoArmWatchOnAllThreads(bool enabled = true) {

    const DWORD self = GetCurrentThreadId();

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);

    if (snap == INVALID_HANDLE_VALUE)
        return;

    THREADENTRY32 te{};
    te.dwSize = sizeof(te);

    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {

        if (te.th32OwnerProcessID != GetCurrentProcessId() || te.th32ThreadID == self)
            continue;

        HANDLE th = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME,
                               FALSE, te.th32ThreadID);

        if (!th)
            continue;

        if (SuspendThread(th) != (DWORD)-1) {

            CONTEXT c{};
            c.ContextFlags = CONTEXT_DEBUG_REGISTERS;

            if (GetThreadContext(th, &c) &&
                ((enabled && c.Dr0 != g_watchHost) || (!enabled && c.Dr0 == g_watchHost))) {

                c.Dr0 = enabled ? g_watchHost : 0;

                // L0, 4 bytes; RW = write (01) or read/write (11) with REO_HW_WATCH_RW=1.

                static const bool rw = std::getenv("REO_HW_WATCH_RW") != nullptr;

                c.Dr7 = (c.Dr7 & ~0xF0003ull) |
                        (enabled ? (1ull | ((rw ? 3ull : 1ull) << 16) | (3ull << 18)) : 0);

                SetThreadContext(th, &c);
            }

            ResumeThread(th);
        }

        CloseHandle(th);
    }

    CloseHandle(snap);
}

// REO_STACKDUMP_AT=<seconds>: after that long, print every thread's host stack (exe

// RVAs) once -- for diagnosing hangs/deadlocks without a debugger.

static void reoStartStackDump() {

    const char* e = std::getenv("REO_STACKDUMP_AT");

    if (!e)
        return;

    const unsigned secs = static_cast<unsigned>(std::strtoul(e, nullptr, 0));

    // REO_STACKDUMP_N=<n>: take n samples 20 ms apart (a poor man's profiler).

    const char* ne = std::getenv("REO_STACKDUMP_N");

    const unsigned samples = ne ? static_cast<unsigned>(std::strtoul(ne, nullptr, 0)) : 1u;

    const char* ie = std::getenv("REO_STACKDUMP_INTERVAL_MS");

    const unsigned intervalMs =
        ie ? std::min(5000u, std::max(20u, static_cast<unsigned>(std::strtoul(ie, nullptr, 0))))
           : 20u;

    g_diagnosticWorkers.emplace_back([secs, samples, intervalMs] {
        if (reoDiagnosticWait(secs * 1000u))
            return;

        for (unsigned sample = 0; sample < samples; ++sample) {

            if (reoDiagnosticWait(sample ? intervalMs : 0))
                return;

            const DWORD self = GetCurrentThreadId();

            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);

            if (snap == INVALID_HANDLE_VALUE)
                return;

            THREADENTRY32 te{};
            te.dwSize = sizeof(te);

            for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {

                if (te.th32OwnerProcessID != GetCurrentProcessId() || te.th32ThreadID == self)
                    continue;

                HANDLE th =
                    OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);

                if (!th)
                    continue;

                if (SuspendThread(th) != (DWORD)-1) {

                    // Walk while suspended, print after resuming: printing while the target is

                    // suspended stalls whenever it holds the stderr lock.

                    DWORD64 frames[24];
                    int nframes = 0;

                    CONTEXT c{};
                    c.ContextFlags = CONTEXT_FULL;

                    if (GetThreadContext(th, &c)) {

                        const DWORD64 base = reinterpret_cast<DWORD64>(GetModuleHandleW(nullptr));

                        for (; nframes < 24 && c.Rip; ++nframes) {

                            frames[nframes] = c.Rip >= base ? c.Rip - base : c.Rip;

                            DWORD64 imageBase = 0;

                            PRUNTIME_FUNCTION fn =
                                RtlLookupFunctionEntry(c.Rip, &imageBase, nullptr);

                            if (!fn) {
                                ++nframes;
                                break;
                            }

                            PVOID handlerData = nullptr;
                            DWORD64 establisher = 0;

                            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, c.Rip, fn, &c,
                                             &handlerData, &establisher, nullptr);
                        }
                    }

                    ResumeThread(th);

                    if (nframes) {

                        char line[1024];

                        int len = snprintf(line, sizeof(line),
                                           "[STACKDUMP] tid=%lu stack:", te.th32ThreadID);

                        for (int i = 0; i < nframes && len < 1000; ++i)

                            len += snprintf(line + len, sizeof(line) - len, " 0x%llX",
                                            static_cast<unsigned long long>(frames[i]));

                        fprintf(stderr, "%s\n", line);
                    }
                }

                CloseHandle(th);
            }

            CloseHandle(snap);

            fflush(stderr);
        }
    });
}

// REO_SHOT_AT=<s>[,<s>...]: write shot_<s>.bmp (the frame the runtime presents) at those

// times -- visual checks without access to the window.

static void reoStartShots(PS2Runtime* runtime) {

    const char* e = std::getenv("REO_SHOT_AT");

    if (!e || !runtime)
        return;

    std::vector<unsigned> times;

    for (const char* q = e; *q;) {

        char* end = nullptr;

        times.push_back(static_cast<unsigned>(std::strtoul(q, &end, 0)));

        if (!end || end == q)
            break;

        q = (*end == ',') ? end + 1 : end;
    }

    g_diagnosticWorkers.emplace_back([runtime, times] {
        unsigned elapsed = 0;

        for (unsigned t : times) {

            if (reoDiagnosticWait(t > elapsed ? (t - elapsed) * 1000u : 0))
                return;

            if (t > elapsed)
                elapsed = t;

            std::vector<uint8_t> px;
            uint32_t w = 0, h = 0;

            const auto shotNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                    std::chrono::steady_clock::now().time_since_epoch())
                                    .count();

            // REO_SHOT_RAM=1: also dump EE RAM (32 MB per shot), with or without a CPU frame.

            static const bool dumpRam = std::getenv("REO_SHOT_RAM") != nullptr;

            if (const uint8_t* ram = dumpRam ? runtime->memory().getRDRAM() : nullptr) {

                char rn[64];
                snprintf(rn, sizeof(rn), "eeram_%u.bin", t);

                if (FILE* rf = fopen(rn, "wb")) {
                    fwrite(ram, 1, PS2_RAM_SIZE, rf);
                    fclose(rf);
                }
            }

            if (runtime->gs().copyLatchedHostPresentationFrame(px, w, h) && w && h &&
                px.size() >= size_t(w) * h * 4) {

                char name[64];
                snprintf(name, sizeof(name), "shot_%u.bmp", t);

                reoWriteBmp(name, px, w, h);

                // Alongside: raw GS VRAM + display registers, for offline analysis.

                const auto g = gsPrivSnapshot(runtime->memory().gs());

                std::vector<uint8_t> gpuVram;

                const uint8_t* vram = runtime->memory().getGSVRAM();

                if (gs_backend_bridge::active()) {

                    gpuVram.resize(PS2_GS_VRAM_SIZE);

                    gs_backend_bridge::exportCpuVram(gpuVram.data(), gpuVram.size());

                    vram = gpuVram.data();
                }

                if (vram) {

                    char vn[64];
                    snprintf(vn, sizeof(vn), "vram_%u.bin", t);

                    if (FILE* vf = fopen(vn, "wb")) {
                        fwrite(vram, 1, PS2_GS_VRAM_SIZE, vf);
                        fclose(vf);
                    }
                }

                fprintf(
                    stderr,
                    "[SHOT] gs pmode=%llx smode2=%llx dispfb1=%llx display1=%llx dispfb2=%llx "
                    "display2=%llx bgcolor=%llx\n",

                    (unsigned long long)g[0], (unsigned long long)g[2], (unsigned long long)g[7],

                    (unsigned long long)g[8], (unsigned long long)g[9], (unsigned long long)g[10],

                    (unsigned long long)g[14]);

                fprintf(stderr, "[SHOT] %s %ux%u ns=%llu\n", name, w, h,
                        static_cast<unsigned long long>(shotNs));

            } else {

                fprintf(stderr,
                        "[SHOT] t=%u: no presented frame"
                        "\n",
                        t);
            }
        }
    });
}

static void reoStartHwWatch(uint8_t* rdram) {

    const char* e = std::getenv("REO_HW_WATCH");

    if (!e || !rdram)
        return;

    g_watchGuest = static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) & 0x01FFFFFCu;

    g_watchHost = reinterpret_cast<uintptr_t>(rdram + g_watchGuest);

    g_watchHandler = AddVectoredExceptionHandler(1, reoWatchHandler);

    if (!g_watchHandler)
        return;

    fprintf(stderr, "[HW-WATCH] armed on guest 0x%x\n", g_watchGuest);

    // REO_HW_WATCH_AFTER=<seconds>: arm late, so boot-time accesses don't use up the hit budget.

    const char* after = std::getenv("REO_HW_WATCH_AFTER");

    const DWORD delayMs = after ? static_cast<DWORD>(std::strtoul(after, nullptr, 0) * 1000u) : 0;

    g_diagnosticWorkers.emplace_back([delayMs] {
        if (!reoDiagnosticWait(delayMs)) {

            do {
                reoArmWatchOnAllThreads();
            } while (!reoDiagnosticWait(50));
        }

        // Run from the helper so the main thread's watchpoint is cleared too.

        reoArmWatchOnAllThreads(false);
    });
}

#endif

// Portable BMP writer shared by Windows shots and GPU diagnostic captures.
static void reoWriteBmp(const char* path, const std::vector<uint8_t>& rgba, uint32_t w,
                        uint32_t h) {

    FILE* f = fopen(path, "wb");

    if (!f)
        return;

    const uint32_t rowBytes = w * 4u, dataBytes = rowBytes * h, fileBytes = 54u + dataBytes;

    uint8_t hdr[54] = {'B', 'M'};

    auto put32 = [&](int o, uint32_t v) { memcpy(hdr + o, &v, 4); };

    put32(2, fileBytes);
    put32(10, 54);
    put32(14, 40);
    put32(18, w);
    put32(22, h);

    hdr[26] = 1;
    hdr[28] = 32;
    put32(34, dataBytes);

    fwrite(hdr, 1, 54, f);

    std::vector<uint8_t> row(rowBytes);

    for (uint32_t y = 0; y < h; ++y) {

        const uint8_t* src = rgba.data() + static_cast<size_t>(h - 1 - y) * rowBytes;

        for (uint32_t x = 0; x < w; ++x) {

            row[x * 4 + 0] = src[x * 4 + 2];
            row[x * 4 + 1] = src[x * 4 + 1];

            row[x * 4 + 2] = src[x * 4 + 0];
            row[x * 4 + 3] = 255;
        }

        fwrite(row.data(), 1, rowBytes, f);
    }

    fclose(f);
}

int main(int argc, char* argv[]) {
    reo::slowdown::configure("reo-slowdown-v1 " __DATE__ " " __TIME__);

#ifdef _WIN32

    reoCrashDiag::snapshotModules();

    SetUnhandledExceptionFilter(reoCrashFilter);

#endif

    setvbuf(stdout, nullptr, _IONBF, 0); // unbuffered: pinpoint crash location

    // Defaults — selected game determines paths

    int game_idx = -1; // -1 = auto-detect from build target

    std::string elf_path;

    std::string game_data;

    for (int i = 1; i < argc; i++) {

        if (strcmp(argv[i], "--game") == 0 && i + 1 < argc) {

            const char* g = argv[++i];

            if (strcmp(g, "file1") == 0 || strcmp(g, "outbreak") == 0 || strcmp(g, "1") == 0)

                game_idx = 0;

            else if (strcmp(g, "file2") == 0 || strcmp(g, "2") == 0)

                game_idx = 1;

            else {

                fprintf(stderr, "[REO] Unknown game: %s (use 'file1' or 'file2')\n", g);

                return 1;
            }

        } else if (strcmp(argv[i], "--elf") == 0 && i + 1 < argc) {

            elf_path = argv[++i];

        } else if (strcmp(argv[i], "--data") == 0 && i + 1 < argc) {

            game_data = argv[++i];

        } else if (strcmp(argv[i], "--check-vu-defaults") == 0) {
            // Registration checks only: no PS2Runtime, window, audio device,
            // guest execution, or input. Safe for unattended build verification.
            return reoRegisterVuSpecializedPrograms() ? 0 : 1;
        } else if (strcmp(argv[i], "--help") == 0) {

            printf("Usage: reo_recomp [--game file1|file2] [--elf <path>] [--data <path>]\n");

            printf("  --game   Which game to run: file1 or file2 (auto-detected if not set)\n");

            printf("  --elf    Path to game ELF (default: auto from game selection)\n");

            printf("  --data   Path to extracted game data (default: auto from game selection)\n");
            printf("  --check-vu-defaults   Check compiled VU registration without starting the game\n");

            return 0;
        }
    }

    // Auto-detect game from build target (compile-time define)

#if defined(REO_GAME_FILE2)

    if (game_idx < 0)
        game_idx = 1;

#else

    if (game_idx < 0)
        game_idx = 0;

#endif

    const GameDef& g = s_games[game_idx];

    print_banner(g);

    // Resolve paths

    if (game_data.empty())
        game_data = g.default_data;

    if (elf_path.empty())
        elf_path = std::string(game_data) + "/" + g.elf_name;

    if (!fs::exists(elf_path)) {

        fprintf(stderr, "[REO] ELF not found: %s\n", elf_path.c_str());

        fprintf(stderr, "[REO] Run: reo-extract <ISO> %s\n", g.default_data);

        return 1;
    }

    printf("[BOOT] ELF: %s\n", elf_path.c_str());

    printf("[BOOT] Game data: %s\n", game_data.c_str());

    // Initialize the PS2Recomp runtime

    printf("[BOOT] Initializing PS2 runtime...\n");

    PS2Runtime runtime;

    const char* vuSpecialized = std::getenv("REO_VU_SPECIALIZED");

    if (!vuSpecialized || std::strcmp(vuSpecialized, "0") != 0) {

        reoRegisterVuSpecializedPrograms();

    } else {

        vu_specialized::registerProgramTable(nullptr);

        vu_native_geometry::registerProgramTable(nullptr);
    }

    printf("[VU-AOT] registered programs=%u native programs=%u\n",

           vu_specialized::registeredProgramCount(), vu_native_geometry::registeredProgramCount());

    vif_launch_overhead::setIdentityProvider(vu_program_collection::currentIdentity);

#ifdef REO_HAVE_PARALLEL_GS

    reo_parallel_backend::Config gpuConfig;

    gpuConfig.residentPresentation = reo_gpu_present::requested();
    if (gpuConfig.residentPresentation) {
        const fs::path shaders = fs::u8path(GetApplicationDirectory()) / "reo-gpu-present";
        auto readShader = [](const fs::path& path) {
            std::ifstream f(path, std::ios::binary | std::ios::ate);
            if (!f)
                throw std::runtime_error("Missing precompiled GPU presentation shader");
            const auto size = f.tellg();
            if (size < 20 || size > 1024 * 1024 || size % 4)
                throw std::runtime_error("Invalid GPU presentation shader size");
            std::vector<uint32_t> words(size_t(size) / 4);
            f.seekg(0);
            f.read(reinterpret_cast<char*>(words.data()), size);
            if (!f || words[0] != 0x07230203)
                throw std::runtime_error("Invalid GPU presentation SPIR-V");
            return words;
        };
        gpuConfig.presentationVertex = readShader(shaders / "present_opaque.vert.spv");
        gpuConfig.presentationFragment = readShader(shaders / "present_native.frag.spv");
        gpuConfig.presentationTarget = reo_gpu_present::target;
        gpuConfig.presentationEpochCurrent = reo_gpu_present::currentEpoch;
        fprintf(stderr, "[GPU-PRESENT] resident path selected; developer pane disabled; filtering "
                        "and opacity on GPU\n");
    }
    gpuConfig.validatedDrawing = true;

    // Opt-in bounded GPU readback for unattended visual regression checks.
    // Capture the final shader output without changing window focus or visibility.
    if (const char* seconds = std::getenv("REO_GPU_SHOT_EVERY_SECONDS")) {
        const double interval = std::atof(seconds);
        if (std::isfinite(interval) && interval >= 1 && interval <= 120) {
            struct Shots {
                std::chrono::steady_clock::time_point next;
                unsigned count = 0;
            };
            auto shots = std::make_shared<Shots>();
            shots->next = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(int64_t(interval * 1000));
            gpuConfig.diagnosticOutputRequested = [shots](uint64_t) {
                return shots->count < 128 && std::chrono::steady_clock::now() >= shots->next;
            };
            gpuConfig.diagnosticOutput = [shots, interval](uint64_t tick,
                const std::vector<uint8_t>& bytes, uint32_t width, uint32_t height) {
                if (bytes.size() != size_t(width) * height * 4 || !width || !height)
                    throw std::runtime_error("GPU diagnostic frame size differs");
                char name[64];
                std::snprintf(name, sizeof(name), "gpu-shot-%02u.bmp", ++shots->count);
                reoWriteBmp(name, bytes, width, height);
                std::fprintf(stderr, "[GPU-SHOT] file=%s tick=%llu size=%ux%u\n", name,
                    static_cast<unsigned long long>(tick), width, height);
                shots->next = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(int64_t(interval * 1000));
            };
        }
    }

    gpuConfig.descriptorBuffer = false;

    // Match the stock PCSX2 automatic FFMD0/anti-blur presentation policy.

    // These host scanout options preserve the game's original CRT registers.

    gpuConfig.forceProgressive = true;

    gpuConfig.antiBlur = true;
    if (gpuConfig.residentPresentation)
        gpuConfig.currentVsyncTick = [] { return ps2_syscalls::GetCurrentVSyncTick(); };

    gpuConfig.persistentPipelineCache = true;
    if (const char* cache = std::getenv("REO_PIPELINE_CACHE_FILE"); cache && *cache)
        gpuConfig.pipelineCacheFile = cache;

    gpuConfig.publishPrivilegedReset = gs_backend_bridge::publishPrivilegedReset;

    gpuConfig.publishStatusAck = [](uint64_t) {};

    gpuConfig.peekEventFrontState = gs_backend_bridge::peekEventFrontState;

#if defined(REO_GAME_FILE1)
    // Resolve the fourteen finite compiled body identities before backend creation.
    // Normal generated registration after ELF load installs these SAME guarded
    // symbols again. No Runtime RAM/opcode image is read or seeded here.
    if (const char* first = std::getenv("REO_GPU_FIRST_ENTRY_AUDIT"); first && first[0]) {
#if !REO_GENERATED_SOURCE_AUDIT
        std::fprintf(stderr, "GPU source audits require game code generated with --source-audit.\n");
        return 1;
#endif
        runtime.registerFunction(0x196010u, &sub_00196010_0x196010);
        runtime.registerFunction(0x197900u, &sub_00197900_0x197900);
        runtime.registerFunction(0x191280u, &sub_00191280_0x191280);
        runtime.registerFunction(0x18f710u, &sub_0018F710_0x18f710);
        runtime.registerFunction(0x1921b0u, &sub_001921B0_0x1921b0);
        runtime.registerFunction(0x18f570u, &sub_0018F570_0x18f570);
        runtime.registerFunction(0x18fdf0u, &sub_0018FDF0_0x18fdf0);
        runtime.registerFunction(0x18f970u, &sub_0018F970_0x18f970);
        runtime.registerFunction(0x18fce0u, &sub_0018FCE0_0x18fce0);
        runtime.registerFunction(0x18f880u, &sub_0018F880_0x18f880);
        runtime.registerFunction(0x18f7e0u, &sub_0018F7E0_0x18f7e0);
        runtime.registerFunction(0x197490u, &sub_00197490_0x197490);
        runtime.registerFunction(0x18f6a0u, &sub_0018F6A0_0x18f6a0);
#if defined(REO_HAVE_GPU_PARENT_NATURAL_HOOKS)
        runtime.registerFunction(0x19bbd0u, &ReoNaturalParentBody);
#endif
    }
#endif
#if defined(REO_GAME_FILE1)
    reo_gpu_enrollment::configureBeforeBoot(gpuConfig, fs::u8path(GetApplicationDirectory()),
                                            g.serial, &runtime);
#else
    // The resident geometry registry is pinned to File #1 code images; a File #1
    // setting left in the user environment must not prevent File #2 from starting.
    // Clear it for this process so the runtime's own check does not refuse either.
    if (const char* resident = std::getenv("REO_VIF1_GPU_RESIDENT"); resident && resident[0] == '1') {
        fprintf(stderr, "[GPU-GEOMETRY] REO_VIF1_GPU_RESIDENT cleared: resident geometry is "
                        "File #1 only; geometry stays on the CPU VU path\n");
#ifdef _WIN32
        _putenv_s("REO_VIF1_GPU_RESIDENT", "");
#else
        unsetenv("REO_VIF1_GPU_RESIDENT");
#endif
    }
#endif

    gs_backend_bridge::registerFactory(reo_parallel_backend::makeFactory(std::move(gpuConfig)));

#endif

    size_t ramBackingBytes = PS2_RAM_SIZE;
#if defined(REO_GAME_FILE1) || defined(REO_GAME_FILE2)
    if (std::getenv("REO_MOD_ENEMY_SPAWN_SEED")) ramBackingBytes = 2u * PS2_RAM_SIZE;
#endif
#if defined(__linux__)
    glfwInitHint(0x00050003 /* GLFW_PLATFORM */, 0x00060004 /* GLFW_PLATFORM_X11 */);
#endif
#ifdef __APPLE__
    if (!std::getenv("REO_HEADLESS") && !reo::macos_input::display_available()) {
        fprintf(stderr,"[BOOT] No awake display is available. Wake the display and launch the game again.\n");
        return 1;
    }
#endif
#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_HOST_MOVIE) && REO_BUILD_NATIVE_HOST_MOVIE
    const char* nativeMovieRequest = std::getenv("REO_NATIVE_HOST_MOVIE");
    const bool nativeMediaWindow = nativeMovieRequest && !std::strcmp(nativeMovieRequest, "1");
    const char* backgroundRequest = std::getenv("REO_NATIVE_MEDIA_BACKGROUND_TEST");
    const bool backgroundMediaTest = nativeMediaWindow && backgroundRequest &&
        (!std::strcmp(backgroundRequest, "1") || !std::strcmp(backgroundRequest, "2")) &&
        !std::getenv("REO_HEADLESS");
    const bool captureBackgroundMediaTest = backgroundMediaTest && !std::strcmp(backgroundRequest, "2");
    if (nativeMediaWindow) {
        // raylib otherwise waits inside PollInputEvents while minimized, before
        // copying GLFW's close flag. Keep the existing vblank pacing in run().
        SetConfigFlags(FLAG_WINDOW_ALWAYS_RUN);
        // Explicit developer fixture only: never activate a test on the user's
        // desktop. Create hidden, then show without activation below.
        if (backgroundMediaTest) SetConfigFlags(FLAG_WINDOW_HIDDEN);
    }
#endif
#if !defined(__APPLE__) && !defined(PLATFORM_VITA)
    if (!std::getenv("REO_HEADLESS") && !reo_display_probe::openGl33Available()) {
        fprintf(stderr, "[BOOT] OpenGL 3.3 is unavailable; not opening the game window. %s\n",
                reo_display_probe::kMessage);
#ifdef _WIN32
        MessageBoxA(nullptr, reo_display_probe::kMessage, "Resident Evil Outbreak",
                    MB_OK | MB_ICONERROR);
#endif
        return 1;
    }
#endif
    if (!runtime.initialize(g.name, ramBackingBytes)) {

        fprintf(stderr, "[BOOT] Failed to initialize runtime\n");

        return 1;
    }

#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_HOST_MOVIE) && REO_BUILD_NATIVE_HOST_MOVIE
    if (nativeMediaWindow && IsWindowReady()) {
        if (backgroundMediaTest) {
            if (captureBackgroundMediaTest) {
                // Window-only compositor capture needs a non-minimized surface.
                // Keep its original geometry and place it behind other windows.
                if (!SetWindowPos(static_cast<HWND>(GetWindowHandle()), HWND_BOTTOM, 0, 0, 0, 0,
                                  SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW)) {
                    fprintf(stderr, "[NATIVE-HOST-MOVIE-ERROR] background capture window setup failed\n");
                    return 1;
                }
                fprintf(stderr, "[NATIVE-MEDIA-WINDOW] capability=REO_NATIVE_MEDIA_BACKGROUND_CAPTURE_V1\n");
            } else ShowWindow(static_cast<HWND>(GetWindowHandle()), SW_SHOWMINNOACTIVE);
        }
        fprintf(stderr, "[NATIVE-MEDIA-WINDOW] minimized_event_pump=enabled background_test=%d capability=REO_NATIVE_MEDIA_BACKGROUND_TEST_V1\n",
                backgroundMediaTest ? (captureBackgroundMediaTest ? 2 : 1) : 0);
    }
#endif
    if (!std::getenv("REO_HEADLESS") && !reo_gpu_present::requested())
        reo::display_sync::configureOpenGl();

    // Configure I/O paths

    PS2Runtime::IoPaths paths;

    paths.elfPath = elf_path;

    paths.elfDirectory = fs::path(elf_path).parent_path();

    paths.hostRoot = game_data;

    paths.cdRoot = game_data;

    paths.mcRoot = "saves";
#ifdef _WIN32
    if (const wchar_t* card = _wgetenv(L"REO_MC0_ROOT"); card && *card)
        paths.mcRoot = fs::path(card);
#else
    if (const char* card = std::getenv("REO_MC0_ROOT"); card && *card)
        paths.mcRoot = card;
#endif

    PS2Runtime::setIoPaths(paths);

    fs::create_directories(paths.mcRoot);

    // Load the ELF into guest memory

    printf("[BOOT] Loading ELF into guest memory...\n");

    if (!runtime.loadELF(elf_path)) {

        fprintf(stderr, "[BOOT] Failed to load ELF: %s\n", elf_path.c_str());

        return 1;
    }

    // loadELF() -> configureIoPathsFromElf() resets host/cd/mc roots to the ELF's

    // directory; restore --data and ./saves. (The HW bridge's CDVD already captured

    // its root during loadELF, so it still uses the ELF directory.)

    PS2Runtime::setIoPaths(paths);

    printf("[BOOT] I/O roots: cd=%s host=%s mc=%s\n",

           PS2Runtime::getIoPaths().cdRoot.string().c_str(),

           PS2Runtime::getIoPaths().hostRoot.string().c_str(),

           reinterpret_cast<const char*>(PS2Runtime::getIoPaths().mcRoot.u8string().c_str()));

    // Register all recompiled functions

    printf("[BOOT] Registering recompiled functions...\n");

    registerAllFunctions(runtime);

    printf("[BOOT] Registering overlay functions (runtime-loaded code)...\n");

    registerOverlayFunctions(runtime);

#ifdef REO_HAVE_OVL

    reoRegisterOverlays(runtime);

#endif

#ifdef REO_HAVE_EXTRA

    reoRegisterExtraFunctions(runtime);

#endif

    printf("[BOOT] All functions registered.\n");
    try {
        reo::assets::applyExecutableStrings(std::filesystem::u8path(elf_path), runtime.memory().getRDRAM(), PS2_RAM_SIZE,
                                          std::strcmp(g.serial, "SLUS-20984") == 0);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Executable string replacements rejected: %s\n", error.what()); return 1;
    }

    // Only normal bootstrap-owned32MiB File1 RAM can enable the private observer.

    reo_game_clock::configure(g.serial, runtime.memory().getRDRAM(), PS2_RAM_SIZE);
    reo_performance::configure(g.serial, runtime.memory().getRDRAM(), PS2_RAM_SIZE);
    reo_cri_server::configure(g.serial, runtime.memory().getRDRAM(), PS2_RAM_SIZE);
#if defined(REO_BUILD_NATIVE_RESOURCE_OWNER)
#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_AUDIO) && REO_BUILD_NATIVE_AUDIO
    const auto cdConfiguration = reo_cd_async::configureWithReceipt(
        g.serial, runtime.memory().getRDRAM(), PS2_RAM_SIZE, runtime);
#else
    reo_cd_async::configure(g.serial, runtime.memory().getRDRAM(), PS2_RAM_SIZE, runtime);
#endif
    reo_cd_async::Lifetime cdReadLifetime(runtime);
#else
    reo_cd_async::configure(g.serial, runtime.memory().getRDRAM(), PS2_RAM_SIZE);
#endif

    reo_actor_origin::configure(g.serial, runtime.memory().getRDRAM(), PS2_RAM_SIZE);
    reo_ground_origin::configure(g.serial, runtime.memory().getRDRAM(), PS2_RAM_SIZE);

    // Re-apply game overrides AFTER function registration.

    // loadELF() applies them first, but registerAllFunctions() overwrites

    // our custom handlers with the generated stubs. This second pass ensures

    // our overrides take precedence over generated code.

    printf("[BOOT] Applying game overrides (post-registration)...\n");

    ps2_game_overrides::applyMatching(runtime, elf_path, g.entry_point);
#if defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_ADX_BLOCK)
    if (const auto* requested = std::getenv("REO_NATIVE_ADX_BLOCK"); requested && !std::strcmp(requested, "1")) {
        if (!reo_native_adx_block::install(runtime))
            std::fprintf(stderr, "[NATIVE-ADX-BLOCK] installation unavailable; original methods retained\n");
    }
#endif
#if defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_ADX_STEREO) && REO_BUILD_NATIVE_ADX_STEREO
    if (const auto* requested = std::getenv("REO_NATIVE_ADX_STEREO"); requested && !std::strcmp(requested, "1")) {
        if (!reo_native_adx_stereo::install(runtime))
            std::fprintf(stderr, "[NATIVE-ADX-STEREO] installation unavailable; original methods retained\n");
    }
#endif
#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_RESOURCE_READS)
    reo_native_resource_reads::configure(g.serial, runtime.memory().getRDRAM(), PS2_RAM_SIZE,
                                         runtime, PS2Runtime::getIoPaths().cdRoot);
#endif
#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_PCM) && REO_BUILD_NATIVE_PCM
    if (const auto* requested = std::getenv("REO_NATIVE_PCM"); requested && !std::strcmp(requested, "1")) {
        bool installed = false;
        if (!std::strcmp(g.serial, "SLUS-20765") && g.entry_point == 0x00100008u) {
            const auto layout = ps2_syscalls::dtxCompatLayoutSnapshot();
            const auto proof = reo_native_pcm::ProfileProof::from_observed_file1(
                layout.rpcSid, layout.urpcObjBase, layout.urpcObjLimit, layout.urpcObjStride,
                layout.urpcFnTableBase, layout.urpcObjTableBase, layout.dispatcherFuncAddr);
            if (proof)
                installed = reo_native_pcm::install(runtime, *proof);
        }
        if (!installed)
            std::fprintf(stderr, "[NATIVE-PCM] installation unavailable; inspect selection diagnostics\n");
    }
#endif
#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_AUDIO) && REO_BUILD_NATIVE_AUDIO
    if (const auto* requested = std::getenv("REO_NATIVE_AUDIO"); requested && !std::strcmp(requested, "1")) {
        reo::native::sound_ram::InstallResult selected;
        if (!std::strcmp(g.serial, "SLUS-20765") && g.entry_point == 0x00100008u) {
            const auto identity = reo::native::sound_ram::observe_build_identity(
                std::filesystem::path(std::u8string(elf_path.begin(), elf_path.end())));
            if (identity.status == reo::native::sound_ram::IdentityStatus::observed_metadata)
                selected = reo::native::sound_ram::install(runtime, cdConfiguration.receipt, identity.identity);
            else
                std::fprintf(stderr, "[NATIVE-AUDIO-ERROR] build_identity=%u\n", unsigned(identity.status));
        }
        if (selected.status != reo::native::sound_ram::InstallStatus::installed)
            std::fprintf(stderr, "[NATIVE-AUDIO-ERROR] installation=%u dispatch=%u; complete candidate unavailable\n",
                         unsigned(selected.status), unsigned(selected.dispatch_status));
    }
#endif
#if defined(REO_GAME_FILE2)
    if (std::strcmp(g.serial, "SLUS-20984") == 0)
        reo::mc2::install(runtime, reo::mc2::File2Workers);
#else
    if (std::strcmp(g.serial, "SLUS-20765") == 0)
        reo::mc2::install(runtime);
#endif
    if (std::strcmp(g.serial, REO_MOVIE_SERIAL) == 0)
        reo_movie_entry::install(runtime);
#if defined(REO_GAME_FILE1)
    if (std::strcmp(g.serial, "SLUS-20765") == 0)
        reo_missing_entries::install(runtime); // unregistered entries (stutter + skipped logic)
#elif defined(REO_GAME_FILE2)
    if (std::strcmp(g.serial, "SLUS-20984") == 0) {
        reo_file2_network::install(runtime);
        reo::widescreen::install(runtime, reo::widescreen::File2);
    }
#endif
#if defined(REO_GAME_FILE1) || defined(REO_GAME_FILE2)
    if (std::strcmp(g.serial, REO_MOVIE_SERIAL) == 0)
        reo_movie_join::install(runtime);
#endif
#if defined(_WIN32) && defined(REO_HAVE_PARALLEL_GS) && (defined(REO_GAME_FILE1) || defined(REO_GAME_FILE2))
    if (std::strcmp(g.serial, REO_MOVIE_SERIAL) == 0) {
        const char* gpuMovie = std::getenv("REO_GPU_MOVIE");
        const char* hostMovie = std::getenv("REO_NATIVE_HOST_MOVIE");
        const bool useHostMovie = hostMovie && !std::strcmp(hostMovie, "1");
#if !defined(REO_GAME_FILE1) || !defined(REO_BUILD_NATIVE_HOST_MOVIE) || !REO_BUILD_NATIVE_HOST_MOVIE
        if (useHostMovie)
            throw std::runtime_error("This game build does not include the native MP4 owner");
#endif
        if (!useHostMovie && gpuMovie && std::atoi(gpuMovie) != 0 && !reo_gpu_movie::installNativeMovieGame(runtime))
            throw std::runtime_error(
                "Native GPU movie installation refused its original GAME identities");
#if defined(REO_GAME_FILE1)
        // REO_TRACE_171920=1 (CPU movie path only; the GPU route requires the original pointer at 0x171920):
        // log every entry into the movie demuxer's end-of-program callback, for comparing the paths.
        const char* trace = std::getenv("REO_TRACE_171920");
        if (trace && trace[0] == '1' && !(gpuMovie && std::atoi(gpuMovie) != 0) &&
            runtime.lookupFunction(0x171920u) == &sub_00171920_0x171920)
            runtime.registerFunction(
                0x171920u, +[](uint8_t* rdram, R5900Context* ctx, PS2Runtime* rt) {
                    static uint32_t calls = 0;
                    auto rd = [rdram](uint32_t a) {
                        uint32_t v = 0;
                        std::memcpy(&v, rdram + (a & 0x1ffffffcu), 4);
                        return v;
                    };
                    uint32_t a2 = 0;
                    std::memcpy(&a2, &ctx->r[6], 4);
                    const uint32_t sofdec = a2 & 0x1fffffffu,
                                   work = rd(sofdec + 0x1b30) & 0x1fffffffu;
                    if (++calls <= 64)
                        std::fprintf(stderr,
                                     "[TRACE-171920] call=%u sofdec=%08x work=%08x ring10=%08x "
                                     "ring48=%08x flag9ec=%08x\n",
                                     calls, sofdec, work, rd(work + 0xa48 + 0x10),
                                     rd(work + 0xa48 + 0x48), rd(work + 0x9ec));
                    sub_00171920_0x171920(rdram, ctx, rt);
                });
#endif
    }
#endif
#if defined(REO_HAVE_GPU_PARENT_NATURAL_HOOKS) && defined(REO_GAME_FILE1)
    // Install both exact registry bodies before any producer can select them.
    // The allocation-only diagnostic observer cannot authorize opaque bytes.
    if (std::strcmp(g.serial, "SLUS-20765") == 0 && !ReoInstallConnectedParentBodies(runtime))
        throw std::runtime_error("Guarded parent registry differs from pinned original bodies");
#else
    if (std::strcmp(g.serial, "SLUS-20765") == 0)
        ReoInstallPaletteOriginObserver(runtime);
#if defined(REO_GAME_FILE1)
    if (std::strcmp(g.serial, "SLUS-20765") == 0)
        ReoInstallPaletteParentFrontierObserver(runtime);
#endif
#endif

    // Seal the exact File1 integer IRQ implementation after genuine original
    // registration and native SDK overrides. Runtime alone requires no GAME symbol.
    // Natural mode retains original helpers. Registration recognizes those
    // identities separately from reviewed SDK overrides; unsupported execution
    // paths remain refused by the owned integer dispatcher.
#if defined(REO_GAME_FILE1)
    if (std::strcmp(g.serial, "SLUS-20765") == 0) {
        try {
            reo_irq_integer::installActualOriginalCpuIrqGameReceiver(runtime);
            printf("[REO] original CPU IRQ receiver registered\n");
        } catch (const std::exception& e) {
            printf("[REO] original CPU IRQ receiver not registered: %s\n", e.what());
        }
    }
#endif

#if defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_MOVIE_POSITION) && REO_BUILD_NATIVE_MOVIE_POSITION
    // Install after other registration so admission checks the final registry.
    const auto* hostMovieSelection = std::getenv("REO_NATIVE_HOST_MOVIE");
    if (const auto* requested = std::getenv("REO_NATIVE_MOVIE_POSITION"); requested && !std::strcmp(requested, "1") &&
        !(hostMovieSelection && !std::strcmp(hostMovieSelection, "1"))) {
        if (std::strcmp(g.serial, "SLUS-20765") || g.entry_point != 0x00100008u ||
            !reo_native_movie_position::install(runtime))
            std::fprintf(stderr, "[NATIVE-MOVIE-POSITION] installation unavailable; original publisher retained\n");
    }
#endif

#if defined(_WIN32) && defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_HOST_MOVIE) && REO_BUILD_NATIVE_HOST_MOVIE
    if (const auto* requested = std::getenv("REO_NATIVE_HOST_MOVIE"); requested && !std::strcmp(requested, "1")) {
        const auto* cache = std::getenv("REO_NATIVE_HOST_MOVIE_CACHE");
        if (std::strcmp(g.serial, "SLUS-20765") || g.entry_point != 0x00100008u || !cache || !*cache ||
            !reo::native::host_movie_binding::install_before_run(runtime, std::filesystem::u8path(cache)))
            throw std::runtime_error("Selected native MP4 movie owner unavailable; inspect cache and build identity");
    }
#endif

#if defined(REO_GAME_FILE1) && defined(REO_BUILD_NATIVE_GAMEPLAY_SAVE) && REO_BUILD_NATIVE_GAMEPLAY_SAVE
    // REO_NATIVE_GAMEPLAY_SAVE=1 runs the native entries; =shadow keeps the originals
    // authoritative and compares native results (see HYBRID_INTEGRATION_PLAN.md).
    if (const auto* requested = std::getenv("REO_NATIVE_GAMEPLAY_SAVE");
        requested && (!std::strcmp(requested, "1") || !std::strcmp(requested, "shadow"))) {
        using namespace reo::native::native_gameplay;
        const bool shadow = !std::strcmp(requested, "shadow");
        if (std::strcmp(g.serial, "SLUS-20765") || g.entry_point != 0x00100008u ||
            install_save_session_before_run(runtime, true, shadow).status != InstallStatus::installed)
            throw std::runtime_error("Selected native gameplay save/session owner unavailable; inspect build identity");
        std::fprintf(stdout, shadow ? "[NATIVE-GAMEPLAY-SAVE] nine save/session entries installed in shadow mode\n"
                                    : "[NATIVE-GAMEPLAY-SAVE] nine native save/session entries installed\n");
    }
#endif
#if defined(REO_BUILD_NATIVE_ROOM_CAMERA) && REO_BUILD_NATIVE_ROOM_CAMERA
    // REO_NATIVE_ROOM_CAMERA=1 | shadow | shadow-writes (docs/MODERN_CAMERA.md,
    // docs/native-gameplay/HYBRID_INTEGRATION_PLAN.md). Both File #1 and File #2.
    // REO_NATIVE_RENDER=1 needs the camera hook (it publishes the frame state the native renderer
    // draws); without an explicit REO_NATIVE_ROOM_CAMERA it is installed in shadow mode (original camera).
    const char* native_render_camera = [] { const char* r = std::getenv("REO_NATIVE_RENDER"); return (r && !std::strcmp(r, "1")) ? "shadow" : nullptr; }();
    if (const auto* requested = (std::getenv("REO_NATIVE_ROOM_CAMERA") && *std::getenv("REO_NATIVE_ROOM_CAMERA")) ? std::getenv("REO_NATIVE_ROOM_CAMERA") : native_render_camera; requested && *requested) {
        using reo::native::room_camera_adapter::Mode;
        const Mode mode = !std::strcmp(requested, "1") ? Mode::native
                        : !std::strcmp(requested, "shadow") ? Mode::shadow
                        : !std::strcmp(requested, "shadow-writes") ? Mode::shadow_writes
                        : throw std::runtime_error("REO_NATIVE_ROOM_CAMERA must be 1, shadow or shadow-writes");
#if defined(REO_GAME_FILE2)
        const char* cameraSerial = "SLUS-20984";
#else
        const char* cameraSerial = "SLUS-20765";
#endif
        if (std::strcmp(g.serial, cameraSerial) ||
            !reo::native::room_camera_adapter::install_before_run(runtime, mode))
            throw std::runtime_error("Selected native room camera unavailable; inspect build identity");
        std::fprintf(stdout, "[NATIVE-ROOM-CAMERA] installed mode=%s\n", requested);
    }
#endif
#if defined(REO_BUILD_NATIVE_ROOM_CAMERA) && REO_BUILD_NATIVE_ROOM_CAMERA && !defined(REO_GAME_FILE2)
    // REO_NATIVE_ANALOG=1 | shadow: player analog control 0x6621F0 (File #1),
    // docs/native-gameplay/HYBRID_INTEGRATION_PLAN.md step 3.
    if (const auto* requested = std::getenv("REO_NATIVE_ANALOG"); requested && *requested) {
        using reo::native::analog_control_adapter::Mode;
        const Mode mode = !std::strcmp(requested, "1") ? Mode::native
                        : !std::strcmp(requested, "shadow") ? Mode::shadow
                        : throw std::runtime_error("REO_NATIVE_ANALOG must be 1 or shadow");
        if (std::strcmp(g.serial, "SLUS-20765") ||
            !reo::native::analog_control_adapter::install_before_run(runtime, mode))
            throw std::runtime_error("Selected native analog control unavailable; inspect build identity");
    }
#endif
#if defined(REO_BUILD_NATIVE_ROOM_CAMERA) && REO_BUILD_NATIVE_ROOM_CAMERA && !defined(REO_GAME_FILE2)
    // REO_NATIVE_INPUT=1 | shadow: button edges, repeat timing and controller routing
    // 1B0980/1B0B80/1B0DB0 (File #1), docs/native-gameplay/HYBRID_INTEGRATION_PLAN.md step 4.
    if (const auto* requested = std::getenv("REO_NATIVE_INPUT"); requested && *requested) {
        const bool native = !std::strcmp(requested, "1");
        if (!native && std::strcmp(requested, "shadow"))
            throw std::runtime_error("REO_NATIVE_INPUT must be 1 or shadow");
        if (std::strcmp(g.serial, "SLUS-20765") ||
            !reo::native::input_adapter::install_before_run(runtime, native))
            throw std::runtime_error("Selected native input unavailable; inspect build identity");
    }
#endif
    // No PS2 hard drive on PC, so no HDD INSTALL in the main menu: the original HDD
    // initialisation (File #1 1BCF60, File #2 148B50) loads the DEV9/ATAD/HDD/PFS drivers and
    // stores the drive status (devctl hdd0: 0x4807). Its "not connected" outcome is kept:
    // status 3 at File #1 0x235008 / File #2 0x2185E8 and the flag at 0x3244E0 / 0x300A70
    // cleared, exactly what the original writes before probing; no drivers are loaded.
    {
        static constexpr bool file2 =
#if defined(REO_GAME_FILE2)
            true;
#else
            false;
#endif
        runtime.registerFunction(file2 ? 0x148B50u : 0x1BCF60u, [](uint8_t* ram, R5900Context* ctx, PS2Runtime*) {
            const uint32_t none = 3, zero = 0;
            std::memcpy(ram + (file2 ? 0x300A70u : 0x3244E0u), &zero, 4);
            std::memcpy(ram + (file2 ? 0x2185E8u : 0x235008u), &none, 4);
            ctx->pc = static_cast<uint32_t>(ctx->r[31][0]);
        });
    }
    // Start at the main menu (REO_SKIP_INTRO=1): the boot scene handler (File #1 1BC8F0,
    // File #2 1483C0) is a step machine (task byte +9, jump table File #1 0x2502C0 / File #2
    // 0x254F00). Steps 0-6 run as original: startup
    // checks, the memory card / system data load and the front-end data load. Steps 7-11 are
    // the timed logo and notice screens (Sofdec, ACCESS, SN@P, ESRB, content warning); the
    // handler goes from step 7 straight to step 12, its original exit to the front end, so
    // those screens are never created. The title prompt is answered by reo_hw_bridge.cpp.
    if (const char* skip = std::getenv("REO_SKIP_INTRO"); skip && !std::strcmp(skip, "1")) {
#if defined(REO_GAME_FILE2)
        void sub_001483C0_0x1483c0(uint8_t*, R5900Context*, PS2Runtime*);
        static constexpr auto bootScene = &sub_001483C0_0x1483c0;
        static constexpr uint32_t bootSceneAddress = 0x1483C0u;
#else
        void sub_001BC8F0_0x1bc8f0(uint8_t*, R5900Context*, PS2Runtime*);
        static constexpr auto bootScene = &sub_001BC8F0_0x1bc8f0;
        static constexpr uint32_t bootSceneAddress = 0x1BC8F0u;
#endif
        runtime.registerFunction(bootSceneAddress, [](uint8_t* ram, R5900Context* ctx, PS2Runtime* rt) {
            const uint32_t task = static_cast<uint32_t>(ctx->r[4][0]) & 0x1FFFFFFu;
            uint8_t step = 0;
            std::memcpy(&step, ram + task + 9, 1);
            if (step >= 7 && step <= 11) {
                const uint8_t exit = 12, timer = 0;
                std::memcpy(ram + task + 9, &exit, 1);
                std::memcpy(ram + task + 10, &timer, 1);
                static bool reported = false;
                if (!reported) { reported = true; std::fprintf(stderr, "[SKIP-INTRO] boot logos skipped (step %u -> 12)\n", unsigned(step)); }
            }
            bootScene(ram, ctx, rt);
        });
    }

    // Begin execution

    printf("[BOOT] Starting execution at entry point 0x%08X...\n", g.entry_point);

    printf("[BOOT] ========================================\n\n");

#ifdef _WIN32

    ReoDiagnosticLifetime diagnosticLifetime;

    reoStartHwWatch(runtime.memory().getRDRAM());

    reoStartStackDump();

    reoStartShots(&runtime);

#endif

    ps2SetDebugPanelProvider(reoDebugPanelText);

#if defined(REO_GAME_FILE2)
    if (std::strcmp(g.serial, "SLUS-20984") == 0) {
        reo::cheats::install(runtime);
        reo::mods::install(runtime);
        reo::audio::install(runtime);
        reo::subtitles::install(runtime);
    }
#endif
#if defined(REO_GAME_FILE1)
    if (std::strcmp(g.serial, "SLUS-20765") == 0) {
        reo::cheats::install(runtime);
        reo::mods::install(runtime);
        reo::rumble::install(runtime);
        reo::audio::install(runtime);
        reo::widescreen::install(runtime);
        reo::subtitles::install(runtime);
    }
#endif
    // REO_GAME_RATE=60: the engine's own frame step (docs/native-gameplay/FRAME_DECOUPLING.md).
    // The step byte holds log2 of the vblanks counted per game update (default 1 = 2 vblanks,
    // 30 Hz); gameplay scales timers by 1 << step. Flip interval 0 lets an update take one
    // vblank; the step follows the vblanks the previous update took, so game time stays real
    // time. Chained after the cheats on the per-update service.
    if (const char* rate = std::getenv("REO_GAME_RATE"); rate && !std::strcmp(rate, "60") &&
        std::strcmp(g.serial, reo_game_rate::serial) == 0) {
        reo_game_rate::previous = runtime.lookupFunction(reo_game_rate::service_at);
        reo_game_rate::dma_wait = runtime.lookupFunction(reo_game_rate::dma_wait_at);
        reo_game_rate::frame_end = runtime.lookupFunction(reo_game_rate::frame_end_at);
        if (!reo_game_rate::previous || !reo_game_rate::dma_wait || !reo_game_rate::frame_end)
            throw std::runtime_error("REO_GAME_RATE: frame service unavailable");
        runtime.registerFunction(reo_game_rate::service_at, reo_game_rate::service);
        runtime.registerFunction(reo_game_rate::dma_wait_at, reo_game_rate::timed_dma_wait);
        runtime.registerFunction(reo_game_rate::frame_end_at, reo_game_rate::timed_frame_end);
        std::fprintf(stderr, "[GAME-RATE] 60: flip interval 0, adaptive frame step (%s)\n", reo_game_rate::serial);
    }
#ifdef _WIN32
    reo::ScopedTimerResolution timerPrecision;
#endif
#if defined(__APPLE__) || defined(__linux__)
    reo::ScopedMacRunControl macRunControl([&runtime] { runtime.requestStop(); },
        [](const char* audio, const char* subtitles) {
            reo::audio::applyEnvironmentLevels(audio);
            reo::subtitles::applyEnvironment(subtitles);
        });
#endif
    runtime.run();

#if defined(REO_BUILD_NATIVE_RESOURCE_OWNER)
    reo_cd_async::finish(runtime);
#endif

    if (const char* stats = std::getenv("REO_GS_TRI_BATCH_STATS"); stats && std::atoi(stats) != 0) {

        extern uint64_t ps2GsTriangleBatchStat(unsigned);

        fprintf(
            stderr,
            "[GS-TRI-BATCH] parallel_batches=%llu parallel_triangles=%llu serial_triangles=%llu\n",

            static_cast<unsigned long long>(ps2GsTriangleBatchStat(0)),

            static_cast<unsigned long long>(ps2GsTriangleBatchStat(1)),

            static_cast<unsigned long long>(ps2GsTriangleBatchStat(2)));
    }

    // run() has joined all guest/IRQ/GS workers; format/export only now.

    reo_game_clock::export_after_join();

    reo_actor_origin::export_after_join();
    reo_ground_origin::export_after_join();

    reoPad2Stop(); // feeder writes guest RAM; stop it before the runtime is destroyed

    printf("\n[BOOT] ========================================\n");

    printf("[BOOT] Execution ended.\n");

    return 0;
}
