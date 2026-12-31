// The production hook with a controlled guest runtime; no game data is needed.
//   c++ -std=c++20 -DREO_GAME_FILE1 tools/scene_subtitle_check/check.cpp -o check && ./check
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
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
};
constexpr uint32_t PS2_RAM_SIZE = 32u * 1024u * 1024u;
#define GPR_U32(c, n) uint32_t((c)->r[n])
#define SET_GPR_U32(c, n, v) ((c)->r[n] = uint32_t(v))
#include "../../recomp/overrides/reo_scene_subtitles.h"

unsigned checks = 0, calls = 0;
R5900Context received;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
void enqueueStub(uint8_t*, R5900Context* ctx, PS2Runtime*) {
    ++calls;
    received = *ctx;
    ctx->pc = GPR_U32(ctx, 31);
}

int main() try {
    using namespace reo::scene_subtitles;
    PS2Runtime runtime;
    bool rejected = false;
    try {
        install(runtime);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "A build without the enqueue service is reported");
    runtime.registerFunction(enqueue, enqueueStub);
    install(runtime);

    std::vector<uint8_t> ram(PS2_RAM_SIZE);
    const uint32_t jal = 0x0c000000u | (enqueue >> 2);
    // What a scene consumer passes: its height table entry plus 22 per line.
    auto line = [&](uint32_t returnPc, uint32_t count, uint32_t index, uint32_t height,
                    uint32_t instruction) {
        std::memcpy(ram.data() + returnPc - 8, &instruction, sizeof(instruction));
        R5900Context ctx;
        for (unsigned i = 1; i < 32; ++i)
            ctx.r[i] = 0x1000 + i;
        ctx.pc = enqueue;
        SET_GPR_U32(&ctx, 6, height + 22 * index);
        SET_GPR_U32(&ctx, 18, index);
        SET_GPR_U32(&ctx, 19, count);
        SET_GPR_U32(&ctx, 31, returnPc);
        const auto sent = ctx;
        const auto memory = ram;
        runtime.lookupFunction(ctx.pc)(ram.data(), &ctx, &runtime);
        check(ctx.pc == returnPc && ram == memory, "The original service runs on untouched memory");
        for (unsigned i = 0; i < 32; ++i)
            check(i == 6 || received.r[i] == sent.r[i], "Only the height can change");
        return GPR_U32(&received, 6);
    };
    for (uint32_t caller : sceneReturns) {
        // The US executable has heights for one and two lines; a third reads past its table.
        for (uint32_t index = 0; index < 3; ++index)
            for (uint32_t beyondTable : {0u, 348u})
                check(line(caller, 3, index, beyondTable, jal) == 336 + 22 * index,
                      "Three lines start at the height of two");
        check(line(caller, 1, 0, 348, jal) == 348, "One line keeps its height");
        check(line(caller, 2, 0, 336, jal) == 336 && line(caller, 2, 1, 336, jal) == 358,
              "Two lines keep their heights");
        check(line(caller, 3, 1, 0, 0) == 22, "Other code at the same address is left alone");
    }
    check(line(0x6ba0fc, 3, 1, 380, jal) == 402, "Other messages keep their height");
    check(calls == 21, "Every line is still queued once");
    std::printf("PASS %u scene subtitle checks\n", checks);
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
}
