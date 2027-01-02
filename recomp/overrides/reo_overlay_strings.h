#pragma once
#ifndef GPR_U32
#include "ps2_runtime_macros.h"
#endif
#include "runtime/assets/executable_strings.h"
#include <unordered_map>

// Translated texts of the code overlays (BIN/N.DAT), which the game loads again every time it needs
// them. Table entries get a new pointer after each load. Texts whose address is part of the code
// cannot move, so the three functions that receive them get the translation instead.
// Launchers name the plan in REO_OVERLAY_STRINGS; without it nothing is installed.
namespace reo::overlay_strings {
using assets::require;
using GuestFunction = void (*)(uint8_t*, R5900Context*, PS2Runtime*);
enum class Kind : uint32_t { Pointer, Text, Word };
struct Item {
    Kind kind;
    uint32_t address, target; // for a word, target is its original value
    std::vector<uint8_t> original;
    uint32_t value;
};
struct CodeOverlay {
    uint32_t base, id;
    std::vector<Item> items;
    bool rejected = false;
};
struct Game {
    uint32_t loader, copy, format, print; // zero when the game's plan does not use it
};
inline constexpr Game file1{0x1a95a0, 0x10afc0, 0x10a830, 0x1b56a0},
    file2{0x134bc0, 0, 0, 0x141000};
inline constexpr uint32_t overlayMagic = 0x336f574d;
inline constexpr const char* tags = "<[a-z][0-9]+>"; // "<< EMPTY >>" is plain text
inline std::vector<CodeOverlay> overlays;
inline std::unordered_map<uint32_t, std::pair<const CodeOverlay*, uint32_t>> texts;
inline GuestFunction originalLoader, originalCopy, originalFormat, originalPrint;

inline uint32_t word(const uint8_t* ram, uint32_t address) {
    return assets::u32(ram + address);
}
inline bool resident(const uint8_t* ram, const CodeOverlay& overlay) {
    return word(ram, overlay.base) == overlayMagic && word(ram, overlay.base + 4) == overlay.id;
}
inline bool holds(const uint8_t* ram, uint32_t address, const std::vector<uint8_t>& text) {
    return std::memcmp(ram + address, text.data(), text.size()) == 0;
}
// Every word is checked before the first one is written.
inline bool matches(const uint8_t* ram, const CodeOverlay& overlay) {
    return std::all_of(overlay.items.begin(), overlay.items.end(), [&](const Item& item) {
        if (item.kind == Kind::Text)
            return holds(ram, item.address, item.original);
        const uint32_t now = word(ram, item.address);
        return now == item.value ||
               (now == item.target &&
                (item.kind == Kind::Word || holds(ram, item.target, item.original)));
    });
}
inline void patch(uint8_t* ram) {
    for (auto& overlay : overlays) {
        if (overlay.rejected || !resident(ram, overlay))
            continue;
        if (!matches(ram, overlay)) {
            overlay.rejected = true;
            std::fprintf(stderr, "Overlay %u texts rejected: the loaded code differs\n",
                         overlay.id);
            continue;
        }
        for (const auto& item : overlay.items)
            if (item.kind != Kind::Text)
                assets::put32(ram + item.address, item.value);
    }
}
inline void load(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    originalLoader(ram, ctx, runtime);
    patch(ram);
}
inline void translate(const uint8_t* ram, R5900Context* ctx, int argument) {
    const auto found = texts.find(GPR_U32(ctx, argument));
    if (found != texts.end() && !found->second.first->rejected &&
        resident(ram, *found->second.first))
        SET_GPR_U32(ctx, argument, found->second.second);
}
inline void copy(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    translate(ram, ctx, 5);
    originalCopy(ram, ctx, runtime);
}
inline void format(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    translate(ram, ctx, 5);
    originalFormat(ram, ctx, runtime);
}
inline void print(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    translate(ram, ctx, 4);
    originalPrint(ram, ctx, runtime);
}

// Reads the plan and writes its texts to the end of the free memory that the executable texts use
// from the start (executable_strings.h).
inline void read(assets::PlanReader reader, uint8_t* ram, bool isFile2) {
    constexpr uint32_t maxText = 1024, maxItems = 4096;
    char magic[8];
    reader.read(magic, 8);
    require(std::memcmp(magic, "REOOVL1\0", 8) == 0, "Unsupported overlay text plan");
    require(reader.number() == (isFile2 ? 2u : 1u), "Overlay text plan targets another game");
    const uint32_t count = reader.number();
    require(count && count <= 8, "Invalid overlay count");
    auto text = [&] {
        const uint32_t size = reader.number();
        require(size <= maxText, "Overlay text is too long");
        std::vector<uint8_t> bytes(size + 1);
        reader.read(bytes.data(), size);
        require(std::find(bytes.begin(), bytes.end(), 0) == bytes.end() - 1,
                "Embedded NUL in overlay text");
        return bytes;
    };
    std::vector<uint8_t> block;
    std::map<std::vector<uint8_t>, uint32_t> placed;
    std::vector<CodeOverlay> result;
    for (uint32_t i = 0; i < count; ++i) {
        CodeOverlay overlay{reader.number(), reader.number(), {}};
        const uint32_t end = overlay.base + reader.number(), items = reader.number();
        require(overlay.base >= 0x100000 && overlay.base < end && end <= PS2_RAM_SIZE,
                "Overlay outside guest memory");
        require(items && items <= maxItems, "Invalid overlay text count");
        auto inside = [&](uint32_t address, size_t size) {
            require(address % 4 == 0 && address >= overlay.base + 0x40 && address < end &&
                        size <= end - address,
                    "Overlay text outside its overlay");
        };
        std::set<uint32_t> seen;
        for (uint32_t n = 0; n < items; ++n) {
            const uint32_t kind = reader.number(), address = reader.number(),
                           target = reader.number();
            require(kind <= uint32_t(Kind::Word), "Unknown overlay text kind");
            require(seen.insert(address).second, "Duplicate overlay text");
            Item item{Kind(kind), address, target, {}, 0};
            inside(address, 4);
            if (item.kind == Kind::Word) {
                item.value = reader.number();
                overlay.items.push_back(std::move(item));
                continue;
            }
            item.original = text();
            const auto translation = text();
            inside(target, item.original.size());
            const std::string before(item.original.begin(), item.original.end() - 1),
                after(translation.begin(), translation.end() - 1);
            for (const auto* expression : {tags, assets::stringFormats})
                require(assets::stringTokens(before, expression) ==
                            assets::stringTokens(after, expression),
                        "Overlay text formatting tokens differ");
            const auto [found, added] = placed.emplace(translation, uint32_t(block.size()));
            if (added) {
                block.insert(block.end(), translation.begin(), translation.end());
                block.resize((block.size() + 7) & ~size_t(7));
            }
            item.value = found->second;
            overlay.items.push_back(std::move(item));
        }
        result.push_back(std::move(overlay));
    }
    require(reader.done(), "Trailing overlay text plan bytes");
    require(block.size() <= assets::relocatedTextEnd - assets::relocatedTextBegin,
            "Overlay texts exceed their free memory");
    const uint32_t start = assets::relocatedTextEnd - uint32_t(block.size());
    require(std::all_of(ram + start, ram + assets::relocatedTextEnd,
                        [](uint8_t b) { return b == 0; }),
            "Free memory for overlay texts is in use");
    std::memcpy(ram + start, block.data(), block.size());
    overlays = std::move(result);
    for (auto& overlay : overlays)
        for (auto& item : overlay.items) {
            if (item.kind == Kind::Word)
                continue;
            item.value += start;
            if (item.kind == Kind::Text)
                texts.emplace(item.address, std::pair{&overlay, item.value});
        }
    std::fprintf(stderr, "[OVERLAY-STRINGS-1] installed overlays=%zu bytes=%zu at=0x%08x\n",
                 overlays.size(), block.size(), start);
}
inline void install(PS2Runtime& runtime, uint8_t* ram, bool isFile2) {
#ifdef _WIN32
    const wchar_t* path = _wgetenv(L"REO_OVERLAY_STRINGS");
#else
    const char* path = std::getenv("REO_OVERLAY_STRINGS");
#endif
    if (!path || !*path)
        return;
    const char* host = std::getenv("REO_COOP_HOST");
    require(!host || !*host, "Overlay texts require offline play");
    read(assets::PlanReader{std::filesystem::path(path)}, ram, isFile2);
    const Game& game = isFile2 ? file2 : file1;
    auto wrap = [&](uint32_t address, GuestFunction& original, GuestFunction hook) {
        if (!address)
            return;
        require(runtime.hasFunction(address), "Overlay text service unavailable");
        original = runtime.lookupFunction(address);
        runtime.registerFunction(address, hook);
    };
    wrap(game.loader, originalLoader, load);
    wrap(game.copy, originalCopy, copy);
    wrap(game.format, originalFormat, format);
    wrap(game.print, originalPrint, print);
}
} // namespace reo::overlay_strings
