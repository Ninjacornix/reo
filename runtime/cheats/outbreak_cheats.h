#pragma once
#include "data_cheats.h"

namespace reo::cheats {
enum Builtin : unsigned { FullHealth = 1, NoInfection = 2, InfiniteAmmo = 4, UnlockEverything = 8,
                          MaxResultsPoints = 16, InfiniteEscapeTime = 32, UnlockFile3Characters = 64, InventoryReserve = 128 };
inline constexpr uint32_t maximumResultsPoints = 999999999u;
struct Program {
    std::vector<Write> writes;
    unsigned builtins = 0;
};
inline Program parseProgram(std::istream& input) {
    std::string header;
    std::getline(input, header);
    if (header != "REO-CHEATS-1" && header != "REO-CHEATS-2")
        throw std::runtime_error("Invalid cheat manifest version");
    Program result;
    std::ostringstream numeric;
    numeric << "REO-CHEATS-1\n";
    std::string line;
    size_t bytes = 0;
    while (std::getline(input, line)) {
        bytes += line.size();
        if (bytes > 1024 * 1024)
            throw std::runtime_error("Cheat manifest too large");
        if (header == "REO-CHEATS-2" && line.rfind("builtin ", 0) == 0) {
            const auto name = line.substr(8);
            if (name == "health")
                result.builtins |= FullHealth;
            else if (name == "infection")
                result.builtins |= NoInfection;
            else if (name == "ammo")
                result.builtins |= InfiniteAmmo;
            else if (name == "unlock")
                result.builtins |= UnlockEverything;
            else if (name == "points")
                result.builtins |= MaxResultsPoints;
            else if (name == "reserve")
                result.builtins |= InventoryReserve;
            else if (name == "escape")
                result.builtins |= InfiniteEscapeTime;
            else if (name == "file3")
                result.builtins |= UnlockFile3Characters;
            else
                throw std::runtime_error("Unknown built-in cheat");
        } else
            numeric << line << '\n';
    }
    std::istringstream rows(numeric.str());
    result.writes = parse(rows);
    return result;
}
inline uint16_t half(const uint8_t* r, uint32_t a) {
    uint16_t v;
    std::memcpy(&v, r + a, 2);
    return v;
}
inline uint32_t word(const uint8_t* r, uint32_t a) {
    uint32_t v;
    std::memcpy(&v, r + a, 4);
    return v;
}
enum class Game { File1, File2 };
// Both games compact the four carried handles and the personal storage bank
// separately (File 1 5F2330, File 2 610930). Keep both prefixes dense, never
// move personal slot 0, and leave the toolbox, backpack and herb case alone.
// Alyssa's lockpicks also live in that bank: reserve items go after them, and
// the lockpicks (types 400 and up) are never counted or moved.
struct InventoryControls {
    bool latched = false;

    bool update(uint8_t* ram, Game game, uint16_t buttons) {
        const unsigned direction = (buttons >> 4) & 15;
        if ((buttons & 0x300) != 0x300 || !direction) {
            latched = false;
            return false;
        }
        if (latched) return false;
        latched = true;
        if ((direction & (direction - 1)) || (buttons & ~0x3f0)) return false;
        const bool second = game == Game::File2;
        const auto* state = ram + (second ? 0x4db390 : 0x4badd0);
        // The current actor can temporarily be an AI partner. Only the
        // offline lead in slot zero may respond to the local controller.
        if (state[0] != 2 || state[0x1d] != 0 || state[0x1e] || state[0x28]) return false;
        auto* actor = ram + (second ? 0x4c5e10 : 0x4a5c30);
        const unsigned character = actor[second ? 0xbb0 : 0xb98];
        if (!actor[0] || actor[8] == 4 || actor[second ? 0xbe8 : 0xbd0] ||
            int16_t(half(actor, second ? 0x540 : 0x544)) <= 0 || character == 4 || character >= 6)
            return false;
        auto* carried = actor + (second ? 0xc94 : 0xc84);
        auto* bank = carried + 5;
        constexpr unsigned bankSize = 31;
        const auto equipped = carried[-8], secondary = carried[-7];
        bool seen[256]{};
        unsigned types[256]{};
        for (unsigned i = 0; i < 36; ++i) {
            const unsigned h = carried[i];
            if (!h) continue;
            if (seen[h] || (i != 0 && i != 4 && i != 5 && !carried[i - 1])) return false;
            const auto* item = ram + (second ? 0x3e1c20 : 0x3c5630) + h * 60;
            if (item[0] != 1 || item[2] != h) return false;
            seen[h] = true;
            types[h] = half(item, 6);
        }
        auto ammo = [&](unsigned h) { return types[h] >= 200 && types[h] < 300; };
        unsigned held = 0, stored = 0, packed = 0, ordinary = 0;
        while (held < 4 && carried[held]) ++held;
        for (; stored < bankSize && bank[stored]; ++stored) {
            if (types[bank[stored]] >= 400) continue;
            if (!ammo(bank[stored])) ++ordinary;
            ++packed;
        }
        const bool store = direction == 4 || direction == 8; // Down or Left
        const bool ammoOnly = direction == 8 || direction == 2;
        if (store ? packed >= 3 || stored == bankSize : held == 4) return false;
        auto* source = store ? carried : bank;
        auto* destination = store ? bank : carried;
        const unsigned count = store ? held : stored;
        for (unsigned i = count; i > 0; --i) {
            const unsigned h = source[i - 1];
            if (h == equipped || h == secondary || types[h] >= 400) continue;
            if (store) {
                // Use the same progression exclusions as the global item mod.
                const auto* item = ram + (second ? 0x3e1c20 : 0x3c5630) + h * 60;
                const unsigned index = item[0x2b];
                const unsigned limit = second ? half(ram, 0x7ada20) : 129;
                if (index >= limit || limit > 256 || types[h] == 312) continue;
                const auto info = (second ? 0x7aca00 : 0x74bb50) + index * 24;
                if (half(ram, info + 18) != types[h] || (word(ram, info) & 0x08000000u)) continue;
            }
            if (!ammo(h) && (ammoOnly || (store && ordinary >= 2))) continue;
            destination[store ? stored : held] = h;
            for (unsigned j = i; j < count; ++j) source[j - 1] = source[j];
            source[count - 1] = 0;
            return true;
        }
        return false;
    }
};

inline void setHalf(uint8_t* r, uint32_t a, uint16_t v) {
    std::memcpy(r + a, &v, 2);
}
inline void setWord(uint8_t* r, uint32_t a, uint32_t v) {
    std::memcpy(r + a, &v, 4);
}
// Holds the script countdowns the game shows on screen. The same eight timers also pace ordinary
// events, which never finish if they are held too.
class ShownCountdowns {
  public:
    static constexpr uint32_t count = 8;
    void show(uint32_t index) {
        if (index < count && !timers[index].shown)
            timers[index] = {true, false, 0, 0};
    }
    // Call before the original service: it takes back the tick added here. Returns the timers
    // that started being held.
    unsigned hold(uint8_t* r, uint32_t countdowns, uint32_t actions) {
        unsigned started = 0;
        for (uint32_t i = 0; i < count; ++i) {
            auto& timer = timers[i];
            if (!timer.shown)
                continue;
            const uint16_t value = half(r, countdowns + i * 2), action = half(r, actions + i * 2);
            // Stopped, or set again by the script, maybe for something else: release it until the
            // game shows it again.
            if (int16_t(value) <= 0 ||
                (timer.held && (value != timer.value || action != timer.action))) {
                timer.shown = false;
                continue;
            }
            if (!timer.held)
                started |= 1u << i;
            const bool room = value < 0x7fff;
            timer = {true, room, value, action};
            if (room)
                setHalf(r, countdowns + i * 2, uint16_t(value + 1));
        }
        return started;
    }

  private:
    struct Timer {
        bool shown = false, held = false;
        uint16_t value = 0, action = 0;
    };
    Timer timers[count];
};
struct BuiltinResult {
    bool active = false;
    bool unlocks = false;
    bool points = false;
    unsigned player = 0, health = 0, maximum = 0, ammunitionSlots = 0;
    uint32_t virus = 0;
};

inline void unlockFile2(uint8_t* r) {
    // SLUS-20984 v1.05: original 13C190/13C110 full-unlock routines,
    // with tables at 217878/217880/217890/2178B0. Keep other records,
    // reward points and selected options intact. The online room constructor
    // 5EBE80 reads the separate scenario-availability bank at 2FF8C8.
    constexpr uint8_t costumes[8] = {3, 3, 3, 3, 3, 15, 15, 15};
    constexpr uint32_t npcs[4] = {
        0x72400c40u | 0x098ff082u, 0xff03c200u | 0x00d80df8u,
        0x03ffc0fbu | 0x1c000000u, 0u
    };
    constexpr unsigned collectionCounts[5] = {145, 59, 146, 14, 11};
    for (unsigned i = 0; i < 8; ++i) r[0x2feea8 + i] |= costumes[i];
    for (unsigned i = 0; i < 4; ++i)
        setWord(r, 0x2feeb0 + 4 * i, word(r, 0x2feeb0 + 4 * i) | npcs[i]);
    r[0x2feec5] |= 0x0f; // All four difficulties; preserve other bits.
    r[0x2feec3] |= 0x0d; // Purchased bonus-mode availability, not active mode.
    setWord(r, 0x30022c, word(r, 0x30022c) | 0x0fffu);
    setWord(r, 0x2ff8c8, word(r, 0x2ff8c8) | 0x0ffeu);
    // Five banks of 160 bits; only the real entries are available/purchased.
    for (unsigned bank = 0; bank < 5; ++bank)
        for (unsigned bit = 0; bit < collectionCounts[bank]; ++bit) {
            const unsigned offset = bank * 20 + bit / 8;
            const uint8_t mask = uint8_t(1u << (bit % 8));
            r[0x300248 + offset] |= mask;
            r[0x3002ac + offset] |= mask;
        }
}
inline BuiltinResult applyBuiltins(unsigned flags, uint8_t* r, Game game = Game::File1) {
    BuiltinResult result;
    if (!flags || !r)
        return result;
    const bool file2 = game == Game::File2;
    if (flags & MaxResultsPoints) {
        // Owned award functions 37C4C0 / 398CC0 clamp to this same cap.
        // Refill the spendable wallet; preserve lifetime earnings and records.
        // Collection menus use these fields without a living gameplay actor.
        setWord(r, file2 ? 0x2feea4u : 0x31fb60u, maximumResultsPoints);
        result.points = true;
    }
    if (file2 && (flags & UnlockEverything)) {
        unlockFile2(r);
        result.unlocks = true;
    }
    if (file2 && (flags & UnlockFile3Characters)) {
        // SLUS-20984: the 25 named NPC IDs outside the original progression masks.
        // The name table at 0x219690 ends at ID 92. The getter at 0x59c550 uses
        // each ID as its bit index in the save's NPC availability words.
        constexpr uint32_t file3Masks[] = {0x8430033du, 0x00243007u, 0x00003f04u};
        for (unsigned i = 0; i < 3; ++i) {
            const uint32_t address = 0x2feeb0 + 4 * i;
            setWord(r, address, word(r, address) | file3Masks[i]);
        }
    }
    if (!file2 && (flags & UnlockEverything)) {
        // Verified NTSC-U v2.00 save/progression fields. The scenario menu
        // 581820 tests +4078 in the save structure rooted at 31FB60; the
        // difficulty menu 587640 tests bits 2/3 at +23.
        setWord(r, 0x323bd8, word(r, 0x323bd8) | 0x1fu);
        // Online room creation 5CCA50 tests save +2394, independently of the
        // offline scenario menu's +4078 bank. Preserve all non-scenario bits.
        setWord(r, 0x321ef4, word(r, 0x321ef4) | 0x1fu);
        // Costume and NPC bitsets, without touching reward points or options.
        // Write exact values so saves altered by the old all-ones unlock are
        // repaired (issue #73).
        // Costumes: overlay-1 purchase table 58B580 grants bit 0 to all eight
        // characters and bit 1 to characters 5-7 only; character select 584D90
        // offers the default plus these bits. Other bits are invalid variants
        // (Kevin "type C" loaded an uncontrollable Yoko).
        constexpr uint8_t costumes[8] = {1, 1, 1, 1, 1, 3, 3, 3};
        for (unsigned i = 0; i < 8; ++i) r[0x31fb64 + i] = costumes[i];
        // Extra characters: 584D90 lists every set bit of the 128 at +C as an
        // NPC ID, and 1C1E40 names only IDs 0-89 (0-7 are the File #3
        // characters MAC..ARNOLD, including HUNK). Set exactly IDs 0-89;
        // IDs 90-127 have no character and showed as blank entries.
        for (uint32_t a = 0x31fb6c; a < 0x31fb77; ++a) r[a] = 0xff;
        r[0x31fb77] = 0x03;
        for (uint32_t a = 0x31fb78; a < 0x31fb7c; ++a) r[a] = 0;
        r[0x31fb83] |= 0x0c;
        r[0x31fb7f] |= 0x05; // Purchased bonus-mode availability, not current mode.
        // 57C4C0/57C530: available/purchased collection bits, three banks
        // at a 32-byte stride. Leave each bank's padding and other records alone.
        for (uint32_t bank = 0; bank < 3; ++bank)
            for (uint32_t offset = 0; offset < 24; ++offset) {
                r[0x323bf4 + bank * 32 + offset] = 0xff;
                r[0x323c54 + bank * 32 + offset] = 0xff;
            }
        result.unlocks = true;
    }
    const uint32_t state = file2 ? 0x4db390u : 0x4badd0u;
    if (r[state] != 2 || r[state + 0x1d] >= 4)
        return result;
    const unsigned player = r[state + 0x1d];
    // SLUS-20984 v1.05: 609F38..609F50 actor table/stride,
    // 6102C0 dead flag, 684F2C virus, 5A1318 inventory handles.
    const uint32_t actor = file2 ? 0x4c5e10u + player * 0x1100u
                                : 0x4a5c30u + player * 0x10e0u;
    const uint32_t dead = file2 ? 0xbe8u : 0xbd0u;
    const uint32_t virus = file2 ? 0xbc4u : 0xbacu;
    const uint32_t inventory = file2 ? 0xc94u : 0xc84u;
    const uint32_t health = file2 ? 0x540u : 0x544u;
    const int16_t hp = int16_t(half(r, actor + health)), maximum = int16_t(half(r, actor + health + 2));
    if (!r[actor] || r[actor + dead] || r[actor + 8] == 4 || hp <= 0 || maximum <= 0)
        return result;
    result.active = true;
    result.player = player;
    // Original actor HP/max fields; only the selected, living player is touched.
    if ((flags & FullHealth) && hp < maximum)
        setHalf(r, actor + health, uint16_t(maximum));
    // Original 667F90 computes gauge = actor.BAC / character limit * 100.
    if (flags & NoInfection)
        setWord(r, actor + virus, 0);
    if (flags & InfiniteAmmo) {
        // Four inventory handles plus the character's personal weapon slot.
        for (unsigned slot = 0; slot < 5; ++slot) {
            const unsigned handle = r[actor + inventory + slot];
            if (!handle)
                continue;
            const uint32_t item = (file2 ? 0x3e1c20u : 0x3c5630u) + handle * 60u;
            const unsigned index = r[item + 0x2b];
            // File #2 loads its catalogue count at 5B0640; never index
            // beyond the byte-addressable table, even with malformed data.
            const unsigned count = file2 ? half(r, 0x7ada20) : 129;
            if (r[item] != 1 || r[item + 2] != handle || count > 256 || index >= count)
                continue;
            const uint32_t info = (file2 ? 0x7aca00u : 0x74bb50u) + index * 24u;
            const unsigned type = half(r, item + 6), capacity = half(r, info + 8);
            // Metadata identity and firearm category exclude consumables/keys/melee.
            // Ordinary guns use decimal IDs below 100; personal guns include
            // 400/401. Weapon + loaded-ammunition metadata, excluding common
            // items, distinguishes both from ammo boxes, healing and melee.
            if (type >= 600 || half(r, info + 18) != type ||
                (word(r, info) & 0x100005u) != 0x100001u || !capacity || capacity > 999)
                continue;
            const int16_t current = int16_t(half(r, item + 0x24));
            if (current < 0 || current > int(capacity))
                continue;
            setHalf(r, item + 0x24, uint16_t(capacity));
            ++result.ammunitionSlots;
        }
    }
    result.health = half(r, actor + health);
    result.maximum = unsigned(maximum);
    result.virus = word(r, actor + virus);
    return result;
}
} // namespace reo::cheats
