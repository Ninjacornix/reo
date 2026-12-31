#pragma once
#ifndef GPR_U32
#include "ps2_runtime_macros.h"
#endif
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>

// File #1 scene subtitles (dmNNN.bin). The US executable only has heights for one and two lines;
// with three it reads past the table and draws them at the top edge. The PAL executable has the
// same code and starts three lines at the height of two.
namespace reo::scene_subtitles {
using GuestFunction = void (*)(uint8_t*, R5900Context*, PS2Runtime*);
inline constexpr uint32_t enqueue = 0x1b4820, threeLineHeight = 336, lineSpacing = 22;
// Return addresses of the two overlay routines that queue the lines of a scene subtitle.
inline constexpr std::array<uint32_t, 2> sceneReturns{0x5ef9ec, 0x5efe40};
inline GuestFunction originalEnqueue = nullptr;

inline bool fromScene(const uint8_t* ram, uint32_t returnPc) {
    for (uint32_t address : sceneReturns) {
        if (returnPc != address)
            continue;
        // Overlays share these addresses, so require the original call.
        uint32_t instruction = 0;
        std::memcpy(&instruction, ram + address - 8, sizeof(instruction));
        return instruction == (0x0c000000u | (enqueue >> 2));
    }
    return false;
}
inline void queueLine(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    // s2 is the line index and s3 the number of lines.
    if (GPR_U32(ctx, 19) == 3 && fromScene(ram, GPR_U32(ctx, 31)))
        SET_GPR_U32(ctx, 6, threeLineHeight + lineSpacing * GPR_U32(ctx, 18));
    originalEnqueue(ram, ctx, runtime);
}
inline void install(PS2Runtime& runtime) {
    if (!runtime.hasFunction(enqueue))
        throw std::runtime_error("Scene subtitle service unavailable");
    originalEnqueue = runtime.lookupFunction(enqueue);
    runtime.registerFunction(enqueue, queueLine);
}
} // namespace reo::scene_subtitles
