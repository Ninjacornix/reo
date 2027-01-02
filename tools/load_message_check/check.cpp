// The production hook with a controlled guest runtime; no game data is needed.
//   c++ -std=c++20 tools/load_message_check/check.cpp -o check && ./check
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
    void registerOverlayFunction(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t pc, Function function) {
        functions[pc] = function;
    }
};
constexpr uint32_t PS2_RAM_SIZE = 32u * 1024u * 1024u;
#define GPR_U32(c, n) uint32_t((c)->r[n])
#include "../../recomp/overrides/reo_load_messages.h"

unsigned checks = 0, originals = 0;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
void o2_006DE4D0_0x6de4d0(uint8_t*, R5900Context* ctx, PS2Runtime*) {
    ++originals;
    ctx->pc = GPR_U32(ctx, 31);
}

int main() try {
    using namespace reo::load_messages;
    PS2Runtime runtime;
    install(runtime);
    constexpr uint32_t work = 0x755c90, source = 0x500000, returnPc = 0x6de718;
    constexpr uint8_t untouched = 0xaa;

    // What the game shows, and that nothing else changes. Text past its field must not be read.
    auto shown = [&](const std::string& message, uint8_t localPlayer, uint8_t scenePlayer) {
        std::vector<uint8_t> ram(PS2_RAM_SIZE);
        const uint32_t actor = 1;
        std::memcpy(ram.data() + sceneActor, &actor, sizeof(actor));
        ram[actorPlayers + actor] = scenePlayer;
        ram[local] = localPlayer;
        std::memset(ram.data() + work + workText, untouched, textSize);
        std::memset(ram.data() + source, 'x', 2 * textSize);
        for (size_t i = 0; i < message.size(); ++i)
            ram[source + i] = uint8_t(~message[i]);
        if (message.size() < textSize)
            ram[source + message.size()] = 0;
        auto expected = ram;
        R5900Context ctx;
        ctx.pc = decodeText;
        ctx.r[4] = work;
        ctx.r[5] = source;
        ctx.r[31] = returnPc;
        runtime.functions.at(decodeText)(ram.data(), &ctx, &runtime);
        check(ctx.pc == returnPc, "The hook returns to the game");
        std::memcpy(expected.data() + work + workText, ram.data() + work + workText, textSize);
        check(ram == expected, "Only the text of the message changes");
        if (ram[work + workText] == untouched)
            return std::string();
        return std::string(reinterpret_cast<const char*>(ram.data() + work + workText));
    };
    check(shown("Meanwhile...\nRooftop", 0, 1).empty() && originals == 1,
          "US messages are left to the original code");
    check(shown("5 minutos...\nAzotea", 0, 1).empty() && originals == 2, "So are translated ones without a mark");
    check(shown("@Mientras tanto...\nAzotea", 0, 1) == "Azotea",
          "The player who triggered the scene does not see the marked line");
    check(shown("@Mientras tanto...\nAzotea", 2, 3) == "Azotea", "That holds for every player");
    check(shown("@Mientras tanto...\nAzotea", 0, 2) == "Mientras tanto...\nAzotea",
          "For the others only the mark goes away");
    check(shown("@Mientras tanto...\nAzotea", 0, 0) == "Mientras tanto...\nAzotea",
          "An actor that no player controls is another one");
    check(shown("@Canal", 0, 1) == "Canal", "A message with one line keeps it");
    check(shown("@" + std::string(100, 'a'), 0, 2) == std::string(textSize - 2, 'a'),
          "A text without an end stops at its field");
    check(originals == 2, "Marked messages do not reach the original code");
    std::printf("PASS %u loading message checks\n", checks);
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
}
