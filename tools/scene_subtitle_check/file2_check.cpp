// The production File #2 hooks with a controlled guest runtime; no game data is needed.
//   c++ -std=c++20 -I. -DREO_GAME_FILE2 tools/scene_subtitle_check/file2_check.cpp -o check && ./check
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
struct R5900Context {
    uint64_t r[32]{};
    uint32_t pc = 0;
};
struct PS2Runtime {
    using Function = void (*)(uint8_t*, R5900Context*, PS2Runtime*);
    std::map<uint32_t, Function> functions;
    bool hasFunction(uint32_t pc) const {
        return functions.contains(pc);
    }
    Function lookupFunction(uint32_t pc) const {
        return functions.at(pc);
    }
    void registerFunction(uint32_t pc, Function function) {
        functions[pc] = function;
    }
    void registerOverlayFunction(uint32_t base, uint32_t magic, uint32_t idOffset, uint32_t id, uint32_t pc,
                                 Function function) {
        if (base != 0x58d000 || magic != 0x336f574d || idOffset != 4 || id != 3)
            throw std::runtime_error("The hooks belong to the gameplay overlay");
        functions[pc] = function;
    }
};
constexpr uint32_t PS2_RAM_SIZE = 32u * 1024u * 1024u;
#define GPR_U32(c, n) uint32_t((c)->r[n])
#define SET_GPR_U32(c, n, v) ((c)->r[n] = uint32_t(v))
#include "../../recomp/overrides/reo_scene_subtitles_file2.h"

using namespace reo::scene_subtitles_file2;
struct Queued {
    uint32_t x, y, duration, size;
    std::string text;
    bool operator==(const Queued&) const = default;
};
unsigned checks = 0;
std::vector<Queued> queued;
bool yield = false, full = false;
constexpr uint32_t resumed = enqueue + 0x40;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
template <class T> void put(std::vector<uint8_t>& bytes, size_t at, T value) {
    std::memcpy(bytes.data() + at, &value, sizeof(value));
}
void enqueueStub(uint8_t* ram, R5900Context* ctx, PS2Runtime*) {
    if (yield && ctx->pc == enqueue) { // a guest thread switch in the middle of the call
        ctx->pc = resumed;
        return;
    }
    check(GPR_U32(ctx, 29) % 16 == 0, "The guest stack stays aligned");
    queued.push_back({GPR_U32(ctx, 5), GPR_U32(ctx, 6), GPR_U32(ctx, 7), GPR_U32(ctx, 8),
                      reinterpret_cast<const char*>(ram + GPR_U32(ctx, 9))});
    const uint32_t record = full ? 0 : reo::subtitles::slots + uint32_t(queued.size() - 1) * 0x8c + 10;
    const uint32_t returnPc = GPR_U32(ctx, 31);
    for (unsigned i = 1; i < 29; ++i)
        ctx->r[i] = 0xdead;
    SET_GPR_U32(ctx, 2, record);
    ctx->pc = returnPc;
}
std::vector<uint8_t> makeTable(const std::vector<std::vector<std::string>>& slots) {
    std::vector<uint8_t> bytes(4 + 8 * slots.size());
    for (size_t i = 0; i < slots.size(); ++i) {
        size_t list = bytes.size();
        put(bytes, 4 + 8 * i, uint32_t(list));
        put(bytes, 8 + 8 * i, uint32_t(slots[i].size()));
        bytes.resize(list + 4 * slots[i].size());
        for (const auto& line : slots[i]) {
            put(bytes, list, uint32_t(bytes.size()));
            list += 4;
            bytes.insert(bytes.end(), line.begin(), line.end());
            bytes.push_back(0);
            bytes.resize((bytes.size() + 3) & ~size_t(3));
        }
    }
    put(bytes, 0, uint32_t(bytes.size()));
    bytes.resize(bytes.size() + 16 * slots.size(), 0xff);
    return bytes;
}

int main() try {
    PS2Runtime runtime;
    bool rejected = false;
    try {
        install(runtime);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "A build without the message queue is reported");
    runtime.registerFunction(enqueue, enqueueStub);
    runtime.registerFunction(resumed, enqueueStub);
    install(runtime);

    const auto texts = makeTable({{"<p1>One\r\n"},
                                  {"<p1>One\r\n", "<p1>Two\r\n"},
                                  {"<p1>One\r\n", "<p1>Two\r\n", "<p1>Three\r\n"},
                                  {"<p1>One\r\n", "<p1>Two\r\n", "<p1>Three\r\n", "<p1>Four\r\n"},
                                  {"<p1>\r\n"},
                                  {"1", "2", "3", "4", "5"},
                                  {std::string(127, 'x')},
                                  {std::string(128, 'x')}});
    for (uint32_t slot : {0u, 1u, 2u, 3u})
        check(subtitle(texts, slot).size() == slot + 1, "Every line is read");
    check(subtitle(texts, 6).size() == 1, "The longest line the queue can hold is accepted");
    for (uint32_t slot : {4u, 5u, 7u, 8u, 0xffffu})
        check(subtitle(texts, slot).empty(), "Blank, oversized and missing subtitles are not shown");
    for (size_t size = 0; size < texts.size(); ++size)
        subtitle({texts.begin(), texts.begin() + size}, 3);
    for (size_t at = 0; at + 4 <= texts.size(); at += 4)
        for (uint32_t bad : {0u, 3u, uint32_t(texts.size() - 1), 0x7fffffffu, 0xffffffffu}) {
            auto damaged = texts;
            put(damaged, at, bad);
            for (uint32_t slot = 0; slot < 9; ++slot)
                for (const auto& line : subtitle(damaged, slot))
                    check(line.size() <= maxText, "Damaged tables never give oversized lines");
        }

    std::vector<uint8_t> ram(PS2_RAM_SIZE);
    constexpr uint32_t stream = 0x1000000, controller = 0x1100000, stack = 0x1f00000, caller = 0x60cea0;
    auto run = [&](uint32_t entry, uint32_t slot, uint32_t frame, uint32_t eventFrame, bool halved, bool last) {
        put(ram, eventStream, stream);
        put(ram, controllerPointer, controller);
        put(ram, controller + 8, uint16_t(entry == playbackEvents ? frame : 0xeeee));
        put(ram, reo::opening_clock::counter, uint32_t(entry == mergedEvents ? frame : 0xeeee));
        ram[reo::opening_clock::movieStarted] = 1;
        ram[halfRate] = halved;
        put(ram, sceneNumber, uint16_t(40));
        put(ram, stream + 2, uint16_t(eventFrame));
        put(ram, stream + 6, uint16_t(slot));
        put(ram, stream + 8, uint32_t(91));
        put(ram, stream + eventSize + 2, uint16_t(last ? 0xffff : eventFrame + 10));
        R5900Context ctx;
        for (unsigned i = 1; i < 32; ++i)
            ctx.r[i] = 0x1000 + i;
        SET_GPR_U32(&ctx, 29, stack);
        SET_GPR_U32(&ctx, 31, caller);
        ctx.pc = entry;
        const auto sent = ctx;
        auto expected = ram;
        queued.clear();
        reo::subtitles::spokenSlots.fill(false);
        runtime.lookupFunction(entry)(ram.data(), &ctx, &runtime);
        check(ctx.pc == caller && std::memcmp(ctx.r, sent.r, sizeof(ctx.r)) == 0, "The caller's registers come back");
        const uint32_t next = reo::subtitles::readWord(ram.data(), eventStream);
        put(expected, eventStream, next);
        std::memcpy(expected.data() + stack - 128, ram.data() + stack - 128, 128);
        check(expected == ram, "Only the event pointer and unused stack change");
        return next;
    };
    reo::opening_clock::delay = reo::opening_clock::originalDelay;
    for (uint32_t entry : {playbackEvents, mergedEvents}) {
        tableScene = 40;
        table = texts;
        for (bool halved : {false, true}) {
            const uint32_t duration = entry == playbackEvents || halved ? 45 : 91;
            const std::vector<std::string> lines{"<p1>One\r\n", "<p1>Two\r\n", "<p1>Three\r\n", "<p1>Four\r\n"};
            const uint32_t height[]{348, 336, 336, 312};
            for (bool interrupted : {false, true})
                for (uint32_t slot = 0; slot < 4; ++slot) {
                    yield = interrupted;
                    check(run(entry, slot, 200, 200, halved, false) == stream + eventSize, "The next event is selected");
                    std::vector<Queued> wanted;
                    for (uint32_t i = 0; i <= slot; ++i)
                        wanted.push_back({0, height[slot] + 22 * i, duration, 24, lines[i]});
                    check(queued == wanted, "Lines, heights and duration follow the PAL executable");
                    for (uint32_t i = 0; i < 32; ++i)
                        check(reo::subtitles::spokenSlots[i] == (i <= slot), "The Subtitles switch covers every line");
                }
            yield = false;
            check(run(entry, 0, 200, 200, halved, true) == 0, "The last event ends the stream");
            check(run(entry, 0, 199, 200, halved, false) == stream && queued.empty(), "An event waits for its frame");
            check((run(entry, 0, 201, 200, halved, false) == stream) == (entry == playbackEvents && !halved),
                  "At half rate two frames share an event, and the opening also shows a late one");
            check(run(entry, 4, 200, 200, halved, false) == stream + eventSize && queued.empty(),
                  "A blank subtitle only advances the stream");
        }
        full = true;
        run(entry, 2, 200, 200, true, false);
        check(queued.size() == 3, "A full queue is not an error");
        full = false;
        // Without a translation the original empty routine is unchanged, including its memory.
        table.clear();
        check(run(entry, 0, 200, 200, true, false) == stream && queued.empty(), "English draws nothing");
        table = texts;
        tableScene = 26;
        check(run(entry, 0, 200, 200, true, false) == stream && queued.empty() && tableScene == 40,
              "Another scene does not reuse the previous texts");
    }
    reo::opening_clock::delay = 6;
    table = texts;
    tableScene = 40;
    check(run(mergedEvents, 0, 165, 200, true, false) == stream, "An opening subtitle waits for the corrected frame");
    check(run(mergedEvents, 0, 166, 200, true, false) == stream + eventSize, "The opening makes up for the faster load");
    check(run(playbackEvents, 0, 166, 200, true, false) == stream, "Other scenes keep their own frame");
    std::printf("PASS %u File #2 scene subtitle checks\n", checks);
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
}
