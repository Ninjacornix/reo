#include "../../runtime/cheats/outbreak_cheats.h"
#include <iostream>
#include <sstream>
#include <tuple>
#include "weapon_shuffle_tests.h"
#include "enemy_randomizer_tests.h"
#include "global_item_tests.h"
#include "file2_tests.h"
#include "results_points_tests.h"
int main() {
    testResultsPointsCheats();
    testFile2Cheats();
    testWeaponShuffle();
    testEnemyRandomizer();
    testGlobalItems();
    using namespace reo::cheats;
    unsigned checks = 0;
    auto check = [&](bool ok) {
        if (!ok)
            throw std::runtime_error("Check failed");
        ++checks;
    };
    std::istringstream reserve("REO-CHEATS-2\nbuiltin reserve\n");
    check(parseProgram(reserve).builtins == InventoryReserve);
    for (bool second : {false, true}) {
        std::vector<uint8_t> memory(0x2000000);
        auto* state = memory.data() + (second ? 0x4db390 : 0x4badd0);
        auto* actor = memory.data() + (second ? 0x4c5e10 : 0x4a5c30);
        auto* slots = actor + (second ? 0xc94 : 0xc84);
        auto& character = actor[second ? 0xbb0 : 0xb98];
        auto* items = memory.data() + (second ? 0x3e1c20 : 0x3c5630);
        auto* metadata = memory.data() + (second ? 0x7aca00 : 0x74bb50);
        if (second) setHalf(memory.data(), 0x7ada20, 6);
        InventoryControls controls;
        const auto game = second ? Game::File2 : Game::File1;
        auto press = [&](uint16_t direction) {
            controls.update(memory.data(), game, 0);
            return controls.update(memory.data(), game, 0x300 | direction);
        };
        state[0] = 2;
        actor[0] = 1;
        actor[second ? 0x540 : 0x544] = 100;
        for (unsigned h = 1; h <= 5; ++h) {
            slots[h - 1] = h;
            items[h * 60] = 1;
            items[h * 60 + 0x2b] = h;
            setHalf(metadata, h * 24 + 18, h == 5 ? 400 : h == 2 ? 200 : 10);
            items[h * 60 + 2] = h;
            setHalf(items, h * 60 + 6, h == 5 ? 400 : h == 2 ? 200 : 10);
        }
        const auto original = memory;
        for (unsigned excluded : {4, 6, 7}) {
            character = excluded;
            check(!press(0x40));
        }
        character = 0;
        for (auto offset : {0x1d, 0x1e, 0x28}) {
            state[offset] = 1;
            check(!press(0x40));
            state[offset] = 0;
        }
        check(!press(0x50) && !press(0x10));
        slots[3] = 1;
        check(!press(0x40));
        slots[3] = 4;
        items[4 * 60] = 0;
        check(!press(0x40));
        items[4 * 60] = 1;
        check(memory == original);
        check(press(0x40) && slots[5] == 4 && !slots[3]);
        check(!controls.update(memory.data(), game, 0x340));
        check(press(0x40) && slots[6] == 3);
        check(press(0x80) && slots[7] == 2);
        check(!press(0x40) && !press(0x80));
        {
            auto* partner = slots + (second ? 0x1100 : 0x10e0);
            auto* incoming = items + 6 * 60;
            incoming[0] = 1;
            incoming[2] = 6;
            setHalf(incoming, 6, 10);
            partner[0] = 6;
            std::swap(slots[0], partner[0]);
            const auto snapshot = memory;
            std::fill(memory.begin(), memory.end(), 0);
            std::copy(snapshot.begin(), snapshot.end(), memory.begin());
            controls = {};
            check(controls.update(memory.data(), game, 0x320));
            check(press(0x10) && press(0x10));
            check(slots[0] == 6 && partner[0] == 1 && slots[4] == 5);
            check(slots[1] == 2 && slots[2] == 3 && slots[3] == 4);
            check(!slots[5] && !slots[6] && !slots[7]);
            std::swap(slots[0], partner[0]);
            partner[0] = 0;
            std::fill_n(incoming, 60, 0);
            check(memory == original);
            check(press(0x40) && press(0x40) && press(0x80));
        }
        check(press(0x20) && slots[1] == 2);
        check(press(0x40) && slots[7] == 2);
        check(press(0x20) && press(0x10) && press(0x10));
        check(memory == original);
        setWord(metadata, 2 * 24, 0x08000000);
        check(!press(0x80));
        setWord(metadata, 2 * 24, 0);
        check(memory == original);
        // Alyssa keeps four lockpicks where the others have an empty bank.
        character = 5;
        for (unsigned h = 11; h <= 14; ++h) {
            slots[h - 6] = h;
            items[h * 60] = 1;
            items[h * 60 + 2] = h;
            items[h * 60 + 0x2b] = 5;
            setHalf(items, h * 60 + 6, 403 + h);
        }
        const auto lockpicks = memory;
        auto intact = [&] {
            return slots[4] == 5 && slots[5] == 11 && slots[6] == 12 && slots[7] == 13 && slots[8] == 14;
        };
        check(press(0x40) && slots[9] == 4 && !slots[3] && intact());
        check(press(0x40) && slots[10] == 3 && intact());
        check(press(0x80) && slots[11] == 2 && intact());
        check(!press(0x40) && !press(0x80) && intact());
        check(press(0x20) && slots[1] == 2 && !slots[11] && intact());
        check(press(0x10) && press(0x10) && !slots[9] && intact());
        check(!press(0x10) && !press(0x20));
        for (unsigned i = 1; i < 4; ++i) slots[i] = i + 1;
        check(memory == lockpicks);
        // The game can move a large item before the lockpicks when it reorders the bank.
        slots[3] = 0;
        slots[5] = 4;
        for (unsigned h = 11; h <= 14; ++h) slots[h - 5] = h;
        check(press(0x10) && slots[3] == 4 && intact() && !slots[9]);
        check(memory == lockpicks);
        for (unsigned i = 5; i < 9; ++i) slots[i] = 0;
        character = 0;
        slots[-8] = 4;
        slots[-7] = 3;
        check(press(0x40) && slots[5] == 2 && slots[1] == 3 && slots[2] == 4);
        check(press(0x20) && slots[3] == 2 && slots[4] == 5);
    }
    std::istringstream input("REO-CHEATS-1\n0 0056FFF0 4 12345678\n1 0056FFF4 2 ABCD\n2 0056FFF8 1 "
                             "42\n3 0056FFFA 2 CDEF\n");
    auto writes = parse(input);
    std::vector<uint8_t> ram(32 * 1024 * 1024);
    apply(writes, ram.data(), true);
    check(ram[0x56fff0] == 0x78 && ram[0x56fff3] == 0x12);
    check(ram[0x56fff4] == 0 && ram[0x56fff8] == 0x42 && ram[0x56fffa] == 0xef);
    ram[0x56fff0] = 0;
    ram[0x56fff8] = 0;
    ram[0x56fffa] = 0;
    apply(writes, ram.data(), false);
    check(ram[0x56fff0] == 0 && ram[0x56fff4] == 0xcd && ram[0x56fff5] == 0xab);
    check(ram[0x56fff8] == 0x42 && ram[0x56fffa] == 0);
    for (const char* bad :
         {"bad\n", "REO-CHEATS-1\n1 00100000 4 0\n", "REO-CHEATS-1\n1 00570000 4 0\n",
          "REO-CHEATS-1\n1 01FCFFFF 8 0\n", "REO-CHEATS-1\n1 0056FFF0 1 100\n",
          "REO-CHEATS-1\n4 0056FFF0 1 0\n", "REO-CHEATS-1\n1 0056FFF0 3 0\n",
          "REO-CHEATS-1\n1 0056FFF0 1 0 trailing\n"}) {
        bool refused = false;
        try {
            std::istringstream b(bad);
            parse(b);
        } catch (const std::runtime_error&) {
            refused = true;
        }
        check(refused);
    }
    std::istringstream builtinInput(
        "REO-CHEATS-2\nbuiltin health\nbuiltin infection\nbuiltin ammo\n1 0056FFF0 4 1\n");
    auto program = parseProgram(builtinInput);
    check(program.builtins == 7 && program.writes.size() == 1);
    std::istringstream timedRewards("REO-CHEATS-2\nbuiltin points\nbuiltin escape\nbuiltin points\n");
    const auto expanded = parseProgram(timedRewards);
    check(expanded.builtins == (MaxResultsPoints | InfiniteEscapeTime) && expanded.writes.empty());
    bool unknown = false;
    try {
        std::istringstream input("REO-CHEATS-2\nbuiltin unsafe\n");
        parseProgram(input);
    } catch (const std::runtime_error&) {
        unknown = true;
    }
    check(unknown);
    std::istringstream legacy("REO-CHEATS-1\n1 0056FFF0 1 42\n");
    check(parseProgram(legacy).writes.size() == 1);
    const uint32_t actor = 0x4a5c30 + 0x10e0, other = 0x4a5c30, item = 0x3c5630 + 81 * 60,
                   info = 0x74bb50 + 18 * 24;
    ram[0x4baded] = 1;
    ram[actor] = 1;
    ram[other] = 1;
    ram[actor + 0xc88] = 81;
    setHalf(ram.data(), actor + 0x544, 1200);
    setHalf(ram.data(), actor + 0x546, 2300);
    setWord(ram.data(), actor + 0xbac, 1234);
    setHalf(ram.data(), other + 0x544, 500);
    ram[item] = 1;
    ram[item + 2] = 81;
    ram[item + 0x2b] = 18;
    setHalf(ram.data(), item + 6, 20); // Actual ordinary rocket-launcher ID.
    setHalf(ram.data(), item + 0x24, 2);
    setHalf(ram.data(), info + 18, 20);
    setHalf(ram.data(), info + 8, 7);
    setWord(ram.data(), info, 0x00102041);
    check(!applyBuiltins(7, ram.data()).active && half(ram.data(), actor + 0x544) == 1200); // menu
    ram[0x4badd0] = 2;
    check(!applyBuiltins(0, ram.data()).active && word(ram.data(), actor + 0xbac) == 1234);
    auto effects = applyBuiltins(7, ram.data());
    check(effects.active && effects.player == 1 && effects.health == 2300 && effects.virus == 0 &&
          effects.ammunitionSlots == 1);
    check(half(ram.data(), item + 0x24) == 7 && half(ram.data(), other + 0x544) == 500);
    setHalf(ram.data(), actor + 0x544, 1100);
    setWord(ram.data(), actor + 0xbac, 4321);
    setHalf(ram.data(), item + 0x24, 1);
    applyBuiltins(NoInfection, ram.data());
    check(half(ram.data(), actor + 0x544) == 1100 && half(ram.data(), item + 0x24) == 1 &&
          word(ram.data(), actor + 0xbac) == 0);
    setHalf(ram.data(), info + 18, 21);
    check(applyBuiltins(InfiniteAmmo, ram.data()).ammunitionSlots == 0 &&
          half(ram.data(), item + 0x24) == 1);
    setHalf(ram.data(), info + 18, 20);
    setWord(ram.data(), info, 1);
    check(applyBuiltins(InfiniteAmmo, ram.data()).ammunitionSlots == 0);
    setWord(ram.data(), info, 0x00102041);
    // Real catalogue categories: ordinary/personal firearms refill; ammunition,
    // common items and personal supplies sharing bit 0x100000 do not.
    for (const auto [type, flags, refill] :
         {std::tuple{0u, 0x102001u, true}, {20u, 0x104001u, true},
          {28u, 0x108001u, true}, {400u, 0x102041u, true}, {401u, 0x102041u, true},
          {200u, 0x100400u, false}, {250u, 0x100002u, false},
          {309u, 0x140005u, false}, {409u, 0x100040u, false},
          {454u, 0x100008u, false}, {10001u, 0x104001u, false}}) {
        setHalf(ram.data(), item + 6, uint16_t(type));
        setHalf(ram.data(), info + 18, uint16_t(type));
        setWord(ram.data(), info, flags);
        setHalf(ram.data(), item + 0x24, 1);
        check(applyBuiltins(InfiniteAmmo, ram.data()).ammunitionSlots == unsigned(refill));
        check(half(ram.data(), item + 0x24) == (refill ? 7 : 1));
    }
    setHalf(ram.data(), item + 6, 20);
    setHalf(ram.data(), info + 18, 20);
    setWord(ram.data(), info, 0x104001);
    ram[item + 2] = 82;
    check(applyBuiltins(InfiniteAmmo, ram.data()).ammunitionSlots == 0);
    ram[item + 2] = 81;
    setHalf(ram.data(), actor + 0x544, 0);
    check(!applyBuiltins(7, ram.data()).active && half(ram.data(), actor + 0x544) == 0);
    setHalf(ram.data(), actor + 0x544, 1000);
    ram[actor + 8] = 4;
    check(!applyBuiltins(7, ram.data()).active);
    ram[actor + 8] = 0;
    ram[0x4baded] = 255;
    check(!applyBuiltins(7, ram.data()).active);
    std::istringstream unlockInput("REO-CHEATS-2\nbuiltin unlock\n");
    check(parseProgram(unlockInput).builtins == UnlockEverything);
    std::fill(ram.begin(), ram.end(), 0x5a);
    ram[0x4badd0] = 0; // Unlocks must work in menus, without a living actor.
    ram[0x4baded] = 255;
    auto beforeUnlock = ram;
    check(!applyBuiltins(0, ram.data()).unlocks && ram == beforeUnlock);
    auto unlocked = applyBuiltins(UnlockEverything, ram.data());
    check(unlocked.unlocks && !unlocked.active);
    check((word(ram.data(), 0x323bd8) & 0x1f) == 0x1f);
    check((word(ram.data(), 0x321ef4) & 0x1f) == 0x1f);
    check((ram[0x31fb83] & 0x0c) == 0x0c && (ram[0x31fb7f] & 5) == 5);
    // Issue #73: exact File #1 costume variants and NPC IDs 0-89 only.
    auto npc = [&](unsigned id) { return (ram[0x31fb6c + id / 8] >> (id % 8)) & 1; };
    check(npc(3) && npc(4) && npc(0) && npc(89)); // HUNK:B, HUNK, MAC, Mr.BLACK
    for (unsigned id = 90; id < 128; ++id) check(!npc(id)); // no unnamed characters
    check(ram[0x31fb64] == 1 && ram[0x31fb69] == 3); // Kevin has no type C; Alyssa does
    for (uint32_t a = 0; a < ram.size(); ++a) {
        constexpr uint8_t costumes[8] = {1, 1, 1, 1, 1, 3, 3, 3};
        bool collectionBits = false;
        for (unsigned bank = 0; bank < 3; ++bank)
            for (uint32_t start : {0x323bf4u, 0x323c54u})
                collectionBits |= a >= start + bank * 32 && a < start + bank * 32 + 24;
        if (a >= 0x31fb64 && a < 0x31fb6c) {
            if (ram[a] != costumes[a - 0x31fb64]) throw std::runtime_error("Wrong costume unlock");
        } else if (a >= 0x31fb6c && a < 0x31fb7c) {
            const uint8_t expected = a < 0x31fb77 ? 0xff : a == 0x31fb77 ? 0x03 : 0x00;
            if (ram[a] != expected) throw std::runtime_error("Wrong extra-character unlock");
        } else if (collectionBits) {
            if (ram[a] != 0xff) throw std::runtime_error("Missing progression unlock");
        } else if (a == 0x31fb83) {
            if (ram[a] != (beforeUnlock[a] | 0x0c)) throw std::runtime_error("Difficulty bits changed");
        } else if (a == 0x31fb7f) {
            if (ram[a] != (beforeUnlock[a] | 5)) throw std::runtime_error("Bonus bits changed");
        } else if (a >= 0x321ef4 && a < 0x321ef8) {
            if (word(ram.data(), 0x321ef4) != (word(beforeUnlock.data(), 0x321ef4) | 0x1f))
                throw std::runtime_error("Existing online scenario bits lost");
        } else if (a >= 0x323bd8 && a < 0x323bdc) {
            if (word(ram.data(), 0x323bd8) != (word(beforeUnlock.data(), 0x323bd8) | 0x1f))
                throw std::runtime_error("Existing scenario bits lost");
        } else if (ram[a] != beforeUnlock[a]) {
            throw std::runtime_error("Unlock changed unrelated RAM");
        }
    }
    check(true); // Complete RAM comparison includes points, options, records and inventories.
    beforeUnlock = ram;
    applyBuiltins(UnlockEverything, ram.data());
    check(ram == beforeUnlock); // Repeated guest frames must be idempotent.
    std::cout << "PASS " << checks << " cheat engine checks\n";
}
