#pragma once
#ifndef GPR_U32
#include "ps2_runtime_macros.h"
#endif
#include <algorithm>
#include <cstdint>
#include <cstring>

// The movie that opens a scenario. Its subtitles follow a frame counter that the game starts before the
// movie is ready, so they depend on how long it takes to load. The subtitle times of the disc expect the
// voices to start about 40 frames into that count; here the movie is ready in about 8, which would show
// every line more than half a second late. Scenes that wait for their movie do not use this counter.
namespace reo::opening_clock {
#if defined(REO_GAME_FILE2)
inline constexpr uint32_t counter = 0x3ab728, movieStarted = 0x4db392;
#else
inline constexpr uint32_t counter = 0x38eca8, movieStarted = 0x4badd2;
#endif
inline constexpr uint32_t originalDelay = 40;
inline uint32_t delay = 0;

inline uint32_t word(const uint8_t* ram, uint32_t address) {
    uint32_t value = 0;
    address &= 0x1fffffffu;
    if (address <= PS2_RAM_SIZE - sizeof(value))
        std::memcpy(&value, ram + address, sizeof(value));
    return value;
}
// The frame to compare with the next event, once per update. An event already due gets its own frame,
// because the game only accepts exact matches.
inline uint32_t frameFor(const uint8_t* ram, uint32_t eventFrame) {
    const uint32_t frame = word(ram, counter);
    if (!ram[movieStarted])
        delay = frame;
    return std::min(eventFrame, frame + originalDelay - std::min(delay, originalDelay));
}
} // namespace reo::opening_clock

#if defined(REO_GAME_FILE1)
void o2_005EFD00_0x5efd00(uint8_t*, R5900Context*, PS2Runtime*);

namespace reo::opening_clock {
inline constexpr uint32_t subtitleEvents = 0x5efd00, eventStream = 0x3901d0;

inline void showSubtitles(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t event = word(ram, eventStream), frame = word(ram, counter);
    const uint32_t corrected = frameFor(ram, event ? word(ram, event) >> 16 : UINT32_MAX);
    std::memcpy(ram + counter, &corrected, sizeof(corrected));
    o2_005EFD00_0x5efd00(ram, ctx, runtime);
    std::memcpy(ram + counter, &frame, sizeof(frame));
}
inline void install(PS2Runtime& runtime) {
    runtime.registerOverlayFunction(0x570000u, 0x336f574du, 4u, 3u, subtitleEvents, showSubtitles);
}
} // namespace reo::opening_clock
#endif
