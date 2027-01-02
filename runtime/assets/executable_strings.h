#pragma once
#include "overlay.h"
#include <map>
#include <regex>
#include <set>

namespace reo::assets {
struct StringPatch { uint32_t address, capacity; std::vector<uint8_t> original, replacement; };
// A table word that will point to new text, or to a new zero-terminated list of text lines.
struct PointerPatch { uint32_t address, target; bool list; std::vector<std::vector<uint8_t>> texts; };
// Kernel RAM on the console, so the games never use it. The runtime's own pools end at 0x70000 and the kernel
// patches both games install end at 0x76740. Memory from 0x80000 up is not free: both games write to it.
inline constexpr uint32_t relocatedTextBegin = 0x78000, relocatedTextEnd = 0x80000;
inline std::set<uint32_t> stringLiteralTargets(const Source& elf, uint32_t begin, uint32_t end) {
    std::vector<uint8_t> image(elf.size); elf.read(0, image.size(), image.data());
    require(image.size() >= 52, "Truncated string ELF");
    uint32_t table = u32(image.data() + 28), count = image[44] | uint32_t(image[45]) << 8;
    require(count && count <= 256 && uint64_t(table) + count * 32 <= image.size(), "Invalid string ELF program table");
    std::set<uint32_t> targets;
    for (uint32_t i = 0; i < count; ++i) {
        const auto* p = image.data() + table + i * 32;
        if (u32(p) != 1) continue;
        uint32_t offset = u32(p + 4), bytes = u32(p + 16);
        require(uint64_t(offset) + bytes <= image.size(), "Invalid string ELF load range");
        for (uint64_t at = (uint64_t(offset) + 3) & ~uint64_t(3); at + 4 <= uint64_t(offset) + bytes; at += 4) {
            uint32_t value = u32(image.data() + at);
            if (value >= 0x80000000u && value < 0xc0000000u) value &= 0x1fffffffu;
            if (value >= begin && value < end) targets.insert(value);
        }
    }
    return targets;
}
inline constexpr const char* stringFormats =
    R"(%(?:\d+\$)?[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|ll|[hlLjzt])?[diuoxXfFeEgGaAcspn%])";
inline std::vector<std::string> stringTokens(const std::string& text, const char* expression) {
    const std::regex pattern(expression);
    std::vector<std::string> result;
    for (std::sregex_iterator it(text.begin(), text.end(), pattern), end; it != end; ++it) result.push_back(it->str());
    return result;
}
inline std::vector<PointerPatch> readPointerPatches(PlanReader& reader, const Source& elf, const uint8_t* ram, bool file2,
                                                    uint32_t textBegin, uint32_t textEnd) {
    const uint32_t tableBegin = file2 ? 0x218000 : 0x235000, tableEnd = file2 ? 0x21a000 : 0x236000;
    constexpr uint32_t maxLines = 16, maxLine = 64, maxText = 1024; // the games copy each message line to an 80-byte buffer
    auto word = [&](uint32_t address) {
        require(address % 4 == 0 && address >= tableBegin && address + 4 <= tableEnd, "Executable text pointer outside its tables");
        uint8_t bytes[4]; elf.read(address - 0x100000 + 0x200, 4, bytes);
        require(std::memcmp(ram + address, bytes, 4) == 0, "Executable text pointer differs from its executable");
        return u32(bytes);
    };
    auto text = [&](uint32_t address) {
        std::string result;
        for (;; ++address) {
            require(address >= textBegin && address < textEnd, "Original executable text outside its bounded data region");
            uint8_t byte; elf.read(address - 0x100000 + 0x200, 1, &byte);
            if (!byte) return result;
            result.push_back(char(byte));
        }
    };
    const auto count = reader.number(); require(count && count <= 4096, "Invalid executable text pointer count");
    std::vector<PointerPatch> patches; std::set<uint32_t> seen;
    for (uint32_t i = 0; i < count; ++i) {
        const auto address = reader.number(), target = reader.number(), lines = reader.number();
        require(word(address) == target && seen.insert(address).second, "Unexpected executable text pointer");
        require(lines <= maxLines, "Too many executable text lines");
        PointerPatch patch{address, target, lines != 0, {}}; std::string oldText, newText;
        if (!patch.list) oldText = text(target);
        else for (uint32_t at = target; const uint32_t line = word(at); at += 4) oldText += text(line) + "\n";
        for (uint32_t n = 0; n < std::max(lines, 1u); ++n) {
            const auto size = reader.number(); require(size <= (patch.list ? maxLine : maxText), "Executable text is too long");
            std::vector<uint8_t> bytes(size); reader.read(bytes.data(), size);
            require(std::find(bytes.begin(), bytes.end(), 0) == bytes.end(), "Embedded NUL in executable text");
            newText.append(bytes.begin(), bytes.end()); if (patch.list) newText += "\n";
            patch.texts.push_back(std::move(bytes));
        }
        // Messages use their own one-letter codes (%s, %a, %r, %t, %l), which their translation may move to another line.
        for (const auto* expression : {R"(<[^>\r\n]+>)", patch.list ? R"(%[A-Za-z])" : stringFormats})
            require(stringTokens(oldText, expression) == stringTokens(newText, expression), "Executable text formatting tokens differ");
        patches.push_back(std::move(patch));
    }
    return patches;
}
// Lays out every text once, then the line lists. Returns the bytes for relocatedTextBegin and fills the new pointer values.
inline std::vector<uint8_t> layOutTexts(const std::vector<PointerPatch>& patches, std::vector<uint32_t>& values) {
    std::vector<uint8_t> block; std::map<std::vector<uint8_t>, uint32_t> placed;
    for (const auto& patch : patches)
        for (const auto& text : patch.texts)
            if (placed.emplace(text, relocatedTextBegin + uint32_t(block.size())).second) {
                block.insert(block.end(), text.begin(), text.end());
                block.resize((block.size() + 8) & ~size_t(7));
            }
    for (const auto& patch : patches) {
        values.push_back(patch.list ? relocatedTextBegin + uint32_t(block.size()) : placed.at(patch.texts[0]));
        if (!patch.list) continue;
        for (const auto& text : patch.texts) { block.resize(block.size() + 4); put32(block.data() + block.size() - 4, placed.at(text)); }
        block.resize(block.size() + 4);
    }
    require(block.size() <= relocatedTextEnd - relocatedTextBegin, "Executable texts exceed their free memory");
    return block;
}
inline void applyExecutableStrings(const std::filesystem::path& elfPath, uint8_t* ram, size_t ramBytes, bool file2) {
#ifdef _WIN32
    const wchar_t* path = _wgetenv(L"REO_EXECUTABLE_STRINGS");
#else
    const char* path = std::getenv("REO_EXECUTABLE_STRINGS");
#endif
    if (!path || !*path) return;
    const char* host = std::getenv("REO_COOP_HOST"); require(!host || !*host, "Executable string mods require offline play");
    PlanReader reader{std::filesystem::path(path)}; char magic[8]; reader.read(magic, 8);
    const bool relocated = std::memcmp(magic, "REOSTR3\0", 8) == 0; // padded strings, then pointers to longer texts
    const bool padded = relocated || std::memcmp(magic, "REOSTR2\0", 8) == 0;
    require(padded || std::memcmp(magic, "REOSTR1\0", 8) == 0, "Unsupported executable string plan");
    require(reader.number() == (file2 ? 2u : 1u), "Executable string plan targets another game");
    const auto identity = reader.hash(); Source elf(elfPath);
    require(elf.size < 16 * 1024 * 1024 && digest(elf, 0, elf.size) == identity, "Executable string ELF identity differs");
    const char* expected = file2 ? "5c0411a26247ef9974cd94b844ac5aecbcbf4705db543f51814aeed89da0fd8d" :
                                 "06bd5fd7243144cd30cdd0c0023763a369738cb91b177b35e85f6a4782b4ca46";
    for (size_t i = 0; i < identity.size(); ++i) {
        char hex[3]{expected[i * 2], expected[i * 2 + 1], 0};
        require(identity[i] == std::strtoul(hex, nullptr, 16), "Unsupported executable string revision");
    }
    const uint32_t begin = file2 ? 0x2552d0 : 0x24fe60, end = file2 ? 0x269980 : 0x259d80;
    const auto targets = padded ? stringLiteralTargets(elf, begin, end) : std::set<uint32_t>{};
    const auto count = reader.number(); require((count || relocated) && count <= 4096 && ram && ramBytes >= end, "Invalid executable string plan bounds");
    std::vector<StringPatch> patches; uint64_t total = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const auto address = reader.number(), length = reader.number();
        const auto capacity = padded ? reader.number() : length, size = reader.number();
        require(length && length <= capacity && capacity <= 65535 && size <= capacity && address >= begin &&
            uint64_t(address) + capacity + 1 <= end, "Executable string outside its bounded data region");
        total += capacity + size; require(total <= 1024 * 1024, "Executable string plan exceeds limit");
        StringPatch patch{address, capacity, std::vector<uint8_t>(length + 1), std::vector<uint8_t>(size)};
        reader.read(patch.original.data(), patch.original.size()); reader.read(patch.replacement.data(), patch.replacement.size());
        require(patch.original.back() == 0 && std::find(patch.original.begin(), patch.original.end() - 1, 0) == patch.original.end() - 1 &&
            std::find(patch.replacement.begin(), patch.replacement.end(), 0) == patch.replacement.end(), "Embedded NUL or missing string terminator");
        std::vector<uint8_t> original(patch.original.size()); elf.read(address - 0x100000 + 0x200, original.size(), original.data());
        require(original == patch.original && std::memcmp(ram + address, original.data(), original.size()) == 0, "Original executable string bytes differ");
        if (capacity > length) {
            require(uint64_t(address) + capacity + 1 <= ((uint64_t(address) + length + 16) & ~uint64_t(15)),
                    "Executable string padding exceeds its alignment slot");
            const auto referenced = targets.lower_bound(address + length);
            require(referenced == targets.end() || *referenced > address + capacity, "Executable string padding has a literal address reference");
            std::vector<uint8_t> padding(capacity - length + 1);
            elf.read(address - 0x100000 + 0x200 + length, padding.size(), padding.data());
            require(std::all_of(padding.begin(), padding.end(), [](uint8_t b) { return b == 0; }) &&
                std::all_of(ram + address + length, ram + address + capacity + 1, [](uint8_t b) { return b == 0; }),
                "Executable string padding is not untouched zero bytes");
        }
        const std::string oldText(patch.original.begin(), patch.original.end() - 1), newText(patch.replacement.begin(), patch.replacement.end());
        for (const auto* expression : {R"(<[^>\r\n]+>)", stringFormats})
            require(stringTokens(oldText, expression) == stringTokens(newText, expression), "Executable string formatting tokens differ");
        patches.push_back(std::move(patch));
    }
    std::vector<PointerPatch> pointers;
    if (relocated) pointers = readPointerPatches(reader, elf, ram, file2, begin, end);
    require(reader.done(), "Trailing executable string plan bytes");
    std::vector<uint32_t> pointerValues; const auto block = layOutTexts(pointers, pointerValues);
    require(std::all_of(ram + relocatedTextBegin, ram + relocatedTextBegin + block.size(), [](uint8_t b) { return b == 0; }),
            "Free memory for executable texts is in use");
    std::sort(patches.begin(), patches.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    for (size_t i = 1; i < patches.size(); ++i)
        require(uint64_t(patches[i - 1].address) + patches[i - 1].capacity + 1 <= patches[i].address, "Overlapping executable string patches");
    // Validate the complete plan before the first guest-memory write.
    for (const auto& patch : patches) {
        std::memset(ram + patch.address, 0, patch.capacity + 1);
        std::memcpy(ram + patch.address, patch.replacement.data(), patch.replacement.size());
        std::fprintf(stderr, "%s applied address=0x%08x bytes=%zu budget=%u\n", padded ? "[EXECUTABLE-STRINGS-2]" : "[EXECUTABLE-STRINGS-1]",
                     patch.address, patch.replacement.size(), patch.capacity);
    }
    if (!relocated) return;
    std::memcpy(ram + relocatedTextBegin, block.data(), block.size());
    for (size_t i = 0; i < pointers.size(); ++i) put32(ram + pointers[i].address, pointerValues[i]);
    std::fprintf(stderr, "[EXECUTABLE-STRINGS-3] applied pointers=%zu bytes=%zu at=0x%08x\n", pointers.size(), block.size(), relocatedTextBegin);
}
} // namespace reo::assets
