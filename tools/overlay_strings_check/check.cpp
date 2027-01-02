// The production hooks with a controlled guest runtime; no game data is needed.
//   c++ -std=c++20 -I. tools/overlay_strings_check/check.cpp -o check && ./check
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
};
constexpr uint32_t PS2_RAM_SIZE = 32u * 1024u * 1024u;
#define GPR_U32(c, n) uint32_t((c)->r[n])
#define SET_GPR_U32(c, n, v) ((c)->r[n] = (v))
#include "recomp/overrides/reo_overlay_strings.h"

using namespace reo::overlay_strings;
unsigned checks = 0;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
template <class Action> bool rejects(Action action, const std::string& part) {
    try {
        action();
        return false;
    } catch (const std::exception& error) {
        return std::string(error.what()).find(part) != std::string::npos;
    }
}

constexpr uint32_t base = 0x570000, size = 0x1000, table = base + 0x800, data = base + 0x900;
constexpr uint32_t menu = 2, gameplay = 3;
constexpr uint32_t miles = 0x3f1eb852, kilometers = 0x3f800000;
uint32_t loading = menu, received = 0;

// The image the game would read from the disc.
void loaderStub(uint8_t* ram, R5900Context*, PS2Runtime*) {
    std::memset(ram + base, 0, size);
    reo::assets::put32(ram + base, overlayMagic);
    reo::assets::put32(ram + base + 4, loading);
    if (loading != menu)
        return;
    reo::assets::put32(ram + table, data);
    reo::assets::put32(ram + table + 4, data);
    reo::assets::put32(ram + table + 8, miles);
    std::strcpy(reinterpret_cast<char*>(ram + data), "OPTIONS");
    std::strcpy(reinterpret_cast<char*>(ram + data + 16), "%4dhours");
    std::strcpy(reinterpret_cast<char*>(ram + data + 32), "<< EMPTY >>");
}
void argument4(uint8_t*, R5900Context* ctx, PS2Runtime*) {
    received = GPR_U32(ctx, 4);
}
void argument5(uint8_t*, R5900Context* ctx, PS2Runtime*) {
    received = GPR_U32(ctx, 5);
}

struct Plan {
    std::vector<uint8_t> bytes;
    Plan& number(uint32_t value) {
        bytes.resize(bytes.size() + 4);
        reo::assets::put32(bytes.data() + bytes.size() - 4, value);
        return *this;
    }
    Plan& text(const std::string& value) {
        number(uint32_t(value.size()));
        bytes.insert(bytes.end(), value.begin(), value.end());
        return *this;
    }
    static Plan header(uint32_t game, uint32_t items) {
        Plan plan;
        const char magic[] = "REOOVL1";
        plan.bytes.assign(magic, magic + 8);
        return plan.number(game).number(1).number(base).number(menu).number(size).number(items);
    }
    Plan& pointer(uint32_t address, const std::string& us, const std::string& es) {
        return number(0).number(address).number(data).text(us).text(es);
    }
    Plan& literal(uint32_t address, const std::string& us, const std::string& es) {
        return number(1).number(address).number(address).text(us).text(es);
    }
};

int main() try {
    using reo::assets::allowedOnline;
    check(allowedOnline(nullptr, nullptr) && allowedOnline("", nullptr), "Asset packs run offline");
    check(!allowedOnline("10.0.0.2", nullptr) && !allowedOnline("10.0.0.2", ""),
          "Asset packs never run in co-op");
    check(allowedOnline("10.0.0.2", "es"), "A game language runs in co-op");
    const Plan plan = Plan::header(1, 5)
                          .pointer(table, "OPTIONS", "OPCIONES")
                          .pointer(table + 4, "OPTIONS", "OPCIONES")
                          .literal(data + 16, "%4dhours", "%4d horas")
                          .literal(data + 32, "<< EMPTY >>", "Nada")
                          .number(2)
                          .number(table + 8)
                          .number(miles)
                          .number(kilometers);
    std::vector<uint8_t> memory(PS2_RAM_SIZE);
    uint8_t* ram = memory.data();
    auto apply = [&](const Plan& value, bool isFile2 = false) {
        reo::overlay_strings::read(reo::assets::PlanReader{std::span(value.bytes)}, ram, isFile2);
    };
    check(rejects([&] { apply(plan, true); }, "another game"), "A plan belongs to one game");
    check(rejects([&] { apply(Plan(plan).number(0)); }, "Trailing"), "A plan has nothing else");
    check(rejects([&] { apply(Plan::header(1, 1).pointer(base + size, "A", "B")); }, "outside"),
          "Texts stay inside their overlay");
    check(rejects([&] { apply(Plan::header(1, 1).literal(data, "%d", "%s")); }, "tokens"),
          "Translations keep the codes of the original");
    check(rejects([&] { apply(Plan::header(1, 1).literal(data, "<c2>A", "<c3>A")); }, "tokens"),
          "Color tags are codes too");
    const Plan twice = Plan::header(1, 2).literal(data, "A", "B").literal(data, "A", "B");
    check(rejects([&] { apply(twice); }, "Duplicate"),
          "A text is listed once");
    check(std::all_of(memory.begin(), memory.end(), [](uint8_t b) { return b == 0; }),
          "A rejected plan writes nothing");
    ram[reo::assets::relocatedTextEnd - 1] = 1;
    check(rejects([&] { apply(plan); }, "in use"), "Memory in use is not overwritten");
    ram[reo::assets::relocatedTextEnd - 1] = 0;

    apply(plan);
    PS2Runtime runtime;
    originalLoader = loaderStub;
    originalCopy = originalFormat = argument5;
    originalPrint = argument4;
    R5900Context ctx;
    auto at = [&](uint32_t address) {
        return std::string(reinterpret_cast<const char*>(ram + address));
    };
    auto given = [&](void (*hook)(uint8_t*, R5900Context*, PS2Runtime*), int argument,
                     uint32_t value) {
        ctx.r[argument] = value;
        hook(ram, &ctx, &runtime);
        return received;
    };
    for (int pass = 0; pass < 2; ++pass) {
        load(ram, &ctx, &runtime);
        check(at(word(ram, table)) == "OPCIONES" && word(ram, table) == word(ram, table + 4),
              "Table entries show the translation after every load, stored once");
        check(word(ram, table + 8) == kilometers, "Numbers of the overlay change with their label");
        check(at(data) == "OPTIONS", "The original text stays in place");
    }
    patch(ram);
    check(at(word(ram, table)) == "OPCIONES", "Another load next to it changes nothing");
    check(at(given(copy, 5, data + 16)) == "%4d horas" &&
              at(given(format, 5, data + 16)) == "%4d horas" &&
              at(given(print, 4, data + 16)) == "%4d horas",
          "Texts named by the code are translated where the game receives them");
    check(given(copy, 5, data + 20) == data + 20, "Other texts are left alone");
    loading = gameplay;
    load(ram, &ctx, &runtime);
    check(word(ram, table) == 0 && given(copy, 5, data + 16) == data + 16,
          "An overlay with another number keeps its data and texts");
    loading = menu;
    originalLoader = [](uint8_t* guest, R5900Context* context, PS2Runtime* owner) {
        loaderStub(guest, context, owner);
        guest[data] = 'X';
    };
    load(ram, &ctx, &runtime);
    check(word(ram, table) == data && word(ram, table + 8) == miles &&
              given(copy, 5, data + 16) == data + 16,
          "An overlay that differs from the US one stays in English");
    std::printf("PASS %u overlay text checks\n", checks);
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
}
