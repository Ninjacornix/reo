#pragma once
#include "ps2_runtime.h"
#include "reo_pad_tap.h"
#ifndef GPR_U32
#include "ps2_runtime_macros.h"
#endif
#include "../../runtime/cheats/outbreak_cheats.h"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <cstdlib>

#if defined(REO_GAME_FILE2)
extern void o2_006BD820_0x6bd820(uint8_t*, R5900Context*, PS2Runtime*);
extern void o2_006C4240_0x6c4240(uint8_t*, R5900Context*, PS2Runtime*);
extern void o2_005D9700_0x5d9700(uint8_t*, R5900Context*, PS2Runtime*);
#else
extern void o2_0068C7B0_0x68c7b0(uint8_t*, R5900Context*, PS2Runtime*);
extern void o2_00692C10_0x692c10(uint8_t*, R5900Context*, PS2Runtime*);
extern void o2_005BA530_0x5ba530(uint8_t*, R5900Context*, PS2Runtime*);
#endif

namespace reo::cheats {
#if defined(REO_GAME_FILE2)
inline constexpr Game selectedGame = Game::File2;
inline constexpr uint32_t frameService = 0x1edcb0u;
inline constexpr uint32_t escapeTimerService = 0x6bd820u, gameplayOverlayBase = 0x58d000u;
inline constexpr uint32_t scriptCountdown = 0x6c4240u, roomCountdown = 0x5d9700u;
inline constexpr uint32_t countdownValues = 0x4db338u, countdownActions = 0x4db348u;
inline constexpr uint32_t roomCountdownGate = 0x3d2ebcu, roomCountdownRecord = 0x3d2ec0u,
                          eventFlags = 0x4d9f60u;
#else
inline constexpr Game selectedGame = Game::File1;
inline constexpr uint32_t frameService = 0x19f6c0u;
inline constexpr uint32_t escapeTimerService = 0x68c7b0u, gameplayOverlayBase = 0x570000u;
inline constexpr uint32_t scriptCountdown = 0x692c10u, roomCountdown = 0x5ba530u;
inline constexpr uint32_t countdownValues = 0x4bad88u, countdownActions = 0x4bad98u;
inline constexpr uint32_t roomCountdownGate = 0x3b64bcu, roomCountdownRecord = 0x3b64c0u,
                          eventFlags = 0x4b9a80u;
#endif
inline std::vector<Write> active;
inline unsigned builtinFlags = 0;
inline void (*originalService)(uint8_t*, R5900Context*, PS2Runtime*) = nullptr;
inline ShownCountdowns shownCountdowns;
// The game draws a countdown in two ways: a script operation names the timer, or a room record does.
inline void showScriptCountdown(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    if (ctx->pc == scriptCountdown)
        if (const auto payload = GPR_U32(ctx, 4) & 0x1ffffffu;
            payload && payload <= PS2_RAM_SIZE - 12)
            shownCountdowns.show(word(ram, payload + 8));
#if defined(REO_GAME_FILE2)
    o2_006C4240_0x6c4240(ram, ctx, runtime);
#else
    o2_00692C10_0x692c10(ram, ctx, runtime);
#endif
}
inline bool eventFlag(const uint8_t* ram, uint32_t id) {
    const uint32_t address = eventFlags + (id >> 5) * 4;
    return address < 0x1fffffdu && ((word(ram, address) >> (id & 31)) & 1u);
}
inline void markRoomCountdown(const uint8_t* ram) {
#if defined(REO_GAME_FILE2)
    // These scenarios draw a status glyph or their own counters instead.
    const uint16_t scenario = half(ram, 0x30095au);
    if (scenario == 0x1a || scenario == 0x1b || scenario == 0x1d || scenario == 0x1e)
        return;
#endif
    const uint32_t record = word(ram, roomCountdownRecord) & 0x1ffffffu;
    if (!record || record > 0x1ffff00u || !word(ram, roomCountdownGate) ||
        eventFlag(ram, word(ram, record + 0x70)))
        return;
    shownCountdowns.show(
        word(ram, record + (eventFlag(ram, word(ram, record + 0x6c)) ? 0x64 : 0x60)));
}
inline void showRoomCountdown(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    if (ctx->pc == roomCountdown)
        markRoomCountdown(ram);
#if defined(REO_GAME_FILE2)
    o2_005D9700_0x5d9700(ram, ctx, runtime);
#else
    o2_005BA530_0x5ba530(ram, ctx, runtime);
#endif
}
inline void escapeTimers(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    // The original updater decrements eight signed 30 Hz countdowns and sets
    // their expiry flags. Hold only those shown on screen: events also wait on
    // these timers, and freezing them all left the player stuck. Script waits
    // and total play time are updated by separate functions.
    if (ctx->pc == escapeTimerService && (builtinFlags & InfiniteEscapeTime)) {
        static const bool diagnostic = std::getenv("REO_CHEAT_DIAG") != nullptr;
        const unsigned started = shownCountdowns.hold(ram, countdownValues, countdownActions);
        for (uint32_t i = 0; diagnostic && i < ShownCountdowns::count; ++i)
            if (started & (1u << i))
                std::fprintf(stderr, "[CHEATS] countdown %u held at %u\n", i,
                             unsigned(half(ram, countdownValues + i * 2)) - 1u);
    }
#if defined(REO_GAME_FILE2)
    o2_006BD820_0x6bd820(ram, ctx, runtime);
#else
    o2_0068C7B0_0x68c7b0(ram, ctx, runtime);
#endif
}
inline void service(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    // Original per-frame service, on the guest owner. Never write from a host timer.
    if (ctx->pc == frameService) {
        apply(active, ram, false);
        if (builtinFlags & InventoryReserve) {
            static InventoryControls controls;
            if (controls.update(ram, selectedGame, reo_pad_tap::latest().pressed))
                std::fprintf(stderr, "[MOD-INVENTORY-1] transferred item\n");
        }
        const auto result = applyBuiltins(builtinFlags, ram, selectedGame);
        static bool unlocksReported = false;
        if (result.unlocks && !unlocksReported) {
            unlocksReported = true;
            std::fprintf(stderr, "[CHEATS-ONLINE-UNLOCK-1] progression\n");
            if constexpr (selectedGame == Game::File2)
                std::fprintf(stderr, "[CHEATS-UNLOCK-FILE2-1] progression\n");
            else
                std::fprintf(stderr, "[CHEATS-UNLOCK-1] progression\n");
        }
        static unsigned gameplayFrames = 0;
        if (result.active) {
            static const bool diagnostic = std::getenv("REO_CHEAT_DIAG") != nullptr;
            if (gameplayFrames++ == 0 || (diagnostic && gameplayFrames % 300 == 0))
                std::fprintf(
                    stderr,
                    "[CHEATS] player=%u builtins=%u health=%u/%u virus=%u firearmSlots=%u\n",
                    result.player, builtinFlags, result.health, result.maximum, result.virus,
                    result.ammunitionSlots);
        }
        static bool reported = false;
        if (!reported) {
            reported = true;
            std::fprintf(stderr, "[CHEATS] frame data writes active on guest service\n");
        }
    }
    originalService(ram, ctx, runtime);
}
inline void install(PS2Runtime& runtime) {
#ifdef _WIN32
    const wchar_t* file = _wgetenv(L"REO_CHEATS_FILE");
#else
    const char* file = std::getenv("REO_CHEATS_FILE");
#endif
    if (!file || !*file)
        return;
    std::ifstream input{std::filesystem::path(file)};
    if (!input)
        throw std::runtime_error("Cannot open selected cheat manifest");
    auto program = parseProgram(input);
    active = std::move(program.writes);
    builtinFlags = program.builtins;
    if (builtinFlags & InventoryReserve) {
        if (std::getenv("REO_COOP_HOST") || std::getenv("REO_NETCODE"))
            throw std::runtime_error("Inventory Reserve requires offline play");
        reo_pad_tap::inventory_reserve.store(true);
    }
    if (active.empty() && !builtinFlags)
        return;
    originalService = runtime.lookupFunction(frameService);
    if (!originalService || originalService == service)
        throw std::runtime_error("Cheat frame service unavailable");
    apply(active, runtime.memory().getRDRAM(), true);
    runtime.registerFunction(frameService, service);
    if (builtinFlags & MaxResultsPoints)
        std::fprintf(stderr, "[CHEATS-POINTS-1] maximum results points\n");
    if (builtinFlags & InfiniteEscapeTime) {
        // Overlay-aware dispatch prevents replacing an unrelated function
        // when a menu or results overlay occupies the same guest address.
        runtime.registerOverlayFunction(gameplayOverlayBase, 0x336f574du, 4u, 3u,
                                        escapeTimerService, escapeTimers);
        runtime.registerOverlayFunction(gameplayOverlayBase, 0x336f574du, 4u, 3u, scriptCountdown,
                                        showScriptCountdown);
        runtime.registerOverlayFunction(gameplayOverlayBase, 0x336f574du, 4u, 3u, roomCountdown,
                                        showRoomCountdown);
        std::fprintf(stderr, "[CHEATS-ESCAPE-1] active countdown frozen\n");
    }
    if constexpr (selectedGame == Game::File2) {
        std::fprintf(stderr, "[CHEATS-FILE2-1] health infection ammo data\n");
        if (builtinFlags & UnlockFile3Characters)
            std::fprintf(stderr, "[CHEATS-FILE3-NPCS-1] hidden characters\n");
    }
    std::fprintf(stderr,
                 "[CHEATS] loaded %zu data writes, builtins=%u; original frame service retained\n",
                 active.size(), builtinFlags);
}
} // namespace reo::cheats
