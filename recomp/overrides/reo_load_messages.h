#pragma once
#ifndef GPR_U32
#include "ps2_runtime_macros.h"
#endif
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

void o2_006DE4D0_0x6de4d0(uint8_t*, R5900Context*, PS2Runtime*);

// File #1 messages shown while a scene loads. Their first line can be "Meanwhile...", which the game leaves
// out for the player who triggered the scene. The US executable finds that line by its English text, so it never
// matches a translation. The PAL texts mark it with an '@' instead, and this hook follows the PAL rule.
namespace reo::load_messages {
inline constexpr uint32_t gameplayOverlay = 0x570000, overlayMagic = 0x336f574d, gameplayId = 3;
inline constexpr uint32_t decodeText = 0x6de4d0, workText = 0x28, textSize = 64;
// Who triggered the scene: the actor's index, and per actor the number of its player, from 1.
inline constexpr uint32_t sceneActor = 0x38ece0, actorPlayers = 0x4baa50, local = 0x4baded;
inline constexpr char mark = '@';

inline bool localPlayerTriggered(const uint8_t* ram) {
    uint32_t actor = 0;
    std::memcpy(&actor, ram + sceneActor, sizeof(actor));
    const uint32_t player = actorPlayers + actor;
    return player < PS2_RAM_SIZE && ram[player] == ram[local] + 1;
}
inline void decode(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t target = (GPR_U32(ctx, 4) & 0x1fffffffu) + workText, source = GPR_U32(ctx, 5) & 0x1fffffffu;
    if (std::max(target, source) > PS2_RAM_SIZE - textSize || ram[source] != uint8_t(~mark)) {
        o2_006DE4D0_0x6de4d0(ram, ctx, runtime);
        return;
    }
    std::string text;
    for (uint32_t i = 1; i < textSize - 1 && ram[source + i]; ++i)
        text += char(~ram[source + i]);
    const size_t line = text.find('\n');
    if (line != std::string::npos && localPlayerTriggered(ram))
        text.erase(0, line + 1);
    std::memcpy(ram + target, text.c_str(), text.size() + 1);
    ctx->pc = GPR_U32(ctx, 31);
}
inline void install(PS2Runtime& runtime) {
    runtime.registerOverlayFunction(gameplayOverlay, overlayMagic, 4u, gameplayId, decodeText, decode);
    std::fprintf(stderr, "[LOAD-MESSAGES-1] installed\n");
}
} // namespace reo::load_messages
