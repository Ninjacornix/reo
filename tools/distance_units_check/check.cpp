// The production hook with a controlled guest runtime; no game data is needed.
//   c++ -std=c++20 tools/distance_units_check/check.cpp -o check && ./check
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
#include <vector>
struct R5900Context {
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
#define GPR_U32(c, n) 0u
#include "../../recomp/overrides/reo_distance_units.h"

unsigned checks = 0, calls = 0;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
void labelsStub(uint8_t*, R5900Context*, PS2Runtime*) {
    ++calls;
}

int main() try {
    using namespace reo::distance_units;
    PS2Runtime runtime;
    bool rejected = false;
    try {
        install(runtime);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "A build without the label service is reported");
    runtime.registerFunction(labels, labelsStub);
    install(runtime);

    // The scale the log uses after asking for its labels.
    auto scale = [&](const char* label, float value) {
        std::vector<uint8_t> ram(32u * 1024u * 1024u);
        std::memcpy(ram.data() + distanceLabel, label, std::strlen(label) + 1);
        std::memcpy(ram.data() + milesPerKilometer, &value, sizeof(value));
        auto expected = ram;
        R5900Context ctx;
        runtime.lookupFunction(labels)(ram.data(), &ctx, &runtime);
        std::memcpy(&value, ram.data() + milesPerKilometer, sizeof(value));
        std::memcpy(expected.data() + milesPerKilometer, &value, sizeof(value));
        check(ram == expected, "Nothing else in memory changes");
        return value;
    };
    check(scale("miles", 0.62f) == 0.62f, "The US label keeps miles");
    check(scale("km", 0.62f) == 1.0f, "A km label shows kilometers");
    check(scale("km", 1.0f) == 1.0f, "Opening the log again changes nothing");
    check(scale("kmh", 0.62f) == 0.62f, "Only the exact label counts");
    check(scale("km", 3.0f) == 3.0f, "Another overlay's data is left alone");
    check(calls == 5, "The original service always runs");
    std::printf("PASS %u distance unit checks\n", checks);
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
}
