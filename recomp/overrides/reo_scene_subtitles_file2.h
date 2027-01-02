#pragma once
#include "../../runtime/assets/overlay.h"
#include "reo_opening_clock.h"
#include "reo_subtitles.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

// File #2 scene subtitles (dmNNN.bin). The scene files of the US disc keep the subtitle events, but the
// US executable neither loads the texts nor reads the events: both routines that did it in the PAL one are
// empty here. These hooks fill them and draw with the game's own message queue, as the PAL executable does.
// The US texts are blank, so only a scene table replaced by a translation or an asset pack is used.
namespace reo::scene_subtitles_file2 {
using GuestFunction = void (*)(uint8_t*, R5900Context*, PS2Runtime*);
inline constexpr uint32_t gameplayOverlay = 0x58d000, overlayMagic = 0x336f574d, gameplayId = 3;
inline constexpr uint32_t playbackEvents = 0x60e0a0, mergedEvents = 0x60e370, enqueue = 0x140210;
inline constexpr uint32_t eventStream = 0x3acbd0, controllerPointer = 0x7a5238;
inline constexpr uint32_t halfRate = 0x30094c, sceneNumber = 0x30095a;
inline constexpr uint32_t eventSize = 0x18, letterSize = 24, lineSpacing = 22, maxText = 127;
inline constexpr std::array<uint32_t, 4> heights{348, 336, 336, 312}; // by number of lines, from the PAL executable

using Lines = std::vector<std::string>;
inline bool hasText(const Lines& lines) {
    for (const auto& line : lines) {
        bool tag = false;
        for (unsigned char c : line) {
            if (c == '<') tag = true;
            else if (c == '>') tag = false;
            else if (!tag && !std::isspace(c)) return true;
        }
    }
    return false;
}
// Lines of one subtitle; empty when the table does not have it or the game could not show it.
inline Lines subtitle(const std::vector<uint8_t>& table, uint32_t slot) {
    const auto word = [&](uint64_t at) { return at + 4 <= table.size() ? assets::u32(table.data() + at) : 0u; };
    const uint32_t effects = word(0);
    if (effects < 4 || effects > table.size() || slot >= (table.size() - effects) / 16 || 4 + 8ull * (slot + 1) > effects)
        return {};
    const uint32_t reference = word(4 + 8ull * slot), count = word(8 + 8ull * slot);
    if (!reference || !count || count > heights.size() || uint64_t(reference) + 4 * count > effects) return {};
    Lines lines;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t text = word(uint64_t(reference) + 4 * i);
        if (text >= effects) return {};
        const auto begin = table.begin() + text, end = std::find(begin, table.begin() + effects, uint8_t(0));
        if (end == table.begin() + effects || end - begin > maxText) return {};
        lines.emplace_back(begin, end);
    }
    return hasText(lines) ? lines : Lines{};
}
inline std::vector<uint8_t> load(uint32_t scene) {
    char name[32];
    std::snprintf(name, sizeof(name), "R%03u.AFS/DM%03u.BIN", scene, scene);
    const auto source = assets::active ? assets::active->replacement(name) : nullptr;
    std::vector<uint8_t> table(source && source->size <= 0x10000 ? size_t(source->size) : 0);
    if (!table.empty()) source->read(0, table.size(), table.data());
    return table;
}
inline std::vector<uint8_t> table;
inline uint32_t tableScene = UINT32_MAX;
inline const std::vector<uint8_t>& currentTable(const uint8_t* ram) {
    const uint32_t scene = message_timing::half(ram, sceneNumber);
    if (scene != tableScene) {
        table = load(scene);
        tableScene = scene;
    }
    return table;
}
inline void queue(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime, const Lines& lines, uint32_t duration) {
    const uint32_t returnPc = GPR_U32(ctx, 31), sp = GPR_U32(ctx, 29), text = (sp & 0x1fffffffu) - (maxText + 1);
    decltype(ctx->r) saved;
    std::memcpy(saved, ctx->r, sizeof(saved));
    for (uint32_t i = 0; i < lines.size(); ++i) {
        // The queue copies the text, so the guest stack is enough to pass it.
        std::memcpy(ram + text, lines[i].c_str(), lines[i].size() + 1);
        SET_GPR_U32(ctx, 4, 0);
        SET_GPR_U32(ctx, 5, 0);
        SET_GPR_U32(ctx, 6, heights[lines.size() - 1] + lineSpacing * i);
        SET_GPR_U32(ctx, 7, duration);
        SET_GPR_U32(ctx, 8, letterSize);
        SET_GPR_U32(ctx, 9, sp - (maxText + 1));
        SET_GPR_U32(ctx, 29, sp - (maxText + 1));
        SET_GPR_U32(ctx, 31, returnPc);
        ctx->pc = enqueue;
        while (ctx->pc != returnPc && ctx->pc != 0) runtime->lookupFunction(ctx->pc)(ram, ctx, runtime);
        // The launcher's Subtitles switch hides spoken text, also while it is on screen.
        const int slot = subtitles::slotIndex(GPR_U32(ctx, 2), 10);
        if (slot >= 0) subtitles::spokenSlots[slot] = true;
        std::memcpy(ctx->r, saved, sizeof(saved));
    }
    ctx->pc = returnPc;
}
inline void events(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime, uint32_t frame, bool halveDuration) {
    const uint32_t event = subtitles::readWord(ram, eventStream) & 0x1fffffffu;
    const auto& texts = currentTable(ram);
    ctx->pc = GPR_U32(ctx, 31);
    if (texts.empty() || !event || event % 4 || event > PS2_RAM_SIZE - 2 * eventSize) return;
    const unsigned shift = ram[halfRate] ? 1 : 0;
    if (uint32_t(message_timing::half(ram, event + 2)) >> shift != (frame & 0xffff) >> shift) return;
    const uint32_t next = message_timing::half(ram, event + eventSize + 2) == 0xffff ? 0 : event + eventSize;
    const int32_t duration = int32_t(subtitles::readWord(ram, event + 8));
    const auto lines = subtitle(texts, message_timing::half(ram, event + 6));
    std::memcpy(ram + eventStream, &next, sizeof(next));
    if (!lines.empty()) queue(ram, ctx, runtime, lines, uint32_t(halveDuration ? duration / 2 : duration));
}
// A scene that plays on its own.
inline void playback(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t controller = subtitles::readWord(ram, controllerPointer) & 0x1fffffffu;
    events(ram, ctx, runtime, message_timing::half(ram, controller + 8), true);
}
// The movie that opens a scenario: several scene files merged into one.
inline void merged(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t event = subtitles::readWord(ram, eventStream);
    const uint32_t eventFrame = event ? subtitles::readWord(ram, event) >> 16 : UINT32_MAX;
    events(ram, ctx, runtime, opening_clock::frameFor(ram, eventFrame), ram[halfRate] != 0);
}
inline void install(PS2Runtime& runtime) {
    if (!runtime.hasFunction(enqueue)) throw std::runtime_error("Scene subtitle service unavailable");
    runtime.registerOverlayFunction(gameplayOverlay, overlayMagic, 4u, gameplayId, playbackEvents, playback);
    runtime.registerOverlayFunction(gameplayOverlay, overlayMagic, 4u, gameplayId, mergedEvents, merged);
}
} // namespace reo::scene_subtitles_file2
