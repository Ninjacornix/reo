// The production File #1 hook with a controlled guest runtime; no game data is needed.
//   c++ -std=c++20 -DREO_GAME_FILE1 tools/scene_subtitle_check/opening_check.cpp -o check && ./check
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>
struct R5900Context {
    uint64_t r[32]{};
    uint32_t pc = 0;
};
struct PS2Runtime {
    using Function = void (*)(uint8_t*, R5900Context*, PS2Runtime*);
    Function hook = nullptr;
    void registerOverlayFunction(uint32_t base, uint32_t magic, uint32_t idOffset, uint32_t id,
                                 uint32_t pc, Function function) {
        if (base != 0x570000 || magic != 0x336f574d || idOffset != 4 || id != 3 || pc != 0x5efd00)
            throw std::runtime_error("The hook belongs to the gameplay overlay");
        hook = function;
    }
};
constexpr uint32_t PS2_RAM_SIZE = 32u * 1024u * 1024u;
#define GPR_U32(c, n) uint32_t((c)->r[n])
#define SET_GPR_U32(c, n, v) ((c)->r[n] = uint32_t(v))
#include "../../recomp/overrides/reo_opening_clock.h"

using namespace reo::opening_clock;
constexpr uint32_t stream = 0x1000000;
unsigned checks = 0, calls = 0, shownAt = 0;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
// The comparison of the original routine: one event, on its exact frame, at half rate.
void o2_005EFD00_0x5efd00(uint8_t* ram, R5900Context* ctx, PS2Runtime*) {
    ++calls;
    const uint32_t event = word(ram, eventStream);
    if (event && (word(ram, event) >> 16) / 2 == (word(ram, counter) & 0xffff) / 2) {
        const uint32_t none = 0;
        std::memcpy(ram + eventStream, &none, 4);
        shownAt = 1;
    }
    ctx->pc = GPR_U32(ctx, 31);
}
int main() try {
    PS2Runtime runtime;
    install(runtime);
    std::vector<uint8_t> ram(PS2_RAM_SIZE);
    // Plays an opening whose movie starts on the given frame; returns the frame that shows the event.
    auto play = [&](uint32_t movieFrame, uint32_t eventFrame) {
        const uint32_t record = eventFrame << 16;
        std::memcpy(ram.data() + stream, &record, 4);
        std::memcpy(ram.data() + eventStream, &stream, 4);
        for (uint32_t frame = 0; frame < 2000; frame += 2) {
            ram[movieStarted] = frame >= movieFrame;
            std::memcpy(ram.data() + counter, &frame, 4);
            R5900Context ctx;
            ctx.pc = subtitleEvents;
            SET_GPR_U32(&ctx, 31, 0x5ee8d0);
            shownAt = 0;
            runtime.hook(ram.data(), &ctx, &runtime);
            check(ctx.pc == 0x5ee8d0 && word(ram.data(), counter) == frame,
                  "The game keeps its own counter");
            if (shownAt)
                return frame;
        }
        return UINT32_MAX;
    };
    check(play(8, 976) == 942, "A fast load shows the subtitle as early as the disc expects");
    check(play(40, 976) == 974 && play(42, 976) == 976,
          "A load as long as the original changes nothing");
    check(play(200, 976) == 976, "A slower load changes nothing either");
    check(play(8, 976) == 942, "Every opening measures its own load");
    check(play(8, 10) == 0 && play(8, 42) == 8,
          "An event inside the skipped frames is shown, not lost");
    std::memset(ram.data() + eventStream, 0, 4);
    R5900Context ctx;
    ctx.pc = subtitleEvents;
    runtime.hook(ram.data(), &ctx, &runtime);
    check(calls > 1000, "The original routine always runs");
    std::printf("PASS %u opening subtitle checks\n", checks);
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
}
