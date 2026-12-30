#pragma once
#include "runtime/gs/performance.h"
#include "reo_game_clock_observer.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>

namespace reo_performance {
// The player's actor-input function, its caller in the room update, and the state read there.
// File #2's is the same function rebuilt: same prologue, reached from the room update at 690300.
struct Game {
    const char* serial;
    uint32_t entry, caller, actors, stride, phase, local, frame, paused, scenario, room;
};
inline constexpr Game File1{"SLUS-20765", 0x1b0b80, 0x66a0d8, 0x4a5c30, 0x10e0,
                            0x4badd0, 0x4baded, 0x4bade8, 0x4badf8, 0x3243da, 0x3243dc};
inline constexpr Game File2{"SLUS-20984", 0x13c740, 0x690308, 0x4c5e10, 0x1100,
                            0x4db390, 0x4db3ad, 0x4db3a8, 0x4db3b8, 0x30095a, 0x30095c};
#if defined(REO_GAME_FILE2)
inline constexpr const Game& game = File2;
#else
inline constexpr const Game& game = File1;
#endif
inline uint8_t* ram = nullptr;
inline reo::performance::UpdateTracker tracker;
// One line per second of play in the game log: where the player is and how the updates ran.
struct Trace {
    std::chrono::steady_clock::time_point start{}, last{};
    unsigned updates = 0;
    double worst_ms = 0;
};
inline Trace trace;
inline void trace_update(uint32_t actor) {
    const auto now = std::chrono::steady_clock::now();
    const auto ms = [](auto span) { return std::chrono::duration<double, std::milli>(span).count(); };
    if (trace.start == std::chrono::steady_clock::time_point{}) {
        trace.start = trace.last = now;
        return;
    }
    trace.worst_ms = std::max(trace.worst_ms, ms(now - trace.last));
    trace.last = now;
    ++trace.updates;
    const double elapsed = ms(now - trace.start);
    if (elapsed < 1000.0) return;
    float x = 0, z = 0;
    std::memcpy(&x, ram + actor + 0x38, sizeof(x));
    std::memcpy(&z, ram + actor + 0x40, sizeof(z));
    const std::time_t clock = std::time(nullptr);
    char hour[16] = {};
    std::strftime(hour, sizeof(hour), "%H:%M:%S", std::localtime(&clock));
    std::fprintf(stderr, "[UPS-TRACE] %s ups=%.1f worst_ms=%.1f scenario=%u room=%u x=%.0f z=%.0f paused=%u\n",
                 hour, trace.updates * 1000.0 / elapsed, trace.worst_ms,
                 unsigned(reo_game_clock::half(ram, game.scenario)), unsigned(reo_game_clock::half(ram, game.room)),
                 double(x), double(z), unsigned(ram[game.paused]));
    trace.start = now;
    trace.updates = 0;
    trace.worst_ms = 0;
}
inline void configure(const char* serial, uint8_t* memory, size_t bytes) {
    if (!reo::performance::enabled()) return;
    if (!serial || std::strcmp(serial, game.serial) || !memory || bytes != PS2_RAM_SIZE ||
        reo_game_clock::word(memory, game.entry) != 0x27bdffd0u ||
        reo_game_clock::word(memory, game.entry + 4) != 0xffbf0020u ||
        reo_game_clock::word(memory, game.entry + 8) != 0x7fb10010u ||
        reo_game_clock::word(memory, game.entry + 12) != 0x7fb00000u) return;
    ram = memory;
    tracker = {};
    reo::performance::updates.store(0, std::memory_order_relaxed);
    std::fprintf(stderr, "[PERFORMANCE-OVERLAY] enabled; FPS=successful display presents, frame=present interval, UPS=original gameplay updates\n");
}
inline void sample(uint8_t* memory, R5900Context* context, PS2Runtime* runtime) {
    if (!ram || memory != ram || !context || !runtime ||
        runtime->memory().getRDRAM() != ram || context->pc != game.entry ||
        GPR_U32(context, 31) != game.caller || ram[game.phase] != 2) return;
    const auto id = ram[game.local];
    const uint32_t actor = game.actors + uint32_t(id) * game.stride;
    if (id >= 4 || GPR_U32(context, 4) != actor || !ram[actor]) return;
    if (tracker.observe(reo_game_clock::word(ram, game.frame))) {
        reo::performance::updates.fetch_add(1, std::memory_order_relaxed);
        trace_update(actor);
    }
}
}
