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
//
// Instant room change (REO_INSTANT_ROOM_CHANGE=0 disables). A room change is the
// scenario phase 3 handler (File #1 5FEF40 / File #2 619DF0 in the gameplay
// overlay, id 3; phase byte 4BADD0 / 4DB390, step at +1), one step per update:
//   0 starts a fade to black (1BB5C0 / 146E20, 32 updates, halved at 30 Hz);
//   1 waits until the fade reports done (status 0x63);
//   2-4 tear the old room down and load the new one (the only real work);
//   3 also prepares the room's name (6DE590 / 70DCE0, map mode) and forces a frame
//     (1BAAF0(1) / 146340(1): draw the UI and the fade, wait for the display,
//     present) so the name shows during the load; the room script loader (1D0C80 /
//     158A00) forces one more after a debug text;
//   5 jumps to 7, which starts a fade from black (1BB650 / 146EB0, 120 updates,
//     ~2 s) and resumes play.
// Steps 5 and 6 only pass updates; no step waits for anything but the fade. With
// fast member reads the whole change costs ~0.1-0.3 s of CPU (mostly mesh readers
// and the token heap) but took ~3 s on screen: 16 updates of fade, ~8 one-update
// steps behind a black screen with the name, then 60 updates of fade back.
// The fade record (316650 / 2F5190: +0 phase, +4 status, +0xC level 0..1) is drawn
// with alpha 255 * level; its update (1BB480 / 146CE0) runs once per update. Here:
//   - the fade to black ends at once (the held state its own update reaches), so
//     step 1 passes, and every step runs again in the same update while the step
//     advances: the whole change is one update. A step whose callee leaves through
//     the dispatcher is continued in place, as the dispatcher would;
//   - inside that update no frame is forced, so nothing is presented mid-load: the
//     last frame of the old room stays on screen while the update works, and the
//     name (also left empty) never shows;
//   - the fade from black is replaced by full black held until one gameplay update
//     has run (scenario dispatcher 5FE440 / 6191B0 in the play phase), so camera and
//     actors are placed when the new room is first drawn, at full brightness: one
//     black frame;
//   - the raw mesh readers that the model converter calls for every primitive and
//     vertex (quadratic walks) run natively (see below).
// Network and gameplay state are untouched: play resumes in step 7 as before.
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "reo_hw_bridge.h"
#include "runtime/assets/overlay.h"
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
void o2_00619DF0_0x619df0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_006191B0_0x6191b0(uint8_t*, R5900Context*, PS2Runtime*);
void o2_0070DCE0_0x70dce0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_00146340_0x146340(uint8_t*, R5900Context*, PS2Runtime*);
void sub_00146CE0_0x146ce0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_00146E20_0x146e20(uint8_t*, R5900Context*, PS2Runtime*);
void sub_00146EB0_0x146eb0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001D5F70_0x1d5f70(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001D6020_0x1d6020(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001D60E0_0x1d60e0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001D62E0_0x1d62e0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001D6340_0x1d6340(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001DC5B0_0x1dc5b0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_00158A00_0x158a00(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0015F110_0x15f110(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0015F590_0x15f590(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0015F7A0_0x15f7a0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0015F810_0x15f810(uint8_t*, R5900Context*, PS2Runtime*);
#else
void sub_001297A0_0x1297a0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001CFAA0_0x1cfaa0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A5B40_0x1a5b40(uint8_t*, R5900Context*, PS2Runtime*);
void o2_005FEF40_0x5fef40(uint8_t*, R5900Context*, PS2Runtime*);
void o2_005FE440_0x5fe440(uint8_t*, R5900Context*, PS2Runtime*);
void o2_006DE590_0x6de590(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001BAAF0_0x1baaf0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001BB480_0x1bb480(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001BB5C0_0x1bb5c0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001BB650_0x1bb650(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A3930_0x1a3930(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A39E0_0x1a39e0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A3AA0_0x1a3aa0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A3CA0_0x1a3ca0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A3D00_0x1a3d00(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0018DCB0_0x18dcb0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001D0C80_0x1d0c80(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A0F70_0x1a0f70(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A13F0_0x1a13f0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A1600_0x1a1600(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001A1670_0x1a1670(uint8_t*, R5900Context*, PS2Runtime*);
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
    // An enabled asset pack mounts its rebuilt archive at a virtual sector range
    // (CDVD::search_file reports it), while the ISO directory still names the
    // original extent. Use the same lookup as the game, or member reads would mix
    // the rebuilt AFS table with the original archive's bytes.
    if (const auto* archive = reo::assets::active ? reo::assets::active->find(path) : nullptr) {
        file.found = true;
        file.lsn = archive->lba;
        file.bytes = static_cast<uint32_t>(archive->file.size);
        files[path] = file;
        if (verbose())
            std::fprintf(stderr,
                         "[FAST-LOAD] disc file \"%s\" -> asset pack archive lsn=%u bytes=%u\n",
                         path.c_str(), file.lsn, file.bytes);
        return file;
    }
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

// Instant room change (see the header).
#if defined(REO_GAME_FILE2)
constexpr uint32_t OverlayBase = 0x58D000;
constexpr uint32_t RoomChangeEntry = 0x619DF0, RoomTitleEntry = 0x70DCE0, ScenarioDispatchEntry = 0x6191B0;
constexpr uint32_t FadeToColourEntry = 0x146E20, FadeFromColourEntry = 0x146EB0, FadeUpdateEntry = 0x146CE0;
constexpr uint32_t FrameBoundariesEntry = 0x146340;
constexpr auto OriginalRoomChange = o2_00619DF0_0x619df0;
constexpr auto OriginalScenarioDispatch = o2_006191B0_0x6191b0;
constexpr auto OriginalRoomTitle = o2_0070DCE0_0x70dce0;
constexpr auto OriginalFadeToColour = sub_00146E20_0x146e20;
constexpr auto OriginalFadeFromColour = sub_00146EB0_0x146eb0;
constexpr auto OriginalFadeUpdate = sub_00146CE0_0x146ce0;
constexpr auto OriginalFrameBoundaries = sub_00146340_0x146340;
constexpr uint32_t FadeOutReturn = 0x619E4C, RoomTitleReturn = 0x619F3C, FadeInReturn = 0x619FBC;
constexpr uint32_t ScreenFade = 0x2F5190, ScenarioPhase = 0x4DB390, TimedMessage = 0x7B6A70;
// Raw mesh readers (exact matches of File #1's 1A3930..1A3D00).
constexpr uint32_t MeshIndexCountEntry = 0x1D5F70, MeshHighBitEntry = 0x1D6020, MeshIndexEntry = 0x1D60E0,
                   SkinCountEntry = 0x1D62E0, SkinPairEntry = 0x1D6340;
constexpr auto OriginalMeshIndexCount = sub_001D5F70_0x1d5f70;
constexpr auto OriginalMeshHighBit = sub_001D6020_0x1d6020;
constexpr auto OriginalMeshIndex = sub_001D60E0_0x1d60e0;
constexpr auto OriginalSkinCount = sub_001D62E0_0x1d62e0;
constexpr auto OriginalSkinPair = sub_001D6340_0x1d6340;
// Measured during a room change (test logs only).
constexpr uint32_t CompactEntry = 0x1DC5B0, RoomScriptEntry = 0x158A00, TokenAllocEntry = 0x15F110,
                   TokenCompactEntry = 0x15F590, TokenFreeSlotEntry = 0x15F7A0, TokenLinkEntry = 0x15F810;
constexpr auto OriginalCompact = sub_001DC5B0_0x1dc5b0;
constexpr auto OriginalRoomScript = sub_00158A00_0x158a00;
constexpr auto OriginalTokenAlloc = sub_0015F110_0x15f110;
constexpr auto OriginalTokenCompact = sub_0015F590_0x15f590;
constexpr auto OriginalTokenFreeSlot = sub_0015F7A0_0x15f7a0;
constexpr auto OriginalTokenLink = sub_0015F810_0x15f810;
#else
constexpr uint32_t OverlayBase = 0x570000;
constexpr uint32_t RoomChangeEntry = 0x5FEF40, RoomTitleEntry = 0x6DE590, ScenarioDispatchEntry = 0x5FE440;
constexpr uint32_t FadeToColourEntry = 0x1BB5C0, FadeFromColourEntry = 0x1BB650, FadeUpdateEntry = 0x1BB480;
constexpr uint32_t FrameBoundariesEntry = 0x1BAAF0;
constexpr auto OriginalRoomChange = o2_005FEF40_0x5fef40;
constexpr auto OriginalScenarioDispatch = o2_005FE440_0x5fe440;
constexpr auto OriginalRoomTitle = o2_006DE590_0x6de590;
constexpr auto OriginalFadeToColour = sub_001BB5C0_0x1bb5c0;
constexpr auto OriginalFadeFromColour = sub_001BB650_0x1bb650;
constexpr auto OriginalFadeUpdate = sub_001BB480_0x1bb480;
constexpr auto OriginalFrameBoundaries = sub_001BAAF0_0x1baaf0;
constexpr uint32_t FadeOutReturn = 0x5FEF9C, RoomTitleReturn = 0x5FF08C, FadeInReturn = 0x5FF10C;
constexpr uint32_t ScreenFade = 0x316650, ScenarioPhase = 0x4BADD0, TimedMessage = 0x755C90;
constexpr uint32_t MeshIndexCountEntry = 0x1A3930, MeshHighBitEntry = 0x1A39E0, MeshIndexEntry = 0x1A3AA0,
                   SkinCountEntry = 0x1A3CA0, SkinPairEntry = 0x1A3D00;
constexpr auto OriginalMeshIndexCount = sub_001A3930_0x1a3930;
constexpr auto OriginalMeshHighBit = sub_001A39E0_0x1a39e0;
constexpr auto OriginalMeshIndex = sub_001A3AA0_0x1a3aa0;
constexpr auto OriginalSkinCount = sub_001A3CA0_0x1a3ca0;
constexpr auto OriginalSkinPair = sub_001A3D00_0x1a3d00;
constexpr uint32_t CompactEntry = 0x18DCB0, RoomScriptEntry = 0x1D0C80, TokenAllocEntry = 0x1A0F70,
                   TokenCompactEntry = 0x1A13F0, TokenFreeSlotEntry = 0x1A1600, TokenLinkEntry = 0x1A1670;
constexpr auto OriginalCompact = sub_0018DCB0_0x18dcb0;
constexpr auto OriginalRoomScript = sub_001D0C80_0x1d0c80;
constexpr auto OriginalTokenAlloc = sub_001A0F70_0x1a0f70;
constexpr auto OriginalTokenCompact = sub_001A13F0_0x1a13f0;
constexpr auto OriginalTokenFreeSlot = sub_001A1600_0x1a1600;
constexpr auto OriginalTokenLink = sub_001A1670_0x1a1670;
#endif
constexpr uint32_t OverlayMagic = 0x336F574Du, GameplayOverlay = 3;
constexpr uint8_t RoomChangePhase = 3, PlayPhase = 2;
constexpr uint32_t FadeDone = 0x63;   // phase/status the fade's own update leaves when it ends
constexpr uint32_t TitleText = 0x28, TitleSecondText = 0x68;   // timed message work strings
constexpr unsigned RevealFallbackUpdates = 4;   // fade updates before the black is removed regardless

bool instantRoomChange() {
    static const bool value = [] {
        const char* setting = std::getenv("REO_INSTANT_ROOM_CHANGE");
        return !(setting && std::strcmp(setting, "0") == 0);
    }();
    return value;
}
uint32_t guestWord(const uint8_t* rdram, uint32_t at) { uint32_t v; std::memcpy(&v, rdram + at, 4); return v; }
float guestFloat(const uint8_t* rdram, uint32_t at) { float v; std::memcpy(&v, rdram + at, 4); return v; }
void setGuestWord(uint8_t* rdram, uint32_t at, uint32_t v) { std::memcpy(rdram + at, &v, 4); }
void setGuestFloat(uint8_t* rdram, uint32_t at, float v) { std::memcpy(rdram + at, &v, 4); }
bool gameplayOverlay(const uint8_t* rdram) {
    return guestWord(rdram, OverlayBase) == OverlayMagic && guestWord(rdram, OverlayBase + 4) == GameplayOverlay;
}
bool roomChanging(const uint8_t* rdram) { return gameplayOverlay(rdram) && rdram[ScenarioPhase] == RoomChangePhase; }
// Full black, held: the state the fade's own update leaves after a fade to black.
void holdBlack(uint8_t* rdram) {
    rdram[ScreenFade] = uint8_t(FadeDone);
    setGuestWord(rdram, ScreenFade + 4, FadeDone);
    setGuestFloat(rdram, ScreenFade + 0xC, 1.0f);
}
bool heldBlack(const uint8_t* rdram) {
    return rdram[ScreenFade] == FadeDone && guestWord(rdram, ScreenFade + 4) == FadeDone &&
           guestFloat(rdram, ScreenFade + 0xC) == 1.0f;
}

// Per-room-change measurements (test logs only): calls and time of the routines
// that the change's update spends its CPU in.
enum Measured { MeasureFrames, MeasureMesh, MeasureSkin, MeasureCompact, MeasureRoomScript, MeasureTokenAlloc,
                MeasureTokenCompact, MeasureTokenFreeSlot, MeasureTokenLink, MeasureCount };
constexpr const char* MeasuredNames[MeasureCount] = {"frames-skipped", "mesh", "skin", "compact", "room-script",
                                                     "token-alloc", "token-compact", "token-free-slot", "token-link"};
struct Measure { uint64_t calls = 0; double ms = 0; };
std::array<Measure, MeasureCount> measures{};
bool measuring = false;    // inside the room change's update, with test logs on
bool changeActive = false; // inside the room change's update
bool revealPending = false;
unsigned revealFallback = 0;
std::chrono::steady_clock::time_point roomChangeStart{};
struct Timed {
    Measured what; bool on; std::chrono::steady_clock::time_point begin;
    explicit Timed(Measured w) : what(w), on(measuring) { if (on) begin = std::chrono::steady_clock::now(); }
    ~Timed() {
        if (!on) return;
        measures[what].ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        ++measures[what].calls;
    }
};
template <Measured What, void (*Original)(uint8_t*, R5900Context*, PS2Runtime*)>
void measured(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    Timed timed(What);
    Original(rdram, ctx, runtime);
}

// Fade to black of step 0: ends at once, so step 1 passes in the same update.
void nativeFadeToColour(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t returnPc = GPR_U32(ctx, 31);
    OriginalFadeToColour(rdram, ctx, runtime);
    if (returnPc != FadeOutReturn || ctx->pc != returnPc || !roomChanging(rdram)) return;
    holdBlack(rdram);
}
// The room's name (step 3): its text stays empty, so it is never drawn.
void nativeRoomTitle(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t returnPc = GPR_U32(ctx, 31);
    OriginalRoomTitle(rdram, ctx, runtime);
    if (returnPc != RoomTitleReturn || ctx->pc != returnPc || !roomChanging(rdram)) return;
    rdram[TimedMessage + TitleText] = 0;
    rdram[TimedMessage + TitleSecondText] = 0;
}
// 1BAAF0 / 146340 (a0 = n): n forced frame boundaries (19F6C0: draw the UI and the
// fade, wait for the previous frame and the display, present), then records the
// vblank counter. Loading calls it to present its screen mid-load: the room's name
// (6DE590) and a debug text after the room script (1D0C80). Inside the room change's
// update no frame is forced (n = 0): nothing is presented until the change is done,
// so the last frame of the old room stays on screen, and no display wait is spent.
void nativeFrameBoundaries(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (changeActive && int32_t(GPR_U32(ctx, 4)) > 0) {
        measures[MeasureFrames].calls += GPR_U32(ctx, 4);
        SET_GPR_U32(ctx, 4, 0);
    }
    OriginalFrameBoundaries(rdram, ctx, runtime);
}
// Fade from black of step 7 (120 updates): full black held until one gameplay update
// has run (camera and actors placed in the new room), then the new room at full
// brightness. That is the change's own update's frame: one black frame.
void nativeFadeFromColour(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t returnPc = GPR_U32(ctx, 31);
    OriginalFadeFromColour(rdram, ctx, runtime);
    // Step 7 sets the play phase (5FF5D0 / 61A480) only after this call.
    if (returnPc != FadeInReturn || ctx->pc != returnPc || !roomChanging(rdram)) return;
    holdBlack(rdram);
    revealPending = true;
    revealFallback = RevealFallbackUpdates;
}
void reveal(uint8_t* rdram, const char* why) {
    revealPending = false;
    if (!heldBlack(rdram)) return;   // something else started a fade since: leave it
    rdram[ScreenFade] = 0;           // as a finished fade from black: clear, done
    setGuestWord(rdram, ScreenFade + 4, FadeDone);
    setGuestFloat(rdram, ScreenFade + 0xC, 0.0f);
    if (verbose()) {
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - roomChangeStart).count();
        std::fprintf(stderr, "[ROOM-CHANGE] new room shown %.0f ms after the change started (%s)\n", ms, why);
    }
}
// The scenario dispatcher (5FE440 / 6191B0, once per update): the first update that
// runs the play phase after a room change shows the new room.
void nativeScenarioDispatch(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t returnPc = GPR_U32(ctx, 31);
    const uint8_t phase = rdram[ScenarioPhase];
    OriginalScenarioDispatch(rdram, ctx, runtime);
    if (revealPending && phase == PlayPhase && ctx->pc == returnPc) reveal(rdram, "after one gameplay update");
}
// The fade's own update: a fallback, should the dispatcher not report a play update.
void nativeFadeUpdate(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    OriginalFadeUpdate(rdram, ctx, runtime);
    if (revealPending && revealFallback && --revealFallback == 0) reveal(rdram, "fallback");
}
// The whole change in one update: while a call advances the step, the handler runs
// again (steps 5 and 6 only count updates; step 1 only waits for the fade). A step
// whose callee leaves through the dispatcher (a computed jump) is continued here the
// way the dispatcher would (lookupFunction(pc) until it returns to the caller).
void nativeRoomChange(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const R5900Context entry = *ctx;
    const uint32_t returnPc = GPR_U32(ctx, 31);
    const bool log = verbose();
    char timings[200] = "";
    size_t used = 0;
    if (int8_t(rdram[ScenarioPhase + 1]) == 0) {
        roomChangeStart = std::chrono::steady_clock::now();
        measures = {};
    }
    changeActive = true;
    measuring = log;
    for (unsigned call = 0; call < 10; ++call) {
        const int8_t before = int8_t(rdram[ScenarioPhase + 1]);
        const auto begin = std::chrono::steady_clock::now();
        if (call) *ctx = entry;
        OriginalRoomChange(rdram, ctx, runtime);
        unsigned resumed = 0;
        while (ctx->pc != returnPc && ctx->pc != 0 && resumed < 1000000) {
            if (!resumed && log) std::fprintf(stderr, "[ROOM-CHANGE] step %d left through %08x; continued here\n",
                                              int(before), ctx->pc);
            runtime->lookupFunction(ctx->pc)(rdram, ctx, runtime);
            ++resumed;
        }
        if (log && used < sizeof(timings) - 24) {
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
            used += size_t(std::snprintf(timings + used, sizeof(timings) - used, " %d:%.1f", int(before), ms));
        }
        if (ctx->pc != returnPc || !roomChanging(rdram)) break;   // play resumed (step 7), or left
        if (int8_t(rdram[ScenarioPhase + 1]) == before) break;   // a step that waits (a fade not ours)
    }
    changeActive = false;
    measuring = false;
    if (!log) return;
    std::fprintf(stderr, "[ROOM-CHANGE] steps (step:ms)%s -> phase %u step %d\n", timings, rdram[ScenarioPhase],
                 int(int8_t(rdram[ScenarioPhase + 1])));
    char detail[400] = "";
    size_t at = 0;
    for (unsigned i = 0; i < MeasureCount && at < sizeof(detail) - 48; ++i)
        if (measures[i].calls)
            at += size_t(std::snprintf(detail + at, sizeof(detail) - at, " %s=%llu/%.1fms", MeasuredNames[i],
                                       (unsigned long long)measures[i].calls, measures[i].ms));
    std::fprintf(stderr, "[ROOM-CHANGE] spent (calls/ms):%s\n", detail);
}

// Raw mesh readers (1A3930..1A3D00 / 1D5F70..1D6340). A raw model holds chunks
// (base +4 count, first at base +0xC, each advanced by its +8 size); 1A35F0 finds the
// first chunk of a type. Type 5 holds groups (count at chunk +4, each advanced by +8
// size from chunk +0xC) of primitives (from group +0xC: header word, low 31 bits =
// index count, bit 31 a flag, then the indices). Type 0xC0000 holds skinned vertices
// from chunk +0xC (word = pair count, then 8-byte pairs). Every query walks from the
// first record to the one asked for, and the model converter asks for each primitive
// and index in turn, so a model costs quadratic walks; in recompiled code that was
// most of a room change. These are the same walks, natively, with the same 32-bit
// arithmetic and results. Anything outside ordinary RAM, or a negative ordinal (whose
// original result is a leftover register), runs the original instead.
struct Guest {
    const uint8_t* rdram;
    bool ok = true;
    uint32_t word(uint32_t address) {
        uint32_t offset = 0;
        if (!ok || !ramRange(address, 4, offset)) { ok = false; return 0; }
        uint32_t v; std::memcpy(&v, rdram + offset, 4); return v;
    }
};
constexpr uint32_t WalkLimit = 0x100000;   // a longer walk is left to the original
// 1A35F0(base, type, 0): the first chunk of the type, or 0.
uint32_t findChunk(Guest& g, uint32_t base, uint32_t type) {
    const int32_t count = int32_t(g.word(base + 4));
    if (count > int32_t(WalkLimit)) { g.ok = false; return 0; }
    uint32_t chunk = base + 0xC;
    for (int32_t i = 0; i < count && g.ok; ++i) {
        if (g.word(chunk) == type) return chunk;
        chunk += g.word(chunk + 8);
    }
    return 0;
}
// The group's first primitive, or 0 when the original returns -1 (no type 5 chunk,
// or more groups asked for than the chunk has).
uint32_t firstPrimitive(Guest& g, uint32_t base, int64_t group) {
    const uint32_t chunk = findChunk(g, base, 5);
    if (!chunk || !g.ok) return 0;
    if (int64_t(int32_t(g.word(chunk + 4))) < group) return 0;   // 1A36A0's count gate (equality allowed)
    uint32_t record = chunk + 0xC;
    if (group > int64_t(WalkLimit)) { g.ok = false; return 0; }
    for (int64_t i = 0; i < group && g.ok; ++i) record += g.word(record + 8);
    return record + 0xC;
}
uint32_t skipPrimitives(Guest& g, uint32_t primitive, int64_t count) {
    if (count > int64_t(WalkLimit)) { g.ok = false; return primitive; }
    for (int64_t i = 0; i < count && g.ok; ++i) primitive += 4 + ((g.word(primitive) & 0x7FFFFFFFu) << 2);
    return primitive;
}
uint32_t skipVertices(Guest& g, uint32_t vertex, int64_t count) {
    if (count > int64_t(WalkLimit)) { g.ok = false; return vertex; }
    for (int64_t i = 0; i < count && g.ok; ++i) vertex += 4 + (g.word(vertex) << 3);
    return vertex;
}
template <typename Fn>
void meshQuery(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, Measured what,
               void (*original)(uint8_t*, R5900Context*, PS2Runtime*), Fn query) {
    Timed timed(what);
    Guest g{rdram};
    uint64_t result = 0;
    if (!query(g, result) || !g.ok) { original(rdram, ctx, runtime); return; }
    SET_GPR_U64(ctx, 2, result);
    ctx->pc = GPR_U32(ctx, 31);
}
constexpr uint64_t MinusOne = ~uint64_t(0);
uint64_t signExtend(uint32_t v) { return uint64_t(int64_t(int32_t(v))); }
// 1A3930(base, group, ordinal): index count (low 31 bits) of the primitive.
void nativeMeshIndexCount(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    meshQuery(rdram, ctx, runtime, MeasureMesh, OriginalMeshIndexCount, [&](Guest& g, uint64_t& out) {
        const int64_t group = GPR_S64(ctx, 5), ordinal = GPR_S64(ctx, 6);
        if (ordinal < 0) return false;
        const uint32_t first = firstPrimitive(g, GPR_U32(ctx, 4), group);
        if (!first) { out = MinusOne; return true; }
        out = g.word(skipPrimitives(g, first, ordinal)) & 0x7FFFFFFFu;
        return true;
    });
}
// 1A39E0(base, group, ordinal): 1 when the primitive's bit 31 is set.
void nativeMeshHighBit(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    meshQuery(rdram, ctx, runtime, MeasureMesh, OriginalMeshHighBit, [&](Guest& g, uint64_t& out) {
        const int64_t group = GPR_S64(ctx, 5), ordinal = GPR_S64(ctx, 6);
        if (ordinal < 0) return false;
        const uint32_t first = firstPrimitive(g, GPR_U32(ctx, 4), group);
        if (!first) { out = MinusOne; return true; }
        out = (g.word(skipPrimitives(g, first, ordinal)) & 0x80000000u) ? 1 : 0;
        return true;
    });
}
// 1A3AA0(base, group, ordinal, index): the primitive's index entry, or -1 when the
// signed index is not below its count (a negative ordinal reads the first primitive).
void nativeMeshIndex(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    meshQuery(rdram, ctx, runtime, MeasureMesh, OriginalMeshIndex, [&](Guest& g, uint64_t& out) {
        const int64_t group = GPR_S64(ctx, 5), ordinal = GPR_S64(ctx, 6), index = GPR_S64(ctx, 7);
        const uint32_t first = firstPrimitive(g, GPR_U32(ctx, 4), group);
        if (!first) { out = MinusOne; return true; }
        const uint32_t primitive = skipPrimitives(g, first, ordinal);
        const int64_t count = int64_t(g.word(primitive) & 0x7FFFFFFFu);
        if (!(index < count)) { out = MinusOne; return true; }
        out = signExtend(g.word(primitive + 4 + (uint32_t(index) << 2)));
        return true;
    });
}
// 1A3CA0(base, vertex): the vertex's skin pair count, or -1 without a 0xC0000 chunk.
void nativeSkinCount(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    meshQuery(rdram, ctx, runtime, MeasureSkin, OriginalSkinCount, [&](Guest& g, uint64_t& out) {
        const int64_t vertex = GPR_S64(ctx, 5);
        const uint32_t chunk = findChunk(g, GPR_U32(ctx, 4), 0xC0000);
        if (!chunk) { out = MinusOne; return true; }
        out = signExtend(g.word(skipVertices(g, chunk + 0xC, vertex)));
        return true;
    });
}
// 1A3D00(base, vertex, pair): the pair's address, or 0 (no chunk, or the signed pair
// index not below the vertex's count).
void nativeSkinPair(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    meshQuery(rdram, ctx, runtime, MeasureSkin, OriginalSkinPair, [&](Guest& g, uint64_t& out) {
        const int64_t vertex = GPR_S64(ctx, 5), pair = GPR_S64(ctx, 6);
        const uint32_t chunk = findChunk(g, GPR_U32(ctx, 4), 0xC0000);
        if (!chunk) { out = 0; return true; }
        const uint32_t record = skipVertices(g, chunk + 0xC, vertex);
        if (!(pair < int64_t(int32_t(g.word(record))))) { out = 0; return true; }
        out = signExtend(record + 4 + (uint32_t(pair) << 3));
        return true;
    });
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
    if (enabled()) {
        runtime.registerFunction(MeshIndexCountEntry, nativeMeshIndexCount);
        runtime.registerFunction(MeshHighBitEntry, nativeMeshHighBit);
        runtime.registerFunction(MeshIndexEntry, nativeMeshIndex);
        runtime.registerFunction(SkinCountEntry, nativeSkinCount);
        runtime.registerFunction(SkinPairEntry, nativeSkinPair);
    }
    if (instantRoomChange()) {
        runtime.registerFunction(FadeToColourEntry, nativeFadeToColour);
        runtime.registerFunction(FadeFromColourEntry, nativeFadeFromColour);
        runtime.registerFunction(FadeUpdateEntry, nativeFadeUpdate);
        runtime.registerFunction(FrameBoundariesEntry, nativeFrameBoundaries);
        runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, GameplayOverlay, RoomChangeEntry, nativeRoomChange);
        runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, GameplayOverlay, RoomTitleEntry, nativeRoomTitle);
        runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, GameplayOverlay, ScenarioDispatchEntry,
                                        nativeScenarioDispatch);
        if (verbose()) {   // where a room change's update spends its time (test logs)
            runtime.registerFunction(CompactEntry, measured<MeasureCompact, OriginalCompact>);
            runtime.registerFunction(RoomScriptEntry, measured<MeasureRoomScript, OriginalRoomScript>);
            runtime.registerFunction(TokenAllocEntry, measured<MeasureTokenAlloc, OriginalTokenAlloc>);
            runtime.registerFunction(TokenCompactEntry, measured<MeasureTokenCompact, OriginalTokenCompact>);
            runtime.registerFunction(TokenFreeSlotEntry, measured<MeasureTokenFreeSlot, OriginalTokenFreeSlot>);
            runtime.registerFunction(TokenLinkEntry, measured<MeasureTokenLink, OriginalTokenLink>);
        }
    }
    std::fprintf(stderr, instantRoomChange() ?
        "[ROOM-CHANGE] instant room change on (REO_INSTANT_ROOM_CHANGE=0 disables)\n" :
        "[ROOM-CHANGE] instant room change off (REO_INSTANT_ROOM_CHANGE=0)\n");
}
} // namespace reo_fast_room_load
