// SPDX-License-Identifier: GPL-3.0-only
// Instant scenario member loads (File #1 and File #2): the black room-name screen.
//
// Every scenario resource load (room data, models, textures: 28 call sites via
// 1AA3E0/1AA430) goes through 1A9F20 read_archive_member_blocking. It opens the
// AFS member (ADXF_OpenAfs 129240, in-memory TOC only), asks for all sectors
// (ADXF_ReadNw 1297A0) and then spins on ADXF_GetStat (129D48) until status 3.
// Online sessions showed the game thread spinning there 1-3 s per room change
// at ~95% CPU, although the disc image is on a local SSD: completion depends
// on the asynchronous CD path being scheduled while the game thread polls.
//
// Only the ADXF_ReadNw call made by 1A9F20 (return address 1A9FD0) is replaced.
// It reads the member's sectors straight from the disc image into the original
// destination and marks the handle complete (status 3, the value ADXF itself
// uses for a transfer with no remaining work), so the first status poll
// returns. Open, size, close and the return value stay with the original code.
// The archive file's disc position comes from the image's ISO9660 directory.
// Anything unexpected falls back to the original ReadNw. REO_FAST_ROOM_LOAD=0
// disables the replacement.
//
// File #2 has the same ADXF library and loaders (exact matches; addresses below):
// ReadNw 1843A0, blocking callers 1353E0/135560/134B20/135700/153C80/153D20. Its
// other ReadNw callers poll across updates (138F50, o1 590650) and keep the
// original read; File #1's 1D3DC0 has no File #2 counterpart.
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "reo_hw_bridge.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

#if defined(REO_GAME_FILE2)
void sub_001843A0_0x1843a0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001576A0_0x1576a0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001E79A0_0x1e79a0(uint8_t*, R5900Context*, PS2Runtime*);
#else
void sub_001297A0_0x1297a0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001CFAA0_0x1cfaa0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A5B40_0x1a5b40(uint8_t*, R5900Context*, PS2Runtime*);
#endif

namespace reo_fast_room_load {
namespace {
constexpr uint32_t RamBytes = 0x02000000;
#if defined(REO_GAME_FILE2)
constexpr uint32_t ReadNwEntry = 0x1843A0;
constexpr auto OriginalReadNw = sub_001843A0_0x1843a0;
constexpr std::array<uint32_t, 6> BlockingReadReturns{
    0x135490, // 1353E0 read_archive_member_blocking (File #1 1A9F20)
    0x1355D0, // 135560 (File #1 1AA040)
    0x134B78, // 134B20 (File #1 1A9500)
    0x135874, // 135700 (File #1 1AA1E0)
    0x153CD4, // 153C80 (File #1 1C5820)
    0x153D78, // 153D20 (File #1 1C58C0)
};
#else
constexpr uint32_t ReadNwEntry = 0x1297A0;
constexpr auto OriginalReadNw = sub_001297A0_0x1297a0;
// Return addresses of the ADXF_ReadNw calls that are followed by a tight
// ADXF_GetStat-until-3 loop (verified in the generated code). 1AD7E0 polls
// asynchronously across updates and keeps the original read.
constexpr std::array<uint32_t, 7> BlockingReadReturns{
    0x1A9FD0, // 1A9F20 read_archive_member_blocking (scenario members)
    0x1AA0B0, // 1AA040 read_afs_member_with_overlay_specific_service_while_waiting
    0x1A9558, // 1A9500 (file opened by name)
    0x1AA354, // 1AA1E0
    0x1C5874, // 1C5820 (file opened by name)
    0x1C5918, // 1C58C0 (file opened by name)
    0x1D3E3C, // 1D3DC0
};
#endif
// ADXF handle fields (ADXF_OpenAfs 129240 -> 129168, ADXF_GetStat 129D48).
// 129168 (AFS member) and 129010 (file by name) both fill this layout; 129468
// clamps a transfer to sectors - cursor and records start +18, count +1C.
constexpr uint32_t HandleStatus = 0x1, HandleSectors = 0xC, HandleCursor = 0x14,
    HandleStart = 0x18, HandleRequest = 0x1C, HandleRead = 0x20,
    HandlePath = 0x38, HandleOrigin = 0x3C, HandleBytes = 0x44;
constexpr uint8_t StatusTransferring = 2, StatusComplete = 3;
constexpr uint32_t BridgeMaxSectors = 0x4000; // ReoHwBridge::readCdSectors bound

bool enabled() {
    static const bool value = [] {
        const char* setting = std::getenv("REO_FAST_ROOM_LOAD");
        return !(setting && std::strcmp(setting, "0") == 0);
    }();
    return value;
}
// Per-event diagnostic lines: only with the launcher's Developer "Transport log"
// option (REO_NET_TRACE) or OUTBREAK_DEBUG_LOGS=1, like the netcode traces.
bool verbose() {
    static const bool value = [] {
        const char* trace = std::getenv("REO_NET_TRACE");
        const char* debug = std::getenv("OUTBREAK_DEBUG_LOGS");
        if (debug && *debug) return std::strcmp(debug, "0") != 0;   // an explicit choice wins
#ifdef OUTBREAK_TEST_BUILD
        (void)trace;
        return true;   // test builds handed to testers log by default
#else
        return trace && *trace && std::strcmp(trace, "0") != 0;
#endif
    }();
    return value;
}
bool inRam(uint32_t address, uint64_t bytes) {
    return address >= 0x100000 && address < RamBytes && bytes <= RamBytes - address;
}
uint32_t get32(const uint8_t* rdram, uint32_t address) {
    uint32_t value;
    std::memcpy(&value, rdram + address, sizeof(value));
    return value;
}
bool readPath(const uint8_t* rdram, uint32_t address, std::string& out) {
    if (!inRam(address, 1)) return false;
    for (uint32_t i = 0; i < 0x100 && address + i < RamBytes; ++i) {
        const char c = static_cast<char>(rdram[address + i]);
        if (!c) return !out.empty();
        out.push_back(c);
    }
    return false;
}

struct DiscFile { bool found = false; uint32_t lsn = 0, bytes = 0; };
std::unordered_map<std::string, DiscFile> files; // guest thread only

uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
std::string upper(std::string text) {
    for (auto& c : text) if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return text;
}
// "\NETBIO01.DAT;1" or "cdrom0:\BIN\X.DAT;1" -> {"NETBIO01.DAT"} / {"BIN","X.DAT"}.
bool components(const std::string& path, std::array<std::string, 8>& parts, size_t& count) {
    std::string rest = path;
    if (const auto colon = rest.find(':'); colon != std::string::npos) rest = rest.substr(colon + 1);
    if (const auto version = rest.find(';'); version != std::string::npos) rest = rest.substr(0, version);
    count = 0;
    std::string part;
    constexpr char Backslash = 0x5c;
    for (char c : rest + Backslash) {
        if (c == Backslash || c == '/') {
            if (!part.empty()) { if (count == parts.size()) return false; parts[count++] = upper(part); part.clear(); }
        } else part.push_back(c);
    }
    return count > 0;
}

// Resolve the archive's disc file from the image's ISO9660 directories, read
// with the same sector path the CD worker uses, into guest stack space below
// the current frame (saved and restored). Cached per path.
DiscFile search(uint8_t* rdram, R5900Context* ctx, const std::string& path) {
    if (const auto it = files.find(path); it != files.end()) return it->second;
    DiscFile file;
    auto* bridge = ReoHwBridge::instance();
    std::array<std::string, 8> parts;
    size_t count = 0;
    const uint32_t scratch = (GPR_U32(ctx, 29) - 0x1000u) & ~63u;
    if (bridge && components(path, parts, count) && inRam(scratch, 0x800)) {
        std::array<uint8_t, 0x800> saved{};
        std::memcpy(saved.data(), rdram + scratch, saved.size());
        const uint8_t* sector = rdram + scratch;
        // Primary volume descriptor (sector 16): root directory record at +156.
        if (bridge->readCdSectors(16, 1, scratch, rdram) && sector[0] == 1 &&
            std::memcmp(sector + 1, "CD001", 5) == 0) {
            uint32_t extent = le32(sector + 156 + 2), size = le32(sector + 156 + 10);
            bool resolved = true;
            for (size_t level = 0; resolved && level < count; ++level) {
                resolved = false;
                const uint32_t dirSectors = std::min<uint32_t>((size + 2047u) / 2048u, 256u);
                for (uint32_t s = 0; !resolved && s < dirSectors; ++s) {
                    if (!bridge->readCdSectors(extent + s, 1, scratch, rdram)) break;
                    for (uint32_t offset = 0; offset + 33 < 2048;) {
                        const uint8_t length = sector[offset];
                        if (length < 34 || offset + length > 2048) break; // rest of sector is padding
                        const uint8_t nameLength = sector[offset + 32];
                        std::string name(reinterpret_cast<const char*>(sector + offset + 33),
                                         std::min<size_t>(nameLength, length - 33u));
                        if (const auto version = name.find(';'); version != std::string::npos) name.resize(version);
                        if (!name.empty() && name.back() == '.') name.pop_back();
                        if (upper(name) == parts[level]) {
                            extent = le32(sector + offset + 2);
                            size = le32(sector + offset + 10);
                            resolved = true;
                            break;
                        }
                        offset += length;
                    }
                }
            }
            if (resolved) { file.found = true; file.lsn = extent; file.bytes = size; }
        }
        std::memcpy(rdram + scratch, saved.data(), saved.size());
    }
    files[path] = file;
    if (!file.found || verbose())
        std::fprintf(stderr, "[FAST-LOAD] disc file \"%s\" -> %s lsn=%u bytes=%u\n", path.c_str(),
                 file.found ? "found" : "NOT FOUND (original reads kept)", file.lsn, file.bytes);
    return file;
}

std::atomic<unsigned> logged{0};

void fastReadNw(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t returnPc = GPR_U32(ctx, 31), handle = GPR_U32(ctx, 4);
    const uint32_t sectors = GPR_U32(ctx, 5), destination = GPR_U32(ctx, 6);
    // Only blocking callers, with an idle handle, a request inside the file and
    // the original's own 64-byte destination alignment rule.
    const bool blocking = std::find(BlockingReadReturns.begin(), BlockingReadReturns.end(), returnPc) !=
        BlockingReadReturns.end();
    const uint32_t cursor = inRam(handle, HandleBytes) ? get32(rdram, handle + HandleCursor) : 0;
    if (!enabled() || !blocking || !inRam(handle, HandleBytes) ||
        (destination & 63) || sectors == 0 || sectors > 0xFFFFE ||
        !inRam(destination, uint64_t(sectors) * 2048u) ||
        uint64_t(cursor) + sectors > get32(rdram, handle + HandleSectors) ||
        rdram[handle + HandleStatus] == StatusTransferring) {
        OriginalReadNw(rdram, ctx, runtime);
        return;
    }
    std::string path;
    const DiscFile file = readPath(rdram, get32(rdram, handle + HandlePath), path) ?
        search(rdram, ctx, path) : DiscFile{};
    const uint32_t origin = get32(rdram, handle + HandleOrigin);
    const uint64_t fileSectors = (uint64_t(file.bytes) + 2047u) / 2048u;
    auto* bridge = ReoHwBridge::instance();
    if (!file.found || !bridge || uint64_t(origin) + cursor + sectors > fileSectors) {
        OriginalReadNw(rdram, ctx, runtime);
        return;
    }
    const auto begin = std::chrono::steady_clock::now();
    bool ok = true;
    for (uint32_t done = 0; ok && done < sectors; done += BridgeMaxSectors) {
        const uint32_t count = std::min(BridgeMaxSectors, sectors - done);
        ok = bridge->readCdSectors(file.lsn + origin + cursor + done, count, destination + done * 2048u, rdram);
    }
    if (!ok) {
        OriginalReadNw(rdram, ctx, runtime);
        return;
    }
    // Same bookkeeping as a finished ADXF transfer; ADXF_GetStat returns the
    // status byte, so the caller's blocking loop exits on its next poll.
    const auto put32 = [&](uint32_t field, uint32_t value) { std::memcpy(rdram + handle + field, &value, 4); };
    put32(HandleStart, origin + cursor);
    put32(HandleRequest, sectors);
    put32(HandleRead, sectors);
    put32(HandleCursor, cursor + sectors);
    rdram[handle + HandleStatus] = StatusComplete;
    const unsigned index = logged.fetch_add(1, std::memory_order_relaxed);
    if (verbose() && (index < 64 || index % 256 == 0)) {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        std::fprintf(stderr, "[FAST-LOAD] %s +%u n=%u (%u KiB) from %06X in %.2f ms\n", path.c_str(),
                     origin + cursor, sectors, sectors * 2u, returnPc - 8u, ms);
    }
    SET_GPR_S32(ctx, 2, static_cast<int32_t>(sectors)); // admitted count, as ReadNw returns
    ctx->pc = returnPc;
}
// Room setup CPU work that ran byte-by-byte in recompiled code. Both helpers
// are pure memory functions; the native versions give identical results and
// fall back to the original outside ordinary RAM.
#if defined(REO_GAME_FILE2)
constexpr uint32_t MotionTokenInUse = 0x1576A0, OverlapMove = 0x1E79A0;
constexpr uint32_t MotionCaches = 0x304050; // four 16-byte records: active +0, payload +4
constexpr auto OriginalTokenInUse = sub_001576A0_0x1576a0;
constexpr auto OriginalOverlapMove = sub_001E79A0_0x1e79a0;
#else
constexpr uint32_t MotionTokenInUse = 0x1CFAA0, OverlapMove = 0x1A5B40;
constexpr uint32_t MotionCaches = 0x3413F0; // four 16-byte records: active +0, payload +4
constexpr auto OriginalTokenInUse = sub_001CFAA0_0x1cfaa0;
constexpr auto OriginalOverlapMove = sub_001A5B40_0x1a5b40;
#endif
constexpr uint32_t MotionTokens = 0x640;     // 1600 halfword tokens from payload +4

bool ramRange(uint32_t address, uint32_t bytes, uint32_t& offset) {
    if (PS2Runtime::isSpecialAddress(address) ||
        (bytes && PS2Runtime::isSpecialAddress(address + bytes - 1))) return false;
    offset = address & ps2RamBackingMask();
    return Ps2FastRangeIsContiguous(offset, bytes);
}

// 1CFAA0 test_motion_token_present_in_any_active_enemy_cache: 1B1F10 calls it
// for every token of six stores at each room teardown (~0.1 s per room change).
void nativeMotionTokenInUse(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint16_t token = static_cast<uint16_t>(GPR_U32(ctx, 4));
    uint32_t found = 0;
    for (uint32_t cache = 0; cache < 4 && !found; ++cache) {
        uint32_t entry = 0, table = 0;
        if (!ramRange(MotionCaches + 16 * cache, 8, entry)) { OriginalTokenInUse(rdram, ctx, runtime); return; }
        uint32_t payload;
        std::memcpy(&payload, rdram + entry + 4, sizeof(payload));
        if (!rdram[entry] || !payload) continue;
        if (!ramRange(payload + 4, MotionTokens * 2, table)) { OriginalTokenInUse(rdram, ctx, runtime); return; }
        if (!token) continue; // zero slots are skipped, so token 0 never matches
        for (uint32_t i = 0; i < MotionTokens; ++i) {
            uint16_t value;
            std::memcpy(&value, rdram + table + 2 * i, sizeof(value));
            if (value == token) { found = 1; break; }
        }
    }
    SET_GPR_U32(ctx, 2, found);
    ctx->pc = GPR_U32(ctx, 31);
}

// 1A5B40 move_signed_count_bytes_with_overlap_direction: the resource heap's
// compaction copy (backward only when src < dest < src + n), i.e. memmove.
void nativeOverlapMove(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t destination = GPR_U32(ctx, 4), source = GPR_U32(ctx, 5);
    const int32_t bytes = static_cast<int32_t>(GPR_U32(ctx, 6));
    if (bytes <= 0) { ctx->pc = GPR_U32(ctx, 31); return; } // the original copies nothing
    uint32_t to = 0, from = 0;
    if (!ramRange(destination, uint32_t(bytes), to) || !ramRange(source, uint32_t(bytes), from)) {
        OriginalOverlapMove(rdram, ctx, runtime);
        return;
    }
    std::memmove(rdram + to, rdram + from, static_cast<size_t>(bytes));
    ctx->pc = GPR_U32(ctx, 31);
}
} // namespace

void install(PS2Runtime& runtime) {
    runtime.registerFunction(ReadNwEntry, fastReadNw);
    if (enabled()) {
        runtime.registerFunction(MotionTokenInUse, nativeMotionTokenInUse);
        runtime.registerFunction(OverlapMove, nativeOverlapMove);
    }
    std::fprintf(stderr, enabled() ?
        "[FAST-LOAD] instant scenario member reads enabled (REO_FAST_ROOM_LOAD=0 disables)\n" :
        "[FAST-LOAD] disabled by REO_FAST_ROOM_LOAD=0\n");
}
} // namespace reo_fast_room_load
