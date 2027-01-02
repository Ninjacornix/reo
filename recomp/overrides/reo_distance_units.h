#pragma once
#ifndef GPR_U32
#include "ps2_runtime_macros.h"
#endif
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>

// File #2 character log. The distance is kept in centimeters; the US executable shows it in miles,
// multiplying the kilometers by 0.62. The PAL executable has the same code without that step and
// labels it "km". When a translation changes the US label to "km", the number must match it.
namespace reo::distance_units {
using GuestFunction = void (*)(uint8_t*, R5900Context*, PS2Runtime*);
// The log asks for its labels here, before it formats any value.
inline constexpr uint32_t labels = 0x14e160, distanceLabel = 0x258f18, milesPerKilometer = 0x5b7c60;
inline GuestFunction originalLabels = nullptr;

inline void logLabels(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    constexpr float us = 0.62f, metric = 1.0f;
    if (std::memcmp(ram + distanceLabel, "km", 3) == 0 &&
        std::memcmp(ram + milesPerKilometer, &us, sizeof(us)) == 0)
        std::memcpy(ram + milesPerKilometer, &metric, sizeof(metric));
    originalLabels(ram, ctx, runtime);
}
inline void install(PS2Runtime& runtime) {
    if (!runtime.hasFunction(labels))
        throw std::runtime_error("Character log label service unavailable");
    originalLabels = runtime.lookupFunction(labels);
    runtime.registerFunction(labels, logLabels);
    std::fprintf(stderr, "[DISTANCE-UNITS-1] installed\n");
}
} // namespace reo::distance_units
